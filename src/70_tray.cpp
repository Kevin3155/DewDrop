// =============================================================================
// Dewdrop — tray icon, autostart (scheduled task), intervals
//     src/70_tray.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// Tray icon, autostart
// ----------------------------------------------------------------------------
void AddTrayIcon() {
    g_nid = {};
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_main;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon = g_trayIcon ? g_trayIcon : g_icon;
    swprintf(g_nid.szTip, ARRAYSIZE(g_nid.szTip), L"Dewdrop \x2014 drink water in %ls", g_lastCounterText);
    g_trayAdded = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}

// Autostart runs a scheduled task with the highest privileges, so Windows does not ask for
// elevation at every logon the way the old Run-key entry did.

// Task Scheduler's default settings stop a task (and its process) the moment the PC
// switches to battery power, and kill it after 72 hours. A tray app must survive both:
// patch the task right after creating it (and once for an existing task).
static int RunPowerShell(const wchar_t* script) {
    wchar_t dir[MAX_PATH];
    if (!GetSystemDirectoryW(dir, MAX_PATH)) return 0xFFFFFFFF;
    std::wstring exe = std::wstring(dir) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring cmd = L"\"" + exe + L"\" -NoProfile -NonInteractive -WindowStyle Hidden -Command \"" + script + L"\"";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return 0xFFFFFFFF;
    WaitForSingleObject(pi.hProcess, 20000);
    DWORD code = 0xFFFFFFFF;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

static const wchar_t* TASK_POWER_FIX =
    L"$t=Get-ScheduledTask -TaskName 'Dewdrop' -ErrorAction SilentlyContinue;"
    L"if($t){$s=$t.Settings;"
    L"$s.DisallowStartIfOnBatteries=$false;"
    L"$s.StopIfGoingOnBatteries=$false;"
    L"$s.ExecutionTimeLimit='PT0S';"
    L"Set-ScheduledTask -TaskName 'Dewdrop' -Settings $s | Out-Null}";

DWORD RunHidden(const wchar_t* args) {          // runs schtasks.exe, returns its exit code
    wchar_t dir[MAX_PATH];
    if (!GetSystemDirectoryW(dir, MAX_PATH)) return 0xFFFFFFFF;
    std::wstring cmd = std::wstring(L"\"") + dir + L"\\schtasks.exe\" " + args;
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return 0xFFFFFFFF;
    WaitForSingleObject(pi.hProcess, 20000);
    DWORD code = 0xFFFFFFFF;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

bool RunKeyPresent() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    bool on = RegQueryValueExW(k, RUN_VALUE, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(k);
    return on;
}

static void RemoveRunKey() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    RegDeleteValueW(k, RUN_VALUE);
    RegCloseKey(k);
}

static bool TaskExists() {
    wchar_t args[128];
    swprintf(args, ARRAYSIZE(args), L"/Query /TN \"%ls\"", TASK_NAME);
    return RunHidden(args) == 0;
}

static bool SetTask(bool on) {
    if (!on) {
        wchar_t del[128];
        swprintf(del, ARRAYSIZE(del), L"/Delete /TN \"%ls\" /F", TASK_NAME);
        bool removed = RunHidden(del) == 0;
        if (removed) SetSetting(L"TaskPowerFixed", 0);
        return removed;
    }
    wchar_t exe[MAX_PATH] = {}, exeShort[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return false;
    DWORD n = GetShortPathNameW(exe, exeShort, MAX_PATH);
    bool plain = n > 0 && n < MAX_PATH && !wcschr(exeShort, L' ');   // 8.3 path: no quotes needed
    wchar_t args[MAX_PATH * 2 + 160];
    if (plain)
        swprintf(args, ARRAYSIZE(args), L"/Create /TN \"%ls\" /TR %ls /SC ONLOGON /RL HIGHEST /F",
                 TASK_NAME, exeShort);
    else
        swprintf(args, ARRAYSIZE(args), L"/Create /TN \"%ls\" /TR \"\\\"%ls\\\"\" /SC ONLOGON /RL HIGHEST /F",
                 TASK_NAME, exe);
    if (RunHidden(args) != 0) return false;
    if (RunPowerShell(TASK_POWER_FIX) == 0) SetSetting(L"TaskPowerFixed", 1);
    return true;
}

// Existing installations created the task with the defaults: fix it once.
void EnsureTaskPowerSettings() {
    if (GetSetting(L"TaskPowerFixed", 0)) return;
    if (!TaskExists()) {                            // created later by SetAutostart (which applies the fix)
        SetSetting(L"TaskPowerFixed", 1);
        return;
    }
    if (RunPowerShell(TASK_POWER_FIX) == 0) SetSetting(L"TaskPowerFixed", 1);
}

bool AutostartEnabled() { return TaskExists() || RunKeyPresent(); }

void SetAutostart(bool on) {
    if (!on) {
        SetTask(false);
        RemoveRunKey();
        return;
    }
    if (SetTask(true)) {
        RemoveRunKey();                    // the task replaces the old Run-key entry (no UAC prompt)
        return;
    }
    // fall back to the Run key when the task cannot be created
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    wchar_t path[MAX_PATH], cmd[MAX_PATH + 4];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    swprintf(cmd, ARRAYSIZE(cmd), L"\"%ls\"", path);
    RegSetValueExW(k, RUN_VALUE, 0, REG_SZ, (const BYTE*)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}

ULONGLONG IntervalMs() { return (ULONGLONG)INTERVAL_MINUTES * 60ULL * 1000ULL; }
