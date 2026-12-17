// =============================================================================
// Dewdrop — per-process TCP sampler (TCP extended statistics; needs administrator rights)
//     src/61a_net_sampler.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ---- per-process TCP traffic (TCP extended statistics; needs administrator rights) ----
std::vector<ProcNetRow> g_procNet;
volatile LONG g_netResetTotals;      // set when the panel opens: start the totals from zero
volatile LONG g_netKick;              // collect the per-process table right away

// PID -> (service name, description). Services are enumerated every few seconds.
static void RefreshServiceMap(std::map<DWORD, std::pair<std::wstring, std::wstring>>& out) {
    out.clear();
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm) return;
    DWORD bytes = 0, count = 0, resume = 0;
    EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL, nullptr, 0,
                          &bytes, &count, &resume, nullptr);
    if (bytes == 0) bytes = 64 * 1024;
    std::vector<BYTE> buf(bytes);
    if (!EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL, buf.data(),
                               (DWORD)buf.size(), &bytes, &count, &resume, nullptr)) {
        CloseServiceHandle(scm);
        return;
    }
    auto* svc = (LPENUM_SERVICE_STATUS_PROCESSW)buf.data();
    for (DWORD i = 0; i < count; ++i) {
        if (!svc[i].lpServiceName) continue;             // defensive: never build a string from null
        DWORD pid = svc[i].ServiceStatusProcess.dwProcessId;
        if (!pid || out.count(pid)) continue;            // first service of a host process wins
        std::wstring desc;
        SC_HANDLE h = OpenServiceW(scm, svc[i].lpServiceName, SERVICE_QUERY_CONFIG);
        if (h) {
            DWORD need = 0;
            QueryServiceConfig2W(h, SERVICE_CONFIG_DESCRIPTION, nullptr, 0, &need);
            if (need) {
                std::vector<BYTE> d(need);
                if (QueryServiceConfig2W(h, SERVICE_CONFIG_DESCRIPTION, d.data(), need, &need)) {
                    auto* ld = (SERVICE_DESCRIPTIONW*)d.data();
                    if (ld->lpDescription) desc = ld->lpDescription;
                }
            }
            CloseServiceHandle(h);
        }
        const wchar_t* shown = desc.empty()
                               ? (svc[i].lpDisplayName ? svc[i].lpDisplayName : svc[i].lpServiceName)
                               : desc.c_str();
        out[pid] = { svc[i].lpServiceName, shown };
    }
    CloseServiceHandle(scm);
}

static std::wstring ProcessBaseName(DWORD pid) {
    static std::map<DWORD, std::wstring> cache;
    auto it = cache.find(pid);
    if (it != cache.end()) return it->second;
    std::wstring name;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) {
        wchar_t path[MAX_PATH] = {};
        DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, path, &n)) {
            const wchar_t* base = wcsrchr(path, L'\\');
            name = base ? base + 1 : path;
        }
        CloseHandle(h);
    }
    if (name.empty()) name = L"System";
    if (cache.size() < 512) cache[pid] = name;
    return name;
}

static bool ReadTcpStatsV4(const MIB_TCPROW_OWNER_PID& r, unsigned long long* in, unsigned long long* out) {
    MIB_TCPROW row{};
    row.dwState = r.dwState;
    row.dwLocalAddr = r.dwLocalAddr;
    row.dwLocalPort = r.dwLocalPort;
    row.dwRemoteAddr = r.dwRemoteAddr;
    row.dwRemotePort = r.dwRemotePort;
    TCP_ESTATS_DATA_RW_v0 rw{};
    rw.EnableCollection = TRUE;
    if (SetPerTcpConnectionEStats(&row, TcpConnectionEstatsData, (PUCHAR)&rw, 0, sizeof(rw), 0) != NO_ERROR)
        return false;
    TCP_ESTATS_DATA_ROD_v0 rod{};
    if (GetPerTcpConnectionEStats(&row, TcpConnectionEstatsData, nullptr, 0, 0, nullptr, 0, 0,
                                  (PUCHAR)&rod, 0, sizeof(rod)) != NO_ERROR)
        return false;
    *in += rod.DataBytesIn;
    *out += rod.DataBytesOut;
    return true;
}

static bool ReadTcpStatsV6(const MIB_TCP6ROW_OWNER_PID& r, unsigned long long* in, unsigned long long* out) {
    MIB_TCP6ROW row{};
    row.State = (MIB_TCP_STATE)r.dwState;
    memcpy(&row.LocalAddr, r.ucLocalAddr, 16);
    row.dwLocalScopeId = r.dwLocalScopeId;
    row.dwLocalPort = r.dwLocalPort;
    memcpy(&row.RemoteAddr, r.ucRemoteAddr, 16);
    row.dwRemoteScopeId = r.dwRemoteScopeId;
    row.dwRemotePort = r.dwRemotePort;
    TCP_ESTATS_DATA_RW_v0 rw{};
    rw.EnableCollection = TRUE;
    if (SetPerTcp6ConnectionEStats(&row, TcpConnectionEstatsData, (PUCHAR)&rw, 0, sizeof(rw), 0) != NO_ERROR)
        return false;
    TCP_ESTATS_DATA_ROD_v0 rod{};
    if (GetPerTcp6ConnectionEStats(&row, TcpConnectionEstatsData, nullptr, 0, 0, nullptr, 0, 0,
                                   (PUCHAR)&rod, 0, sizeof(rod)) != NO_ERROR)
        return false;
    *in += rod.DataBytesIn;
    *out += rod.DataBytesOut;
    return true;
}

// Samples every second: connection counts and TCP byte rates per PID.
static void CollectProcNet() {
    typedef std::map<DWORD, std::pair<unsigned long long, unsigned long long>> Totals;
    Totals cur;
    std::map<DWORD, int> conns;
    bool anyBytes = false;

    static std::vector<BYTE> buf4, buf6;               // reused between calls
    DWORD size = 0;
    if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) == ERROR_INSUFFICIENT_BUFFER) {
        std::vector<BYTE>& buf = buf4;
        if (buf.size() < size) buf.resize(size);
        DWORD got = (DWORD)buf.size();
        if (GetExtendedTcpTable(buf.data(), &got, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) == NO_ERROR) {
            auto* t = (PMIB_TCPTABLE_OWNER_PID)buf.data();
            DWORD fit = got > sizeof(DWORD) ? (got - (DWORD)sizeof(DWORD)) / (DWORD)sizeof(MIB_TCPROW_OWNER_PID) : 0;
            DWORD rows = t->dwNumEntries < fit ? t->dwNumEntries : fit;   // defensive clamp
            for (DWORD i = 0; i < rows; ++i) {
                const MIB_TCPROW_OWNER_PID& r = t->table[i];
                if (r.dwState == MIB_TCP_STATE_LISTEN || !r.dwOwningPid) continue;
                conns[r.dwOwningPid] += 1;
                auto& e = cur[r.dwOwningPid];
                if (ReadTcpStatsV4(r, &e.first, &e.second)) anyBytes = true;
            }
        }
    }
    size = 0;
    if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0) == ERROR_INSUFFICIENT_BUFFER) {
        std::vector<BYTE>& buf = buf6;
        if (buf.size() < size) buf.resize(size);
        DWORD got = (DWORD)buf.size();
        if (GetExtendedTcpTable(buf.data(), &got, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0) == NO_ERROR) {
            auto* t = (PMIB_TCP6TABLE_OWNER_PID)buf.data();
            DWORD fit = got > sizeof(DWORD) ? (got - (DWORD)sizeof(DWORD)) / (DWORD)sizeof(MIB_TCP6ROW_OWNER_PID) : 0;
            DWORD rows = t->dwNumEntries < fit ? t->dwNumEntries : fit;   // defensive clamp
            for (DWORD i = 0; i < rows; ++i) {
                const MIB_TCP6ROW_OWNER_PID& r = t->table[i];
                if (r.dwState == MIB_TCP_STATE_LISTEN || !r.dwOwningPid) continue;
                conns[r.dwOwningPid] += 1;
                auto& e = cur[r.dwOwningPid];
                if (ReadTcpStatsV6(r, &e.first, &e.second)) anyBytes = true;
            }
        }
    }

    static Totals last;
    static std::map<DWORD, std::pair<double, double>> cum;    // bytes since the panel opened
    if (InterlockedExchange(&g_netResetTotals, 0)) cum.clear();
    static ULONGLONG lastT;
    ULONGLONG now = GetTickCount64();
    double dt = lastT ? (now - lastT) / 1000.0 : 1.0;
    if (dt < 0.2) dt = 0.2;
    lastT = now;

    std::vector<ProcNetRow> out;
    std::map<DWORD, int> pids = conns;
    for (const auto& kv : cur) pids.emplace(kv.first, 0);
    out.reserve(pids.size());
    const DWORD selfPid = GetCurrentProcessId();
    for (const auto& kv : pids) {
        if (kv.first == selfPid) continue;             // never list (or let the user kill) ourselves
        ProcNetRow row;
        row.pid = kv.first;
        row.conns = kv.second;
        if (anyBytes) {
            auto c = cur.find(row.pid);
            auto l = last.find(row.pid);
            if (c != cur.end()) {
                unsigned long long ci = c->second.first, co = c->second.second;
                row.down = (l != last.end() && ci >= l->second.first) ? (double)(ci - l->second.first) / dt
                                                                     : (double)ci / dt;
                row.up   = (l != last.end() && co >= l->second.second) ? (double)(co - l->second.second) / dt
                                                                       : (double)co / dt;
            }
        }
        auto& c = cum[row.pid];
        c.first += row.down * dt;                      // accumulate the bytes we just measured
        c.second += row.up * dt;
        row.cumDown = c.first;
        row.cumUp = c.second;
        std::wstring nm = ProcessBaseName(row.pid);
        wcsncpy(row.name, nm.c_str(), ARRAYSIZE(row.name) - 1);
        out.push_back(row);
    }
    last = cur;

    // services: refresh the PID -> service map every few seconds
    static std::map<DWORD, std::pair<std::wstring, std::wstring>> svcMap;
    static ULONGLONG svcT;
    if (now - svcT > 5000) { RefreshServiceMap(svcMap); svcT = now; }
    for (auto& r : out) {
        auto it = svcMap.find(r.pid);
        if (it == svcMap.end()) continue;
        wcsncpy(r.service, it->second.first.c_str(), ARRAYSIZE(r.service) - 1);
        wcsncpy(r.desc, it->second.second.c_str(), ARRAYSIZE(r.desc) - 1);
    }

    std::sort(out.begin(), out.end(), [](const ProcNetRow& a, const ProcNetRow& b) {
        double sa = a.down + a.up, sb = b.down + b.up;
        if (sa != sb) return sa > sb;
        if (a.conns != b.conns) return a.conns > b.conns;
        return a.pid < b.pid;
    });
    if (out.size() > 40) out.resize(40);

    EnterCriticalSection(&g_statsLock);
    g_procNet.swap(out);
    LeaveCriticalSection(&g_statsLock);
}



DWORD WINAPI SamplerThread(void*) {
    FILETIME fi, fk, fu;
    GetSystemTimes(&fi, &fk, &fu);
    ULONG64 idle0 = FtToU64(fi), kern0 = FtToU64(fk), user0 = FtToU64(fu);
    ULONG64 in0, out0;
    ReadNetTotals(in0, out0);
    ULONGLONG t0 = GetTickCount64();

    ULONGLONG lastProc = 0;
    while (!g_samplerStop) {
        for (int i = 0; i < 10 && !g_samplerStop; ++i) Sleep(100);  // one sample a second
        if (g_samplerStop) break;
        SysStats st;

        GetSystemTimes(&fi, &fk, &fu);
        ULONG64 idle = FtToU64(fi), kern = FtToU64(fk), user = FtToU64(fu);
        ULONG64 total = (kern - kern0) + (user - user0);       // kernel time includes idle time
        if (total) st.cpu = 100.0f * (1.0f - (float)(idle - idle0) / (float)total);
        st.cpu = std::max(0.0f, std::min(100.0f, st.cpu));
        idle0 = idle; kern0 = kern; user0 = user;

        MEMORYSTATUSEX ms{sizeof(ms)};
        if (GlobalMemoryStatusEx(&ms)) st.mem = (float)ms.dwMemoryLoad;

        ULONG64 in, out;
        ReadNetTotals(in, out);
        ULONGLONG t = GetTickCount64();
        double secs = std::max(0.001, (t - t0) / 1000.0);
        st.down = in >= in0 ? (in - in0) / secs : 0;
        st.up = out >= out0 ? (out - out0) / secs : 0;
        in0 = in; out0 = out; t0 = t;

        EnterCriticalSection(&g_statsLock);
        g_stats = st;
        LeaveCriticalSection(&g_statsLock);

        // The per-process TCP walk (two table snapshots plus one estats query per socket)
        // is by far the most expensive thing here: only do it while the network panel is
        // on screen, about once a second, and at once when the panel is opened.
        ULONGLONG nowp = GetTickCount64();
        if (NetPanelOpen() && !NetFrozen() && (g_netKick || nowp - lastProc >= 900)) {
            lastProc = nowp;
            InterlockedExchange(&g_netKick, 0);
            CollectProcNet();
        }

        PostMessageW(g_main, WM_APP_STATS, 0, 0);
    }
    return 0;
}

void NetResetTotals() { InterlockedExchange(&g_netResetTotals, 1); }
