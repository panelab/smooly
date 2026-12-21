// engine_win.cpp: smooly's Windows engine. Momentum smooth scrolling and button
// remapping through low-level mouse / keyboard hooks, an animation thread that sends the
// synthetic input, shake-to-locate and cursor themes, the on-screen overlay, profiles,
// Logitech HID++ and the updater. No UI: the Qt app drives it through smooly::Engine
// (engine.h) and hears back through EngineEvents.
//
// Threads:
//   hook      WH_MOUSE_LL + WH_KEYBOARD_LL, time-critical, decides what every event does
//   anim      paces the glide and sends every synthetic event (SendInput)
//   cursor    places the pointer for the custom acceleration curve
//   control   a hidden top-level window: power / session / display / device broadcasts,
//             raw input, hotkeys, timers, the overlay, the foreground WinEvent hook and
//             every EngineEvents callback
//   logi      HID++ (hidpp.h)
// Public Engine methods run on the app's GUI thread and only post to the control thread
// or take g_mutex.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define OEMRESOURCE          // exposes the OCR_* system-cursor ids
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wininet.h>
#include <mmsystem.h>
#include <objidl.h>
#include <algorithm>
// GDI+'s headers use min / max unqualified; with NOMINMAX (MSVC builds) give them std's.
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#include <dbghelp.h>     // types only: MiniDumpWriteDump is loaded at run time
#include <thread>
#include <atomic>
#include <deque>
#include <mutex>
#include <chrono>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cwctype>
#include <string>
#include <vector>
#include "config.h"
#include "physics.h"
#include "shapes.h"
#include "store.h"
#include "engine.h"
#include "sysctl.h"
#include <tlhelp32.h>
#include "hidpp.h"
#include "touch.h"
#include "ease.h"
#include "pixscale.h"
#include "viewers.h"
#include "draglock.h"
#include "buttonmotion.h"
#include "pacing.h"
#include "lookupcache.h"
#include "cursorreq.h"
#include "shake.h"

// Some OCR_* system-cursor ids are missing from older MinGW headers; define any gaps.
#ifndef OCR_NORMAL
#define OCR_NORMAL      32512
#endif
#ifndef OCR_IBEAM
#define OCR_IBEAM       32513
#endif
#ifndef OCR_WAIT
#define OCR_WAIT        32514
#endif
#ifndef OCR_CROSS
#define OCR_CROSS       32515
#endif
#ifndef OCR_UP
#define OCR_UP          32516
#endif
#ifndef OCR_SIZENWSE
#define OCR_SIZENWSE    32642
#endif
#ifndef OCR_SIZENESW
#define OCR_SIZENESW    32643
#endif
#ifndef OCR_SIZEWE
#define OCR_SIZEWE      32644
#endif
#ifndef OCR_SIZENS
#define OCR_SIZENS      32645
#endif
#ifndef OCR_SIZEALL
#define OCR_SIZEALL     32646
#endif
#ifndef OCR_NO
#define OCR_NO          32648
#endif
#ifndef OCR_HAND
#define OCR_HAND        32649
#endif
#ifndef OCR_APPSTARTING
#define OCR_APPSTARTING 32650
#endif
#ifndef OCR_HELP
#define OCR_HELP        32651
#endif
#ifndef WM_WTSSESSION_CHANGE
#define WM_WTSSESSION_CHANGE 0x02B1
#endif
#ifndef WTS_CONSOLE_CONNECT
#define WTS_CONSOLE_CONNECT 0x1
#define WTS_REMOTE_CONNECT  0x3
#define WTS_SESSION_LOCK    0x7
#define WTS_SESSION_UNLOCK  0x8
#endif

// ------------------------------------------------------------------ globals
static const ULONG_PTR kInjectTag = 0xC0FFEE;  // stamp on our own synthetic events

static std::atomic<bool> g_running{true};
static HHOOK             g_hook   = nullptr;

// Per-axis wheel and drag motion, guarded by g_mutex. See physics.h.
static ScrollAxis g_axV, g_axH;   // see physics.h
static double   g_accV = 0.0, g_accH = 0.0;    // sub-unit emission remainder (anim thread only)
static WheelAccel g_burstV, g_burstH;          // wheel acceleration per axis (physics.h)
static LONGLONG g_lastV = 0,  g_lastH = 0;     // last notch time (QPC ticks, hook thread only)
static LONGLONG g_qpcFreq = 1;
static HANDLE   g_wake = nullptr;              // pokes the anim thread out of its idle park
static DWORD    g_hookTid = 0;                 // dedicated WH_MOUSE_LL thread id

// click-gesture request, produced in the hook and consumed by the animation thread
static std::atomic<int> g_gesture{0};          // 0 none · 1 word · 2 line · 3 word+copy
static std::atomic<int> g_zoomDelta{0};        // queued Ctrl+wheel (zoom) delta
// a button action to run on the animation thread (carries a key combo / text)
struct PendingAct { int action = 0; int combo = 0; std::wstring text; };
static std::deque<PendingAct> g_actQ;          // FIFO action queue (guarded by g_mutex)
static std::atomic<bool> g_actReady{false};

// active managed press — shared between hook (GUI thread) and animation thread
static std::atomic<int>      g_pBtn{0};        // button code of the active press (0 = none)
static std::atomic<LONGLONG> g_pDownAt{0};
static std::atomic<bool>     g_pHoldFired{false};
static std::atomic<bool>     g_pPressFired{false};  // click already fired on the press (see WM_*BUTTONDOWN)
static std::atomic<bool>     g_pScrolled{false};
static std::atomic<int>      g_pHoldAction{0}; // hold action of the active press
static std::atomic<int>      g_pHoldCombo{0};  // hold key-combo (if hold action = shortcut)
static std::atomic<int>      g_holdHeldBtn{0}; // mouse button (1 mid/4 back/5 fwd) held DOWN by a Hold gesture
static std::atomic<LONGLONG> g_touchpadUntil{0}; // pass wheel through untouched until this QPC tick (recent touchpad use)
static std::wstring          g_pHoldText;      // hold text (guarded by g_mutex)
static std::atomic<int>      g_pDragAction{0}; // drag action of the active press
static std::atomic<bool>     g_pDragged{false};
static std::atomic<int>      g_pendAction{0};  // deferred single-click action
static std::atomic<int>      g_pendCombo{0};
static std::wstring          g_pendText;       // deferred single-click text (guarded)
static std::atomic<LONGLONG> g_pendDeadline{0};
static std::atomic<int>      g_dragCmd{0};     // 1 desktop-left · 2 desktop-right · 3 Task View · 4 Back · 5 Forward · 6 Show desktop
static std::atomic<bool>     g_grabWant{false};    // hook: a Grab (hand-pan) drag is active
static std::atomic<bool>     g_grabApplied{false}; // anim: the hand cursor is currently installed
static void ApplyGrabCursor();     // install a Figma-style grab hand as every cursor (anim thread)
static int      g_lastClickBtn = 0, g_lastClickMods = 0, g_lastClickWith = 0;
static uint64_t g_lastClickGen = 0;
static LONGLONG g_lastClickAt = 0;                    // click cycle (hook only)
static int      g_clickLevel   = 0;                   // click level: 1 single, 2 double, 3 triple (hook only)
static LONG     g_dragLastX = 0, g_dragLastY = 0; static DragStart g_dragStart; static int g_dragAccX = 0;  // drag (hook only)
static DragLock g_lock;                               // Scroll & Navigate: scroll or swipe (hook only)
static RateVel2D g_dragVel;                           // drag velocity for inertia (hook only, units/ms)
static std::atomic<bool> g_panActive{false};          // active held drag pan (Scroll / Grab / Scroll & Navigate)
static std::atomic<bool> g_clearAcc{false};           // clear anim-thread g_accV/g_accH on glide stop
static LONG     g_gestDx = 0, g_gestDy = 0;         // gesture net displacement while a Gesture button is held (hook only)
static FlickActions g_flicks;
static bool     g_gestFired = false;                // flick already fired during this press (hook only)
static int      g_precSaved = 0;                    // OS pointer speed saved while a Precision button is held (0 = not engaged)
static std::atomic<int> g_precToggleSaved{0};       // OS pointer speed saved while sticky Precision mode is toggled on
static std::atomic<int>  g_modWant{0};              // modifier VK a "Hold Ctrl/Shift/Alt/Win" action wants held (anim applies it)
static int               g_modApplied = 0;          // modifier VK the anim thread currently holds down (anim only)
static std::atomic<int>  g_volSteps{0};             // queued volume steps (+up / -down)
static std::atomic<int>  g_tabSteps{0};             // queued tab switches (+next / -previous)
static std::atomic<int>  g_deskSteps{0};            // queued desktop switches (+right / -left)
static std::atomic<int>  g_pageSteps{0};            // queued Page Down (+) / Page Up (-) taps (Page-by-page modifier)
static bool     g_glideZoom = false;                // current glide is a Smooth zoom: emit it with Ctrl (g_mutex)
static int      g_glideKeep = 0;                    // modifiers the glide needs held; letting one go stops it (g_mutex)
// Auto-click: held (Click / Hold slot, stops with the button) or latched (Double /
// Triple / gestures: the same action again stops it).
static std::atomic<bool> g_autoClickHeld{false}, g_autoClickLatch{false};
static LONGLONG g_autoClickNext = 0;                // anim thread only
static LONGLONG g_holdRepNext = 0;                  // anim: next repeat of a repeating Hold (0 = none)
static std::atomic<int>  g_tiltCmd{0};              // queued tilt-wheel action (kButtonActions index, or 102/103 tab)
static std::atomic<bool> g_autoOn{false};           // Autoscroll drag active
static std::atomic<int>  g_autoX{0}, g_autoY{0};    // Autoscroll: virtual offset from the anchor (px, hook writes)
static int      g_btnWheelAcc = 0, g_btnWheelBtn = 0, g_btnWheelAct = 0; // Click+Scroll step actions (hook only)
static int      g_pageWheelAcc = 0, g_pageWheelMod = 0;                  // Modifier Page-by-page accumulator (hook only)
static int      g_dragAccY = 0;                     // Zoom / Volume drag: vertical accumulator (hook only)
static LONGLONG g_tiltLastAt = 0, g_tiltNextAt = 0; static int g_tiltDir = 0;   // tilt-as-buttons state (hook only)
// Glide guards: a glide that outlives what started it must stop rather than land
// somewhere it was never aimed (see AnimationLoop).
static int      g_glideMods = 0;                    // modifier mask when the current wheel glide was queued (g_mutex)
static HWND     g_glideRoot = nullptr;              // top-level window the wheel glide is scrolling (g_mutex)
static bool     g_glideWheel = false;               // current glide came from the wheel, not a drag (g_mutex)
#define WM_HOOK_REHOOK (WM_APP + 20)                // to the hook thread: reinstall the hooks now
#define WM_HOOK_RESET  (WM_APP + 21)                // to the hook thread: drop any half-finished press
#define WM_HOOK_HIDBTN (WM_APP + 22)                // to the hook thread: Logitech button 8 / 9 (wParam) went down / up (lParam)
#define WM_HOOK_KBSYNC (WM_APP + 23)                // to the hook thread: install or remove the keyboard hook to match the settings
// Copy-on-select: hold the C key and drag-select with the left button -> auto Ctrl+C on release.
static std::atomic<bool>      g_cHeld{false};       // physical C key currently held (set by the keyboard hook)
static bool                   g_cCopyArmed = false; // a C+left-drag is in progress (hook thread only)
static bool                   g_cCopyDragged = false;
static std::atomic<bool>      g_cModifierActive{false}; // C is acting as the copy modifier -> suppress 'c' until released
static LONG                   g_cDownX = 0, g_cDownY = 0;
static std::atomic<ULONGLONG> g_copyDeadline{0};    // GetTickCount64() at which to fire the deferred Ctrl+C (0 = none)
static HHOOK    g_kbHook     = nullptr;             // low-level keyboard hook (C-key tracking), only while copy-on-select is on (hook thread)
static std::atomic<bool> g_kbHooked{false};         // g_kbHook is installed (status)

// shake-to-locate state (touched only by the pointer-effects thread, except g_bigUntil / g_findReq)
static std::atomic<LONGLONG> g_bigUntil{0};    // keep cursor big until this tick
static std::atomic<bool>     g_findReq{false}; // "Find cursor" action: grow even with shake-to-locate off
static double g_shakeScale = 1.0;              // current eased zoom factor
static bool   g_cursorBig  = false;            // are the system cursors currently scaled?
static bool   g_othersBig  = false;            // have the non-arrow cursors been set big?
static HANDLE g_fxWake     = nullptr;          // pokes the pointer-effects thread (shake, grab hand)
static std::atomic<int> g_themeGen{0};         // bumped whenever the scheme or its size is (re)applied
static void wakeFx() { if (g_fxWake) SetEvent(g_fxWake); }
static smooly::CursorRedraw g_shakeDrawn;      // last applied arrow (size, trail): throttles re-applies
static POINT  g_trailLast  = {};               // pointer position last frame, for the motion trail
static bool   g_trailHave  = false;
static double g_trailVX = 0.0, g_trailVY = 0.0;   // smoothed pointer velocity, px/s

// ------------------------------------------------------------------ control thread
static std::atomic<HWND>  g_wnd{nullptr};       // the control thread's hidden top-level window
static DWORD              g_ctlTid = 0;
static DWORD              g_guiTid = 0;         // the thread that called start() (the app's GUI thread)
static smooly::EngineEvents g_ev;               // called on the control thread only
static double             S      = 1.0;         // DPI scale (overlay drawing)
static int                g_dpi  = 96;
static int                g_sysSpeed = 10;      // system pointer speed at launch
static int                g_origMouse[3] = { 6, 10, 1 };  // saved accel params to restore
static ULONG_PTR          g_gdiplus = 0;        // GDI+ token (high-quality cursor scaling, overlay)
static std::mutex         g_lastAppMx;          // guards g_lastAppExe (control thread writes, app reads)
static std::atomic<bool>  g_capture{false};     // the app's capture area is hovered: report presses via `captured`

// Grab / pan hand (Material "pan_tool", 24x24, single filled path) — the grab cursor.
static const char* IC_HANDGRAB[] = {
    "M23 5.5V20c0 2.2-1.8 4-4 4h-7.3c-1.08 0-2.1-.43-2.85-1.19L1 14.83s1.26-1.23 1.3-1.25c.22-.19.49-.29.79-.29c.22 0 .42.06.6.16c.04.01 4.31 2.46 4.31 2.46V4c0-.83.67-1.5 1.5-1.5S11 3.17 11 4v7h1V1.5c0-.83.67-1.5 1.5-1.5S15 .67 15 1.5V11h1V2.5c0-.83.67-1.5 1.5-1.5s1.5.67 1.5 1.5V11h1V5.5c0-.83.67-1.5 1.5-1.5s1.5.67 1.5 1.5z" };

#ifdef SMOOLY_VERSION
#define APP_VERSION_A SMOOLY_VERSION
#else
#define APP_VERSION_A "0.5.0"
#endif
#define WIDEN2(x) L ## x
#define WIDEN(x) WIDEN2(x)
#define APP_VERSION WIDEN(APP_VERSION_A)
static const wchar_t* const URL_GITHUB  = L"https://github.com/panelab/smooly";
// Updates come from this repo's GitHub releases and nowhere else — the host is checked
// before anything is downloaded, so a tampered release body can't point us elsewhere.
static const wchar_t* const UPDATE_API  = L"https://api.github.com/repos/panelab/smooly/releases/latest";
static const wchar_t* const UPDATE_HOST = L"github.com";

#define TIMER_PROFILE 7    // retry a profile switch once no button is held
#define TIMER_RING    8    // Hold ring animation
#define TIMER_WATCH   9    // dead-hook check
#define TIMER_COEXIST 10   // look for other mouse software
#define TIMER_LOGI    12   // devices changed: look for Logitech mice again once things settle
#define TIMER_UPDATE  13   // the launch-time update check
#define HOTKEY_SETTINGS 1  // Ctrl+Alt+S
#define HOTKEY_PAUSE    2  // Ctrl+Alt+Shift+S
// To the control window.
#define WM_APP_NOTIFY   (WM_APP + 4)   // lParam = new std::wstring: a notification
#define WM_APP_SPEEDCYC (WM_APP + 5)   // "Cycle pointer speed" fired
#define WM_APP_OVERLAY  (WM_APP + 7)   // overlay: wParam 0 hide · 1 trail · 2 autoscroll anchor · 3 hold ring · 4 refresh
#define WM_APP_CAPTURED (WM_APP + 8)   // capture mode: wParam = button | mods<<4 | with<<8
#define WM_APP_WHOLE    (WM_APP + 9)   // lParam = top-level window that moves a full notch per wheel message
#define WM_APP_LOGI     (WM_APP + 10)  // lParam = new std::wstring: a Logitech mouse with a mappable thumb button
#define WM_APP_TOGGLE   (WM_APP + 11)  // "Pause smooly": flip the master switch
#define WM_APP_LEFTHINT (WM_APP + 12)  // capture mode: a plain left click can't be added
#define WM_ENG_SETTINGS (WM_APP + 30)  // Engine::settingsChanged
#define WM_ENG_MASTER   (WM_APP + 31)  // Engine::setMaster(wParam)
#define WM_ENG_RELOAD   (WM_APP + 32)  // Engine::reloadAll
#define WM_ENG_RULES    (WM_APP + 33)  // Engine::applyProfileRules
#define WM_ENG_PREVIEW  (WM_APP + 34)  // Engine::previewPointerSpeed(wParam)
#define WM_ENG_STOP     (WM_APP + 35)  // Engine::stop: tear the control thread down
#define WM_ENG_CURSORS  (WM_APP + 36)  // Engine::reapplyCursors

static int P(int v) { return (int)(v * S + 0.5); }   // scale a base-96 coordinate
// Effective DPI of the monitor showing `pt` (shcore, Windows 8.1+), else the system DPI.
static int monitorDpi(POINT pt) {
    typedef HRESULT (WINAPI *DpiFn)(HMONITOR, int, UINT*, UINT*);
    static const DpiFn fn = []() -> DpiFn {
        HMODULE m = LoadLibraryW(L"shcore.dll");
        return m ? (DpiFn)(void*)GetProcAddress(m, "GetDpiForMonitor") : nullptr;
    }();
    UINT x = 0, y = 0;
    if (fn && SUCCEEDED(fn(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), 0 /* MDT_EFFECTIVE_DPI */, &x, &y)) && x) return (int)x;
    return g_dpi;
}

static LONGLONG nowTicks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static double   ticksToMs(LONGLONG d) { return (double)d * 1000.0 / (double)g_qpcFreq; }

// Settings are plain ints that the app writes and the hook reads; a stale or hand-edited
// config.ini must never index past a table, so every lookup goes through clampIdx (store.h).
static int holdMs()     { return kHoldDelayMs[clampIdx(g_cfg.holdDelay, 4, 1)]; }
static int dblMs()      { int i = clampIdx(g_cfg.dblSpeed, 4, 1); return i == 3 ? (int)GetDoubleClickTime() : kDblClickMs[i]; }
static int dragPx()     { return kDragZonePx[clampIdx(g_cfg.dragZone, 4, 1)]; }
static int gestPx()     { int g = kGestureMinPx + (dragPx() - 6) * 2; return g < 12 ? 12 : g; }
static double stepPx()  { int v = g_cfg.speedPx; return v < 30 ? 30.0 : v > 600 ? 600.0 : (double)v; }
static double hMulCfg() { return kHSpeedMul[clampIdx(g_cfg.hspeed, 4, 1)]; }
static double deskMul() { return kDeskDistMul[clampIdx(g_cfg.deskDist, 3, 1)]; }
static int modMask() {
    int m = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) m |= 1;
    if (GetAsyncKeyState(VK_SHIFT)   & 0x8000) m |= 2;
    if (GetAsyncKeyState(VK_MENU)    & 0x8000) m |= 4;
    if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) m |= 8;
    return m;
}
// modMask at most once per hook event: `cache` starts at -1.
static int modsOnce(int& cache) { if (cache < 0) cache = modMask(); return cache; }

// ------------------------------------------------------------------ autostart
// Autostart has exactly ONE owner: the HKCU\...\Run value below. Installers up to
// 1.0.x *also* dropped a shortcut in the Startup folder, so at login Windows fired
// both and started two copies of smooly — two low-level mouse hooks, every notch
// handled twice. RemoveStartupShortcuts() clears that legacy path; the single-
// instance mutex in WinMain is the belt-and-braces backstop.
static const wchar_t* const kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

static void RemoveStartupShortcuts() {
    wchar_t p[MAX_PATH];
    // The per-user folder is ours to clean. The all-users one lives under ProgramData
    // and needs elevation — if the delete fails the mutex still keeps us to one copy.
    if (SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, 0, p) == S_OK)
        DeleteFileW((std::wstring(p) + L"\\smooly.lnk").c_str());
    if (SHGetFolderPathW(nullptr, CSIDL_COMMON_STARTUP, nullptr, 0, p) == S_OK)
        DeleteFileW((std::wstring(p) + L"\\smooly.lnk").c_str());
}

// True if a Startup-folder shortcut we couldn't delete is still going to launch us.
static bool StrayStartupShortcut() {
    wchar_t p[MAX_PATH];
    if (SHGetFolderPathW(nullptr, CSIDL_COMMON_STARTUP, nullptr, 0, p) == S_OK
        && GetFileAttributesW((std::wstring(p) + L"\\smooly.lnk").c_str()) != INVALID_FILE_ATTRIBUTES)
        return true;
    if (SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, 0, p) == S_OK
        && GetFileAttributesW((std::wstring(p) + L"\\smooly.lnk").c_str()) != INVALID_FILE_ATTRIBUTES)
        return true;
    return false;
}

// The registry is the source of truth for "launch at login" — the installer can set
// it too, so reading it back beats trusting the ini.
static bool IsStartupOn() {
    HKEY k; bool on = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        on = RegQueryValueExW(k, L"smooly", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
        RegCloseKey(k);
    }
    return on || StrayStartupShortcut();
}

static void SetStartup(bool on) {
    RemoveStartupShortcuts();          // whichever way we're going, the .lnk path must not survive
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS)
        return;
    if (on) {
        // If an all-users shortcut survived the delete above (no elevation), it is
        // already launching us — adding the Run value on top is what caused the
        // double process in the first place. Leave it as the sole owner.
        if (StrayStartupShortcut()) { RegCloseKey(k); return; }
        wchar_t path[MAX_PATH]; GetModuleFileNameW(nullptr, path, MAX_PATH);
        // --startup tells the new process it was launched by the login sequence, so it
        // stays in the tray instead of throwing the settings window in the user's face.
        std::wstring q = L"\"" + std::wstring(path) + L"\" --startup";
        RegSetValueExW(k, L"smooly", 0, REG_SZ,
                       (const BYTE*)q.c_str(), (DWORD)((q.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"smooly");
    }
    RegCloseKey(k);
}

// Launch-time repair of the Run value (the exe moved, or the value went missing). It
// must not steal autostart from ANOTHER copy that still exists: running a dev build next
// to the installed one used to re-point login at the dev build.
static void SyncStartup() {
    HKEY k; wchar_t val[MAX_PATH * 2] = {}; DWORD sz = sizeof(val), type = 0;
    bool have = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        have = RegQueryValueExW(k, L"smooly", nullptr, &type, (BYTE*)val, &sz) == ERROR_SUCCESS && type == REG_SZ;
        RegCloseKey(k);
    }
    if (have) {
        std::wstring v = val, exe = v;
        if (!v.empty() && v[0] == L'"') { size_t q = v.find(L'"', 1); exe = v.substr(1, q == std::wstring::npos ? std::wstring::npos : q - 1); }
        wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
        if (_wcsicmp(exe.c_str(), self) && GetFileAttributesW(exe.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    }
    SetStartup(true);
}

// ---- precision touchpad direction --------------------------------------------------
// Windows doesn't route precision-touchpad scrolling through the wheel hook (modern apps
// get it as DirectManipulation), so smooly can't reshape it. It sets Windows' own
// "Scrolling direction" instead, through SPI_GET/SETTOUCHPADPARAMETERS (Windows 11 22H2
// and later). Declared here so it builds with any SDK; layout per TOUCHPAD_PARAMETERS v1.
namespace tp {
struct Params {
    UINT versionNumber;
    UINT maxSupportedContacts;
    INT  legacyTouchpadFeatures;
    BOOL touchpadPresent : 1, legacyTouchpadPresent : 1, externalMousePresent : 1, touchpadEnabled : 1,
         touchpadActive : 1, feedbackSupported : 1, clickForceSupported : 1, reserved1 : 25;
    BOOL allowActiveWhenMousePresent : 1, feedbackEnabled : 1, tapEnabled : 1, tapAndDragEnabled : 1,
         twoFingerTapEnabled : 1, rightClickZoneEnabled : 1, mouseAccelSettingHonored : 1, panEnabled : 1,
         zoomEnabled : 1, scrollDirectionReversed : 1, reserved2 : 22;
    INT  sensitivityLevel;
    UINT cursorSpeed, feedbackIntensity, clickForceSensitivity, rightClickZoneWidth, rightClickZoneHeight;
};
static_assert(sizeof(Params) == 44, "TOUCHPAD_PARAMETERS v1 is 44 bytes");
const UINT kGet = 0x00AE, kSet = 0x00AF;   // SPI_GETTOUCHPADPARAMETERS / SPI_SETTOUCHPADPARAMETERS

static bool read(Params* p) {
    ZeroMemory(p, sizeof *p);
    p->versionNumber = 1;
    return SystemParametersInfoW(kGet, sizeof *p, p, 0) && p->touchpadPresent;
}
// Is there a precision touchpad whose direction smooly can set?
static bool available() { Params p; return read(&p); }
// tpDir: 0 leave alone, 1 natural (content follows the fingers), 2 traditional.
// Windows' default, "Down motion scrolls up", is natural; scrollDirectionReversed is the
// other choice ("Down motion scrolls down").
static void apply(int tpDir) {
    if (tpDir == 0) return;
    Params p;
    if (!read(&p)) return;
    const BOOL reversed = tpDir == 2;
    if (p.scrollDirectionReversed == reversed) return;
    p.scrollDirectionReversed = reversed;
    SystemParametersInfoW(kSet, sizeof p, &p, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
}
} // namespace tp

static void ApplyPointerSpeed(int speed) {   // 1..20, the OS pointer sensitivity
    if (speed < 1) speed = 1; else if (speed > 20) speed = 20;
    // No SPIF_SENDCHANGE: the speed applies live immediately; broadcasting
    // WM_SETTINGCHANGE to every window on each drag tick is what made it lag.
    SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)speed, 0);
}
static void ApplyNoAccel(bool on) {          // toggle "enhance pointer precision"
    int m[3] = { on ? 0 : g_origMouse[0], on ? 0 : g_origMouse[1], on ? 0 : g_origMouse[2] };
    SystemParametersInfoW(SPI_SETMOUSE, 0, m, SPIF_SENDCHANGE);
}
// ----------------------------------------------------------------- updates
// Checks this repo's latest GitHub release, and on request downloads the setup .exe
// and hands it to Inno Setup silently. Uses WinINet so there's no dependency beyond
// what ships with Windows. Every network call runs on a worker thread — never the
// GUI thread and never the hook thread.
struct UpdateInfo {
    std::wstring version;     // e.g. "0.2.0" (tag_name, leading 'v' stripped)
    std::wstring assetUrl;    // browser_download_url of the setup .exe
    bool         newer = false;
};

// Compare dotted numeric versions. Returns >0 if a > b.
static int versionCmp(const std::wstring& a, const std::wstring& b) {
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        int x = 0, y = 0;
        while (i < a.size() && a[i] >= L'0' && a[i] <= L'9') x = x * 10 + (a[i++] - L'0');
        while (j < b.size() && b[j] >= L'0' && b[j] <= L'9') y = y * 10 + (b[j++] - L'0');
        if (x != y) return x - y;
        while (i < a.size() && a[i] != L'.') i++;
        if (i < a.size()) i++;
        while (j < b.size() && b[j] != L'.') j++;
        if (j < b.size()) j++;
    }
    return 0;
}

// Minimal HTTPS GET. Returns false on any failure (offline is not an error worth
// bothering the user about on a background check).
static bool httpGet(const std::wstring& url, std::string& out) {
    out.clear();
    HINTERNET net = InternetOpenW(L"smooly-updater", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!net) return false;
    // GitHub's API rejects requests without a User-Agent, and we never want a cached body.
    HINTERNET h = InternetOpenUrlW(net, url.c_str(), L"Accept: application/vnd.github+json\r\n", (DWORD)-1L,
                                   INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_SECURE, 0);
    if (!h) { InternetCloseHandle(net); return false; }
    DWORD code = 0, len = sizeof(code), idx = 0;
    HttpQueryInfoW(h, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &code, &len, &idx);
    bool ok = (code == 200);
    if (ok) {
        char buf[4096]; DWORD got = 0;
        while (InternetReadFile(h, buf, sizeof(buf), &got) && got) out.append(buf, got);
    }
    InternetCloseHandle(h); InternetCloseHandle(net);
    return ok && !out.empty();
}

// Pull one JSON string field out of a flat response. Enough for tag_name and the
// asset URL — not worth a JSON parser for two lookups.
static std::string jsonStr(const std::string& js, const char* key, size_t from = 0) {
    std::string pat = std::string("\"") + key + "\"";
    size_t k = js.find(pat, from);
    if (k == std::string::npos) return "";
    k = js.find(':', k + pat.size());
    if (k == std::string::npos) return "";
    size_t a = js.find('"', k);
    if (a == std::string::npos) return "";
    size_t b = js.find('"', a + 1);
    if (b == std::string::npos) return "";
    return js.substr(a + 1, b - a - 1);
}
static std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static bool CheckForUpdate(UpdateInfo& info) {
    std::string js;
    if (!httpGet(UPDATE_API, js)) return false;
    std::wstring tag = widen(jsonStr(js, "tag_name"));
    if (tag.empty()) return false;
    if (tag[0] == L'v' || tag[0] == L'V') tag.erase(0, 1);
    info.version = tag;
    info.newer   = versionCmp(tag, APP_VERSION) > 0;
    // Find the first .exe asset. browser_download_url appears once per asset.
    size_t p = 0;
    while (true) {
        std::string u = jsonStr(js, "browser_download_url", p);
        if (u.empty()) break;
        p = js.find(u, p) + u.size();
        if (u.size() > 4 && u.compare(u.size() - 4, 4, ".exe") == 0) { info.assetUrl = widen(u); break; }
    }
    return true;
}

static bool DownloadTo(const std::wstring& url, const std::wstring& path) {
    // Only ever fetch from the project's own release host.
    if (url.rfind(L"https://", 0) != 0 || url.find(UPDATE_HOST) == std::wstring::npos) return false;
    HINTERNET net = InternetOpenW(L"smooly-updater", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!net) return false;
    HINTERNET h = InternetOpenUrlW(net, url.c_str(), nullptr, (DWORD)-1L,
                                   INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_SECURE, 0);
    if (!h) { InternetCloseHandle(net); return false; }
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool ok = false;
    if (f != INVALID_HANDLE_VALUE) {
        char buf[16384]; DWORD got = 0, put = 0; ok = true;
        while (InternetReadFile(h, buf, sizeof(buf), &got) && got)
            if (!WriteFile(f, buf, got, &put, nullptr)) { ok = false; break; }
        LARGE_INTEGER sz; ok = ok && GetFileSizeEx(f, &sz) && sz.QuadPart > 0;
        CloseHandle(f);
    }
    InternetCloseHandle(h); InternetCloseHandle(net);
    if (!ok) DeleteFileW(path.c_str());
    return ok;
}
// ------------------------------------------------------------- app exclusions
// Resolving the foreground process on every wheel notch would put a cross-process
// query on the hook's hot path. Instead a WinEvent hook recomputes this flag only
// when the foreground window actually changes, and MouseProc just reads the atomic.
static std::atomic<bool> g_appExcluded{false};
static HWINEVENTHOOK     g_fgHook = nullptr;

static std::wstring exeNameOf(HWND w) {
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (!pid) return L"";
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return L"";                       // elevated / protected: treat as "not excluded"
    wchar_t buf[MAX_PATH]; DWORD n = MAX_PATH;
    std::wstring name;
    if (QueryFullProcessImageNameW(h, 0, buf, &n)) {
        std::wstring full(buf, n);
        size_t s = full.find_last_of(L"\\/");
        name = (s == std::wstring::npos) ? full : full.substr(s + 1);
    }
    CloseHandle(h);
    return name;
}

// What a rule on the Apps list can match a window by.
struct AppId { std::wstring exe, path, cls, title; };
// An AppId from what the caller already has: an open process handle (or null) and the
// window's class name.
static AppId appIdFrom(HWND w, HANDLE proc, const wchar_t* cls) {
    AppId a;
    if (proc) {
        wchar_t buf[MAX_PATH]; DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(proc, 0, buf, &n)) {
            a.path.assign(buf, n);
            size_t sl = a.path.find_last_of(L"\\/");
            a.exe = (sl == std::wstring::npos) ? a.path : a.path.substr(sl + 1);
        }
    }
    a.cls = cls;
    // Another process's window: GetWindowText reads the stored caption without sending
    // it a message, so a hung app can't stall the hook.
    wchar_t t[256] = {}; GetWindowTextW(w, t, 255); a.title = t;
    return a;
}
static AppId appIdOf(HWND w) {
    if (!w) return AppId();
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    HANDLE h = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
    wchar_t cls[128] = {}; GetClassNameW(w, cls, 127);
    AppId a = appIdFrom(w, h, cls);
    if (h) CloseHandle(h);
    return a;
}
static bool ruleMatches(const std::wstring& e, const AppId& a) {
    if (!_wcsnicmp(e.c_str(), L"class:", 6))  return wildMatch(e.c_str() + 6, a.cls.c_str());
    if (!_wcsnicmp(e.c_str(), L"title:", 6))  return wildMatch(e.c_str() + 6, a.title.c_str());
    if (!_wcsnicmp(e.c_str(), L"device:", 7)) return false;
    if (e.find_first_of(L"\\/") != std::wstring::npos) return !a.path.empty() && wildMatch(e.c_str(), a.path.c_str());
    return !a.exe.empty() && wildMatch(e.c_str(), a.exe.c_str());
}
// First Apps-list rule (not a mouse rule) matching the window, or -1. Caller holds g_mutex.
static int ruleIndexFor(const AppId& a) {
    for (size_t i = 0; i < g_cfg.exclude.size(); i++) if (ruleMatches(g_cfg.exclude[i], a)) return (int)i;
    return -1;
}

// Which parts of smooly an app opted out of: bit 1 = scrolling, bit 2 = buttons. With
// "Only in listed apps" anything not on the list is left alone entirely. Image viewers
// that zoom a full step per wheel message keep their native wheel (viewers.h) unless
// the list says otherwise. Caller must not hold g_mutex.
static int exclFlagsFor(const AppId& a) {
    if (a.exe.empty() && a.cls.empty()) return 0;
    std::lock_guard<std::mutex> lock(g_mutex);
    int i = ruleIndexFor(a);
    if (i < 0) return g_cfg.onlyListed ? 3 : smooly::isWheelZoomViewer(a.exe, a.cls) ? smooly::kViewerWheel : 0;
    int md = i < (int)g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0;
    return md == 0 ? 3 : md == 1 ? 1 : md == 2 ? 2 : md == kExclWholeNotch ? 4 : 0;
}

// The foreground flag only covers "Ignore everything": it keeps pointer-level features
// (shake-to-locate, held-button drags) out of a fullscreen game. Wheel and button
// decisions use the window under the cursor instead (see rootUnder), because that is
// the window Windows actually delivers them to.
static std::atomic<int> g_fgFlags{0};  // control thread writes: exclusion bits of the app in front (status)
static std::wstring g_fgExe;           // control thread: its exe name (status() reads it under g_lastAppMx)
static void stopGlideLocked();
static void RefreshExcluded() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) { g_appExcluded.store(false); return; }
    AppId a = appIdOf(fg);
    const int newFlags = exclFlagsFor(a);
    const int prevFlags = g_fgFlags.exchange(newFlags);
    bool appChanged = false;
    { std::lock_guard<std::mutex> lk(g_lastAppMx); appChanged = (a.exe != g_fgExe); g_fgExe = a.exe; }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_rules.fg = -1;                   // profile the app in front asks for (-1 none)
        int i = ruleIndexFor(a);
        g_rules.recordMatch(a.exe, i, newFlags);
        if (i >= 0 && i < (int)g_cfg.exclMode.size() && g_cfg.exclMode[i] == kExclUseProfile) {
            int pid2 = i < (int)g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0;
            for (size_t k = 0; k < g_profiles.size(); k++) if (g_profiles[k].id == pid2) g_rules.fg = (int)k;
        }
        if (appChanged || newFlags != prevFlags) stopGlideLocked();   // momentum never carries across focus / exclusion changes
    }
    g_appExcluded.store(newFlags == 3);
}

// Last app the user worked in (not the shell, not smooly): what the tray offers to ignore.
// Clicking the tray icon makes the taskbar the foreground, so it has to be remembered.
static std::wstring g_lastAppExe;   // control thread writes (FgProc runs on it), under g_lastAppMx
static void ApplyProfileRules();
static void SuggestConflict(const std::wstring& exe, const wchar_t* cls);
static void CALLBACK FgProc(HWINEVENTHOOK, DWORD, HWND w, LONG, LONG, DWORD, DWORD) {
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (!w || pid == GetCurrentProcessId()) return;
    wchar_t cls[64] = {}; GetClassNameW(w, cls, 63);
    // The taskbar, the tray overflow and menus take the foreground for a moment without
    // being where the work is: they keep whatever profile and state were active.
    if (!lstrcmpW(cls, L"Shell_TrayWnd") || !lstrcmpW(cls, L"Shell_SecondaryTrayWnd") || !lstrcmpW(cls, L"NotifyIconOverflowWindow")
        || !lstrcmpW(cls, L"#32768") || !lstrcmpW(cls, L"TopLevelWindowForOverflowXamlIsland")) return;
    RefreshExcluded();
    ApplyProfileRules();
    if (!lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW")) return;
    std::wstring exe;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(g_lastAppMx);
        exe = g_fgExe;
        if (!exe.empty() && exe != g_lastAppExe) { g_lastAppExe = exe; changed = true; }
    }
    if (exe.empty()) return;
    if (changed && g_ev.frontApp) g_ev.frontApp(exe);
    SuggestConflict(exe, cls);
}

// ------------------------------------------------------------------ cursor roles
// Every standard system cursor role: theme filename, registry value, OCR id, and
// whether it's animated (.ani — can't be runtime-scaled without losing animation).
// Default filenames follow the Bibata/clickgen convention; install.inf overrides.
// `aero` is the file the stock Windows scheme uses for the role (nullptr: built in).
// Roles with ocr 0 (pen, pin, person) live only in the registry scheme: SetSystemCursor
// has no id for them, so the runtime scaling below leaves them at the scheme's size.
struct ThemeRole { const wchar_t* key; const wchar_t* file; const wchar_t* reg; DWORD ocr; bool anim; const wchar_t* aero; };
static const ThemeRole kThemeRoles[] = {
    { L"pointer",     L"Pointer.cur",     L"Arrow",       OCR_NORMAL,      false, L"aero_arrow.cur"   },
    { L"help",        L"Help.cur",        L"Help",        OCR_HELP,        false, L"aero_helpsel.cur" },
    { L"work",        L"Work.ani",        L"AppStarting", OCR_APPSTARTING, true,  L"aero_working.ani" },
    { L"busy",        L"Busy.ani",        L"Wait",        OCR_WAIT,        true,  L"aero_busy.ani"    },
    { L"cross",       L"Cross.cur",       L"Crosshair",   OCR_CROSS,       false, nullptr             },
    { L"text",        L"Text.cur",        L"IBeam",       OCR_IBEAM,       false, nullptr             },
    { L"unavailable", L"Unavailable.cur", L"No",          OCR_NO,          false, L"aero_unavail.cur" },
    { L"vert",        L"Vert.cur",        L"SizeNS",      OCR_SIZENS,      false, L"aero_ns.cur"      },
    { L"horz",        L"Horz.cur",        L"SizeWE",      OCR_SIZEWE,      false, L"aero_ew.cur"      },
    { L"dgn1",        L"Dgn1.cur",        L"SizeNWSE",    OCR_SIZENWSE,    false, L"aero_nwse.cur"    },
    { L"dgn2",        L"Dgn2.cur",        L"SizeNESW",    OCR_SIZENESW,    false, L"aero_nesw.cur"    },
    { L"move",        L"Move.cur",        L"SizeAll",     OCR_SIZEALL,     false, L"aero_move.cur"    },
    { L"alternate",   L"Alternate.cur",   L"UpArrow",     OCR_UP,          false, L"aero_up.cur"      },
    { L"link",        L"Link.cur",        L"Hand",        OCR_HAND,        false, L"aero_link.cur"    },
    { L"handwriting", L"Handwriting.cur", L"NWPen",       0,               false, L"aero_pen.cur"     },
    { L"pin",         L"Pin.cur",         L"Pin",         0,               false, L"aero_pin.cur"     },
    { L"person",      L"Person.cur",      L"Person",      0,               false, L"aero_person.cur"  },
};
static const int kNumRoles = (int)(sizeof(kThemeRoles) / sizeof(kThemeRoles[0]));
static bool scalable(const ThemeRole& r) { return r.ocr != 0 && !r.anim; }   // SetSystemCursor can resize it

// ------------------------------------------------------------------ shake to locate
static void RestoreCursors() {   // reload the originals from the active scheme
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_SENDCHANGE);
}

// Assemble a 32-bit alpha cursor from top-down straight-ARGB pixels + hotspot.
static HCURSOR CursorFromARGB(const BYTE* argb, int w, int h, int hotX, int hotY) {
    BITMAPINFO bo = {};
    bo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bo.bmiHeader.biWidth = w; bo.bmiHeader.biHeight = -h;
    bo.bmiHeader.biPlanes = 1; bo.bmiHeader.biBitCount = 32; bo.bmiHeader.biCompression = BI_RGB;
    void* dbits = nullptr;
    HDC md = CreateCompatibleDC(nullptr);
    HBITMAP color = CreateDIBSection(md, &bo, DIB_RGB_COLORS, &dbits, nullptr, 0);
    HCURSOR out = nullptr;
    if (color && dbits) {
        memcpy(dbits, argb, (size_t)w * h * 4);
        HBITMAP mask = CreateBitmap(w, h, 1, 1, nullptr);   // ignored: alpha carries transparency
        std::vector<BYTE> zero((size_t)(((w + 15) / 16) * 2) * h, 0);
        SetBitmapBits(mask, (DWORD)zero.size(), zero.data());
        ICONINFO ni = { FALSE, (DWORD)hotX, (DWORD)hotY, mask, color };
        out = (HCURSOR)CreateIconIndirect(&ni);
        DeleteObject(mask);
    }
    if (color) DeleteObject(color);
    DeleteDC(md);
    return out;
}

// A cursor's pixels as straight (non-premultiplied) BGRA, top-down, plus its hotspot.
struct CursorArt {
    std::vector<BYTE> px;
    int w = 0, h = 0;
    double hotX = 0, hotY = 0;
    bool ok() const { return w > 0 && h > 0 && px.size() == (size_t)w * h * 4; }
};

// Read a cursor's true straight alpha by rendering it over black and over white and taking
// the per-pixel difference, so BOTH alpha and mask cursors (incl. the default Windows arrow)
// come out with correct transparency — no black box.
static CursorArt ExtractCursorArt(HCURSOR src) {
    CursorArt art;
    if (!src) return art;
    ICONINFO ii = {};
    if (!GetIconInfo(src, &ii)) return art;
    BITMAP bm = {};
    int baseW = 32, baseH = 32;
    if (ii.hbmColor && GetObject(ii.hbmColor, sizeof(bm), &bm)) { baseW = bm.bmWidth; baseH = bm.bmHeight; }
    else if (ii.hbmMask && GetObject(ii.hbmMask, sizeof(bm), &bm)) { baseW = bm.bmWidth; baseH = bm.bmHeight / 2; }
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask)  DeleteObject(ii.hbmMask);
    art.hotX = ii.xHotspot; art.hotY = ii.yHotspot;

    auto renderOn = [&](COLORREF bg, std::vector<BYTE>& out) {
        HDC screen = GetDC(nullptr); HDC mem = CreateCompatibleDC(screen);
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = baseW; bi.bmiHeader.biHeight = -baseH;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HBITMAP old = (HBITMAP)SelectObject(mem, dib);
        RECT rc = { 0, 0, baseW, baseH }; HBRUSH br = CreateSolidBrush(bg);
        FillRect(mem, &rc, br); DeleteObject(br);
        DrawIconEx(mem, 0, 0, src, baseW, baseH, 0, nullptr, DI_NORMAL);
        SelectObject(mem, old);
        out.resize((size_t)baseW * baseH * 4);
        if (bits) memcpy(out.data(), bits, out.size());
        DeleteObject(dib); DeleteDC(mem); ReleaseDC(nullptr, screen);
    };
    std::vector<BYTE> onBlack, onWhite;
    renderOn(RGB(0, 0, 0), onBlack);
    renderOn(RGB(255, 255, 255), onWhite);

    art.px.resize((size_t)baseW * baseH * 4);
    for (size_t i = 0; i < art.px.size(); i += 4) {
        int d = (onWhite[i] - onBlack[i]) + (onWhite[i + 1] - onBlack[i + 1]) + (onWhite[i + 2] - onBlack[i + 2]);
        int a = 255 - d / 3; if (a < 0) a = 0; else if (a > 255) a = 255;
        for (int c = 0; c < 3; c++) {                    // un-premultiply the over-black color
            int v = a > 0 ? onBlack[i + c] * 255 / a : 0;
            art.px[i + c] = (BYTE)(v > 255 ? 255 : v);
        }
        art.px[i + 3] = (BYTE)a;
    }
    art.w = baseW; art.h = baseH;
    return art;
}

// `art` redrawn `targetPx` wide (src/core/pixscale.cpp: Lanczos when shrinking, Catmull-Rom
// plus an unsharp mask sized to the scale when enlarging, edges clamped so nothing dark
// bleeds in). The source is the largest frame a theme ships (256 px for smooly's own
// themes), so this almost always shrinks; when it has to enlarge, edges stay crisp
// instead of smearing over `scale` pixels as GDI+'s bicubic does.
static CursorArt ScaleArt(const CursorArt& art, int targetPx) {
    CursorArt out;
    if (!art.ok() || targetPx < 1) return out;
    double scale = (double)targetPx / art.w;
    int w = targetPx, h = std::max(1, (int)(art.h * scale + 0.5));
    if (w == art.w && h == art.h) return art;
    out.px = smooly::pix::resample(art.px.data(), art.w, art.h, w, h, false);
    if (out.px.empty()) return CursorArt();
    out.w = w; out.h = h;
    out.hotX = art.hotX * scale; out.hotY = art.hotY * scale;
    return out;
}

static HCURSOR CursorFromScaled(const CursorArt& a) {
    if (!a.ok()) return nullptr;
    int hx = std::clamp((int)std::lround(a.hotX), 0, a.w - 1), hy = std::clamp((int)std::lround(a.hotY), 0, a.h - 1);
    return CursorFromARGB(a.px.data(), a.w, a.h, hx, hy);
}
static HCURSOR CursorFromArt(const CursorArt& art, int targetPx) { return CursorFromScaled(ScaleArt(art, targetPx)); }

// Motion blur for the shaken pointer: fading copies of it trail behind along (ox, oy),
// the offset of the oldest copy, under the pointer itself. The canvas grows to hold the
// trail and the hotspot moves with the art, so the tip stays exactly where it was.
static HCURSOR CursorWithTrail(const CursorArt& a, double ox, double oy) {
    if (!a.ok()) return nullptr;
    const int kCopies = 7;
    int padL = ox < 0 ? (int)std::ceil(-ox) : 0, padR = ox > 0 ? (int)std::ceil(ox) : 0;
    int padT = oy < 0 ? (int)std::ceil(-oy) : 0, padB = oy > 0 ? (int)std::ceil(oy) : 0;
    int W = a.w + padL + padR, H = a.h + padT + padB;
    std::vector<float> acc((size_t)W * H * 4, 0.0f);   // premultiplied BGRA
    auto over = [&](double dx, double dy, float alpha) {
        int ix = (int)std::lround(padL + dx), iy = (int)std::lround(padT + dy);
        for (int y = 0; y < a.h; y++) {
            int ty = iy + y; if (ty < 0 || ty >= H) continue;
            const BYTE* s = a.px.data() + (size_t)y * a.w * 4;
            float* d = acc.data() + ((size_t)ty * W + ix) * 4;
            for (int x = 0; x < a.w; x++, s += 4, d += 4) {
                int tx = ix + x; if (tx < 0 || tx >= W) continue;
                float sa = s[3] / 255.0f * alpha;
                if (sa <= 0.0f) continue;
                float k = 1.0f - sa;
                d[0] = s[0] / 255.0f * sa + d[0] * k;
                d[1] = s[1] / 255.0f * sa + d[1] * k;
                d[2] = s[2] / 255.0f * sa + d[2] * k;
                d[3] = sa + d[3] * k;
            }
        }
    };
    for (int k = kCopies - 1; k >= 1; k--) {             // oldest (faintest) first
        double t = (double)k / (kCopies - 1);
        over(ox * t, oy * t, (float)(0.38 * std::pow(1.0 - t * 0.92, 1.6)));
    }
    over(0, 0, 1.0f);                                      // the pointer itself, solid
    std::vector<BYTE> out((size_t)W * H * 4);
    for (size_t i = 0; i < out.size(); i += 4) {           // back to straight alpha
        float al = acc[i + 3];
        for (int c = 0; c < 3; c++) out[i + c] = (BYTE)std::clamp(al > 0 ? acc[i + c] / al * 255.0f + 0.5f : 0.0f, 0.0f, 255.0f);
        out[i + 3] = (BYTE)std::clamp(al * 255.0f + 0.5f, 0.0f, 255.0f);
    }
    int hx = std::clamp((int)a.hotX + padL, 0, W - 1), hy = std::clamp((int)a.hotY + padT, 0, H - 1);
    return CursorFromARGB(out.data(), W, H, hx, hy);
}

static int cursorWidth(HCURSOR c) {
    ICONINFO ii = {}; if (!c || !GetIconInfo(c, &ii)) return 0;
    BITMAP bm = {}; int wd = 0;
    HBITMAP b = ii.hbmColor ? ii.hbmColor : ii.hbmMask;
    if (b && GetObject(b, sizeof(bm), &bm)) wd = bm.bmWidth;
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask)  DeleteObject(ii.hbmMask);
    return wd;
}

static bool fileExists(const std::wstring& p);

// The largest frame stored in a .cur file (0 when it isn't one). A .cur directory entry
// gives each frame's width in one byte, 0 meaning 256.
static int largestCurFrame(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 0;
    BYTE buf[6 + 16 * 32] = {}; DWORD got = 0;
    ReadFile(f, buf, sizeof(buf), &got, nullptr);
    CloseHandle(f);
    if (got < 6 || buf[0] || buf[1] || buf[2] != 2 || buf[3]) return 0;   // reserved 0, type 2 = cursor
    int n = buf[4] | (buf[5] << 8), best = 0;
    for (int i = 0; i < n && 6 + 16 * (i + 1) <= (int)got; i++) {
        int w = buf[6 + 16 * i]; if (w == 0) w = 256;
        if (w > best) best = w;
    }
    return best;
}

// The file the active scheme uses for a role: the registry value Windows itself loads, or
// for the stock scheme (empty value) the aero file it falls back to.
static std::wstring schemeFile(const ThemeRole& r) {
    wchar_t raw[MAX_PATH * 2] = {}; DWORD cb = sizeof(raw) - sizeof(wchar_t);
    std::wstring path;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", r.reg, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                     nullptr, raw, &cb) == ERROR_SUCCESS && raw[0]) {
        wchar_t ex[MAX_PATH * 2] = {};
        path = ExpandEnvironmentStringsW(raw, ex, MAX_PATH * 2) ? ex : raw;
    } else if (r.aero) {
        wchar_t win[MAX_PATH] = {};
        if (GetWindowsDirectoryW(win, MAX_PATH)) path = std::wstring(win) + L"\\Cursors\\" + r.aero;
    }
    return (!path.empty() && fileExists(path)) ? path : std::wstring();
}

// The sharpest art for a role: the biggest frame of the scheme's .cur file, so growing the
// cursor (shake to locate, a size above the scheme's) shrinks a large image instead of
// enlarging the small one on screen. Falls back to the cursor on screen.
static std::wstring sharpestSibling(const std::wstring& path, const ThemeRole& r, int* big);
static CursorArt RoleArt(const ThemeRole& r, int shownPx) {
    std::wstring path = schemeFile(r);
    int big = 0;
    if (!path.empty()) path = sharpestSibling(path, r, &big);
    if (big > shownPx) {
        HCURSOR hi = (HCURSOR)LoadImageW(nullptr, path.c_str(), IMAGE_CURSOR, big, big, LR_LOADFROMFILE);
        CursorArt art = ExtractCursorArt(hi);
        if (hi) DestroyCursor(hi);
        if (art.ok()) return art;
    }
    return ExtractCursorArt(LoadCursorW(nullptr, MAKEINTRESOURCEW(r.ocr)));
}

// Shake-to-locate draws every frame from these: each role's sharpest art and the width it
// had on screen before the zoom (no compounding, and no per-frame file reads or alpha
// recovery). The arrow is captured when the zoom starts; the other roles one per frame
// after it (g_shakeNext), so no single frame pays for all of them.
static CursorArt g_shakeArt[kNumRoles];
static int       g_shakeShown[kNumRoles] = {};
static int       g_shakeNext = 1;
static CursorArt g_shakeScaled;        // the arrow at g_shakeScaledPx, reused while only the trail changes
static int       g_shakeScaledPx = 0;
static void CaptureShakeRole(int i) {
    if (!scalable(kThemeRoles[i])) return;
    g_shakeShown[i] = cursorWidth(LoadCursorW(nullptr, MAKEINTRESOURCEW(kThemeRoles[i].ocr)));
    if (g_shakeShown[i] <= 0) g_shakeShown[i] = GetSystemMetrics(SM_CXCURSOR);
    g_shakeArt[i] = RoleArt(kThemeRoles[i], (int)(g_shakeShown[i] * g_cfg.shakeZoom / 100.0));
}
static void CaptureShakeBase() { CaptureShakeRole(0); g_shakeNext = 1; }
static void FreeShakeBase() {
    for (int i = 0; i < kNumRoles; i++) { g_shakeArt[i] = CursorArt(); g_shakeShown[i] = 0; }
    g_shakeNext = 1;
    g_shakeScaled = CursorArt(); g_shakeScaledPx = 0;
}

// Called on every raw mouse move (hook thread only -> plain statics are safe).
static void DetectShake(const MSLLHOOKSTRUCT* ms) {
    static POINT sLast = { LONG_MIN, 0 };
    static smooly::ShakeDetector sDet;
    if (!g_cfg.shake) { sLast.x = LONG_MIN; return; }
    const POINT p = ms->pt;
    const LONGLONG now = nowTicks();
    const double nowMs = ticksToMs(now);
    // A game that hid the pointer or locked it to its window turns fast aiming into
    // reversals: no shake there (it would rebuild cursors mid-game). Checked every 50 ms.
    // Thresholds are in 96-DPI pixels, so a shake takes the same hand travel at any
    // scaling. The monitor's DPI is re-read with the gate.
    static double gateAt = -1.0, unit = 1.0; static bool captured = false;
    if (gateAt < 0.0 || nowMs - gateAt >= 50.0 || nowMs < gateAt) {
        gateAt = nowMs;
        unit = 96.0 / monitorDpi(p);
        CURSORINFO ci = { sizeof(ci) };
        RECT clip, scr = { GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0 };
        scr.right = scr.left + GetSystemMetrics(SM_CXVIRTUALSCREEN); scr.bottom = scr.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
        captured = (GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING))
                || (GetClipCursor(&clip) && (clip.right - clip.left < scr.right - scr.left - 2 || clip.bottom - clip.top < scr.bottom - scr.top - 2));
    }
    if (captured || sLast.x == LONG_MIN) { sLast = p; sDet = smooly::ShakeDetector{}; return; }
    const LONG dx = p.x - sLast.x, dy = p.y - sLast.y;
    sLast = p;
    if (sDet.feed(dx * unit, dy * unit, nowMs, g_cfg.shakeSens)) {
        // Unpark the pointer-effects thread to run the zoom. While the zoom is already
        // held it is running frames and reads g_bigUntil itself: no wake per reversal.
        if (g_bigUntil.exchange(now + (LONGLONG)kShakeHoldMs * g_qpcFreq / 1000) <= now) wakeFx();
    }
}

// ------------------------------------------------------------------ cursor themes
static std::wstring exeDir() {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s(p); size_t i = s.find_last_of(L"\\/");
    return (i == std::wstring::npos) ? std::wstring(L".") : s.substr(0, i);
}
static bool fileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static bool dirExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
// Where themes live: bundled first, then the ones the app drew from vectors or downloaded
// (cursorCacheDir: smooly ships the vectors, not the 100 MB of .cur / .ani drawn from them),
// then the user's own packs.
static std::vector<std::wstring> themeBases() {
    std::vector<std::wstring> v;
    v.push_back(exeDir() + L"\\cursors");
    v.push_back(cursorCacheDir());
    wchar_t ad[MAX_PATH];
    if (GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH))
        v.push_back(std::wstring(ad) + L"\\smooly\\cursors");
    return v;
}
static bool hasCursorFiles(const std::wstring& dir) {
    if (fileExists(dir + L"\\install.inf") || fileExists(dir + L"\\Pointer.cur")) return true;
    WIN32_FIND_DATAW fd;                                       // any pack of .cur files
    HANDLE h = FindFirstFileW((dir + L"\\*.cur").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return true;
}
static bool looksLikeTheme(const std::wstring& dir) {   // flat pack OR one with size subfolders
    if (hasCursorFiles(dir)) return true;
    for (auto sz : kSizeNames) if (hasCursorFiles(dir + L"\\" + sz)) return true;
    return false;
}
// The folder that actually holds the .cur/.ani files for a given size preference.
static std::wstring themeContentDir(const std::wstring& themeDir, int sizeIdx) {
    if (sizeIdx >= 0 && sizeIdx < 4) {
        std::wstring d = themeDir + L"\\" + kSizeNames[sizeIdx];
        if (hasCursorFiles(d)) return d;
    }
    for (auto sz : kSizeNames) {                    // fall back to any available size
        std::wstring d = themeDir + L"\\" + sz;
        if (hasCursorFiles(d)) return d;
    }
    return themeDir;                                // flat (BYO) pack
}
static std::wstring findThemeDir(const std::wstring& name) {
    for (auto& base : themeBases()) {
        std::wstring d = base + L"\\" + name;
        if (dirExists(d) && looksLikeTheme(d)) return d;
    }
    return L"";
}
static std::vector<std::wstring> scanThemes() {
    std::vector<std::wstring> out;
    for (auto& base : themeBases()) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((base + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L".." || !looksLikeTheme(base + L"\\" + n)) continue;
            if (n.size() > 9 && n.compare(n.size() - 9, 9, L".building") == 0) continue;   // the app is still writing it
            bool dup = false;
            for (auto& e : out) if (e == n) { dup = true; break; }
            if (!dup) out.push_back(n);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return out;
}
static std::wstring lowerW(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }

// The text of an install.inf, UTF-16 or ANSI.
static std::wstring readInf(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    std::string b; char buf[4096]; DWORD got = 0;
    while (ReadFile(f, buf, sizeof(buf), &got, nullptr) && got && b.size() < (1u << 20)) b.append(buf, got);
    CloseHandle(f);
    if (b.size() >= 2 && (unsigned char)b[0] == 0xFF && (unsigned char)b[1] == 0xFE)
        return std::wstring(reinterpret_cast<const wchar_t*>(b.data() + 2), (b.size() - 2) / 2);
    int n = MultiByteToWideChar(CP_ACP, 0, b.data(), (int)b.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, b.data(), (int)b.size(), w.data(), n);
    return w;
}
static std::wstring trimInf(std::wstring f) {
    while (!f.empty() && (f.front() == L' ' || f.front() == L'"' || f.front() == L'\t')) f.erase(f.begin());
    while (!f.empty() && (f.back() == L' ' || f.back() == L'"' || f.back() == L'\r' || f.back() == L'\t')) f.pop_back();
    return f;
}

// File-name words that say which role a cursor is, for packs (like most found online)
// whose install.inf names the files its own way.
static const wchar_t* const kRoleWords[][2] = {
    { L"pointer", L"pointer" }, { L"normal", L"pointer" }, { L"arrow", L"pointer" }, { L"help", L"help" },
    { L"work", L"work" }, { L"working", L"work" }, { L"appstarting", L"work" }, { L"busy", L"busy" },
    { L"wait", L"busy" }, { L"precision", L"cross" }, { L"cross", L"cross" }, { L"text", L"text" },
    { L"beam", L"text" }, { L"handwriting", L"handwriting" }, { L"pen", L"handwriting" },
    { L"unavailable", L"unavailable" }, { L"vertical", L"vert" }, { L"vert", L"vert" },
    { L"horizontal", L"horz" }, { L"horz", L"horz" }, { L"diagonal resize 1", L"dgn1" }, { L"dgn1", L"dgn1" },
    { L"diagonal resize 2", L"dgn2" }, { L"dgn2", L"dgn2" }, { L"move", L"move" },
    { L"alternate", L"alternate" }, { L"link", L"link" }, { L"hand", L"link" }, { L"pin", L"pin" },
    { L"person", L"person" },
};

// The file a pack folder uses for a role: install.inf's [Strings] entry (the clickgen
// convention), then its registry lines, then the default name, then a file-name guess.
static std::wstring resolveFile(const std::wstring& dir, const ThemeRole& r) {
    std::wstring inf = dir + L"\\install.inf";
    if (fileExists(inf)) {
        wchar_t buf[MAX_PATH];
        GetPrivateProfileStringW(L"Strings", r.key, L"", buf, MAX_PATH, inf.c_str());
        std::wstring f = trimInf(buf);
        if (!f.empty() && fileExists(dir + L"\\" + f)) return f;
        // HKCU,"Control Panel\Cursors",Arrow,0x00020000,"%10%\%CUR_DIR%\%pointer%"
        std::wstring text = readInf(inf), want = lowerW(r.reg);
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find(L'\n', start);
            if (end == std::wstring::npos) end = text.size();
            std::wstring line = text.substr(start, end - start);
            start = end + 1;
            if (lowerW(line).find(L"control panel\\cursors\"") == std::wstring::npos) continue;
            std::vector<std::wstring> fld; size_t a = 0, c;
            while ((c = line.find(L',', a)) != std::wstring::npos) { fld.push_back(line.substr(a, c - a)); a = c + 1; }
            fld.push_back(line.substr(a));
            if (fld.size() < 5 || lowerW(trimInf(fld[2])) != want) continue;
            std::wstring v = trimInf(fld[4]);
            size_t sl = v.find_last_of(L'\\');
            std::wstring last = sl == std::wstring::npos ? v : v.substr(sl + 1);
            if (last.size() > 2 && last.front() == L'%' && last.back() == L'%') {
                GetPrivateProfileStringW(L"Strings", last.substr(1, last.size() - 2).c_str(), L"", buf, MAX_PATH, inf.c_str());
                last = trimInf(buf);
            }
            if (!last.empty() && fileExists(dir + L"\\" + last)) return last;
        }
    }
    if (fileExists(dir + L"\\" + r.file)) return r.file;
    for (auto& w : kRoleWords) {
        if (wcscmp(w[1], r.key) != 0) continue;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"\\*.*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) break;
        std::wstring hit;
        do {
            std::wstring n = fd.cFileName, ln = lowerW(n);
            size_t dot = ln.find_last_of(L'.');
            if (dot == std::wstring::npos) continue;
            std::wstring ext = ln.substr(dot), base = ln.substr(0, dot);
            if (ext != L".cur" && ext != L".ani") continue;
            if (base == w[0] || (wcslen(w[0]) > 4 && base.find(w[0]) != std::wstring::npos)) { hit = n; break; }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (!hit.empty()) return hit;
    }
    return r.file;
}

// Packs often ship each size as its own folder of single-size files (Normal\, Large\,
// Extra Large\ ...), and the scheme points at one of them. Growing the pointer should
// draw from the biggest art the pack has, not enlarge the one in use: this returns the
// same role's file with the largest frame among the folders next to `path`'s own, and
// that frame's width in *big. Only folders whose name reads as a size are searched, so a
// flat folder like C:\Windows\Cursors never makes us scan its parent. Cached per path.
static bool sizeFolderName(std::wstring n) {
    n = lowerW(n);
    static const wchar_t* const kWords[] = { L"small", L"normal", L"regular", L"medium", L"default", L"large",
                                             L"big", L"huge", L"xl", L"xxl", L"hd", L"hidpi", L"retina" };
    for (auto w : kWords) if (n.find(w) != std::wstring::npos) return true;
    for (wchar_t c : n) if (c >= L'0' && c <= L'9') return true;   // 32px, 64x64, 2x, 150%
    return false;
}
static std::wstring sharpestSibling(const std::wstring& path, const ThemeRole& r, int* big) {
    static std::mutex mx;
    static std::vector<std::pair<std::wstring, std::pair<std::wstring, int>>> cache;
    {
        std::lock_guard<std::mutex> lk(mx);
        for (auto& e : cache) if (e.first == path) { *big = e.second.second; return e.second.first; }
    }
    std::wstring best = path;
    int bestPx = largestCurFrame(path);
    size_t s1 = path.find_last_of(L"\\/");
    size_t s0 = s1 == std::wstring::npos || s1 == 0 ? std::wstring::npos : path.find_last_of(L"\\/", s1 - 1);
    if (bestPx > 0 && s0 != std::wstring::npos && sizeFolderName(path.substr(s0 + 1, s1 - s0 - 1))) {
        const std::wstring parent = path.substr(0, s0), file = path.substr(s1 + 1);
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((parent + L"\\*").c_str(), &fd);
        int seen = 0;
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
                if (++seen > 16) break;
                const std::wstring dir = parent + L"\\" + fd.cFileName;
                if (!sizeFolderName(fd.cFileName) || !hasCursorFiles(dir)) continue;
                std::wstring cand = dir + L"\\" + file;
                if (!fileExists(cand)) cand = dir + L"\\" + resolveFile(dir, r);
                const int px = fileExists(cand) ? largestCurFrame(cand) : 0;
                if (px > bestPx) { bestPx = px; best = cand; }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    std::lock_guard<std::mutex> lk(mx);
    if (cache.size() > 64) cache.clear();
    cache.push_back({ path, { best, bestPx } });
    *big = bestPx;
    return best;
}

// The theme and pointer size (percent) the app last set. g_cfg.theme is a string the app's
// thread writes, so the anim and control threads copy it under g_mutex (callers must not
// hold it).
static void themeSnap(std::wstring& theme, int& scalePct) {
    std::lock_guard<std::mutex> lock(g_mutex);
    theme = g_cfg.theme;
    scalePct = std::clamp(g_cfg.cursorScale, kCursorScaleMin, kCursorScaleMax);
}

// The size folder whose art is nearest the pointer size, for the animated roles (an .ani
// can't be resized at run time without losing its animation).
static int animFolderFor(int scalePct) {
    int best = 1;
    for (int i = 1; i < 4; i++)
        if (std::fabs(kSizeFolderMul[i] * 100 - scalePct) < std::fabs(kSizeFolderMul[best] * 100 - scalePct)) best = i;
    return best;
}

// Runtime-scale the scheme's (Regular) cursors to the pointer size. Each one is drawn from
// the biggest frame of the scheme's file, so any size stays sharp. The results are kept
// (keyed on file and size) because this runs again after every shake zoom and grab, and
// redrawing from 256 px art costs a few ms per role; reapplying a kept one costs a copy.
struct ResidualCursor { std::wstring path; int target = 0; HCURSOR master = nullptr; };
static ResidualCursor g_residual[kNumRoles];
static std::mutex     g_residualMx;   // control thread (theme change) and anim thread (reassert)
// SetSystemCursor takes ownership of the cursor only when it succeeds (it fails while the
// session is disconnected or locked): a refused one is freed here, not leaked every frame.
static void SetSystemCursorOwned(HCURSOR c, DWORD ocr) {
    if (!SetSystemCursor(c, ocr)) DestroyCursor(c);
}
static void ApplyResidualScale() {
    g_themeGen.fetch_add(1);
    std::wstring theme; int pct = 100; themeSnap(theme, pct);
    if (pct == 100) return;
    std::lock_guard<std::mutex> lk(g_residualMx);
    for (int i = 0; i < kNumRoles; i++) {
        const ThemeRole& role = kThemeRoles[i];
        if (!scalable(role)) continue;
        int shown = cursorWidth(LoadCursorW(nullptr, MAKEINTRESOURCEW(role.ocr)));   // as the scheme loaded it
        if (shown <= 0) continue;
        int target = (int)(shown * pct / 100.0 + 0.5);
        std::wstring path = schemeFile(role);
        ResidualCursor& rc = g_residual[i];
        if (!rc.master || rc.target != target || rc.path != path) {
            if (rc.master) DestroyCursor(rc.master);
            rc.master = CursorFromArt(RoleArt(role, target), target);
            rc.target = target; rc.path = path;
        }
        if (rc.master)
            if (HCURSOR c = CopyCursor(rc.master)) SetSystemCursorOwned(c, role.ocr);   // SetSystemCursor takes the copy
    }
}
// Reload the active theme from the registry, then reapply the size scaling.
static void ReassertCursors() {
    // No SPIF_SENDCHANGE: the scheme itself didn't change, so there is nothing to tell
    // every window on the desktop about (that broadcast stalls whatever is scrolling).
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    ApplyResidualScale();
}

// Apply a theme by writing the standard cursor-scheme registry values, broadcasting
// SPI_SETCURSORS, then applying the size scaling. Persists across reboots and
// composes with shake-to-locate (which captures the displayed cursors as its base).
static bool ApplyCursorTheme(const std::wstring& name) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS)
        return false;
    auto setStr = [&](const wchar_t* val, const std::wstring& data) {
        RegSetValueExW(k, val, 0, REG_SZ, (const BYTE*)data.c_str(),
                       (DWORD)((data.size() + 1) * sizeof(wchar_t)));
    };
    bool ok = true;
    if (name.empty() || name == L"Windows Default") {      // revert to the stock scheme's own files
        setStr(nullptr, L"");
        wchar_t win[MAX_PATH] = {}; GetWindowsDirectoryW(win, MAX_PATH);
        for (auto& r : kThemeRoles) {
            std::wstring f = r.aero ? std::wstring(win) + L"\\Cursors\\" + r.aero : std::wstring();
            setStr(r.reg, (!f.empty() && fileExists(f)) ? f : std::wstring());
        }
    } else {
        std::wstring dir = findThemeDir(name);
        if (dir.empty()) { ok = false; }
        else {
            std::wstring t; int pct = 100; themeSnap(t, pct);
            // Still cursors come from Regular and are drawn to size at run time; animated
            // ones from the folder nearest the size.
            std::wstring still = themeContentDir(dir, 1), anim = themeContentDir(dir, animFolderFor(pct));
            setStr(nullptr, name);
            for (auto& r : kThemeRoles) {
                const std::wstring& content = r.anim ? anim : still;
                std::wstring path = content + L"\\" + resolveFile(content, r);
                setStr(r.reg, fileExists(path) ? path : std::wstring());
            }
        }
    }
    RegCloseKey(k);
    if (ok) {
        g_themeGen.fetch_add(1);
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
        ApplyResidualScale();   // apply the chosen size (e.g. Small) on top of the base scheme
    }
    return ok;
}

// g_maps is written by the GUI thread and read by the hook thread: hold g_mutex
// for hook-side reads and GUI-side writes (GUI-side reads need no lock).
static BtnMap* mapAt(int idx) { return (idx >= 0 && idx < (int)g_maps.size()) ? &g_maps[idx] : nullptr; }
// The map a press belongs to: the most specific one whose modifiers and chord partner
// match what is held right now (Ctrl + Back beats Back). -1 = none, stay native.
static int pickMap(int btn, int mods, int with) {
    if (!g_cfg.buttonsOn) return -1;               // Buttons off: every button is stock
    int best = -1, bestScore = -1;
    for (int i = 0; i < (int)g_maps.size(); i++) {
        const BtnMap& m = g_maps[i];
        if (m.button != btn) continue;
        if (m.with && m.with != with) continue;
        if (m.mods && m.mods != mods) continue;
        if (btn == 1 && !m.mods && !m.with) continue;
        int sc = (m.with ? 2 : 0) + (m.mods ? 1 : 0);
        if (sc > bestScore) { best = i; bestScore = sc; }
    }
    return best;
}
// The action that reproduces a button's native click. ACT_NATIVE_LEFT/RIGHT are
// internal-only codes (not in the UI list) for a real left/right click, used when a
// remapped primary button's Click is left at "Default".
static int nativeClick(int button) {
    switch (button) { case 1: return ACT_NATIVE_LEFT; case 2: return ACT_NATIVE_RIGHT; case 3: return 1; case 4: return 4; case 5: return 5; }
    return 6;   // tilt and Logitech buttons have no native click to give back: None
}
static void fireAct(int action, int combo, const std::wstring& text);
static void MouseBtnUp(int a);   // release a mouse button held by a Hold gesture (defined with the emitters)

static void wakeAnim() { if (g_wake) SetEvent(g_wake); }

// Add scroll distance to an axis and re-plan its curve (physics.h). Caller holds g_mutex.
// rOverride > 0 is drag-pan: a short cruise and a heavy drag so content tracks the hand.
// `curve` lets a caller pick its own feel (Precise scrolling uses the snappiest one).
static void queueScroll(ScrollAxis& ax, double dist, double cap, double rOverride = 0.0, const Curve* curve = nullptr) {
    Curve c = rOverride > 0.0 ? Curve{ rOverride, kDragPanA, kDragPanB, kDragPanVs }
            : curve ? *curve : curveFor(g_cfg.smoothness, g_cfg.glide / 100.0);
    planScroll(ax, dist, cap, c);
    wakeAnim();
}

// Release momentum: a fast flick travels far, a slow one barely moves.
static void launchInertia(ScrollAxis& ax, double vel /*units/ms*/, double cap) {
    if (planInertia(ax, vel, cap, kInertiaMinVel)) wakeAnim();
}

// Everything the hook needs to know about the window under the cursor, resolved once
// per top-level window. Hook thread only.
//   prot:  elevated / protected process: injected wheel events can't reach it (UIPI),
//          so swallowing its notches would kill scrolling (Task Manager, regedit,
//          admin terminals). Pass raw input through instead.
//   own:   smooly's own settings window.
//   popup: a combo-box drop-down or a menu. Both move one item per wheel MESSAGE, not
//          per 120 units, so a smoothed notch (a dozen small messages) jumped ~30 rows.
//   shell: the taskbar (primary or secondary): clicks there always stay native.
//   desk:  the desktop (Progman / WorkerW): never dragged as a window.
//   excl:  exclusion bits for the app (1 scrolling, 2 buttons).
struct RootInfo { HWND root = nullptr; DWORD pid = 0; bool prot = false, own = false, popup = false, shell = false, desk = false; int excl = 0; };

// The expensive part: one class name, one OpenProcess (it answers both "protected?"
// and "which exe?") and the Apps-list match.
static RootInfo describeRoot(HWND root) {
    RootInfo ri; ri.root = root;
    GetWindowThreadProcessId(root, &ri.pid);
    ri.own = ri.pid == GetCurrentProcessId();
    wchar_t cls[128] = {}; GetClassNameW(root, cls, 127);
    ri.popup = !lstrcmpW(cls, L"ComboLBox") || !lstrcmpW(cls, L"#32768");
    ri.shell = !lstrcmpW(cls, L"Shell_TrayWnd") || !lstrcmpW(cls, L"Shell_SecondaryTrayWnd");
    ri.desk  = !lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW");
    if (ri.pid && !ri.own) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, ri.pid);
        if (!h) ri.prot = (GetLastError() == ERROR_ACCESS_DENIED);
        if (!ri.prot) ri.excl = exclFlagsFor(appIdFrom(root, h, cls));
        if (h) CloseHandle(h);
    }
    return ri;
}

static RootInfo rootUnder(POINT pt) {
    // WindowFromPoint is a desktop-wide hit test and by far the most expensive thing
    // on this hook's hot path — and a low-level hook that overruns LowLevelHooksTimeout
    // gets silently dropped by Windows (the "scrolling randomly went native" failure
    // the HookThread watchdog exists to paper over). Scrolling happens with a
    // near-stationary cursor, so a point within a couple of pixels of the last lookup
    // reuses its answer; the short expiry keeps us honest if the window under a parked
    // cursor changes (a dialog opening, say).
    static smooly::PointMemo memo;
    static RootInfo memoInfo;
    // What each recently seen top-level window turned out to be. Moving between a few
    // windows (editor, browser, terminal) no longer repeats the class name, OpenProcess
    // and Apps-list match on every switch.
    static smooly::SmallCache<HWND, RootInfo, 16> known;
    static int knownGen = -1;
    const double nowMs = ticksToMs(nowTicks());
    const int gen = g_exclGen.load();
    if (gen != knownGen) { known.clear(); memo.reset(); knownGen = gen; }   // the Apps list changed
    if (memo.hit(pt.x, pt.y, nowMs, 2, 200.0)) return memoInfo;
    HWND w = WindowFromPoint(pt);
    HWND root = w ? GetAncestor(w, GA_ROOT) : nullptr;
    RootInfo ri;
    if (root) {
        RootInfo* c = known.find(root);
        // A destroyed window answers pid 0, and a recycled handle almost always belongs
        // to another process: either way the entry is stale.
        DWORD pid = 0;
        if (c) GetWindowThreadProcessId(root, &pid);
        if (c && pid && pid == c->pid) ri = *c;
        else {
            ri = describeRoot(root);
            if (ri.pid) known.put(root, ri); else known.erase(root);
        }
    }
    memo.set(pt.x, pt.y, nowMs);
    memoInfo = ri;
    return ri;
}

// Map a button message to our button code: 1 left · 2 right · 3 middle · 4 back · 5 fwd.
static int btnFromMsg(WPARAM w, const MSLLHOOKSTRUCT* ms) {
    switch (w) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: return 1;
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: return 2;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: return 3;
    case WM_XBUTTONDOWN: case WM_XBUTTONUP: return HIWORD(ms->mouseData) == XBUTTON1 ? 4 : 5;
    }
    return 0;
}
// Safety net for remapping the PRIMARY (left/right) buttons: a click over smooly's own
// window or the shell (taskbar/tray) is never swallowed, so you can always reach the UI
// (or the tray) to undo a mapping — plus the Ctrl+Alt+S hotkey always opens settings.
static bool clickPassNative(const RootInfo& ri) { return ri.own || ri.shell; }

static void EmitWheel(bool horiz, int amount);   // defined with the other emitters
static std::atomic<int> g_displayGen{0};          // bumped on WM_DISPLAYCHANGE (refresh-rate cache)

// The VK a "Hold Ctrl/Shift/Alt/Win" action keeps down.
static int modVk(int a) {
    switch (a) { case 10: return VK_CONTROL; case 11: return VK_SHIFT; case 12: return VK_MENU; case 13: return VK_LWIN; }
    return 0;
}
// Queue discrete steps (volume / tab / desktop) for the anim thread.
static void queueSteps(std::atomic<int>& q, int n) { if (n) { q.fetch_add(n); wakeAnim(); } }

// Nothing below may call SendInput from inside MouseProc: an injected event has to pass
// through this same hook, which is still busy with the current one, so Windows waits out
// LowLevelHooksTimeout (a 300 ms freeze per event) and, after a few, drops the hook.
// Every synthetic event is queued for the animation thread instead.
static BtnMap            g_pMapSnap;               // value snapshot of the active press's BtnMap (hook only)
static bool              g_pHasMap = false;        // hook only
static uint64_t          g_pGen = 0;               // settings generation when the active press began (hook only)
static std::atomic<uint64_t> g_settingsGen{0};     // bumped on settings/profile changes
static std::atomic<int>  g_pHoldMs{220};           // hold delay of the active press
static std::atomic<bool> g_pHoldRep{false};        // the active press repeats its Hold action
static std::atomic<int>  g_rawV{0}, g_rawH{0};     // notches to re-send unsmoothed (Reverse with smoothing off)
static std::atomic<int>  g_btnRelease{0};          // mouse button a Hold gesture held down, to let go of
static std::atomic<int>  g_brightQ{0};             // Click + Scroll brightness steps (+ brighter)
static std::atomic<int>  g_undoSteps{0};           // Click + Scroll undo (+) / redo (-)
static std::mutex        g_appSwMx;                // guards g_appSwEvs independently of g_mutex
static std::deque<int>   g_appSwEvs;               // Click + Scroll app switcher FIFO: +1 Tab, -1 Shift+Tab, 0 Alt-up (g_appSwMx)
static std::atomic<bool> g_appSwHasEvs{false};
static std::atomic<int>  g_appSwBtn{0};            // initiating button of the active Switch apps session
static bool              g_appSwAlt = false;       // anim: Alt is held for the switcher
static std::atomic<bool> g_customReady{false};
static WheelActions g_customWheel;   // g_mutex
static std::atomic<bool> g_maskKey{false};         // tap a no-op key so a released Alt doesn't open the menu bar
static std::atomic<int>  g_ovlX{0}, g_ovlY{0};     // overlay anchor, screen px
static std::atomic<ULONGLONG> g_hookBeat{0};       // GetTickCount64 of the last event the hook saw
static LONG     g_pressX = 0, g_pressY = 0;        // where the active press went down (hook only)
static LONGLONG g_gestLastT = 0;                   // last move of a Gesture drag (hook only)
static bool     g_gestArmed = true;                // a flick may fire (re-armed by a pause)
static LONG     g_trailX = 0, g_trailY = 0;        // Gesture drag: virtual pointer travel since the press
static std::mutex          g_trailMx;
static std::vector<POINT>  g_trailPts;             // gesture trail (screen px), drawn by the GUI thread
static std::atomic<bool>   g_trailDirty{false};
struct WinDrag { HWND w = nullptr; RECT r = {}; POINT p = {}; int mode = 0; };   // mode 1 move · 2 resize
static WinDrag g_wd;                               // hook only
static bool    g_wdAlt = false;                    // the window drag is an Alt + left drag
static const double kGestRearmMs = 140.0;          // a pause this long between moves arms the next flick
static int      g_virtBtn = 0;                     // hook: a Logitech button (8 / 9) being run through MouseProc
static ShapeRecorder g_shapeRec;                   // Shapes drag: compacted path drawn since the press (hook only)
static std::atomic<bool> g_curveReset{false};      // reset RateSpeed state when curve is disabled or reset
static std::atomic<int>  g_rotQ{0};                // Rotate: hundredths of a degree still to turn (+ clockwise)
static std::atomic<LONG> g_rotCX{0}, g_rotCY{0};   // ...around this point
static std::atomic<bool> g_glideWhole{false};      // the running wheel glide goes out in whole notches
static double   g_moveSinceNotch = 0.0;            // hook: pointer travel since the last wheel message
// Custom pointer curve. The hook works out where the pointer should be and a helper
// thread puts it there: moving the cursor from inside the hook could stall it. Targets
// carry a sequence number (cursorreq.h) so the hook can tell a target still in flight
// from one the pointer has reached.
static std::atomic<uint64_t> g_curReq{0};          // newest target the hook asked for (packed CursorReq)
static std::atomic<uint32_t> g_curDone{0};         // seq of the newest target CursorThread has placed
static HANDLE   g_curEv = nullptr;
static bool     g_curveApplied = false;            // GUI: Windows' speed / precision are set for the curve
static std::atomic<bool> g_capMode{false};         // Buttons page open: divert the wheel-mode button so it can be added

static int holdMsFor(const BtnMap* m) {
    return (m && m->holdDly) ? kHoldDelayMs[clampIdx(m->holdDly - 1, 4, 1)] : holdMs();
}
static int dblMsFor(const BtnMap* m) {
    if (!m || !m->dblSpd) return dblMs();
    int i = clampIdx(m->dblSpd - 1, 4, 1);
    return i == 3 ? (int)GetDoubleClickTime() : kDblClickMs[i];
}
static void overlay(int mode) { if (g_wnd) PostMessageW(g_wnd, WM_APP_OVERLAY, mode, 0); }

// Capture mode (the app's "+" capture area is hovered, Engine::setCapture): the next
// press of a button smooly can manage is reported through EngineEvents::captured and
// swallowed instead of acting. Held modifiers or a second held button make a variant
// (Ctrl + Back, Left + Back); a tilt reports its direction (6 left / 7 right) with the
// modifiers only; a plain left click stays native. These are the rules of the old
// settings window's capture box. Hook thread only.
//   returns -1 = not handled here · 0 = pass the event on · 1 = swallow it
static unsigned g_capUp = 0;           // bit b: button b's press was captured, swallow its release
static int  g_capBtn = 0, g_capCode = 0, g_capMoved = 0;   // the captured press, watched for drag / wheel / release
static bool g_capWheeled = false;
static POINT g_capPt = {};
static int captureHook(WPARAM wParam, const MSLLHOOKSTRUCT* ms, int btn, bool isDown, bool isUp, int& modsCache) {
    if (g_capBtn) {
        if (wParam == WM_MOUSEMOVE) {             // travels far enough: Click and Drag (the pointer still moves)
            if (g_capMoved >= 0 && std::abs(ms->pt.x - g_capPt.x) + std::abs(ms->pt.y - g_capPt.y) >= kCapDragPx) {
                g_capMoved = -1; PostMessageW(g_wnd, WM_APP_CAPTURED, (WPARAM)(g_capCode | kCapDrag), 0);
            }
            return -1;
        }
        if (wParam == WM_MOUSEWHEEL) {            // the wheel turned: Click and Scroll
            if (!g_capWheeled) { g_capWheeled = true; PostMessageW(g_wnd, WM_APP_CAPTURED, (WPARAM)(g_capCode | kCapScroll), 0); }
            return 1;
        }
        if (isUp && btn == g_capBtn) {
            g_capBtn = 0; g_capUp &= ~(1u << btn);
            PostMessageW(g_wnd, WM_APP_CAPTURED, (WPARAM)(g_capCode | kCapUp), 0);
            return 1;
        }
    }
    if (isUp && btn && (g_capUp & (1u << btn))) { g_capUp &= ~(1u << btn); return 1; }
    if (!g_capture.load() || !g_wnd) return -1;
    if (wParam == WM_MOUSEHWHEEL) {
        short delta = (short)HIWORD(ms->mouseData);
        if (!delta) return -1;
        int code = (delta > 0 ? 7 : 6) | (modsOnce(modsCache) << 4);
        // A held tilt streams messages: report it once, then again only after a pause.
        static LONGLONG last = 0; static int lastCode = 0;
        LONGLONG now = nowTicks();
        bool fresh = code != lastCode || ticksToMs(now - last) > 400.0;
        last = now; lastCode = code;
        if (fresh) PostMessageW(g_wnd, WM_APP_CAPTURED, (WPARAM)code, 0);
        return 1;
    }
    if (!isDown || !btn) return -1;
    const int mods = modsOnce(modsCache);
    int with = 0;
    int pb = g_pBtn.load();
    if (pb && pb != btn && pb <= 5) with = pb;
    static const int vks[6] = { 0, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2 };
    for (int b = 1; b <= 5 && !with; b++)
        if (b != btn && ((GetAsyncKeyState(vks[b]) & 0x8000) || (g_capUp & (1u << b)))) with = b;
    if (btn == 1 && !mods && !with) {                  // a plain left click stays native, always
        PostMessageW(g_wnd, WM_APP_LEFTHINT, 0, 0);
        return 0;
    }
    g_capUp |= 1u << btn;
    g_capBtn = btn; g_capCode = btn | (mods << 4) | (with << 8); g_capMoved = 0; g_capWheeled = false; g_capPt = ms->pt;
    PostMessageW(g_wnd, WM_APP_CAPTURED, (WPARAM)g_capCode, 0);
    return 1;
}
static void trailPush(LONG x, LONG y) {
    { std::lock_guard<std::mutex> lk(g_trailMx); if (g_trailPts.size() < 600) g_trailPts.push_back({ x, y }); }
    if (!g_trailDirty.exchange(true)) overlay(4);
}
// Another button already down when `btn` is pressed: the active managed press, or one
// passed through natively. 0 = none.
static int heldOther(int btn) {
    int pb = g_pBtn.load(); if (pb && pb != btn) return pb;
    static const int vks[6] = { 0, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2 };
    for (int b = 1; b <= 5; b++) if (b != btn && (GetAsyncKeyState(vks[b]) & 0x8000)) return b;
    return 0;
}
// Move / resize the top-level window under `pt` (Alt + left drag, or a Move / Resize
// drag action). Never the desktop, the taskbar, smooly itself or a maximized window.
static bool wdBegin(const RootInfo& ri, POINT pt, int mode) {
    if (!ri.root || ri.own || ri.shell || ri.desk || IsZoomed(ri.root)) return false;
    g_wd.w = ri.root; g_wd.p = pt; g_wd.mode = mode;
    GetWindowRect(ri.root, &g_wd.r);
    return true;
}
static void wdMove(POINT pt) {
    if (!g_wd.w) return;
    int dx = pt.x - g_wd.p.x, dy = pt.y - g_wd.p.y;
    // ASYNC: SetWindowPos on another process's window otherwise waits for that process,
    // and a hook that waits on a busy app is a hook Windows removes.
    if (g_wd.mode == 1)
        SetWindowPos(g_wd.w, nullptr, g_wd.r.left + dx, g_wd.r.top + dy, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    else {
        int w = (g_wd.r.right - g_wd.r.left) + dx, h = (g_wd.r.bottom - g_wd.r.top) + dy;
        if (w < 160) w = 160;
        if (h < 100) h = 100;
        SetWindowPos(g_wd.w, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
}
// Which gesture slot a flick lands in. Diagonals only count once they have an action;
// otherwise the flick goes to the nearest of up / down / left / right.
static int gestSlot(const BtnMap* m, double dx, double dy) {
    double ang = std::atan2(dy, dx) * 180.0 / 3.14159265358979;      // 0 right, 90 down
    int oct = ((int)std::floor((ang + 22.5 + 360.0) / 45.0)) % 8;   // 0 R 1 DR 2 D 3 DL 4 L 5 UL 6 U 7 UR
    static const int k8[8] = { T_GR, T_GDR, T_GD, T_GDL, T_GL, T_GUL, T_GU, T_GUR };
    if ((oct & 1) && m->act[k8[oct]]) return k8[oct];
    if (std::fabs(dx) >= std::fabs(dy)) return dx > 0 ? T_GR : T_GL;
    return dy > 0 ? T_GD : T_GU;
}
static bool autoMoving() {
    return g_autoOn.load() && (std::abs(g_autoX.load()) > kAutoDeadPx || std::abs(g_autoY.load()) > kAutoDeadPx);
}
static void stopGlideLocked() {   // caller holds g_mutex
    if (!g_glideWheel && (g_panActive.load() || g_autoOn.load())) return;
    stopAxis(g_axV); stopAxis(g_axH);
    g_glideWheel = false; g_glideZoom = false; g_glideWhole.store(false); g_glideKeep = 0; g_glideRoot = nullptr;
    g_clearAcc.store(true);
}
static void flushPendingClick() {   // hook thread: fire a deferred single click in order before another binding acts
    int pa = 0, pc = 0; std::wstring pt;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_pendAction.load()) {
            pa = g_pendAction.exchange(0); pc = g_pendCombo.exchange(0);
            pt = std::move(g_pendText); g_pendText.clear(); g_pendDeadline.store(0);
        }
    }
    g_lastClickBtn = 0; g_lastClickMods = 0; g_lastClickWith = 0; g_clickLevel = 0;
    if (pa) fireAct(pa, pc, pt);
}

// End the active press's side effects (a held mouse button or modifier, autoscroll,
// grab, precision...) without firing anything. Hook thread.
static void dropPressEffects() {
    if (int hb = g_holdHeldBtn.exchange(0)) { g_btnRelease.store(hb); }
    g_modWant.store(0); g_autoOn.store(false); if (g_grabWant.exchange(false)) wakeFx(); g_autoClickHeld.store(false);
    g_panActive.store(false);
    int pb = g_pBtn.load();
    if (pb && g_appSwBtn.load() == pb) {
        g_appSwBtn.store(0);
        { std::lock_guard<std::mutex> lock(g_appSwMx); g_appSwEvs.clear(); g_appSwEvs.push_back(0); g_appSwHasEvs.store(true); }
    }
    if (g_precSaved) { SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)g_precSaved, 0); g_precSaved = 0; }
    int da = g_pDragAction.load();
    if (da == 7 || da == 8 || da == 14) overlay(0);
    g_shapeRec.clear();
    g_wd.w = nullptr;
    wakeAnim();
}

// What a Shapes drag drew (shapes.h): one stroke is a flick direction, two or three are
// looked up in kShapes. -1 = nothing recognised, or nothing mapped to it. Hook thread.
static int shapeSlot(const BtnMap* m, const std::vector<ShapePt>& pts) {
    ShapeHit h = readShape(pts, gestPx());
    if (h.n == 1) return gestSlot(m, h.dx, h.dy);
    if (h.shape >= 0 && m->act[T_SH0 + h.shape]) return T_SH0 + h.shape;
    return -1;
}

// Custom acceleration curve: Windows is set to 1:1 (speed 10, no "enhance pointer
// precision"), so a move's delta is the mouse's own counts. Scale it by a gain that grows
// with hand speed and move the pointer there. false = let Windows move it as it is.
//
// The target goes to CursorThread, which places the pointer a few microseconds later.
// Until it has, the pointer is still where it was, so a move arriving meanwhile must
// chain onto the target in flight, not start from the pointer. The old code cleared the
// pending target before SetPhysicalCursorPos ran, so a move landing in that gap started
// from the stale position: the previous step was lost and the pointer stepped back.
static bool curveMove(const MSLLHOOKSTRUCT* ms) {
    static RateSpeed curve;
    static uint32_t reqSeq = 0;        // newest target this hook asked for (CursorThread's g_curDone catches up)
    static POINT    reqPt = {};
    static int      scrGen = -1;       // virtual screen, re-read only when the displays change
    static RECT     scr = {};
    static double   gateAt = -1.0;     // last time the hidden / clipped checks ran
    static bool     hidden = false, clipped = false;
    if (g_curveReset.exchange(false)) curve.reset();
    const double nowMs = ticksToMs(nowTicks());
    if (const int gen = g_displayGen.load(); gen != scrGen) {
        scrGen = gen;
        scr.left = GetSystemMetrics(SM_XVIRTUALSCREEN); scr.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
        scr.right = scr.left + GetSystemMetrics(SM_CXVIRTUALSCREEN); scr.bottom = scr.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
        gateAt = -1.0;
    }
    // A game hid the pointer or locked it to its window: it reads raw input, hands off.
    // Two queries into win32k, so they run every 50 ms rather than on every move.
    if (gateAt < 0.0 || nowMs - gateAt >= 50.0 || nowMs < gateAt) {
        gateAt = nowMs;
        CURSORINFO ci = { sizeof(ci) };
        hidden = GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING);
        RECT clip;
        clipped = GetClipCursor(&clip) && (clip.right - clip.left < scr.right - scr.left - 2
                                           || clip.bottom - clip.top < scr.bottom - scr.top - 2);
    }
    if (hidden) { curve.reset(); return false; }
    if (clipped) return false;
    POINT cur; if (!GetPhysicalCursorPos(&cur)) return false;
    const int dx = ms->pt.x - cur.x, dy = ms->pt.y - cur.y;
    if (!dx && !dy) return false;
    const double vel = curve.feed((double)dx, (double)dy, nowMs);   // rate-independent counts/ms
    const double sens = g_cfg.curveSens / 10.0, cap = g_cfg.curveCap / 10.0;
    double g = curveGain(vel, sens, g_cfg.curveAccel / 100.0, cap, g_cfg.curveOffset);
    double fx = dx * g + curve.remX, fy = dy * g + curve.remY;
    int ix = (int)fx, iy = (int)fy; curve.remX = fx - ix; curve.remY = fy - iy;
    const bool inFlight = g_curDone.load() != reqSeq;
    if (!inFlight && ix == dx && iy == dy) return false;               // what Windows would do anyway
    const POINT base = inFlight ? reqPt : cur;
    reqPt.x = std::clamp<LONG>(base.x + ix, scr.left, scr.right - 1);
    reqPt.y = std::clamp<LONG>(base.y + iy, scr.top, scr.bottom - 1);
    const uint32_t prev = reqSeq;
    reqSeq = smooly::nextCursorSeq(reqSeq);
    smooly::CursorReq r; r.seq = reqSeq; r.x = reqPt.x; r.y = reqPt.y;
    g_curReq.store(smooly::packCursorReq(r));
    // Wake the helper only if it had caught up (it may be parked). A helper still busy
    // re-reads g_curReq after publishing g_curDone and picks this target up itself; with
    // both sides storing before they load, one of them always sees the other.
    if (g_curDone.load() == prev) SetEvent(g_curEv);
    return true;
}
static void CursorThread() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    uint32_t done = g_curDone.load();
    while (g_running.load()) {
        const smooly::CursorReq r = smooly::unpackCursorReq(g_curReq.load());
        if (r.seq != done) {                 // only the newest target matters: older ones are skipped
            SetPhysicalCursorPos(r.x, r.y);
            done = r.seq;
            g_curDone.store(done);           // from now on the hook measures from the pointer itself
            continue;
        }
        WaitForSingleObject(g_curEv, INFINITE);   // curveMove and stop() signal it
    }
}

// ------------------------------------------------------------------ engine
// Inside MouseProc, "let the event through". A Logitech button replayed from the hook
// thread's queue (g_virtBtn) is not a real hook call, so there is nothing to pass on.
#define PASS (g_virtBtn ? (LRESULT)0 : CallNextHookEx(g_hook, nCode, wParam, lParam))
// Releases MouseProc is waiting to swallow. File scope (hook thread only) so ResetPress can
// clear them: a lock screen or UAC prompt eats the release they wait for, and the next
// ordinary release would be swallowed instead, leaving the app with a button stuck down.
static bool     suppressUp = false;   // swallow the release of a click we turned into a gesture
static int      s_pauseUp = 0;        // the button that just resumed smooly: swallow its release
static unsigned s_swallowUp = 0;      // bit b: swallow button b's next release (its press was taken over)
LRESULT CALLBACK MouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    static LONGLONG s_upAt[10] = {};      // chatter filter: when each button last went up
    static bool     s_chatter[10] = {};   // ...and whether its next release belongs to a swallowed bounce
    if (nCode != HC_ACTION) return PASS;

    auto* ms = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
    if (ms->dwExtraInfo == kInjectTag)             // our own synthetic input: pass through
        return PASS;
    g_hookBeat.store(GetTickCount64());
    // Pen and touch reach us as mouse messages too, signed in dwExtraInfo (MI_WP_SIGNATURE).
    // A pen's barrel button or a tablet's touch strip is not the mouse: never touch them.
    if ((ms->dwExtraInfo & 0xFFFFFF00) == 0xFF515700)
        return PASS;

    const bool isDown = wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN || wParam == WM_MBUTTONDOWN || wParam == WM_XBUTTONDOWN;
    const bool isUp   = wParam == WM_LBUTTONUP || wParam == WM_RBUTTONUP || wParam == WM_MBUTTONUP || wParam == WM_XBUTTONUP;
    const int  btn    = (isDown || isUp) ? (g_virtBtn ? g_virtBtn : btnFromMsg(wParam, ms)) : 0;
    // Held modifiers (five GetAsyncKeyState calls), read at most once per event and only
    // by the paths that look at them.
    int evMods = -1;
    // Capture mode first: it has to see presses even while smooly is paused or the
    // button is remapped, like the old capture box did.
    if (isDown || isUp || wParam == WM_MOUSEHWHEEL || (g_capBtn && (wParam == WM_MOUSEMOVE || wParam == WM_MOUSEWHEEL))) {
        int c = captureHook(wParam, ms, btn, isDown, isUp, evMods);
        if (c == 1) { if (wParam == WM_MOUSEWHEEL || wParam == WM_MOUSEHWHEEL) { g_pageWheelAcc = 0; g_pageWheelMod = 0; } return 1; }
        if (c == 0) return PASS;
    }

    // Master switch off (tray, General page, Ctrl+Alt+Shift+S): hands off entirely. A
    // press that began while on still gets its release, or it would be stranded. The one
    // exception is a button whose Click is "Pause smooly": it has to be able to resume.
    if (!g_cfg.enabled && !g_pBtn.load()) {
        if (isDown && btn >= 2) {
            bool hit = false;
            { std::lock_guard<std::mutex> lock(g_mutex);
              for (auto& m : g_maps) if (m.button == btn && !m.mods && !m.with && m.act[T_CLICK] == ACT_PAUSE) hit = true; }
            if (hit) { s_pauseUp = btn; if (g_wnd) PostMessageW(g_wnd, WM_APP_TOGGLE, 0, 0); return 1; }
        }
        if (isUp && btn == s_pauseUp) { s_pauseUp = 0; return 1; }
        return PASS;
    }

    // Foreground app is set to "Ignore everything": native wheel, native buttons, no
    // shake. Skipped while one of our buttons is still physically held, or its release
    // would strand the press state machine mid-gesture. The custom curve stays: Windows'
    // own speed and acceleration are switched off globally while it is on.
    if (g_appExcluded.load() && !g_pBtn.load() && !g_wd.w) {
        if (wParam == WM_MOUSEMOVE && g_cfg.curve && !(ms->flags & LLMHF_INJECTED) && curveMove(ms)) return 1;
        return PASS;
    }

    // Chatter filter for worn switches: a press arriving within a few ms of the same
    // button's release is the contact bouncing, not a second click. Drop it and its release.
    if (btn && g_cfg.debounce) {
        LONGLONG now = nowTicks();
        if (isDown && s_upAt[btn] && ticksToMs(now - s_upAt[btn]) < kDebounceMs[clampIdx(g_cfg.debounce, 3, 0)]) {
            s_chatter[btn] = true; return 1;
        }
        if (isUp) {
            if (s_chatter[btn]) { s_chatter[btn] = false; return 1; }
            s_upAt[btn] = now;
        }
    }

    const int inv = g_cfg.invertDrag ? -1 : 1;    // "Invert drag direction" (Buttons page)

    switch (wParam) {
    case WM_MOUSEMOVE: {
        // Only shake-detection needs to ignore synthetic movement (injected jitter would
        // false-trigger it). Drag MUST still run: mouse software that injects motion
        // (Razer Synapse, tablet drivers, remote desktop) flags every move as injected,
        // and bailing out here meant click-and-drag silently did nothing on those setups.
        const bool injected = (ms->flags & LLMHF_INJECTED) != 0;
        if (g_cCopyArmed) {                        // C + left-drag: note that a selection is being made
            int ddx = ms->pt.x - g_cDownX, ddy = ms->pt.y - g_cDownY;
            if ((ddx < 0 ? -ddx : ddx) + (ddy < 0 ? -ddy : ddy) >= dragPx()) g_cCopyDragged = true;
        }
        if (g_wd.w) { wdMove(ms->pt); if (!g_pBtn.load()) break; }   // window drag: the pointer travels with it
        if (g_pBtn.load()) {                       // a managed button is held
            int da = g_pDragAction.load();
            if (da == 6) break;                    // Precision: pointer already slowed on press; let it move freely
            if (da != 0 && dragLive(g_pScrolled.load(), g_pDragged.load())) {
                const int zone = dragPx();
                int dx = ms->pt.x - g_dragLastX, dy = ms->pt.y - g_dragLastY;
                // The cursor only travels while we let the event through. Once a freeze
                // mode is engaged we swallow the move, so Windows keeps reporting anchor +
                // THIS event's raw delta: the anchor has to stay put for dx/dy to be that
                // delta. Modes that let the pointer travel (Grab, window drags, and gestures
                // unless "Keep the pointer still" is on) follow it.
                const bool follows = !dragHoldsPointer(da, g_cfg.lockPointer != 0);
                const bool engaged = g_pDragged.load() || g_dragStart.feed(dx, dy, zone);
                if (!engaged || follows) { g_dragLastX = ms->pt.x; g_dragLastY = ms->pt.y; }
                if (da == 7) {                     // Gesture (flick)
                    LONGLONG now = nowTicks();
                    // Flick, pause, flick again = two actions: a pause re-arms.
                    if (!g_gestArmed && ticksToMs(now - g_gestLastT) > kGestRearmMs) { g_gestDx = g_gestDy = 0; g_gestArmed = true; }
                    g_gestLastT = now;
                    g_gestDx += dx; g_gestDy += dy; g_trailX += dx; g_trailY += dy;
                    if (g_gestArmed && std::hypot((double)g_gestDx, (double)g_gestDy) >= gestPx()) {
                        int a = 0, k = 0; std::wstring t;
                        if (g_pHasMap) { int sl = gestSlot(&g_pMapSnap, g_gestDx, g_gestDy); a = g_pMapSnap.act[sl]; k = g_pMapSnap.key[sl]; t = g_pMapSnap.txt[sl]; }
                        // Act the moment the direction is clear: waiting for the release
                        // made every flick feel a beat late.
                        if (g_flicks.accept(a)) fireAct(a, k, t);
                        g_gestFired = true; g_gestArmed = false;
                    }
                }
                if (da == 14) {                    // Shapes: record the compacted path, read it on release
                    g_trailX += dx; g_trailY += dy;
                    g_shapeRec.record(g_trailX, g_trailY);
                }
                if (engaged) {
                    bool first = !g_pDragged.exchange(true);
                    int dm = da;
                    if (da == 18) {                // Scroll & Navigate: lock the direction first
                        const bool decided = g_lock.feed(dx, dy);
                        if (g_lock.mode == DragLock::Scroll) {
                            dm = 1;
                            if (decided) { dx = (int)g_lock.bx; dy = (int)g_lock.by; first = true; }   // pay the travel it took to decide
                        } else {
                            if (int sw = g_lock.swipeStep(decided ? 0 : dx, kNavPx * deskMul(), inv)) {
                                g_dragCmd.store(sw > 0 ? 4 : 5); wakeAnim();   // hand right = back, like a trackpad swipe
                            }
                            return 1;              // undecided or swiping: the cursor holds still
                        }
                    }
                    if (dm == 1 || dm == 2) {      // pan: Scroll (1) frozen-cursor · Grab (2) cursor follows
                        g_panActive.store(true);
                        if (dm == 2 && first) { g_grabWant.store(true); wakeFx(); }   // Grab shows the hand cursor
                        // Feed the drag through the smooth engine with a SHORT glide so the content
                        // tracks the hand tightly, and track velocity for the release coast.
                        // Pan speed follows the Scrolling page's Speed (150 = 1:1 with the tuning).
                        const double pu = kDragPanUnits * stepPx() / 150.0;
                        double uv = inv * dy * pu, uh = -inv * dx * pu;
                        const double tMs = ticksToMs(nowTicks());
                        if (first) g_dragVel.begin(tMs);
                        else       g_dragVel.feed(uh, uv, tMs);
                        { std::lock_guard<std::mutex> lock(g_mutex);
                          g_glideWheel = false; g_glideZoom = false; g_glideWhole.store(false); g_glideKeep = 0; g_glideRoot = nullptr;
                          queueScroll(g_axV, uv, kInertiaCap, kDragGlideMs);
                          queueScroll(g_axH, uh, kInertiaCap, kDragGlideMs); }
                        if (dm == 2) {
                            if (!injected && g_cfg.curve && !g_wd.w && curveMove(ms)) return 1;
                            break;                 // Grab: let the pointer travel with the hand
                        }
                        return 1;                  // Scroll: freeze the pointer (classic pan)
                    }
                    else if (da == 3) {            // switch desktop
                        g_dragAccX += inv * dx;
                        const int dp = (int)(kDeskPx * deskMul());
                        if (g_dragAccX >= dp) { g_dragCmd.store(2); g_dragAccX = 0; wakeAnim(); }
                        else if (g_dragAccX <= -dp) { g_dragCmd.store(1); g_dragAccX = 0; wakeAnim(); }
                    }
                    else if (da == 5) {            // navigate back / forward on a horizontal swipe
                        g_dragAccX += inv * dx;
                        const int np = (int)(kNavPx * deskMul());
                        if (g_dragAccX >= np) { g_dragCmd.store(5); g_dragAccX = 0; wakeAnim(); }        // right -> forward
                        else if (g_dragAccX <= -np) { g_dragCmd.store(4); g_dragAccX = 0; wakeAnim(); }  // left -> back
                    }
                    else if (da == 4 && first) { g_dragCmd.store(3); wakeAnim(); }     // Task View
                    else if (da == 15) {           // Desktops & Task View
                        g_dragAccX += inv * dx; g_dragAccY += inv * dy;
                        const int dp = (int)(kDeskPx * deskMul());
                        if (g_dragAccX >= dp) { g_dragCmd.store(1); g_dragAccX = 0; g_dragAccY = 0; wakeAnim(); }        // push right: desktop to the left
                        else if (g_dragAccX <= -dp) { g_dragCmd.store(2); g_dragAccX = 0; g_dragAccY = 0; wakeAnim(); }
                        else if (!g_gestFired && std::abs(g_dragAccY) >= dp * 0.6 && std::abs(g_dragAccY) > 2 * std::abs(g_dragAccX)) {
                            g_dragCmd.store(g_dragAccY < 0 ? 3 : 6); g_gestFired = true; g_dragAccY = 0; wakeAnim();   // up: Task View · down: Show desktop
                        }
                    }
                    else if (da == 13) {           // Rotate: sideways travel turns a two-finger touch
                        if (first) { g_rotCX.store(g_pressX); g_rotCY.store(g_pressY); }
                        int q = (int)std::lround(inv * dx * kRotateDegPerPx * 100.0);
                        if (q) { g_rotQ.fetch_add(q); wakeAnim(); }
                    }
                    else if (da == 7 || da == 14) { // Gesture / Shapes: draw the path the pointer would have taken
                        if (g_cfg.trail) {
                            if (first) {
                                { std::lock_guard<std::mutex> lk(g_trailMx); g_trailPts.clear(); g_trailPts.push_back({ g_pressX, g_pressY }); }
                                overlay(1);
                            }
                            trailPush(g_pressX + g_trailX, g_pressY + g_trailY);
                        }
                    }
                    else if (da == 8) {            // Autoscroll: the offset from the anchor sets the speed
                        int ox = g_autoX.load() + inv * dx, oy = g_autoY.load() + inv * dy;
                        if (ox > 400) ox = 400; else if (ox < -400) ox = -400;
                        if (oy > 400) oy = 400; else if (oy < -400) oy = -400;
                        g_autoX.store(ox); g_autoY.store(oy);
                        if (first) {
                            { std::lock_guard<std::mutex> lock(g_mutex); g_glideWheel = false; g_glideZoom = false; g_glideWhole.store(false); g_glideKeep = 0; }
                            g_autoOn.store(true); g_ovlX.store(g_dragLastX); g_ovlY.store(g_dragLastY); overlay(2);
                        }
                        if (autoMoving()) wakeAnim();
                    }
                    else if (da == 9 || da == 10 || da == 17) {   // Zoom / Volume: travel in steps, up (or right) = more
                        if (da == 17) g_dragAccY += inv * dx;     // Zoom sideways: right = in
                        else          g_dragAccY -= inv * dy;
                        const int unit = (da == 10) ? kVolumePx : kZoomDragPx;
                        int n = 0;
                        while (g_dragAccY >= unit)  { g_dragAccY -= unit; n++; }
                        while (g_dragAccY <= -unit) { g_dragAccY += unit; n--; }
                        if (n) {
                            if (da != 10) { g_zoomDelta.fetch_add(n * WHEEL_DELTA); wakeAnim(); }
                            else queueSteps(g_volSteps, n);
                        }
                    }
                    else if (da == 11 || da == 12) {  // Move / Resize window: the window follows the pointer
                        if (first) { POINT pp = { g_pressX, g_pressY }; if (wdBegin(rootUnder(pp), pp, da == 11 ? 1 : 2)) wdMove(ms->pt); }
                        break;
                    }
                    if (follows) {
                        if (!injected && g_cfg.curve && !g_wd.w && curveMove(ms)) return 1;
                        break;                     // the pointer travels with the hand
                    }
                    return 1;                      // consume the move (freeze the cursor)
                }
            }
            if (!injected && g_cfg.curve && !g_wd.w && curveMove(ms)) return 1;   // keep custom curve during unrelated holds
            break;                                 // held: pass move, don't shake
        }
        if (!injected) DetectShake(ms);             // real hand movement only
        if (!injected) {                            // moved away (or "Moving the mouse stops the glide")
            static POINT s_lastMv = { LONG_MIN, 0 };
            if (s_lastMv.x != LONG_MIN) g_moveSinceNotch += std::abs(ms->pt.x - s_lastMv.x) + std::abs(ms->pt.y - s_lastMv.y);
            s_lastMv = ms->pt;
            if (g_moveSinceNotch > (g_cfg.stopMove ? kGlideNudgePx : kGlideLeavePx)) {
                g_moveSinceNotch = -1e12;              // once per glide
                std::lock_guard<std::mutex> lock(g_mutex);
                if (g_glideWheel) stopGlideLocked();
            }
        }
        if (!injected && g_cfg.curve && !g_wd.w && curveMove(ms)) return 1;   // custom acceleration curve
        break;
    }

    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN: {
        if (btn <= 2) {   // a click stops a wheel glide dead, the way a tap stops a trackpad fling
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_glideWheel) stopGlideLocked();
        }
        const int mods = modsOnce(evMods);
        const bool altDrag = btn == 1 && g_cfg.altDrag && mods == 4 && !g_pBtn.load();
        const int with = heldOther(btn);
        // Only a press something could act on pays for the window under the cursor: a
        // mapping that captures it, Alt + drag, or a click-selection gesture. A plain
        // left or right click goes straight through without a hit test.
        bool hasMap = false, captures = false;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            for (auto& m : g_maps) if (m.button == btn) { hasMap = true; break; }
            if (BtnMap* m = hasMap ? mapAt(pickMap(btn, mods, with)) : nullptr)
                captures = m->act[T_CLICK] || m->act[T_DBL] || m->act[T_TRI] || m->act[T_HOLD] || m->act[T_REL] || m->drag || m->scroll;
        }
        const bool gesture = wParam == WM_LBUTTONDOWN && g_cfg.gestures && (g_cHeld.load() || (mods & 4));
        if (!captures && !altDrag && !gesture) break;
        const RootInfo ri = rootUnder(ms->pt);
        // Safety: never swallow a click over our own UI or the shell. That keeps the
        // settings reachable whatever is mapped, and lets the capture box see every button.
        if (clickPassNative(ri)) break;
        // The app under the cursor opted out of button remaps (CAD, Blender, games...):
        // the press stays native, and so does its release (g_pBtn is never set).
        const bool exclBtns = (hasMap || altDrag) && (ri.excl & 2) != 0;
        // Alt + left drag moves (or resizes) the window under the pointer, from anywhere
        // in it, the way Linux desktops do.
        if (altDrag && !exclBtns) {
            if (wdBegin(ri, ms->pt, g_cfg.altDrag)) { g_wdAlt = true; g_maskKey.store(true); wakeAnim(); return 1; }
        }
        if (exclBtns) break;
        bool managed = false, pressFire = false, needFlush = false;
        int  pressAct = 0, pressCombo = 0; std::wstring pressText;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            int mi = pickMap(btn, mods, with);
            BtnMap* m = mapAt(mi);
            bool needsCapture = m && (m->act[T_CLICK] || m->act[T_DBL] || m->act[T_TRI] || m->act[T_HOLD]
                                      || m->act[T_REL] || m->drag || m->scroll);
            if (needsCapture) {
                const uint64_t curGen = g_settingsGen.load();
                if (g_pendAction.load() && (btn != g_lastClickBtn || m->mods != g_lastClickMods || m->with != g_lastClickWith || curGen != g_lastClickGen))
                    needFlush = true;
                // A press already in progress (the chord partner, or just another held
                // button) is taken over: its effects end now and its release is swallowed,
                // since its down never reached the app either.
                if (int old = g_pBtn.load()) { if (old != btn) s_swallowUp |= 1u << old; dropPressEffects(); }
                g_pBtn.store(btn); g_pMapSnap = *m; g_pHasMap = true; g_pGen = curGen; g_pDownAt.store(nowTicks());
                g_pHoldFired.store(false); g_pScrolled.store(false); g_pDragged.store(false); g_pPressFired.store(false);
                g_pHoldAction.store(m->act[T_HOLD]); g_pHoldCombo.store(m->key[T_HOLD]); g_pDragAction.store(m->drag);
                g_pHoldText = m->txt[T_HOLD];
                g_pHoldMs.store(holdMsFor(m)); g_pHoldRep.store(repeatHold(m->act[T_HOLD], m->rep));
                managed = true;
                // Fire a click as early as possible:
                //   · a higher click level exists  -> must wait out the double-click window
                //   · the button also acts while held (hold / drag / scroll / release)
                //                                  -> must wait for the release
                //   · nothing else it could become -> fire NOW, on the press
                pressFire = (m->act[T_CLICK] != 0 && !m->act[T_DBL] && !m->act[T_TRI] && !m->act[T_HOLD]
                             && !m->act[T_REL] && !m->drag && !m->scroll);
                if (pressFire) { pressAct = m->act[T_CLICK]; pressCombo = m->key[T_CLICK]; pressText = m->txt[T_CLICK]; }
            }
        }
        if (needFlush) flushPendingClick();
        if (managed && pressFire) {          // nothing else this button can become: act immediately
            g_pPressFired.store(true);
            if (actIsModifier(pressAct)) { g_modWant.store(modVk(pressAct)); wakeAnim(); }   // held until release
            else if (pressAct == ACT_AUTOCLICK) { g_autoClickHeld.store(true); wakeAnim(); }  // clicks until release
            else fireAct(pressAct, pressCombo, pressText);
            return 1;                        // swallow the press; the release is swallowed too
        }
        if (managed) {
            g_dragLastX = g_pressX = ms->pt.x; g_dragLastY = g_pressY = ms->pt.y;
            g_dragStart = {}; g_dragAccX = 0; g_dragAccY = 0; g_lock.reset();
            g_gestDx = 0; g_gestDy = 0; g_flicks = {}; g_gestFired = false; g_gestArmed = true; g_gestLastT = nowTicks();
            g_trailX = g_trailY = 0;
            g_autoX.store(0); g_autoY.store(0);
            g_btnWheelAcc = 0; g_btnWheelBtn = 0; g_btnWheelAct = 0;
            int da0 = g_pDragAction.load();
            if (da0 == 6 || da0 == 13) g_pHoldAction.store(0);   // these own the button: no Hold gesture
            g_shapeRec.clear();
            if (da0 == 14) g_shapeRec.begin();
            if (da0 == 6 && !g_precToggleSaved.load()) {        // engage Precision (without double-scaling toggle)
                int sp = 10; SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &sp, 0);
                g_precSaved = sp;
                int slow = (int)(sp * kPrecisionFactor + 0.5); if (slow < 1) slow = 1; if (slow > 20) slow = 20;
                SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)slow, 0);
            }
            if (g_pHoldAction.load()) wakeAnim();               // wake only when a Hold timer needs timing
            return 1;                          // swallow; decide click / hold / scroll / drag
        }
        // Unmanaged left button: click-selection gestures.
        if (wParam == WM_LBUTTONDOWN && g_cfg.gestures) {
            if (g_cHeld.load()) {                        // hold C + drag-select -> auto-copy on release
                g_cCopyArmed = true; g_cCopyDragged = false; g_cDownX = ms->pt.x; g_cDownY = ms->pt.y;
                g_cModifierActive.store(true);           // C is now the copy modifier: keep 'c' suppressed until released
            } else if (mods & 4) {                       // Alt-click selects a word
                g_gesture.store(2); suppressUp = true; wakeAnim(); return 1;
            }
        }
        break;                                 // native (also lets the capture box register the button)
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
    case WM_XBUTTONUP: {
        if (btn == g_btnWheelBtn) { g_btnWheelAcc = 0; g_btnWheelBtn = 0; g_btnWheelAct = 0; }
        if (btn && btn == g_appSwBtn.load()) {   // only the initiating button commits Switch apps
            g_appSwBtn.store(0);
            { std::lock_guard<std::mutex> lock(g_appSwMx); g_appSwEvs.push_back(0); g_appSwHasEvs.store(true); }
            wakeAnim();
        }
        if (btn == 1 && g_wdAlt) { g_wdAlt = false; g_wd.w = nullptr; return 1; }
        if (s_swallowUp & (1u << btn)) { s_swallowUp &= ~(1u << btn); return 1; }
        if (wParam == WM_LBUTTONUP && g_cCopyArmed) {   // C + drag-select released -> copy the selection
            g_cCopyArmed = false;
            if (g_cCopyDragged) { g_copyDeadline.store(GetTickCount64() + 60); wakeAnim(); }  // let the selection settle, then Ctrl+C
        }
        if (g_pBtn.load() != btn) {
            if (wParam == WM_LBUTTONUP && suppressUp) { suppressUp = false; return 1; }  // the gesture's release
            break;
        }
        const BtnMap* m = g_pHasMap ? &g_pMapSnap : nullptr;   // hook only: stays put until the next press
        const uint64_t gen = g_pGen;
        g_pBtn.store(0); g_pHasMap = false; g_panActive.store(false);
        // Claim the press against the animation thread's Hold: whichever sets the flag first
        // wins, so a release right at the hold delay can't both click and leave a Hold held.
        const bool holdFired = g_pHoldFired.exchange(true);
        const int da = g_pDragAction.load();
        if (da == 7 || da == 8 || da == 14) overlay(0);  // trail / autoscroll anchor
        g_wd.w = nullptr;
        if (g_pPressFired.exchange(false)) {             // already acted on the press: swallow the release
            if (g_modWant.exchange(0)) wakeAnim();       // a held modifier lets go with the button
            if (g_autoClickHeld.exchange(false)) wakeAnim();
            return 1;
        }
        if (int hb = g_holdHeldBtn.exchange(0)) { g_btnRelease.store(hb); wakeAnim(); }   // a mouse button held by Hold
        if (g_modWant.exchange(0)) wakeAnim();                    // ...or a modifier held by one
        g_autoClickHeld.store(false);
        if (g_autoOn.exchange(false)) wakeAnim();                 // end Autoscroll
        if (da == 6) {                                            // Precision: restore the pointer speed
            if (g_precSaved) { SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)g_precSaved, 0); g_precSaved = 0; }
            return 1;                                             // dedicated Precision button: no click on release
        }
        if (da == 7) {
            if (g_gestFired) return 1;
            g_pDragged.store(false);   // a wobble too short to flick is still a click
        }
        if (da == 14 && g_pDragged.load()) {     // Shapes: read what was drawn and act on it
            int a = 0, k = 0; std::wstring t;
            if (m && !g_shapeRec.overflow) {
                g_shapeRec.record(g_trailX, g_trailY, true);
                if (!g_shapeRec.overflow) {
                    int sl = shapeSlot(m, g_shapeRec.pts);
                    if (sl >= 0) { a = m->act[sl]; k = m->key[sl]; t = m->txt[sl]; }
                }
            }
            g_shapeRec.clear();
            if (a > 0) fireAct(a, k, t);
            return 1;
        }
        // Coast only if the finger was still moving at release; holding still first
        // (stale velocity) should stop dead.
        if (g_pDragged.load() && (da == 1 || da == 2 || (da == 18 && g_lock.mode == DragLock::Scroll)) && g_dragVel.movingAt(ticksToMs(nowTicks()), 40.0)) {
            HWND coastRoot = rootUnder(ms->pt).root;
            std::lock_guard<std::mutex> lock(g_mutex);
            g_glideWheel = false; g_glideZoom = false; g_glideWhole.store(false); g_glideKeep = 0;
            g_glideRoot = coastRoot;
            launchInertia(g_axV, g_dragVel.vy, kInertiaCap);
            launchInertia(g_axH, g_dragVel.vx, kInertiaCap);
        }
        if (g_grabWant.exchange(false)) wakeFx();     // end a grab -> the effects thread restores the cursors
        int act[4] = { 0, 0, 0, 0 }, cmb[4] = { 0, 0, 0, 0 };   // click, double, triple, release-after-hold
        std::wstring txt[4];
        static const int slot[4] = { T_CLICK, T_DBL, T_TRI, T_REL };
        for (int i = 0; i < 4; i++) if (m) { act[i] = m->act[slot[i]]; cmb[i] = m->key[slot[i]]; txt[i] = m->txt[slot[i]]; }
        if (!act[0]) act[0] = nativeClick(btn);
        int dms = dblMsFor(m);
        LONGLONG now = nowTicks();
        // "Release after hold": a long press acts when it ends (on its own, or after Hold).
        if (act[3] && !g_pScrolled.load() && !g_pDragged.load() && ticksToMs(now - g_pDownAt.load()) >= g_pHoldMs.load()) {
            fireAct(act[3], cmb[3], txt[3]);
            return 1;
        }
        if (g_pScrolled.load() || holdFired || g_pDragged.load()) return 1;  // consumed
        // A press from an older settings generation cannot start or join a new profile's click cycle.
        if (gen != g_settingsGen.load()) {
            if (g_pendAction.load()) flushPendingClick();
            fireAct(act[0], cmb[0], txt[0]);
            return 1;
        }
        // Click cycle: presses landing within the double-click window raise the click
        // level, capped by the highest level this button has mapped. AT that cap the
        // action fires immediately; below it we defer, since a further click may come.
        const int curMods = m ? m->mods : 0;
        const int curWith = m ? m->with : 0;
        const int maxLevel = act[2] ? 3 : act[1] ? 2 : 1;
        const bool sameSeq = (btn == g_lastClickBtn && curMods == g_lastClickMods && curWith == g_lastClickWith
                              && gen == g_lastClickGen && ticksToMs(now - g_lastClickAt) <= dms);
        if (sameSeq) {
            if (g_clickLevel < maxLevel) g_clickLevel++;
        } else {
            if (g_pendAction.load()) flushPendingClick();
            g_clickLevel = 1;
        }
        g_lastClickBtn = btn; g_lastClickMods = curMods; g_lastClickWith = curWith; g_lastClickGen = gen; g_lastClickAt = now;
        int lvl = g_clickLevel; if (lvl < 1) lvl = 1; else if (lvl > 3) lvl = 3;
        int a = act[lvl - 1], c = cmb[lvl - 1]; std::wstring t = txt[lvl - 1];
        if (lvl >= maxLevel) {                 // top of the cycle: act now
            g_lastClickBtn = 0; g_lastClickMods = 0; g_lastClickWith = 0; g_clickLevel = 0;
            { std::lock_guard<std::mutex> lock(g_mutex); g_pendAction.store(0); g_pendDeadline.store(0); g_pendText.clear(); }   // drop the lower level
            fireAct(a, c, t);
        } else {                               // a higher level exists: wait the window out
            // Publish the whole pending triple under g_mutex, arming `action` LAST, so the
            // anim thread can never observe a new action paired with an old deadline.
            std::lock_guard<std::mutex> lock(g_mutex);
            g_pendDeadline.store(now + (LONGLONG)dms * g_qpcFreq / 1000);
            g_pendCombo.store(c);
            g_pendText = t;
            g_pendAction.store(a);
            wakeAnim();                        // the anim thread fires it once the window closes
        }
        return 1;
    }

    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        if (nowTicks() < g_touchpadUntil.load()) break;   // recent touchpad use -> already smooth, don't double-smooth
        bool  horizWheel = (wParam == WM_MOUSEHWHEEL);
        short delta      = (short)HIWORD(ms->mouseData);
        if (!delta) break;
        g_moveSinceNotch = 0.0;
        const int mods   = modsOnce(evMods);
        bool  ctrl = mods & 1, shift = mods & 2, alt = mods & 4;
        // Modifier Keys page. Ctrl wins over Alt when both are down; 0 = leave the
        // modifier's native meaning alone (so Ctrl+wheel still zooms by default).
        int   modAct     = ctrl ? g_cfg.modCtrl : alt ? g_cfg.modAlt : 0;
        // Hi-res wheels (free-spinning / Logitech hi-res / Precision mice) report a FRACTION
        // of a notch per message (8 messages of 15 for one detent). Treating each as a
        // full notch multiplied the distance 8x; scale by the share of a notch instead.
        double notch = std::fabs((double)delta) / WHEEL_DELTA;
        if (notch > 4.0) notch = 4.0;                       // a driver batching notches still can't leap

        // Click + Scroll: the active managed press, or a button held natively that has a
        // scroll action of its own.
        auto clearPageWheel = [&]() { g_pageWheelAcc = 0; g_pageWheelMod = 0; };
        // Only Custom (10) needs the whole map: the rest read .scroll, so no copy per notch.
        BtnMap sCopy; const BtnMap* sMap = nullptr;
        int sa = 0, sbtn = 0;
        if (int pb = g_pBtn.load()) {
            if (g_pHasMap) { sMap = &g_pMapSnap; sa = sMap->scroll; sbtn = pb; }
        } else if (int pb2 = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 1 : (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ? 2 : 0) {
            const int with2 = heldOther(pb2);              // key-state reads stay outside the lock
            std::lock_guard<std::mutex> lock(g_mutex);
            if (BtnMap* m = mapAt(pickMap(pb2, mods, with2))) {
                sa = m->scroll; sbtn = pb2;
                if (sa == 10) { sCopy = *m; sMap = &sCopy; }
            }
        }
        if (!horizWheel && sa != 0) {
            clearPageWheel();
            g_pScrolled.store(true);
            if (g_cfg.reverseCS) delta = (short)-delta;   // "Reverse Click + Scroll" (Buttons page)
            if (sa == 1) {
                std::lock_guard<std::mutex> lock(g_mutex);
                double st = stepPx() * hMulCfg();
                g_glideWheel = false; g_glideZoom = false; g_glideWhole.store(false); g_glideKeep = 0;
                queueScroll(g_axH, (delta > 0 ? -st : st) * notch, st * kMaxNotchStack);
            }
            else if (sa == 2) { g_zoomDelta.fetch_add(delta); wakeAnim(); }
            else if (sa == 3 || sa == 14) {   // fast scroll / precise scroll
                std::lock_guard<std::mutex> lock(g_mutex);
                int dir = delta > 0 ? 1 : -1; if (g_cfg.reverse) dir = -dir;
                double st = stepPx() * (sa == 3 ? (double)kSwiftMul : g_cfg.precise / 100.0);
                g_glideWheel = false; g_glideZoom = false; g_glideWhole.store(false); g_glideKeep = 0;
                Curve pc = curveFor(1, 1.0);
                queueScroll(g_axV, dir * st * notch, st * kMaxNotchStack, 0.0, sa == 3 ? nullptr : &pc);
            }
            else {   // step actions: one per full notch
                if (sbtn != g_btnWheelBtn || sa != g_btnWheelAct) {
                    g_btnWheelAcc = 0; g_btnWheelBtn = sbtn; g_btnWheelAct = sa;
                }
                g_btnWheelAcc += delta;
                int n = g_btnWheelAcc / WHEEL_DELTA; g_btnWheelAcc -= n * WHEEL_DELTA;
                switch (sa) {
                case 4:  queueSteps(g_volSteps, n); break;      // wheel up = louder
                case 5:  queueSteps(g_tabSteps, -n); break;     // wheel up = previous tab
                case 6:  queueSteps(g_deskSteps, -n); break;    // wheel up = desktop to the left
                case 7:  queueSteps(g_brightQ, n); break;       // wheel up = brighter
                case 8:
                    if (n) {
                        g_appSwBtn.store(sbtn);
                        { std::lock_guard<std::mutex> lock(g_appSwMx);
                          int cnt = std::min(std::abs(n), 10);
                          for (int i = 0; i < cnt; i++) g_appSwEvs.push_back(n < 0 ? 1 : -1);
                          g_appSwHasEvs.store(true); }
                        wakeAnim();
                    }
                    break;   // wheel down = next app
                case 9:  queueSteps(g_undoSteps, n); break;     // wheel up = undo, down = redo
                case 10:
                    if (n && sMap) {
                        { std::lock_guard<std::mutex> lock(g_mutex);
                          g_customWheel.push(*sMap, n);
                          g_customReady.store(!g_customWheel.empty()); }
                        wakeAnim();
                    }
                    break;
                case 11: break;
                }
                if (sa == 11) {                                // Rotate: wheel down turns clockwise
                    g_rotCX.store(ms->pt.x); g_rotCY.store(ms->pt.y);
                    g_rotQ.fetch_add((int)std::lround(-(delta / (double)WHEEL_DELTA) * kRotateDegPerNotch * 100.0));
                    wakeAnim();
                }
            }
            return 1;
        }

        RootInfo ri = rootUnder(ms->pt);
        // Our own settings window scrolls natively; elevated windows can't receive
        // injected wheel events (UIPI), so swallowing their notches would kill scrolling.
        if (ri.own || ri.prot) { clearPageWheel(); break; }

        // A held tilt streams HWHEEL messages: the first one fires and the rest autorepeat
        // like a held key (a longer wait before the first repeat).
        auto tiltDue = [&](int dir, int action = 0) {
            LONGLONG now = nowTicks();
            bool fresh = dir != g_tiltDir || ticksToMs(now - g_tiltLastAt) > kTiltGapMs;
            g_tiltLastAt = now;
            if (!fresh && (mediaToggle(action) || now < g_tiltNextAt)) return false;
            g_tiltDir = dir;
            g_tiltNextAt = now + (LONGLONG)(fresh ? 2 * kTiltRepeatMs : kTiltRepeatMs) * g_qpcFreq / 1000;
            return true;
        };
        if (horizWheel && !(ri.excl & 2)) {                    // tilt registered on the Buttons page
            int tb = delta > 0 ? 7 : 6;                        // physical direction, as the capture box saw it
            int a = 0, k = 0; std::wstring t;
            { std::lock_guard<std::mutex> lock(g_mutex);
              if (BtnMap* m = mapAt(pickMap(tb, mods, 0))) { a = m->act[T_CLICK]; k = m->key[T_CLICK]; t = m->txt[T_CLICK]; } }
            if (a) { clearPageWheel(); if (tiltDue(tb == 7 ? 1 : -1, a)) fireAct(a, k, t); return 1; }
        }
        if (horizWheel && g_cfg.tilt >= 1) {                   // tilt wheel not used for scrolling
            clearPageWheel();
            if (g_cfg.tilt == 1 || (ri.excl & 3)) break;       // native tilt, or the app opted out
            int dir = delta > 0 ? 1 : -1; if (g_cfg.reverseH) dir = -dir;
            if (tiltDue(dir)) {
                int act = 0;
                switch (g_cfg.tilt) {
                case 2: act = dir > 0 ? 5 : 4;     break;   // right = Forward, left = Back
                case 3: act = dir > 0 ? 102 : 103; break;   // right = next tab
                case 4: act = dir > 0 ? 23 : 22;   break;   // right = desktop to the right
                case 5: act = dir > 0 ? 14 : 15;   break;   // right = louder
                }
                if (act) { g_tiltCmd.store(act); wakeAnim(); }
            }
            return 1;
        }

        if (ri.excl & 1) { clearPageWheel(); break; }          // the app opted out of smooth scrolling
        if (ri.popup) { clearPageWheel(); break; }             // drop-down list / menu: one item per message
        if (!g_cfg.scrollOn || g_cfg.smoothness == 0 || smooly::nativeViewerWheel(ri.excl, horizWheel, mods)) {
            clearPageWheel();
            // Smoothing off still honours the direction settings: re-send the notch flipped
            // instead of dropping "Reverse" on the floor along with the animation.
            bool flip = horizWheel ? g_cfg.reverseH != 0 : (g_cfg.reverse != 0 && !(ctrl || alt));
            if (!flip) break;
            (horizWheel ? g_rawH : g_rawV).fetch_add(-delta);
            wakeAnim();
            return 1;
        }

        // A modifier left on its Native meaning must pass through UNSMOOTHED. Ctrl+wheel
        // is zoom in almost every app, and smoothing one notch into a dozen sub-unit
        // emissions turns a single zoom step into a dozen of them.
        if (modAct == 0 && (ctrl || alt)) { clearPageWheel(); break; }

        if (modAct == 4 && !horizWheel) {                      // Page by page: one Page Up / Down per notch
            const int pm = ctrl ? 1 : 4;
            if (pm != g_pageWheelMod) { g_pageWheelAcc = 0; g_pageWheelMod = pm; }
            g_pageWheelAcc += delta;
            int n = g_pageWheelAcc / WHEEL_DELTA; g_pageWheelAcc -= n * WHEEL_DELTA;
            if (g_cfg.reverse) n = -n;
            queueSteps(g_pageSteps, -n);                       // wheel down (negative) = Page Down
            return 1;
        }
        clearPageWheel();

        // Shift+wheel -> horizontal. Mode 1 emits a *vertical* wheel so the app applies
        // its own Shift->horizontal flip: emitting HWHEEL while Shift is physically held
        // makes browsers flip the axis back to vertical. Mode 2 sends a real horizontal
        // wheel, for the apps that ignore Shift entirely.
        bool shiftScroll = shift && g_cfg.shiftHoriz == 1 && !horizWheel && modAct == 0;
        bool shiftForce  = shift && g_cfg.shiftHoriz == 2 && !horizWheel && modAct == 0;
        bool toHoriz = horizWheel || modAct == 3 || shiftForce;
        double step  = stepPx();
        double hMul  = (toHoriz || shiftScroll) ? hMulCfg() : 1.0;

        LONGLONG  now  = nowTicks();
        LONGLONG& last = toHoriz ? g_lastH : g_lastV;
        WheelAccel& burst= toHoriz ? g_burstH : g_burstV;
        double interval = last ? ticksToMs(now - last) : 1e9;
        last = now;

        double boost = wheelBoost(burst, interval, notch, g_cfg.accelAmt / 10.0);

        int dir;   // shift-scroll emits vertical (the app flips it), so it uses the vertical direction
        if (horizWheel)       { dir = (delta > 0) ? 1 : -1; if (g_cfg.reverseH) dir = -dir; }
        else if (modAct == 3 || shiftForce) dir = (delta > 0) ? -1 : 1;   // wheel down = right, like the apps' own flip
        else if (modAct == 5)   dir = (delta > 0) ? 1 : -1;   // zoom direction never follows natural scrolling
        else                  { dir = (delta > 0) ? 1 : -1; if (g_cfg.reverse) dir = -dir; }

        double unit = step * boost * hMul;
        if (modAct == 5) unit *= g_cfg.zoomSpeed / 100.0;
        const bool slow = slowNotch(g_cfg.slowPrecise, modAct, interval);   // "Precision": a slow, deliberate turn
        if (modAct == 1)      unit *= g_cfg.turbo / 10.0;     // Turbo
        else if (modAct == 2 || slow) unit *= g_cfg.precise / 100.0;  // Precise
        // Backlog cap: at most 9 FULL notches of this size owed. Sized from the notch, not
        // this message, or a hi-res wheel's tiny messages would clip the glide to nothing.
        double cap = unit * kMaxNotchStack;

        {   // A notch against a running glide stops it, the way a finger on a trackpad does.
            // A hi-res wheel sends one notch as several messages: the rest of that notch is
            // swallowed too, so the stop doesn't become a small scroll the other way.
            static LONGLONG s_stopAt = 0; static int s_stopDir = 0, s_stopAcc = 0;
            const int sd = delta > 0 ? 1 : -1;
            if (s_stopDir && (sd != s_stopDir || ticksToMs(now - s_stopAt) > 250.0 || s_stopAcc >= WHEEL_DELTA)) s_stopDir = 0;
            if (s_stopDir) { s_stopAcc += delta > 0 ? delta : -delta; return 1; }
            if (g_cfg.stopRev) {
                std::lock_guard<std::mutex> lock(g_mutex);
                const ScrollAxis& ax = toHoriz ? g_axH : g_axV;
                if (g_glideWheel && std::fabs(ax.rem) > unit * 0.25 && ((ax.rem > 0.0) != (dir > 0))) {
                    stopGlideLocked();
                    s_stopDir = sd; s_stopAt = now; s_stopAcc = delta > 0 ? delta : -delta;
                    return 1;
                }
            }
        }

        {
            std::lock_guard<std::mutex> lock(g_mutex);
            // Precise drops to the snappiest curve too: fine placement wants no long tail.
            Curve pc = curveFor(1, 1.0);
            queueScroll(toHoriz ? g_axH : g_axV, dir * unit * notch, cap, 0.0, (modAct == 2 || slow) ? &pc : nullptr);
            g_glideWheel = true; g_glideRoot = ri.root; g_glideMods = mods;
            g_glideZoom = (modAct == 5);
            g_glideWhole.store((ri.excl & 4) != 0);             // "Scroll in whole notches" app
            g_glideKeep = shiftScroll ? 2 : (modAct == 5 ? (mods & 5) : 0);   // Shift-scroll needs Shift, zoom its modifier
        }
        return 1;   // swallow the raw notch
    }
    }
    return PASS;
}
#undef PASS

static void EmitWheel(bool horiz, int amount) {
    INPUT in = {};
    in.type           = INPUT_MOUSE;
    in.mi.dwFlags     = horiz ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
    in.mi.mouseData   = (DWORD)amount;
    in.mi.dwExtraInfo = kInjectTag;
    SendInput(1, &in, sizeof(INPUT));
}

// Keys that live on the extended (E0) scan-code set. Sent without the flag, an arrow is
// the NUMPAD arrow, which types a digit while NumLock is on — Ctrl+Win+Left for
// "Desktop left" became Ctrl+Win+4.
static bool isExtendedVk(WORD vk) {
    switch (vk) {
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_HOME: case VK_END:
    case VK_PRIOR: case VK_NEXT: case VK_INSERT: case VK_DELETE: case VK_LWIN: case VK_RWIN:
    case VK_VOLUME_MUTE: case VK_VOLUME_DOWN: case VK_VOLUME_UP:
    case VK_MEDIA_NEXT_TRACK: case VK_MEDIA_PREV_TRACK: case VK_MEDIA_STOP: case VK_MEDIA_PLAY_PAUSE:
    case VK_RCONTROL: case VK_RMENU: case VK_APPS: case VK_DIVIDE: case VK_SNAPSHOT:
        return true;
    }
    return false;
}
static void SendKey(WORD vk, bool up) {
    INPUT in = {};
    in.type    = INPUT_KEYBOARD;
    in.ki.wVk  = vk;
    in.ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    in.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (isExtendedVk(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
    in.ki.dwExtraInfo = kInjectTag;
    SendInput(1, &in, sizeof(INPUT));
}
static void MouseClick(DWORD flag) {
    INPUT in = {};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags     = flag;
    in.mi.dwExtraInfo = kInjectTag;
    SendInput(1, &in, sizeof(INPUT));
}

// Turn a modifier+click into a selection: word (double-click), line (triple),
// or word+copy. The held modifiers are released after the first button-down so
// the synthetic clicks land as plain clicks (and Alt can't open the window menu).
static void PerformGesture(int type) {
    bool shift = GetAsyncKeyState(VK_SHIFT) & 0x8000;
    bool alt   = GetAsyncKeyState(VK_MENU)  & 0x8000;
    int clicks = (type == 2) ? 3 : 2;

    MouseClick(MOUSEEVENTF_LEFTDOWN);
    if (shift) SendKey(VK_SHIFT, true);
    if (alt)   SendKey(VK_MENU, true);
    MouseClick(MOUSEEVENTF_LEFTUP);
    for (int i = 1; i < clicks; i++) { MouseClick(MOUSEEVENTF_LEFTDOWN); MouseClick(MOUSEEVENTF_LEFTUP); }

    if (type == 3) {   // select word, then copy
        SendKey(VK_CONTROL, false); SendKey('C', false);
        SendKey('C', true);         SendKey(VK_CONTROL, true);
    }
}

static void MouseX(DWORD flag, int xb) {
    INPUT in = {};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = flag; in.mi.mouseData = (DWORD)xb; in.mi.dwExtraInfo = kInjectTag;
    SendInput(1, &in, sizeof(INPUT));
}
// Mouse-button actions (1 Middle · 4 Back · 5 Forward) as separate down/up, so a
// Hold gesture can press on hold-fire and release on button-up (behave like really
// holding that button, not just clicking it).
static bool isMouseBtnAction(int a) { return a == 1 || a == 4 || a == 5; }
static void MouseBtnDown(int a) {
    if (a == 1) MouseClick(MOUSEEVENTF_MIDDLEDOWN);
    else if (a == 4) MouseX(MOUSEEVENTF_XDOWN, XBUTTON1);
    else if (a == 5) MouseX(MOUSEEVENTF_XDOWN, XBUTTON2);
}
static void MouseBtnUp(int a) {
    if (a == 1) MouseClick(MOUSEEVENTF_MIDDLEUP);
    else if (a == 4) MouseX(MOUSEEVENTF_XUP, XBUTTON1);
    else if (a == 5) MouseX(MOUSEEVENTF_XUP, XBUTTON2);
}
static void PerformButtonAction(int a) {   // mouse / clipboard actions (see kButtonActions)
    switch (a) {
    case 1: MouseClick(MOUSEEVENTF_MIDDLEDOWN); MouseClick(MOUSEEVENTF_MIDDLEUP); break;
    case 2: SendKey(VK_CONTROL, false); SendKey('C', false); SendKey('C', true); SendKey(VK_CONTROL, true); break;
    case 3: SendKey(VK_CONTROL, false); SendKey('V', false); SendKey('V', true); SendKey(VK_CONTROL, true); break;
    case 4: MouseX(MOUSEEVENTF_XDOWN, XBUTTON1); MouseX(MOUSEEVENTF_XUP, XBUTTON1); break;
    case 5: MouseX(MOUSEEVENTF_XDOWN, XBUTTON2); MouseX(MOUSEEVENTF_XUP, XBUTTON2); break;
    case ACT_NATIVE_LEFT:  MouseClick(MOUSEEVENTF_LEFTDOWN);  MouseClick(MOUSEEVENTF_LEFTUP);  break;
    case ACT_NATIVE_RIGHT: MouseClick(MOUSEEVENTF_RIGHTDOWN); MouseClick(MOUSEEVENTF_RIGHTUP); break;
    }
}
static void PerformKeyCombo(int c) {       // packed (mods<<8)|vk
    if (!c) return;
    int vk = c & 0xFF, mods = c >> 8;
    if (mods & 1) SendKey(VK_CONTROL, false);
    if (mods & 2) SendKey(VK_SHIFT, false);
    if (mods & 4) SendKey(VK_MENU, false);
    if (mods & 8) SendKey(VK_LWIN, false);
    SendKey((WORD)vk, false); SendKey((WORD)vk, true);
    if (mods & 8) SendKey(VK_LWIN, true);
    if (mods & 4) SendKey(VK_MENU, true);
    if (mods & 2) SendKey(VK_SHIFT, true);
    if (mods & 1) SendKey(VK_CONTROL, true);
}
static void TapKey(WORD vk) { SendKey(vk, false); SendKey(vk, true); }   // media / volume keys
static void Chord(int mods, WORD vk) { PerformKeyCombo((mods << 8) | vk); }   // mods: 1 Ctrl 2 Shift 4 Alt 8 Win

// The top-level window under the cursor, unless it is the desktop or the taskbar —
// minimizing or closing those is never what a mouse button meant (closing Progman
// opens the shut-down dialog).
static HWND windowUnderCursor() {
    POINT pt; GetCursorPos(&pt);
    HWND w = WindowFromPoint(pt);
    if (!w) return nullptr;
    HWND root = GetAncestor(w, GA_ROOT);
    wchar_t cls[64] = {}; GetClassNameW(root, cls, 63);
    if (!lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW") || !lstrcmpW(cls, L"Shell_TrayWnd")
        || !lstrcmpW(cls, L"Shell_SecondaryTrayWnd")) return nullptr;
    return root;
}

// Zoom one step in the app under the cursor: Ctrl + one wheel notch is the zoom every
// browser, editor and viewer understands, unlike Ctrl+= / Ctrl+- which vary by layout.
static void ZoomStep(int delta) { SendKey(VK_CONTROL, false); EmitWheel(false, delta); SendKey(VK_CONTROL, true); }

// "Open program or URL": a quoted program path may be followed by arguments. Runs on a
// throwaway thread because ShellExecute can block (COM, network paths, UAC prompts) and
// the caller is the time-critical animation thread.
static void OpenTarget(const std::wstring& t) {
    if (t.empty()) return;
    std::thread([t]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        std::wstring file = t, args;
        if (t[0] == L'"') {
            size_t q = t.find(L'"', 1);
            if (q != std::wstring::npos) {
                file = t.substr(1, q - 1);
                args = t.substr(q + 1);
                size_t a = args.find_first_not_of(L' ');
                args = (a == std::wstring::npos) ? L"" : args.substr(a);
            }
        }
        ShellExecuteW(nullptr, L"open", file.c_str(), args.empty() ? nullptr : args.c_str(), nullptr, SW_SHOWNORMAL);
        CoUninitialize();
    }).detach();
}

// A notification from any thread: the control thread hands it to EngineEvents::notify.
static void Notify(const std::wstring& text) {
    if (!g_wnd) return;
    auto* t = new std::wstring(text);
    if (!PostMessageW(g_wnd, WM_APP_NOTIFY, 0, (LPARAM)t)) delete t;
}
// COM actions (audio endpoints, WMI) run on a throwaway worker: they can take a few
// hundred ms and the caller is the animation thread.
template <class F> static void comWorker(F fn) {
    std::thread([fn]() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        fn();
        CoUninitialize();
    }).detach();
}
// Brightness steps coalesce: DDC/CI needs ~50 ms per call, so a fast spin queues steps
// and one worker drains them instead of a thread per notch.
static std::atomic<int>  g_brightSteps{0};
static std::atomic<bool> g_brightBusy{false};
static void QueueBrightness(int steps) {
    if (!steps) return;
    g_brightSteps.fetch_add(steps);
    if (g_brightBusy.exchange(true)) return;
    comWorker([]() {
        int last = -2;
        for (;;) {
            int n = g_brightSteps.exchange(0);
            if (!n) {
                g_brightBusy.store(false);
                if (!g_brightSteps.load() || g_brightBusy.exchange(true)) break;   // a step slipped in: keep going
                continue;
            }
            last = SysBrightnessStep(n * 10);
            if (last < 0) { g_brightSteps.store(0); g_brightBusy.store(false); break; }
        }
        if (last == -1) Notify(L"This screen doesn't let apps change its brightness");
    });
}

// Sticky precision ("Precision mode on / off"): the slow pointer of the Precision drag,
// without holding a button. Animation thread; restored on exit and by the crash handler.
static void TogglePrecision() {
    if (int sp = g_precToggleSaved.exchange(0)) {
        SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)sp, 0);
        Notify(L"Precision mode off");
        return;
    }
    int sp = 10; SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &sp, 0);
    int slow = (int)(sp * kPrecisionFactor + 0.5); if (slow < 1) slow = 1;
    g_precToggleSaved.store(sp);
    SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)slow, 0);
    Notify(L"Precision mode on");
}


// ---- macros ------------------------------------------------------------------
// A macro is a list of steps separated by commas or semicolons (outside quotes):
//   ctrl+shift+t   enter   f5   win+d   a   (keys and shortcuts)
//   "some text"    type "some text"     (typed as is)
//   wait 200       200ms                (pause)
//   click  right click  middle click  double click  back  forward
//   open <program or URL>   run <command>
// It runs on its own thread so waits never stall scrolling; one macro at a time.
static WORD vkFromName(const std::wstring& n) {
    static const struct { const wchar_t* n; WORD vk; } kKeys[] = {
        { L"enter", VK_RETURN }, { L"return", VK_RETURN }, { L"tab", VK_TAB }, { L"esc", VK_ESCAPE }, { L"escape", VK_ESCAPE },
        { L"space", VK_SPACE }, { L"backspace", VK_BACK }, { L"delete", VK_DELETE }, { L"del", VK_DELETE },
        { L"insert", VK_INSERT }, { L"ins", VK_INSERT }, { L"home", VK_HOME }, { L"end", VK_END },
        { L"pgup", VK_PRIOR }, { L"pageup", VK_PRIOR }, { L"pgdn", VK_NEXT }, { L"pagedown", VK_NEXT },
        { L"up", VK_UP }, { L"down", VK_DOWN }, { L"left", VK_LEFT }, { L"right", VK_RIGHT },
        { L"printscreen", VK_SNAPSHOT }, { L"prtsc", VK_SNAPSHOT }, { L"menu", VK_APPS }, { L"capslock", VK_CAPITAL },
        { L"volumeup", VK_VOLUME_UP }, { L"volumedown", VK_VOLUME_DOWN }, { L"mute", VK_VOLUME_MUTE },
        { L"playpause", VK_MEDIA_PLAY_PAUSE }, { L"nexttrack", VK_MEDIA_NEXT_TRACK }, { L"prevtrack", VK_MEDIA_PREV_TRACK },
        { L"ctrl", VK_CONTROL }, { L"control", VK_CONTROL }, { L"shift", VK_SHIFT }, { L"alt", VK_MENU }, { L"win", VK_LWIN },
    };
    for (auto& k : kKeys) if (!_wcsicmp(n.c_str(), k.n)) return k.vk;
    if ((n[0] == L'f' || n[0] == L'F') && n.size() >= 2 && n.size() <= 3 && iswdigit(n[1])) {
        int f = _wtoi(n.c_str() + 1); if (f >= 1 && f <= 24) return (WORD)(VK_F1 + f - 1);
    }
    if (n.size() == 1) {
        wchar_t c = n[0];
        if (c >= L'a' && c <= L'z') return (WORD)(c - L'a' + 'A');
        if ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) return (WORD)c;
        SHORT v = VkKeyScanW(c); if (v != -1) return (WORD)(v & 0xFF);
    }
    return 0;
}
static std::wstring trimWs(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}
static std::vector<std::wstring> splitSteps(const std::wstring& m) {
    std::vector<std::wstring> out; std::wstring cur; bool q = false;
    for (wchar_t c : m) {
        if (c == L'"') q = !q;
        if (!q && (c == L',' || c == L';' || c == L'\n')) { out.push_back(trimWs(cur)); cur.clear(); continue; }
        cur += c;
    }
    out.push_back(trimWs(cur));
    return out;
}
static void TypeText(const std::wstring& s);
static void OpenTarget(const std::wstring& t);
static void MouseClick(DWORD flag);
static void MouseX(DWORD flag, int xb);
static std::atomic<bool> g_macroBusy{false};
static void RunMacro(const std::wstring& text) {
    if (g_macroBusy.exchange(true)) return;
    std::thread([text]() {
        for (const std::wstring& st : splitSteps(text)) {
            if (st.empty()) continue;
            std::wstring lo = st; for (auto& c : lo) c = (wchar_t)towlower(c);
            auto unq = [](std::wstring t) { t = trimWs(t); if (t.size() >= 2 && t.front() == L'"' && t.back() == L'"') t = t.substr(1, t.size() - 2); return t; };
            if (st[0] == L'"') { TypeText(unq(st)); continue; }
            if (!lo.compare(0, 5, L"type ")) { TypeText(unq(st.substr(5))); continue; }
            if (!lo.compare(0, 5, L"wait ") || (lo.size() > 2 && !lo.compare(lo.size() - 2, 2, L"ms") && iswdigit(lo[0]))) {
                int ms = _wtoi(lo.c_str() + (iswdigit(lo[0]) ? 0 : 5));
                if (ms > 0) Sleep(ms > 60000 ? 60000 : ms);
                continue;
            }
            if (!lo.compare(0, 5, L"open ")) { OpenTarget(trimWs(st.substr(5))); continue; }
            if (!lo.compare(0, 4, L"run "))  { SysRunHidden(trimWs(st.substr(4))); continue; }
            if (lo == L"click" || lo == L"left click")  { MouseClick(MOUSEEVENTF_LEFTDOWN); MouseClick(MOUSEEVENTF_LEFTUP); continue; }
            if (lo == L"double click") { for (int i = 0; i < 2; i++) { MouseClick(MOUSEEVENTF_LEFTDOWN); MouseClick(MOUSEEVENTF_LEFTUP); } continue; }
            if (lo == L"right click" || lo == L"rightclick") { MouseClick(MOUSEEVENTF_RIGHTDOWN); MouseClick(MOUSEEVENTF_RIGHTUP); continue; }
            if (lo == L"middle click" || lo == L"middleclick") { MouseClick(MOUSEEVENTF_MIDDLEDOWN); MouseClick(MOUSEEVENTF_MIDDLEUP); continue; }
            if (lo == L"back")    { MouseX(MOUSEEVENTF_XDOWN, XBUTTON1); MouseX(MOUSEEVENTF_XUP, XBUTTON1); continue; }
            if (lo == L"forward") { MouseX(MOUSEEVENTF_XDOWN, XBUTTON2); MouseX(MOUSEEVENTF_XUP, XBUTTON2); continue; }
            // A key or a shortcut: every part but the last is held while the last is tapped.
            std::vector<WORD> keys; size_t p0 = 0; bool bad = false;
            while (p0 <= lo.size()) {
                size_t pl = lo.find(L'+', p0 + (p0 < lo.size() && lo[p0] == L'+' ? 1 : 0));
                std::wstring part = trimWs(lo.substr(p0, pl == std::wstring::npos ? std::wstring::npos : pl - p0));
                WORD vk = part.empty() ? 0 : vkFromName(part);
                if (!vk) { bad = true; break; }
                keys.push_back(vk);
                if (pl == std::wstring::npos) break;
                p0 = pl + 1;
            }
            if (bad || keys.empty()) continue;   // unknown step: skip it rather than guess
            for (WORD k : keys) SendKey(k, false);
            for (size_t i = keys.size(); i-- > 0;) SendKey(keys[i], true);
            Sleep(15);                            // let the target app process the shortcut
        }
        g_macroBusy.store(false);
    }).detach();
}

// System actions shared by buttons, gestures, tilt and Click + Scroll (kButtonActions
// indices; 102 / 103 are internal next / previous tab). Animation thread only.
static void PerformSystemAction(int a) {
    switch (a) {
    case 14: TapKey(VK_VOLUME_UP); break;
    case 15: TapKey(VK_VOLUME_DOWN); break;
    case 16: TapKey(VK_VOLUME_MUTE); break;
    case 17: TapKey(VK_MEDIA_PLAY_PAUSE); break;
    case 18: TapKey(VK_MEDIA_NEXT_TRACK); break;
    case 19: TapKey(VK_MEDIA_PREV_TRACK); break;
    case 20: Chord(8, VK_TAB); break;                          // Task View
    case 21: Chord(8, 'D'); break;                             // Show desktop
    case 22: Chord(1 | 8, VK_LEFT); break;                     // Desktop left
    case 23: Chord(1 | 8, VK_RIGHT); break;                    // Desktop right
    case 24: Chord(4, VK_TAB); break;                          // Alt+Tab tapped once = the last app
    case 25: Chord(1, 'W'); break;                             // Close tab
    case 26: Chord(1 | 2, 'T'); break;                         // Reopen closed tab
    case 27: Chord(1, 'T'); break;                             // New tab
    case 28: TapKey(VK_F5); break;                             // Refresh
    case 29: if (HWND w = windowUnderCursor()) ShowWindowAsync(w, SW_MINIMIZE); break;
    case 30: if (HWND w = windowUnderCursor()) ShowWindowAsync(w, IsZoomed(w) ? SW_RESTORE : SW_MAXIMIZE); break;
    case 31: Chord(2 | 8, 'S'); break;                         // Snipping (Win+Shift+S)
    case 32: LockWorkStation(); break;
    case 33: Chord(1, 'X'); break;                             // Cut
    case 34: Chord(1, 'Z'); break;                             // Undo
    case 35: Chord(1, 'Y'); break;                             // Redo
    case 36: Chord(1, 'A'); break;                             // Select all
    case 37: ZoomStep(WHEEL_DELTA); break;                     // Zoom in
    case 38: ZoomStep(-WHEEL_DELTA); break;                    // Zoom out
    case 39: if (HWND w = windowUnderCursor()) PostMessageW(w, WM_SYSCOMMAND, SC_CLOSE, 0); break;
    case 40: Chord(8, 'V'); break;                             // Clipboard history
    case 41: Chord(8, VK_OEM_PERIOD); break;                   // Emoji panel
    case 42: Chord(8, VK_LEFT); break;                         // Snap left
    case 43: Chord(8, VK_RIGHT); break;                        // Snap right
    case 44: Chord(2 | 8, VK_RIGHT); break;                    // Move to next monitor
    case 45: TapKey(VK_LWIN); break;                           // Start menu
    case 46: Chord(8, 'N'); break;                             // Notifications (Windows 11; Win+A on 10)
    case 47: TapKey(VK_PRIOR); break;
    case 48: TapKey(VK_NEXT); break;
    case 49: TapKey(VK_HOME); break;
    case 50: TapKey(VK_END); break;
    case 51: TapKey(VK_UP); break;
    case 52: TapKey(VK_DOWN); break;
    case 53: TapKey(VK_LEFT); break;
    case 54: TapKey(VK_RIGHT); break;
    case ACT_SPEEDCYCLE: if (g_wnd) PostMessageW(g_wnd, WM_APP_SPEEDCYC, 0, 0); break;
    case ACT_FIND:
        g_findReq.store(true);
        g_bigUntil.store(nowTicks() + (LONGLONG)kShakeHoldMs * 3 / 2 * g_qpcFreq / 1000);
        wakeFx();
        break;
    case ACT_PRECISION: TogglePrecision(); break;
    case ACT_PAUSE: if (g_wnd) PostMessageW(g_wnd, WM_APP_TOGGLE, 0, 0); break;
    case ACT_STOPSCROLL: { std::lock_guard<std::mutex> lock(g_mutex); stopAxis(g_axV); stopAxis(g_axH); g_glideWheel = false; g_glideZoom = false; g_glideWhole.store(false); g_glideKeep = 0; g_glideRoot = nullptr; g_clearAcc.store(true); } break;
    case ACT_MICMUTE:
        comWorker([]() { int r = SysToggleMicMute(); Notify(r == 1 ? L"Microphone muted" : r == 0 ? L"Microphone on" : L"No microphone found"); });
        break;
    case ACT_AUDIOOUT:
        comWorker([]() { std::wstring n = SysNextAudioOutput(); Notify(n.empty() ? L"No other sound output to switch to" : L"Sound output: " + n); });
        break;
    case ACT_BRIGHTUP: QueueBrightness(1); break;
    case ACT_BRIGHTDN: QueueBrightness(-1); break;
    case ACT_AUTOCLICK: g_autoClickLatch.store(!g_autoClickLatch.load()); g_autoClickNext = 0; break;
    case 102: Chord(1, VK_TAB); break;                         // next tab
    case 103: Chord(1 | 2, VK_TAB); break;                     // previous tab
    }
}

static void TypeText(const std::wstring& s) {   // type a string via Unicode key events
    for (wchar_t c : s) {
        INPUT in[2] = {};
        in[0].type = INPUT_KEYBOARD; in[0].ki.wScan = c; in[0].ki.dwFlags = KEYEVENTF_UNICODE; in[0].ki.dwExtraInfo = kInjectTag;
        in[1] = in[0]; in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
    }
}
// Run a resolved button action (on the animation thread).
static void performAct(int action, int combo, const std::wstring& text) {
    if (action == ACT_SHORTCUT) PerformKeyCombo(combo);
    else if (action == ACT_TEXT) TypeText(text);
    else if (action == ACT_OPEN) OpenTarget(text);
    else if (action == ACT_RUN) { std::wstring t = text; std::thread([t]() { SysRunHidden(t); }).detach(); }
    else if (action == ACT_MACRO) RunMacro(text);
    else if (actIsModifier(action)) TapKey((WORD)modVk(action));   // a tap (Double/Triple); Click/Hold keep it held
    else if (action == 6) {}                                        // None
    else if ((action >= 1 && action <= 5) || action == ACT_NATIVE_LEFT || action == ACT_NATIVE_RIGHT) PerformButtonAction(action);
    else PerformSystemAction(action);
}
// Queue an action from the hook for the animation thread (FIFO).
static void fireAct(int action, int combo, const std::wstring& text) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_actQ.size() < 64) g_actQ.push_back({ action, combo, text });
    }
    g_actReady.store(true);
    wakeAnim();
}

// Exact refresh rate of the display whose GDI name is `gdiName` (\\.\DISPLAY1), from
// the active display paths. A 59.94 Hz panel reports 60000/1001 here, where
// dmDisplayFrequency says 59 or 60, and pacing 0.1% off the panel beats against it every
// few seconds. 0 = not found (the caller falls back to dmDisplayFrequency).
static double ExactRefreshHz(const wchar_t* gdiName) {
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    LONG r = ERROR_INSUFFICIENT_BUFFER;
    for (int tries = 0; tries < 3 && r == ERROR_INSUFFICIENT_BUFFER; tries++) {   // the topology can change between the two calls
        UINT32 np = 0, nm = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS || !np) return 0.0;
        paths.resize(np); modes.resize(nm);
        r = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr);
        if (r == ERROR_SUCCESS) paths.resize(np);
    }
    if (r != ERROR_SUCCESS) return 0.0;
    for (const auto& path : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src = {};
        src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src.header.size = sizeof(src);
        src.header.adapterId = path.sourceInfo.adapterId;
        src.header.id = path.sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS || lstrcmpiW(src.viewGdiDeviceName, gdiName)) continue;
        double hz = smooly::rationalHz(path.targetInfo.refreshRate.Numerator, path.targetInfo.refreshRate.Denominator);
        if (hz > 1.0) return hz;
    }
    return 0.0;
}

// Refresh rate of the monitor under the cursor, clamped to [60, 240] Hz. Each pacing
// thread owns one RefreshProbe: the anim and pointer-effects loops both ask, and one
// set of shared statics was a data race between them. A probe answers from its cache
// until the cursor reaches another monitor or the displays change, so asking every
// frame costs a GetCursorPos and a MonitorFromPoint.
struct RefreshProbe {
    HMONITOR mon = nullptr;
    int gen = -1;
    double hz = kFrameHz;
    struct Seen { HMONITOR mon; double hz; } seen[8] = {};   // per-monitor answers for display generation `gen`
    int nSeen = 0;
};
static double RefreshHzUnderCursor(RefreshProbe& p) {
    POINT pt;
    if (!GetCursorPos(&pt)) return p.hz;
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    const int gen = g_displayGen.load();
    if (mon == p.mon && gen == p.gen) return p.hz;
    if (gen != p.gen) { p.gen = gen; p.nSeen = 0; }
    p.mon = mon;
    for (int i = 0; i < p.nSeen; i++)
        if (p.seen[i].mon == mon) return p.hz = p.seen[i].hz;
    double hz = 0.0;
    MONITORINFOEXW mi; mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        hz = ExactRefreshHz(mi.szDevice);
        if (!(hz > 1.0)) {
            DEVMODEW dm = {}; dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
                hz = (double)dm.dmDisplayFrequency;      // 0 / 1 mean "hardware default": keep 120
        }
    }
    hz = smooly::frameHz(hz, kFrameHz);
    if (p.nSeen < 8) p.seen[p.nSeen++] = { mon, hz };
    return p.hz = hz;
}

// Whole-notch detection. Some apps (old Java, VB6, many hand-rolled Win32 controls) move
// a full notch for EVERY wheel message, however small, so a smoothed notch sent as a
// dozen messages flies a dozen notches. Where the window has a standard scroll bar we can
// see it: compare how far it moved with how far it should have. Anim thread only.
struct NotchProbe { bool on = false; HWND w = nullptr, root = nullptr; int pos0 = 0, msgs = 0; double units = 0.0; };
static NotchProbe g_probe;
static bool g_rotOn = false;   // anim: a Rotate touch is down
static POINT g_rotC = {}, g_rotSaved = {};   // anim: its centre, and where the pointer was before it
static double g_rotAng = 0.0;                // anim: its current angle
static bool scrollPos(HWND w, SCROLLINFO& si) {
    si = {}; si.cbSize = sizeof(si); si.fMask = SIF_ALL;
    return GetScrollInfo(w, SB_VERT, &si) && si.nPage > 0 && si.nMax - si.nMin + 1 > (int)si.nPage;
}
static void probeStart() {
    g_probe = NotchProbe{}; g_probe.on = true;
    POINT pt; GetCursorPos(&pt);
    HWND h = WindowFromPoint(pt);
    g_probe.root = h ? GetAncestor(h, GA_ROOT) : nullptr;
    for (HWND x = h; x; x = GetParent(x)) {
        SCROLLINFO si;
        if ((GetWindowLongPtrW(x, GWL_STYLE) & WS_VSCROLL) && scrollPos(x, si)) { g_probe.w = x; g_probe.pos0 = si.nPos; break; }
        if (x == g_probe.root) break;
    }
}
static void probeEnd() {
    NotchProbe pr = g_probe; g_probe = NotchProbe{};
    SCROLLINFO si;
    if (!pr.w || !IsWindow(pr.w) || !scrollPos(pr.w, si) || pr.msgs < 6) return;
    UINT lines = 3; SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    if (lines == 0 || lines == WHEEL_PAGESCROLL) return;
    int maxPos = si.nMax - (int)si.nPage + 1;
    if (si.nPos <= si.nMin || si.nPos >= maxPos) return;             // ran into an end: proves nothing
    double obs = std::fabs((double)(si.nPos - pr.pos0));
    double expect = pr.units / WHEEL_DELTA * lines, perMsg = (double)pr.msgs * lines;
    static HWND sRoot = nullptr; static int sHits = 0;
    if (obs >= 3.0 * expect + 2.0 && obs >= 0.75 * perMsg && obs <= 1.35 * perMsg) {
        if (pr.root != sRoot) { sRoot = pr.root; sHits = 0; }
        if (++sHits == 2 && g_wnd) PostMessageW(g_wnd, WM_APP_WHOLE, 0, (LPARAM)pr.root);   // twice in a row: suggest it
    }
}

static void AnimationLoop() {
    // Evenly spaced synthetic events are what "smooth" means to the eye: raise the
    // priority so paints/IO can't preempt a frame, and pace with a high-resolution
    // waitable timer (sub-ms, Win10 1803+) instead of sleep_for (~1ms overshoot,
    // which ran the old loop at ~105Hz instead of 120).
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
    HANDLE hrTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    // The 1 ms system tick is only for the fallback wait: held for the whole session it
    // keeps the CPU from its deep idle states while nothing scrolls (laptop battery).
    const bool coarseTimer = hrTimer == nullptr;
    if (coarseTimer) timeBeginPeriod(1);
    // Pace to the refresh rate of the screen the cursor is on: a fixed 120 Hz beats
    // against a 144 / 165 / 240 Hz panel and reads as judder, and on a 60 Hz panel it
    // just makes the app repaint twice per frame for nothing.
    RefreshProbe probe;
    double paceHz = RefreshHzUnderCursor(probe);
    smooly::FramePacer pace;
    pace.setRate((double)g_qpcFreq, paceHz);
    LONGLONG prev = nowTicks();
    // A frame pass integrates the glide and sends wheel output. A pass woken between
    // frames (a click, a shortcut, a button let go while a glide runs) only runs what was
    // queued, so actions never wait for the next frame and wheel output stays on the
    // frame deadlines.
    bool frame = true;
    int  guardN = 0;        // glide guards hit-test every 4th frame

    while (g_running.load()) {
        LONGLONG cur = nowTicks();

        if (int g = g_gesture.exchange(0)) PerformGesture(g);        // click selection gesture
        if (g_actReady.exchange(false)) {                            // queued button actions (FIFO)
            std::deque<PendingAct> batch;
            { std::lock_guard<std::mutex> lock(g_mutex); batch.swap(g_actQ); }
            for (auto& p : batch) performAct(p.action, p.combo, p.text);
        }
        if (int zd = g_zoomDelta.exchange(0)) ZoomStep(zd);            // Click + Scroll / Drag = zoom
        if (int r = g_rawV.exchange(0)) EmitWheel(false, r);           // unsmoothed, reversed notches
        if (int r = g_rawH.exchange(0)) EmitWheel(true, r);
        if (int b = g_btnRelease.exchange(0)) MouseBtnUp(b);           // let go of a button a Hold kept down
        if (g_maskKey.exchange(false)) { SendKey(0xE8, false); SendKey(0xE8, true); }   // unassigned VK: Alt stays "used"
        if (int b = g_brightQ.exchange(0)) QueueBrightness(b);
        if (int u = g_undoSteps.load()) {                              // Click + Scroll undo / redo
            int one = u > 0 ? 1 : -1; g_undoSteps.fetch_sub(one);
            Chord(1, one > 0 ? 'Z' : 'Y');
        }
        if (g_customReady.load()) {
            WheelActions::Action a;
            { std::lock_guard<std::mutex> lock(g_mutex);
              a = g_customWheel.pop();
              g_customReady.store(!g_customWheel.empty()); }
            performAct(a.action, a.combo, a.text);
        }
        if (g_appSwHasEvs.load()) {                                    // Click + Scroll app switcher FIFO
            int ev = 0; bool have = false;
            {
                std::lock_guard<std::mutex> lock(g_appSwMx);
                if (!g_appSwEvs.empty()) {
                    ev = g_appSwEvs.front(); g_appSwEvs.pop_front(); have = true;
                }
                g_appSwHasEvs.store(!g_appSwEvs.empty());
            }
            if (have) {
                if (ev != 0) {
                    if (!g_appSwAlt) { SendKey(VK_MENU, false); g_appSwAlt = true; }
                    if (ev > 0) TapKey(VK_TAB); else { SendKey(VK_SHIFT, false); TapKey(VK_TAB); SendKey(VK_SHIFT, true); }
                } else {
                    if (g_appSwAlt) { SendKey(VK_MENU, true); g_appSwAlt = false; }
                }
            }
        }
        {   // Auto-click: left clicks at the chosen rate while held or latched.
            if (g_autoClickHeld.load() || g_autoClickLatch.load()) {
                if (cur >= g_autoClickNext) {
                    MouseClick(MOUSEEVENTF_LEFTDOWN); MouseClick(MOUSEEVENTF_LEFTUP);
                    g_autoClickNext = cur + g_qpcFreq / kAutoClickHz[clampIdx(g_cfg.autoClickHz, 4, 1)];
                }
            } else g_autoClickNext = 0;
        }
        if (int tc = g_tiltCmd.exchange(0)) {                         // tilt wheel used as buttons
            if (tc == 4 || tc == 5) PerformButtonAction(tc); else PerformSystemAction(tc);
        }
        // Step queues (Click + Scroll / Drag volume, tabs, desktops): drain a few per frame
        // so a fast spin can't fire a burst of 20 desktop switches in one go.
        if (int v = g_volSteps.exchange(0)) {
            int n = v > 0 ? v : -v; if (n > 10) n = 10;
            for (int i = 0; i < n; i++) TapKey(v > 0 ? VK_VOLUME_UP : VK_VOLUME_DOWN);
        }
        if (int pg = g_pageSteps.load()) {
            int one = pg > 0 ? 1 : -1; g_pageSteps.fetch_sub(one);
            TapKey(one > 0 ? VK_NEXT : VK_PRIOR);
        }
        if (int t = g_tabSteps.load()) {
            int one = t > 0 ? 1 : -1; g_tabSteps.fetch_sub(one);
            PerformSystemAction(one > 0 ? 102 : 103);
        }
        if (int d = g_deskSteps.load()) {
            int one = d > 0 ? 1 : -1; g_deskSteps.fetch_sub(one);
            PerformSystemAction(one > 0 ? 23 : 22);
        }
        {   // "Hold Ctrl/Shift/Alt/Win": keep the modifier down exactly while the button is.
            int want = g_modWant.load();
            if (want != g_modApplied) {
                if (g_modApplied) SendKey((WORD)g_modApplied, true);
                if (want) SendKey((WORD)want, false);
                g_modApplied = want;
            }
        }
        // Click + Drag = pan/grab now feeds g_axV/g_axH directly (smooth engine below);
        // no separate raw-wheel emit path.
        if (int dc = g_dragCmd.exchange(0)) {                         // Click + Drag = navigate
            if (dc == 1) PerformKeyCombo(((1 | 8) << 8) | VK_LEFT);   // desktop left
            else if (dc == 2) PerformKeyCombo(((1 | 8) << 8) | VK_RIGHT); // desktop right
            else if (dc == 3) PerformKeyCombo((8 << 8) | VK_TAB);     // Task View
            else if (dc == 4) PerformButtonAction(4);                // Back
            else if (dc == 5) PerformButtonAction(5);                // Forward
            else if (dc == 6) PerformButtonAction(21);               // Show desktop
        }
        if (ULONGLONG cd = g_copyDeadline.load())                       // C + drag-select = auto-copy (deferred)
            if (GetTickCount64() >= cd) { g_copyDeadline.store(0); PerformButtonAction(2); }
        if (g_pBtn.load() && !g_pHoldFired.load() && !g_pScrolled.load() && !g_pDragged.load()) {   // hold
            int ha = g_pHoldAction.load();
            bool unclaimed = false;
            if (ha && ticksToMs(cur - g_pDownAt.load()) >= g_pHoldMs.load() && g_pHoldFired.compare_exchange_strong(unclaimed, true)) {
                if (g_cfg.holdPulse) overlay(3);                                           // ring: "Hold fired"
                if (isMouseBtnAction(ha)) { MouseBtnDown(ha); g_holdHeldBtn.store(ha); }  // press & hold until release
                else if (actIsModifier(ha)) g_modWant.store(modVk(ha));                    // held until release
                else if (ha == ACT_AUTOCLICK) g_autoClickHeld.store(true);                 // clicks until release
                else { std::wstring t; { std::lock_guard<std::mutex> lock(g_mutex); t = g_pHoldText; }
                       performAct(ha, g_pHoldCombo.load(), t);                            // one-shot (copy/paste/shortcut/text)
                       if (g_pHoldRep.load()) g_holdRepNext = cur + (LONGLONG)kHoldRepeatMs * 3 * g_qpcFreq / 1000; }
                // Released while that was being set up: the hook found nothing to let go of yet.
                if (!g_pBtn.load()) {
                    if (int hb = g_holdHeldBtn.exchange(0)) MouseBtnUp(hb);         // this thread lets go itself
                    if (actIsModifier(ha)) g_modWant.store(0);
                    if (ha == ACT_AUTOCLICK) g_autoClickHeld.store(false);
                }
            }
        }
        if (g_holdRepNext) {   // "Repeat while held": keep firing a one-shot Hold action
            if (!g_pBtn.load() || !g_pHoldFired.load() || !g_pHoldRep.load() || g_pScrolled.load() || g_pDragged.load()) g_holdRepNext = 0;
            else if (cur >= g_holdRepNext) {
                std::wstring t; { std::lock_guard<std::mutex> lock(g_mutex); t = g_pHoldText; }
                performAct(g_pHoldAction.load(), g_pHoldCombo.load(), t);
                g_holdRepNext = cur + (LONGLONG)kHoldRepeatMs * g_qpcFreq / 1000;
            }
        }
        {   // Deferred click (a level below the button's max — see the click cycle in
            // MouseProc). Claim the action AND its deadline together under the same lock
            // the hook publishes them with: checking then exchanging without the lock let
            // a click arriving in between have its action fired before its own window had
            // elapsed, because the hook supersedes and re-arms as one non-atomic pair.
            int pa = 0, pc = 0; std::wstring t;
            if (g_pendAction.load()) {      // only lock when something is pending
                std::lock_guard<std::mutex> lock(g_mutex);
                if (g_pendAction.load() && cur >= g_pendDeadline.load()) {
                    pa = g_pendAction.exchange(0); pc = g_pendCombo.exchange(0);
                    t = g_pendText; g_pendText.clear();
                }
            }
            if (pa) performAct(pa, pc, t);
        }

        // Between frames nothing moves: motion waits for its deadline (wait below).
        if (frame) {
            double dt = ticksToMs(cur - prev) / 1000.0;
            prev = cur;
            if (dt > 0.1) dt = 0.1;   // clamp scheduler hiccups
            double emitV = 0.0, emitH = 0.0;
            bool scrollBusy, wheelV, wheelH, whole = false, plain = false, zoomGlide = false;
            if (g_clearAcc.exchange(false)) { g_accV = g_accH = 0.0; }
            // Glide guards:
            //   · newly pressed modifier or released keep-modifier stops a wheel glide (including deferred tail);
            //   · moving onto another window stops both wheel glides and released drag inertia.
            // The glide is snapshotted under g_mutex and the Win32 calls (GetAsyncKeyState, the
            // hit test, window lookups) run without it: the hook thread waits on this lock at
            // TIME_CRITICAL and std::mutex has no priority inheritance, so a slow WindowFromPoint
            // here used to stall the next mouse event. The stop then applies only if the glide
            // is still the one that was checked.
            bool checkWheel, checkCoast, stop = false;
            int  gMods, gKeep; HWND gRoot;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                const bool hasScroll = g_axV.rem != 0.0 || g_axH.rem != 0.0;
                checkWheel = g_glideWheel && (hasScroll || g_accV != 0.0 || g_accH != 0.0);
                checkCoast = !g_glideWheel && hasScroll && !g_panActive.load() && !g_autoOn.load() && g_glideRoot != nullptr;
                gMods = g_glideMods; gKeep = g_glideKeep; gRoot = g_glideRoot;
            }
            if (checkWheel) {
                int m = modMask();
                stop = (m & ~gMods) != 0 || (gKeep && (m & gKeep) != gKeep);
            }
            if ((checkWheel || checkCoast) && !stop && ++guardN >= 4) {   // a hit test every 4th frame (~30 Hz) is plenty
                guardN = 0;
                POINT pt; GetCursorPos(&pt);
                HWND w = WindowFromPoint(pt);
                HWND root = w ? GetAncestor(w, GA_ROOT) : nullptr;
                if (gRoot && root && root != gRoot) {
                    // A tooltip, hover card or menu popping up under a parked cursor
                    // is not "moving to another window": only a different app, or
                    // a regular (activatable) window of the same app, stops it.
                    DWORD pa = 0, pb = 0;
                    GetWindowThreadProcessId(gRoot, &pa); GetWindowThreadProcessId(root, &pb);
                    LONG_PTR ex = GetWindowLongPtrW(root, GWL_EXSTYLE);
                    bool transient = (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED)) != 0;
                    stop = (pa != pb) || !transient;
                }
            }
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                double dtMs = dt * 1000.0;
                // A notch queued meanwhile (another window, other modifiers, or a wheel glide
                // replacing a coast) is a new glide the checks above never saw: leave it be.
                if (stop && g_glideWheel == checkWheel && g_glideRoot == gRoot && g_glideMods == gMods && g_glideKeep == gKeep) {
                    stopGlideLocked();
                    g_accV = g_accH = 0.0;
                }
                wheelV = g_axV.glide;
                wheelH = g_axH.glide;
                emitV = stepAxis(g_axV, dtMs);
                emitH = stepAxis(g_axH, dtMs);
                scrollBusy = (g_axV.rem != 0.0) || (g_axH.rem != 0.0);
                whole = g_glideWheel && g_glideWhole.load();
                zoomGlide = g_glideWheel && g_glideZoom;
                plain = g_glideWheel && !g_glideZoom && !g_glideKeep && !whole;
                if (!scrollBusy && g_glideWheel) {
                    g_glideWheel = false; g_glideZoom = false; g_glideWhole.store(false); g_glideKeep = 0;
                }
                if (!scrollBusy && !g_panActive.load()) g_glideRoot = nullptr;
            }
            // Autoscroll: constant speed proportional to how far the (frozen) pointer has been
            // pushed past a small dead zone, like the middle-click autoscroll in browsers but
            // in every app. Down/right of the anchor scrolls down/right.
            if (g_autoOn.load()) {
                auto speed = [](int off) -> double {
                    double a = std::fabs((double)off) - kAutoDeadPx;
                    if (a <= 0.0) return 0.0;
                    const double m = kAutoSpeedMul[clampIdx(g_cfg.autoSpeed, 3, 1)];
                    double v = a * kAutoGain * m; if (v > kAutoMaxVel * m) v = kAutoMaxVel * m;
                    return off > 0 ? v : -v;
                };
                double dtMs = dt * 1000.0;
                emitV -= speed(g_autoY.load()) * dtMs;
                emitH += speed(g_autoX.load()) * dtMs;
            }
            if (emitV != 0.0) {
                g_accV += emitV;
                int w = whole ? (int)(g_accV / WHEEL_DELTA) * WHEEL_DELTA
                      : !wheelV ? (int)g_accV : scrollBusy ? frameUnits(g_accV) : (int)std::lround(g_accV);   // whole-notch apps: 120s only
                g_accV -= w;
                if (w && plain && !g_autoOn.load()) {              // watch for apps that take every message as a notch
                    if (!g_probe.on) probeStart();
                    g_probe.msgs++; g_probe.units += std::fabs((double)w);
                }
                if (w) {
                    // Smooth zoom bound to Alt: the app needs Ctrl to read the wheel as zoom.
                    bool wrap = zoomGlide && !(GetAsyncKeyState(VK_CONTROL) & 0x8000);
                    if (wrap) SendKey(VK_CONTROL, false);
                    EmitWheel(false, w);
                    if (wrap) SendKey(VK_CONTROL, true);
                }
            }
            if (emitH != 0.0) {
                g_accH += emitH;
                int w = whole ? (int)(g_accH / WHEEL_DELTA) * WHEEL_DELTA
                      : !wheelH ? (int)g_accH : scrollBusy ? frameUnits(g_accH) : (int)std::lround(g_accH);
                g_accH -= w;
                if (w) EmitWheel(true, w);
            }
            if (!scrollBusy) {
                if (g_probe.on) probeEnd();
                if (whole) {                                       // the glide ended between notches: round it
                    if (std::fabs(g_accV) >= WHEEL_DELTA / 2) {
                        bool wrap = zoomGlide && !(GetAsyncKeyState(VK_CONTROL) & 0x8000);
                        if (wrap) SendKey(VK_CONTROL, false);
                        EmitWheel(false, g_accV > 0 ? WHEEL_DELTA : -WHEEL_DELTA);
                        if (wrap) SendKey(VK_CONTROL, true);
                    }
                    if (std::fabs(g_accH) >= WHEEL_DELTA / 2) EmitWheel(true,  g_accH > 0 ? WHEEL_DELTA : -WHEEL_DELTA);
                    g_accV = g_accH = 0.0;
                } else if (!g_autoOn.load() && !g_panActive.load()) {
                    // A pan keeps its fraction between moves: a slow drag settles the axis
                    // after every move, and dropping the part below one unit each time
                    // scrolled a slow pan a fraction of its travel, or not at all.
                    g_accV = g_accH = 0.0;
                }
            } else if (!plain && g_probe.on) g_probe = NotchProbe{};

            {   // Rotate: two touch contacts around the press point, turned toward the target
                // angle a few degrees per frame, lifted once nothing new has come for a moment.
                // State is file scope so the loop's exit can lift a touch still down.
                static double target = 0.0;
                static LONGLONG lastAt = 0;
                static bool warned = false;
                if (int q = g_rotQ.exchange(0)) {
                    if (!g_rotOn) {
                        g_rotC = { g_rotCX.load(), g_rotCY.load() }; GetPhysicalCursorPos(&g_rotSaved);
                        g_rotAng = target = 0.0;
                        g_rotOn = touch::Down(g_rotC, 0.0);
                        if (!g_rotOn && !warned) { warned = true; Notify(L"Rotate needs touch input, which this copy of Windows doesn't offer."); }
                    }
                    target += q / 100.0; lastAt = cur;
                }
                if (g_rotOn) {
                    double step = target - g_rotAng;
                    if (step > 6.0) step = 6.0; else if (step < -6.0) step = -6.0;
                    g_rotAng += step;
                    touch::Move(g_rotC, g_rotAng);
                    bool held = g_pBtn.load() && g_pDragAction.load() == 13;
                    if (std::fabs(target - g_rotAng) < 0.01 && !held && ticksToMs(cur - lastAt) > 300.0) {
                        touch::Up(g_rotC, g_rotAng); g_rotOn = false;
                        SetPhysicalCursorPos(g_rotSaved.x, g_rotSaved.y);   // touch input moves the pointer: put it back
                    }
                }
            }

            // Idle park: nothing moving and nothing timed pending -> block on the wake
            // event instead of burning frames forever. No timeout: every producer of the
            // work above signals g_wake (wakeAnim), and so does stop().
            const bool holdPending = g_pBtn.load() && !g_pHoldFired.load() && !g_pScrolled.load() && !g_pDragged.load() && g_pHoldAction.load() != 0;
            bool busy = scrollBusy
                     || holdPending || g_pendAction.load() || g_gesture.load() || g_actReady.load()
                     || g_zoomDelta.load() || g_dragCmd.load() || g_copyDeadline.load()
                     || g_rawV.load() || g_rawH.load() || g_btnRelease.load() || g_maskKey.load() || g_brightQ.load()
                     || g_undoSteps.load() || g_customReady.load() || g_appSwHasEvs.load()
                     || g_autoClickHeld.load() || g_autoClickLatch.load() || g_holdRepNext
                     || g_tiltCmd.load() || g_volSteps.load() || g_tabSteps.load() || g_deskSteps.load() || g_pageSteps.load()
                     || autoMoving() || g_modWant.load() != g_modApplied
                     || g_rotQ.load() || g_rotOn;
            if (!busy) {
                pace.reset();
                WaitForSingleObjectEx(g_wake, INFINITE, FALSE);
                // Whatever woke us runs now, as a frame. Its glide integrates one period
                // from here, so the first wheel event goes out on the wake instead of a
                // near-zero step that emits nothing and then waits out a whole frame.
                const LONGLONG now = nowTicks();
                const double hz = RefreshHzUnderCursor(probe);
                if (hz != paceHz) { paceHz = hz; pace.setRate((double)g_qpcFreq, hz); }
                prev = pace.primedPrev(now);
                frame = true;
                continue;
            }

            // Pace to an *absolute* frame deadline so events go out evenly spaced:
            // sleeping a fixed amount after variable work makes the period drift. The
            // cursor can cross to a screen with another rate mid-glide, so the rate is
            // checked every frame (from the probe's cache unless the monitor changed).
            const double hz = RefreshHzUnderCursor(probe);
            if (hz != paceHz) { paceHz = hz; pace.setRate((double)g_qpcFreq, hz); }
            pace.advance(cur);
        }   // frame

        LONGLONG wait = pace.wait(nowTicks());
        if (wait <= 0) { frame = true; continue; }
        DWORD r;
        if (hrTimer) {
            LARGE_INTEGER due; due.QuadPart = -((wait * 10000000LL) / g_qpcFreq);   // relative, 100ns units
            SetWaitableTimer(hrTimer, &due, 0, nullptr, nullptr, FALSE);
            HANDLE hs[2] = { hrTimer, g_wake };
            r = WaitForMultipleObjectsEx(2, hs, FALSE, 50, FALSE);
            r = (r == WAIT_OBJECT_0 + 1) ? WAIT_OBJECT_0 : WAIT_TIMEOUT;   // woken early, or the frame is due
        } else {
            r = WaitForSingleObjectEx(g_wake, (DWORD)(ticksToMs(wait) + 1.0), FALSE);
        }
        // Woken by g_wake before the deadline: run the queue, then wait out the rest.
        frame = r != WAIT_OBJECT_0 || pace.wait(nowTicks()) <= 0;
    }
    if (int hb = g_holdHeldBtn.exchange(0)) MouseBtnUp(hb);   // don't leave a mouse button stuck down
    if (g_modApplied) { SendKey((WORD)g_modApplied, true); g_modApplied = 0; }   // ...or a modifier key
    if (g_appSwAlt) { SendKey(VK_MENU, true); g_appSwAlt = false; }
    if (g_rotOn) { touch::Up(g_rotC, g_rotAng); g_rotOn = false; SetPhysicalCursorPos(g_rotSaved.x, g_rotSaved.y); }   // ...or a Rotate touch
    if (int sp = g_precToggleSaved.exchange(0)) SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)sp, 0);
    if (hrTimer) CloseHandle(hrTimer);
    if (coarseTimer) timeEndPeriod(1);
}

// ---------------------------------------------------------------- pointer effects
// Shake to locate and the grab hand change the system cursors, which means reading cursor
// files, resampling art and SetSystemCursor calls: a few ms each time. They run here, on
// their own thread, so a frame of smooth scrolling never waits behind them. Parked on
// g_fxWake while nothing is happening; while the zoom moves it paces itself to the screen's
// refresh rate like the scroll loop.
//
// The cursors on screen before an effect are kept (CopyCursor) and put back afterwards,
// instead of reloading the scheme with SPI_SETCURSORS: that reads every cursor file again,
// and its SPIF_SENDCHANGE broadcast makes every window on the desktop handle
// WM_SETTINGCHANGE, a visible hitch in whatever is scrolling.
static HCURSOR g_savedRole[kNumRoles] = {};
static int     g_savedGen = -1;
static void SaveRoles() {
    for (int i = 0; i < kNumRoles; i++) {
        if (g_savedRole[i]) { DestroyCursor(g_savedRole[i]); g_savedRole[i] = nullptr; }
        if (scalable(kThemeRoles[i]))
            g_savedRole[i] = CopyCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(kThemeRoles[i].ocr)));
    }
    g_savedGen = g_themeGen.load();
}
static void RestoreRoles() {
    const int gen = g_themeGen.load();
    const bool fresh = g_savedGen == gen;   // no theme or size change meanwhile
    for (int i = 0; i < kNumRoles; i++) {
        if (!g_savedRole[i]) continue;
        if (fresh) SetSystemCursor(g_savedRole[i], kThemeRoles[i].ocr);   // takes ownership
        else DestroyCursor(g_savedRole[i]);
        g_savedRole[i] = nullptr;
    }
    if (!fresh || g_themeGen.load() != gen) ReassertCursors();   // a theme landed mid-restore: reload it over ours
    g_savedGen = -1;
}

static void PointerFxLoop() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    HANDLE hrTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    smooly::EasedValue zoom; zoom.reset(1.0);
    RefreshProbe probe;   // this thread's own: the anim loop has another
    LONGLONG prev = nowTicks(), nextDue = 0, frameTicks = (LONGLONG)(g_qpcFreq / 60.0);
    while (g_running.load()) {
        const LONGLONG cur = nowTicks();
        const double nowMs = ticksToMs(cur), dt = std::min(0.1, ticksToMs(cur - prev) / 1000.0);
        prev = cur;

        // shake to locate: the zoom follows a bezier curve in time, retargeted from
        // wherever it is when the shake starts or ends, with a motion trail behind the
        // arrow while it moves.
        const double shakeF = std::max(1.0, g_cfg.shakeZoom / 100.0);
        bool wantBig = (g_cfg.shake || g_findReq.load()) && g_bigUntil.load() > cur && !g_grabApplied.load();
        if (!wantBig) g_findReq.store(false);
        if (wantBig) zoom.retarget(shakeF, nowMs, smooly::kShakeGrowMs, smooly::kShakeGrowCurve, shakeF - 1.0);
        else         zoom.retarget(1.0, nowMs, smooly::kShakeShrinkMs, smooly::kShakeShrinkCurve, shakeF - 1.0);
        g_shakeScale = zoom.at(nowMs);
        if (g_shakeScale < 1.0 + 1e-3 && !wantBig) g_shakeScale = 1.0;

        if (g_shakeScale <= 1.0) {
            if (g_cursorBig) {
                RestoreRoles(); FreeShakeBase();
                g_cursorBig = false; g_othersBig = false; g_shakeDrawn.reset(); g_trailHave = false; g_trailVX = g_trailVY = 0.0;
            }
        } else {
            // Pointer velocity (px/s), smoothed. It only feeds the blur, so with the blur
            // off the loop skips it and the cursor read, and the arrow is drawn plain.
            const bool blur = g_cfg.shakeBlur != 0;
            if (blur) {
                POINT pt; GetCursorPos(&pt);
                if (g_trailHave && dt > 0) {
                    double k = 1.0 - std::exp(-dt * 30.0);
                    g_trailVX += ((pt.x - g_trailLast.x) / dt - g_trailVX) * k;
                    g_trailVY += ((pt.y - g_trailLast.y) / dt - g_trailVY) * k;
                }
                g_trailLast = pt; g_trailHave = true;
            } else {
                g_trailHave = false; g_trailVX = g_trailVY = 0.0;
            }

            if (!g_cursorBig) { SaveRoles(); CaptureShakeBase(); g_cursorBig = true; }   // stable base, captured once
            int px = (int)(g_shakeShown[0] * g_shakeScale + 0.5);
            // Trail: as long as the arrow travels in ~25 ms, at most its own width,
            // pointing back where it came from. Quantised (3 px, 15 degrees) so a
            // steady shake doesn't rebuild the cursor for every pixel.
            double speed = blur ? std::hypot(g_trailVX, g_trailVY) : 0.0;
            int len = (int)std::min(speed * 0.025, px * 0.9) / 3 * 3;
            int ang = 0;
            if (len >= 6) ang = ((int)std::lround(std::atan2(g_trailVY, g_trailVX) * 180.0 / 3.14159265 / 15.0) * 15 + 360) % 360;
            else len = 0;
            // At most 60 redraws a second, and no 1 px steps until the zoom settles: each
            // one rebuilds the image and swaps the system cursor, and at 144 or 240 Hz
            // that was a few ms of work every frame for steps too small to see. The loop
            // keeps running frames while the cursor is big, so a skipped change lands on a
            // later frame and the final size is always drawn exactly.
            if (g_shakeArt[0].ok() && g_shakeDrawn.want(px, len, ang, nowMs, zoom.done(nowMs))) {
                g_shakeDrawn.drew(px, len, ang, nowMs);
                if (g_shakeScaledPx != px) { g_shakeScaled = ScaleArt(g_shakeArt[0], px); g_shakeScaledPx = px; }
                double rad = ang * 3.14159265 / 180.0;
                HCURSOR c = len ? CursorWithTrail(g_shakeScaled, -len * std::cos(rad), -len * std::sin(rad))
                                : CursorFromScaled(g_shakeScaled);
                if (c) SetSystemCursorOwned(c, kThemeRoles[0].ocr);
            }
            if (!g_othersBig && g_shakeScale > 1.0 + (shakeF - 1.0) * 0.5) {   // other roles: once each, one per frame
                while (g_shakeNext < kNumRoles && !scalable(kThemeRoles[g_shakeNext])) g_shakeNext++;
                if (g_shakeNext < kNumRoles) {
                    int i = g_shakeNext++;
                    CaptureShakeRole(i);
                    if (g_shakeArt[i].ok())
                        if (HCURSOR c = CursorFromArt(g_shakeArt[i], (int)(g_shakeShown[i] * shakeF + 0.5)))
                            SetSystemCursorOwned(c, kThemeRoles[i].ocr);
                } else {
                    g_othersBig = true;
                }
            }
        }

        // Grab (hand-pan): every cursor becomes a hand while a grab-drag is held, and the
        // cursors from before come back on release. Waits for a shake zoom to finish.
        {
            bool want = g_grabWant.load();
            if (want && !g_grabApplied.load() && !g_cursorBig) { SaveRoles(); ApplyGrabCursor(); g_grabApplied.store(true); }
            else if (!want && g_grabApplied.load())            { RestoreRoles(); g_grabApplied.store(false); }
        }

        const bool busy = g_cursorBig || wantBig || !zoom.done(nowMs) || g_grabWant.load() != g_grabApplied.load();
        if (!busy) {
            // No timeout: everything that starts an effect signals g_fxWake (a shake,
            // Find cursor, a grab starting or ending), and so does stop().
            nextDue = 0;
            WaitForSingleObjectEx(g_fxWake, INFINITE, FALSE);
            prev = nowTicks();
            continue;
        }
        if (nextDue == 0) { frameTicks = (LONGLONG)(g_qpcFreq / RefreshHzUnderCursor(probe)); nextDue = cur + frameTicks; }
        else { nextDue += frameTicks; if (nextDue < cur) nextDue = cur + frameTicks; }
        LONGLONG wait = nextDue - nowTicks();
        if (wait > 0) {
            if (hrTimer) {
                LARGE_INTEGER due; due.QuadPart = -((wait * 10000000LL) / g_qpcFreq);
                SetWaitableTimer(hrTimer, &due, 0, nullptr, nullptr, FALSE);
                HANDLE hs[2] = { hrTimer, g_fxWake };
                WaitForMultipleObjectsEx(2, hs, FALSE, 50, FALSE);
            } else {
                WaitForSingleObjectEx(g_fxWake, (DWORD)std::max(1.0, ticksToMs(wait)), FALSE);
            }
        }
    }
    if (g_grabApplied.load()) { RestoreRoles(); g_grabApplied.store(false); }
    if (g_cursorBig) { FreeShakeBase(); RestoreRoles(); g_cursorBig = false; }
    for (auto& c : g_savedRole) if (c) { DestroyCursor(c); c = nullptr; }
    if (hrTimer) CloseHandle(hrTimer);
}

// ---------------------------------------------------------------- hook thread
// The LL hook lives on its own always-pumping, time-critical thread so GUI work
// (paints, modal loops, config writes) can never delay mouse input. If a hook
// thread ever stalls past LowLevelHooksTimeout, Windows silently stops calling
// the hook and scrolling "randomly" reverts to native — invisible to us — so a
// watchdog timer also re-installs the hook every 2 minutes.
static HANDLE g_hookReady = nullptr;   // signaled once the install attempt finished
static std::atomic<bool> g_hooked{false};   // the mouse hook is installed (status)
// Keyboard hook: track the C key so a C+drag-select can auto-copy, and swallow the 'c'
// character while it's acting as that modifier (left button physically held). Copy on
// select is its only user, so it is installed only while that setting (and smooly) is on:
// otherwise every key press on the machine would detour through this thread for nothing.
LRESULT CALLBACK KbProc(int nc, WPARAM wp, LPARAM lp) {
    if (nc == HC_ACTION) {
        KBDLLHOOKSTRUCT* k = (KBDLLHOOKSTRUCT*)lp;
        if (k->vkCode == 'C' && !(k->flags & LLKHF_INJECTED)) {
            bool up = (wp == WM_KEYUP || wp == WM_SYSKEYUP);
            if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) g_cHeld.store(true);
            else if (up) g_cHeld.store(false);
            // Suppress the 'c' character for the whole time C is used as the copy modifier —
            // from a left press while held (g_cModifierActive) or any moment the left button is
            // physically down — through the eventual C release (so it can't spam 'c' afterwards).
            bool suppress = g_cfg.enabled && g_cfg.gestures && (g_cModifierActive.load() || (GetAsyncKeyState(VK_LBUTTON) & 0x8000));
            // A C whose press reached the app must get its release too, or the app keeps C
            // down (press C, then left-drag, then let go of C during the drag).
            static bool s_downPassed = false;
            if (up) {
                g_cModifierActive.store(false);
                const bool passed = s_downPassed;
                s_downPassed = false;
                if (passed) suppress = false;
            } else if (!suppress) s_downPassed = true;
            if (suppress) return 1;
        }
    }
    return CallNextHookEx(g_kbHook, nc, wp, lp);
}
// Drop a half-finished press. The lock screen, UAC's secure desktop and sleep all
// swallow the button-up our hook was waiting for, which left smooly believing a button
// was still held: Precision kept the pointer slow, a Hold kept a key or button down,
// and every later click of that button was misread. Hook thread only.
static void ResetPress() {
    suppressUp = false; s_pauseUp = 0; s_swallowUp = 0;
    g_autoClickLatch.store(false);
    g_btnWheelAcc = 0; g_btnWheelBtn = 0; g_btnWheelAct = 0;
    g_pageWheelAcc = 0; g_pageWheelMod = 0;
    g_lastClickBtn = 0; g_lastClickMods = 0; g_lastClickWith = 0; g_clickLevel = 0;
    g_curveReset.store(true);
    g_panActive.store(false);
    if (g_appSwBtn.exchange(0) || g_appSwHasEvs.load()) {
        std::lock_guard<std::mutex> lock(g_appSwMx);
        g_appSwEvs.clear(); g_appSwEvs.push_back(0); g_appSwHasEvs.store(true);
    }
    g_wdAlt = false; g_wd.w = nullptr;
    if (!g_pBtn.exchange(0)) { wakeAnim(); return; }
    g_pHasMap = false;
    g_pPressFired.store(false);
    dropPressEffects();
    { std::lock_guard<std::mutex> lock(g_mutex); g_pendAction.store(0); g_pendDeadline.store(0); g_pendText.clear(); }
    wakeAnim();
}
static bool kbHookWanted() { return g_cfg.enabled && g_cfg.gestures; }
static void SyncKbHook(HINSTANCE hInst) {   // hook thread
    const bool want = kbHookWanted();
    if (want && !g_kbHook) g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, KbProc, hInst, 0);
    else if (!want && g_kbHook) {
        UnhookWindowsHookEx(g_kbHook); g_kbHook = nullptr;
        g_cHeld.store(false); g_cModifierActive.store(false);   // no key-up will arrive to clear them
    }
    g_kbHooked.store(g_kbHook != nullptr);
}
static void HookThread(HINSTANCE hInst) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    g_hookTid = GetCurrentThreadId();
    g_hook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, hInst, 0);
    SyncKbHook(hInst);
    g_hooked.store(g_hook != nullptr);
    SetEvent(g_hookReady);
    if (!g_hook) return;
    SetTimer(nullptr, 0, 120000, nullptr);       // watchdog ticks into this queue
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (m.message == WM_HOOK_RESET) { ResetPress(); continue; }
        if (m.message == WM_HOOK_KBSYNC) { SyncKbHook(hInst); continue; }
        if (m.message == WM_HOOK_HIDBTN) {          // a Logitech button: run it through MouseProc like any other
            MSLLHOOKSTRUCT ms = {};
            GetPhysicalCursorPos(&ms.pt); ms.time = GetTickCount();
            g_virtBtn = (int)m.wParam;
            MouseProc(HC_ACTION, m.lParam ? WM_XBUTTONDOWN : WM_XBUTTONUP, (LPARAM)&ms);
            g_virtBtn = 0;
            continue;
        }
        if (m.message == WM_TIMER || m.message == WM_HOOK_REHOOK) {   // re-hook (harmless if still alive)
            // Install the new hook BEFORE dropping the old one, so there is no gap in
            // which a notch slips through unsmoothed (or a remapped press goes native).
            if (HHOOK nh = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, hInst, 0)) { if (g_hook) UnhookWindowsHookEx(g_hook); g_hook = nh; }
            if (g_kbHook)
                if (HHOOK nk = SetWindowsHookExW(WH_KEYBOARD_LL, KbProc, hInst, 0)) { UnhookWindowsHookEx(g_kbHook); g_kbHook = nk; }
            continue;
        }
        TranslateMessage(&m); DispatchMessageW(&m);
    }
    if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
    if (g_kbHook) { UnhookWindowsHookEx(g_kbHook); g_kbHook = nullptr; }
    g_hooked.store(false); g_kbHooked.store(false);
}
// ---- minimal SVG path renderer (HugeIcons: stroke, circular arcs only) ----
static const char* svgNum(const char* s, double& out) {
    while (*s == ' ' || *s == ',' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    char* e; out = strtod(s, &e); return e;
}
static void svgArc(Gdiplus::GraphicsPath& gp, double x0, double y0, double rx, double ry,
                   double la, double sw, double x1, double y1) {
    const double PI = 3.14159265358979323846;
    double r = (rx + ry) / 2.0;
    double dx = (x0 - x1) / 2.0, dy = (y0 - y1) / 2.0, d2 = dx * dx + dy * dy;
    if (d2 < 1e-9) return;
    if (r * r < d2) r = sqrt(d2);
    double num = r * r - d2; if (num < 0) num = 0;
    double f = sqrt(num / d2); if ((int)la == (int)sw) f = -f;
    double cx = f * dy + (x0 + x1) / 2.0, cy = -f * dx + (y0 + y1) / 2.0;
    double a0 = atan2(y0 - cy, x0 - cx), a1 = atan2(y1 - cy, x1 - cx), sweep = a1 - a0;
    if ((int)sw == 0 && sweep > 0) sweep -= 2 * PI;
    if ((int)sw == 1 && sweep < 0) sweep += 2 * PI;
    gp.AddArc((float)(cx - r), (float)(cy - r), (float)(2 * r), (float)(2 * r),
              (float)(a0 * 180 / PI), (float)(sweep * 180 / PI));
}
static void svgBuild(Gdiplus::GraphicsPath& gp, const char* d) {
    double cx = 0, cy = 0, sx = 0, sy = 0, lcx = 0, lcy = 0;
    char cmd = 0, prev = 0; const char* p = d;
    auto rd = [&](double& v) { p = svgNum(p, v); };
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r' || *p == '\t') p++;
        if (!*p) break;
        if (isalpha((unsigned char)*p)) { cmd = *p++; }
        switch (cmd) {
        case 'M': case 'm': { double x, y; rd(x); rd(y); if (cmd == 'm') { x += cx; y += cy; } cx = x; cy = y; sx = x; sy = y; gp.StartFigure(); cmd = (cmd == 'm') ? 'l' : 'L'; break; }
        case 'L': case 'l': { double x, y; rd(x); rd(y); if (cmd == 'l') { x += cx; y += cy; } gp.AddLine((float)cx, (float)cy, (float)x, (float)y); cx = x; cy = y; break; }
        case 'H': case 'h': { double x; rd(x); if (cmd == 'h') x += cx; gp.AddLine((float)cx, (float)cy, (float)x, (float)cy); cx = x; break; }
        case 'V': case 'v': { double y; rd(y); if (cmd == 'v') y += cy; gp.AddLine((float)cx, (float)cy, (float)cx, (float)y); cy = y; break; }
        case 'C': case 'c': { double x1, y1, x2, y2, x, y; rd(x1); rd(y1); rd(x2); rd(y2); rd(x); rd(y); if (cmd == 'c') { x1 += cx; y1 += cy; x2 += cx; y2 += cy; x += cx; y += cy; } gp.AddBezier((float)cx, (float)cy, (float)x1, (float)y1, (float)x2, (float)y2, (float)x, (float)y); lcx = x2; lcy = y2; cx = x; cy = y; break; }
        case 'S': case 's': { double x2, y2, x, y; rd(x2); rd(y2); rd(x); rd(y); if (cmd == 's') { x2 += cx; y2 += cy; x += cx; y += cy; } double x1, y1; if (prev == 'C' || prev == 'c' || prev == 'S' || prev == 's') { x1 = 2 * cx - lcx; y1 = 2 * cy - lcy; } else { x1 = cx; y1 = cy; } gp.AddBezier((float)cx, (float)cy, (float)x1, (float)y1, (float)x2, (float)y2, (float)x, (float)y); lcx = x2; lcy = y2; cx = x; cy = y; break; }
        case 'A': case 'a': { double rx, ry, xr, la, sw, x, y; rd(rx); rd(ry); rd(xr); rd(la); rd(sw); rd(x); rd(y); if (cmd == 'a') { x += cx; y += cy; } svgArc(gp, cx, cy, rx, ry, la, sw, x, y); cx = x; cy = y; break; }
        case 'Z': case 'z': gp.CloseFigure(); cx = sx; cy = sy; break;
        default: p++; break;
        }
        prev = cmd;
    }
}
// ---- Grab (hand-pan) cursor ------------------------------------------------
// Render the pan hand once into a system-sized ARGB cursor: a dark rim (wide
// stroke) under a white fill so it reads on any background, like a real cursor.
static HCURSOR BuildGrabCursor() {
    std::wstring theme; int pct = 100; themeSnap(theme, pct);
    // The theme's own closed hand when it has one (smooly's themes do), drawn from its
    // largest frame at the pointer size.
    if (!theme.empty() && theme != L"Windows Default") {
        std::wstring dir = findThemeDir(theme);
        if (!dir.empty()) {
            std::wstring content = themeContentDir(dir, 1), inf = content + L"\\install.inf";
            wchar_t name[128] = L"Grabbing.cur";
            if (fileExists(inf)) GetPrivateProfileStringW(L"Strings", L"grabbing", L"Grabbing.cur", name, 128, inf.c_str());
            std::wstring file = name;
            file.erase(std::remove(file.begin(), file.end(), L'"'), file.end());
            std::wstring path = content + L"\\" + file;
            if (int big = fileExists(path) ? largestCurFrame(path) : 0) {
                HCURSOR hi = (HCURSOR)LoadImageW(nullptr, path.c_str(), IMAGE_CURSOR, big, big, LR_LOADFROMFILE);
                CursorArt art = ExtractCursorArt(hi);
                if (hi) DestroyCursor(hi);
                int px = (int)(GetSystemMetrics(SM_CXCURSOR) * pct / 100.0 + 0.5);
                if (HCURSOR c = art.ok() ? CursorFromArt(art, px) : nullptr) return c;
            }
        }
    }
    int w = GetSystemMetrics(SM_CXCURSOR), h = GetSystemMetrics(SM_CYCURSOR);
    if (w < 32) w = 32;
    if (h < 32) h = 32;
    Gdiplus::Bitmap bmp(w, h, PixelFormat32bppARGB);
    HCURSOR out = nullptr;
    {
        Gdiplus::Graphics g(&bmp);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        double s = (w < h ? w : h) / 24.0 * 0.9;                 // fit the 24-unit icon
        Gdiplus::GraphicsState st = g.Save();
        g.TranslateTransform((float)((w - 24 * s) / 2.0), (float)((h - 24 * s) / 2.0));
        g.ScaleTransform((float)s, (float)s);
        Gdiplus::GraphicsPath gp; gp.SetFillMode(Gdiplus::FillModeWinding);
        svgBuild(gp, IC_HANDGRAB[0]);
        Gdiplus::Pen rim(Gdiplus::Color(255, 22, 22, 26), 2.4f);
        rim.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawPath(&rim, &gp);                                   // dark outline
        Gdiplus::SolidBrush fill(Gdiplus::Color(255, 255, 255, 255));
        g.FillPath(&fill, &gp);                                  // white body
        g.Restore(st);
    }
    Gdiplus::Rect rc(0, 0, w, h);
    Gdiplus::BitmapData bd;
    if (bmp.LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        std::vector<BYTE> bits((size_t)w * h * 4);
        for (int y = 0; y < h; y++)
            memcpy(bits.data() + (size_t)y * w * 4, (BYTE*)bd.Scan0 + (size_t)y * bd.Stride, (size_t)w * 4);
        bmp.UnlockBits(&bd);
        out = CursorFromARGB(bits.data(), w, h, w / 2, h / 2);   // hotspot = palm centre
    }
    return out;
}

// Install the grab hand as every (non-animated) cursor role so it shows over any
// app, exactly like the target would otherwise. SetSystemCursor destroys the
// handle it's given, so hand each role its own copy.
// The hand is built once per theme, size and DPI and kept: building it reads the theme's
// file and resamples 256 px art, which a grab shouldn't pay every time it starts.
static void ApplyGrabCursor() {
    static HCURSOR hand = nullptr;
    static std::wstring handKey;
    std::wstring theme; int pct = 100; themeSnap(theme, pct);
    std::wstring key = theme + L"|" + std::to_wstring(pct) + L"|" + std::to_wstring(GetSystemMetrics(SM_CXCURSOR));
    if (!hand || key != handKey) {
        if (hand) DestroyCursor(hand);
        hand = BuildGrabCursor(); handKey = key;
    }
    if (!hand) return;
    for (auto& role : kThemeRoles) {
        if (!scalable(role)) continue;
        if (HCURSOR c = CopyCursor(hand)) SetSystemCursorOwned(c, role.ocr);
    }
}


// ---------------------------------------------------------------- updates (prompts)
// Run the whole update on a worker thread: no app thread waits on the network. `silent` is
// the launch-time check — it says nothing at all unless there's actually an update, so
// being offline is quiet. A silent check runs once per launch (the engine's own launch
// check and the app's, whichever comes first).
static std::atomic<bool> g_updBusy{false};
static std::atomic<bool> g_externalUpdater{false};   // the app's WinSparkle updater runs instead
static std::atomic<bool> g_updQuietDone{false};
static void RunUpdateCheck(bool silent) {
    if (silent && g_updQuietDone.exchange(true)) return;
    if (g_updBusy.exchange(true)) return;              // one at a time
    std::thread([silent]() {
        const HWND owner = nullptr;
        const UINT fg = MB_SETFOREGROUND;
        UpdateInfo up;
        bool ok = CheckForUpdate(up);
        if (!ok) {
            if (!silent) MessageBoxW(owner, L"Couldn't reach GitHub to check for updates.\n"
                                            L"Check your connection and try again.",
                                     L"smooly", MB_ICONWARNING | MB_OK | fg);
        } else if (!up.newer) {
            if (!silent) MessageBoxW(owner, L"smooly is up to date.", L"smooly", MB_ICONINFORMATION | MB_OK | fg);
        } else if (up.assetUrl.empty()) {
            // A release exists but ships no installer — send them to the page instead.
            std::wstring m = L"smooly " + up.version + L" is available, but this release has no "
                             L"installer attached.\n\nOpen the releases page?";
            if (MessageBoxW(owner, m.c_str(), L"smooly", MB_ICONINFORMATION | MB_YESNO | fg) == IDYES)
                ShellExecuteW(nullptr, L"open", (std::wstring(URL_GITHUB) + L"/releases").c_str(),
                              nullptr, nullptr, SW_SHOWNORMAL);
        } else {
            // Installing closes smooly and runs an installer, so always confirm — even
            // with auto-update on. Silently swapping the binary under someone mid-scroll
            // is not something to do without a yes.
            std::wstring m = L"smooly " + up.version + L" is available (you have " APP_VERSION L").\n\n"
                             L"Download and install it now? smooly will close and reopen.";
            if (MessageBoxW(owner, m.c_str(), L"Update available", MB_ICONQUESTION | MB_YESNO | fg) == IDYES) {
                wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
                std::wstring path = std::wstring(tmp) + L"smooly-" + up.version + L"-setup.exe";
                if (DownloadTo(up.assetUrl, path)) {
                    // Inno Setup: /SILENT shows only a progress bar, and CloseApplications=force
                    // in the .iss lets it replace our exe. Quit so nothing is locked: WM_QUIT
                    // on the app's GUI thread ends its event loop (Qt turns it into quit()).
                    if ((INT_PTR)ShellExecuteW(nullptr, L"open", path.c_str(),
                                               L"/SILENT /NORESTART", nullptr, SW_SHOWNORMAL) > 32) {
                        if (g_guiTid) PostThreadMessageW(g_guiTid, WM_QUIT, 0, 0);
                    } else {
                        MessageBoxW(owner, L"Couldn't start the installer.", L"smooly", MB_ICONERROR | MB_OK | fg);
                    }
                } else {
                    MessageBoxW(owner, L"Download failed. Please try again later.", L"smooly", MB_ICONERROR | MB_OK | fg);
                }
            }
        }
        g_updBusy.store(false);
    }).detach();
}

// ---------------------------------------------------------------- app-level helpers
// Windows' pointer settings, with the custom curve in mind: the curve needs Windows at
// 1:1 (speed 10, no "enhance pointer precision") so it sees the mouse's own counts. Only
// touches what the settings ask for, or what the curve changed before. Control thread
// (and start / stop while the control thread isn't running).
static void ApplyPointerAll() {
    if (g_cfg.curve && g_cfg.enabled) { ApplyPointerSpeed(10); ApplyNoAccel(true); g_curveApplied = true; return; }
    if (g_curveApplied || g_cfg.pointerSpeed > 0) ApplyPointerSpeed(g_cfg.pointerSpeed > 0 ? g_cfg.pointerSpeed : g_sysSpeed);
    if (g_curveApplied || g_cfg.noAccel) ApplyNoAccel(g_cfg.noAccel != 0);
    g_curveApplied = false;
}

// What the engine last applied outside the hot path (pointer, theme, Apps list, ...), so
// settingsChanged() can tell what the app changed. Control thread only.
static Config g_applied;

// Save after an engine-side change: serialise under g_mutex, write without it, so the
// hook never waits on the disk.
template <class F> static void editAndSave(F edit) {
    PendingSave ps;
    { std::lock_guard<std::mutex> lock(g_mutex); edit(); ps = BuildSave(); }
    WriteSave(ps);
}

// Master switch: the tray's Enabled, the app's toggle and Ctrl+Alt+Shift+S. Control thread.
static void SetMaster(bool on, bool save) {
    if (save) editAndSave([on]() { g_cfg.enabled = on ? 1 : 0; });
    else { std::lock_guard<std::mutex> lock(g_mutex); g_cfg.enabled = on ? 1 : 0; }
    if (!on) {                                   // let go of anything mid-flight
        g_autoClickLatch.store(false);
        g_curveReset.store(true);
        PostThreadMessageW(g_hookTid, WM_HOOK_RESET, 0, 0);
        std::lock_guard<std::mutex> lock(g_mutex);
        stopAxis(g_axV); stopAxis(g_axH);
        g_glideWheel = false; g_glideZoom = false; g_glideWhole.store(false); g_glideKeep = 0; g_glideRoot = nullptr;
        g_clearAcc.store(true);
    }
    if (g_cfg.curve || g_curveApplied) ApplyPointerAll();   // paused: Windows' own pointer feel comes back
    g_applied.enabled = on ? 1 : 0;
    PostThreadMessageW(g_hookTid, WM_HOOK_KBSYNC, 0, 0);    // copy on select only listens while smooly is on
}

// Re-apply the cursor theme when it isn't the plain Windows one at the regular size.
static void ReapplyTheme() {
    std::wstring theme; int pct = 100; themeSnap(theme, pct);
    if ((!theme.empty() && theme != L"Windows Default") || pct != 100) ApplyCursorTheme(theme);
}

// Re-establish everything Windows may have reset behind our back. A display change
// leaves the press alone: a monitor sleeping mid-hold must not end the gesture.
static void Recover(bool session, bool dropPress = true) {
    if (dropPress) PostThreadMessageW(g_hookTid, WM_HOOK_RESET, 0, 0);
    PostThreadMessageW(g_hookTid, WM_HOOK_REHOOK, 0, 0);
    ReapplyTheme();
    if (session) ApplyPointerAll();
    logi::Rescan();                              // a mouse that slept forgot what we diverted
}

// Exe names of the apps with a visible, titled top-level window right now (what the
// taskbar shows), minus smooly itself and the shell. Sorted, no duplicates.
static BOOL CALLBACK CollectApp(HWND w, LPARAM lp) {
    if (!IsWindowVisible(w) || GetWindow(w, GW_OWNER) || GetWindowTextLengthW(w) == 0) return TRUE;
    if (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return TRUE;
    std::wstring n = exeNameOf(w);
    if (n.empty() || !_wcsicmp(n.c_str(), L"explorer.exe") || !_wcsicmp(n.c_str(), L"ApplicationFrameHost.exe")
        || !_wcsicmp(n.c_str(), L"TextInputHost.exe") || !_wcsicmp(n.c_str(), L"SystemSettings.exe")) return TRUE;
    auto* v = (std::vector<std::wstring>*)lp;
    for (auto& e : *v) if (!_wcsicmp(e.c_str(), n.c_str())) return TRUE;
    v->push_back(n);
    return TRUE;
}
static std::vector<std::wstring> RunningApps() {
    std::vector<std::wstring> v;
    EnumWindows(CollectApp, (LPARAM)&v);
    for (size_t i = 1; i < v.size(); i++)                // tiny list: insertion sort, case-insensitive
        for (size_t j = i; j > 0 && _wcsicmp(v[j - 1].c_str(), v[j].c_str()) > 0; j--) std::swap(v[j - 1], v[j]);
    return v;
}
// ---------------------------------------------------------------- overlay
// One click-through, always-on-top layered window for the bits smooly draws on screen:
// the gesture trail, the autoscroll anchor and the ring that marks a Hold. GUI thread.
static HWND g_ovl = nullptr;
static int  g_ovlMode = 0;          // 0 hidden · 1 trail · 2 anchor · 3 ring
static int  g_ringFrame = 0;
static POINT g_ringAt = {};
LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, m, w, l);
}
static void ovlHide() { if (g_ovl) ShowWindow(g_ovl, SW_HIDE); g_ovlMode = 0; }
static void ovlRender() {
    if (!g_ovl) {
        g_ovl = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                L"SmoolyOverlay", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!g_ovl) return;
    }
    std::vector<POINT> pts;
    if (g_ovlMode == 1) { std::lock_guard<std::mutex> lk(g_trailMx); pts = g_trailPts; }
    RECT bb;
    if (g_ovlMode == 1) {
        if (pts.size() < 2) return;
        bb = { pts[0].x, pts[0].y, pts[0].x, pts[0].y };
        for (auto& p : pts) { if (p.x < bb.left) bb.left = p.x; if (p.x > bb.right) bb.right = p.x; if (p.y < bb.top) bb.top = p.y; if (p.y > bb.bottom) bb.bottom = p.y; }
    } else if (g_ovlMode == 2) {
        int x = g_ovlX.load(), y = g_ovlY.load(); bb = { x, y, x, y };
    } else if (g_ovlMode == 3) {
        bb = { g_ringAt.x, g_ringAt.y, g_ringAt.x, g_ringAt.y };
    } else return;
    S = monitorDpi({ (bb.left + bb.right) / 2, (bb.top + bb.bottom) / 2 }) / 96.0;   // the monitor it draws on
    const int pad = P(14);
    InflateRect(&bb, pad + P(20), pad + P(20));
    int w = bb.right - bb.left, h = bb.bottom - bb.top;
    BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC sdc = GetDC(nullptr); HDC mdc = CreateCompatibleDC(sdc);
    HBITMAP dib = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib) { DeleteDC(mdc); ReleaseDC(nullptr, sdc); return; }
    HGDIOBJ ob = SelectObject(mdc, dib);
    {
        Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)bits);
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        if (g_ovlMode == 1) {
            std::vector<Gdiplus::PointF> pf;
            for (auto& p : pts) pf.push_back(Gdiplus::PointF((float)(p.x - bb.left), (float)(p.y - bb.top)));
            Gdiplus::Pen shadow(Gdiplus::Color(110, 0, 0, 0), (float)P(8));
            Gdiplus::Pen line(Gdiplus::Color(235, 255, 255, 255), (float)P(4));
            for (Gdiplus::Pen* pn : { &shadow, &line }) { pn->SetLineJoin(Gdiplus::LineJoinRound); pn->SetStartCap(Gdiplus::LineCapRound); pn->SetEndCap(Gdiplus::LineCapRound); }
            g.DrawLines(&shadow, pf.data(), (int)pf.size());
            g.DrawLines(&line, pf.data(), (int)pf.size());
            Gdiplus::SolidBrush dot(Gdiplus::Color(255, 255, 255, 255));
            float r = (float)P(6); g.FillEllipse(&dot, pf.back().X - r, pf.back().Y - r, 2 * r, 2 * r);
        } else if (g_ovlMode == 2) {          // autoscroll anchor: a disc with four arrows
            float cx = (float)(g_ovlX.load() - bb.left), cy = (float)(g_ovlY.load() - bb.top), r = (float)P(16);
            Gdiplus::SolidBrush fill(Gdiplus::Color(200, 20, 20, 20));
            Gdiplus::Pen rim(Gdiplus::Color(230, 255, 255, 255), (float)P(2));
            g.FillEllipse(&fill, cx - r, cy - r, 2 * r, 2 * r);
            g.DrawEllipse(&rim, cx - r, cy - r, 2 * r, 2 * r);
            Gdiplus::SolidBrush wb(Gdiplus::Color(240, 255, 255, 255));
            float a = (float)P(4), o = r * 0.55f;
            Gdiplus::PointF up[3]    = { { cx, cy - o - a }, { cx - a, cy - o + a * 0.6f }, { cx + a, cy - o + a * 0.6f } };
            Gdiplus::PointF dn[3]    = { { cx, cy + o + a }, { cx - a, cy + o - a * 0.6f }, { cx + a, cy + o - a * 0.6f } };
            Gdiplus::PointF lf[3]    = { { cx - o - a, cy }, { cx - o + a * 0.6f, cy - a }, { cx - o + a * 0.6f, cy + a } };
            Gdiplus::PointF rt[3]    = { { cx + o + a, cy }, { cx + o - a * 0.6f, cy - a }, { cx + o - a * 0.6f, cy + a } };
            g.FillPolygon(&wb, up, 3); g.FillPolygon(&wb, dn, 3); g.FillPolygon(&wb, lf, 3); g.FillPolygon(&wb, rt, 3);
            float d = (float)P(2); g.FillEllipse(&wb, cx - d, cy - d, 2 * d, 2 * d);
        } else {                              // hold ring: grows and fades over a few frames
            float cx = (float)(g_ringAt.x - bb.left), cy = (float)(g_ringAt.y - bb.top);
            float r = (float)(P(10) + g_ringFrame * P(3));
            int alpha = 230 - g_ringFrame * 26; if (alpha < 0) alpha = 0;
            Gdiplus::Pen ring(Gdiplus::Color((BYTE)alpha, 255, 255, 255), (float)P(3));
            Gdiplus::Pen halo(Gdiplus::Color((BYTE)(alpha / 2), 0, 0, 0), (float)P(5));
            g.DrawEllipse(&halo, cx - r, cy - r, 2 * r, 2 * r);
            g.DrawEllipse(&ring, cx - r, cy - r, 2 * r, 2 * r);
        }
    }
    POINT dst = { bb.left, bb.top }, src = { 0, 0 }; SIZE sz = { w, h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_ovl, sdc, &dst, &sz, mdc, &src, 0, &bf, ULW_ALPHA);
    SelectObject(mdc, ob); DeleteObject(dib); DeleteDC(mdc); ReleaseDC(nullptr, sdc);
    SetWindowPos(g_ovl, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
static void OnOverlay(HWND hwnd, int mode) {
    switch (mode) {
    case 0: if (g_ovlMode == 1 || g_ovlMode == 2) ovlHide(); break;
    case 1: g_ovlMode = 1; g_trailDirty.store(false); ovlRender(); break;
    case 2: g_ovlMode = 2; ovlRender(); break;
    case 3: if (g_ovlMode == 1 || g_ovlMode == 2) break;     // don't cover a trail or anchor
            g_ovlMode = 3; g_ringFrame = 0; GetCursorPos(&g_ringAt); ovlRender();
            SetTimer(hwnd, TIMER_RING, 16, nullptr); break;
    case 4: g_trailDirty.store(false); if (g_ovlMode == 1) ovlRender(); break;
    }
}

// ---------------------------------------------------------------- notifications
// "Have we told the user about this already?" flags live in config.ini (store.h). These
// fire at most once per app / program, ever. FlagSetOnce sets the flag under g_mutex (the
// app's saves build from the same in-memory ini) and writes the file after letting go, so
// the hook never waits on the disk. Must not be called with g_mutex held.
static bool flagOnce(const wchar_t* sec, const std::wstring& key) { return FlagSetOnce(sec, key); }
static void notifyNow(const std::wstring& text) { if (g_ev.notify) g_ev.notify(text); }
static void suggestNow(const std::wstring& text, const std::wstring& pattern, int mode) {
    if (g_ev.suggest) g_ev.suggest(text, pattern, mode);
    else notifyNow(text);
}

// An app that moves a full notch per wheel message: offer "Scroll in whole notches", once.
// `pattern` is the rule to add, `lead` starts the sentence ("Notepad++ moves"). Control thread.
static void SuggestWhole(const std::wstring& pattern, const std::wstring& lead) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (auto& e : g_cfg.exclude) if (!_wcsicmp(e.c_str(), pattern.c_str())) return;
    }
    if (!flagOnce(L"suggested", L"whole " + pattern)) return;
    suggestNow(lead + L" a full notch for every wheel message, so smooth scrolling overshoots. Click here to scroll it in whole notches.",
               pattern, kExclWholeNotch);
}

static int ruleIndexLocked(const AppId& a) { std::lock_guard<std::mutex> lock(g_mutex); return ruleIndexFor(a); }

// Known apps with their own wheel and middle-button handling (CAD, 3D): offered as an
// exclusion the first time each comes to the front, once. Old Java and VB6 windows get
// the whole-notch offer instead. Control thread.
static void SuggestConflict(const std::wstring& exe, const wchar_t* cls) {
    if (cls && (!lstrcmpW(cls, L"SunAwtFrame") || !lstrcmpW(cls, L"SunAwtDialog"))) {
        AppId id; id.exe = exe; id.cls = cls;
        if (ruleIndexLocked(id) < 0) SuggestWhole(L"class:SunAwtFrame", L"Java apps move");
        return;
    }
    if (cls && (!wcsncmp(cls, L"ThunderRT6", 10) || !lstrcmpW(cls, L"ThunderFormDC"))) {
        AppId id; id.exe = exe; id.cls = cls;
        if (ruleIndexLocked(id) < 0) SuggestWhole(exe, exe + L" (Visual Basic 6) moves");
        return;
    }
    static const struct { const wchar_t* exe; const wchar_t* name; } kApps[] = {
        { L"blender.exe", L"Blender" }, { L"Fusion360.exe", L"Fusion 360" }, { L"acad.exe", L"AutoCAD" },
        { L"SLDWORKS.exe", L"SolidWorks" }, { L"Rhino.exe", L"Rhino" }, { L"SketchUp.exe", L"SketchUp" },
        { L"Inventor.exe", L"Inventor" }, { L"3dsmax.exe", L"3ds Max" }, { L"maya.exe", L"Maya" },
        { L"Cinema 4D.exe", L"Cinema 4D" }, { L"FreeCAD.exe", L"FreeCAD" }, { L"zbrush.exe", L"ZBrush" },
        { L"houdini.exe", L"Houdini" }, { L"Revit.exe", L"Revit" }, { L"onshape.exe", L"Onshape" },
    };
    for (auto& a : kApps) {
        if (_wcsicmp(a.exe, exe.c_str())) continue;
        AppId id; id.exe = exe;
        if (ruleIndexLocked(id) >= 0) return;                      // already on the list
        if (!flagOnce(L"suggested", exe)) return;
        suggestNow(std::wstring(a.name) + L" handles the wheel and middle button itself. Click here to have smooly ignore it.", exe, 0);
        return;
    }
}

// Other mouse software smoothing or remapping the same input makes everything happen
// twice. Look for the usual suspects a little after launch and every half hour; warn
// once per program. Control thread.
static void CheckCoexistence() {
    static const struct { const wchar_t* exe; const wchar_t* name; } kSoft[] = {
        { L"logioptionsplus_agent.exe", L"Logi Options+" }, { L"LogiOptions.exe", L"Logitech Options" },
        { L"lghub_agent.exe", L"Logitech G HUB" }, { L"lghub.exe", L"Logitech G HUB" },
        { L"Razer Synapse 3.exe", L"Razer Synapse" }, { L"RazerAppEngine.exe", L"Razer Synapse" },
        { L"SteelSeriesGG.exe", L"SteelSeries GG" }, { L"XMouseButtonControl.exe", L"X-Mouse Button Control" },
        { L"SmoothScroll.exe", L"SmoothScroll" }, { L"WizMouse.exe", L"WizMouse" },
    };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe = {}; pe.dwSize = sizeof(pe);
    std::wstring found;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && found.empty(); ok = Process32NextW(snap, &pe))
        for (auto& s2 : kSoft)
            if (!_wcsicmp(pe.szExeFile, s2.exe) && flagOnce(L"warned", s2.name)) {
                found = s2.name;
                break;
            }
    CloseHandle(snap);
    if (!found.empty())
        notifyNow(found + L" is running. If it also smooths scrolling or remaps buttons, turn that off there so the two don't stack.");
}

// The hook can die without a word (a stall past LowLevelHooksTimeout, a session switch).
// If the pointer has moved but the hook hasn't seen an event for a few seconds, re-hook
// now instead of waiting for the 2-minute watchdog.
static void WatchHook() {
    static POINT last = { LONG_MIN, LONG_MIN }; static ULONGLONG lastFix = 0;
    POINT pt; if (!GetCursorPos(&pt)) return;
    bool moved = pt.x != last.x || pt.y != last.y; last = pt;
    ULONGLONG now = GetTickCount64();
    if (moved && g_hookBeat.load() && now - g_hookBeat.load() > 4000 && now - lastFix > 15000) {
        lastFix = now;
        PostThreadMessageW(g_hookTid, WM_HOOK_REHOOK, 0, 0);
    }
}

// ---------------------------------------------------------------- profiles
// Swap the live settings for profile k. Never while a button is held: the press is
// halfway through a map that would vanish under it, so retry once it's let go. Control thread.
static void ActivateProfile(int k) {
    bool swapped = false;
    int oldSpeed, oldNoAccel, oldCurve;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (k < 0 || k >= (int)g_profiles.size()) k = 0;
        if (k == g_activeProf) return;
        if (g_pBtn.load()) { SetTimer(g_wnd, TIMER_PROFILE, 150, nullptr); return; }
        oldSpeed = g_cfg.pointerSpeed; oldNoAccel = g_cfg.noAccel; oldCurve = g_cfg.curve;
        swapped = SwapProfile(k);
        g_settingsGen.fetch_add(1);
        stopGlideLocked();
    }
    if (!swapped) return;
    if (oldCurve && !g_cfg.curve) g_curveReset.store(true);
    if (g_cfg.pointerSpeed != oldSpeed || g_cfg.noAccel != oldNoAccel || g_cfg.curve != oldCurve) {
        ApplyPointerAll();
        g_applied.pointerSpeed = g_cfg.pointerSpeed; g_applied.noAccel = g_cfg.noAccel; g_applied.curve = g_cfg.curve;
    }
    if (g_ev.profileChanged) g_ev.profileChanged();
}
// Which profile should be live (store.h ProfileRules): a tray pin, else the settings
// window's own choice while it is in front, else the app in front's rule, else the mouse
// in use, else Main.
static void ApplyProfileRules() {
    int want;
    { std::lock_guard<std::mutex> lock(g_mutex); want = g_rules.wanted(); }
    ActivateProfile(want);
}


// ---- mice ----------------------------------------------------------------------
// Device rules need to know which mouse moved last: Raw Input reports the device handle
// of every move. Only registered while a device rule exists, since it wakes the control
// thread for every mouse report. Control thread.
static bool g_rawMice = false;
static std::wstring vidPidOf(const std::wstring& path) {   // "VID_046D&PID_C52B" out of a device path
    std::wstring up = path; for (auto& c : up) c = (wchar_t)towupper(c);
    size_t v = up.find(L"VID_"), q = up.find(L"PID_");
    if (v == std::wstring::npos || q == std::wstring::npos) return L"";
    return up.substr(v, 8) + L"&" + up.substr(q, 8);
}
static std::wstring rawDevicePath(HANDLE h) {
    wchar_t name[512]; UINT n = 512;
    if (GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, name, &n) == (UINT)-1) return L"";
    return name;
}
static HANDLE g_lastMouseDev = nullptr;
static void UpdateRawMice() {
    bool want = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (auto& e : g_cfg.exclude) if (isDeviceRule(e)) want = true;
    }
    if (want == g_rawMice) return;
    RAWINPUTDEVICE rid = {};
    rid.usUsagePage = 0x01; rid.usUsage = 0x02;   // generic desktop / mouse
    rid.dwFlags = want ? RIDEV_INPUTSINK : RIDEV_REMOVE;
    rid.hwndTarget = want ? g_wnd.load() : nullptr;
    if (RegisterRawInputDevices(&rid, 1, sizeof(rid))) g_rawMice = want;
    if (!want) { std::lock_guard<std::mutex> lock(g_mutex); g_rules.dev = -1; g_lastMouseDev = nullptr; }
}
static void OnMouseDevice(HANDLE dev, bool force = false) {
    if (dev == g_lastMouseDev && !force) return;
    g_lastMouseDev = dev;
    std::wstring vp = dev ? vidPidOf(rawDevicePath(dev)) : L"";
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        int want = -1;
        for (size_t i = 0; i < g_cfg.exclude.size() && !vp.empty(); i++) {
            const std::wstring& e = g_cfg.exclude[i];
            if (!isDeviceRule(e) || _wcsicmp(e.c_str() + 7, vp.c_str())) continue;
            int pid = i < g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0;
            for (size_t k = 0; k < g_profiles.size(); k++) if (g_profiles[k].id == pid) want = (int)k;
            break;
        }
        if (want != g_rules.dev) { g_rules.dev = want; changed = true; }
    }
    if (changed) ApplyProfileRules();
}
// Mouse-class raw input devices attached right now. Control thread.
static int g_mice = 0;
static int MouseCount() {
    UINT n = 0;
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1) return g_mice;
    std::vector<RAWINPUTDEVICELIST> list(n);
    if (n && GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1) return g_mice;   // list grew meanwhile: no change
    int c = 0;
    for (UINT i = 0; i < n; i++) if (list[i].dwType == RIM_TYPEMOUSE) c++;
    return c;
}
// The connected mice as "Name (VID_xxxx&PID_xxxx)", one per device. Any thread.
static std::vector<std::pair<std::wstring, std::wstring>> ConnectedMice() {
    std::vector<std::pair<std::wstring, std::wstring>> out;
    UINT n = 0; GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST));
    std::vector<RAWINPUTDEVICELIST> list(n);
    if (!n || GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1) return out;
    typedef BOOLEAN (WINAPI *ProdFn)(HANDLE, PVOID, ULONG);
    static HMODULE hid = LoadLibraryW(L"hid.dll");
    ProdFn prod = hid ? (ProdFn)(void*)GetProcAddress(hid, "HidD_GetProductString") : nullptr;
    for (UINT i = 0; i < n; i++) {
        if (list[i].dwType != RIM_TYPEMOUSE) continue;
        std::wstring path = rawDevicePath(list[i].hDevice), vp = vidPidOf(path);
        if (vp.empty()) continue;
        bool dup = false; for (auto& o : out) if (o.second == vp) dup = true;
        if (dup) continue;
        std::wstring nm;
        if (prod) {
            HANDLE f = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (f != INVALID_HANDLE_VALUE) { wchar_t b[128] = {}; if (prod(f, b, sizeof(b))) nm = b; CloseHandle(f); }
        }
        if (nm.empty()) nm = L"Mouse";
        out.push_back({ nm + L" (" + vp + L")", vp });
    }
    return out;
}


// ---------------------------------------------------------------- system state on exit
// Put back anything smooly holds or changed for the moment: a held modifier or mouse
// button, a slowed (Precision) pointer, the Alt of the app switcher, the 1:1 pointer the
// custom curve needs, and the system cursors (shake zoom, grab hand, size scaling).
// Used by stop() once the threads are gone, and by the crash filter, so a crash never
// leaves the desktop with a giant cursor or a stuck Ctrl. No locks: it may run on a
// crashing thread.
static void restoreSystemState() {
    if (int m = g_modApplied) { g_modApplied = 0; SendKey((WORD)m, true); }
    if (int hb = g_holdHeldBtn.exchange(0)) MouseBtnUp(hb);
    if (int sp = g_precSaved) { g_precSaved = 0; SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)sp, 0); }
    if (int sp = g_precToggleSaved.exchange(0)) SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)sp, 0);
    if (g_appSwAlt) { g_appSwAlt = false; SendKey(VK_MENU, true); }
    if (g_curveApplied) {                        // the curve set Windows to 1:1: give its own feel back
        g_curveApplied = false;
        SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)g_sysSpeed, 0);
        SystemParametersInfoW(SPI_SETMOUSE, 0, g_origMouse, 0);
    }
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
}

// Crash: put the system back (above), then write %APPDATA%\smooly\crash-<time>.dmp
// (dbghelp loaded at run time, so no link dependency).
static LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter = nullptr;
static LONG WINAPI CrashHandler(EXCEPTION_POINTERS* ep) {
    restoreSystemState();
    typedef BOOL (WINAPI *DumpFn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                  PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    if (HMODULE dh = LoadLibraryW(L"dbghelp.dll"))
        if (auto dump = (DumpFn)(void*)GetProcAddress(dh, "MiniDumpWriteDump")) {
            SYSTEMTIME st; GetLocalTime(&st);
            wchar_t name[64]; wsprintfW(name, L"\\crash-%04d%02d%02d-%02d%02d%02d.dmp", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            std::wstring dir = cfgPath(); dir = dir.substr(0, dir.find_last_of(L'\\'));
            HANDLE f = CreateFileW((dir + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                MINIDUMP_EXCEPTION_INFORMATION me = { GetCurrentThreadId(), ep, FALSE };   // dbghelp's packed layout
                dump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, &me, nullptr, nullptr);
                CloseHandle(f);
            }
        }
    if (g_prevFilter) return g_prevFilter(ep);
    return EXCEPTION_EXECUTE_HANDLER;
}

// Windows 11 can run a background process under EcoQoS (efficient cores, lower clocks)
// and, once none of its windows is visible (smooly's normal state in the tray), stop
// honouring its timeBeginPeriod(1), so timed waits round up to the default 15.6 ms
// tick. Both land on the hook and the frame loop. Opt the process out of both. SetProcessInformation is
// Windows 8+, and ProcessPowerThrottling 1709+ (IGNORE_TIMER_RESOLUTION Windows 11), so
// it is looked up at run time and an older Windows simply keeps its default.
static void OptOutOfPowerThrottling() {
    struct ThrottleState { ULONG Version, ControlMask, StateMask; };   // PROCESS_POWER_THROTTLING_STATE
    const int kProcessPowerThrottling = 4;                            // PROCESS_INFORMATION_CLASS
    const ULONG kExecutionSpeed = 0x1, kIgnoreTimerResolution = 0x4;
    typedef BOOL (WINAPI *SetInfoFn)(HANDLE, int, LPVOID, DWORD);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto set = k32 ? (SetInfoFn)(void*)GetProcAddress(k32, "SetProcessInformation") : nullptr;
    if (!set) return;
    ThrottleState st = { 1, kExecutionSpeed | kIgnoreTimerResolution, 0 };   // StateMask 0: never throttle
    if (set(GetCurrentProcess(), kProcessPowerThrottling, &st, sizeof(st))) return;
    st.ControlMask = kExecutionSpeed;   // Windows 10 rejects the Windows 11 flag: keep what it knows
    set(GetCurrentProcess(), kProcessPowerThrottling, &st, sizeof(st));
}

// ---------------------------------------------------------------- control thread
static std::atomic<int> g_previewSpeed{0};   // latest previewPointerSpeed value not yet applied (0 = none)
static HMODULE g_wtsLib = nullptr;

// Engine::settingsChanged: re-apply whatever lives outside the hook's hot path, for what
// actually changed since the last time. The app has already saved. Control thread.
static std::atomic<bool> g_settingsPending{false};   // a WM_ENG_SETTINGS is in flight (coalesces bursts)
static bool g_appliedHas9 = false;                     // a map for the wheel-mode button existed (HID++ divert)
static void OnSettingsChanged() {
    g_settingsPending.store(false);
    Config cur; bool has9 = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        cur = g_cfg;
        for (auto& m : g_maps) if (m.button == 9) has9 = true;
    }
    const Config was = g_applied;
    g_settingsGen.fetch_add(1);
    if (was.curve && !cur.curve) g_curveReset.store(true);
    if (cur.enabled != was.enabled) SetMaster(cur.enabled != 0, false);
    if (cur.gestures != was.gestures) PostThreadMessageW(g_hookTid, WM_HOOK_KBSYNC, 0, 0);
    if (cur.curve != was.curve || cur.noAccel != was.noAccel) ApplyPointerAll();
    else if (cur.pointerSpeed != was.pointerSpeed && !g_curveApplied)
        ApplyPointerSpeed(cur.pointerSpeed > 0 ? cur.pointerSpeed : g_sysSpeed);
    if (cur.theme != was.theme || cur.cursorScale != was.cursorScale) ApplyCursorTheme(cur.theme);
    if (cur.logi != was.logi) logi::Rescan();
    // The wheel-mode button's mapping or SmartShift changed: tell the mouse (HID++ traffic,
    // so only when it did).
    if (cur.logi != was.logi || cur.smartShift != was.smartShift || has9 != g_appliedHas9) logi::Apply();
    g_appliedHas9 = has9;
    if (cur.startup != was.startup) SetStartup(cur.startup != 0);
    if (cur.tpDir != was.tpDir) tp::apply(cur.tpDir);
    const bool apps = cur.exclude != was.exclude || cur.exclMode != was.exclMode
                   || cur.exclProf != was.exclProf || cur.onlyListed != was.onlyListed;
    g_applied = cur;
    if (apps) {
        g_settingsGen.fetch_add(1);
    g_curveReset.store(true);
    g_exclGen.fetch_add(1);
        RefreshExcluded();
        UpdateRawMice();
        if (g_rawMice && g_lastMouseDev) OnMouseDevice(g_lastMouseDev, true);
        ApplyProfileRules();
    }
}

// Engine::reloadAll: everything came from disk again (Import). Control thread.
static void OnReload() {
    bool st = IsStartupOn();
    { std::lock_guard<std::mutex> lock(g_mutex); g_cfg.startup = st ? 1 : 0; }
    RestoreCursors();
    ReapplyTheme();
    ApplyPointerAll();
    PostThreadMessageW(g_hookTid, WM_HOOK_KBSYNC, 0, 0);
    g_settingsGen.fetch_add(1);
    g_curveReset.store(true);
    g_exclGen.fetch_add(1);
    RefreshExcluded();
    UpdateRawMice();
    logi::Apply();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_applied = g_cfg;
        g_appliedHas9 = false; for (auto& m : g_maps) if (m.button == 9) g_appliedHas9 = true;
    }
    ApplyProfileRules();
}

// "Cycle pointer speed": step through five speeds. Control thread.
static void OnSpeedCycle() {
    static const int lv[5] = { 4, 7, 10, 13, 16 };
    int cur = g_cfg.pointerSpeed > 0 ? g_cfg.pointerSpeed : g_sysSpeed, next = lv[0];
    for (int v : lv) if (v > cur) { next = v; break; }
    editAndSave([next]() { g_cfg.pointerSpeed = next; });
    g_applied.pointerSpeed = next;
    ApplyPointerSpeed(next);
    notifyNow(L"Pointer speed " + std::to_wstring(next) + L" of 20");
    if (g_ev.settingsChangedByEngine) g_ev.settingsChangedByEngine();
}

static void ToggleMaster() {
    SetMaster(g_cfg.enabled == 0, true);
    if (g_ev.settingsChangedByEngine) g_ev.settingsChangedByEngine();
}

static void ControlTeardown(HWND hwnd) {
    KillTimer(hwnd, TIMER_PROFILE); KillTimer(hwnd, TIMER_RING); KillTimer(hwnd, TIMER_WATCH);
    KillTimer(hwnd, TIMER_COEXIST); KillTimer(hwnd, TIMER_LOGI); KillTimer(hwnd, TIMER_UPDATE);
    UnregisterHotKey(hwnd, HOTKEY_SETTINGS);
    UnregisterHotKey(hwnd, HOTKEY_PAUSE);
    if (g_wtsLib) {
        typedef BOOL (WINAPI *UnregFn)(HWND);
        if (auto un = (UnregFn)(void*)GetProcAddress(g_wtsLib, "WTSUnRegisterSessionNotification")) un(hwnd);
    }
    RAWINPUTDEVICE rid[2] = {};
    rid[0].usUsagePage = 0x0D; rid[0].usUsage = 0x05; rid[0].dwFlags = RIDEV_REMOVE;   // touchpad
    int n = 1;
    if (g_rawMice) { rid[1].usUsagePage = 0x01; rid[1].usUsage = 0x02; rid[1].dwFlags = RIDEV_REMOVE; n = 2; g_rawMice = false; }
    RegisterRawInputDevices(rid, n, sizeof(RAWINPUTDEVICE));
    if (g_fgHook) { UnhookWinEvent(g_fgHook); g_fgHook = nullptr; }
    if (g_ovl) { DestroyWindow(g_ovl); g_ovl = nullptr; g_ovlMode = 0; }
}

static LRESULT CALLBACK ControlProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_APP_OVERLAY: OnOverlay(hwnd, (int)wParam); return 0;
    case WM_APP_NOTIFY: {
        std::wstring* t = (std::wstring*)lParam;
        if (t) { notifyNow(*t); delete t; }
        return 0;
    }
    case WM_APP_SPEEDCYC: OnSpeedCycle(); return 0;
    case WM_APP_CAPTURED: if (g_ev.captured) g_ev.captured((int)wParam); return 0;
    case WM_APP_LEFTHINT: notifyNow(L"The left button can only be added with a modifier or another button held"); return 0;
    case WM_APP_TOGGLE: ToggleMaster(); return 0;
    case WM_APP_WHOLE: {    // the scroll bar shows an app jumping a notch per message
        HWND root = (HWND)lParam;
        if (!IsWindow(root)) return 0;
        AppId a = appIdOf(root);
        if (!a.exe.empty() && ruleIndexLocked(a) < 0) SuggestWhole(a.exe, a.exe + L" moves");
        return 0;
    }
    case WM_APP_LOGI: {     // first time a Logitech mouse's thumb button shows up: say where to map it
        std::wstring* n = (std::wstring*)lParam;
        if (n && flagOnce(L"logitech", L"seen " + *n))
            notifyNow(*n + L": the thumb button can be mapped now. Open Buttons and press it over the + box at the top.");
        delete n;
        return 0;
    }
    case WM_ENG_SETTINGS: OnSettingsChanged(); return 0;
    case WM_ENG_MASTER: SetMaster(wParam != 0, true); return 0;
    case WM_ENG_RELOAD: OnReload(); return 0;
    case WM_ENG_CURSORS: ReapplyTheme(); return 0;
    case WM_ENG_RULES: ApplyProfileRules(); return 0;
    case WM_ENG_PREVIEW: {   // a pointer-speed slider is being dragged: coalesced to the latest value
        int sp = g_previewSpeed.exchange(0);
        if (sp > 0 && !g_curveApplied) ApplyPointerSpeed(sp);
        return 0;
    }
    case WM_ENG_STOP:
        ControlTeardown(hwnd);
        g_wnd = nullptr;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_CLOSE:          // not ours to close: the app ends the engine with stop()
        return 0;

    case WM_DEVICECHANGE: {   // a mouse came or went: check for stuck unplugged button & rescan HID++
        // A managed press was swallowed by the hook, so GetAsyncKeyState never shows it
        // down. Drop the press only when a mouse actually went away.
        const int mice = MouseCount();
        if (mice < g_mice && g_pBtn.load()) PostThreadMessageW(g_hookTid, WM_HOOK_RESET, 0, 0);
        g_mice = mice;
        SetTimer(hwnd, TIMER_LOGI, 1500, nullptr);
        break;
    }
    case WM_TIMER:
        switch (wParam) {
        case TIMER_PROFILE: KillTimer(hwnd, TIMER_PROFILE); ApplyProfileRules(); return 0;
        case TIMER_RING:
            if (g_ovlMode != 3 || ++g_ringFrame > 8) { KillTimer(hwnd, TIMER_RING); if (g_ovlMode == 3) ovlHide(); }
            else ovlRender();
            return 0;
        case TIMER_WATCH: if (g_cfg.enabled) WatchHook(); return 0;
        case TIMER_COEXIST: SetTimer(hwnd, TIMER_COEXIST, 30 * 60 * 1000, nullptr); CheckCoexistence(); return 0;
        case TIMER_LOGI:
            KillTimer(hwnd, TIMER_LOGI); logi::Rescan();
            if (g_ev.devicesChanged) g_ev.devicesChanged();
            return 0;
        case TIMER_UPDATE: KillTimer(hwnd, TIMER_UPDATE); if (g_cfg.autoUpdate) RunUpdateCheck(true); return 0;
        }
        break;

    case WM_HOTKEY:
        if (wParam == HOTKEY_PAUSE) { ToggleMaster(); return 0; }                  // Ctrl+Alt+Shift+S
        if (wParam == HOTKEY_SETTINGS && g_ev.showSettings) g_ev.showSettings();  // Ctrl+Alt+S — escape hatch if a remap breaks clicking
        return 0;

    // Sleep, the lock screen, a session switch and a display change can each leave the
    // low-level hook dead (Windows drops it without telling us), a button "held" whose
    // release we never saw, or the theme cursors reset to the system ones. Recover from
    // all three instead of waiting for the 2-minute watchdog.
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) Recover(true);
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        if (wParam == WTS_SESSION_LOCK) PostThreadMessageW(g_hookTid, WM_HOOK_RESET, 0, 0);
        else if (wParam == WTS_SESSION_UNLOCK || wParam == WTS_CONSOLE_CONNECT || wParam == WTS_REMOTE_CONNECT) Recover(true);
        return 0;
    case WM_DISPLAYCHANGE:
        g_displayGen.fetch_add(1);
        Recover(false, false);
        return 0;

    case WM_INPUT: {               // touchpad report (pass its scrolling through) or a mouse report (device rules)
        RAWINPUTHEADER hdr = {}; UINT sz = sizeof(hdr);
        if (GetRawInputData((HRAWINPUT)lParam, RID_HEADER, &hdr, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1
            && hdr.dwType == RIM_TYPEMOUSE) OnMouseDevice(hdr.hDevice);
        else g_touchpadUntil.store(nowTicks() + (LONGLONG)kTouchpadWindowMs * g_qpcFreq / 1000);
        return DefWindowProcW(hwnd, msg, wParam, lParam);   // must clean up the raw-input buffer
    }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static HANDLE g_ctlReady = nullptr;
static void ControlThread() {
    g_ctlTid = GetCurrentThreadId();
    g_mice = MouseCount();
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSW cc = {};
    cc.lpfnWndProc   = ControlProc;
    cc.hInstance     = hInst;
    cc.lpszClassName = L"SmoolyEngineControl";
    RegisterClassW(&cc);
    WNDCLASSW oc = {};
    oc.lpfnWndProc   = OverlayProc;
    oc.hInstance     = hInst;
    oc.lpszClassName = L"SmoolyOverlay";
    RegisterClassW(&oc);

    // A real (hidden) top-level window, not HWND_MESSAGE: power, display and device
    // broadcasts only reach top-level windows.
    HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"SmoolyEngineControl", L"smooly engine", WS_POPUP,
                             0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
    g_wnd = w;
    if (!w) { SetEvent(g_ctlReady); return; }
    RegisterHotKey(w, HOTKEY_SETTINGS, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');   // always-available escape to open settings
    RegisterHotKey(w, HOTKEY_PAUSE, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'S');   // pause / resume everything
    // Lock / unlock / session switch notifications (see WM_WTSSESSION_CHANGE). Loaded at
    // run time so the build needs no extra import library.
    if (!g_wtsLib) g_wtsLib = LoadLibraryW(L"wtsapi32.dll");
    if (g_wtsLib) {
        typedef BOOL (WINAPI *RegFn)(HWND, DWORD);
        if (auto reg = (RegFn)(void*)GetProcAddress(g_wtsLib, "WTSRegisterSessionNotification")) reg(w, 0 /* NOTIFY_FOR_THIS_SESSION */);
    }
    // Raw Input on the precision-touchpad HID collection: any report = the touchpad is in use,
    // so its (already-smooth) scroll is passed through instead of being double-smoothed.
    RAWINPUTDEVICE rid = {};
    rid.usUsagePage = 0x0D;   // Digitizers
    rid.usUsage     = 0x05;   // Touch Pad
    rid.dwFlags     = RIDEV_INPUTSINK;
    rid.hwndTarget  = w;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));
    UpdateRawMice();
    SetTimer(w, TIMER_WATCH, 3000, nullptr);
    SetTimer(w, TIMER_COEXIST, 20000, nullptr);
    // Silent launch check: says nothing unless there's actually a newer release, so a
    // missing connection stays quiet. Delayed so it never competes with startup work.
    if (g_cfg.autoUpdate && !g_externalUpdater.load()) SetTimer(w, TIMER_UPDATE, 8000, nullptr);
    // Watch foreground changes so the exclusion check stays off the hook's hot path.
    g_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                               FgProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    RefreshExcluded();
    SetEvent(g_ctlReady);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    UnregisterClassW(L"SmoolyEngineControl", hInst);
    UnregisterClassW(L"SmoolyOverlay", hInst);
}

// ---------------------------------------------------------------- the Engine
namespace {

class WinEngine : public smooly::Engine {
public:
    ~WinEngine() override { stop(); }

    bool start(const smooly::EngineEvents& ev, std::wstring* error) override {
        if (m_started) return true;
        g_ev = ev;
        g_guiTid = GetCurrentThreadId();
        g_running.store(true);
        g_capture.store(false); g_capMode.store(false);
        g_updQuietDone.store(false); g_settingsPending.store(false); g_previewSpeed.store(0);
        LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_qpcFreq = f.QuadPart;
        OptOutOfPowerThrottling();
        HDC sdc = GetDC(nullptr); g_dpi = GetDeviceCaps(sdc, LOGPIXELSX); ReleaseDC(nullptr, sdc);
        S = g_dpi / 96.0;

        Gdiplus::GdiplusStartupInput gpsi;
        Gdiplus::GdiplusStartup(&g_gdiplus, &gpsi, nullptr);

        SystemParametersInfoW(SPI_GETMOUSE, 0, g_origMouse, 0);
        if (g_origMouse[2] == 0) { g_origMouse[0] = 6; g_origMouse[1] = 10; g_origMouse[2] = 1; }
        SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &g_sysSpeed, 0);

        bool startup = IsStartupOn();
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_profiles.empty()) LoadConfig();   // the app normally loads it before start()
            g_cfg.startup = startup ? 1 : 0;        // the registry, not the ini, is the truth here
            g_applied = g_cfg;
            g_appliedHas9 = false; for (auto& m : g_maps) if (m.button == 9) g_appliedHas9 = true;
        }
        if (startup) SyncStartup();            // keep the registry pointing at a copy that exists
        RestoreCursors();                      // clear any leftover big cursor from a prior hard-kill
        { int d; { std::lock_guard<std::mutex> lock(g_mutex); d = g_cfg.tpDir; } tp::apply(d); }
        ReapplyTheme();                        // re-assert theme + size (also fixes paths if the exe moved)
        ApplyPointerAll();

        g_prevFilter = SetUnhandledExceptionFilter(CrashHandler);

        g_wake      = CreateEventW(nullptr, FALSE, FALSE, nullptr);   // auto-reset anim wake
        g_hookReady = CreateEventW(nullptr, TRUE,  FALSE, nullptr);
        g_curEv     = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        g_curDone.store(smooly::unpackCursorReq(g_curReq.load()).seq);   // nothing left over from a previous run
        g_fxWake    = CreateEventW(nullptr, FALSE, FALSE, nullptr);   // auto-reset pointer-effects wake
        m_hook = std::thread(HookThread, GetModuleHandleW(nullptr));   // input on its own time-critical pump
        WaitForSingleObject(g_hookReady, 3000);
        if (!g_hook) {
            g_running.store(false);
            if (g_hookTid) PostThreadMessageW(g_hookTid, WM_QUIT, 0, 0);
            m_hook.join();
            if (g_curveApplied) { int c = g_cfg.curve; g_cfg.curve = 0; ApplyPointerAll(); g_cfg.curve = c; }
            SetUnhandledExceptionFilter(g_prevFilter); g_prevFilter = nullptr;
            closeHandles();
            Gdiplus::GdiplusShutdown(g_gdiplus); g_gdiplus = 0;
            if (error) *error = L"Failed to install the mouse hook.";
            return false;
        }
        m_anim = std::thread(AnimationLoop);
        m_fx   = std::thread(PointerFxLoop);   // shake zoom and grab hand, off the scroll thread
        m_cur  = std::thread(CursorThread);    // places the pointer for the custom curve

        g_ctlReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_ctl = std::thread(ControlThread);
        WaitForSingleObject(g_ctlReady, 5000);

        logi::g_hooks.button = [](int b, bool down) {
            if (g_hookTid) PostThreadMessageW(g_hookTid, WM_HOOK_HIDBTN, (WPARAM)b, down ? 1 : 0);
        };
        logi::g_hooks.wantModeButton = []() -> bool {
            if (g_capMode.load()) return true;
            std::lock_guard<std::mutex> lock(g_mutex);
            for (auto& m : g_maps) if (m.button == 9) return true;
            return false;
        };
        logi::g_hooks.smartShift = []() -> int { return g_cfg.smartShift; };
        logi::g_hooks.enabled = []() -> bool { return g_cfg.logi != 0; };
        logi::g_hooks.found = [](const std::wstring& n) {
            HWND w = g_wnd; if (!w) return;
            auto* s = new std::wstring(n);
            if (!PostMessageW(w, WM_APP_LOGI, 0, (LPARAM)s)) delete s;
        };
        logi::Start();
        m_started = true;
        return true;
    }

    void stop() override {
        if (!m_started) return;
        m_started = false;
        if (HWND w = g_wnd) PostMessageW(w, WM_ENG_STOP, 0, 0);   // no more EngineEvents after this
        if (m_ctl.joinable()) m_ctl.join();
        g_wnd = nullptr;
        g_capture.store(false); g_capMode.store(false);
        g_running.store(false);
        SetEvent(g_wake);                            // unpark the anim thread so it can exit
        PostThreadMessageW(g_hookTid, WM_QUIT, 0, 0);
        m_anim.join();                               // lets go of held buttons / keys
        SetEvent(g_fxWake); m_fx.join();             // restores shake / grab cursors
        SetEvent(g_curEv); m_cur.join();
        logi::Stop();                                // hand the thumb / wheel-mode buttons back to the mouse
        if (g_curveApplied) { int c = g_cfg.curve; g_cfg.curve = 0; ApplyPointerAll(); g_cfg.curve = c; }
        m_hook.join();
        restoreSystemState();
        SetUnhandledExceptionFilter(g_prevFilter); g_prevFilter = nullptr;
        closeHandles();
        Gdiplus::GdiplusShutdown(g_gdiplus); g_gdiplus = 0;
        g_hookTid = 0;
        g_ev = smooly::EngineEvents();
    }

    std::vector<int> unavailableActions() const override { return { ACT_APPWINDOWS, ACT_LOOKUP, ACT_SMARTZOOM }; }   // macOS only
    std::vector<int> unavailableDragActions() const override { return { 16 }; }     // Pinch zoom: macOS only
    std::vector<int> unavailableScrollActions() const override { return { 12, 13, 15 }; }   // Pinch zoom, Resize window, Desktop & Launchpad: macOS only
    smooly::Capabilities caps() const override {
        smooly::Capabilities c;
        c.pointerSpeed = c.pointerCurve = c.cursorThemes = c.shake = c.shakeBlur = c.logitech = true;
        c.touchRotate = c.windowRules = c.deviceRules = c.autoUpdate = c.wholeNotch = true;
        c.appRuleHint = L"program.exe";
        c.trackpadDir = tp::available();   // a precision touchpad on Windows 11 22H2+
        c.trackpadHint = L"Touchpad speed and gestures are in Settings › Bluetooth & devices › Touchpad.";
        return c;
    }
    std::wstring platformName() const override { return L"Windows"; }

    void settingsChanged() override { if (!g_settingsPending.exchange(true)) post(WM_ENG_SETTINGS); }
    void setMaster(bool on) override { post(WM_ENG_MASTER, on ? 1 : 0); }
    void reloadAll() override { post(WM_ENG_RELOAD); }
    void reapplyCursors() override { post(WM_ENG_CURSORS); }
    void setCapture(bool on) override {
        g_capture.store(on);
        // The wheel-mode button is only taken over (diverted) while it could be added.
        if (on != g_capMode.exchange(on)) logi::Apply();
    }
    void applyProfileRules() override { post(WM_ENG_RULES); }
    void previewPointerSpeed(int speed) override {
        if (speed < 1) speed = 1; else if (speed > 20) speed = 20;
        if (g_previewSpeed.exchange(speed) == 0) post(WM_ENG_PREVIEW);   // one message in flight at a time
    }

    std::vector<smooly::DeviceInfo> mice() override {
        std::vector<smooly::DeviceInfo> out;
        for (auto& m : ConnectedMice()) { smooly::DeviceInfo d; d.name = m.first; d.id = m.second; out.push_back(d); }
        return out;
    }
    std::vector<std::wstring> runningApps() override { return RunningApps(); }
    std::wstring frontApp() override { std::lock_guard<std::mutex> lk(g_lastAppMx); return g_lastAppExe; }
    std::vector<std::wstring> cursorThemes() override {
        std::vector<std::wstring> v{ L"Windows Default" };
        for (auto& t : scanThemes()) v.push_back(t);
        return v;
    }
    smooly::InputHealth inputHealth() override {
        smooly::InputHealth h;
        h.running = m_started;
        h.mouse = g_hooked.load();
        h.keyboard = g_kbHooked.load();
        if (m_started) h.logitech = logi::Status();
        return h;
    }
    std::wstring status() override {
        if (!m_started) return L"smooly isn't running.";
        int enabled, logiOn; std::wstring prof;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            enabled = g_cfg.enabled; logiOn = g_cfg.logi;
            prof = (g_activeProf >= 0 && g_activeProf < (int)g_profiles.size()) ? g_profiles[g_activeProf].name : L"Main";
        }
        std::wstring fgExe; { std::lock_guard<std::mutex> lk(g_lastAppMx); fgExe = g_fgExe; }
        std::wstring t;
        ULONGLONG beat = g_hookBeat.load(), now = GetTickCount64();
        if (!g_hooked.load()) t = L"The mouse hook isn't installed, so smooly can't see the mouse.";
        else if (!enabled) t = L"Paused: the master switch is off, so the mouse is left alone (Ctrl+Alt+Shift+S turns it back on).";
        else {
            t = g_kbHooked.load() ? L"Running: the mouse and keyboard hooks are installed" : L"Running: the mouse hook is installed";
            if (beat) t += L" (last mouse event " + std::to_wstring((now - beat) / 1000) + L" s ago)";
            t += L".";
            int ff = g_fgFlags.load();
            if (ff == 3 && !fgExe.empty()) t += L" Ignoring " + fgExe + L", the app in front.";
            else if (ff == 1 && !fgExe.empty()) t += L" Native wheel in " + fgExe + L".";
            else if (ff == 2 && !fgExe.empty()) t += L" Native buttons in " + fgExe + L".";
        }
        if (!logiOn) t += L" Logitech support is off.";
        else {
            std::wstring ls = logi::Status();
            t += ls.empty() ? L" No Logitech mouse is talking HID++ to smooly." : L" Logitech: " + ls + L" (thumb and wheel-mode buttons available).";
        }
        t += L" Active profile: " + prof + L".";
        return t;
    }

    bool isStartupOn() override { return IsStartupOn(); }
    void setStartup(bool on) override { SetStartup(on); }
    void checkForUpdates(bool quiet) override { RunUpdateCheck(quiet); }
    void useExternalUpdater() override { g_externalUpdater.store(true); }

private:
    void post(UINT msg, WPARAM w = 0) { if (HWND h = g_wnd) PostMessageW(h, msg, w, 0); }
    static void closeHandles() {
        for (HANDLE* h : { &g_wake, &g_hookReady, &g_curEv, &g_ctlReady, &g_fxWake }) if (*h) { CloseHandle(*h); *h = nullptr; }
    }
    bool m_started = false;
    std::thread m_hook, m_anim, m_fx, m_cur, m_ctl;
};

} // namespace

std::unique_ptr<smooly::Engine> smooly::createEngine() { return std::unique_ptr<smooly::Engine>(new WinEngine()); }
