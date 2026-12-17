// =============================================================================
// Dewdrop — always on top: shortcut capture card
//     src/73_aot_card.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ---- Activation shortcut card (tray: Always on top) --------------------------
Surface g_aotCapSurf;
DWORD   g_aotPendMods = AOT_DEF_MODS;
UINT    g_aotPendKey  = AOT_DEF_KEY;
static int g_scEditing = SC_AOT;               // which action the card is editing
static std::wstring g_aotWarn;                 // amber warning line, empty when fine
static int     g_aotHot;                       // 0 none, 1 save, 2 cancel, 3 reset, 4 clear, 5 close
static int     g_aotPressed;                   // same ids while the button is held down

static int AotCardHit(const struct AotCardGeom& g, POINT pt);

struct AotCardGeom {
    float sc;                       // DPI scale everything below was derived from
    int w, h;
    int margin;                     // side margin, also the card radius reference
    RECT chips, save, cancel;       // interactive areas
    RECT resetHit, clearHit;
    RECT closeHit;                  // the X in the top-right corner
    RECT warn;                      // amber warning banner (drawn only when there is a message)
};
AotCardGeom AotCardLayout() {
    AotCardGeom g{};
    float sc = g_scale;
    g.sc = sc;
    g.margin = (int)(28 * sc);
    g.w = (int)(560 * sc);
    g.h = (int)(430 * sc);
    g.closeHit = { g.w - (int)(44 * sc), 0, g.w, (int)(44 * sc) };
    g.warn = { g.margin, (int)(246 * sc), g.w - g.margin, (int)(300 * sc) };
    g.chips  = { g.margin, (int)(92 * g_scale), g.w - g.margin, (int)(196 * g_scale) };
    g.resetHit = { (int)(150 * g_scale), (int)(204 * g_scale), (int)(250 * g_scale), (int)(234 * g_scale) };
    g.clearHit = { (int)(300 * g_scale), (int)(204 * g_scale), (int)(410 * g_scale), (int)(234 * g_scale) };
    int bw = (g.w - g.margin * 2 - (int)(12 * g_scale)) / 2;
    g.save   = { g.margin, g.h - (int)(64 * g_scale), g.margin + bw, g.h - (int)(24 * g_scale) };
    g.cancel = { g.save.right + (int)(12 * g_scale), g.save.top, g.w - g.margin, g.save.bottom };
    return g;
}

// Hotkeys Windows already owns: saving one of those would simply not work.
bool AotIsSystemHotkey(DWORD mods, UINT key) {
    const DWORD CTRL = MOD_CONTROL, ALT = MOD_ALT, SHIFT = MOD_SHIFT, WIN = MOD_WIN;
    struct { DWORD mods; UINT key; } reserved[] = {
        { WIN, 'L' }, { WIN, 'D' }, { WIN, 'E' }, { WIN, 'R' }, { WIN, 'I' }, { WIN, 'S' },
        { WIN, 'A' }, { WIN, 'X' }, { WIN, 'M' }, { WIN, 'P' }, { WIN, 'V' }, { WIN, 'W' },
        { WIN, 'N' }, { WIN, 'K' }, { WIN, 'G' }, { WIN, 'U' }, { WIN, VK_TAB },
        { WIN, VK_LEFT }, { WIN, VK_RIGHT }, { WIN, VK_UP }, { WIN, VK_DOWN },
        { WIN, VK_HOME }, { WIN, VK_PAUSE }, { WIN | SHIFT, 'S' }, { WIN | SHIFT, VK_LEFT },
        { WIN | SHIFT, VK_RIGHT }, { WIN | CTRL, 'D' }, { WIN | CTRL, VK_LEFT },
        { WIN | CTRL, VK_RIGHT }, { WIN | CTRL, 'F' }, { WIN | CTRL, VK_F4 },
        { ALT, VK_TAB }, { ALT, VK_F4 }, { ALT, VK_ESCAPE }, { ALT, VK_SPACE },
        { CTRL | ALT, VK_DELETE }, { CTRL | SHIFT, VK_ESCAPE }, { CTRL, VK_ESCAPE },
    };
    for (const auto& r : reserved)
        if (r.mods == mods && r.key == key) return true;
    return false;
}

// Works out the amber line under the chips.
void AotValidate(DWORD mods, UINT key) {
    g_aotWarn.clear();
    if (!mods && !key) return;                          // nothing pressed yet / "Clear"
    if (!mods) {
        g_aotWarn = L"A shortcut should start with Windows key, Ctrl, Alt or Shift.";
        return;
    }
    if (!key) {                                         // modifiers only: not a usable shortcut
        g_aotWarn = L"A shortcut needs a normal key as well as Windows key, Ctrl, Alt or Shift.";
        return;
    }
    if (AotIsSystemHotkey(mods, key)) {
        g_aotWarn = L"This shortcut is already in use by a default system shortcut.";
        return;
    }
    for (int i = 0; i < SC_COUNT; ++i) {
        if (i == g_scEditing) continue;
        if (ShortcutMods(i) == mods && ShortcutKey(i) == key) {
            g_aotWarn = ShortcutText(i) + L" is already used by \"" + ShortcutName(i) + L"\".";
            return;
        }
    }
}

void HideAotCapture() {
    if (!g_aotCapturing) return;
    g_aotCapturing = false;
    UpdateKeyHook();
    if (g_aotCapWnd) ShowWindow(g_aotCapWnd, SW_HIDE);
}

static void DrawChip(Surface& s, int x, int y, int w, int h, const wchar_t* text) {
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
        D2D1::RectF((float)x, (float)y, (float)(x + w), (float)(y + h)), 7 * g_scale, 7 * g_scale);
    s.br->SetColor(D2D1::ColorF(0.16f, 0.38f, 0.78f, 1.0f));
    s.rt->FillRoundedRectangle(rr, s.br);
    IDWriteTextFormat* f = MakeFormat(L"Segoe UI", 14.5f * g_scale, DWRITE_FONT_WEIGHT_BOLD,
                                      DWRITE_TEXT_ALIGNMENT_CENTER);
    if (f) {
        s.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
        s.rt->DrawText(text, (UINT32)wcslen(text), f,
                       D2D1::RectF((float)x, (float)y, (float)(x + w), (float)(y + h)), s.br);
        f->Release();
    }
}

static void DrawLink(Surface& s, const RECT& r, const wchar_t* glyph, const wchar_t* text, int kind) {
    IDWriteTextFormat* f = MakeFormat(L"Segoe UI", 13 * g_scale, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_TEXT_ALIGNMENT_CENTER);
    if (!f) return;
    std::wstring s2 = std::wstring(glyph) + L"  " + text;
    float a = kind == 2 ? 0.65f : (kind == 1 ? 1.0f : 0.85f);
    s.br->SetColor(D2D1::ColorF(0.62f, 0.85f, 1.0f, a));
    s.rt->DrawText(s2.c_str(), (UINT32)s2.size(), f,
                   D2D1::RectF((float)r.left, (float)r.top, (float)r.right, (float)r.bottom), s.br);
    f->Release();
}

// key only (no modifiers), used for the chips
// Turns the pressed keys into modifiers + the final key (for validation and saving).
void AotPendingFromLive() {
    DWORD mods = 0;
    UINT key = 0;
    for (UINT vk : g_aotLive) {
        switch (vk) {
        case VK_LWIN: case VK_RWIN: mods |= MOD_WIN; break;
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: mods |= MOD_CONTROL; break;
        case VK_MENU: case VK_LMENU: case VK_RMENU: mods |= MOD_ALT; break;
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: mods |= MOD_SHIFT; break;
        default: key = vk; break;                 // the last ordinary key wins
        }
    }
    g_aotPendMods = mods;
    g_aotPendKey = key;
}

std::wstring AotChipName(UINT vk) {
    switch (vk) {
    case VK_LWIN: case VK_RWIN: return L"Win";
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return L"Ctrl";
    case VK_MENU: case VK_LMENU: case VK_RMENU: return L"Alt";
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return L"Shift";
    default: return AotKeyName2(vk);
    }
}

std::wstring AotKeyName2(UINT key) {
    if (!key) return L"";
    wchar_t one[16] = {};
    if ((key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z')) one[0] = (wchar_t)key;
    else if (key >= VK_F1 && key <= VK_F24) swprintf(one, ARRAYSIZE(one), L"F%u", key - VK_F1 + 1);
    else {
        UINT sc = MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
        if (GetKeyNameTextW((LONG)(sc << 16), one, ARRAYSIZE(one)) <= 0)
            swprintf(one, ARRAYSIZE(one), L"0x%02X", key);
    }
    return one;
}

static int AotCardHit(const AotCardGeom& g, POINT pt) {
    if (PtInRect(&g.save, pt)) return 1;
    if (PtInRect(&g.cancel, pt)) return 2;
    if (PtInRect(&g.resetHit, pt)) return 3;
    if (PtInRect(&g.clearHit, pt)) return 4;
    if (PtInRect(&g.closeHit, pt)) return 5;
    return 0;
}

// kind: 0 normal, 1 hover, 2 pressed
static void DrawCardButton(Surface& s, const RECT& r, const wchar_t* label, bool primary, int kind) {
    D2D1_ROUNDED_RECT br = D2D1::RoundedRect(
        D2D1::RectF((float)r.left, (float)r.top, (float)r.right, (float)r.bottom), 7 * g_scale, 7 * g_scale);
    D2D1_COLOR_F fill = primary ? D2D1::ColorF(0.16f, 0.38f, 0.78f, 1.0f) : D2D1::ColorF(1, 1, 1, 0.08f);
    if (kind == 1) fill = primary ? D2D1::ColorF(0.20f, 0.45f, 0.88f, 1.0f) : D2D1::ColorF(1, 1, 1, 0.14f);
    if (kind == 2) fill = primary ? D2D1::ColorF(0.12f, 0.30f, 0.64f, 1.0f) : D2D1::ColorF(1, 1, 1, 0.05f);
    s.br->SetColor(fill);
    s.rt->FillRoundedRectangle(br, s.br);
    s.br->SetColor(primary ? D2D1::ColorF(0.35f, 0.62f, 1.0f, 0.9f) : D2D1::ColorF(1, 1, 1, 0.22f));
    s.rt->DrawRoundedRectangle(br, s.br, std::max(1.0f, g_scale));
    IDWriteTextFormat* f = MakeFormat(L"Segoe UI", 13.5f * g_scale, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                      DWRITE_TEXT_ALIGNMENT_CENTER);
    if (f) {
        float dy = (kind == 2) ? 1.0f * g_scale : 0.0f;         // pressed: text sinks a pixel
        s.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
        s.rt->DrawText(label, (UINT32)wcslen(label), f,
                       D2D1::RectF((float)r.left, (float)r.top + dy, (float)r.right, (float)r.bottom + dy),
                       s.br);
        f->Release();
    }
}

void RenderAotCapture() {
    DewScope perfScope(L"aot");
    if (!g_aotCapWnd) return;
    AotCardGeom g = AotCardLayout();
    Surface& s = g_aotCapSurf;
    if (!s.ensure(g.w, g.h)) return;
    s.begin();

    // ---- the network-activity look: dark navy panel with a blue glow on top ----
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
        D2D1::RectF(1, 1, g.w - 1.0f, g.h - 1.0f), 18 * g_scale, 18 * g_scale);
    s.br->SetColor(D2D1::ColorF(0.05f, 0.07f, 0.10f, 0.97f));
    s.rt->FillRoundedRectangle(rr, s.br);
    ID2D1RoundedRectangleGeometry* geo = nullptr;
    g_d2d->CreateRoundedRectangleGeometry(rr, &geo);
    D2D1_GRADIENT_STOP gs[] = { {0.0f, D2D1::ColorF(0.25f, 0.55f, 1.0f, 0.28f)},
                                {1.0f, D2D1::ColorF(0.25f, 0.55f, 1.0f, 0.0f)} };
    ID2D1GradientStopCollection* coll = nullptr;
    ID2D1LinearGradientBrush* glow = nullptr;
    if (SUCCEEDED(s.rt->CreateGradientStopCollection(gs, 2, &coll)) &&
        SUCCEEDED(s.rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 96 * g_scale)), coll, &glow))) {
        if (geo) s.rt->FillGeometry(geo, glow);
    }
    SafeRelease(glow);
    SafeRelease(coll);
    SafeRelease(geo);
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.16f));
    s.rt->DrawRoundedRectangle(rr, s.br, std::max(1.0f, g_scale));

    IDWriteTextFormat* ft = MakeFormat(L"Segoe UI", 20 * g_scale, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fs = MakeFormat(L"Segoe UI", 13 * g_scale, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (ft) {
        wchar_t title[128];
        swprintf(title, ARRAYSIZE(title), L"%ls shortcut", ShortcutName(g_scEditing));
        s.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
        s.rt->DrawText(title, (UINT32)wcslen(title), ft,
                       D2D1::RectF(28 * g_scale, 18 * g_scale, g.w - 60 * g_scale, 50 * g_scale), s.br);
        ft->Release();
    }
    if (fs) {
        s.br->SetColor(D2D1::ColorF(0.66f, 0.73f, 0.83f, 1));
        s.rt->DrawText(L"A shortcut should start with Windows key, Ctrl, Alt or Shift.", 60, fs,
                       D2D1::RectF(28 * g_scale, 52 * g_scale, g.w - 40 * g_scale, 80 * g_scale), s.br);
        fs->Release();
    }
    // close X: centred in closeHit so drawing and clicking agree
    {
        float cx = (g.closeHit.left + g.closeHit.right) * 0.5f, cy = (g.closeHit.top + g.closeHit.bottom) * 0.5f;
        float d = 7 * g_scale;
        s.br->SetColor(D2D1::ColorF(1, 1, 1, (g_aotHot == 5 || g_aotPressed == 5) ? 1.0f : 0.55f));
        float pw = std::max(1.5f, 1.6f * g_scale);
        s.rt->DrawLine(D2D1::Point2F(cx - d, cy - d), D2D1::Point2F(cx + d, cy + d), s.br, pw);
        s.rt->DrawLine(D2D1::Point2F(cx - d, cy + d), D2D1::Point2F(cx + d, cy - d), s.br, pw);
    }

    // ---- chip well ----
    D2D1_ROUNDED_RECT well = D2D1::RoundedRect(
        D2D1::RectF((float)g.chips.left, (float)g.chips.top, (float)g.chips.right, (float)g.chips.bottom),
        12 * g_scale, 12 * g_scale);
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.04f));
    s.rt->FillRoundedRectangle(well, s.br);
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.08f));
    s.rt->DrawRoundedRectangle(well, s.br, std::max(1.0f, g_scale));

    // chips: exactly three slots, filled in the order the keys were pressed
    {
        std::vector<std::wstring> labels;
        for (UINT vk : g_aotLive) {
            if (labels.size() >= 3) break;
            labels.push_back(AotChipName(vk));
        }
        while (labels.size() < 3) labels.push_back(L"\x2014");   // empty slot
        int ch = (int)(56 * g_scale), gap = (int)(10 * g_scale);
        int total = 0;
        std::vector<int> widths;
        IDWriteTextFormat* fw = MakeFormat(L"Segoe UI", 14.5f * g_scale, DWRITE_FONT_WEIGHT_BOLD,
                                           DWRITE_TEXT_ALIGNMENT_CENTER);
        for (auto& l : labels) {
            int cw = (int)(58 * g_scale);
            if (fw) {
                IDWriteTextLayout* lay = nullptr;
                if (SUCCEEDED(g_dw->CreateTextLayout(l.c_str(), (UINT32)l.size(), fw, 300 * g_scale,
                                                     ch * 1.0f, &lay)) && lay) {
                    DWRITE_TEXT_METRICS tm{};
                    if (SUCCEEDED(lay->GetMetrics(&tm))) cw = (int)(tm.width + 44 * g_scale);
                    lay->Release();
                }
            }
            widths.push_back(cw);
            total += cw;
        }
        SafeRelease(fw);
        total += gap * 2;
        int x = g.chips.left + ((g.chips.right - g.chips.left) - total) / 2;
        int y = g.chips.top + ((g.chips.bottom - g.chips.top) - ch) / 2;
        for (size_t i = 0; i < labels.size(); ++i) {
            bool empty = labels[i] == L"\x2014";
            if (empty) {
                D2D1_ROUNDED_RECT rr2 = D2D1::RoundedRect(
                    D2D1::RectF((float)x, (float)y, (float)(x + widths[i]), (float)(y + ch)), 7 * g_scale, 7 * g_scale);
                s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.05f));
                s.rt->FillRoundedRectangle(rr2, s.br);
                s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.12f));
                s.rt->DrawRoundedRectangle(rr2, s.br, std::max(1.0f, g_scale));
                IDWriteTextFormat* fe = MakeFormat(L"Segoe UI", 14 * g_scale, DWRITE_FONT_WEIGHT_BOLD,
                                                   DWRITE_TEXT_ALIGNMENT_CENTER);
                if (fe) {
                    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.18f));
                    s.rt->DrawText(L"\x2014", 1, fe,
                                   D2D1::RectF((float)x, (float)y, (float)(x + widths[i]), (float)(y + ch)), s.br);
                    fe->Release();
                }
            } else {
                DrawChip(s, x, y, widths[i], ch, labels[i].c_str());
            }
            x += widths[i] + gap;
        }
    }

    DrawLink(s, g.resetHit, L"\x21BB", L"Reset", g_aotPressed == 3 ? 2 : (g_aotHot == 3 ? 1 : 0));
    DrawLink(s, g.clearHit, L"\x2715", L"Clear", g_aotPressed == 4 ? 2 : (g_aotHot == 4 ? 1 : 0));

    // ---- amber warning line ----
    if (!g_aotWarn.empty()) {
        D2D1_ROUNDED_RECT wr = D2D1::RoundedRect(
            D2D1::RectF((float)g.warn.left, (float)g.warn.top, (float)g.warn.right, (float)g.warn.bottom),
            10 * g_scale, 10 * g_scale);
        s.br->SetColor(D2D1::ColorF(0.85f, 0.64f, 0.16f, 0.18f));
        s.rt->FillRoundedRectangle(wr, s.br);
        s.br->SetColor(D2D1::ColorF(0.95f, 0.76f, 0.30f, 0.55f));
        s.rt->DrawRoundedRectangle(wr, s.br, std::max(1.0f, g_scale));
        IDWriteTextFormat* fw2 = MakeFormat(L"Segoe UI", 12.5f * g_scale, DWRITE_FONT_WEIGHT_NORMAL,
                                            DWRITE_TEXT_ALIGNMENT_LEADING);
        if (fw2) {
            s.br->SetColor(D2D1::ColorF(0.98f, 0.86f, 0.55f, 1));
            s.rt->DrawText(g_aotWarn.c_str(), (UINT32)g_aotWarn.size(), fw2,
                           D2D1::RectF(g.warn.left + 16 * g_scale, g.warn.top + 8 * g_scale,
                                       g.warn.right - 12 * g_scale, g.warn.bottom - 8 * g_scale), s.br);
            fw2->Release();
        }
    }

    // ---- Save / Cancel (with hover and pressed feedback) ----
    DrawCardButton(s, g.save, L"Save",
                   true, g_aotPressed == 1 ? 2 : (g_aotHot == 1 ? 1 : 0));
    DrawCardButton(s, g.cancel, L"Cancel",
                   false, g_aotPressed == 2 ? 2 : (g_aotHot == 2 ? 1 : 0));

    if (!s.end()) return;
    RECT wa = WorkArea();
    int x = wa.left + (wa.right - wa.left - g.w) / 2;
    int y = wa.top + (wa.bottom - wa.top - g.h) / 2;
    SetWindowPos(g_aotCapWnd, HWND_TOPMOST, x, y, g.w, g.h, SWP_NOACTIVATE);
    s.present(x, y);
}

static void AotCommitShortcut() {
    if (!g_aotPendMods && !g_aotPendKey) {              // nothing typed (e.g. after "Clear")
        g_aotWarn = L"Press the keys for the new shortcut (for example Alt+Shift+Z).";
        RenderAotCapture();
        return;                                         // card stays open and keeps listening
    }
    AotValidate(g_aotPendMods, g_aotPendKey);           // modifiers, a normal key, system and app conflicts
    if (!g_aotWarn.empty()) {
        RenderAotCapture();
        return;
    }

    const DWORD oldMods = ShortcutMods(g_scEditing);
    const UINT  oldKey = ShortcutKey(g_scEditing);
    ShortcutSet(g_scEditing, g_aotPendMods, g_aotPendKey);
    if (!ShortcutRegisterOne(g_scEditing)) {            // taken by someone else: keep the old one
        ShortcutSet(g_scEditing, oldMods, oldKey);
        ShortcutRegisterOne(g_scEditing);
        g_aotWarn = L"Another program is already using this shortcut.";
        RenderAotCapture();
        return;                                         // card stays open
    }
    ShortcutsSave();
    HideAotCapture();
}

LRESULT CALLBACK AotCaptureProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    AotCardGeom g = AotCardLayout();
    POINT pt{ (short)LOWORD(l), (short)HIWORD(l) };
    switch (m) {
    case WM_MOUSEMOVE: {
        int hot = AotCardHit(g, pt);
        if (hot != g_aotHot) { g_aotHot = hot; RenderAotCapture(); }
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, h, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_aotHot) { g_aotHot = 0; RenderAotCapture(); }   // keep "pressed": the button may still fire
        return 0;
    case WM_LBUTTONDOWN:
        g_aotPressed = AotCardHit(g, pt);
        if (g_aotPressed) RenderAotCapture();
        SetCapture(h);
        return 0;
    case WM_LBUTTONUP: {
        int hit = AotCardHit(g, pt);
        int pressed = g_aotPressed;
        g_aotPressed = 0;
        if (GetCapture() == h) ReleaseCapture();
        RenderAotCapture();
        if (pressed && hit == pressed) {
            if (hit == 1) { AotCommitShortcut(); return 0; }
            if (hit == 2 || hit == 5) { HideAotCapture(); return 0; }
            if (hit == 3) {                         // reset to this action's default
                g_aotLive.clear();
                g_aotLive.push_back(VK_MENU);        // Alt
                g_aotLive.push_back(VK_SHIFT);       // Shift
                g_aotLive.push_back(ShortcutDefaultKey(g_scEditing));
                AotPendingFromLive();
                AotValidate(g_aotPendMods, g_aotPendKey);
                RenderAotCapture();
            }
            if (hit == 4) {
                g_aotLive.clear();
                AotPendingFromLive();
                AotValidate(0, 0);
                RenderAotCapture();
            }
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) { HideAotCapture(); return 0; }
        return 0;
    case WM_CLOSE:
        HideAotCapture();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void ShowShortcutCapture(int id) {
    if (!g_aotCapWnd) return;
    if (id < 0 || id >= SC_COUNT) id = SC_AOT;
    g_scEditing = id;
    // show the shortcut that is in use right now, then wait for new keys
    g_aotLive.clear();
    DWORD mods = ShortcutMods(id);
    UINT key = ShortcutKey(id);
    if (mods & MOD_WIN) g_aotLive.push_back(VK_LWIN);
    if (mods & MOD_CONTROL) g_aotLive.push_back(VK_CONTROL);
    if (mods & MOD_ALT) g_aotLive.push_back(VK_MENU);
    if (mods & MOD_SHIFT) g_aotLive.push_back(VK_SHIFT);
    if (key) g_aotLive.push_back(key);
    for (int i = 0; i < 256; ++i) g_aotKeyDown[i] = false;
    AotPendingFromLive();
    g_aotHot = 0;
    g_aotPressed = 0;
    AotValidate(g_aotPendMods, g_aotPendKey);
    g_aotCapturing = true;
    UpdateKeyHook();
    RenderAotCapture();
    ShowWindow(g_aotCapWnd, SW_SHOW);
    SetForegroundWindow(g_aotCapWnd);
    SetFocus(g_aotCapWnd);
}
