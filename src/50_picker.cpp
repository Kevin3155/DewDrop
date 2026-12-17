// =============================================================================
// Dewdrop — breathing exercise picker panel
//     src/50_picker.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// \U0001FAC1 Breathing exercise picker: a Direct2D panel (double click the tray icon)
// ----------------------------------------------------------------------------
static Surface g_chooseSurf;
static int     g_chooseSel;     // selected row
static int     g_chooseHot;     // 0 = none, 1 = Start, 2 = Cancel, 3 = Close, 10 + row

struct ChooseGeom {
    float w, h, rowTop, rowH, rowGap;
    D2D1_RECT_F start, cancel, close;
    int rows;
};

static ChooseGeom ChooseGeometry() {
    float sc = g_scale;
    ChooseGeom g;
    g.rows = (int)Exercises().size();
    g.rowH = 54 * sc;
    g.rowGap = 6 * sc;
    g.rowTop = 104 * sc;
    g.w = 520 * sc;
    g.h = g.rowTop + g.rows * (g.rowH + g.rowGap) + 84 * sc;
    g.start  = D2D1::RectF(g.w - 32 * sc - 116 * sc, g.h - 60 * sc, g.w - 32 * sc, g.h - 24 * sc);
    g.cancel = D2D1::RectF(g.start.left - 12 * sc - 100 * sc, g.h - 60 * sc, g.start.left - 12 * sc, g.h - 24 * sc);
    g.close  = D2D1::RectF(g.w - 46 * sc, 16 * sc, g.w - 16 * sc, 46 * sc);
    return g;
}

bool InRect(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

// 0 = nothing, 1 = Start, 2 = Cancel, 3 = Close, 10 + row
static int ChooseHit(float x, float y) {
    ChooseGeom g = ChooseGeometry();
    float sc = g_scale;
    if (InRect(g.close, x, y)) return 3;
    if (InRect(g.start, x, y)) return 1;
    if (InRect(g.cancel, x, y)) return 2;
    for (int i = 0; i < g.rows; ++i) {
        float top = g.rowTop + i * (g.rowH + g.rowGap);
        if (y >= top && y <= top + g.rowH && x >= 16 * sc && x <= g.w - 16 * sc) return 10 + i;
    }
    return 0;
}

static void RenderChoose() {
    DewScope perfScope(L"picker");
    ChooseGeom g = ChooseGeometry();
    float sc = g_scale;
    Surface& s = g_chooseSurf;
    if (!s.ensure((int)(g.w + 0.5f), (int)(g.h + 0.5f))) return;

    IDWriteTextFormat* fTitle = MakeFormat(L"Segoe UI", 20 * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fSub   = MakeFormat(L"Segoe UI", 12.5f * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fName  = MakeFormat(L"Segoe UI", 14.5f * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fPat   = MakeFormat(L"Segoe UI", 12.0f * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fBtn   = MakeFormat(L"Segoe UI", 13.5f * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);

    s.begin();

    // rounded card
    D2D1_ROUNDED_RECT panel = D2D1::RoundedRect(D2D1::RectF(1, 1, g.w - 1, g.h - 1), 18 * sc, 18 * sc);
    ID2D1RoundedRectangleGeometry* panelGeo = nullptr;   // so the glow cannot spill past the corners
    g_d2d->CreateRoundedRectangleGeometry(panel, &panelGeo);
    s.br->SetColor(D2D1::ColorF(0.055f, 0.070f, 0.098f, 1.0f));
    s.rt->FillRoundedRectangle(panel, s.br);
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
    s.rt->DrawRoundedRectangle(panel, s.br, std::max(1.0f, sc));

    // soft accent glow along the top edge
    D2D1_GRADIENT_STOP gs[] = { {0.0f, D2D1::ColorF(0.25f, 0.55f, 1.0f, 0.30f)},
                                {1.0f, D2D1::ColorF(0.25f, 0.55f, 1.0f, 0.0f)} };
    ID2D1GradientStopCollection* coll = nullptr;
    ID2D1LinearGradientBrush* glow = nullptr;
    if (SUCCEEDED(s.rt->CreateGradientStopCollection(gs, 2, &coll)) &&
        SUCCEEDED(s.rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 90 * sc)), coll, &glow))) {
        if (panelGeo) s.rt->FillGeometry(panelGeo, glow);
        else s.rt->FillRectangle(D2D1::RectF(1, 1, g.w - 1, 90 * sc), glow);
    }
    SafeRelease(glow);
    SafeRelease(coll);

    if (fTitle) {
        s.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
        s.rt->DrawText(L"Breathing exercises", 19, fTitle, D2D1::RectF(28 * sc, 18 * sc, g.w - 60 * sc, 52 * sc), s.br);
    }
    if (fSub) {
        static const wchar_t hint[] = L"Pick one and press Start   \x00B7   Enter starts, Esc closes";
        s.br->SetColor(D2D1::ColorF(0.62f, 0.70f, 0.82f, 1));
        s.rt->DrawText(hint, (UINT32)wcslen(hint), fSub, D2D1::RectF(28 * sc, 50 * sc, g.w - 40 * sc, 78 * sc), s.br);
    }

    // close button
    {
        D2D1_RECT_F r = g.close;
        if (g_chooseHot == 3) {
            s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
            s.rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8 * sc, 8 * sc), s.br);
        }
        s.br->SetColor(D2D1::ColorF(0.72f, 0.78f, 0.88f, 1));
        float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, k = 6 * sc;
        float pen = std::max(1.4f, 1.6f * sc);
        s.rt->DrawLine(D2D1::Point2F(cx - k, cy - k), D2D1::Point2F(cx + k, cy + k), s.br, pen);
        s.rt->DrawLine(D2D1::Point2F(cx + k, cy - k), D2D1::Point2F(cx - k, cy + k), s.br, pen);
    }

    // exercise rows
    const auto& ex = Exercises();
    for (int i = 0; i < g.rows && i < (int)ex.size(); ++i) {
        float top = g.rowTop + i * (g.rowH + g.rowGap);
        D2D1_RECT_F r = D2D1::RectF(16 * sc, top, g.w - 16 * sc, top + g.rowH);
        bool sel = i == g_chooseSel;
        bool hot = g_chooseHot == 10 + i;
        D2D1_ROUNDED_RECT row = D2D1::RoundedRect(r, 12 * sc, 12 * sc);
        s.br->SetColor(sel ? D2D1::ColorF(0.24f, 0.52f, 1.0f, 0.22f)
                           : D2D1::ColorF(1, 1, 1, hot ? 0.09f : 0.05f));
        s.rt->FillRoundedRectangle(row, s.br);
        s.br->SetColor(sel ? D2D1::ColorF(0.40f, 0.68f, 1.0f, 0.85f) : D2D1::ColorF(1, 1, 1, 0.07f));
        s.rt->DrawRoundedRectangle(row, s.br, std::max(1.0f, sc));
        if (sel) {
            s.br->SetColor(D2D1::ColorF(0.45f, 0.75f, 1.0f, 1));
            s.rt->FillRoundedRectangle(D2D1::RoundedRect(
                D2D1::RectF(18 * sc, top + 13 * sc, 21 * sc, top + g.rowH - 13 * sc), 1.5f * sc, 1.5f * sc), s.br);
        }
        if (fName) {
            s.br->SetColor(D2D1::ColorF(1, 1, 1, sel ? 1.0f : 0.92f));
            s.rt->DrawText(ex[i].name, (UINT32)wcslen(ex[i].name), fName,
                           D2D1::RectF(r.left + 22 * sc, top + 4 * sc, r.right - 16 * sc, top + 28 * sc), s.br);
        }
        if (fPat) {
            s.br->SetColor(D2D1::ColorF(0.58f, 0.66f, 0.80f, 1));
            s.rt->DrawText(ex[i].pattern, (UINT32)wcslen(ex[i].pattern), fPat,
                           D2D1::RectF(r.left + 22 * sc, top + 26 * sc, r.right - 16 * sc, top + 50 * sc), s.br);
        }
    }

    auto button = [&](D2D1_RECT_F r, const wchar_t* text, bool primary, bool hot) {
        D2D1_ROUNDED_RECT b = D2D1::RoundedRect(r, 10 * sc, 10 * sc);
        if (primary) {
            s.br->SetColor(hot ? D2D1::ColorF(0.30f, 0.62f, 1.0f, 1) : D2D1::ColorF(0.22f, 0.50f, 0.98f, 1));
            s.rt->FillRoundedRectangle(b, s.br);
        } else {
            s.br->SetColor(D2D1::ColorF(1, 1, 1, hot ? 0.10f : 0.04f));
            s.rt->FillRoundedRectangle(b, s.br);
            s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
            s.rt->DrawRoundedRectangle(b, s.br, std::max(1.0f, sc));
        }
        if (fBtn) {
            s.br->SetColor(D2D1::ColorF(1, 1, 1, primary ? 1.0f : 0.85f));
            s.rt->DrawText(text, (UINT32)wcslen(text), fBtn, r, s.br);
        }
    };
    button(g.cancel, L"Cancel", false, g_chooseHot == 2);
    button(g.start, L"Start", true, g_chooseHot == 1);

    SafeRelease(panelGeo);
    SafeRelease(fTitle);
    SafeRelease(fSub);
    SafeRelease(fName);
    SafeRelease(fPat);
    SafeRelease(fBtn);

    if (!s.end()) return;
    RECT wr;
    if (GetWindowRect(g_chooseWnd, &wr)) s.present(wr.left, wr.top);
}

static void StartChosenBreathing() {
    const auto& ex = Exercises();
    int i = g_chooseSel;
    if (i < 0 || i >= (int)ex.size()) i = 0;
    SetSetting(L"Exercise", (DWORD)i);
    HWND w = g_chooseWnd;
    g_chooseWnd = nullptr;
    if (w) DestroyWindow(w);
    StopBreathing();
    StartBreathing(i);
}

LRESULT CALLBACK ChooseProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        int hot = ChooseHit((float)(short)LOWORD(l), (float)(short)HIWORD(l));
        if (hot != g_chooseHot) { g_chooseHot = hot; RenderChoose(); }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_chooseHot) { g_chooseHot = 0; RenderChoose(); }
        return 0;
    case WM_LBUTTONUP: {
        int hit = ChooseHit((float)(short)LOWORD(l), (float)(short)HIWORD(l));
        if (hit == 3 || hit == 2) { DestroyWindow(h); return 0; }
        if (hit == 1) { StartChosenBreathing(); return 0; }
        if (hit >= 10) { g_chooseSel = hit - 10; RenderChoose(); }
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        int hit = ChooseHit((float)(short)LOWORD(l), (float)(short)HIWORD(l));
        if (hit >= 10) { g_chooseSel = hit - 10; StartChosenBreathing(); }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int rows = ChooseGeometry().rows;
        int delta = (short)HIWORD(w);
        if (rows > 0 && delta != 0) {
            g_chooseSel = (g_chooseSel - (delta > 0 ? 1 : -1) + rows) % rows;
            RenderChoose();
        }
        return 0;
    }
    case WM_KEYDOWN:
        switch (w) {
        case VK_UP: {
            int rows = ChooseGeometry().rows;
            if (rows > 0) { g_chooseSel = (g_chooseSel + rows - 1) % rows; RenderChoose(); }
            return 0;
        }
        case VK_DOWN: {
            int rows = ChooseGeometry().rows;
            if (rows > 0) { g_chooseSel = (g_chooseSel + 1) % rows; RenderChoose(); }
            return 0;
        }
        case VK_RETURN: StartChosenBreathing(); return 0;
        case VK_ESCAPE: DestroyWindow(h); return 0;
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_chooseSurf.release();
        g_chooseWnd = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void ShowBreathChooser() {
    if (g_chooseWnd && IsWindow(g_chooseWnd)) {
        SetForegroundWindow(g_chooseWnd);
        return;
    }
    HideCountPanel();
    ChooseGeom g = ChooseGeometry();
    RECT wa = WorkArea();
    int w = (int)(g.w + 0.5f), hh = (int)(g.h + 0.5f);
    int x = wa.left + (wa.right - wa.left - w) / 2;
    int y = wa.top + (wa.bottom - wa.top - hh) / 2;
    g_chooseSel = (int)GetSetting(L"Exercise", 0);
    if (g_chooseSel < 0 || g_chooseSel >= g.rows) g_chooseSel = 0;
    g_chooseHot = 0;
    g_chooseWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"DewdropChoose",
                                  L"Breathing exercise", WS_POPUP, x, y, w, hh,
                                  g_main, nullptr, g_inst, nullptr);
    if (!g_chooseWnd) return;
    g_chooseSurf.hwnd = g_chooseWnd;
    ShowWindow(g_chooseWnd, SW_SHOW);
    SetWindowPos(g_chooseWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetForegroundWindow(g_chooseWnd);
    SetFocus(g_chooseWnd);
    RenderChoose();
}
