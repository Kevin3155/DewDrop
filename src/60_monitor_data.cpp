// =============================================================================
// Dewdrop — system stats + sampler thread
//     src/60_monitor_data.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// 📊 System monitor data: CPU %, memory %, network totals and per-process TCP traffic
// ----------------------------------------------------------------------------
bool g_monRight;                  // false = left end of the taskbar, true = next to the notification area

SysStats         g_stats;
CRITICAL_SECTION g_statsLock;
HANDLE           g_samplerThread;
volatile LONG    g_samplerStop;

ULONG64 FtToU64(const FILETIME& f) { return ((ULONG64)f.dwHighDateTime << 32) | f.dwLowDateTime; }

// Sum of all non-loopback interfaces, in bytes.
void ReadNetTotals(ULONG64& in, ULONG64& out) {
    in = 0;
    out = 0;
    PMIB_IF_TABLE2 t = nullptr;
    if (GetIfTable2(&t) != NO_ERROR || !t) return;
    for (ULONG i = 0; i < t->NumEntries; ++i) {
        const MIB_IF_ROW2& r = t->Table[i];
        if (r.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        // Only real adapters: filter miniports (WFP/Npcap/QoS) and Hyper-V or VPN virtual adapters
        // report the same counters again, which used to multiply the shown speed.
        if (!r.InterfaceAndOperStatusFlags.HardwareInterface) continue;
        in += r.InOctets;
        out += r.OutOctets;
    }
    FreeMibTable(t);
}
