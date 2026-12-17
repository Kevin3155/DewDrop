// =============================================================================
// Dewdrop — network panel window: hit testing, input and placement
//     src/61d_net_window.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

LRESULT CALLBACK NetProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        int hot = NetHit((float)(short)LOWORD(l), (float)(short)HIWORD(l));
        if (hot != g_netHot) {
            g_netHot = hot;
            g_netHoverPid = 0;
            int row = (hot >= 100) ? hot - 100 : (hot >= 10 ? hot - 10 : -1);
            if (row >= 0) {
                int idx = g_netScroll + row;
                if (idx >= 0 && idx < (int)g_netRows.size()) g_netHoverPid = g_netRows[idx].pid;
            }
            RenderNet();
        }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_netHot || g_netHoverPid) { g_netHot = 0; g_netHoverPid = 0; RenderNet(); }
        return 0;
    case WM_LBUTTONDBLCLK: {
        // A double click on a row is what the little trash button used to do.
        g_netSkipUp = true;                         // ignore the button-up that follows
        int hit = NetHit((float)(short)LOWORD(l), (float)(short)HIWORD(l));
        if (hit >= 10 && hit < 10 + NetGeometry().visible) {     // rows only, not the footer buttons
            int idx = g_netScroll + hit - 10;
            if (idx >= 0 && idx < (int)g_netRows.size()) BeginRowAction(g_netRows[idx]);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (g_netSkipUp) {                          // trailing button-up of a double click
            g_netSkipUp = false;
            return 0;
        }
        int hit = NetHit((float)(short)LOWORD(l), (float)(short)HIWORD(l));
        if (g_netErrorOpen) {                       // any click closes the result dialog
            g_netErrorOpen = false;
            RenderNet();
            return 0;
        }
        if (g_netInfoOpen) {
            g_netInfoOpen = false;
            RenderNet();
            return 0;
        }
        if (g_netConfirmOpen) {
            if (hit == 300) DoRowAction(g_netConfirmRow);
            else { g_netConfirmOpen = false; g_netConfirmTree = false; RenderNet(); }
            return 0;
        }
        if (hit == 1) { DestroyWindow(h); return 0; }
        if (hit == 6) {                            // freeze / resume the table
            NetSetFrozen(!NetFrozen());
            if (!NetFrozen()) InterlockedExchange(&g_netKick, 1);   // refresh on resume
            RenderNet();
            return 0;
        }
        if (hit >= 20 && hit <= 21) {
            const ProcNetRow* sel = nullptr;
            for (const auto& r : g_netRows) if (r.pid == g_netSelPid) { sel = &r; break; }
            if (!sel) { /* nothing selected: the button is greyed out */ }
            else if (hit == 20) OpenProcessLocation(*sel);
            else if (hit == 21) BeginTreeAction(*sel);
            return 0;
        }
        if (hit >= 10) {
            int idx = g_netScroll + hit - 10;
            if (idx >= 0 && idx < (int)g_netRows.size()) g_netSelPid = g_netRows[idx].pid;
            RenderNet();
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = (short)HIWORD(w);
        int maxScroll = std::max(0, (int)g_netRows.size() - NetGeometry().visible);
        if (delta) g_netScroll = std::max(0, std::min(maxScroll, g_netScroll + (delta > 0 ? -1 : 1)));
        RenderNet();
        return 0;
    }
    case WM_KEYDOWN:
        switch (w) {
        case VK_ESCAPE:
            if (g_netErrorOpen) { g_netErrorOpen = false; RenderNet(); }
            else if (g_netInfoOpen) { g_netInfoOpen = false; RenderNet(); }
            else if (g_netConfirmOpen) { g_netConfirmOpen = false; g_netConfirmTree = false; RenderNet(); }
            else DestroyWindow(h);
            return 0;
        case VK_RETURN: {
            if (g_netErrorOpen) { g_netErrorOpen = false; RenderNet(); return 0; }
            if (g_netInfoOpen) { g_netInfoOpen = false; RenderNet(); return 0; }
            if (g_netConfirmOpen) { DoRowAction(g_netConfirmRow); return 0; }
            return 0;
        }
        case VK_DELETE: {
            if (!g_netConfirmOpen && !g_netErrorOpen && !g_netInfoOpen)
                for (const auto& r : g_netRows) if (r.pid == g_netSelPid) { BeginRowAction(r); break; }
            return 0;
        }
        case VK_UP:
        case VK_DOWN: {
            int n = (int)g_netRows.size();
            if (!n) return 0;
            int cur = -1;
            for (int i = 0; i < n; ++i) if (g_netRows[i].pid == g_netSelPid) cur = i;
            int next = (w == VK_DOWN) ? (cur < 0 ? 0 : std::min(n - 1, cur + 1)) : (cur < 0 ? 0 : std::max(0, cur - 1));
            g_netSelPid = g_netRows[next].pid;
            int vis = NetGeometry().visible;
            if (next < g_netScroll) g_netScroll = next;
            if (next >= g_netScroll + vis) g_netScroll = next - vis + 1;
            RenderNet();
            return 0;
        }
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KillTimer(g_main, TIMER_NET);
        g_netSurf.release();
        g_netWnd = nullptr;
        InterlockedExchange(&g_netOpen, 0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
void ShowNetPanel() {
    if (g_netWnd && IsWindow(g_netWnd)) {
        SetForegroundWindow(g_netWnd);
        return;
    }
    NetGeom g = NetGeometry();
    RECT wa = WorkArea();
    int w = (int)(g.w + 0.5f), hh = (int)(g.h + 0.5f);
    int x = wa.left + (wa.right - wa.left - w) / 2;
    int y = wa.top + (wa.bottom - wa.top - hh) / 2;
    g_netSelPid = 0;
    g_netHoverPid = 0;
    g_netHot = 0;
    g_netScroll = 0;
    g_netSkipUp = false;
    g_netConfirmOpen = false;
    g_netConfirmTree = false;
    g_netErrorOpen = false;
    g_netInfoOpen = false;
    g_netWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"DewdropNet",
                               L"Network activity", WS_POPUP, x, y, w, hh,
                               g_main, nullptr, g_inst, nullptr);
    if (!g_netWnd) return;
    InterlockedExchange(&g_netOpen, 1);
    NetResetTotals();                             // the cumulative numbers start at zero
    NetSetFrozen(false);                          // ... and the table is live again
    g_netSurf.hwnd = g_netWnd;
    EnterCriticalSection(&g_statsLock);
    g_netRows = g_procNet;
    LeaveCriticalSection(&g_statsLock);
    InterlockedExchange(&g_netKick, 1);           // refresh the table immediately
    ShowWindow(g_netWnd, SW_SHOW);
    SetWindowPos(g_netWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetForegroundWindow(g_netWnd);
    SetFocus(g_netWnd);
    RenderNet();
    SetTimer(g_main, TIMER_NET, 1000, nullptr);
}
