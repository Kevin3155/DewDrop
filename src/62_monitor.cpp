// =============================================================================
// Dewdrop — taskbar monitor window
//     src/62_monitor.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ---- the taskbar window ----
HWND    g_monWnd;
static HWND    g_monParent;
static bool    g_monChild, g_monChildFailed, g_monHidden;
static Surface g_monSurf;
static RECT    g_monRect;
static POINT   g_monClientPos{-99999, -99999};
static SIZE    g_monClientSize;
static int     g_monWidth;                      // content width, worked out from the font

LRESULT CALLBACK MonitorProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_SETCURSOR:     SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE;
    case WM_LBUTTONUP:     ShowNetPanel(); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void DestroyMonitor() {
    g_monSurf.release();
    if (g_monWnd && IsWindow(g_monWnd)) DestroyWindow(g_monWnd);
    g_monWnd = g_monParent = nullptr;
    g_monSurf.hwnd = nullptr;
    g_monChild = false;
    g_monChildFailed = false;
    g_monClientPos = {-99999, -99999};
}

void CreateMonitor(HWND tray) {
    DestroyMonitor();
    if (tray && !g_monChildFailed) {
        g_monWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE, L"DewdropMonitor", L"",
                                   WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1, tray, nullptr, g_inst, nullptr);
        if (g_monWnd) { g_monChild = true; g_monParent = tray; }
    }
    if (!g_monWnd)
        g_monWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                   L"DewdropMonitor", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, g_inst, nullptr);
    g_monSurf.hwnd = g_monWnd;
}

// Left: at the left end of the taskbar (just right of the Start button on Windows 10 / left-aligned taskbars).
// Right: just left of the notification area (whose left end is the "Show hidden icons" button).
static bool MonitorRect(HWND tray, RECT* out) {
    RECT tr;
    if (!tray || !GetWindowRect(tray, &tr) || g_monWidth <= 0) return false;
    int tw = tr.right - tr.left, th = tr.bottom - tr.top;
    if (th > tw) return false;                              // vertical taskbar: no room
    int gap = (int)(MONITOR_GAP * g_scale);
    if (g_monRight) {
        int right = tr.right - (int)(330 * g_scale);        // fallback guess
        HWND notify = FindWindowExW(tray, nullptr, L"TrayNotifyWnd", nullptr);
        RECT nr;
        if (notify && IsWindowVisible(notify) && GetWindowRect(notify, &nr) && nr.right - nr.left > 10 &&
            nr.left > tr.left + tw / 3)
            right = nr.left;
        right -= gap;
        *out = {right - g_monWidth, tr.top, right, tr.bottom};
    } else {
        int left = tr.left + gap;
        HWND st = FindWindowExW(tray, nullptr, L"Start", nullptr);
        RECT sr;
        if (st && IsWindowVisible(st) && GetWindowRect(st, &sr) && sr.right - sr.left > 4 &&
            sr.left - tr.left < 10 && sr.right < tr.left + tw / 3)
            left = sr.right + gap;
        *out = {left, tr.top, left + g_monWidth, tr.bottom};
    }
    return true;
}

void PlaceMonitor() {
    if (g_monHidden) { if (g_monWnd) ShowWindow(g_monWnd, SW_HIDE); return; }
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    bool wantChild = tray && !g_monChildFailed;
    if (!g_monWnd || !IsWindow(g_monWnd) ||
        (wantChild && (!g_monChild || g_monParent != tray || GetParent(g_monWnd) != tray)))
        CreateMonitor(wantChild ? tray : nullptr);
    RECT r;
    if (!MonitorRect(tray, &r)) { if (g_monWidth > 0) ShowWindow(g_monWnd, SW_HIDE); g_monRect = {}; return; }
    g_monRect = r;
    if (g_monChild) {
        if (GetWindow(g_monWnd, GW_HWNDPREV))
            SetWindowPos(g_monWnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        SetWindowPos(g_monWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static float TextWidth(IDWriteTextFormat* f, const wchar_t* s) {
    IDWriteTextLayout* lay = nullptr;
    float w = 0;
    if (SUCCEEDED(g_dw->CreateTextLayout(s, (UINT32)wcslen(s), f, 10000.f, 100.f, &lay)) && lay) {
        DWRITE_TEXT_METRICS m;
        if (SUCCEEDED(lay->GetMetrics(&m))) w = m.widthIncludingTrailingWhitespace;
        lay->Release();
    }
    return w;
}

// Network speed in bits per second, the way connection speeds are usually quoted (1 Kbps = 1000 bps).
static void FormatRate(double bytesPerSec, wchar_t* buf, size_t n) {
    if (bytesPerSec < 0) { swprintf(buf, n, L"--"); return; }
    double b = bytesPerSec * 8.0;
    if (b < 1000.0)   swprintf(buf, n, L"%.0f bps", b);
    else if (b < 1e6) swprintf(buf, n, b < 1e4 ? L"%.1f Kbps" : L"%.0f Kbps", b / 1e3);
    else if (b < 1e9) swprintf(buf, n, b < 1e7 ? L"%.1f Mbps" : L"%.0f Mbps", b / 1e6);
    else              swprintf(buf, n, L"%.1f Gbps", b / 1e9);
}

// White text with a dark outline in the given colour, aligned inside the rect.
static void MonText(Surface& s, IDWriteTextFormat* f, const wchar_t* t, D2D1_RECT_F r, DWRITE_TEXT_ALIGNMENT a,
                    float outline, D2D1_COLOR_F fill) {
    f->SetTextAlignment(a);
    UINT32 len = (UINT32)wcslen(t);
    s.br->SetColor(D2D1::ColorF(0, 0, 0, 0.85f));
    for (int i = 0; i < 16; ++i) {
        float ang = 6.2831853f * i / 16;
        s.rt->DrawText(t, len, f, D2D1::RectF(r.left + cosf(ang) * outline, r.top + sinf(ang) * outline,
                                              r.right + cosf(ang) * outline, r.bottom + sinf(ang) * outline), s.br);
    }
    s.br->SetColor(fill);
    s.rt->DrawText(t, len, f, r, s.br);
}

void RenderMonitor() {
    DewScope perfScope(L"monitor");
    if (g_monHidden) return;
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    RECT tr;
    if (!tray || !GetWindowRect(tray, &tr)) return;
    float H = (float)std::min<LONG>(tr.bottom - tr.top, (LONG)(64 * g_scale));
    float fs = H * 0.27f;
    IDWriteTextFormat* f = MakeFormat(L"Segoe UI", fs, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (!f) return;

    // Layout (sized for the widest values so nothing jumps around):
    //   [chip icon]  100%   |  (up arrow)   999 Kbps
    //   [RAM icon]   100%   |  (down arrow) 999 Mbps
    float gap = fs * 0.55f, pad = fs * 0.35f;
    float wIcon = fs * 1.45f;
    float wPctTxt = TextWidth(f, L"100%");
    float wPct = wPctTxt + fs * 0.55f;                        // number plus a trend arrow
    float wArr = fs * 1.0f;
    float wNet = std::max(TextWidth(f, L"999 Kbps"), TextWidth(f, L"999 Mbps")) + fs * 0.35f;
    int W = (int)ceilf(pad + wIcon + wPct + gap * 1.6f + wArr + wNet + pad);
    if (W != g_monWidth) { g_monWidth = W; PlaceMonitor(); }
    if (!g_monWnd || IsRectEmpty(&g_monRect)) { f->Release(); return; }

    int RH = g_monRect.bottom - g_monRect.top;
    Surface& s = g_monSurf;
    if (!s.ensure(W, RH)) { f->Release(); return; }

    SysStats st;
    EnterCriticalSection(&g_statsLock);
    st = g_stats;
    LeaveCriticalSection(&g_statsLock);

    // Numbers are sampled once a second; smooth them so the chip reads like a dial
    // instead of flickering. Nothing is redrawn while every digit stays the same.
    static float s_cpu, s_mem;
    static double s_up, s_dn;
    static bool s_init;
    static wchar_t s_sig[160];
    static int s_gen;
    if (!s_init) { s_cpu = st.cpu; s_mem = st.mem; s_up = st.up; s_dn = st.down; s_init = true; }
    else {
        const float a = 0.35f;
        if (st.cpu >= 0) s_cpu += (st.cpu - s_cpu) * a; else s_cpu = st.cpu;
        if (st.mem >= 0) s_mem += (st.mem - s_mem) * a; else s_mem = st.mem;
        s_up += (st.up - s_up) * 0.5;      // network reacts faster
        s_dn += (st.down - s_dn) * 0.5;
    }
    wchar_t cpuTxt[32], memTxt[32], upTxt[32], dnTxt[32], sig[160];
    if (s_cpu >= 0) swprintf(cpuTxt, 32, L"%.0f%%", (double)s_cpu); else wcscpy(cpuTxt, L"--");
    if (s_mem >= 0) swprintf(memTxt, 32, L"%.0f%%", (double)s_mem); else wcscpy(memTxt, L"--");
    FormatRate(s_up, upTxt, 32);
    FormatRate(s_dn, dnTxt, 32);
    if (s_gen != s.gen) { s_gen = s.gen; s_sig[0] = 0; }     // new bitmap: draw once
    wchar_t prevSig[160];
    wcscpy_s(prevSig, ARRAYSIZE(prevSig), s_sig);            // restored if the draw fails
    // trend against what is on screen now (a 3 point step is worth an arrow)
    static float s_prevCpu, s_prevMem;
    static bool s_prevInit;
    auto trend = [&](float now, float prev) {
        if (!s_prevInit) return 0;
        if (now - prev >= 3.0f) return 1;
        if (prev - now >= 3.0f) return -1;
        return 0;
    };
    int trCpu = trend(s_cpu, s_prevCpu), trMem = trend(s_mem, s_prevMem);
    swprintf(sig, ARRAYSIZE(sig), L"%ls|%ls|%ls|%ls|%d|%d|%d%d", cpuTxt, memTxt, upTxt, dnTxt, W, RH, trCpu, trMem);
    if (!wcscmp(sig, s_sig)) { f->Release(); return; }        // unchanged: nothing to do
    wcscpy_s(s_sig, ARRAYSIZE(s_sig), sig);

    // White normally, green above the first limit, red above the second.
    const D2D1_COLOR_F white = D2D1::ColorF(1, 1, 1, 1), green = D2D1::ColorF(0.40f, 0.95f, 0.45f, 1),
                       red = D2D1::ColorF(1.0f, 0.38f, 0.35f, 1), iconCol = D2D1::ColorF(0.85f, 0.90f, 0.96f, 1);
    auto level = [&](float v, float g, float r) { return v > r ? red : (v > g ? green : white); };
    const double Mbps = 1e6 / 8.0;                       // bytes per second in 1 Mbps
    float outline = std::max(1.0f, fs * 0.09f);
    float lh = fs * 1.3f;
    float l1 = RH * 0.5f - lh + fs * 0.06f, l2 = RH * 0.5f - fs * 0.06f;   // two rows, centred
    float ow = outline * 2.0f;                                           // dark edge around shapes

    s.begin();
    float x = pad;

    // CPU icon: a chip with pins on all four sides
    {
        float c = x + wIcon * 0.42f, cy1 = l1 + lh * 0.52f, h = fs * 0.36f, pin = fs * 0.16f;
        D2D1_ROUNDED_RECT body = D2D1::RoundedRect(D2D1::RectF(c - h, cy1 - h, c + h, cy1 + h), h * 0.22f, h * 0.22f);
        s.br->SetColor(D2D1::ColorF(0, 0, 0, 0.85f));
        for (int i = -1; i <= 1; ++i) {
            float o = i * h * 0.55f;
            s.rt->DrawLine(D2D1::Point2F(c + o, cy1 - h - pin), D2D1::Point2F(c + o, cy1 + h + pin), s.br, outline * 1.2f + ow);
            s.rt->DrawLine(D2D1::Point2F(c - h - pin, cy1 + o), D2D1::Point2F(c + h + pin, cy1 + o), s.br, outline * 1.2f + ow);
        }
        s.br->SetColor(iconCol);
        for (int i = -1; i <= 1; ++i) {
            float o = i * h * 0.55f;
            s.rt->DrawLine(D2D1::Point2F(c + o, cy1 - h - pin), D2D1::Point2F(c + o, cy1 + h + pin), s.br, outline * 1.2f);
            s.rt->DrawLine(D2D1::Point2F(c - h - pin, cy1 + o), D2D1::Point2F(c + h + pin, cy1 + o), s.br, outline * 1.2f);
        }
        s.br->SetColor(D2D1::ColorF(0, 0, 0, 0.85f));
        s.rt->DrawRoundedRectangle(body, s.br, ow);
        s.br->SetColor(iconCol);
        s.rt->FillRoundedRectangle(body, s.br);
        s.br->SetColor(D2D1::ColorF(0.20f, 0.24f, 0.30f, 1));               // die in the middle
        s.rt->FillRectangle(D2D1::RectF(c - h * 0.45f, cy1 - h * 0.45f, c + h * 0.45f, cy1 + h * 0.45f), s.br);
    }
    // RAM icon: a memory stick with chips, gold contacts and a notch
    {
        float c = x + wIcon * 0.42f, cy2 = l2 + lh * 0.52f, hw = fs * 0.58f, hh = fs * 0.30f;
        D2D1_RECT_F stick = D2D1::RectF(c - hw, cy2 - hh, c + hw, cy2 + hh);
        s.br->SetColor(D2D1::ColorF(0, 0, 0, 0.85f));
        s.rt->DrawRectangle(stick, s.br, ow);
        s.br->SetColor(D2D1::ColorF(0.30f, 0.62f, 0.38f, 1));                // green board
        s.rt->FillRectangle(stick, s.br);
        s.br->SetColor(D2D1::ColorF(0.12f, 0.14f, 0.18f, 1));                // three chips
        for (int i = 0; i < 3; ++i) {
            float cx0 = c - hw + hw * 2 * (0.10f + i * 0.30f);
            s.rt->FillRectangle(D2D1::RectF(cx0, cy2 - hh * 0.65f, cx0 + hw * 2 * 0.22f, cy2 + hh * 0.15f), s.br);
        }
        s.br->SetColor(D2D1::ColorF(0.95f, 0.78f, 0.30f, 1));                // gold contacts
        s.rt->FillRectangle(D2D1::RectF(c - hw * 0.92f, cy2 + hh * 0.45f, c + hw * 0.92f, cy2 + hh), s.br);
        s.br->SetColor(D2D1::ColorF(0, 0, 0, 0.85f));                        // notch
        s.rt->FillRectangle(D2D1::RectF(c - hw * 0.18f, cy2 + hh * 0.40f, c - hw * 0.06f, cy2 + hh + 1), s.br);
    }
    x += wIcon;

    MonText(s, f, cpuTxt, D2D1::RectF(x, l1, x + wPctTxt, l1 + lh), DWRITE_TEXT_ALIGNMENT_TRAILING, outline, level(s_cpu, 30, 50));
    MonText(s, f, memTxt, D2D1::RectF(x, l2, x + wPctTxt, l2 + lh), DWRITE_TEXT_ALIGNMENT_TRAILING, outline, level(s_mem, 50, 70));
    // trend arrows: up is a warning colour, down stays neutral
    for (int row = 0; row < 2; ++row) {
        int dir = row == 0 ? trCpu : trMem;
        if (!dir) continue;
        float acx = x + wPctTxt + fs * 0.30f, acy = (row == 0 ? l1 : l2) + lh * 0.5f, a = fs * 0.26f;
        ID2D1PathGeometry* g = MakePath([&](ID2D1GeometrySink* k) {
            float d = dir > 0 ? -1.0f : 1.0f;              // up arrow points up
            k->BeginFigure(D2D1::Point2F(acx, acy + d * a), D2D1_FIGURE_BEGIN_FILLED);
            k->AddLine(D2D1::Point2F(acx - a * 0.85f, acy - d * a));
            k->AddLine(D2D1::Point2F(acx + a * 0.85f, acy - d * a));
            k->EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        if (g) {
            s.br->SetColor(dir > 0 ? D2D1::ColorF(1.0f, 0.72f, 0.30f, 1) : D2D1::ColorF(0.55f, 0.80f, 1.0f, 1));
            s.rt->FillGeometry(g, s.br);
            SafeRelease(g);
        }
    }
    s_prevCpu = s_cpu; s_prevMem = s_mem; s_prevInit = true;
    x += wPct + gap * 1.6f;

    // Small download / upload arrows, drawn as shapes so they look the same with any font.
    for (int row = 0; row < 2; ++row) {
        float acx = x + wArr * 0.42f, acy = (row == 0 ? l1 : l2) + lh * 0.52f, a = fs * 0.36f;
        bool downArrow = row == 1;                       // upload on top, download below
        ID2D1PathGeometry* g = MakePath([&](ID2D1GeometrySink* k) {
            float d = downArrow ? 1.0f : -1.0f;
            k->BeginFigure(D2D1::Point2F(acx, acy + d * a), D2D1_FIGURE_BEGIN_FILLED);   // tip
            k->AddLine(D2D1::Point2F(acx - a * 0.85f, acy - d * a * 0.05f));
            k->AddLine(D2D1::Point2F(acx - a * 0.30f, acy - d * a * 0.05f));
            k->AddLine(D2D1::Point2F(acx - a * 0.30f, acy - d * a));
            k->AddLine(D2D1::Point2F(acx + a * 0.30f, acy - d * a));
            k->AddLine(D2D1::Point2F(acx + a * 0.30f, acy - d * a * 0.05f));
            k->AddLine(D2D1::Point2F(acx + a * 0.85f, acy - d * a * 0.05f));
            k->EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        if (g) {
            s.br->SetColor(D2D1::ColorF(0, 0, 0, 0.85f));
            s.rt->DrawGeometry(g, s.br, ow);
            s.br->SetColor(downArrow ? D2D1::ColorF(0.55f, 0.85f, 1.0f, 1) : D2D1::ColorF(0.65f, 0.95f, 0.60f, 1));
            s.rt->FillGeometry(g, s.br);
        }
        SafeRelease(g);
    }
    x += wArr;
    MonText(s, f, upTxt, D2D1::RectF(x, l1, x + wNet, l1 + lh), DWRITE_TEXT_ALIGNMENT_TRAILING, outline, level(s_up, 5 * Mbps, 10 * Mbps));
    MonText(s, f, dnTxt, D2D1::RectF(x, l2, x + wNet, l2 + lh), DWRITE_TEXT_ALIGNMENT_TRAILING, outline, level(s_dn, 5 * Mbps, 10 * Mbps));
    f->Release();
    if (!s.end()) { wcscpy_s(s_sig, ARRAYSIZE(s_sig), prevSig); return; }   // nothing was shown

    POINT src{0, 0};
    SIZE sz{s.w, s.h};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    bool ok;
    if (g_monChild) {
        POINT pt{g_monRect.left, g_monRect.top};
        ScreenToClient(g_monParent, &pt);
        if (pt.x != g_monClientPos.x || pt.y != g_monClientPos.y || sz.cx != g_monClientSize.cx || sz.cy != g_monClientSize.cy) {
            SetWindowPos(g_monWnd, HWND_TOP, pt.x, pt.y, sz.cx, sz.cy, SWP_NOACTIVATE);
            g_monClientPos = pt;
            g_monClientSize = sz;
        }
        ok = UpdateLayeredWindow(g_monWnd, nullptr, nullptr, &sz, s.dc, &src, 0, &bf, ULW_ALPHA) != FALSE;
    } else {
        POINT dst{g_monRect.left, g_monRect.top};
        ok = UpdateLayeredWindow(g_monWnd, nullptr, &dst, &sz, s.dc, &src, 0, &bf, ULW_ALPHA) != FALSE;
    }
    if (!ok && g_monChild) { g_monChildFailed = true; CreateMonitor(nullptr); return; }
    if (!IsWindowVisible(g_monWnd)) ShowWindow(g_monWnd, SW_SHOWNOACTIVATE);
}
