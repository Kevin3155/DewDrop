// =============================================================================
// Dewdrop — network panel actions: stop a service, end a process (tree), details,
// open file location, Task Manager, CSV export, alert threshold
//     src/61c_net_actions.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"
#include <tlhelp32.h>

static void NetError(const wchar_t* fmt, ...) {
    g_netErrorOpen = true;
    g_netInfoOpen = g_netConfirmOpen = false;
    va_list a;
    va_start(a, fmt);
    vswprintf(g_netErrorText, ARRAYSIZE(g_netErrorText), fmt, a);
    va_end(a);
    RenderNet();
}

static void NetInfo(const wchar_t* title, const wchar_t* fmt, ...) {
    g_netInfoOpen = true;
    g_netErrorOpen = g_netInfoOpen = g_netConfirmOpen = false;
    wcsncpy(g_netInfoTitle, title, ARRAYSIZE(g_netInfoTitle) - 1);
    g_netInfoTitle[ARRAYSIZE(g_netInfoTitle) - 1] = 0;
    va_list a;
    va_start(a, fmt);
    vswprintf(g_netInfoText, ARRAYSIZE(g_netInfoText), fmt, a);
    va_end(a);
    RenderNet();
}

void BeginRowAction(const ProcNetRow& r) {
    g_netErrorOpen = g_netInfoOpen = false;
    g_netConfirmTree = false;
    g_netConfirmRow = r;
    g_netConfirmOpen = true;
    RenderNet();
}

void BeginTreeAction(const ProcNetRow& r) {
    g_netErrorOpen = g_netInfoOpen = false;
    g_netConfirmTree = true;
    g_netConfirmRow = r;
    g_netConfirmOpen = true;
    RenderNet();
}

// Ends a process and every descendant (children, grandchildren, ...).
static void EndProcessTree(const ProcNetRow& r, int* outDone, int* outTotal) {
    *outDone = 0; *outTotal = 0;
    std::vector<DWORD> pids;
    std::vector<DWORD> parents;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap && snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{ sizeof(pe) };
        if (Process32FirstW(snap, &pe)) {
            do { pids.push_back(pe.th32ProcessID); parents.push_back(pe.th32ParentProcessID); } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
    // breadth-first from the root so children come after their parent in `order`
    std::vector<DWORD> order{ r.pid };
    for (size_t i = 0; i < order.size(); ++i) {
        for (size_t k = 0; k < pids.size(); ++k)
            if (parents[k] == order[i] && pids[k] != order[i]) {
                bool seen = false;
                for (DWORD v : order) if (v == pids[k]) { seen = true; break; }
                if (!seen && order.size() < 4096) order.push_back(pids[k]);
            }
    }
    // stop children first, the root last
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        DWORD pid = *it;
        if (pid == 0 || pid == 4 || pid == GetCurrentProcessId()) continue;
        (*outTotal)++;
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (!h) continue;
        if (TerminateProcess(h, 1)) (*outDone)++;
        CloseHandle(h);
    }
}

void DoRowAction(const ProcNetRow& r) {
    const bool tree = g_netConfirmTree;
    g_netConfirmOpen = false;
    g_netConfirmTree = false;
    g_netErrorOpen = false;
    if (r.pid == GetCurrentProcessId()) return;        // defensive: never terminate ourselves
    if (tree) {
        int done = 0, total = 0;
        EndProcessTree(r, &done, &total);
        g_netSelPid = 0;
        if (done > 0) NetInfo(L"Process tree ended", L"Ended %d of %d processes in the tree of %ls (PID %lu).",
                              done, total, r.name[0] ? r.name : L"the process", r.pid);
        else NetError(L"Could not end %ls (PID %lu) or its children. It may need more privileges.",
                      r.name[0] ? r.name : L"the process", r.pid);
        return;
    }
    if (r.service[0]) {
        DWORD err = 0;
        bool ok = false;
        SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (scm) {
            SC_HANDLE h = OpenServiceW(scm, r.service, SERVICE_STOP | SERVICE_QUERY_STATUS);
            if (h) {
                SERVICE_STATUS st{};
                ok = ControlService(h, SERVICE_CONTROL_STOP, &st) != 0;
                if (!ok) err = GetLastError();
                CloseServiceHandle(h);
            } else {
                err = GetLastError();
            }
            CloseServiceHandle(scm);
        } else {
            err = GetLastError();
        }
        if (!ok) {
            NetError(L"Stopping \"%ls\" failed (error %lu). It may already be stopping, or it needs more privileges.",
                     r.service, err);
            return;
        }
    } else {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, r.pid);
        if (!h) {
            NetError(L"Could not open %ls (PID %lu), error %lu. It may run as another user.",
                     r.name[0] ? r.name : L"the process", r.pid, GetLastError());
            return;
        }
        BOOL ok = TerminateProcess(h, 1);
        DWORD err = ok ? 0 : GetLastError();
        CloseHandle(h);
        if (!ok) {
            NetError(L"Ending %ls (PID %lu) failed, error %lu.",
                     r.name[0] ? r.name : L"the process", r.pid, err);
            return;
        }
        g_netSelPid = 0;
    }
    RenderNet();
}

void OpenProcessLocation(const ProcNetRow& r) {
    if (r.pid == GetCurrentProcessId()) return;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, r.pid);
    if (!h) {
        NetError(L"Could not open %ls (PID %lu), error %lu.", r.name[0] ? r.name : L"the process", r.pid, GetLastError());
        return;
    }
    wchar_t path[MAX_PATH] = {};
    DWORD n = MAX_PATH;
    BOOL ok = QueryFullProcessImageNameW(h, 0, path, &n);
    DWORD err = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (!ok) {
        NetError(L"Could not find the executable of %ls (PID %lu), error %lu.",
                 r.name[0] ? r.name : L"the process", r.pid, err);
        return;
    }
    std::wstring args = L"/select,\"" + std::wstring(path) + L"\"";
    HINSTANCE res = ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    if ((INT_PTR)res <= 32) NetError(L"Could not open Explorer for %ls.", path);
    else RenderNet();
}

