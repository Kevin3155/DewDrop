// =============================================================================
// Dewdrop — network activity panel (one row per process, double click to end it)
//     src/61b_net_panel.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// 🌐 Network activity per process — click the taskbar monitor to open it.
// TCP byte counters come from the TCP extended statistics (the app runs elevated).
// ----------------------------------------------------------------------------
HWND    g_netWnd;
volatile LONG g_netOpen;          // written by the UI thread, read by the sampler
bool NetPanelOpen() { return InterlockedCompareExchange(&g_netOpen, 1, 1) == 1; }
Surface g_netSurf;
DWORD   g_netSelPid, g_netHoverPid;
int     g_netHot;        // 0 none, 1 X, 10 + row
int     g_netScroll;
bool    g_netSkipUp;     // a double click also sends a button-up: ignore it
static bool g_netFrozen;               // the table holds still so it can be read
bool NetFrozen() { return g_netFrozen; }
void NetSetFrozen(bool frozen) { g_netFrozen = frozen; }
bool    g_netConfirmOpen;              // "end process / stop service?" dialog
bool    g_netConfirmTree;              // the confirm dialog ends a process tree
bool    g_netErrorOpen;                // result dialog
bool    g_netInfoOpen;                 // neutral result dialog (tree ended)
wchar_t g_netInfoTitle[64];
wchar_t g_netInfoText[400];
ProcNetRow g_netConfirmRow;            // row the confirm dialog is about
wchar_t g_netErrorText[320];           // message shown by the result dialog
static D2D1_RECT_F g_netDlgPrimary, g_netDlgCancel, g_netDlgTree;
std::vector<ProcNetRow> g_netRows;


NetGeom NetGeometry() {
    float sc = g_scale;
    NetGeom g;
    g.w = 724 * sc;
    g.h = 600 * sc;
    g.rowTop = 150 * sc;
    g.rowH = 40 * sc;
    g.visible = 9;
    g.x = D2D1::RectF(g.w - 46 * sc, 16 * sc, g.w - 16 * sc, 46 * sc);
    return g;
}

NetActionGeom NetActionLayout() {
    float sc = g_scale;
    float y = 518 * sc, h = 32 * sc, x = 22 * sc, gap = 6 * sc;
    auto next = [&](float w) {
        D2D1_RECT_F r = D2D1::RectF(x, y, x + w * sc, y + h);
        x += (w + 6) * sc;
        return r;
    };
    NetActionGeom a;
    a.location = next(114);
    (void)gap;
    return a;
}

// One formatter for totals and rates: FormatAmount(x, false, ...) prints "3.2 MB",
// FormatAmount(x, true, ...) prints "3.2 MB/s".
void FormatAmount(double b, bool perSecond, wchar_t* buf, size_t n) {
    if (b < 1.0) { swprintf(buf, n, L"\x2014"); return; }
    const wchar_t* suffix = perSecond ? L"/s" : L"";
    if (b < 1024.0) swprintf(buf, n, L"%.0f B%ls", b, suffix);
    else if (b < 1024.0 * 1024.0) swprintf(buf, n, L"%.1f KB%ls", b / 1024.0, suffix);
    else if (b < 1024.0 * 1024.0 * 1024.0) swprintf(buf, n, L"%.1f MB%ls", b / (1024.0 * 1024.0), suffix);
    else swprintf(buf, n, L"%.2f GB%ls", b / (1024.0 * 1024.0 * 1024.0), suffix);
}

// 0 = nothing, 1 = X, 6 = pause, 10 + row = row, 20 = footer action,
// 300 = primary dialog button, 301 = cancel, 303 = end process tree
int NetHit(float x, float y) {
    NetGeom g = NetGeometry();
    float sc = g_scale;
    if (g_netErrorOpen || g_netConfirmOpen || g_netInfoOpen) {   // modal dialogs
        if (InRect(g_netDlgPrimary, x, y)) return 300;
        if (g_netConfirmOpen && InRect(g_netDlgTree, x, y)) return 303;
        if (g_netConfirmOpen && InRect(g_netDlgCancel, x, y)) return 301;
        return 0;
    }
    if (InRect(g.x, x, y)) return 1;
    if (x >= g.x.left - 40 * sc && x <= g.x.left - 8 * sc && y >= g.x.top && y <= g.x.bottom) return 6;
    NetActionGeom a = NetActionLayout();
    if (InRect(a.location, x, y)) return 20;
    for (int i = 0; i < (int)g_netRows.size() && i < g.visible; ++i) {
        if (g_netScroll + i >= (int)g_netRows.size()) break;
        float top = g.rowTop + i * g.rowH;
        if (y >= top && y <= top + g.rowH - 6 * sc && x >= 14 * sc && x <= g.w - 14 * sc) return 10 + i;
    }
    return 0;
}

void RenderNet() {
    DewScope perfScope(L"net");
    if (!g_netWnd) return;
    NetGeom g = NetGeometry();
    float sc = g_scale;

    if (!g_netFrozen) {                                // frozen: keep what is on screen
        EnterCriticalSection(&g_statsLock);
        g_netRows = g_procNet;
        LeaveCriticalSection(&g_statsLock);
    }

    int maxScroll = std::max(0, (int)g_netRows.size() - g.visible);
    if (g_netScroll > maxScroll) g_netScroll = maxScroll;
    if (g_netScroll < 0) g_netScroll = 0;
    bool selExists = false;
    for (const auto& r : g_netRows) {
        if (r.pid == g_netSelPid) selExists = true;
    }
    if (!selExists) g_netSelPid = 0;
    const ProcNetRow* selRow = nullptr;
    for (const auto& r : g_netRows) if (r.pid == g_netSelPid) { selRow = &r; break; }

    Surface& s = g_netSurf;
    if (!s.ensure((int)(g.w + 0.5f), (int)(g.h + 0.5f))) return;

    // Totals for the header line, and a hash of everything that would change the
    // picture: an idle table is not redrawn at all.
    double totDown = 0, totUp = 0;
    int totConns = 0;
    for (const auto& r : g_netRows) { totDown += r.down; totUp += r.up; totConns += r.conns; }
    unsigned long long hash = 1469598103934665603ull;
    auto mix = [&](unsigned long long v) { hash = (hash ^ v) * 1099511628211ull; };
    mix(g_netRows.size()); mix(g_netHot); mix(g_netSelPid); mix(g_netScroll);
    mix(g_netConfirmOpen); mix(g_netErrorOpen); mix(g_netInfoOpen); mix(g_netConfirmTree);
    mix(g_netFrozen); mix((unsigned long long)s.gen);
    for (const auto& r : g_netRows) { mix(r.pid); mix((unsigned)(r.down / 1024)); mix((unsigned)(r.up / 1024)); mix(r.conns);
                                      mix((unsigned)(r.cumDown / (64 * 1024))); mix((unsigned)(r.cumUp / (64 * 1024))); }
    static unsigned long long s_hash;
    if (hash == s_hash) return;                        // nothing changed on screen
    s_hash = hash;

    IDWriteTextFormat* fTitle = MakeFormat(L"Segoe UI", 20 * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fSub   = MakeFormat(L"Segoe UI", 12.5f * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fHead  = MakeFormat(L"Segoe UI", 11.5f * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fHeadR = MakeFormat(L"Segoe UI", 11.5f * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
    IDWriteTextFormat* fName  = MakeFormat(L"Segoe UI", 14 * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fPid   = MakeFormat(L"Segoe UI", 12 * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fDim   = MakeFormat(L"Segoe UI", 12 * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextFormat* fNum   = MakeFormat(L"Segoe UI", 13 * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
    IDWriteTextFormat* fCum   = MakeFormat(L"Segoe UI", 9.5f * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
    IDWriteTextFormat* fWrap  = MakeFormat(L"Segoe UI", 15 * sc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (fWrap) {
        fWrap->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        fWrap->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    }

    s.begin();

    // rounded card
    D2D1_ROUNDED_RECT panel = D2D1::RoundedRect(D2D1::RectF(1, 1, g.w - 1, g.h - 1), 18 * sc, 18 * sc);
    ID2D1RoundedRectangleGeometry* panelGeo = nullptr;   // so the glow cannot spill past the corners
    g_d2d->CreateRoundedRectangleGeometry(panel, &panelGeo);
    s.br->SetColor(D2D1::ColorF(0.055f, 0.070f, 0.098f, 1.0f));
    s.rt->FillRoundedRectangle(panel, s.br);
    s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
    s.rt->DrawRoundedRectangle(panel, s.br, std::max(1.0f, sc));

    D2D1_GRADIENT_STOP gs[] = { {0.0f, D2D1::ColorF(0.25f, 0.55f, 1.0f, 0.28f)},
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
        s.rt->DrawText(L"Network activity", 16, fTitle, D2D1::RectF(28 * sc, 16 * sc, g.w - 60 * sc, 50 * sc), s.br);
    }
    if (fSub) {
        wchar_t dn[32] = {}, up[32] = {}, sub[192];
        FormatAmount(totDown, true, dn, 32);
        FormatAmount(totUp, true, up, 32);
        if (g_netFrozen) {
            swprintf(sub, ARRAYSIZE(sub),
                     L"FROZEN  \x00B7  %d processes  \x00B7  %d connections  \x00B7  \x2193 %ls   \x2191 %ls",
                     (int)g_netRows.size(), totConns, dn, up);
        }
        else if (g_netRows.empty())
            wcscpy_s(sub, L"No process has a TCP connection  \x00B7  twice a second");
        else
            swprintf(sub, ARRAYSIZE(sub), L"%d processes  \x00B7  %d connections  \x00B7  \x2193 %ls   \x2191 %ls",
                     (int)g_netRows.size(), totConns, dn, up);
        s.br->SetColor(D2D1::ColorF(0.62f, 0.70f, 0.82f, 1));
        s.rt->DrawText(sub, (UINT32)wcslen(sub), fSub, D2D1::RectF(28 * sc, 48 * sc, g.w - 40 * sc, 74 * sc), s.br);
    }

    // close button
    {
        D2D1_RECT_F r = g.x;
        if (g_netHot == 1) {
            s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
            s.rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8 * sc, 8 * sc), s.br);
        }
        s.br->SetColor(D2D1::ColorF(0.72f, 0.78f, 0.88f, 1));
        float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, k = 6 * sc;
        float pen = std::max(1.4f, 1.6f * sc);
        s.rt->DrawLine(D2D1::Point2F(cx - k, cy - k), D2D1::Point2F(cx + k, cy + k), s.br, pen);
        s.rt->DrawLine(D2D1::Point2F(cx + k, cy - k), D2D1::Point2F(cx - k, cy + k), s.br, pen);
    }
    // pause / resume: freeze the table so it can be read
    {
        D2D1_RECT_F r = D2D1::RectF(g.x.left - 40 * sc, g.x.top, g.x.left - 8 * sc, g.x.bottom);
        if (g_netHot == 6) {
            s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
            s.rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8 * sc, 8 * sc), s.br);
        }
        float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        s.br->SetColor(g_netFrozen ? D2D1::ColorF(1.0f, 0.76f, 0.30f, 1) : D2D1::ColorF(0.72f, 0.78f, 0.88f, 1));
        if (g_netFrozen) {                             // play triangle
            ID2D1PathGeometry* tri = MakePath([&](ID2D1GeometrySink* k) {
                k->BeginFigure(D2D1::Point2F(cx - 4 * sc, cy - 6 * sc), D2D1_FIGURE_BEGIN_FILLED);
                k->AddLine(D2D1::Point2F(cx + 6 * sc, cy));
                k->AddLine(D2D1::Point2F(cx - 4 * sc, cy + 6 * sc));
                k->EndFigure(D2D1_FIGURE_END_CLOSED);
            });
            if (tri) { s.rt->FillGeometry(tri, s.br); SafeRelease(tri); }
        } else {                                       // two bars
            s.rt->FillRectangle(D2D1::RectF(cx - 5 * sc, cy - 6 * sc, cx - 1.5f * sc, cy + 6 * sc), s.br);
            s.rt->FillRectangle(D2D1::RectF(cx + 1.5f * sc, cy - 6 * sc, cx + 5 * sc, cy + 6 * sc), s.br);
        }
    }

    // column headers
    float colName = 22 * sc, colPid = 232 * sc, colSvc = 288 * sc;
    float colDown = 424 * sc, colUp = 560 * sc, colRight = g.w - 22 * sc;   // no trash column
    if (fHead) {
        s.br->SetColor(D2D1::ColorF(0.52f, 0.60f, 0.72f, 1));
        s.rt->DrawText(L"Process", 7, fHead, D2D1::RectF(colName, 122 * sc, colPid - 8 * sc, 144 * sc), s.br);
        s.rt->DrawText(L"PID", 3, fHead, D2D1::RectF(colPid, 122 * sc, colSvc - 8 * sc, 144 * sc), s.br);
        s.rt->DrawText(L"Service", 7, fHead, D2D1::RectF(colSvc, 122 * sc, colDown - 8 * sc, 144 * sc), s.br);
    }
    if (fHeadR) {
        s.br->SetColor(D2D1::ColorF(0.52f, 0.60f, 0.72f, 1));
        s.rt->DrawText(L"Download", 8, fHeadR, D2D1::RectF(colDown, 122 * sc, colUp - 10 * sc, 144 * sc), s.br);
        s.rt->DrawText(L"Upload", 6, fHeadR, D2D1::RectF(colUp, 122 * sc, colRight, 144 * sc), s.br);
    }

    // rows
    if (g_netRows.empty()) {
        if (fSub) {
            static const wchar_t collecting[] = L"Collecting network activity\x2026";
            s.br->SetColor(D2D1::ColorF(0.55f, 0.62f, 0.72f, 1));
            s.rt->DrawText(collecting, (UINT32)wcslen(collecting), fSub,
                           D2D1::RectF(24 * sc, g.rowTop + 30 * sc, g.w - 24 * sc, g.rowTop + 60 * sc), s.br);
        }
    } else {
        for (int i = 0; i < g.visible; ++i) {
            int idx = g_netScroll + i;
            if (idx >= (int)g_netRows.size()) break;
            const ProcNetRow& r = g_netRows[idx];
            float top = g.rowTop + i * g.rowH;
            D2D1_RECT_F rr = D2D1::RectF(14 * sc, top, g.w - 14 * sc, top + g.rowH - 6 * sc);
            bool sel = r.pid == g_netSelPid;
            bool hot = g_netHot == 10 + i || r.pid == g_netHoverPid;
            if (sel || hot) {
                s.br->SetColor(sel ? D2D1::ColorF(0.24f, 0.52f, 1.0f, 0.22f) : D2D1::ColorF(1, 1, 1, 0.05f));
                s.rt->FillRoundedRectangle(D2D1::RoundedRect(rr, 10 * sc, 10 * sc), s.br);
            }
            if (sel) {
                s.br->SetColor(D2D1::ColorF(0.45f, 0.75f, 1.0f, 1));
                s.rt->FillRoundedRectangle(D2D1::RoundedRect(
                    D2D1::RectF(16 * sc, top + 9 * sc, 19 * sc, top + g.rowH - 15 * sc), 1.5f * sc, 1.5f * sc), s.br);
            }
            if (fName) {
                s.br->SetColor(D2D1::ColorF(1, 1, 1, sel ? 1.0f : 0.92f));
                s.rt->DrawText(r.name, (UINT32)wcslen(r.name), fName,
                               D2D1::RectF(colName + 8 * sc, top, colPid - 10 * sc, top + g.rowH - 6 * sc), s.br);
            }
            if (fPid) {
                wchar_t pid[24];
                swprintf(pid, ARRAYSIZE(pid), L"%lu", r.pid);
                s.br->SetColor(D2D1::ColorF(0.55f, 0.63f, 0.74f, 1));
                s.rt->DrawText(pid, (UINT32)wcslen(pid), fPid,
                               D2D1::RectF(colPid, top, colSvc - 8 * sc, top + g.rowH - 6 * sc), s.br);
            }
            if (fDim && r.service[0]) {
                s.br->SetColor(D2D1::ColorF(0.80f, 0.86f, 0.96f, 1));
                s.rt->DrawText(r.service, (UINT32)wcslen(r.service), fDim,
                               D2D1::RectF(colSvc, top, colDown - 12 * sc, top + g.rowH - 6 * sc), s.br);
            }
            if (fNum) {
                wchar_t buf[32], cb[32];
                float rateTop = top - 3 * sc, rateBot = top + g.rowH - 19 * sc;
                float cumTop = top + g.rowH - 20 * sc, cumBot = top + g.rowH - 6 * sc;
                FormatAmount(r.down, true, buf, ARRAYSIZE(buf));
                s.br->SetColor(D2D1::ColorF(0.45f, 0.90f, 0.55f, 1));
                s.rt->DrawText(buf, (UINT32)wcslen(buf), fNum, D2D1::RectF(colDown, rateTop, colUp - 10 * sc, rateBot), s.br);
                FormatAmount(r.up, true, buf, ARRAYSIZE(buf));
                s.br->SetColor(D2D1::ColorF(0.50f, 0.75f, 1.0f, 1));
                s.rt->DrawText(buf, (UINT32)wcslen(buf), fNum, D2D1::RectF(colUp, rateTop, colRight, rateBot), s.br);
                if (fCum) {                                 // bytes since the panel opened
                    FormatAmount(r.cumDown, false, cb, ARRAYSIZE(cb));
                    s.br->SetColor(D2D1::ColorF(0.55f, 0.62f, 0.72f, 1));
                    s.rt->DrawText(cb, (UINT32)wcslen(cb), fCum, D2D1::RectF(colDown, cumTop, colUp - 10 * sc, cumBot), s.br);
                    FormatAmount(r.cumUp, false, cb, ARRAYSIZE(cb));
                    s.rt->DrawText(cb, (UINT32)wcslen(cb), fCum, D2D1::RectF(colUp, cumTop, colRight, cumBot), s.br);
                }
            }

        }
    }

    // scroll indicator
    if ((int)g_netRows.size() > g.visible) {
        float trackTop = g.rowTop, trackH = g.visible * g.rowH - 6 * sc;
        float thumbH = trackH * (float)g.visible / (float)g_netRows.size();
        float thumbY = trackTop + (trackH - thumbH) * (float)g_netScroll /
                       (float)std::max(1, (int)g_netRows.size() - g.visible);
        s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
        s.rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(g.w - 12 * sc, trackTop, g.w - 8 * sc, trackTop + trackH), 2 * sc, 2 * sc), s.br);
        s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.35f));
        s.rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(g.w - 12 * sc, thumbY, g.w - 8 * sc, thumbY + thumbH), 2 * sc, 2 * sc), s.br);
    }

    // ---- footer actions ----
    {
        NetActionGeom a = NetActionLayout();
        IDWriteTextFormat* fb = MakeFormat(L"Segoe UI", 12 * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        auto button = [&](D2D1_RECT_F r, const wchar_t* text, bool enabled, int hitId) {
            bool hot = enabled && g_netHot == hitId;
            D2D1_ROUNDED_RECT b = D2D1::RoundedRect(r, 8 * sc, 8 * sc);
            s.br->SetColor(D2D1::ColorF(1, 1, 1, hot ? 0.14f : 0.06f));
            s.rt->FillRoundedRectangle(b, s.br);
            s.br->SetColor(D2D1::ColorF(1, 1, 1, enabled ? 0.16f : 0.06f));
            s.rt->DrawRoundedRectangle(b, s.br, std::max(1.0f, sc));
            if (fb) {
                s.br->SetColor(D2D1::ColorF(1, 1, 1, enabled ? 0.95f : 0.28f));
                s.rt->DrawText(text, (UINT32)wcslen(text), fb, r, s.br);
            }
        };
        bool hasSel = selRow != nullptr;
        button(a.location, L"Open location", hasSel, 20);
        SafeRelease(fb);
        if (fSub) {
            static const wchar_t hint[] = L"Double-click a row: end process or process tree  \x00B7  Esc: close";
            s.br->SetColor(D2D1::ColorF(0.52f, 0.60f, 0.72f, 1));
            s.rt->DrawText(hint, (UINT32)wcslen(hint), fSub,
                           D2D1::RectF(22 * sc, 560 * sc, g.w - 22 * sc, 588 * sc), s.br);
        }
    }

    // ---- dialogs drawn over the list: confirm, error, service description ----
    if (g_netConfirmOpen || g_netErrorOpen || g_netInfoOpen) {
        s.br->SetColor(D2D1::ColorF(0, 0, 0, 0.55f));
        s.rt->FillRoundedRectangle(panel, s.br);

        D2D1_RECT_F card = D2D1::RectF(g.w * 0.5f - 300 * sc, g.h * 0.5f - 110 * sc,
                                       g.w * 0.5f + 300 * sc, g.h * 0.5f + 110 * sc);
        D2D1_ROUNDED_RECT cr = D2D1::RoundedRect(card, 16 * sc, 16 * sc);
        s.br->SetColor(D2D1::ColorF(0.085f, 0.105f, 0.145f, 1.0f));
        s.rt->FillRoundedRectangle(cr, s.br);
        s.br->SetColor(D2D1::ColorF(g_netErrorOpen ? 0.85f : 0.40f, g_netErrorOpen ? 0.35f : 0.68f,
                                    g_netErrorOpen ? 0.35f : 1.0f, 0.55f));
        s.rt->DrawRoundedRectangle(cr, s.br, std::max(1.0f, sc));

        IDWriteTextFormat* fDlgTitle = MakeFormat(L"Segoe UI", 24 * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
        const wchar_t* title = L"";
        const wchar_t* body = L"";
        wchar_t titleBuf[96], bodyBuf[320];
        bool showButtons = false;

        if (g_netErrorOpen) {
            title = L"Could not complete";
            body = g_netErrorText;
        } else if (g_netInfoOpen) {
            title = g_netInfoTitle;
            body = g_netInfoText;
        } else if (g_netConfirmOpen) {
            if (g_netConfirmTree) {
                swprintf(titleBuf, ARRAYSIZE(titleBuf), L"End the process tree?");
                swprintf(bodyBuf, ARRAYSIZE(bodyBuf), L"%ls  (PID %lu)\nIts child processes will be ended as well.",
                         g_netConfirmRow.name[0] ? g_netConfirmRow.name : L"this process", g_netConfirmRow.pid);
            } else if (g_netConfirmRow.service[0]) {
                swprintf(titleBuf, ARRAYSIZE(titleBuf), L"Stop the service?");
                swprintf(bodyBuf, ARRAYSIZE(bodyBuf), L"%ls\n%ls", g_netConfirmRow.service, g_netConfirmRow.desc);
            } else {
                swprintf(titleBuf, ARRAYSIZE(titleBuf), L"End the process?");
                swprintf(bodyBuf, ARRAYSIZE(bodyBuf), L"%ls  (PID %lu)",
                         g_netConfirmRow.name[0] ? g_netConfirmRow.name : L"this process", g_netConfirmRow.pid);
            }
            title = titleBuf;
            body = bodyBuf;
            showButtons = true;
        }

        if (fDlgTitle) {
            s.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
            s.rt->DrawText(title, (UINT32)wcslen(title), fDlgTitle,
                           D2D1::RectF(card.left + 26 * sc, card.top + 12 * sc, card.right - 26 * sc, card.top + 56 * sc), s.br);
            fDlgTitle->Release();
        }
        if (fWrap) {
            s.br->SetColor(D2D1::ColorF(0.80f, 0.86f, 0.95f, 1));
            s.rt->DrawText(body, (UINT32)wcslen(body), fWrap,
                           D2D1::RectF(card.left + 26 * sc, card.top + 60 * sc, card.right - 26 * sc,
                                       card.bottom - (showButtons ? 72 : 44) * sc), s.br);
        }

        // buttons: primary action on the right, "End process tree" right next to it
        float bh = 36 * sc, bw = 132 * sc, bottom = card.bottom - 20 * sc;
        g_netDlgPrimary = D2D1::RectF(card.right - 26 * sc - bw, bottom - bh, card.right - 26 * sc, bottom);
        g_netDlgCancel  = D2D1::RectF(0, 0, 0, 0);      // no Cancel button: Esc or a click beside the card cancels
        float tw = 152 * sc;
        g_netDlgTree = D2D1::RectF(g_netDlgPrimary.left - 10 * sc - tw, bottom - bh,
                                   g_netDlgPrimary.left - 10 * sc, bottom);

        auto dlgButton = [&](D2D1_RECT_F r, const wchar_t* text, bool danger, bool ghost, bool hot) {
            D2D1_ROUNDED_RECT b = D2D1::RoundedRect(r, 9 * sc, 9 * sc);
            if (ghost) {
                s.br->SetColor(D2D1::ColorF(1, 1, 1, hot ? 0.12f : 0.05f));
                s.rt->FillRoundedRectangle(b, s.br);
                s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.16f));
                s.rt->DrawRoundedRectangle(b, s.br, std::max(1.0f, sc));
            } else {
                s.br->SetColor(danger ? D2D1::ColorF(0.80f, 0.26f, 0.28f, hot ? 1.0f : 0.9f)
                                      : D2D1::ColorF(0.22f, 0.50f, 0.98f, hot ? 1.0f : 0.9f));
                s.rt->FillRoundedRectangle(b, s.br);
            }
            IDWriteTextFormat* fB = MakeFormat(L"Segoe UI", 13.5f * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
            if (fB) {
                s.br->SetColor(D2D1::ColorF(1, 1, 1, 0.95f));
                s.rt->DrawText(text, (UINT32)wcslen(text), fB, r, s.br);
                fB->Release();
            }
        };

        if (g_netErrorOpen || g_netInfoOpen) {
            dlgButton(g_netDlgPrimary, L"OK", false, false, g_netHot == 300);
        } else if (g_netConfirmOpen) {
            dlgButton(g_netDlgPrimary, g_netConfirmRow.service[0] ? L"Stop service" : L"End process",
                      true, false, g_netHot == 300);
            dlgButton(g_netDlgTree, L"End process tree", true, false, g_netHot == 303);
        }

        if (fSub) {
            wchar_t foot[128];
            if (g_netConfirmOpen)
                swprintf(foot, ARRAYSIZE(foot), L"PID %lu  \x00B7  Esc cancels", g_netConfirmRow.pid);
            else if (g_netInfoOpen || g_netErrorOpen)
                swprintf(foot, ARRAYSIZE(foot), L"Click or press Enter to close");
            else foot[0] = 0;
            if (foot[0]) {
                s.br->SetColor(D2D1::ColorF(0.55f, 0.62f, 0.74f, 1));
                s.rt->DrawText(foot, (UINT32)wcslen(foot), fSub,
                               D2D1::RectF(card.left + 26 * sc, card.bottom - 34 * sc,
                                           card.right - 26 * sc - (showButtons ? (132 + 10 + 152) * sc + 12 * sc : 0),
                                           card.bottom - 8 * sc), s.br);
            }
        }
    }

    SafeRelease(panelGeo);
    SafeRelease(fTitle); SafeRelease(fSub); SafeRelease(fHead); SafeRelease(fHeadR);
    SafeRelease(fName); SafeRelease(fPid); SafeRelease(fDim); SafeRelease(fNum); SafeRelease(fWrap);

    if (!s.end()) return;
    RECT wr;
    if (GetWindowRect(g_netWnd, &wr)) s.present(wr.left, wr.top);
}
