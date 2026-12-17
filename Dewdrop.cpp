// Dewdrop.cpp
// Background tray app for Windows 10/11 (it does not change the Start button):
//   * Every 30 minutes a reminder card appears above the notification area until you press Space
//   * Tray icon shows the countdown (minutes, then seconds in the last minute)
//   * Guided breathing exercises (Space stops); double-click the tray icon to pick one
//   * System monitor next to the taskbar shows CPU %, memory % and network speed
//   * Network activity panel: per-process TCP traffic, freeze, end process / stop service
//   * Do not disturb pauses and resumes the countdown; Always on Top pins up to four windows
//   * Left click shows today's glasses of water, double click the breathing picker, right click the menu
//
// Build (MinGW-w64):  tools\build.cmd   (see tools/build.ps1 for the exact command line)

// -----------------------------------------------------------------------------
// Everything except Dewdrop.cpp and 80_main.cpp is a separate translation unit.
// Dewdrop.cpp only pulls in the shared interface and the main window procedure.
// -----------------------------------------------------------------------------
#include "src/dewdrop_api.h"
#include "src/80_main.cpp"
