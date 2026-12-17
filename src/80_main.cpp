// =============================================================================
// Dewdrop — main window procedure, migration, wWinMain
//     src/80_main.cpp   (included by Dewdrop.cpp; unity build, so `static` stays internal)
// =============================================================================

// ----------------------------------------------------------------------------
// Main window
// ----------------------------------------------------------------------------
static void ToggleDnd() {
    g_reminderOff = !g_reminderOff;
    SetSetting(L"ReminderOff", g_reminderOff ? 1 : 0);
    UpdateCounter(true);                               // pause/resume happens on the next tick
}

static void DrinkNow() {
    if (g_animating) StopDropCard();
    g_reminding = false;
    KillTimer(g_main, TIMER_GLOW);
    AddGlass();
    g_deadline = GetTickCount64() + IntervalMs();
    if (g_countVisible) RenderCountPanel();
    UpdateCounter(true);
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_msgTaskbarCreated && m != 0) {   // Explorer restarted
        AddTrayIcon();
        DestroyMonitor();
        PlaceMonitor();
        return 0;
    }
    switch (m) {
    case WM_TIMER:
        if (w == TIMER_TICK) {
            ULONGLONG now = GetTickCount64();

            // Do not disturb freezes the countdown at its current remaining time and resumes from there.
            // A game/full-screen session counts as Do not disturb too, without touching the setting.
            g_gamePause = GameModeActive();
            bool wantPause = g_reminderOff || g_gamePause;
            if (wantPause != g_manualPaused) {
                if (wantPause) {
                    g_pausedRemaining = now < g_deadline ? g_deadline - now : 0;
                    if (g_animating) StopDropCard();
                    if (g_reminding) { g_reminding = false; KillTimer(g_main, TIMER_GLOW); }
                } else {
                    g_deadline = now + g_pausedRemaining;
                }
                g_manualPaused = wantPause;      // manual DND or a game session
                g_dndActive = g_manualPaused;
                UpdateCounter(true);
            }

            if (g_manualPaused) {
                g_deadline = now + g_pausedRemaining;      // frozen: the tray keeps showing what is left
            } else if (ShellLocked()) {
                // Locked screen: nothing to show, but the 30-minute count keeps running.
                // The deadline is left alone, so unlocking shows the reminder straight away.
                if (g_animating) StopDropCard();
            } else if (!g_animating && now >= g_deadline) {
                // 30 minutes are up: the card above the tray icon shows drops falling into the cup.
                if (g_reminding) {                      // (clear a glow left over from older builds)
                    g_reminding = false;
                    KillTimer(g_main, TIMER_GLOW);
                }
                StartDropCard();                        // repeats until Space / a left click
            }
            // Explorer may still be starting when the app launches at logon, and an elevated window
            // does not receive Explorer's TaskbarCreated broadcast, so watch the icon ourselves.
            {
                static ULONGLONG lastTrayCheck;
                static int trayMissing;
                if (now - lastTrayCheck >= 10000) {        // safety net only: TaskbarCreated covers restarts
                    lastTrayCheck = now;
                    bool present = false;
                    if (g_trayAdded) {
                        RECT ir;
                        present = TrayIconRect(&ir);
                    }
                    if (!present) {
                        if (!g_trayAdded || ++trayMissing >= 2) {
                            trayMissing = 0;
                            AddTrayIcon();
                            if (g_trayAdded) UpdateCounter(true);
                        }
                    } else {
                        trayMissing = 0;
                    }
                }
            }
            if (RefreshScale()) {                       // the tray moved to a monitor with another DPI
                UpdateCounter(true);
                PlaceMonitor();
            }
            UpdateCounter(false);
            static ULONGLONG lastMon;
            if (now - lastMon >= 500) {                     // the taskbar does not move that often
                lastMon = now;
                PlaceMonitor();
            }
        } else if (w == TIMER_ANIM) {
            RenderDropCardFrame();
        } else if (w == TIMER_BREATH) {
            RenderBreathing();
        } else if (w == TIMER_TRAYCLICK) {
            KillTimer(h, TIMER_TRAYCLICK);                 // no double click followed
            if (g_animating || g_reminding) {               // a left click says "I drank"
                if (g_animating) StopDropCard();
                g_reminding = false;
                KillTimer(g_main, TIMER_GLOW);
                AddGlass();
                g_deadline = GetTickCount64() + IntervalMs();
                UpdateCounter(true);
            }
            ShowCountPanel();
        } else if (w == TIMER_AOT_FOLLOW) {
            AotUpdateBorder();
        } else if (w == TIMER_GLOW) {
            if (!g_reminding) { KillTimer(h, TIMER_GLOW); return 0; }
            g_glowPhase += 0.16f;
            if (g_glowPhase > 100.0f) g_glowPhase -= 100.0f;
            UpdateCounter(true);                            // repaint the icon with the new phase
        } else if (w == TIMER_COUNT) {
            HideCountPanel();
        } else if (w == TIMER_NET) {
            RenderNet();
        }
        return 0;
    case WM_HOTKEY:
        if (w == AOT_HK_ID) AotToggle();
        else if (w == DRANK_HK_ID) DrinkNow();
        else if (w == DND_HK_ID) ToggleDnd();
        return 0;
    case WM_APP_AOT_UPDATE:
        if (g_aotCapturing) {
            AotPendingFromLive();
            AotValidate(g_aotPendMods, g_aotPendKey);
            RenderAotCapture();
        }
        return 0;
    case WM_APP_AOT_MOVED:                     // a pinned window moved (coalesced)
        AotUpdateBorder();
        return 0;
    case WM_APP_AOT_CANCEL:
        HideAotCapture();
        return 0;
    case WM_APP_STATS:
        RenderMonitor();
        return 0;
    case WM_APP_SPACE:
        if (g_animating) {                      // stop the drop; the next 30 minutes start now
            StopDropCard();
            g_deadline = GetTickCount64() + IntervalMs();
            AddGlass();                         // one more glass for today
            UpdateCounter(true);
        } else if (g_breathActive) {
            StopBreathing();
        }
        return 0;
    case WM_APP_TRAY:
        // Left click: today's glasses. Double click: breathing exercise picker.
        // Right click: the menu. A single click waits to see whether a double click follows.
        switch (l) {
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            KillTimer(h, TIMER_TRAYCLICK);
            ShowTrayMenu();
            break;
        case WM_LBUTTONDBLCLK:
            KillTimer(h, TIMER_TRAYCLICK);
            g_noSingleClickUntil = GetTickCount64() + GetDoubleClickTime();
            HideCountPanel();
            ShowBreathChooser();
            break;
        case WM_LBUTTONUP:
        case NIN_SELECT:
        case NIN_KEYSELECT:
            if (g_animating) break;            // the reminder card is up: Space answers it
            if (GetTickCount64() >= g_noSingleClickUntil)
                SetTimer(h, TIMER_TRAYCLICK, GetDoubleClickTime(), nullptr);
            break;
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case ID_DRANK_NOW:                  // one more glass, and the 30-minute cycle starts over
            DrinkNow();
            break;
        case ID_SC_AOT:   ShowShortcutCapture(SC_AOT); break;
        case ID_SC_DRANK: ShowShortcutCapture(SC_DRANK); break;
        case ID_SC_DND:   ShowShortcutCapture(SC_DND); break;
        case ID_AUTOSTART: SetAutostart(!AutostartEnabled()); break;
        case ID_DND_TOGGLE: ToggleDnd(); break;
        case ID_EXIT:      DestroyWindow(h); break;
        case ID_MON_LEFT:
        case ID_MON_RIGHT:
            g_monRight = LOWORD(w) == ID_MON_RIGHT;
            SetSetting(L"MonitorSide", g_monRight ? 1 : 0);
            PlaceMonitor();
            RenderMonitor();
            break;
        }
        return 0;
    case WM_DPICHANGED:
        return 0;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
        if (RefreshScale()) UpdateCounter(true);
        else UpdateCounter(false);
        PlaceMonitor();
        return 0;
    case WM_QUERYENDSESSION:
        DewLog(L"system is shutting down / logging off");
        return TRUE;
    case WM_ENDSESSION:
        if (!w) return 0;                       // logoff cancelled: keep running
        StopBreathing();
        HideCountPanel();
        DestroyMonitor();
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    case WM_DESTROY:
        AotUnpin();               // never leave a window stuck on top
        StopBreathing();
        HideCountPanel();
        DestroyMonitor();         // remove our window from the taskbar
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// The app used to be called Start2003 (and DiamondDrop before that): carry the settings,
// the autostart entry and the scheduled task over to the new name, then drop the old ones.
static void MigrateOldName() {
    // ---- settings: copy every value if the new key is still empty ----
    HKEY newKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SETTINGS_KEY, 0, nullptr, 0, KEY_READ | KEY_WRITE,
                        nullptr, &newKey, nullptr) == ERROR_SUCCESS) {
        DWORD values = 0;
        RegQueryInfoKeyW(newKey, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
        if (values == 0) {
            HKEY oldKey = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, OLD_SETTINGS_KEY, 0, KEY_READ, &oldKey) == ERROR_SUCCESS) {
                wchar_t name[128];
                DWORD nameLen = 0, type = 0, data = 0, dataLen = sizeof(data);
                for (DWORD i = 0;; ++i) {
                    nameLen = ARRAYSIZE(name);
                    dataLen = sizeof(data);
                    if (RegEnumValueW(oldKey, i, name, &nameLen, nullptr, &type, (BYTE*)&data, &dataLen) != ERROR_SUCCESS)
                        break;
                    if (type == REG_DWORD) RegSetValueExW(newKey, name, 0, REG_DWORD, (const BYTE*)&data, sizeof(data));
                }
                RegCloseKey(oldKey);
            }
        }
        RegCloseKey(newKey);
    }

    // ---- autostart: old Run-key entries become the "Dewdrop" scheduled task ----
    {
        const wchar_t* oldValues[] = { OLD_RUN_VALUE, OLDER_RUN_VALUE, OLDEST_RUN_VALUE };
        HKEY k;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_READ | KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
            bool had = false;
            for (const wchar_t* v : oldValues) {
                if (RegQueryValueExW(k, v, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
                    RegDeleteValueW(k, v);
                    had = true;
                }
            }
            RegCloseKey(k);
            if (had) SetAutostart(true);
        }
    }

    // ---- scheduled tasks from the old names ----
    for (const wchar_t* oldTask : { OLD_TASK_NAME, OLDER_TASK_NAME }) {
        wchar_t query[128];
        swprintf(query, ARRAYSIZE(query), L"/Query /TN \"%ls\"", oldTask);
        if (RunHidden(query) == 0) {
            wchar_t del[128];
            swprintf(del, ARRAYSIZE(del), L"/Delete /TN \"%ls\" /F", oldTask);
            RunHidden(del);
            SetAutostart(true);                 // recreate it under the new name
        }
    }
}

static void EnableDpiAwareness() {
    typedef BOOL(WINAPI * SetCtxFn)(HANDLE);
    SetCtxFn fn = (SetCtxFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
    if (!fn || !fn((HANDLE)(LONG_PTR)-4)) SetProcessDPIAware();   // -4 = PER_MONITOR_AWARE_V2
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    g_inst = inst;
    if (__argc >= 3 && wcscmp(__wargv[1], L"--aot-guard") == 0) {
        RunAotGuard((DWORD)wcstoul(__wargv[2], nullptr, 10));
        return 0;                                   // the helper exits right after the cleanup
    }
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\Dewdrop_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        DewLog(L"second instance started, exiting quietly");
        return 0;
    }
    SetUnhandledExceptionFilter(DewCrashFilter);
    LogStartup(L"logon/desktop start");

    MigrateOldName();
    if (RunKeyPresent()) SetAutostart(true);   // move the old autostart entry to the scheduled task
    EnsureTaskPowerSettings();                 // never let Task Scheduler stop us on battery power
    EnableDpiAwareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    InitializeCriticalSection(&g_statsLock);

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2d)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&g_dw))) {
        MessageBoxW(nullptr, L"Direct2D / DirectWrite is not available.", L"Dewdrop", MB_ICONERROR);
        return 1;
    }

    RefreshScale();                                   // DPI of the monitor the tray lives on

    g_icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, 0);
    if (!g_icon) g_icon = MakeIcon(32, [](Surface& s) {
        DrawMugShape(s.rt, s.br, 0.0f, 0.5f, 32.0f, 30.0f, 0.62f, true, false, false);
        DrawMugOutline(s.rt, s.br, 0.0f, 0.5f, 32.0f, 30.0f, D2D1::ColorF(0.12f, 0.16f, 0.22f, 0.90f), 1.4f, false);
    });

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = OverlayProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"DewdropOverlay";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    wc.lpfnWndProc = MonitorProc;
    wc.lpszClassName = L"DewdropMonitor";
    RegisterClassExW(&wc);

    wc.lpfnWndProc = BreathProc;
    wc.lpszClassName = L"DewdropBreath";
    wc.hIcon = g_icon;
    wc.hIconSm = g_icon;
    RegisterClassExW(&wc);

    wc.lpfnWndProc = ChooseProc;
    wc.lpszClassName = L"DewdropChoose";
    wc.hIcon = g_icon;
    wc.hIconSm = g_icon;
    RegisterClassExW(&wc);

    wc.lpfnWndProc = NetProc;
    wc.style = CS_DBLCLKS;                          // rows react to double clicks now
    wc.lpszClassName = L"DewdropNet";
    wc.hIcon = g_icon;
    wc.hIconSm = g_icon;
    RegisterClassExW(&wc);

    wc.style = 0;
    wc.lpfnWndProc = TrayMenuProc;
    wc.lpszClassName = L"DewdropTrayMenu";
    RegisterClassExW(&wc);

    wc.lpfnWndProc = MainProc;
    wc.lpszClassName = L"DewdropMain";
    wc.hIcon = g_icon;
    wc.hIconSm = g_icon;
    RegisterClassExW(&wc);

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_main = CreateWindowExW(WS_EX_TOOLWINDOW, L"DewdropMain", L"Dewdrop", WS_POPUP,
                             0, 0, 0, 0, nullptr, nullptr, inst, nullptr);

    g_countWnd   = MakeOverlay();                  // click-through panel above the tray icon
    g_countSurf.hwnd   = g_countWnd;
    {   // "Activation shortcut" card (tray menu)
        WNDCLASSEXW cw{sizeof(cw)};
        cw.lpfnWndProc = AotCaptureProc;
        cw.hInstance = inst;
        cw.lpszClassName = L"DewdropAotCapture";
        cw.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassExW(&cw);
        g_aotCapWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"DewdropAotCapture",
                                        L"Dewdrop", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
        g_aotCapSurf.hwnd = g_aotCapWnd;
    }

    g_breathWnd  = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                   L"DewdropBreath",
                                   L"Breathing exercise", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr);

    g_deadline = GetTickCount64() + IntervalMs();
    LoadDndSettings();
    ShortcutsLoad();
    LoadDayCount();
    AddTrayIcon();
    UpdateCounter(true);
    g_monRight = GetSetting(L"MonitorSide", 0) == 1;
    ShortcutsRegisterAll();
    g_aotLocEventHook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                                        AotLocEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_aotFgEventHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                       AotLocEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_aotDestroyHook = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_DESTROY, nullptr,
                                       AotLocEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_samplerThread = CreateThread(nullptr, 0, SamplerThread, nullptr, 0, nullptr);
    SetTimer(g_main, TIMER_TICK, 250, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    LogExit(L"normal shutdown");
    if (g_keyHook) UnhookWindowsHookEx(g_keyHook);
    if (g_aotLocEventHook) UnhookWinEvent(g_aotLocEventHook);
    if (g_aotFgEventHook) UnhookWinEvent(g_aotFgEventHook);
    if (g_aotDestroyHook) UnhookWinEvent(g_aotDestroyHook);
    ShortcutsUnregisterAll();
    AotUnpin();                                     // release pins + hide the frames
    g_aotCapSurf.release();
    g_water.release();
    ReleaseDrawCaches();
    g_breathSurf.release();
    g_countSurf.release();
    g_netSurf.release();
    InterlockedExchange(&g_samplerStop, 1);
    if (g_samplerThread) { WaitForSingleObject(g_samplerThread, 3000); CloseHandle(g_samplerThread); }
    DestroyMonitor();
    SafeRelease(g_dw);
    SafeRelease(g_d2d);
    if (g_icon) DestroyIcon(g_icon);
    if (g_trayIcon) DestroyIcon(g_trayIcon);
    CoUninitialize();
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return 0;
}
