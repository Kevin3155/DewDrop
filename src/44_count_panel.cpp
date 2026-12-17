// =============================================================================
// Dewdrop — the little "glasses today" panel
//     src/44_count_panel.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// The little panel with the count, drawn just above the notification icon.
HWND    g_countWnd;
Surface g_countSurf;
bool    g_countVisible;

// The counter card shares the reminder card's placement above the notification icon.

void RenderCountPanel() {
    DewScope perfScope(L"count");
    float sc = g_scale;
    int W = (int)(238 * sc), H = (int)(104 * sc);
    wchar_t num[16];
    swprintf(num, ARRAYSIZE(num), L"%d", g_countToday);

    Surface& s = g_countSurf;
    if (!s.ensure(W, H)) return;
    s.begin();

    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(1, 1, W - 1.0f, H - 1.0f), 14 * sc, 14 * sc);
    s.br->SetColor(D2D1::ColorF(0.05f, 0.07f, 0.10f, 0.92f));
    s.rt->FillRoundedRectangle(rr, s.br);
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.16f));
    s.rt->DrawRoundedRectangle(rr, s.br, std::max(1.0f, sc));

    DrawGlass(s, 20 * sc, 22 * sc, 42 * sc, 58 * sc, 0.82f);

    IDWriteTextFormat* fNum = MakeFormat(L"Segoe UI", 40 * sc, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fLab = MakeFormat(L"Segoe UI", 13 * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (fNum) {
        DrawOutlinedText(s.rt, s.br, fNum, num, D2D1::RectF(82 * sc, 14 * sc, W - 12 * sc, 62 * sc), 2.0f * sc);
        fNum->Release();
    }
    if (fLab) {
        s.br->SetColor(D2D1::ColorF(0.76f, 0.83f, 0.93f, 1));
        s.rt->DrawText(L"glasses today", 13, fLab, D2D1::RectF(84 * sc, 62 * sc, W - 10 * sc, 86 * sc), s.br);
        fLab->Release();
    }
    if (!s.end()) return;

    int x, y;
    PlaceCardAboveTray(W, H, &x, &y);                  // just above the notification icon
    SetWindowPos(g_countWnd, HWND_TOPMOST, x, y, W, H, SWP_NOACTIVATE);
    s.present(x, y);
}

void HideCountPanel() {
    KillTimer(g_main, TIMER_COUNT);
    if (!g_countVisible) return;
    g_countVisible = false;
    if (g_countWnd) ShowWindow(g_countWnd, SW_HIDE);
}

void ShowCountPanel() {
    if (!g_countWnd) return;
    RenderCountPanel();
    if (!g_countSurf.rt) return;
    ShowWindow(g_countWnd, SW_SHOWNOACTIVATE);
    g_countVisible = true;
    SetTimer(g_main, TIMER_COUNT, 1000, nullptr);      // 1 s, then it disappears
}
