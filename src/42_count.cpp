// =============================================================================
// Dewdrop — water count for the day (08:00 boundary), AddGlass
//     src/42_count.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// \U0001F4A7 Glasses of water today (left click on the tray icon)
// ----------------------------------------------------------------------------
// The counter runs from 08:00 to 08:00, so "today" changes at breakfast time rather than midnight.
static const int COUNT_DAY_START_HOUR = 8;

static int TodayId() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    FILETIME ft;
    if (!SystemTimeToFileTime(&st, &ft)) return st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    u.QuadPart -= (ULONGLONG)COUNT_DAY_START_HOUR * 3600ULL * 10000000ULL;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    SYSTEMTIME d;
    if (!FileTimeToSystemTime(&ft, &d)) d = st;
    return d.wYear * 10000 + d.wMonth * 100 + d.wDay;
}

static void SaveDayCount() {
    SetSetting(L"CountDay", g_countDay);
    SetSetting(L"CountToday", (DWORD)g_countToday);
}

void LoadDayCount() {
    g_countDay = GetSetting(L"CountDay", 0);
    g_countToday = (int)GetSetting(L"CountToday", 0);
    if (g_countDay != (DWORD)TodayId()) {
        g_countDay = (DWORD)TodayId();
        g_countToday = 0;
        SaveDayCount();
    }
}

// One more glass: called when Space acknowledges the reminder.
void AddGlass() {
    if (g_countDay != (DWORD)TodayId()) { g_countDay = (DWORD)TodayId(); g_countToday = 0; }
    ++g_countToday;
    SaveDayCount();
}

