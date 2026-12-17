// =============================================================================
// Dewdrop — tray context menu, drawn like a Windows 11 context menu
//     src/74_tray_menu.cpp   (own translation unit; interface in src/dewdrop_api.h)
//
// A layered Direct2D popup: rounded corners, soft shadow, a light/dark palette that
// follows the system theme, compact padding, and direct control over the gap and
// alignment of the shortcut column. Submenus open on hover in a second window.
// =============================================================================

#include "dewdrop_api.h"

struct TrayMenuRow {
    std::wstring label;
    std::wstring shortcut;
    int  id = 0;
    int  submenu = -1;
    bool checked = false;
    bool arrow = false;
    bool sep = false;
};

struct TrayMenuLevel {
    std::vector<TrayMenuRow> rows;
    std::vector<RECT> rects;          // hit rectangles in window coordinates
    int w = 0, h = 0;                 // content size (without the shadow margin)
    int pad = 0, checkW = 0, gap = 0, arrowW = 0, itemH = 0, sepH = 0;
};

static const int LEVEL_ROOT = 0, LEVEL_SC = 1, LEVEL_MON = 2, LEVEL_COUNT = 3;
static TrayMenuLevel g_lv[LEVEL_COUNT];
static HWND g_menuWnd[LEVEL_COUNT];
static Surface g_menuSurf[LEVEL_COUNT];
static int g_hover[LEVEL_COUNT];
static int g_pressed[LEVEL_COUNT];
static int g_shadow = 0;
static bool g_menuOpen = false;
static int g_subOpen = -1;                  // which root row currently owns the visible submenu
static int g_subLevel = -1;
static int g_rootX = 0, g_rootY = 0;        // content origin on screen
static int g_subX = 0, g_subY = 0;
static RECT g_work{ 0, 0, 1920, 1080 };   // work area of the monitor the menu belongs to

static bool LightTheme() {
    DWORD v = 1, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v != 0;
}

static void AddRow(int level, TrayMenuRow r) {
    g_lv[level].rows.push_back(std::move(r));
}

static int MeasureText(IDWriteTextFormat* f, const std::wstring& s) {
    if (s.empty() || !f) return 0;
    IDWriteTextLayout* lay = nullptr;
    int w = 0;
    if (SUCCEEDED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 2000.f, 100.f, &lay)) && lay) {
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(lay->GetMetrics(&tm))) w = (int)(tm.widthIncludingTrailingWhitespace + 0.5f);
        lay->Release();
    }
    return w;
}

// Measures every level with the same paddings, so the shortcut column lines up.
static void LayoutLevel(int level) {
    TrayMenuLevel& L = g_lv[level];
    float sc = g_scale;
    int pad = (int)(8 * sc + 0.5f);
    // Keep the check column reserved on the root/monitor menus even while unchecked,
    // otherwise the label indent and width would jump when Do not disturb toggles.
    int checkW = (level != LEVEL_SC) ? (int)(15 * sc + 0.5f) : 0;
    int gap = (int)(10 * sc + 0.5f);
    int arrowW = (int)(10 * sc + 0.5f);
    int itemH = (int)(24 * sc + 0.5f);
    int sepH = (int)(8 * sc + 0.5f);
    int topPad = (int)(5 * sc + 0.5f), botPad = (int)(5 * sc + 0.5f);

    static IDWriteTextFormat* fL = nullptr;
    static IDWriteTextFormat* fS = nullptr;
    if (fL) fL->Release();
    if (fS) fS->Release();
    fL = MakeFormat(L"Segoe UI", 12.5f * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    fS = MakeFormat(L"Segoe UI", 12.0f * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
    int maxLabel = 0, maxRight = 0;
    for (const auto& r : L.rows) {
        if (r.sep) continue;
        maxLabel = std::max(maxLabel, MeasureText(fL, r.label));
        if (!r.shortcut.empty()) maxRight = std::max(maxRight, MeasureText(fS, r.shortcut));
        if (r.arrow) maxRight = std::max(maxRight, arrowW);
    }
    SafeRelease(fL);
    SafeRelease(fS);
    int width = pad + checkW + maxLabel + (maxRight ? gap + maxRight : 0) + pad;
    width = std::max(width, (int)(110 * sc));
    L.pad = pad; L.checkW = checkW; L.gap = gap; L.arrowW = arrowW;
    L.itemH = itemH; L.sepH = sepH;
    L.w = width;
    int y = topPad;
    L.rects.resize(L.rows.size());
    for (size_t i = 0; i < L.rows.size(); ++i) {
        int rh = L.rows[i].sep ? sepH : itemH;
        L.rects[i] = RECT{ g_shadow, g_shadow + y, g_shadow + width, g_shadow + y + rh };
        y += rh;
    }
    L.h = y + botPad;
}

static D2D1_COLOR_F Col(float r, float g, float b, float a = 1.0f) { return D2D1::ColorF(r, g, b, a); }

static void PaintMenu(int level) {
    TrayMenuLevel& L = g_lv[level];
    Surface& s = g_menuSurf[level];
    int W = L.w + 2 * g_shadow, H = L.h + 2 * g_shadow;
    if (!s.ensure(W, H)) return;
    float sc = g_scale;
    bool light = LightTheme();
    const D2D1_COLOR_F bg     = light ? Col(0.976f, 0.976f, 0.976f, 0.99f) : Col(0.173f, 0.173f, 0.173f, 0.99f);
    const D2D1_COLOR_F border = light ? Col(0.0f, 0.0f, 0.0f, 0.10f)     : Col(1.0f, 1.0f, 1.0f, 0.10f);
    const D2D1_COLOR_F hover  = light ? Col(0.0f, 0.0f, 0.0f, 0.065f)    : Col(1.0f, 1.0f, 1.0f, 0.08f);
    const D2D1_COLOR_F press  = light ? Col(0.0f, 0.0f, 0.0f, 0.10f)     : Col(1.0f, 1.0f, 1.0f, 0.12f);
    const D2D1_COLOR_F sepCol = light ? Col(0.0f, 0.0f, 0.0f, 0.09f)     : Col(1.0f, 1.0f, 1.0f, 0.10f);
    const D2D1_COLOR_F text   = light ? Col(0.105f, 0.105f, 0.105f, 1.0f) : Col(0.96f, 0.96f, 0.96f, 1.0f);
    const D2D1_COLOR_F muted  = light ? Col(0.36f, 0.36f, 0.36f, 1.0f)   : Col(0.70f, 0.70f, 0.70f, 1.0f);

    s.begin();
    D2D1_RECT_F card = D2D1::RectF((float)g_shadow, (float)g_shadow,
                                   (float)(g_shadow + L.w), (float)(g_shadow + L.h));
    float rad = 8 * sc;

    // soft drop shadow: a few expanding rounded rectangles with falling alpha
    for (int k = 6; k >= 1; --k) {
        float e = k * 1.1f * sc;
        s.br->SetColor(Col(0, 0, 0, 0.045f));
        s.rt->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(card.left - e, card.top - e + 2 * sc, card.right + e, card.bottom + e + 2 * sc),
            rad + e, rad + e), s.br);
    }

    s.br->SetColor(bg);
    s.rt->FillRoundedRectangle(D2D1::RoundedRect(card, rad, rad), s.br);
    s.br->SetColor(border);
    s.rt->DrawRoundedRectangle(D2D1::RoundedRect(card, rad, rad), s.br, std::max(1.0f, sc));

    IDWriteTextFormat* fL = MakeFormat(L"Segoe UI", 12.5f * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fS = MakeFormat(L"Segoe UI", 12.0f * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);

    for (size_t i = 0; i < L.rows.size(); ++i) {
        const TrayMenuRow& r = L.rows[i];
        const RECT& rc = L.rects[i];
        if (r.sep) {
            float y = (rc.top + rc.bottom) * 0.5f;
            s.br->SetColor(sepCol);
            s.rt->DrawLine(D2D1::Point2F(rc.left + 8 * sc, y), D2D1::Point2F(rc.right - 8 * sc, y),
                           s.br, std::max(1.0f, sc));
            continue;
        }
        bool hot = (int)i == g_hover[level];
        bool down = hot && (int)i == g_pressed[level];
        if (hot) {
            s.br->SetColor(down ? press : hover);
            s.rt->FillRoundedRectangle(D2D1::RoundedRect(
                D2D1::RectF(rc.left + 3 * sc, rc.top + 1 * sc, rc.right - 3 * sc, rc.bottom - 1 * sc),
                4 * sc, 4 * sc), s.br);
        }
        bool hasShortcut = !r.shortcut.empty();
        // label rect ends before the shortcut column
        float labelRight = (float)(rc.right - L.pad);
        if (hasShortcut && fS && fL) {
            int sw = MeasureText(fS, r.shortcut);
            labelRight = (float)(rc.right - L.pad - sw - L.gap);
        }
        if (fL) {
            s.br->SetColor(text);
            s.rt->DrawText(r.label.c_str(), (UINT32)r.label.size(), fL,
                           D2D1::RectF((float)(rc.left + L.pad + L.checkW), (float)rc.top, labelRight, (float)rc.bottom),
                           s.br);
        }
        if (hasShortcut && fS) {
            s.br->SetColor(muted);
            s.rt->DrawText(r.shortcut.c_str(), (UINT32)r.shortcut.size(), fS,
                           D2D1::RectF((float)rc.left, (float)rc.top, (float)(rc.right - L.pad), (float)rc.bottom),
                           s.br);
        }
        if (r.checked) {
            float cx = rc.left + L.pad + L.checkW * 0.5f;
            float cy = (rc.top + rc.bottom) * 0.5f;
            float u = 4.0f * sc;
            s.br->SetColor(text);
            float pw = std::max(1.2f, 1.6f * sc);
            s.rt->DrawLine(D2D1::Point2F(cx - u, cy), D2D1::Point2F(cx - u * 0.25f, cy + u * 0.7f), s.br, pw);
            s.rt->DrawLine(D2D1::Point2F(cx - u * 0.25f, cy + u * 0.7f), D2D1::Point2F(cx + u, cy - u * 0.8f), s.br, pw);
        }
        if (r.arrow) {
            float cx = rc.right - L.pad - L.arrowW * 0.5f;
            float cy = (rc.top + rc.bottom) * 0.5f;
            float u = 4.0f * sc;
            s.br->SetColor(muted);
            float pw = std::max(1.1f, 1.4f * sc);
            s.rt->DrawLine(D2D1::Point2F(cx - u * 0.4f, cy - u), D2D1::Point2F(cx + u * 0.4f, cy), s.br, pw);
            s.rt->DrawLine(D2D1::Point2F(cx + u * 0.4f, cy), D2D1::Point2F(cx - u * 0.4f, cy + u), s.br, pw);
        }
    }
    SafeRelease(fL);
    SafeRelease(fS);
    if (!s.end()) return;
    int x, y;
    if (level == LEVEL_ROOT) { x = g_rootX; y = g_rootY; }
    else { x = g_subX; y = g_subY; }
    s.present(x - g_shadow, y - g_shadow);
}

static void PositionWindow(int level, int contentX, int contentY) {
    TrayMenuLevel& L = g_lv[level];
    HWND h = g_menuWnd[level];
    const RECT& wa = g_work;
    int wx = contentX, wy = contentY;
    int W = L.w, H = L.h;
    if (wx + W > wa.right - 4) wx = wa.right - 4 - W;
    if (wx < wa.left + 4) wx = wa.left + 4;
    if (wy + H > wa.bottom - 4) wy = wa.bottom - 4 - H;
    if (wy < wa.top + 4) wy = wa.top + 4;
    if (level == LEVEL_ROOT) { g_rootX = wx; g_rootY = wy; }
    else { g_subX = wx; g_subY = wy; }
    SetWindowPos(h, HWND_TOPMOST, wx - g_shadow, wy - g_shadow,
                 W + 2 * g_shadow, H + 2 * g_shadow, SWP_NOACTIVATE);
}

static int HitRow(int level, int x, int y) {
    POINT pt{ x, y };
    for (size_t i = 0; i < g_lv[level].rects.size(); ++i)
        if (PtInRect(&g_lv[level].rects[i], pt)) return (int)i;
    return -1;
}

static void CloseMenu();

static void CloseSubmenu() {
    if (g_subLevel < 0) return;
    int old = g_subLevel;
    if (g_menuWnd[old]) ShowWindow(g_menuWnd[old], SW_HIDE);
    g_hover[old] = -1;
    g_pressed[old] = -1;
    g_subLevel = -1;
    g_subOpen = -1;
}

static void OpenSubmenu(int rootRow) {
    if (rootRow < 0 || rootRow >= (int)g_lv[LEVEL_ROOT].rows.size()) return;
    int sub = g_lv[LEVEL_ROOT].rows[rootRow].submenu;
    if (sub < 0) return;
    if (g_subOpen == rootRow && g_subLevel == sub) return;
    if (g_subLevel >= 0) {
        ShowWindow(g_menuWnd[g_subLevel], SW_HIDE);
        g_subLevel = -1;
    }
    g_subOpen = rootRow;
    g_subLevel = sub;
    g_hover[sub] = -1;
    g_pressed[sub] = -1;
    RECT rr = g_lv[LEVEL_ROOT].rects[rootRow];
    int anchorX = g_rootX + g_lv[LEVEL_ROOT].w + (int)(2 * g_scale);
    if (anchorX + g_lv[sub].w > g_work.right - 4)
        anchorX = g_rootX - g_lv[sub].w - (int)(2 * g_scale);
    int anchorY = g_rootY + (rr.top - g_shadow) - (int)(5 * g_scale + 0.5f);
    PositionWindow(sub, anchorX, anchorY);
    PaintMenu(sub);
    ShowWindow(g_menuWnd[sub], SW_SHOWNOACTIVATE);
    SetWindowPos(g_menuWnd[sub], HWND_TOPMOST, g_subX - g_shadow, g_subY - g_shadow,
                 g_lv[sub].w + 2 * g_shadow, g_lv[sub].h + 2 * g_shadow, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void CloseMenu() {
    if (!g_menuOpen) return;
    g_menuOpen = false;
    for (int i = 0; i < LEVEL_COUNT; ++i) {
        if (g_menuWnd[i] && IsWindowVisible(g_menuWnd[i])) ShowWindow(g_menuWnd[i], SW_HIDE);
        g_hover[i] = -1;
        g_pressed[i] = -1;
    }
    g_subOpen = g_subLevel = -1;
    PostMessageW(g_main, WM_NULL, 0, 0);
}

static void ActivateRow(int level, int row) {
    if (row < 0 || row >= (int)g_lv[level].rows.size()) return;
    const TrayMenuRow& r = g_lv[level].rows[row];
    if (r.sep) return;
    if (r.submenu >= 0) { OpenSubmenu(row); return; }
    int id = r.id;
    CloseMenu();
    if (id) PostMessageW(g_main, WM_COMMAND, (WPARAM)id, 0);
}

static int NextRow(int level, int from, int dir) {
    int n = (int)g_lv[level].rows.size();
    if (!n) return -1;
    int i = from;
    for (int k = 0; k < n; ++k) {
        i = (i + dir + n) % n;
        if (!g_lv[level].rows[i].sep) return i;
    }
    return -1;
}

static void HoverRoot(int row) {
    if (row != g_hover[LEVEL_ROOT]) {
        g_hover[LEVEL_ROOT] = row;
        g_pressed[LEVEL_ROOT] = -1;
        PaintMenu(LEVEL_ROOT);
    }
    if (row >= 0 && g_lv[LEVEL_ROOT].rows[row].submenu >= 0) OpenSubmenu(row);
    else CloseSubmenu();
}

LRESULT CALLBACK TrayMenuProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    int level = (h == g_menuWnd[LEVEL_ROOT]) ? LEVEL_ROOT : (h == g_menuWnd[LEVEL_SC] ? LEVEL_SC : LEVEL_MON);
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return level == LEVEL_ROOT ? MA_ACTIVATE : MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(l), y = (short)HIWORD(l);
        int row = HitRow(level, x, y);
        if (level == LEVEL_ROOT) {
            HoverRoot(row);
        } else {
            if (row != g_hover[level]) { g_hover[level] = row; PaintMenu(level); }
        }
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, h, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (level == LEVEL_ROOT) {
            if (g_subLevel < 0 && g_hover[LEVEL_ROOT] >= 0) {
                g_hover[LEVEL_ROOT] = -1;
                PaintMenu(LEVEL_ROOT);
            }
        } else if (g_hover[level] >= 0) {
            g_hover[level] = -1;
            PaintMenu(level);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        int row = HitRow(level, (short)LOWORD(l), (short)HIWORD(l));
        g_pressed[level] = row;
        if (row >= 0) PaintMenu(level);
        return 0;
    }
    case WM_LBUTTONUP: {
        int row = HitRow(level, (short)LOWORD(l), (short)HIWORD(l));
        int was = g_pressed[level];
        g_pressed[level] = -1;
        if (row != was) { PaintMenu(level); return 0; }
        ActivateRow(level, row);
        return 0;
    }
    case WM_RBUTTONUP:
        CloseMenu();
        return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) { CloseMenu(); return 0; }
        if (level == LEVEL_ROOT) {
            if (w == VK_DOWN || w == VK_UP) {
                int dir = (w == VK_DOWN) ? 1 : -1;
                int row = NextRow(LEVEL_ROOT, g_hover[LEVEL_ROOT] < 0 ? (dir > 0 ? -1 : 0) : g_hover[LEVEL_ROOT], dir);
                if (row >= 0) HoverRoot(row);
                return 0;
            }
            if (w == VK_RIGHT) {
                if (g_hover[LEVEL_ROOT] >= 0) OpenSubmenu(g_hover[LEVEL_ROOT]);
                return 0;
            }
            if (w == VK_RETURN && g_hover[LEVEL_ROOT] >= 0) {
                ActivateRow(LEVEL_ROOT, g_hover[LEVEL_ROOT]);
                return 0;
            }
        }
        return 0;
    case WM_ACTIVATE:
        if (level == LEVEL_ROOT && LOWORD(w) == WA_INACTIVE) CloseMenu();
        return 0;
    case WM_CLOSE:
        CloseMenu();
        return 0;
    case WM_DESTROY:
        g_menuSurf[level].release();
        g_menuWnd[level] = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void ShowTrayMenu() {
    HideCountPanel();
    if (g_menuOpen) { CloseMenu(); return; }

    for (int i = 0; i < LEVEL_COUNT; ++i) { g_lv[i].rows.clear(); g_lv[i].rects.clear(); g_hover[i] = -1; g_pressed[i] = -1; }
    g_shadow = std::max(4, (int)(11 * g_scale + 0.5f));

    // ---- root ----
    std::wstring drankSc = ShortcutText(SC_DRANK);
    std::wstring dndSc = ShortcutText(SC_DND);
    std::wstring dndLabel = g_gamePause && !g_reminderOff ? L"Do not disturb (game)" : L"Do not disturb";
    AddRow(LEVEL_ROOT, { L"Now, drinked water", drankSc, ID_DRANK_NOW, -1, false, false, false });
    AddRow(LEVEL_ROOT, { dndLabel, dndSc, ID_DND_TOGGLE, -1, (g_reminderOff || g_gamePause), false, false });
    AddRow(LEVEL_ROOT, { L"Shortcuts", L"", 0, LEVEL_SC, false, true, false });
    AddRow(LEVEL_ROOT, { L"System monitor position", L"", 0, LEVEL_MON, false, true, false });
    AddRow(LEVEL_ROOT, { L"", L"", 0, -1, false, false, true });
    AddRow(LEVEL_ROOT, { L"Enable autostart", L"", ID_AUTOSTART, -1, AutostartEnabled(), false, false });
    AddRow(LEVEL_ROOT, { L"", L"", 0, -1, false, false, true });
    AddRow(LEVEL_ROOT, { L"Exit", L"", ID_EXIT, -1, false, false, false });

    // ---- Shortcuts (labels only, tight margins) ----
    AddRow(LEVEL_SC, { L"Always on Top", L"", ID_SC_AOT, -1, false, false, false });
    AddRow(LEVEL_SC, { L"Drinked water", L"", ID_SC_DRANK, -1, false, false, false });
    AddRow(LEVEL_SC, { L"Don't disturb", L"", ID_SC_DND, -1, false, false, false });

    // ---- System monitor position ----
    AddRow(LEVEL_MON, { L"Left side of taskbar", L"", ID_MON_LEFT, -1, !g_monRight, false, false });
    AddRow(LEVEL_MON, { L"Right side of taskbar", L"", ID_MON_RIGHT, -1, g_monRight, false, false });

    for (int i = 0; i < LEVEL_COUNT; ++i) LayoutLevel(i);

    if (!g_menuWnd[LEVEL_ROOT]) {
        g_menuWnd[LEVEL_ROOT] = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                                                L"DewdropTrayMenu", L"", WS_POPUP, 0, 0, 1, 1,
                                                nullptr, nullptr, g_inst, nullptr);
        g_menuSurf[LEVEL_ROOT].hwnd = g_menuWnd[LEVEL_ROOT];
        g_menuWnd[LEVEL_SC] = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                              L"DewdropTrayMenu", L"", WS_POPUP, 0, 0, 1, 1,
                                              nullptr, nullptr, g_inst, nullptr);
        g_menuSurf[LEVEL_SC].hwnd = g_menuWnd[LEVEL_SC];
        g_menuWnd[LEVEL_MON] = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                               L"DewdropTrayMenu", L"", WS_POPUP, 0, 0, 1, 1,
                                               nullptr, nullptr, g_inst, nullptr);
        g_menuSurf[LEVEL_MON].hwnd = g_menuWnd[LEVEL_MON];
    }
    if (!g_menuWnd[LEVEL_ROOT]) { g_menuOpen = false; return; }

    POINT pt;
    GetCursorPos(&pt);
    // clamp to the monitor under the pointer (not always the primary monitor)
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO moi{ sizeof(moi) };
    if (mon && GetMonitorInfoW(mon, &moi)) g_work = moi.rcWork;
    else g_work = WorkArea();
    g_menuOpen = true;
    g_subOpen = g_subLevel = -1;
    int x = pt.x, y = pt.y - g_lv[LEVEL_ROOT].h;      // bottom aligned with the pointer, like TPM_BOTTOMALIGN
    PositionWindow(LEVEL_ROOT, x, y);
    PaintMenu(LEVEL_ROOT);
    ShowWindow(g_menuWnd[LEVEL_ROOT], SW_SHOW);
    SetForegroundWindow(g_menuWnd[LEVEL_ROOT]);
    SetFocus(g_menuWnd[LEVEL_ROOT]);
}
