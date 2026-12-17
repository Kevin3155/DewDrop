// =============================================================================
// Dewdrop — constants, globals, settings, run log, SafeRelease
//     src/10_core.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// Globals
// ----------------------------------------------------------------------------
HINSTANCE      g_inst;
ID2D1Factory*  g_d2d;
IDWriteFactory* g_dw;
float          g_scale = 1.0f;
// The cards are drawn next to the notification area, so the scale has to follow the DPI of
// the monitor the taskbar sits on (not the system DPI: on a mixed-DPI desk they differ).
static float QueryScale() {
    typedef UINT(WINAPI * DpiForWindowFn)(HWND);
    static auto dpiFor = (DpiForWindowFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    UINT dpi = 0;
    if (dpiFor && tray) dpi = dpiFor(tray);
    if (!dpi) {
        HDC sdc = GetDC(nullptr);
        if (sdc) { dpi = (UINT)GetDeviceCaps(sdc, LOGPIXELSX); ReleaseDC(nullptr, sdc); }
    }
    if (!dpi) dpi = 96;
    return dpi / 96.0f;
}
// returns true when the scale really changed
bool RefreshScale() {
    float s = QueryScale();
    if (fabsf(s - g_scale) < 0.01f) return false;
    g_scale = s;
    return true;
}
HWND           g_main;
HICON          g_icon;
UINT           g_msgTaskbarCreated;
NOTIFYICONDATAW g_nid;

ULONGLONG      g_deadline;
wchar_t        g_lastCounterText[32];

HICON          g_trayIcon;
bool           g_trayAdded;   // last Shell_NotifyIcon(NIM_ADD) succeeded
wchar_t        g_lastTrayText[32];

// ---- Do not disturb ----
bool  g_reminderOff;      // "Do not disturb" switched on by the user (saved in the registry)
bool  g_dndActive;        // any pause right now (tooltip / menu state)
bool  g_gamePause;        // a game/full-screen session paused the reminder automatically
bool  g_reminding;         // 30 minutes are up: the tray cup glows
float g_glowPhase;         // animation phase of that glow
bool  g_manualPaused;     // Do not disturb: the countdown is frozen and resumes where it stopped
ULONGLONG g_pausedRemaining;   // ms left when Do not disturb was switched on
HWND  g_chooseWnd;        // breathing exercise picker (needed before it is created)

// ---- Water count for today ----
ULONGLONG g_noSingleClickUntil;   // a double click also sends a final button-up: ignore it
int   g_countToday;
DWORD g_countDay;      // YYYYMMDD the count belongs to

// ----------------------------------------------------------------------------
// Settings (HKCU\Software\Dewdrop)
// ----------------------------------------------------------------------------
DWORD GetSetting(const wchar_t* name, DWORD def) {
    DWORD v = def, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, SETTINGS_KEY, name, RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v;
}
void SetSetting(const wchar_t* name, DWORD v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SETTINGS_KEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}

// ----------------------------------------------------------------------------
// Run log: tells a real crash apart from "someone killed the process".
//   %LOCALAPPDATA%\Dewdrop\runs.log  +  HKCU\Software\Dewdrop  RunCount / AbnormalCount
// ----------------------------------------------------------------------------
static std::wstring LogPath() {
    wchar_t dir[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return L"";
    std::wstring path = dir;
    path += L"\\Dewdrop";
    CreateDirectoryW(path.c_str(), nullptr);
    path += L"\\runs.log";
    return path;
}

void DewLog(const wchar_t* fmt, ...) {
    std::wstring path = LogPath();
    if (path.empty()) return;
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(h, &size) && size.QuadPart > 256 * 1024) {   // keep it small
        CloseHandle(h);
        DeleteFileW(path.c_str());
        h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t line[1024];
    int written = swprintf(line, ARRAYSIZE(line), L"%04d-%02d-%02d %02d:%02d:%02d  ",
                           st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    va_list args;
    va_start(args, fmt);
    int more = vswprintf(line + written, ARRAYSIZE(line) - written, fmt, args);
    va_end(args);
    if (more < 0) more = 0;
    // UTF-8 so the log opens in any editor
    char utf8[2048];
    int bytes = WideCharToMultiByte(CP_UTF8, 0, line, written + more, utf8, sizeof(utf8) - 3, nullptr, nullptr);
    if (bytes < 0) bytes = 0;
    utf8[bytes++] = '\r';
    utf8[bytes++] = '\n';
    DWORD wrote = 0;
    WriteFile(h, utf8, (DWORD)bytes, &wrote, nullptr);
    CloseHandle(h);
}

LONG WINAPI DewCrashFilter(EXCEPTION_POINTERS* ep) {
    DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
    void* addr = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    // which module owns that address?
    wchar_t mod[MAX_PATH] = L"?";
    HMODULE m = nullptr;
    if (addr && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCWSTR)addr, &m) && m)
        GetModuleFileNameW(m, mod, MAX_PATH);
    DewLog(L"CRASH  code=0x%08lX  address=%p  module=%ls", code, addr, mod);
    return EXCEPTION_CONTINUE_SEARCH;                 // let WER record it as well
}

void LogStartup(const wchar_t* reason) {
    DWORD prevRunning = GetSetting(L"Running", 0);
    if (prevRunning) {
        DWORD abnormal = GetSetting(L"AbnormalCount", 0) + 1;
        SetSetting(L"AbnormalCount", abnormal);
        DewLog(L"!! previous run ended without a normal exit (count=%lu)", abnormal);
    }
    SetSetting(L"Running", 1);
    SetSetting(L"RunCount", GetSetting(L"RunCount", 0) + 1);
    DewLog(L"start  pid=%lu  %ls", GetCurrentProcessId(), reason ? reason : L"");
}

// ----------------------------------------------------------------------------
// Render timing: every frame path reports how long it took. A frame that needs
// more than 20 ms is logged right away, and the exit line carries a summary, so a
// CPU regression shows up in %LOCALAPPDATA%\Dewdrop\runs.log instead of a task manager.
// ----------------------------------------------------------------------------
static ULONGLONG DewNowUs() {
    static LARGE_INTEGER freq{};
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return (ULONGLONG)((double)c.QuadPart * 1000000.0 / (double)freq.QuadPart);
}
struct PerfSlot {
    const wchar_t* name = nullptr;
    ULONGLONG count = 0, total = 0, max = 0, lastWarn = 0;
};
static PerfSlot g_perf[10];
static void DewPerfAdd(const wchar_t* what, ULONGLONG us) {
    PerfSlot* slot = nullptr;
    for (auto& s : g_perf) {
        if (s.name == what) { slot = &s; break; }
        if (!s.name && !slot) slot = &s;
    }
    if (!slot) return;
    if (!slot->name) slot->name = what;
    if (slot->count == 0) {                  // first frame: shader/font warm-up, not a regression
        slot->count = 1;
        return;
    }
    ++slot->count;
    slot->total += us;
    if (us > slot->max) slot->max = us;
    if (us >= 50000) {                       // 50 ms for one frame is far too slow
        ULONGLONG now = GetTickCount64();
        if (now - slot->lastWarn > 30000) {
            slot->lastWarn = now;
            DewLog(L"slow frame: %ls %.1f ms", what, us / 1000.0);
        }
    }
}
static void DewPerfReport() {
    for (auto& s : g_perf)
        if (s.name && s.count)
            DewLog(L"perf %ls frames=%llu avg=%.2f ms max=%.2f ms", s.name, s.count,
                  (double)s.total / (double)s.count / 1000.0, (double)s.max / 1000.0);
}
DewScope::DewScope(const wchar_t* w) : what(w), t0(DewNowUs()) {}   // RAII: reports on destruction
DewScope::~DewScope() { DewPerfAdd(what, DewNowUs() - t0); }

void LogExit(const wchar_t* reason) {
    DewPerfReport();
    SetSetting(L"Running", 0);
    DewLog(L"exit   %ls", reason ? reason : L"");
}

void SetStrSetting(const wchar_t* name, const wchar_t* value) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SETTINGS_KEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value,
                       (DWORD)((wcslen(value) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}


