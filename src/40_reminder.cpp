// =============================================================================
// Dewdrop — drop card state: geometry globals, key hook, start/stop prototypes
//     src/40_reminder.cpp   (own translation unit; interface in src/dewdrop_api.h)
// =============================================================================

#include "dewdrop_api.h"

// ----------------------------------------------------------------------------
// 💧 Reminder: a drop slides off a leaf and drips away (repeats until Space)
// ----------------------------------------------------------------------------
bool       g_animating;
bool       g_breathActive;
ULONGLONG  g_animStart;
int        g_dropX, g_dropY;           // reminder card position on screen
float      g_fallTime, g_gravity, g_R;
float      g_fillLevel;              // 0 = empty glass, 1 = full
float      g_prevFill;               // level before the current step
bool       g_dropLanded;             // the current drop is in the water
float      g_rippleStart;            // when it landed, for the ripple
HHOOK      g_keyHook;
static bool       g_swallowSpaceUp;
bool       g_aotCapturing;      // the shortcut card is listening for a chord
std::wstring AotKeyName2(UINT);
std::vector<UINT> g_aotLive;    // keys of the chord being pressed, in order
bool       g_aotKeyDown[256];   // which keys are held right now
std::mt19937 g_rng{std::random_device{}()};


float Rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(g_rng); }

// Space stops the drop (or the breathing exercise). The key press is not passed on to other apps.
static LRESULT CALLBACK KeyHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
        const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)l;
        if (g_aotCapturing) {                       // the shortcut card is listening
            const UINT vk = k->vkCode;
            if (w == WM_KEYDOWN || w == WM_SYSKEYDOWN) {
                if (vk == VK_ESCAPE) { PostMessageW(g_main, WM_APP_AOT_CANCEL, 0, 0); return 1; }
                if (vk < 256 && !g_aotKeyDown[vk]) {
                    bool idle = true;               // nothing held: a brand new chord starts here
                    for (int i = 0; i < 256; ++i) if (g_aotKeyDown[i]) { idle = false; break; }
                    if (idle) g_aotLive.clear();
                    g_aotKeyDown[vk] = true;
                    if (g_aotLive.size() < 3)
                        g_aotLive.push_back(vk);    // the chord always shows three keys at most
                    PostMessageW(g_main, WM_APP_AOT_UPDATE, 0, 0);
                }
                return 1;                           // the keys never reach other applications
            }
            if (w == WM_KEYUP || w == WM_SYSKEYUP) {
                if (vk < 256) g_aotKeyDown[vk] = false;
                return 1;
            }
        }
        if (k->vkCode == VK_SPACE) {
            if ((w == WM_KEYDOWN || w == WM_SYSKEYDOWN) && (g_animating || g_breathActive)) {
                if (!g_swallowSpaceUp) PostMessageW(g_main, WM_APP_SPACE, 0, 0);   // ignore auto-repeat
                g_swallowSpaceUp = true;
                return 1;
            }
            if ((w == WM_KEYUP || w == WM_SYSKEYUP) && g_swallowSpaceUp) {
                g_swallowSpaceUp = false;
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

void UpdateKeyHook() {
    static bool warned = false;
    bool need = g_animating || g_breathActive || g_aotCapturing;
    if (need && !g_keyHook) {
        g_keyHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyHook, g_inst, 0);
        if (!g_keyHook && !warned) {                // Space / chord keys will not answer
            warned = true;
            DewLog(L"keyboard hook could not be installed (error %lu)", GetLastError());
        }
    }
    if (!need && g_keyHook) { UnhookWindowsHookEx(g_keyHook); g_keyHook = nullptr; }
}
