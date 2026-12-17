// =============================================================================
// Dewdrop — shared interface (core + drawing layer)
//     src/dewdrop_api.h
//
// Most modules are compiled as their own translation unit and only rely on this
// surface; 80_main.cpp is included by Dewdrop.cpp (see the bottom of Dewdrop.cpp).
// =============================================================================
#ifndef DEWDROP_API_H
#define DEWDROP_API_H

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <tcpestats.h>
#include <winsvc.h>
#include <string>
#include <d2d1.h>
#include <dwmapi.h>
#include <oleacc.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <vector>
#include <random>
#include <algorithm>
#include <functional>
#include <initializer_list>
#include <map>

// ---- window messages, timers, menu ids --------------------------------------
#define WM_APP_TRAY   (WM_APP + 1)
#define TIMER_TICK    1
#define TIMER_ANIM    2
#define TIMER_BREATH  4
#define TIMER_TRAYCLICK 8
#define TIMER_COUNT   16
#define TIMER_NET     32
#define TIMER_GLOW    64
#define TIMER_AOT_FOLLOW 256
#define ID_DRANK_NOW  1002
#define ID_AUTOSTART  1003
#define ID_EXIT       1004
#define ID_MON_LEFT   1100
#define ID_MON_RIGHT  1101
#define ID_DND_TOGGLE 1200
#define ID_SC_AOT     1305
#define ID_SC_DRANK   1306
#define ID_SC_DND     1307
#define WM_APP_AOT_UPDATE (WM_APP + 15)
#define WM_APP_AOT_CANCEL (WM_APP + 14)
#define WM_APP_AOT_MOVED (WM_APP + 16)      // a pinned window moved: coalesce the redraw
#ifndef WM_APP_SPACE
#define WM_APP_SPACE  (WM_APP + 3)
#define WM_APP_STATS  (WM_APP + 4)
#endif

// ---- constants ---------------------------------------------------------------
inline constexpr int      INTERVAL_MINUTES = 30;
inline constexpr float    DROP_SIZE_PX     = 64.0f;
inline constexpr const wchar_t* RUN_KEY   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline constexpr const wchar_t* RUN_VALUE = L"Dewdrop";
inline constexpr const wchar_t* OLD_RUN_VALUE = L"pi";
inline constexpr const wchar_t* OLDER_RUN_VALUE = L"Start2003";
inline constexpr const wchar_t* OLDEST_RUN_VALUE = L"DiamondDrop";
inline constexpr const wchar_t* SETTINGS_KEY = L"Software\\Dewdrop";
inline constexpr const wchar_t* OLD_SETTINGS_KEY = L"Software\\pi";

// ---- core state (definitions in 10_core.cpp) --------------------------------
extern HINSTANCE       g_inst;
extern ID2D1Factory*   g_d2d;
extern IDWriteFactory* g_dw;
extern float           g_scale;
extern HWND            g_main;
extern HICON           g_icon;
extern UINT            g_msgTaskbarCreated;
extern NOTIFYICONDATAW g_nid;
extern ULONGLONG       g_deadline;
extern wchar_t         g_lastCounterText[32];
extern HICON           g_trayIcon;
extern bool            g_trayAdded;
extern wchar_t         g_lastTrayText[32];
extern bool            g_reminderOff;
extern bool            g_dndActive;
extern bool            g_reminding;
extern float           g_glowPhase;
extern bool            g_manualPaused;
extern ULONGLONG       g_pausedRemaining;
extern HWND            g_chooseWnd;
extern ULONGLONG       g_noSingleClickUntil;
extern int             g_countToday;
extern DWORD           g_countDay;

// ---- core functions ----------------------------------------------------------
bool  RefreshScale();
DWORD GetSetting(const wchar_t* name, DWORD def);
void  SetSetting(const wchar_t* name, DWORD v);
void  SetStrSetting(const wchar_t* name, const wchar_t* value);
void  DewLog(const wchar_t* fmt, ...);
LONG WINAPI DewCrashFilter(EXCEPTION_POINTERS* ep);
void  LogStartup(const wchar_t* reason);
void  LogExit(const wchar_t* reason);

template <class T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

inline float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
inline float Mix(float a, float b, float t) { return a + (b - a) * t; }
inline float EaseOut(float t) { t = Clamp01(t); return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }

// ---- render timing -----------------------------------------------------------
struct DewScope {
    const wchar_t* what;
    unsigned long long t0;
    explicit DewScope(const wchar_t* w);
    ~DewScope();
    DewScope(const DewScope&) = delete;
    DewScope& operator=(const DewScope&) = delete;
};

// ---- drawing layer (definitions in 20_d2d.cpp) -------------------------------
extern int g_surfaceGen;

struct Surface {
    int gen = 0;              // changes whenever the render target is recreated
    HWND hwnd = nullptr;
    int w = 0, h = 0;
    HDC dc = nullptr;
    HBITMAP bmp = nullptr, oldBmp = nullptr;
    BYTE* bits = nullptr;
    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* br = nullptr;

    void release() {
        SafeRelease(br);
        SafeRelease(rt);
        if (dc) { if (oldBmp) SelectObject(dc, oldBmp); DeleteObject(bmp); DeleteDC(dc); dc = nullptr; bmp = nullptr; bits = nullptr; }
        oldBmp = nullptr;
        w = h = 0;
    }
    bool ensure(int W, int H) {
        if (W < 1) W = 1;
        if (H < 1) H = 1;
        if (W == w && H == h && rt) return true;
        release();
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = W;
        bi.bmiHeader.biHeight = -H;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC screen = GetDC(nullptr);
        dc = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        void* pv = nullptr;
        bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &pv, nullptr, 0);
        bits = (BYTE*)pv;
        if (!bmp) { DeleteDC(dc); dc = nullptr; return false; }
        oldBmp = (HBITMAP)SelectObject(dc, bmp);

        D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.f, 96.f);
        if (FAILED(g_d2d->CreateDCRenderTarget(&p, &rt))) { release(); return false; }
        RECT rc{0, 0, W, H};
        rt->BindDC(dc, &rc);
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &br);
        gen = ++g_surfaceGen;
        w = W; h = H;
        return true;
    }
    void begin() {
        rt->BeginDraw();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    }
    bool end() {
        HRESULT hr = rt->EndDraw();
        if (hr == (HRESULT)D2DERR_RECREATE_TARGET) { int W = w, H = h; release(); ensure(W, H); return false; }
        return SUCCEEDED(hr);
    }
    void present(int x, int y) { present(x, y, w, h); }
    void present(int x, int y, int pw, int ph) {     // show the top-left pw x ph part only
        POINT dst{x, y}, src{0, 0};
        SIZE sz{pw, ph};
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(hwnd, nullptr, &dst, &sz, dc, &src, 0, &bf, ULW_ALPHA);
    }
};

IDWriteTextFormat* MakeFormat(const wchar_t* family, float size,
                              DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align);
void DrawOutlinedText(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, IDWriteTextFormat* fmt,
                      const wchar_t* s, D2D1_RECT_F r, float thickness);
LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM w, LPARAM l);
HWND MakeOverlay();
RECT WorkArea();
ID2D1StrokeStyle* RoundCap();
ID2D1RadialGradientBrush* MakeRadial(ID2D1RenderTarget* rt, const D2D1_GRADIENT_STOP* stops, UINT32 n,
                                     D2D1_POINT_2F center, D2D1_POINT_2F origin, float rx, float ry);
ID2D1PathGeometry* MakePath(const std::function<void(ID2D1GeometrySink*)>& build);

struct WaterBrushes {
    int gen = -1;
    ID2D1RadialGradientBrush* bead = nullptr;   // transparent middle, darker blue rim
    void release() { SafeRelease(bead); gen = -1; }
};

extern WaterBrushes g_water;
void EnsureWater(Surface& s);
void ReleaseDrawCaches();
D2D1_MATRIX_3X2_F MulM(const D2D1_MATRIX_3X2_F& a, const D2D1_MATRIX_3X2_F& b);
void DrawFallingDrop(Surface& s, float cx, float bottom, float R, float stretch, float alpha);

// ---- tray state + tray icon (definitions in 30_state.cpp) --------------------
bool ShellLocked();
bool GameModeActive();
extern bool g_gamePause;
void LoadDndSettings();
void UpdateCounter(bool force);
void ShowTrayBalloon(const wchar_t* title, const wchar_t* msg);
HICON MakeIcon(int size, const std::function<void(Surface&)>& draw);
void DrawMugShape(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float x, float y, float w, float h,
                  float fill, bool showWater, bool withSaucer = true, bool withHeart = true);
void DrawMugOutline(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float x, float y, float w, float h,
                    D2D1_COLOR_F col, float wmul, bool withSaucer = true);

// ---- cup art (definitions in 43_art.cpp) ------------------------------------
void DrawGlass(Surface& s, float x, float y, float w, float h, float fill);
bool TrayIconRect(RECT* out);

// ---- water count for the day (definitions in 42_count.cpp) -------------------
void LoadDayCount();
void AddGlass();

// ---- "glasses today" card (definitions in 44_count_panel.cpp) ----------------
extern HWND    g_countWnd;
extern Surface g_countSurf;
extern bool    g_countVisible;
void RenderCountPanel();
void HideCountPanel();
void ShowCountPanel();

// ---- reminder card + its placement (definitions in 45_reminder_card.cpp) -----
void StartDropCard();
void StopDropCard();
void RenderDropCardFrame();
void PlaceCardAboveTray(int W, int H, int* outX, int* outY);

// ---- reminder + keyboard hook state (definitions in 40_reminder.cpp) --------
extern bool      g_animating;
extern bool      g_breathActive;
extern ULONGLONG g_animStart;
extern int       g_dropX, g_dropY;
extern float     g_fallTime, g_gravity, g_R;
extern float     g_fillLevel;
extern float     g_prevFill;
extern bool      g_dropLanded;
extern float     g_rippleStart;
extern HHOOK     g_keyHook;
extern bool      g_aotCapturing;
extern std::vector<UINT> g_aotLive;
extern bool      g_aotKeyDown[256];
extern std::mt19937 g_rng;
float Rand(float a, float b);
void  UpdateKeyHook();
std::wstring AotKeyName2(UINT key);

// ---- breathing (definitions in 41_breath.cpp) --------------------------------
extern HWND    g_breathWnd;
extern Surface g_breathSurf;
void StartBreathing(int idx);
void StopBreathing();
void RenderBreathing();

// ---- breathing picker (definitions in 50_picker.cpp) ------------------------
bool InRect(const D2D1_RECT_F& r, float x, float y);
LRESULT CALLBACK ChooseProc(HWND h, UINT m, WPARAM w, LPARAM l);
void ShowBreathChooser();

// ---- breathing exercise table (definitions in 41_breath.cpp) ----------------
struct BreathPhase { const wchar_t* label; float secs; float from, to; };
struct Exercise { const wchar_t* name; const wchar_t* pattern; std::vector<BreathPhase> phases; };
const std::vector<Exercise>& Exercises();
LRESULT CALLBACK BreathProc(HWND h, UINT m, WPARAM w, LPARAM l);

// ---- system stats + sampler thread (definitions in 60_monitor_data.cpp) -----
struct SysStats { float cpu = -1, mem = -1; double down = -1, up = -1; };
extern SysStats        g_stats;
extern CRITICAL_SECTION g_statsLock;
extern HANDLE          g_samplerThread;
extern volatile LONG   g_samplerStop;
void ReadNetTotals(ULONG64& in, ULONG64& out);
ULONG64 FtToU64(const FILETIME& f);
DWORD WINAPI SamplerThread(void*);

// ---- per-process TCP sampler (definitions in 61a_net_sampler.cpp) -----------
struct ProcNetRow {
    DWORD pid = 0;
    wchar_t name[80] = {};
    wchar_t service[64] = {};
    wchar_t desc[120] = {};
    int conns = 0;
    double down = 0, up = 0;
    double cumDown = 0, cumUp = 0;        // bytes since the panel was opened
};
extern std::vector<ProcNetRow> g_procNet;
extern volatile LONG g_netKick;

// ---- network panel (definitions in 61b_net_panel.cpp) -----------------------
extern HWND g_netWnd;
extern Surface g_netSurf;
extern std::vector<ProcNetRow> g_netRows;
extern ProcNetRow g_netConfirmRow;
extern wchar_t g_netErrorText[320];
extern bool g_netConfirmOpen;
extern bool g_netConfirmTree;         // the confirm dialog ends a process tree
extern bool g_netErrorOpen;
extern bool g_netInfoOpen;
extern wchar_t g_netInfoTitle[64];
extern wchar_t g_netInfoText[400];
extern DWORD g_netSelPid, g_netHoverPid;
extern int   g_netHot;
extern int   g_netScroll;
extern bool  g_netSkipUp;
extern volatile LONG g_netOpen;
bool NetPanelOpen();
bool NetFrozen();
void NetSetFrozen(bool frozen);
void NetResetTotals();
int  NetHit(float x, float y);
struct NetGeom {
    float w, h, rowTop, rowH;
    int visible;
    D2D1_RECT_F x;
};
NetGeom NetGeometry();
struct NetActionGeom {
    D2D1_RECT_F location, tree;
};
NetActionGeom NetActionLayout();
void RenderNet();
void BeginRowAction(const ProcNetRow& r);
void BeginTreeAction(const ProcNetRow& r);
void DoRowAction(const ProcNetRow& r);
void OpenProcessLocation(const ProcNetRow& r);
LRESULT CALLBACK NetProc(HWND h, UINT m, WPARAM w, LPARAM l);
void ShowNetPanel();

// ---- taskbar monitor (definitions in 62_monitor.cpp) ------------------------
inline constexpr float MONITOR_GAP = 8.0f;
extern bool  g_monRight;
extern HWND  g_monWnd;
void DestroyMonitor();
void PlaceMonitor();
void RenderMonitor();
LRESULT CALLBACK MonitorProc(HWND h, UINT m, WPARAM w, LPARAM l);

// ---- always on top (definitions in 72_aot.cpp) ------------------------------
inline constexpr UINT  AOT_HK_ID   = 0xA07;
inline constexpr UINT  DND_HK_ID   = 0xA08;
inline constexpr UINT  DRANK_HK_ID = 0xA09;
inline constexpr DWORD AOT_DEF_MODS = MOD_ALT | MOD_SHIFT;
inline constexpr UINT  AOT_DEF_KEY  = 'Z';
inline constexpr UINT  DRANK_DEF_KEY = 'X';
inline constexpr UINT  DND_DEF_KEY   = 'C';

enum ShortcutId { SC_AOT = 0, SC_DRANK = 1, SC_DND = 2, SC_COUNT = 3 };
DWORD       ShortcutMods(int id);
UINT        ShortcutKey(int id);
std::wstring ShortcutText(int id);
const wchar_t* ShortcutName(int id);
DWORD       ShortcutDefaultMods(int id);
UINT        ShortcutDefaultKey(int id);
void ShortcutsLoad();
void ShortcutsSave();
void ShortcutsRegisterAll();
void ShortcutsUnregisterAll();
bool ShortcutRegisterOne(int id);
void ShortcutSet(int id, DWORD mods, UINT key);
void AotToggle();
void AotUpdateBorder();
extern HWINEVENTHOOK g_aotLocEventHook;
extern HWINEVENTHOOK g_aotFgEventHook;
extern HWINEVENTHOOK g_aotDestroyHook;
extern HWND        g_aotCapWnd;
void AotUnpin();
void AotLocEvent(HWINEVENTHOOK hook, DWORD ev, HWND hwnd, LONG idObj, LONG idChild, DWORD thr, DWORD ms);

// ---- AOT shortcut card (definitions in 73_aot_card.cpp) ---------------------
extern Surface g_aotCapSurf;
extern DWORD   g_aotPendMods;
extern UINT    g_aotPendKey;
void ShowShortcutCapture(int id);
void HideAotCapture();
void RenderAotCapture();
void AotValidate(DWORD mods, UINT key);
void AotPendingFromLive();
LRESULT CALLBACK AotCaptureProc(HWND h, UINT m, WPARAM w, LPARAM l);

// ---- tray menu (definitions in 74_tray_menu.cpp) ----------------------------
void ShowTrayMenu();
LRESULT CALLBACK TrayMenuProc(HWND h, UINT m, WPARAM w, LPARAM l);

// ---- tray icon + autostart (definitions in 70_tray.cpp) ---------------------
inline constexpr const wchar_t* TASK_NAME     = L"Dewdrop";
inline constexpr const wchar_t* OLD_TASK_NAME = L"pi";
inline constexpr const wchar_t* OLDER_TASK_NAME = L"Start2003";
void AddTrayIcon();
void SetAutostart(bool on);
bool AutostartEnabled();
void EnsureTaskPowerSettings();
bool RunKeyPresent();
DWORD RunHidden(const wchar_t* args);
ULONGLONG IntervalMs();
void RunAotGuard(DWORD parentPid);

#endif // DEWDROP_API_H
