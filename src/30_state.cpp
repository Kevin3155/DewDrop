// =============================================================================
// Dewdrop — do not disturb, countdown, tray icon painting, UpdateTray/UpdateCounter
//     src/30_state.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// 🔕 Do not disturb: a single switch that freezes and resumes the countdown
// ----------------------------------------------------------------------------
void UpdateCounter(bool force);   // defined with the tray icon below
ULONGLONG IntervalMs();           // defined with the tray menu below

void LoadDndSettings() { g_reminderOff = GetSetting(L"ReminderOff", 0) != 0; }

// What Windows thinks the user is doing. The query is loaded at runtime (no SDK header needed).
// QUNS_* values come from <shellapi.h>. Only the locked state is used now: there is no automatic
// pause for games or full-screen apps any more, because a full-screen browser used to reset the count.
static int ShellNotificationState() {
    typedef HRESULT(WINAPI * Fn)(int*);
    static Fn fn = []() -> Fn {
        HMODULE h = GetModuleHandleW(L"shell32.dll");
        return h ? (Fn)GetProcAddress(h, "SHQueryUserNotificationState") : nullptr;
    }();
    static ULONGLONG last;
    static int cached = QUNS_ACCEPTS_NOTIFICATIONS;
    ULONGLONG now = GetTickCount64();
    if (!last || now - last > 1000) {
        last = now;
        int st = 0;
        cached = (fn && SUCCEEDED(fn(&st))) ? st : QUNS_ACCEPTS_NOTIFICATIONS;
    }
    return cached;
}

// Locked screen or screensaver: no drop is drawn, but the countdown keeps running, so the
// reminder is already due when the PC is unlocked again.
bool ShellLocked() { return ShellNotificationState() == QUNS_NOT_PRESENT; }

// A full-screen game or a busy/presenting session: the reminder steps aside by itself
// (the tray menu shows "Do not disturb" as set) and resumes when that state ends.
bool GameModeActive() {
    int st = ShellNotificationState();
    return st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_BUSY;
}

// ----------------------------------------------------------------------------
// Countdown
// ----------------------------------------------------------------------------
static void FormatRemaining(wchar_t* buf, size_t n) {
    LONGLONG rem = (LONGLONG)(g_deadline - GetTickCount64());
    if (rem < 0) rem = 0;
    LONGLONG secs = (rem + 999) / 1000;
    if (secs < 60) swprintf(buf, n, L"%lld s", secs);
    else           swprintf(buf, n, L"%lld min", secs / 60);
}

// Builds an HICON by drawing into a transparent Direct2D surface.
HICON MakeIcon(int size, const std::function<void(Surface&)>& draw) {
    // Creating a DC render target costs milliseconds and the tray icon is redrawn whenever
    // the countdown text changes: keep one surface and just clear it per draw.
    static Surface s;
    if (!s.ensure(size, size)) return nullptr;      // never a shared system icon: we DestroyIcon it
    s.begin();
    draw(s);
    s.end();
    GdiFlush();
    // Icons want straight (non-premultiplied) alpha.
    for (int i = 0; i < size * size; ++i) {
        BYTE* p = s.bits + i * 4;
        if (p[3] && p[3] < 255) {
            p[0] = (BYTE)std::min(255, p[0] * 255 / p[3]);
            p[1] = (BYTE)std::min(255, p[1] * 255 / p[3]);
            p[2] = (BYTE)std::min(255, p[2] * 255 / p[3]);
        }
    }
    SelectObject(s.dc, s.oldBmp);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = s.bmp;
    ii.hbmMask = mask;
    HICON ic = CreateIconIndirect(&ii);
    DeleteObject(mask);
    SelectObject(s.dc, s.bmp);
    s.release();
    return ic;                                      // nullptr on failure, the caller decides
}


// How big Windows draws notification-area icons on the taskbar's monitor (16 px at 100%, 24 at 150% ...).
static int TrayIconSize() {
    typedef UINT(WINAPI * DpiForWindowFn)(HWND);
    typedef int(WINAPI * MetricsForDpiFn)(int, UINT);
    static HMODULE u = GetModuleHandleW(L"user32.dll");
    static auto dpiFor = (DpiForWindowFn)GetProcAddress(u, "GetDpiForWindow");
    static auto metFor = (MetricsForDpiFn)GetProcAddress(u, "GetSystemMetricsForDpi");
    static HWND tray;                               // the taskbar window never changes in a session
    if (!tray || !IsWindow(tray)) tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    int size = 0;
    if (dpiFor && metFor && tray) size = metFor(SM_CXSMICON, dpiFor(tray));
    if (size <= 0) size = GetSystemMetrics(SM_CXSMICON);
    return std::max(16, size);
}

// A pulsing cyan halo behind the tray cup: soft at the edge, bright in the middle.
static void DrawTrayGlow(Surface& s, float sz, float phase) {
    float k = 0.5f + 0.5f * sinf(phase);                 // 0..1 breathing
    float a = 0.32f + 0.42f * k;
    float rad = sz * (0.58f + 0.07f * k);
    D2D1_GRADIENT_STOP st[] = { {0.00f, D2D1::ColorF(0.55f, 1.00f, 1.00f, a)},
                                {0.45f, D2D1::ColorF(0.15f, 0.90f, 1.00f, a * 0.55f)},
                                {1.00f, D2D1::ColorF(0.10f, 0.75f, 1.00f, 0.0f)} };
    ID2D1GradientStopCollection* coll = nullptr;
    ID2D1RadialGradientBrush* br = nullptr;
    if (SUCCEEDED(s.rt->CreateGradientStopCollection(st, 3, &coll)) &&
        SUCCEEDED(s.rt->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(sz * 0.5f, sz * 0.5f),
                                                D2D1::Point2F(0, 0), rad, rad), coll, &br))) {
        s.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(sz * 0.5f, sz * 0.5f), rad, rad), br);
    }
    SafeRelease(br);
    SafeRelease(coll);
}

// A crisp tray mug: flat colours and bold opaque outlines (no soft alpha shading),
// so it stays clear at 16-24 px instead of looking hazy.
static void DrawTrayMug(Surface& s, float sz) {
    // Fills the icon: rim near the top, base near the bottom, handle close to the right edge.
    const float cx = sz * 0.40f;
    const float rimY = sz * 0.10f, baseY = sz * 0.88f;
    const float tw = sz * 0.41f, bw = sz * 0.26f;
    const float lineW = std::max(1.15f, sz * 0.060f);
    const D2D1_COLOR_F edge = g_reminding ? D2D1::ColorF(0.05f, 0.72f, 1.0f, 1.0f)
                                          : D2D1::ColorF(0.06f, 0.10f, 0.16f, 1.0f);

    // handle behind the bowl: dark ring with a white core
    D2D1_ELLIPSE handle = D2D1::Ellipse(D2D1::Point2F(cx + tw * 1.02f, sz * 0.40f),
                                        sz * 0.145f, sz * 0.19f);
    s.br->SetColor(edge);
    s.rt->DrawEllipse(handle, s.br, lineW * 1.35f);
    s.br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));
    s.rt->DrawEllipse(handle, s.br, std::max(1.0f, lineW * 0.58f));

    // bowl shape, shared for fill, clip and outline
    auto bowl = MakePath([&](ID2D1GeometrySink* k) {
        k->BeginFigure(D2D1::Point2F(cx - tw, rimY), D2D1_FIGURE_BEGIN_FILLED);
        k->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx - tw * 0.94f, rimY + sz * 0.36f),
                                         D2D1::Point2F(cx - bw * 1.22f, baseY - sz * 0.12f),
                                         D2D1::Point2F(cx - bw, baseY)));
        k->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
            D2D1::Point2F(cx, baseY + sz * 0.075f), D2D1::Point2F(cx + bw, baseY)));
        k->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx + bw * 1.22f, baseY - sz * 0.12f),
                                         D2D1::Point2F(cx + tw * 0.94f, rimY + sz * 0.36f),
                                         D2D1::Point2F(cx + tw, rimY)));
        k->EndFigure(D2D1_FIGURE_END_CLOSED);
    });
    if (!bowl) return;

    s.br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));          // opaque porcelain
    s.rt->FillGeometry(bowl, s.br);

    float fill = g_dndActive ? 0.0f : (g_reminding ? 1.0f : 0.62f);
    if (fill > 0.01f) {
        ID2D1Layer* layer = nullptr;
        if (SUCCEEDED(s.rt->CreateLayer(&layer))) {
            s.rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), bowl), layer);
            float wy = baseY - (baseY - rimY) * Clamp01(fill);
            s.br->SetColor(D2D1::ColorF(0.10f, 0.56f, 0.98f, 1.0f));        // vivid flat water
            s.rt->FillRectangle(D2D1::RectF(cx - tw - 2, wy, cx + tw + 2, baseY + sz * 0.10f), s.br);
            s.br->SetColor(D2D1::ColorF(0.62f, 0.88f, 1.0f, 1.0f));        // crisp surface line
            s.rt->FillRectangle(D2D1::RectF(cx - tw, wy, cx + tw, wy + std::max(1.0f, sz * 0.055f)), s.br);
            s.rt->PopLayer();
        }
        SafeRelease(layer);
    }

    // rim on top, then the bold outline
    s.br->SetColor(D2D1::ColorF(0.97f, 0.98f, 1.0f, 1.0f));
    s.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, rimY), tw, sz * 0.077f), s.br);
    s.br->SetColor(edge);
    s.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, rimY), tw, sz * 0.077f), s.br, lineW * 0.50f);
    s.rt->DrawGeometry(bowl, s.br, lineW);
    SafeRelease(bowl);
}

// The countdown is stamped with a compact dark outline instead of the 24-stamp halo,
// so the digits keep sharp edges in the tray.
static void DrawTrayCounter(Surface& s, IDWriteTextFormat* fmt, const wchar_t* text, D2D1_RECT_F r) {
    float boxH = r.bottom - r.top;
    IDWriteTextLayout* lay = nullptr;
    float w = 0;
    if (SUCCEEDED(g_dw->CreateTextLayout(text, (UINT32)wcslen(text), fmt, 10000.f, boxH, &lay)) && lay) {
        DWRITE_TEXT_METRICS tm;
        if (SUCCEEDED(lay->GetMetrics(&tm))) w = tm.width;
        lay->Release();
    }
    float outline = std::max(1.0f, fmt->GetFontSize() * 0.07f);
    float avail = (r.right - r.left) - 2 * outline;
    float sx = (w > avail && w > 0) ? avail / w : 1.0f;
    float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    float lift = fmt->GetFontSize() * 0.07f;
    D2D1_MATRIX_3X2_F keep{};
    s.rt->GetTransform(&keep);
    s.rt->SetTransform(MulM(D2D1::Matrix3x2F::Scale(sx, 1.0f, D2D1::Point2F(cx, cy)), keep));
    float half = w / 2 + outline * 2 + 4;
    D2D1_RECT_F box = D2D1::RectF(cx - half, r.top - lift, cx + half, r.bottom - lift);
    UINT32 len = (UINT32)wcslen(text);
    // four cardinal + four diagonal stamps: enough for a solid edge at 16 px, no blur
    static const float ox[8] = { -1, 1, 0, 0, -1, 1, 1, -1 };
    static const float oy[8] = { 0, 0, -1, 1, -1, -1, 1, 1 };
    float o = std::max(0.75f, outline * 0.85f);
    s.br->SetColor(D2D1::ColorF(0.02f, 0.04f, 0.08f, 1.0f));
    for (int i = 0; i < 8; ++i) {
        float dx = ox[i] * o * (i >= 4 ? 0.75f : 1.0f);
        float dy = oy[i] * o * (i >= 4 ? 0.75f : 1.0f);
        s.rt->DrawTextW(text, len, fmt,
                        D2D1::RectF(box.left + dx, box.top + dy, box.right + dx, box.bottom + dy), s.br);
    }
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
    s.rt->DrawTextW(text, len, fmt, box, s.br);
    s.rt->SetTransform(keep);
}

static void DrawTrayIcon(Surface& s, float sz, const wchar_t* text) {
    if (g_reminding) DrawTrayGlow(s, sz, g_glowPhase);      // cyan halo, pulsing
    DrawTrayMug(s, sz);

    static IDWriteTextFormat* f = nullptr;          // rebuilt only when the icon size changes
    static int fSize = -1;
    if (fSize != (int)sz) {
        if (f) f->Release();
        fSize = (int)sz;
        f = MakeFormat(L"Segoe UI", sz * 0.72f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (f) DrawTrayCounter(s, f, text, D2D1::RectF(sz * 0.30f, sz * 0.42f, sz * 0.99f, sz * 0.99f));
}

// Whole minutes ("25", "9"), then seconds only in the last minute ("45").
bool        g_trayIconOwned;      // g_trayIcon came from MakeIcon (so DestroyIcon is safe)
static wchar_t     g_lastTip[160];       // the shell is only bothered when the tooltip changes
static void UpdateTray(const wchar_t* tipText) {
    DewScope perfScope(L"tray");
    LONGLONG rem = (LONGLONG)(g_deadline - GetTickCount64());
    if (rem < 0) rem = 0;
    LONGLONG secs = (rem + 999) / 1000;
    wchar_t text[8];
    if (secs < 60) swprintf(text, 8, L"%lld", secs);        // last minute: seconds
    else           swprintf(text, 8, L"%lld", secs / 60);   // otherwise: whole minutes
    int size = TrayIconSize();
    wchar_t key[32];
    swprintf(key, 32, L"%ls@%d@%d", text, size, g_dndActive ? 1 : 0);

    if (wcscmp(key, g_lastTrayText) != 0 || g_reminding) {   // the glow needs a fresh frame
        wcscpy(g_lastTrayText, key);
        HICON ic = MakeIcon(size, [&](Surface& s) {
            float sz = (float)size;
            DrawTrayIcon(s, sz, text);
        });
        if (ic) {                                   // keep the old icon when drawing failed
            HICON old = g_trayIcon;
            bool oldOwned = g_trayIconOwned;
            g_trayIcon = ic;
            g_trayIconOwned = true;
            g_nid.hIcon = g_trayIcon;
            g_nid.uFlags = NIF_ICON;
            Shell_NotifyIconW(NIM_MODIFY, &g_nid);
            if (old && oldOwned) DestroyIcon(old);
        }
    }
    if (g_dndActive) {
        swprintf(g_nid.szTip, ARRAYSIZE(g_nid.szTip), L"Dewdrop \x2014 paused (do not disturb)");
    } else {
        swprintf(g_nid.szTip, ARRAYSIZE(g_nid.szTip), L"Dewdrop \x2014 drink water in %ls \x00B7 %d today",
                 tipText, g_countToday);
    }
    if (wcscmp(g_lastTip, g_nid.szTip) != 0) {      // the tick timer calls this four times a second
        wcscpy(g_lastTip, g_nid.szTip);
        g_nid.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
}

// The countdown is shown on the tray icon only.

// A one-shot balloon: used when a pin cannot be applied (rights, shell refusal).
// The tooltip itself is rewritten by UpdateTray on every tick, so nothing sticks.
void ShowTrayBalloon(const wchar_t* title, const wchar_t* msg) {
    if (!g_trayAdded) return;
    NOTIFYICONDATAW n = g_nid;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_WARNING;
    n.uTimeout = 4000;
    wcsncpy(n.szInfoTitle, title ? title : L"Dewdrop", ARRAYSIZE(n.szInfoTitle) - 1);
    wcsncpy(n.szInfo, msg ? msg : L"", ARRAYSIZE(n.szInfo) - 1);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}
void UpdateCounter(bool force) {
    wchar_t text[32];
    FormatRemaining(text, 32);
    if (!force && wcscmp(text, g_lastCounterText) == 0) return;
    wcscpy(g_lastCounterText, text);
    UpdateTray(text);
}
