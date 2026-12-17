// =============================================================================
// Dewdrop — network panel actions: stop a service / end a process
//     src/61c_net_actions.cpp   (own translation unit; interface in src/dewdrop_api.h)
//
// Kept apart from the renderer so the destructive part is easy to review: every
// path reports failure through g_netErrorText instead of failing silently.
// =============================================================================

#include "dewdrop_api.h"

void DoRowAction(const ProcNetRow& r) {
    g_netConfirmOpen = false;
    g_netErrorOpen = false;
    if (r.pid == GetCurrentProcessId()) return;        // defensive: never terminate ourselves
    if (r.service[0]) {
        DWORD err = 0;
        bool ok = false;
        SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (scm) {
            SC_HANDLE h = OpenServiceW(scm, r.service, SERVICE_STOP | SERVICE_QUERY_STATUS);
            if (h) {
                SERVICE_STATUS st{};
                ok = ControlService(h, SERVICE_CONTROL_STOP, &st) != 0;
                if (!ok) err = GetLastError();
                CloseServiceHandle(h);
            } else {
                err = GetLastError();
            }
            CloseServiceHandle(scm);
        } else {
            err = GetLastError();
        }
        if (!ok) {
            swprintf(g_netErrorText, ARRAYSIZE(g_netErrorText),
                     L"Stopping \"%ls\" failed (error %lu). It may already be stopping, or it needs more privileges.",
                     r.service, err);
            g_netErrorOpen = true;
        }
    } else {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, r.pid);
        if (!h) {
            swprintf(g_netErrorText, ARRAYSIZE(g_netErrorText),
                     L"Could not open %ls (PID %lu), error %lu. It may run as another user.",
                     r.name[0] ? r.name : L"the process", r.pid, GetLastError());
            g_netErrorOpen = true;
        } else {
            BOOL ok = TerminateProcess(h, 1);
            DWORD err = ok ? 0 : GetLastError();
            CloseHandle(h);
            if (!ok) {
                swprintf(g_netErrorText, ARRAYSIZE(g_netErrorText),
                         L"Ending %ls (PID %lu) failed, error %lu.",
                         r.name[0] ? r.name : L"the process", r.pid, err);
                g_netErrorOpen = true;
            }
            g_netSelPid = 0;
        }
    }
    RenderNet();
}
void BeginRowAction(const ProcNetRow& r) {
    g_netErrorOpen = false;
    g_netConfirmRow = r;
    g_netConfirmOpen = true;
    RenderNet();
}
