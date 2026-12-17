// =============================================================================
// Dewdrop — always on top: pin list, frames, hotkey, watchdog, settings
//     src/72_aot.cpp   (own translation unit; interface in src/dewdrop_api.h)
//
// Up to four windows can be pinned at once; each one gets its own frame window and
// its own colour, in pin order: green, blue, red, white.
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// 📌 Always on top (PowerToys style)
//    Win+Ctrl+T pins the window in front; a green frame follows it.
//    Tray menu: Always on Top  ->  the shortcut card.
// ----------------------------------------------------------------------------
static const int AOT_MAX_PINS = 4;
static const D2D1_COLOR_F AOT_COLORS[AOT_MAX_PINS] = {
    D2D1::ColorF(0.13f, 0.85f, 0.32f, 1.0f),   // green
    D2D1::ColorF(0.25f, 0.55f, 1.00f, 1.0f),   // blue
    D2D1::ColorF(0.92f, 0.25f, 0.28f, 1.0f),   // red
    D2D1::ColorF(1.00f, 1.00f, 1.00f, 1.0f),   // white
};

// One pin: the window, the identity we saw when pinning it (HWNDs are recycled, so
// the process id and class name are checked again before every update) and its frame.
struct AotPinEntry {
    HWND      hwnd = nullptr;
    DWORD     pid = 0;
    wchar_t   cls[64] = {};
    HWND      border = nullptr;      // this pin's layered frame window
    Surface   surf;                  // frame bitmap, grown but never shrunk (C3)
    RECT      last = {};             // frame rect that is on screen
    bool      drawn = false;
    int       drawnGen = 0;          // surface generation the frame was drawn into
    int       lostTopmost = 0;       // how often the target dropped WS_EX_TOPMOST
    ULONGLONG awaitTopmost = 0;      // ignore the flag until the posted z-order change lands
    ULONGLONG seq = 0;               // pin order, the oldest one is evicted first
};
static AotPinEntry g_pins[AOT_MAX_PINS];
static ULONGLONG   g_pinSeq;

static DWORD g_scMods[SC_COUNT];
static UINT  g_scKey[SC_COUNT];
static bool  g_scOk[SC_COUNT];
static const wchar_t* g_scNames[SC_COUNT] = { L"Always on Top", L"Drinked water", L"Don't disturb" };
static const wchar_t* g_scStems[SC_COUNT] = { L"Aot", L"Drank", L"Dnd" };
static const UINT g_scHkId[SC_COUNT] = { AOT_HK_ID, DRANK_HK_ID, DND_HK_ID };
static UINT        g_aotInterval = 250;   // current follow timer interval
static ULONGLONG   g_aotLastMove;         // when a target last moved
HWINEVENTHOOK g_aotLocEventHook;
HWINEVENTHOOK g_aotFgEventHook;      // activation: the frame has to go above the window again
HWINEVENTHOOK g_aotDestroyHook;      // the pinned window closed: drop the frame at once
HWND g_aotCapWnd;              // the Activation shortcut card

static void AotHideBorder();
static void AotRenderBorder(int slot);
static void AotRaiseBorder(int slot);
static void AotClearSlot(int slot, bool releaseTopmost);
static void AotSavePinList();

// ---- helpers ----------------------------------------------------------------
static int AotSlotOf(HWND w) {
    for (int i = 0; i < AOT_MAX_PINS; ++i)
        if (g_pins[i].hwnd && g_pins[i].hwnd == w) return i;
    return -1;
}

static int AotPinCount() {
    int n = 0;
    for (int i = 0; i < AOT_MAX_PINS; ++i) if (g_pins[i].hwnd) ++n;
    return n;
}

static DWORD AotThreadPid(HWND h) {
    DWORD pid = 0;
    if (h) GetWindowThreadProcessId(h, &pid);
    return pid;
}

static bool AotSameWindow(const AotPinEntry& p) {
    if (!p.hwnd || !IsWindow(p.hwnd)) return false;
    if (AotThreadPid(p.hwnd) != p.pid) return false;        // the HWND now belongs to someone else
    wchar_t cls[64] = {};
    GetClassNameW(p.hwnd, cls, ARRAYSIZE(cls) - 1);
    return !wcscmp(cls, p.cls);
}

void CALLBACK AotLocEvent(HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG, LONG, DWORD, DWORD) {
    // Runs on whichever thread produced the event: never draw here, just wake the UI
    // thread. Many events arrive per frame while a window is dragged, so they coalesce.
    if (!hwnd) return;
    if (ev == EVENT_OBJECT_DESTROY) {
        // The window is gone; waiting for the follow timer made the frame linger.
        int slot = AotSlotOf(hwnd);
        if (slot >= 0) {
            if (g_pins[slot].border) ShowWindow(g_pins[slot].border, SW_HIDE);
            AotClearSlot(slot, false);
            AotSavePinList();
            PostMessageW(g_main, WM_APP_AOT_MOVED, 0, 0);
        }
        return;
    }
    if (ev == EVENT_SYSTEM_FOREGROUND) {
        // Activating a topmost window raises it above our frame; ask for a re-raise.
        for (int i = 0; i < AOT_MAX_PINS; ++i) {
            HWND target = g_pins[i].hwnd;
            if (!target) continue;
            if (hwnd == target || GetAncestor(hwnd, GA_ROOT) == target) {
                AotRaiseBorder(i);                       // synchronous: no dark flash
                PostMessageW(g_main, WM_APP_AOT_MOVED, 0, 0);
                return;
            }
        }
        return;
    }
    if (ev != EVENT_OBJECT_LOCATIONCHANGE) return;
    if (AotSlotOf(hwnd) < 0) return;
    PostMessageW(g_main, WM_APP_AOT_MOVED, 0, 0);
}

bool AotIsOurWindow(HWND h) {
    if (h == g_main || h == g_monWnd || h == g_countWnd || h == g_netWnd ||
        h == g_chooseWnd || h == g_breathWnd || h == g_aotCapWnd) return true;
    for (int i = 0; i < AOT_MAX_PINS; ++i) if (h && h == g_pins[i].border) return true;
    return false;
}

// "Game Mode" here means a full-screen game or a busy/presenting session.
static bool AotGameLike() { return GameModeActive(); }

// The window under the pointer: this is what the shortcut pins, so it works without
// bringing the target to the front first. WindowFromPoint ignores our frames
// (WS_EX_TRANSPARENT), and the root ancestor turns a client/child hit into a frame.
static bool AotIsShellWindow(const wchar_t* cls) {
    return !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") ||
           !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd");
}

static bool AotPinCandidate(HWND w) {
    if (!w || AotIsOurWindow(w)) return false;
    HWND root = GetAncestor(w, GA_ROOT);
    if (!root || AotIsOurWindow(root)) return false;
    if (!IsWindowVisible(root) || IsIconic(root)) return false;
    if (GetWindowLongW(root, GWL_STYLE) & WS_CHILD) return false;
    wchar_t cls[64] = {};
    GetClassNameW(root, cls, ARRAYSIZE(cls) - 1);
    return !AotIsShellWindow(cls);
}

HWND AotWindowUnderCursor() {
    POINT pt{};
    if (!GetCursorPos(&pt)) return nullptr;
    HWND hit = WindowFromPoint(pt);
    if (!hit || !AotPinCandidate(hit)) return nullptr;
    return GetAncestor(hit, GA_ROOT);
}

HWND AotTargetWindow() {
    HWND fg = GetForegroundWindow();
    if (!fg || AotIsOurWindow(fg)) return nullptr;
    HWND root = GetAncestor(fg, GA_ROOT);
    if (!root || AotIsOurWindow(root)) return nullptr;
    if (!IsWindowVisible(root) || IsIconic(root)) return nullptr;
    if (!AotPinCandidate(fg)) return nullptr;
    return root;
}

// ---- hotkey -----------------------------------------------------------------
DWORD ShortcutMods(int id) { return (id >= 0 && id < SC_COUNT) ? g_scMods[id] : 0; }
UINT  ShortcutKey(int id)  { return (id >= 0 && id < SC_COUNT) ? g_scKey[id] : 0; }
const wchar_t* ShortcutName(int id) { return (id >= 0 && id < SC_COUNT) ? g_scNames[id] : L""; }
DWORD ShortcutDefaultMods(int id) { (void)id; return AOT_DEF_MODS; }
UINT  ShortcutDefaultKey(int id) {
    return id == SC_AOT ? AOT_DEF_KEY : (id == SC_DRANK ? DRANK_DEF_KEY : DND_DEF_KEY);
}
std::wstring ShortcutText(int id) {
    std::wstring out;
    DWORD mods = ShortcutMods(id);
    UINT key = ShortcutKey(id);
    if (!mods || !key) return L"";
    if (mods & MOD_WIN) out += L"Win+";
    if (mods & MOD_CONTROL) out += L"Ctrl+";
    if (mods & MOD_ALT) out += L"Alt+";
    if (mods & MOD_SHIFT) out += L"Shift+";
    out += AotKeyName2(key);
    return out;
}
void ShortcutSet(int id, DWORD mods, UINT key) {
    if (id < 0 || id >= SC_COUNT) return;
    g_scMods[id] = mods;
    g_scKey[id] = key;
}
bool ShortcutRegisterOne(int id) {
    if (id < 0 || id >= SC_COUNT) return false;
    if (g_scOk[id]) { UnregisterHotKey(g_main, g_scHkId[id]); g_scOk[id] = false; }
    if (!g_scMods[id] || !g_scKey[id]) return false;    // cleared: nothing to register
    g_scOk[id] = RegisterHotKey(g_main, g_scHkId[id], g_scMods[id] | MOD_NOREPEAT, g_scKey[id]) != FALSE;
    if (!g_scOk[id])
        DewLog(L"shortcut %ls (%ls) could not be registered (error %lu)",
               ShortcutText(id).c_str(), ShortcutName(id), GetLastError());
    return g_scOk[id];
}
void ShortcutsRegisterAll() {
    for (int i = 0; i < SC_COUNT; ++i) ShortcutRegisterOne(i);
}
void ShortcutsUnregisterAll() {
    for (int i = 0; i < SC_COUNT; ++i)
        if (g_scOk[i]) { UnregisterHotKey(g_main, g_scHkId[i]); g_scOk[i] = false; }
}

// ---- frames -----------------------------------------------------------------
// While a window is moving the frames have to follow at screen rate; once nothing
// moves the timer backs off so an idle pin costs nothing.
static void AotSetFollowInterval(UINT ms) {
    if (g_aotInterval == ms) return;
    g_aotInterval = ms;
    SetTimer(g_main, TIMER_AOT_FOLLOW, ms, nullptr);
}

static void AotHideBorder() {
    for (int i = 0; i < AOT_MAX_PINS; ++i) {
        AotPinEntry& p = g_pins[i];
        if (p.border) ShowWindow(p.border, SW_HIDE);
        p.drawn = false;
    }
}

// Visible frame of the window: the DWM bounds exclude the invisible resize border,
// so the frame sits exactly on the pixels the user sees.
void AotTargetRect(HWND w, RECT* rc) {
    if (!w || !IsWindow(w)) { SetRectEmpty(rc); return; }
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) || IsRectEmpty(&r))
        GetWindowRect(w, &r);
    *rc = r;
}

// The frame is drawn for the target's own monitor, so a "1 px" gap means one
// device-independent pixel: 1 at 100 %, 1 at 125 %, 2 at 150 %, and so on.
float AotTargetScale(HWND w) {
    typedef UINT(WINAPI * DpiForWindowFn)(HWND);
    static DpiForWindowFn fn = []() -> DpiForWindowFn {
        HMODULE u = GetModuleHandleW(L"user32.dll");
        return u ? (DpiForWindowFn)GetProcAddress(u, "GetDpiForWindow") : nullptr;
    }();
    UINT dpi = 96;
    if (fn && w && IsWindow(w)) {
        UINT d = fn(w);
        if (d >= 48 && d <= 960) dpi = d;
    }
    return (float)dpi / 96.0f;
}

// Four rounded corners, always. Guessing per window kind (UWP vs classic) never matched
// every app, so the frame simply uses the same radius on all four corners; AotCorners can
// still force another shape (1 top only, 3 square).
static void AotCornerRadii(HWND w, float ts, float* radTop, float* radBottom) {
    DWORD mode = GetSetting(L"AotCorners", 2);        // 0/2 all four, 1 top only, 3 square
    float r = 8.0f * ts;
    (void)w;
    *radTop = (mode == 3) ? 0.0f : r;
    *radBottom = (mode == 1 || mode == 3) ? 0.0f : r;
}

int AotGapPx(HWND w) {
    // Exactly one line of air: the stroke then sits right outside the visible frame with
    // no gap and no overlap (the stroke is centred half a line inside the inflated rect).
    float line = std::max(2.0f, 2.0f * AotTargetScale(w));
    int gap = (int)(line + 0.5f) - 1;          // bias inwards: a gap is worse than a 1 px overlap
    return gap < 1 ? 1 : gap;
}

// A borderless window that covers the whole monitor (a video player, a game in
// borderless mode): the frame would sit on top of the picture, so it is hidden.
// A normal maximised window is NOT fullscreen: it keeps the frame, clamped inside
// the monitor so all four sides stay visible.
static bool AotIsBorderlessFullscreen(HWND w) {
    if (!w || IsZoomed(w)) return false;
    HMONITOR mon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfoW(mon, &mi)) return false;
    RECT rc{};
    AotTargetRect(w, &rc);
    return rc.left <= mi.rcMonitor.left && rc.top <= mi.rcMonitor.top &&
           rc.right >= mi.rcMonitor.right && rc.bottom >= mi.rcMonitor.bottom;
}

// Maximised windows report the monitor as their frame; keep the line on screen.
static RECT AotClampToMonitor(HWND w, RECT rc, int gap) {
    HMONITOR mon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfoW(mon, &mi)) return rc;
    if (rc.left < mi.rcMonitor.left) rc.left = mi.rcMonitor.left + gap;
    if (rc.top < mi.rcMonitor.top) rc.top = mi.rcMonitor.top + gap;
    if (rc.right > mi.rcMonitor.right) rc.right = mi.rcMonitor.right - gap;
    if (rc.bottom > mi.rcMonitor.bottom) rc.bottom = mi.rcMonitor.bottom - gap;
    return rc;
}

// Activation raises the target within the topmost band, which puts its drop shadow
// over our frame (the green looks darker until the frame is raised again). This is
// called from the foreground event and from every follow tick while it is active.
static void AotRaiseBorder(int slot) {
    AotPinEntry& p = g_pins[slot];
    if (!p.border || !p.drawn) return;
    SetWindowPos(p.border, HWND_TOPMOST, p.last.left, p.last.top,
                 p.last.right - p.last.left, p.last.bottom - p.last.top, SWP_NOACTIVATE);
}

static void AotRenderBorder(int slot) {
    AotPinEntry& p = g_pins[slot];
    if (!p.hwnd || !IsWindow(p.hwnd)) return;
    if (!p.border) {
        p.border = MakeOverlay();                      // created on the first pin of this slot
        if (!p.border) return;
        p.surf.hwnd = p.border;                        // without this the first UpdateLayeredWindow
    }                                                  // has no target window and no frame appears
    RECT rc{};
    AotTargetRect(p.hwnd, &rc);
    int gap = AotGapPx(p.hwnd);
    InflateRect(&rc, gap, gap);                        // one DIP of air around the window
    if (IsZoomed(p.hwnd)) rc = AotClampToMonitor(p.hwnd, rc, gap);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w < 8 || h < 8) return;

    if (p.drawn && p.drawnGen == p.surf.gen && IsWindowVisible(p.border)) {
        if (EqualRect(&p.last, &rc)) return;           // already in the right place
        // A moved-in-place window can jitter by a pixel when it is activated; redrawing
        // for that shows a one-frame flash, so the change has to be worth it.
        int dx = abs(rc.left - p.last.left) + abs(rc.right - p.last.right);
        int dy = abs(rc.top - p.last.top) + abs(rc.bottom - p.last.bottom);
        bool idle = GetTickCount64() - g_aotLastMove > 300;
        if (idle && dx <= 2 && dy <= 2) return;
    }
    g_aotLastMove = GetTickCount64();
    AotSetFollowInterval(24);                          // moving: ~40 fps is plenty for an outline

    Surface& s = p.surf;
    // C3: grow the bitmap but never shrink it, so dragging/resizing does not recreate
    // the DC render target; UpdateLayeredWindow only shows the needed part.
    int needW = w > s.w ? w : s.w, needH = h > s.h ? h : s.h;
    if (!s.ensure(needW, needH)) return;

    float ts = AotTargetScale(p.hwnd);                 // thickness follows the target's monitor
    float line = std::max(2.0f, 3.0f * ts);            // 3 px
    float radTop = 0, radBottom = 0;
    AotCornerRadii(p.hwnd, ts, &radTop, &radBottom);
    const float lim = std::min(w, h) * 0.25f;
    radTop = std::min(radTop, lim);
    radBottom = std::min(radBottom, lim);
    D2D1_COLOR_F col = AOT_COLORS[slot];
    s.begin();
    // The frame follows the window outline: all four corners rounded (or square).
    // The polygon is walked clockwise from the left edge, so every arc ends exactly
    // where the next straight segment starts: an earlier version started at the
    // bottom-left corner and left a little hook outside it.
    const float inset = line * 0.5f;
    D2D1_RECT_F r = D2D1::RectF(inset, inset, w - inset, h - inset);
    ID2D1PathGeometry* path = nullptr;
    if (SUCCEEDED(g_d2d->CreatePathGeometry(&path))) {
        ID2D1GeometrySink* k = nullptr;
        if (SUCCEEDED(path->Open(&k))) {
            auto arc = [&](D2D1_POINT_2F to, float rad) {
                k->AddArc(D2D1::ArcSegment(to, D2D1::SizeF(rad, rad), 0.0f,
                                           D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            };
            k->BeginFigure(D2D1::Point2F(r.left, r.bottom - radBottom), D2D1_FIGURE_BEGIN_HOLLOW);
            k->AddLine(D2D1::Point2F(r.left, r.top + radTop));                  // left edge
            if (radTop > 0.5f) arc(D2D1::Point2F(r.left + radTop, r.top), radTop);
            k->AddLine(D2D1::Point2F(r.right - radTop, r.top));                  // top edge
            if (radTop > 0.5f) arc(D2D1::Point2F(r.right, r.top + radTop), radTop);
            k->AddLine(D2D1::Point2F(r.right, r.bottom - radBottom));            // right edge
            if (radBottom > 0.5f) arc(D2D1::Point2F(r.right - radBottom, r.bottom), radBottom);
            k->AddLine(D2D1::Point2F(r.left + radBottom, r.bottom));             // bottom edge
            if (radBottom > 0.5f) arc(D2D1::Point2F(r.left, r.bottom - radBottom), radBottom);
            k->EndFigure(D2D1_FIGURE_END_CLOSED);
            k->Close();
            k->Release();
            s.br->SetColor(col);
            s.rt->DrawGeometry(path, s.br, line);
        }
        SafeRelease(path);
    }
    if (!s.end()) return;
    SetWindowPos(p.border, HWND_TOPMOST, 0, 0, 0, 0,          // z-order only
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    s.present(rc.left, rc.top, w, h);                        // position + size + pixels, atomically
    p.last = rc;                                             // only a presented frame counts
    p.drawn = true;
    p.drawnGen = s.gen;
    if (!IsWindowVisible(p.border)) ShowWindow(p.border, SW_SHOWNOACTIVATE);
}

// ---- pin / unpin ------------------------------------------------------------
// A pinned window keeps WS_EX_TOPMOST even if this process dies, and the frame windows
// go away with us: the windows would stay on top with no way to switch the feature off.
// So a tiny helper ("Dewdrop.exe --aot-guard <pid>") watches our process handle and, when we
// are gone (killed included), clears the topmost flag of everything we had pinned.
static void AotSavePinList() {
    wchar_t buf[128] = L"";
    size_t used = 0;
    for (int i = 0; i < AOT_MAX_PINS; ++i) {
        if (!g_pins[i].hwnd) continue;
        if (used + 24 >= ARRAYSIZE(buf)) break;            // room for ",0x" + 16 hex digits
        int n = swprintf(buf + used, ARRAYSIZE(buf) - used, used ? L",0x%llX" : L"0x%llX",
                         (unsigned long long)(uintptr_t)g_pins[i].hwnd);
        if (n < 0) break;
        used += (size_t)n;
    }
    SetStrSetting(L"AotPins", buf);
}

void RunAotGuard(DWORD parentPid) {
    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
    if (parent) {
        WaitForSingleObject(parent, INFINITE);
        CloseHandle(parent);
    }
    wchar_t list[512] = L"";
    DWORD sz = sizeof(list);
    if (RegGetValueW(HKEY_CURRENT_USER, SETTINGS_KEY, L"AotPins", RRF_RT_REG_SZ, nullptr, list, &sz) == ERROR_SUCCESS) {
        wchar_t* ctx = nullptr;
        for (wchar_t* tok = wcstok(list, L",", &ctx); tok; tok = wcstok(nullptr, L",", &ctx)) {
            HWND w = (HWND)(uintptr_t)wcstoull(tok, nullptr, 0);
            if (w && IsWindow(w))
                SetWindowPos(w, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
    }
    SetStrSetting(L"AotPins", L"");
}

static DWORD g_aotGuardPid = 0;

// Starting the helper is the only expensive step of a pin: an elevated child goes
// through the AppInfo service, which can take a few hundred milliseconds. It must
// never run on the UI thread, otherwise the first press of the shortcut feels stuck.
static DWORD WINAPI AotGuardThread(void*) {
    wchar_t exe[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return 0;
    wchar_t cmd[MAX_PATH + 64];
    swprintf(cmd, ARRAYSIZE(cmd), L"\"%ls\" --aot-guard %lu", exe, GetCurrentProcessId());
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION piProc{};
    if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &piProc)) {
        g_aotGuardPid = piProc.dwProcessId;
        CloseHandle(piProc.hThread);
        CloseHandle(piProc.hProcess);
    } else {
        DewLog(L"aot: watchdog could not start (error %lu)", GetLastError());
    }
    return 0;
}

void AotGuardStart() {
    if (g_aotGuardPid) return;
    g_aotGuardPid = (DWORD)-1;                        // one attempt per run
    HANDLE t = CreateThread(nullptr, 0, AotGuardThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

// AotDropSlot resets the entry; a border window is a cheap reusable resource, so the
// slot keeps it and only the pin state is cleared.
static void AotClearSlot(int slot, bool releaseTopmost) {
    AotPinEntry& p = g_pins[slot];
    if (releaseTopmost && p.hwnd && IsWindow(p.hwnd) &&
        (GetWindowLongW(p.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST))
        SetWindowPos(p.hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    if (p.border) ShowWindow(p.border, SW_HIDE);
    // The frame window and its bitmap stay with the slot: they are reused by the next
    // pin, so only the pin state is cleared.
    p.hwnd = nullptr;
    p.pid = 0;
    p.cls[0] = 0;
    p.drawn = false;
    p.drawnGen = 0;
    p.lostTopmost = 0;
    p.seq = 0;
    p.awaitTopmost = 0;
    SetRectEmpty(&p.last);
}

void AotUnpin() {                                      // release everything (used at exit)
    for (int i = 0; i < AOT_MAX_PINS; ++i) AotClearSlot(i, true);
    KillTimer(g_main, TIMER_AOT_FOLLOW);
    AotHideBorder();
    AotSavePinList();
}

static bool AotPin(HWND w, int* outSlot) {
    ULONGLONG t0 = GetTickCount64();
    if (outSlot) *outSlot = -1;
    if (!w || !IsWindow(w) || AotIsOurWindow(w)) return false;
    int existing = AotSlotOf(w);
    if (existing >= 0) { if (outSlot) *outSlot = existing; return true; }

    int slot = -1;
    for (int i = 0; i < AOT_MAX_PINS; ++i) if (!g_pins[i].hwnd) { slot = i; break; }
    if (slot < 0) {                                    // full: evict the oldest pin
        int oldest = 0;
        for (int i = 1; i < AOT_MAX_PINS; ++i)
            if (g_pins[i].seq < g_pins[oldest].seq) oldest = i;
        AotClearSlot(oldest, true);
        slot = oldest;
    }
    // SWP_ASYNCWINDOWPOS matters: a busy target thread would otherwise block our UI
    // thread (Windows shows the "working" cursor) for as long as that app takes to pump.
    if (!SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS)) {
        DWORD err = GetLastError();
        DewLog(L"aot: SetWindowPos(TOPMOST) failed for %p, error %lu", (void*)w, err);
        ShowTrayBalloon(L"Always on Top",
                        L"That window cannot be pinned. It belongs to a program that runs with higher rights.");
        return false;
    }
    AotPinEntry& p = g_pins[slot];
    p.hwnd = w;
    p.pid = AotThreadPid(w);
    GetClassNameW(w, p.cls, ARRAYSIZE(p.cls) - 1);
    p.seq = ++g_pinSeq;
    p.lostTopmost = 0;
    p.awaitTopmost = GetTickCount64();
    if (p.border) p.surf.hwnd = p.border;
    if (outSlot) *outSlot = slot;
    g_aotLastMove = GetTickCount64();
    AotSetFollowInterval(24);
    AotRenderBorder(slot);                             // the frame first: the press feels instant
    ULONGLONG done = GetTickCount64();
    wchar_t title[80] = L"";
    GetWindowTextW(w, title, ARRAYSIZE(title) - 1);
    DewLog(L"aot: pinned %p \"%ls\" (slot %d, %d/%d) in %llu ms", (void*)w, title, slot, AotPinCount(),
          AOT_MAX_PINS, (unsigned long long)(done - t0));
    AotSavePinList();
    AotGuardStart();                                   // helper process, on its own thread
    return true;
}

static void AotUnpinOne(HWND w) {
    int slot = AotSlotOf(w);
    if (slot < 0) return;
    DewLog(L"aot: unpinned %p", (void*)w);
    AotClearSlot(slot, true);
    AotSavePinList();
    if (!AotPinCount()) { KillTimer(g_main, TIMER_AOT_FOLLOW); g_aotInterval = 250; }
}

// ---- update loop -------------------------------------------------------------
void AotUpdateBorder() {
    int alive = 0;
    bool foregroundPin = false;
    for (int i = 0; i < AOT_MAX_PINS; ++i) {
        AotPinEntry& p = g_pins[i];
        if (!p.hwnd) continue;
        if (!AotSameWindow(p)) {                       // closed, or the HWND was recycled
            DewLog(L"aot: %p is gone (or reused), dropping slot %d", (void*)p.hwnd, i);
            AotClearSlot(i, false);
            AotSavePinList();
            continue;
        }
        ++alive;
        // The target may drop WS_EX_TOPMOST itself (some apps reset it when they switch
        // documents). Re-assert it, but stop fighting after a few tries and say so.
        ULONGLONG now = GetTickCount64();
        if (GetWindowLongW(p.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) {
            p.lostTopmost = 0;
            p.awaitTopmost = 0;
        } else if (p.awaitTopmost && now - p.awaitTopmost < 700) {
            // the request was posted moments ago (SWP_ASYNCWINDOWPOS): give it time
        } else if (++p.lostTopmost > 5) {
            DewLog(L"aot: %p keeps refusing the topmost flag, releasing it", (void*)p.hwnd);
            ShowTrayBalloon(L"Always on Top", L"That window keeps refusing to stay on top, so it was released.");
            AotClearSlot(i, false);
            AotSavePinList();
            continue;
        } else {
            p.awaitTopmost = GetTickCount64();
            SetWindowPos(p.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
        if (IsIconic(p.hwnd)) {                        // minimised: keep the pin, hide the frame
            if (p.border) ShowWindow(p.border, SW_HIDE);
            p.drawn = false;
            continue;
        }
        // Being activated raises a topmost window above our frame, so its shadow falls
        // on the stroke; keep raising the frame while the target holds the foreground.
        {
            HWND fg = GetForegroundWindow();
            if (fg && (fg == p.hwnd || GetAncestor(fg, GA_ROOT) == p.hwnd)) {
                AotRaiseBorder(i);
                foregroundPin = true;
            }
        }
        if (AotIsBorderlessFullscreen(p.hwnd)) {       // fullscreen video/game: no frame
            if (p.border) ShowWindow(p.border, SW_HIDE);
            p.drawn = false;
            continue;
        }
        AotRenderBorder(i);
    }
    if (!alive) { KillTimer(g_main, TIMER_AOT_FOLLOW); g_aotInterval = 250; return; }
    if (foregroundPin) { AotSetFollowInterval(16); return; }                  // keep it above
    if (GetTickCount64() - g_aotLastMove > 1000) AotSetFollowInterval(400);   // still: back off
}

void AotToggleFor(HWND target) {
    if (!target) return;
    if (AotSlotOf(target) >= 0) { AotUnpinOne(target); return; }
    if (AotGameLike()) {                               // never while a game is running
        ShowTrayBalloon(L"Always on Top", L"A game or full-screen session is running, so the window was not pinned.");
        return;
    }
    AotPin(target, nullptr);
}

void AotToggle() {
    HWND t = AotWindowUnderCursor();          // what the pointer points at wins
    if (!t) t = AotTargetWindow();            // pointer on the desktop/tray: use the focused window
    if (t) AotToggleFor(t);
}



// ---- settings ---------------------------------------------------------------
void ShortcutsSave() {
    for (int i = 0; i < SC_COUNT; ++i) {
        std::wstring mk = std::wstring(g_scStems[i]) + L"Mods";
        std::wstring kk = std::wstring(g_scStems[i]) + L"Key";
        SetSetting(mk.c_str(), (DWORD)g_scMods[i]);
        SetSetting(kk.c_str(), (DWORD)g_scKey[i]);
    }
}

void ShortcutsLoad() {
    bool changed = false;
    for (int i = 0; i < SC_COUNT; ++i) {
        std::wstring mk = std::wstring(g_scStems[i]) + L"Mods";
        std::wstring kk = std::wstring(g_scStems[i]) + L"Key";
        g_scMods[i] = (DWORD)GetSetting(mk.c_str(), (int)AOT_DEF_MODS);
        g_scKey[i] = (UINT)GetSetting(kk.c_str(), (int)ShortcutDefaultKey(i));
        if (i == SC_AOT && g_scMods[i] == (MOD_WIN | MOD_CONTROL) && g_scKey[i] == 'T') {  // old AOT default
            g_scMods[i] = AOT_DEF_MODS;
            g_scKey[i] = AOT_DEF_KEY;
            changed = true;
        }
        if (!g_scMods[i]) { g_scMods[i] = ShortcutDefaultMods(i); changed = true; }
        if (!g_scKey[i]) { g_scKey[i] = ShortcutDefaultKey(i); changed = true; }
    }
    // two actions must never share a shortcut (e.g. after manual registry edits)
    for (int i = 0; i < SC_COUNT; ++i)
        for (int j = 0; j < i; ++j)
            if (g_scMods[i] == g_scMods[j] && g_scKey[i] == g_scKey[j]) {
                g_scMods[i] = ShortcutDefaultMods(i);
                g_scKey[i] = ShortcutDefaultKey(i);
                changed = true;
                for (int k = 0; k < i; ++k)
                    if (g_scMods[k] == g_scMods[i] && g_scKey[k] == g_scKey[i]) {
                        g_scMods[i] = 0;              // both defaults clash: leave it unset
                        g_scKey[i] = 0;
                        break;
                    }
            }
    if (changed) ShortcutsSave();
}
