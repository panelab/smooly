// smooth.cpp — smooly: momentum smooth-scroll engine + Win32 settings GUI + tray.
// Build with build.ps1 (g++ / w64devkit). See README.md.

#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#define OEMRESOURCE          // exposes the OCR_* system-cursor ids
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <wininet.h>
#include <commctrl.h>
#include <mmsystem.h>
#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <dbghelp.h>     // types only: MiniDumpWriteDump is loaded at run time
#include <thread>
#include <atomic>
#include <mutex>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include "config.h"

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

// ------------------------------------------------------------------ globals
static const ULONG_PTR kInjectTag = 0xC0FFEE;  // stamp on our own synthetic events

static std::mutex        g_mutex;              // guards g_cfg + physics state
static std::atomic<bool> g_running{true};
static HHOOK             g_hook   = nullptr;
static Config           g_cfg;

// Per-axis scroll animation (guarded by g_mutex). Mac-Mouse-Fix HybridCurve model:
// a notch cruises at constant speed for `cruise` units, then a drag curve
// v' = -a·v^b decelerates it the rest of the way to a stop. See config.h.
struct ScrollAxis {
    double rem    = 0.0;   // distance still owed (wheel units, signed)
    double vel    = 0.0;   // current payout velocity (units/ms, signed, matches rem)
    double cruise = 0.0;   // distance (magnitude) still to pay before drag takes over
    double a = 0.0, b = 1.0, vs = 0.0;   // this axis's active drag parameters
};
static ScrollAxis g_axV, g_axH;
static double   g_accV = 0.0, g_accH = 0.0;    // sub-unit emission remainder (anim thread only)
static double   g_burstV = 0.0, g_burstH = 0.0;// recent-scroll accumulator (acceleration)
static LONGLONG g_lastV = 0,  g_lastH = 0;     // last notch time (QPC ticks, hook thread only)
static LONGLONG g_qpcFreq = 1;
static HANDLE   g_wake = nullptr;              // pokes the anim thread out of its idle park
static DWORD    g_hookTid = 0;                 // dedicated WH_MOUSE_LL thread id

// click-gesture request, produced in the hook and consumed by the animation thread
static std::atomic<int> g_gesture{0};          // 0 none · 1 word · 2 line · 3 word+copy
static std::atomic<int> g_zoomDelta{0};        // queued Ctrl+wheel (zoom) delta
// a button action to run on the animation thread (carries a key combo / text)
struct PendingAct { int action = 0; int combo = 0; std::wstring text; };
static PendingAct g_act;                        // guarded by g_mutex
static std::atomic<bool> g_actReady{false};

static std::vector<BtnMap> g_maps;             // registered buttons (GUI-thread only)
// active managed press — shared between hook (GUI thread) and animation thread
static std::atomic<int>      g_pBtn{0};        // button code of the active press (0 = none)
static std::atomic<LONGLONG> g_pDownAt{0};
static std::atomic<bool>     g_pHoldFired{false};
static std::atomic<bool>     g_pPressFired{false};  // click already fired on the press (MMF rule, see WM_*BUTTONDOWN)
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
static std::atomic<int>      g_dragCmd{0};     // 1 desktop-left · 2 desktop-right · 3 Task View · 4 Back · 5 Forward
static std::atomic<bool>     g_grabWant{false};    // hook: a Grab (hand-pan) drag is active
static std::atomic<bool>     g_grabApplied{false}; // anim: the hand cursor is currently installed
static void ApplyGrabCursor();     // install a Figma-style grab hand as every cursor (anim thread)
static void ReleaseGrabCursor();   // restore the theme cursors when the grab ends
static int      g_lastClickBtn = 0; static LONGLONG g_lastClickAt = 0;   // click cycle (hook only)
static int      g_clickLevel   = 0;                 // MMF click level: 1 single, 2 double, 3 triple (hook only)
static LONG     g_dragLastX = 0, g_dragLastY = 0; static int g_dragTotal = 0, g_dragAccX = 0;  // drag (hook only)
static LONGLONG g_dragLastT = 0; static double g_dragVX = 0, g_dragVY = 0;  // drag velocity for inertia (hook only, units/ms)
static LONG     g_gestDx = 0, g_gestDy = 0;         // gesture net displacement while a Gesture button is held (hook only)
static bool     g_gestFired = false;                // flick already fired during this press (hook only)
static int      g_gestAxis  = 0;                    // committed flick axis: 1 horizontal, 2 vertical (hook only)
static std::atomic<int> g_gestCmd{0};              // queued gesture action index for the anim thread to perform
static int      g_precSaved = 0;                    // OS pointer speed saved while a Precision button is held (0 = not engaged)
static std::atomic<int>  g_modWant{0};              // modifier VK a "Hold Ctrl/Shift/Alt/Win" action wants held (anim applies it)
static int               g_modApplied = 0;          // modifier VK the anim thread currently holds down (anim only)
static std::atomic<int>  g_volSteps{0};             // queued volume steps (+up / -down)
static std::atomic<int>  g_tabSteps{0};             // queued tab switches (+next / -previous)
static std::atomic<int>  g_deskSteps{0};            // queued desktop switches (+right / -left)
static std::atomic<int>  g_tiltCmd{0};              // queued tilt-wheel action (kButtonActions index, or 102/103 tab)
static std::atomic<bool> g_autoOn{false};           // Autoscroll drag active
static std::atomic<int>  g_autoX{0}, g_autoY{0};    // Autoscroll: virtual offset from the anchor (px, hook writes)
static int      g_wheelAcc = 0;                     // Click+Scroll step actions: hi-res delta accumulator (hook only)
static int      g_dragAccY = 0;                     // Zoom / Volume drag: vertical accumulator (hook only)
static LONGLONG g_tiltLastAt = 0, g_tiltNextAt = 0; static int g_tiltDir = 0;   // tilt-as-buttons state (hook only)
// Glide guards: a glide that outlives what started it must stop rather than land
// somewhere it was never aimed (see AnimationLoop).
static int      g_glideMods = 0;                    // modifier mask when the current wheel glide was queued (g_mutex)
static HWND     g_glideRoot = nullptr;              // top-level window the wheel glide is scrolling (g_mutex)
static bool     g_glideWheel = false;               // current glide came from the wheel, not a drag (g_mutex)
static std::atomic<int> g_exclGen{1};               // bumped whenever the exclusion list changes (invalidates caches)
#define WM_HOOK_REHOOK (WM_APP + 20)                // to the hook thread: reinstall the hooks now
#define WM_HOOK_RESET  (WM_APP + 21)                // to the hook thread: drop any half-finished press
// Copy-on-select: hold the C key and drag-select with the left button -> auto Ctrl+C on release.
static std::atomic<bool>      g_cHeld{false};       // physical C key currently held (set by the keyboard hook)
static bool                   g_cCopyArmed = false; // a C+left-drag is in progress (hook thread only)
static bool                   g_cCopyDragged = false;
static std::atomic<bool>      g_cModifierActive{false}; // C is acting as the copy modifier -> suppress 'c' until released
static LONG                   g_cDownX = 0, g_cDownY = 0;
static std::atomic<ULONGLONG> g_copyDeadline{0};    // GetTickCount64() at which to fire the deferred Ctrl+C (0 = none)
static HHOOK    g_kbHook     = nullptr;             // persistent low-level keyboard hook (C-key tracking)
static HHOOK    g_keyCapHook = nullptr;
static std::atomic<int> g_capturedKey{-1};     // -1 capturing · 0 cancel · else packed combo

// shake-to-locate state (touched only by the animation thread, except g_bigUntil)
static std::atomic<LONGLONG> g_bigUntil{0};    // keep cursor big until this tick
static double g_shakeScale = 1.0;              // current eased zoom factor
static bool   g_cursorBig  = false;            // are the system cursors currently scaled?
static bool   g_othersBig  = false;            // have the non-arrow cursors been set big?
static int    g_lastShakePx = 0;               // last applied arrow size (throttle re-applies)

// GUI
static HWND            g_wnd  = nullptr;
static HFONT           g_font = nullptr;
static HICON           g_icon = nullptr;
static NOTIFYICONDATAW g_nid  = {};
static double          S      = 1.0;           // DPI scale
static int             g_dpi  = 96;
static HFONT           g_fontIcon = nullptr, g_fontTitle = nullptr, g_fontSmall = nullptr;
static int                g_page = 0;          // active sidebar page
static int                g_hoverItem = -1;    // hovered sidebar item
static int                g_sysSpeed = 10;     // system pointer speed at launch
static int                g_origMouse[3] = { 6, 10, 1 };  // saved accel params to restore
static ULONG_PTR          g_gdiplus = 0;       // GDI+ token (high-quality cursor scaling)

// near-black premium palette (SQL-Studio-style) + violet accent
// Conduish-style palette: flat near-black, subtle borders, monochrome chrome.
// Colour is semantic only — green = active/on, red = destructive.
static const COLORREF C_SIDE   = RGB(0x0b, 0x0b, 0x0b);   // sidebar (near-black)
static const COLORREF C_BG     = RGB(0x0e, 0x0e, 0x0e);   // content (near-black)
static const COLORREF C_CARD   = RGB(0x15, 0x15, 0x15);   // cards / panels
static const COLORREF C_CARD2  = RGB(0x1c, 0x1c, 0x1c);   // inset control fill (inputs/dropdowns/buttons)
static const COLORREF C_LINE   = RGB(0x2a, 0x2a, 0x2a);   // hairline borders
static const COLORREF C_HOVER  = RGB(0x1a, 0x1a, 0x1a);   // row hover
static const COLORREF C_TEXT   = RGB(0xed, 0xed, 0xed);   // primary text
static const COLORREF C_TEXT2  = RGB(0x8a, 0x8a, 0x8a);   // secondary text
static const COLORREF C_ACCENT = RGB(0xed, 0xed, 0xed);   // active / on / fill (monochrome white)
static const COLORREF C_ACCENT2= RGB(0xff, 0xff, 0xff);   // (reserved)
static const COLORREF C_SELBG  = RGB(0x24, 0x24, 0x24);   // selected item (neutral gray fill)
static const COLORREF C_KNOB   = RGB(0x33, 0x33, 0x33);   // toggle off track
static const COLORREF C_DANGER = RGB(0xf8, 0x51, 0x49);   // destructive (Remove / Reset)
static HBRUSH g_brSide = nullptr, g_brBg = nullptr;

// declarative rows -> lets WM_PAINT draw cards + labels from stored geometry.
// top/h = row rect; cx/cy/ch = the control's own rect (for scroll repositioning).
struct UiRow { int page, card, kind, top, h, cx, cy, ch; HWND ctrl; std::wstring label; std::wstring desc; };  // kind: 0 toggle,1 dropdown,2 slider,4 capture,5 remove,6 selector pill
static std::vector<UiRow> g_rows;
static int g_selBtn = 0;   // Buttons page: which registered button is shown

// HugeIcons (stroke, 24x24 viewBox) rendered via the mini SVG path renderer below.
static const char* IC_SCROLL[] = {
    "M4.74 17.089c.19 2.391 2.084 4.422 4.525 4.723c.898.11 1.81.188 2.735.188s1.837-.078 2.735-.188c2.44-.301 4.334-2.332 4.524-4.723c.132-1.657.241-3.357.241-5.089s-.11-3.432-.24-5.089c-.19-2.391-2.084-4.422-4.525-4.723C13.837 2.078 12.925 2 12 2s-1.837.078-2.735.188c-2.44.3-4.335 2.332-4.524 4.723C4.609 8.568 4.5 10.268 4.5 12s.109 3.432.24 5.089Z",
    "M11.988 6.84v4.92m-1.984-3.9c.982-1.02 1.58-1.92 2.036-1.855c.383-.003.742.595 1.964 1.855m-.008 3.282c-.982 1.02-1.58 1.92-2.036 1.855c-.383.004-.742-.595-1.964-1.855" };
static const char* IC_POINTER[] = {
    "m9.803 4.63l6.033 2.36c3.48 1.362 5.22 2.043 5.163 3.123c-.058 1.08-1.874 1.576-5.506 2.566c-1.081.295-1.622.442-1.997.817s-.522.916-.817 1.997c-.99 3.632-1.486 5.448-2.566 5.506s-1.76-1.683-3.122-5.163L4.63 9.803C3.204 6.159 2.49 4.338 3.414 3.414c.924-.923 2.745-.21 6.389 1.216Z" };
static const char* IC_MOUSE[] = {
    "M4.74 17.089c.19 2.391 2.084 4.422 4.525 4.723c.898.11 1.81.188 2.735.188s1.837-.078 2.735-.188c2.44-.301 4.334-2.332 4.524-4.723c.132-1.657.241-3.357.241-5.089s-.11-3.432-.24-5.089c-.19-2.391-2.084-4.422-4.525-4.723C13.837 2.078 12.925 2 12 2s-1.837.078-2.735.188c-2.44.3-4.335 2.332-4.524 4.723C4.609 8.568 4.5 10.268 4.5 12s.109 3.432.24 5.089Z",
    "M12 6v3" };
static const char* IC_CLICK[] = {
    "M6.24 17.089c.19 2.391 2.084 4.422 4.525 4.723c.898.11 1.81.188 2.735.188s1.837-.078 2.735-.188c2.44-.301 4.334-2.332 4.524-4.723c.132-1.657.241-3.357.241-5.089s-.11-3.432-.24-5.089c-.19-2.391-2.084-4.422-4.525-4.723C15.337 2.078 14.425 2 13.5 2s-1.837.078-2.735.188c-2.44.3-4.335 2.332-4.524 4.723C6.109 8.568 6 10.268 6 12s.109 3.432.24 5.089Z",
    "M12 7.5c0-.466 0-.699.076-.883a1 1 0 0 1 .541-.54C12.801 6 13.034 6 13.5 6s.699 0 .883.076a1 1 0 0 1 .54.541c.077.184.077.417.077.883v1c0 .466 0 .699-.076.883a1 1 0 0 1-.541.54c-.184.077-.417.077-.883.077s-.699 0-.883-.076a1 1 0 0 1-.54-.541C12 9.199 12 8.966 12 8.5z" };
static const char* IC_MOD[] = {
    "M15 9v6H9V9zm0 6h3a3 3 0 1 1-3 3zm-6 .002H6a3 3 0 1 0 3 3zM15 9V6a3 3 0 1 1 3 3zM9 9V6a3 3 0 1 0-3 3z" };
static const char* IC_GEN[] = {
    "m21.318 7.141l-.494-.856c-.373-.648-.56-.972-.878-1.101c-.317-.13-.676-.027-1.395.176l-1.22.344c-.459.106-.94.046-1.358-.17l-.337-.194a2 2 0 0 1-.788-.967l-.334-.998c-.22-.66-.33-.99-.591-1.178c-.261-.19-.609-.19-1.303-.19h-1.115c-.694 0-1.041 0-1.303.19c-.261.188-.37.518-.59 1.178l-.334.998a2 2 0 0 1-.789.967l-.337.195c-.418.215-.9.275-1.358.17l-1.22-.345c-.719-.203-1.078-.305-1.395-.176c-.318.129-.505.453-.878 1.1l-.493.857c-.35.608-.525.911-.491 1.234c.034.324.268.584.736 1.105l1.031 1.153c.252.319.431.875.431 1.375s-.179 1.056-.43 1.375l-1.032 1.152c-.468.521-.702.782-.736 1.105s.14.627.49 1.234l.494.857c.373.647.56.971.878 1.1s.676.028 1.395-.176l1.22-.344a2 2 0 0 1 1.359.17l.336.194c.36.23.636.57.788.968l.334.997c.22.66.33.99.591 1.18c.262.188.609.188 1.303.188h1.115c.694 0 1.042 0 1.303-.189s.371-.519.59-1.179l.335-.997c.152-.399.428-.738.788-.968l.336-.194c.42-.215.9-.276 1.36-.17l1.22.344c.718.204 1.077.306 1.394.177c.318-.13.505-.454.878-1.101l.493-.857c.35-.607.525-.91.491-1.234s-.268-.584-.736-1.105l-1.031-1.152c-.252-.32-.431-.875-.431-1.375s.179-1.056.43-1.375l1.032-1.153c.468-.52.702-.781.736-1.105s-.14-.626-.49-1.234Z",
    "M15.52 12a3.5 3.5 0 1 1-7 0a3.5 3.5 0 0 1 7 0Z" };

static const char* IC_HEART[] = {
    "M12.62 20.81c-.34.12-.9.12-1.24 0C8.48 19.82 2 15.69 2 8.69C2 5.6 4.49 3.1 7.56 3.1c1.82 0 3.43.88 4.44 2.24c1.01-1.36 2.62-2.24 4.44-2.24C19.51 3.1 22 5.6 22 8.69c0 7-6.48 11.13-9.38 12.12Z" };

// Grab / pan hand (Material "pan_tool", 24x24, single filled path) — the grab cursor.
static const char* IC_HANDGRAB[] = {
    "M23 5.5V20c0 2.2-1.8 4-4 4h-7.3c-1.08 0-2.1-.43-2.85-1.19L1 14.83s1.26-1.23 1.3-1.25c.22-.19.49-.29.79-.29c.22 0 .42.06.6.16c.04.01 4.31 2.46 4.31 2.46V4c0-.83.67-1.5 1.5-1.5S11 3.17 11 4v7h1V1.5c0-.83.67-1.5 1.5-1.5S15 .67 15 1.5V11h1V2.5c0-.83.67-1.5 1.5-1.5s1.5.67 1.5 1.5V11h1V5.5c0-.83.67-1.5 1.5-1.5s1.5.67 1.5 1.5z" };

// About-page link-row icons (stroke, 24x24 viewBox).
static const char* IC_GLOBE[] = {
    "M2.5 12a9.5 9.5 0 1 0 19 0a9.5 9.5 0 1 0-19 0Z",
    "M8 12c0 5.25 1.79 9.5 4 9.5s4-4.25 4-9.5s-1.79-9.5-4-9.5s-4 4.25-4 9.5Z",
    "M3 9h18M3 15h18" };
static const char* IC_MAIL[] = {
    "M2.5 8c0-1.1.9-2 2-2h15c1.1 0 2 .9 2 2v8c0 1.1-.9 2-2 2h-15c-1.1 0-2-.9-2-2z",
    "m3.5 7.5l7.1 4.9c.85.6 2 .6 2.85 0L20.5 7.5" };
static const char* IC_GITHUB[] = {
    "M12 2C6.48 2 2 6.48 2 12c0 4.42 2.87 8.17 6.84 9.5c.5.09.68-.22.68-.48c0-.24-.01-.87-.01-1.71c-2.78.6-3.37-1.34-3.37-1.34c-.45-1.16-1.11-1.47-1.11-1.47c-.91-.62.07-.61.07-.61c1 .07 1.53 1.03 1.53 1.03c.89 1.53 2.34 1.09 2.91.83c.09-.65.35-1.09.63-1.34c-2.22-.25-4.55-1.11-4.55-4.94c0-1.09.39-1.98 1.03-2.68c-.1-.25-.45-1.27.1-2.65c0 0 .84-.27 2.75 1.02c.8-.22 1.65-.33 2.5-.33s1.7.11 2.5.33c1.91-1.29 2.75-1.02 2.75-1.02c.55 1.38.2 2.4.1 2.65c.64.7 1.03 1.59 1.03 2.68c0 3.84-2.34 4.69-4.57 4.94c.36.31.68.92.68 1.85c0 1.34-.01 2.42-.01 2.75c0 .27.18.58.69.48A10.01 10.01 0 0 0 22 12c0-5.52-4.48-10-10-10Z" };
static const char* IC_UPDATE[] = {
    "M3 12a9 9 0 0 1 15.5-6.2L21 8M21 3v5h-5",
    "M21 12a9 9 0 0 1-15.5 6.2L3 16m0 5v-5h5" };

// --- HugeIcons "Mouse Icons" pack (Figma Community / hugeicons, CC BY 4.0) -----
// UI glyphs (NOT cursors) — same source + 24x24 viewBox as the icons above, so they
// render through the same svgBuild path system. Used on the Buttons page.
static const char* IC_MOUSE_DEVICE[] = {   // hugeicons mouse-08: detailed mouse
    "M7.192 18.071c.152 1.913 1.667 3.538 3.62 3.778c.718.089 1.448.151 2.188.151s1.47-.062 2.188-.15c1.953-.241 3.467-1.866 3.62-3.779c.105-1.326.192-2.685.192-4.071s-.087-2.745-.193-4.071c-.151-1.913-1.666-3.538-3.62-3.778A18 18 0 0 0 13 6c-.74 0-1.47.062-2.188.15c-1.953.241-3.468 1.866-3.62 3.779C7.087 11.255 7 12.614 7 14s.087 2.745.192 4.071Z",
    "M13 9V7.5c0-1.886 0-2.828-.586-3.414S10.886 3.5 9 3.5H6.5A1.5 1.5 0 0 1 5 2",
    "M11.5 10.5c0-.466 0-.699.076-.883a1 1 0 0 1 .541-.54C12.301 9 12.534 9 13 9s.699 0 .883.076a1 1 0 0 1 .54.541c.077.184.077.417.077.883v1c0 .466 0 .699-.076.883a1 1 0 0 1-.541.54C13.699 13 13.466 13 13 13s-.699 0-.883-.076a1 1 0 0 1-.54-.541c-.077-.184-.077-.417-.077-.883z" };
static const char* IC_MOUSE_LEFT[] = {     // hugeicons mouse-left-click-01
    "M13.5 2v4m0 4v2",
    "M5 2C3.945 3.132 3.235 4.501 3 6",
    "M12 7.5c0-.466 0-.699.076-.883a1 1 0 0 1 .541-.54C12.801 6 13.034 6 13.5 6s.699 0 .883.076a1 1 0 0 1 .54.541c.077.184.077.417.077.883v1c0 .466 0 .699-.076.883a1 1 0 0 1-.541.54c-.184.077-.417.077-.883.077s-.699 0-.883-.076a1 1 0 0 1-.54-.541C12 9.199 12 8.966 12 8.5z",
    "M6.24 17.089c.19 2.391 2.084 4.422 4.525 4.723c.898.11 1.81.188 2.735.188s1.837-.078 2.735-.188c2.44-.301 4.334-2.332 4.524-4.723c.132-1.657.241-3.357.241-5.089s-.11-3.432-.24-5.089c-.19-2.391-2.084-4.422-4.525-4.723C15.337 2.078 14.425 2 13.5 2s-1.837.078-2.735.188c-2.44.3-4.335 2.332-4.524 4.723C6.109 8.568 6 10.268 6 12s.109 3.432.24 5.089Z" };
static const char* IC_MOUSE_RIGHT[] = {    // hugeicons mouse-right-click-01
    "M10.5 2v4m0 4v2",
    "M3.24 17.089c.19 2.391 2.084 4.422 4.525 4.723c.898.11 1.81.188 2.735.188s1.837-.078 2.735-.188c2.44-.301 4.334-2.332 4.524-4.723c.132-1.657.241-3.357.241-5.089s-.11-3.432-.24-5.089c-.19-2.391-2.084-4.422-4.525-4.723C12.337 2.078 11.425 2 10.5 2s-1.837.078-2.735.188c-2.44.3-4.335 2.332-4.524 4.723C3.109 8.568 3 10.268 3 12s.109 3.432.24 5.089Z",
    "M19 2c1.055 1.132 1.765 2.501 2 4",
    "M12 7.5c0-.466 0-.699-.076-.883a1 1 0 0 0-.541-.54C11.199 6 10.966 6 10.5 6s-.699 0-.883.076a1 1 0 0 0-.54.541C9 6.801 9 7.034 9 7.5v1c0 .466 0 .699.076.883a1 1 0 0 0 .541.54c.184.077.417.077.883.077s.699 0 .883-.076a1 1 0 0 0 .54-.541C12 9.199 12 8.966 12 8.5z" };

struct SvgIcon { const char* const* paths; int n; };
static const SvgIcon kIcons[6] = {
    { IC_SCROLL, 2 }, { IC_POINTER, 1 }, { IC_CLICK, 2 }, { IC_MOD, 1 }, { IC_GEN, 2 }, { IC_HEART, 1 }
};
// "Mouse Icons" pack, ready to use anywhere via drawSvg(). kMouseScrollIcon reuses
// the scroll-wheel mouse (hugeicons mouse-scroll-01 == IC_SCROLL).
static const SvgIcon kMouseDeviceIcon = { IC_MOUSE_DEVICE, 3 };
static const SvgIcon kMouseLeftIcon   = { IC_MOUSE_LEFT, 4 };
static const SvgIcon kMouseRightIcon  = { IC_MOUSE_RIGHT, 4 };
static const SvgIcon kMouseScrollIcon = { IC_SCROLL, 2 };
// Pick the glyph that best represents a physical button (middle = scroll wheel).
static const SvgIcon& mouseGlyphFor(int button) {
    return button == 3 ? kMouseScrollIcon : kMouseDeviceIcon;
}
static const SvgIcon kMouseIcon  = { IC_MOUSE, 2 };   // app / tray icon
static const SvgIcon kGlobeIcon  = { IC_GLOBE, 3 };
static const SvgIcon kMailIcon   = { IC_MAIL, 2 };
static const SvgIcon kGithubIcon = { IC_GITHUB, 1 };
static const SvgIcon kUpdateIcon = { IC_UPDATE, 2 };
static const wchar_t* const kPageNames[6] = { L"Scrolling", L"Pointer", L"Buttons", L"Modifier Keys", L"General", L"About" };
static const wchar_t* const kPageSubs[6] = {
    L"Momentum, speed, and scroll direction",
    L"Cursor movement and appearance",
    L"Remap extra mouse buttons to actions",
    L"Actions while holding a key",
    L"App startup and system behaviour",
    L"Version, credits, and support" };
static const int kNumPages = 6;
#define PAGE_ABOUT 5

// Keep this AHEAD of the newest published release, or the updater will offer to
// "update" a dev build back down to it. Latest release at time of writing: v0.2.0.
#define APP_VERSION L"0.3.0"
static const wchar_t* const URL_DONATE  = L"https://nischal-dahal.com.np/donate";
static const wchar_t* const URL_WEBSITE = L"https://nischal-dahal.com.np";
static const wchar_t* const URL_GITHUB  = L"https://github.com/broisnischal/smooly";
static const wchar_t* const CONTACT_EMAIL = L"nischaldahal01395@gmail.com";
// Updates come from this repo's GitHub releases and nowhere else — the host is checked
// before anything is downloaded, so a tampered release body can't point us elsewhere.
static const wchar_t* const UPDATE_API  = L"https://api.github.com/repos/broisnischal/smooly/releases/latest";
static const wchar_t* const UPDATE_HOST = L"github.com";

#define ID_ENABLE  1001
#define ID_SMOOTH  1002
#define ID_SPEED   1003
#define ID_ACCEL   1004
#define ID_REVERSE 1005
#define ID_HORIZ   1006
#define ID_SHAKE   1008
#define ID_THEME   1009
#define ID_SIZE    1010
#define ID_SHIFTH  1011
#define ID_MODCTRL 1012
#define ID_MODALT   1041
#define ID_GESTURE 1013
#define ID_PSPEED  1015
#define ID_NOACCEL 1016
#define ID_HSPEED  1023
#define ID_DONATE  1030
#define ID_WEBSITE 1031
#define ID_GITHUB  1032
#define ID_EMAIL   1033
#define ID_CAPTURE 1022
#define ID_DYN_BASE 3000   // dynamic button dropdowns: 3000 + mapIndex*8 + trigger(0..3)
#define ID_SEL_BASE 3700   // 3700 + mapIndex = Buttons-page selector pill
#define ID_DYN_REMOVE 3900 // 3900 + mapIndex = "remove this button"
#define ID_UPDATE   1034   // About page: check for updates
#define ID_AUTOUPD  1042   // General page: check for updates automatically
#define ID_EXCL_ADD  1040  // General page: pick a program to ignore
#define ID_EXCL_BASE 4000  // 4000 + index = "remove this excluded app"
#define ID_STARTUP 1007
#define ID_MASTER   1043   // General page: master on/off (same as the tray's Enabled)
#define ID_REVERSEH 1044   // Scrolling page: reverse horizontal only
#define ID_TILT     1045   // Scrolling page: what the tilt / thumb wheel does
#define ID_HOLDDLY  1046   // Buttons page (all buttons): hold delay
#define ID_DBLSPD   1047   // Buttons page (all buttons): double-click speed
#define ID_DRAGZONE 1048   // Buttons page (all buttons): drag dead zone
#define ID_INVDRAG  1049   // Buttons page (all buttons): invert Click + Drag
#define ID_EXPORT   1050   // General page: export settings to a file
#define ID_IMPORT   1051   // General page: import settings from a file
#define ID_EXCL_RUN 1052   // General page: ignore an app that is running now
#define HOTKEY_SETTINGS 1  // Ctrl+Alt+S
#define HOTKEY_PAUSE    2  // Ctrl+Alt+Shift+S
#define ID_SUB     1100
#define ID_FOOT    1101
#define WM_TRAY   (WM_APP + 1)
#define WM_CLOSE_APP (WM_APP + 3)   // really quit (WM_CLOSE only hides to the tray)
static UINT g_msgShowUI = 0;   // RegisterWindowMessage: a second copy asking us to surface
static UINT g_msgTaskbar = 0;  // "TaskbarCreated": Explorer restarted, the tray icon is gone
#define IDM_OPEN   2001
#define IDM_TOGGLE 2002
#define IDM_QUIT   2003
#define IDM_IGNORE 2004   // tray: ignore the last app in front

static int P(int v) { return (int)(v * S + 0.5); }   // scale a base-96 coordinate

static LONGLONG nowTicks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static double   ticksToMs(LONGLONG d) { return (double)d * 1000.0 / (double)g_qpcFreq; }

// Settings are plain ints that the UI writes and the hook reads; a stale or hand-edited
// config.ini must never index past a table, so every lookup goes through clampIdx.
static int clampIdx(int v, int n, int def) { return (v >= 0 && v < n) ? v : def; }
static int holdMs()     { return kHoldDelayMs[clampIdx(g_cfg.holdDelay, 4, 1)]; }
static int dblMs()      { int i = clampIdx(g_cfg.dblSpeed, 4, 1); return i == 3 ? (int)GetDoubleClickTime() : kDblClickMs[i]; }
static int dragPx()     { return kDragZonePx[clampIdx(g_cfg.dragZone, 4, 1)]; }
static int gestPx()     { int g = kGestureMinPx + (dragPx() - 6) * 2; return g < 12 ? 12 : g; }
static double stepPx()  { return kStepBySpeed[clampIdx(g_cfg.speed, 5, 1)]; }
static double hMulCfg() { return kHSpeedMul[clampIdx(g_cfg.hspeed, 3, 1)]; }
static int modMask() {
    int m = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) m |= 1;
    if (GetAsyncKeyState(VK_SHIFT)   & 0x8000) m |= 2;
    if (GetAsyncKeyState(VK_MENU)    & 0x8000) m |= 4;
    if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) m |= 8;
    return m;
}

// ------------------------------------------------------------------ config I/O
static std::wstring cfgPath() {
    wchar_t buf[MAX_PATH]; buf[0] = 0;
    GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    std::wstring dir = std::wstring(buf) + L"\\smooly";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\config.ini";
}

static bool IsStartupOn();

static void LoadConfig() {
    std::wstring p = cfgPath();
    // A crash or power cut mid-save can leave config.ini missing; SaveConfig keeps the
    // previous good copy next to it, so fall back to that before seeding defaults.
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES)
        CopyFileW((p + L".bak").c_str(), p.c_str(), TRUE);
    // Up to 0.3.0 "enabled" was the Scrolling page's smooth-scroll switch. It is the master
    // switch now, so an old config carries its value over to scrollOn instead.
    bool hasScrollOn = (int)GetPrivateProfileIntW(L"scroll", L"scrollOn", -1, p.c_str()) != -1;
    g_cfg.enabled    = GetPrivateProfileIntW(L"scroll", L"enabled",    1, p.c_str());
    g_cfg.scrollOn   = GetPrivateProfileIntW(L"scroll", L"scrollOn",   1, p.c_str());
    if (!hasScrollOn) { g_cfg.scrollOn = g_cfg.enabled; g_cfg.enabled = 1; }
    g_cfg.smoothness = GetPrivateProfileIntW(L"scroll", L"smoothness", 3, p.c_str());
    g_cfg.speed      = GetPrivateProfileIntW(L"scroll", L"speed",      1, p.c_str());
    g_cfg.accel      = GetPrivateProfileIntW(L"scroll", L"accel",      2, p.c_str());
    g_cfg.reverse    = GetPrivateProfileIntW(L"scroll", L"reverse",    0, p.c_str());
    g_cfg.horizontal = GetPrivateProfileIntW(L"scroll", L"horizontal", 1, p.c_str());
    g_cfg.shiftHoriz = GetPrivateProfileIntW(L"scroll", L"shiftHoriz", 1, p.c_str());
    g_cfg.hspeed     = GetPrivateProfileIntW(L"scroll", L"hspeed",     1, p.c_str());
    g_cfg.reverseH   = GetPrivateProfileIntW(L"scroll", L"reverseH",   0, p.c_str());
    // "Smooth the tilt wheel" off used to mean native tilt; that is now a tilt mode.
    g_cfg.tilt       = GetPrivateProfileIntW(L"scroll", L"tilt", g_cfg.horizontal ? 0 : 1, p.c_str());
    g_cfg.tilt       = clampIdx(g_cfg.tilt, kNumTiltActions, 0);
    g_cfg.holdDelay  = clampIdx(GetPrivateProfileIntW(L"buttons2", L"holdDelay", 1, p.c_str()), 4, 1);
    g_cfg.dblSpeed   = clampIdx(GetPrivateProfileIntW(L"buttons2", L"dblSpeed",  1, p.c_str()), 4, 1);
    g_cfg.dragZone   = clampIdx(GetPrivateProfileIntW(L"buttons2", L"dragZone",  1, p.c_str()), 4, 1);
    g_cfg.invertDrag = GetPrivateProfileIntW(L"buttons2", L"invertDrag", 0, p.c_str());
    g_cfg.ctrlTurbo  = GetPrivateProfileIntW(L"scroll", L"ctrlTurbo",  0, p.c_str());
    // Migrate the old boolean Ctrl-turbo into the richer per-modifier setting.
    g_cfg.modCtrl    = GetPrivateProfileIntW(L"scroll", L"modCtrl", g_cfg.ctrlTurbo ? 1 : 0, p.c_str());
    g_cfg.modAlt     = GetPrivateProfileIntW(L"scroll", L"modAlt",  0, p.c_str());
    if (g_cfg.modCtrl < 0 || g_cfg.modCtrl >= kNumModActions) g_cfg.modCtrl = 0;
    if (g_cfg.modAlt  < 0 || g_cfg.modAlt  >= kNumModActions) g_cfg.modAlt  = 0;
    g_cfg.gestures   = GetPrivateProfileIntW(L"scroll", L"gestures",   0, p.c_str());
    g_cfg.shake      = GetPrivateProfileIntW(L"scroll", L"shake",      1, p.c_str());
    g_cfg.startup    = IsStartupOn() ? 1 : 0;   // the registry, not the ini, is the truth here
    g_cfg.autoUpdate = GetPrivateProfileIntW(L"scroll", L"autoUpdate", 1, p.c_str());
    wchar_t tb[128];
    GetPrivateProfileStringW(L"cursor", L"theme", L"", tb, 128, p.c_str());
    g_cfg.theme = tb;
    g_cfg.size  = GetPrivateProfileIntW(L"cursor", L"size", 1, p.c_str());
    g_cfg.pointerSpeed = GetPrivateProfileIntW(L"pointer", L"speed",   0, p.c_str());
    g_cfg.noAccel      = GetPrivateProfileIntW(L"pointer", L"noAccel", 0, p.c_str());
    g_cfg.exclude.clear(); g_cfg.exclMode.clear();
    int ex = GetPrivateProfileIntW(L"exclude", L"count", 0, p.c_str());
    if (ex > kMaxExclusions) ex = kMaxExclusions;
    for (int i = 0; i < ex; i++) {
        wchar_t k[16], v[MAX_PATH]; wsprintfW(k, L"e%d", i);
        GetPrivateProfileStringW(L"exclude", k, L"", v, MAX_PATH, p.c_str());
        wsprintfW(k, L"m%d", i);
        int md = clampIdx(GetPrivateProfileIntW(L"exclude", k, 0, p.c_str()), kNumExclModes, 0);
        if (v[0]) { g_cfg.exclude.push_back(v); g_cfg.exclMode.push_back(md); }
    }
    g_exclGen.fetch_add(1);
    g_maps.clear();
    int n = GetPrivateProfileIntW(L"buttons", L"count", -1, p.c_str());
    if (n < 0) {                              // first run: seed MMF-style defaults so it works out of the box
        g_maps.push_back({ 4 });              // Back  — native click
        BtnMap b5{ 5 }; b5.scroll = 2; b5.drag = 1;   // Forward — hold+scroll = Zoom, hold+drag = Scroll (pan)
        g_maps.push_back(b5);
    }
    else for (int i = 0; i < n; i++) {
        wchar_t k[16]; BtnMap m;
        wsprintfW(k, L"b%d", i);  m.button = GetPrivateProfileIntW(L"buttons", k, 4, p.c_str());
        wsprintfW(k, L"c%d", i);  m.click  = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"d%d", i);  m.dbl    = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"tr%d", i); m.tri    = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"h%d", i);  m.hold   = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"s%d", i);  m.scroll = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"g%d", i);  m.drag   = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"kc%d", i); m.keyC   = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"kd%d", i); m.keyD   = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"kt%d", i); m.keyT   = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"kh%d", i); m.keyH   = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wchar_t tb[512];
        wsprintfW(k, L"tc%d", i); GetPrivateProfileStringW(L"buttons", k, L"", tb, 512, p.c_str()); m.txtC = tb;
        wsprintfW(k, L"td%d", i); GetPrivateProfileStringW(L"buttons", k, L"", tb, 512, p.c_str()); m.txtD = tb;
        wsprintfW(k, L"tt%d", i); GetPrivateProfileStringW(L"buttons", k, L"", tb, 512, p.c_str()); m.txtT = tb;
        wsprintfW(k, L"th%d", i); GetPrivateProfileStringW(L"buttons", k, L"", tb, 512, p.c_str()); m.txtH = tb;
        wsprintfW(k, L"gu%d", i); m.gU = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"gd%d", i); m.gD = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"gl%d", i); m.gL = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        wsprintfW(k, L"gr%d", i); m.gR = GetPrivateProfileIntW(L"buttons", k, 0, p.c_str());
        if (m.button < 3 || m.button > 5) continue;   // drop any primary/secondary map from older configs
        auto fix = [](int& a, int n) { a = clampIdx(a, n, 0); };
        fix(m.click, kNumButtonActions); fix(m.dbl, kNumButtonActions); fix(m.tri, kNumButtonActions); fix(m.hold, kNumButtonActions);
        fix(m.scroll, kNumScrollActions); fix(m.drag, kNumDragActions);
        fix(m.gU, kNumGestureActions); fix(m.gD, kNumGestureActions); fix(m.gL, kNumGestureActions); fix(m.gR, kNumGestureActions);
        g_maps.push_back(m);
    }
}

static void SaveConfig() {
    std::wstring p = cfgPath();
    // Keep the last good copy: WritePrivateProfileString rewrites the file key by key,
    // so an interrupted save is the one way settings get lost.
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES)
        CopyFileW(p.c_str(), (p + L".bak").c_str(), FALSE);
    auto W = [&](const wchar_t* k, int v) {
        wchar_t b[16]; wsprintfW(b, L"%d", v);
        WritePrivateProfileStringW(L"scroll", k, b, p.c_str());
    };
    W(L"enabled", g_cfg.enabled);   W(L"scrollOn", g_cfg.scrollOn);   W(L"smoothness", g_cfg.smoothness);
    W(L"reverseH", g_cfg.reverseH); W(L"tilt", g_cfg.tilt);
    W(L"speed",   g_cfg.speed);     W(L"accel",      g_cfg.accel);
    W(L"reverse", g_cfg.reverse);   W(L"horizontal", g_cfg.horizontal);
    W(L"shiftHoriz", g_cfg.shiftHoriz); W(L"hspeed", g_cfg.hspeed);
    W(L"ctrlTurbo", g_cfg.ctrlTurbo);
    W(L"modCtrl", g_cfg.modCtrl);   W(L"modAlt", g_cfg.modAlt);
    W(L"gestures", g_cfg.gestures);
    W(L"shake",   g_cfg.shake);
    W(L"startup", g_cfg.startup);
    W(L"autoUpdate", g_cfg.autoUpdate);
    WritePrivateProfileStringW(L"cursor", L"theme", g_cfg.theme.c_str(), p.c_str());
    auto Wc = [&](const wchar_t* sec, const wchar_t* k, int v) {
        wchar_t b[16]; wsprintfW(b, L"%d", v); WritePrivateProfileStringW(sec, k, b, p.c_str());
    };
    Wc(L"cursor",  L"size",    g_cfg.size);
    Wc(L"pointer", L"speed",   g_cfg.pointerSpeed);
    Wc(L"pointer", L"noAccel", g_cfg.noAccel);
    Wc(L"buttons2", L"holdDelay",  g_cfg.holdDelay);
    Wc(L"buttons2", L"dblSpeed",   g_cfg.dblSpeed);
    Wc(L"buttons2", L"dragZone",   g_cfg.dragZone);
    Wc(L"buttons2", L"invertDrag", g_cfg.invertDrag);
    WritePrivateProfileStringW(L"exclude", nullptr, nullptr, p.c_str());   // clear stale entries
    Wc(L"exclude", L"count", (int)g_cfg.exclude.size());
    for (size_t i = 0; i < g_cfg.exclude.size(); i++) {
        wchar_t k[16]; wsprintfW(k, L"e%d", (int)i);
        WritePrivateProfileStringW(L"exclude", k, g_cfg.exclude[i].c_str(), p.c_str());
        wsprintfW(k, L"m%d", (int)i);
        Wc(L"exclude", k, i < g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0);
    }
    WritePrivateProfileStringW(L"buttons", nullptr, nullptr, p.c_str());   // clear stale entries
    Wc(L"buttons", L"count", (int)g_maps.size());
    for (size_t i = 0; i < g_maps.size(); i++) {
        wchar_t k[16]; const BtnMap& m = g_maps[i];
        wsprintfW(k, L"b%d", (int)i);  Wc(L"buttons", k, m.button);
        wsprintfW(k, L"c%d", (int)i);  Wc(L"buttons", k, m.click);
        wsprintfW(k, L"d%d", (int)i);  Wc(L"buttons", k, m.dbl);
        wsprintfW(k, L"tr%d", (int)i); Wc(L"buttons", k, m.tri);
        wsprintfW(k, L"h%d", (int)i);  Wc(L"buttons", k, m.hold);
        wsprintfW(k, L"s%d", (int)i);  Wc(L"buttons", k, m.scroll);
        wsprintfW(k, L"g%d", (int)i);  Wc(L"buttons", k, m.drag);
        wsprintfW(k, L"kc%d", (int)i); Wc(L"buttons", k, m.keyC);
        wsprintfW(k, L"kd%d", (int)i); Wc(L"buttons", k, m.keyD);
        wsprintfW(k, L"kt%d", (int)i); Wc(L"buttons", k, m.keyT);
        wsprintfW(k, L"kh%d", (int)i); Wc(L"buttons", k, m.keyH);
        wsprintfW(k, L"tc%d", (int)i); WritePrivateProfileStringW(L"buttons", k, m.txtC.c_str(), p.c_str());
        wsprintfW(k, L"td%d", (int)i); WritePrivateProfileStringW(L"buttons", k, m.txtD.c_str(), p.c_str());
        wsprintfW(k, L"tt%d", (int)i); WritePrivateProfileStringW(L"buttons", k, m.txtT.c_str(), p.c_str());
        wsprintfW(k, L"th%d", (int)i); WritePrivateProfileStringW(L"buttons", k, m.txtH.c_str(), p.c_str());
        wsprintfW(k, L"gu%d", (int)i); Wc(L"buttons", k, m.gU);
        wsprintfW(k, L"gd%d", (int)i); Wc(L"buttons", k, m.gD);
        wsprintfW(k, L"gl%d", (int)i); Wc(L"buttons", k, m.gL);
        wsprintfW(k, L"gr%d", (int)i); Wc(L"buttons", k, m.gR);
    }
}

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
        while (i < a.size() && a[i] != L'.') i++;   if (i < a.size()) i++;
        while (j < b.size() && b[j] != L'.') j++;   if (j < b.size()) j++;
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

// Which parts of smooly an app opted out of: bit 1 = scrolling, bit 2 = buttons.
// Caller must not hold g_mutex.
static int exclFlagsFor(const std::wstring& exe) {
    if (exe.empty()) return 0;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (size_t i = 0; i < g_cfg.exclude.size(); i++)
        if (_wcsicmp(g_cfg.exclude[i].c_str(), exe.c_str()) == 0) {
            int md = i < g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0;
            return md == 1 ? 1 : md == 2 ? 2 : 3;
        }
    return 0;
}

// The foreground flag only covers "Ignore everything": it keeps pointer-level features
// (shake-to-locate, held-button drags) out of a fullscreen game. Wheel and button
// decisions use the window under the cursor instead (see rootUnder), because that is
// the window Windows actually delivers them to.
static void RefreshExcluded() {
    g_appExcluded.store(exclFlagsFor(exeNameOf(GetForegroundWindow())) == 3);
}

// Last app the user worked in (not the shell, not smooly): what the tray offers to ignore.
// Clicking the tray icon makes the taskbar the foreground, so it has to be remembered.
static std::wstring g_lastAppExe;   // GUI thread only (FgProc runs on it)
static void CALLBACK FgProc(HWINEVENTHOOK, DWORD, HWND w, LONG, LONG, DWORD, DWORD) {
    RefreshExcluded();
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (!w || pid == GetCurrentProcessId()) return;
    wchar_t cls[64] = {}; GetClassNameW(w, cls, 63);
    if (!lstrcmpW(cls, L"Shell_TrayWnd") || !lstrcmpW(cls, L"Shell_SecondaryTrayWnd") || !lstrcmpW(cls, L"NotifyIconOverflowWindow")
        || !lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW") || !lstrcmpW(cls, L"#32768")) return;
    std::wstring n = exeNameOf(w);
    if (!n.empty()) g_lastAppExe = n;
}

// ------------------------------------------------------------------ cursor roles
// Every standard system cursor role: theme filename, registry value, OCR id, and
// whether it's animated (.ani — can't be runtime-scaled without losing animation).
// Default filenames follow the Bibata/clickgen convention; install.inf overrides.
struct ThemeRole { const wchar_t* key; const wchar_t* file; const wchar_t* reg; DWORD ocr; bool anim; };
static const ThemeRole kThemeRoles[] = {
    { L"pointer",     L"Pointer.cur",     L"Arrow",       OCR_NORMAL,      false },
    { L"help",        L"Help.cur",        L"Help",        OCR_HELP,        false },
    { L"work",        L"Work.ani",        L"AppStarting", OCR_APPSTARTING, true  },
    { L"busy",        L"Busy.ani",        L"Wait",        OCR_WAIT,        true  },
    { L"cross",       L"Cross.cur",       L"Crosshair",   OCR_CROSS,       false },
    { L"text",        L"Text.cur",        L"IBeam",       OCR_IBEAM,       false },
    { L"unavailable", L"Unavailable.cur", L"No",          OCR_NO,          false },
    { L"vert",        L"Vert.cur",        L"SizeNS",      OCR_SIZENS,      false },
    { L"horz",        L"Horz.cur",        L"SizeWE",      OCR_SIZEWE,      false },
    { L"dgn1",        L"Dgn1.cur",        L"SizeNWSE",    OCR_SIZENWSE,    false },
    { L"dgn2",        L"Dgn2.cur",        L"SizeNESW",    OCR_SIZENESW,    false },
    { L"move",        L"Move.cur",        L"SizeAll",     OCR_SIZEALL,     false },
    { L"alternate",   L"Alternate.cur",   L"UpArrow",     OCR_UP,          false },
    { L"link",        L"Link.cur",        L"Hand",        OCR_HAND,        false },
};
static const int kNumRoles = (int)(sizeof(kThemeRoles) / sizeof(kThemeRoles[0]));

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

// Build a crisp scaled copy of a cursor from an explicit source handle (NOT the
// live system cursor — scaling the live one each frame would compound). Recovers
// true straight alpha by rendering the cursor over black and over white and taking
// the per-pixel difference, so BOTH alpha and mask cursors (incl. the default Windows
// arrow) come out with correct transparency — no black box — then bicubic-scales.
static HCURSOR MakeScaledCursor(HCURSOR src, double scale) {
    if (!src) return nullptr;
    ICONINFO ii = {};
    if (!GetIconInfo(src, &ii)) return nullptr;

    BITMAP bm = {};
    int baseW = 32, baseH = 32;
    if (ii.hbmColor && GetObject(ii.hbmColor, sizeof(bm), &bm)) { baseW = bm.bmWidth; baseH = bm.bmHeight; }
    else if (ii.hbmMask && GetObject(ii.hbmMask, sizeof(bm), &bm)) { baseW = bm.bmWidth; baseH = bm.bmHeight / 2; }
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask)  DeleteObject(ii.hbmMask);
    int w = (int)(baseW * scale + 0.5), h = (int)(baseH * scale + 0.5);
    if (w < 1) w = 1; if (h < 1) h = 1;
    int hotX = (int)(ii.xHotspot * scale + 0.5), hotY = (int)(ii.yHotspot * scale + 0.5);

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

    std::vector<BYTE> base((size_t)baseW * baseH * 4);   // straight BGRA
    for (size_t i = 0; i < base.size(); i += 4) {
        int d = (onWhite[i] - onBlack[i]) + (onWhite[i + 1] - onBlack[i + 1]) + (onWhite[i + 2] - onBlack[i + 2]);
        int a = 255 - d / 3; if (a < 0) a = 0; else if (a > 255) a = 255;
        for (int c = 0; c < 3; c++) {                    // un-premultiply the over-black color
            int v = a > 0 ? onBlack[i + c] * 255 / a : 0;
            base[i + c] = (BYTE)(v > 255 ? 255 : v);
        }
        base[i + 3] = (BYTE)a;
    }

    HCURSOR out = nullptr;
    Gdiplus::Bitmap srcBmp(baseW, baseH, baseW * 4, PixelFormat32bppARGB, base.data());
    Gdiplus::Bitmap dst(w, h, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&dst);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.DrawImage(&srcBmp, 0, 0, w, h);
    }
    Gdiplus::Rect rc(0, 0, w, h);
    Gdiplus::BitmapData bd;
    if (dst.LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        std::vector<BYTE> outBits((size_t)w * h * 4);
        for (int y = 0; y < h; y++)
            memcpy(outBits.data() + (size_t)y * w * 4, (BYTE*)bd.Scan0 + (size_t)y * bd.Stride, (size_t)w * 4);
        dst.UnlockBits(&bd);
        out = CursorFromARGB(outBits.data(), w, h, hotX, hotY);
    }
    return out;
}

// Snapshot the currently-displayed cursors as the stable base for a shake zoom,
// so every animation frame scales from these (fixed) copies — no compounding.
static HCURSOR g_shakeBase[16] = {};
static void CaptureShakeBase() {
    for (int i = 0; i < kNumRoles; i++)
        g_shakeBase[i] = CopyCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(kThemeRoles[i].ocr)));
}
static void FreeShakeBase() {
    for (int i = 0; i < kNumRoles; i++) {
        if (g_shakeBase[i]) DestroyCursor(g_shakeBase[i]);
        g_shakeBase[i] = nullptr;
    }
}

// Called on every raw mouse move (hook thread only -> plain statics are safe).
static void DetectShake(const MSLLHOOKSTRUCT* ms) {
    if (!g_cfg.shake) return;
    static LONG     sLastX = 0;   static int  sSign = 0;   static bool sInit = false;
    static LONGLONG sRev[8] = {}; static int  sRevN = 0;

    LONG x = ms->pt.x;
    if (!sInit) { sLastX = x; sInit = true; return; }
    LONG dx = x - sLastX; sLastX = x;
    if ((dx < 0 ? -dx : dx) < kShakeMinDx) return;

    int sign = dx > 0 ? 1 : -1;
    if (sSign != 0 && sign != sSign) {                 // a direction reversal
        LONGLONG now = nowTicks();
        sRev[sRevN++ & 7] = now;
        int cnt = 0;
        for (LONGLONG t : sRev)
            if (t != 0 && ticksToMs(now - t) <= kShakeWindowMs) cnt++;
        if (cnt >= kShakeMinReversals) {
            g_bigUntil.store(now + (LONGLONG)kShakeHoldMs * g_qpcFreq / 1000);
            if (g_wake) SetEvent(g_wake);      // unpark the anim thread to run the zoom
        }
    }
    sSign = sign;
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
static std::vector<std::wstring> themeBases() {   // where themes live, bundled first
    std::vector<std::wstring> v;
    v.push_back(exeDir() + L"\\cursors");
    wchar_t ad[MAX_PATH];
    if (GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH))
        v.push_back(std::wstring(ad) + L"\\smooly\\cursors");
    return v;
}
static bool hasCursorFiles(const std::wstring& dir) {
    return fileExists(dir + L"\\install.inf") || fileExists(dir + L"\\Pointer.cur");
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
            bool dup = false;
            for (auto& e : out) if (e == n) { dup = true; break; }
            if (!dup) out.push_back(n);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return out;
}
static std::wstring resolveFile(const std::wstring& dir, const ThemeRole& r) {
    std::wstring inf = dir + L"\\install.inf";
    if (fileExists(inf)) {
        wchar_t buf[128];
        GetPrivateProfileStringW(L"Strings", r.key, r.file, buf, 128, inf.c_str());
        std::wstring f = buf;
        while (!f.empty() && (f.front() == L' ' || f.front() == L'"')) f.erase(f.begin());
        while (!f.empty() && (f.back()  == L' ' || f.back()  == L'"')) f.pop_back();
        if (!f.empty()) return f;
    }
    return r.file;
}

static int sizeClamp() { return (g_cfg.size >= 0 && g_cfg.size < 4) ? g_cfg.size : 1; }

// How much to runtime-scale the base (registry) cursors for the chosen size.
// Native folders (Regular/Large/Extra-Large of a theme) need no scaling; "Small"
// has no bundled folder so it's scaled down from Regular, and every size of the
// bare Windows scheme is scaled from the OS defaults.
static double currentResidual() {
    int sz = sizeClamp();
    if (g_cfg.theme.empty() || g_cfg.theme == L"Windows Default") return kSizeScale[sz];
    std::wstring d = findThemeDir(g_cfg.theme);
    if (d.empty()) return 1.0;
    bool native = dirExists(d + L"\\" + kSizeNames[sz]);   // "Small" never has a native folder
    return native ? 1.0 : kSizeScale[sz];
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

// Runtime-scale the current base cursors in place for the chosen size (skips the
// animated .ani roles). For a downscale we source from the theme's Extra-Large art
// when available — downscaling from the largest render keeps small cursors crisp.
static void ApplyResidualScale() {
    double r = currentResidual();
    if (r == 1.0) return;

    std::wstring hiDir;
    if (!(g_cfg.theme.empty() || g_cfg.theme == L"Windows Default")) {
        std::wstring d = findThemeDir(g_cfg.theme);
        if (!d.empty()) hiDir = themeContentDir(d, 3);   // Extra-Large (or largest available)
    }

    for (auto& role : kThemeRoles) {
        if (role.anim) continue;
        HCURSOR base = LoadCursorW(nullptr, MAKEINTRESOURCEW(role.ocr));   // current (target-size) cursor
        HCURSOR src = base; HCURSOR owned = nullptr; double s = r;

        if (r < 1.0 && !hiDir.empty()) {
            std::wstring path = hiDir + L"\\" + resolveFile(hiDir, role);
            HCURSOR hi = (HCURSOR)LoadImageW(nullptr, path.c_str(), IMAGE_CURSOR, 0, 0, LR_LOADFROMFILE);
            int bw = cursorWidth(base), hw = cursorWidth(hi);
            if (hi && bw > 0 && hw > 0) { s = r * (double)bw / hw; src = hi; owned = hi; }
            else if (hi) DestroyCursor(hi);
        }

        HCURSOR scaled = MakeScaledCursor(src, s);
        if (scaled) SetSystemCursor(scaled, role.ocr);
        if (owned) DestroyCursor(owned);
    }
}
// Reload the active theme from the registry, then reapply the size scaling.
static void ReassertCursors() {
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_SENDCHANGE);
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
    if (name.empty() || name == L"Windows Default") {      // revert to system cursors
        setStr(nullptr, L"");
        for (auto& r : kThemeRoles) setStr(r.reg, L"");
    } else {
        std::wstring dir = findThemeDir(name);
        if (dir.empty()) { ok = false; }
        else {
            std::wstring content = themeContentDir(dir, g_cfg.size);
            setStr(nullptr, name);
            for (auto& r : kThemeRoles) {
                std::wstring path = content + L"\\" + resolveFile(content, r);
                setStr(r.reg, fileExists(path) ? path : std::wstring());
            }
        }
    }
    RegCloseKey(k);
    if (ok) {
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
        ApplyResidualScale();   // apply the chosen size (e.g. Small) on top of the base scheme
    }
    return ok;
}

// g_maps is written by the GUI thread and read by the hook thread: hold g_mutex
// for hook-side reads and GUI-side writes (GUI-side reads need no lock).
static BtnMap* findMap(int button) {
    for (auto& m : g_maps) if (m.button == button) return &m;
    return nullptr;
}
// The action that reproduces a button's native click. ACT_NATIVE_LEFT/RIGHT are
// internal-only codes (not in the UI list) for a real left/right click, used when a
// remapped primary button's Click is left at "Default".
static int nativeClick(int button) {
    switch (button) { case 1: return ACT_NATIVE_LEFT; case 2: return ACT_NATIVE_RIGHT; case 3: return 1; case 4: return 4; default: return 5; }
}
static void fireAct(int action, int combo, const std::wstring& text);
static void MouseBtnUp(int a);   // release a mouse button held by a Hold gesture (defined with the emitters)

static void wakeAnim() { if (g_wake) SetEvent(g_wake); }

// Distance a drag curve v' = -a·v^b covers while decaying from v0 down to vs.
// (The closed-form integral of the solved drag equation — see DragCurve in MMF.)
static double dragDistance(double v0, double a, double b, double vs) {
    if (v0 <= vs || a <= 0.0) return 0.0;
    if (std::fabs(b - 1.0) < 1e-9) return (v0 - vs) / a;
    if (std::fabs(b - 2.0) < 1e-9) return std::log(v0 / vs) / a;
    double e = 2.0 - b;
    return (std::pow(v0, e) - std::pow(vs, e)) / (a * e);
}
// Inverse: the entry speed whose drag curve covers exactly `d`.
static double dragSpeedForDistance(double d, double a, double b, double vs) {
    if (d <= 0.0 || a <= 0.0) return vs;
    if (std::fabs(b - 1.0) < 1e-9) return vs + a * d;
    if (std::fabs(b - 2.0) < 1e-9) return vs * std::exp(a * d);
    double e = 2.0 - b;
    return std::pow(std::pow(vs, e) + a * e * d, 1.0 / e);
}

// Add scroll distance to an axis and (re)plan its hybrid curve. Caller holds g_mutex.
// The cruise speed never drops below what the axis is already doing, so a burst of
// notches reads as one continuously accelerating motion instead of restarting; and
// the cruise/drag split is sized so the two phases together land exactly on `rem`.
static void queueScroll(ScrollAxis& ax, double dist, double cap, double rOverride = 0.0) {
    if ((dist > 0 && ax.rem < 0) || (dist < 0 && ax.rem > 0)) { ax.rem = 0; ax.vel = 0; ax.cruise = 0; }  // crisp reversal
    ax.rem += dist;
    if (ax.rem >  cap) ax.rem =  cap;
    if (ax.rem < -cap) ax.rem = -cap;

    double baseMs;
    if (rOverride > 0.0) {        // drag-pan: short cruise + heavy drag, tracks the hand
        baseMs = rOverride; ax.a = kDragPanA; ax.b = kDragPanB; ax.vs = kDragPanVs;
    } else {
        int s = (g_cfg.smoothness >= 1 && g_cfg.smoothness <= 5) ? g_cfg.smoothness : 3;
        baseMs = kBaseMsBySmoothness[s]; ax.a = kDragCoef[s]; ax.b = kDragExp[s]; ax.vs = kDragStop[s];
    }

    double D = std::fabs(ax.rem);
    if (D <= 0.0) { ax.vel = 0; ax.cruise = 0; return; }

    double v = D / baseMs, cur = std::fabs(ax.vel);
    if (v < cur) v = cur;                       // never decelerate on a fresh notch

    double dd = dragDistance(v, ax.a, ax.b, ax.vs);
    if (dd >= D) {                              // the tail alone would overshoot: enter slower
        v = dragSpeedForDistance(D, ax.a, ax.b, ax.vs);
        ax.cruise = 0.0;
    } else {
        ax.cruise = D - dd;                     // cruise pays the rest, then drag decelerates
    }
    ax.vel = (ax.rem > 0) ? v : -v;
    wakeAnim();
}

// Release momentum: hand the release velocity straight to a drag curve and let the
// physics decide how far it coasts — a fast flick travels far, a slow one barely moves.
static void launchInertia(ScrollAxis& ax, double vel /*units/ms*/, double cap) {
    if (vel > -kInertiaMinVel && vel < kInertiaMinVel) return;   // too slow -> stop dead
    ax.a = kDragPanA; ax.b = kDragPanB; ax.vs = kDragPanVs;
    ax.cruise = 0.0;
    double d = dragDistance(std::fabs(vel), ax.a, ax.b, ax.vs);
    if (d > cap) d = cap;
    ax.rem = (vel > 0) ? d : -d;
    ax.vel = vel;
    wakeAnim();
}

// Everything the hook needs to know about the window under the cursor, resolved once
// per top-level window. Hook thread only.
//   prot  — elevated / protected process: injected wheel events can't reach it (UIPI),
//           so swallowing its notches would kill scrolling (Task Manager, regedit,
//           admin terminals). Pass raw input through instead.
//   own   — smooly's own settings window.
//   popup — a combo-box drop-down or a menu. Both move one item per wheel MESSAGE, not
//           per 120 units, so a smoothed notch (a dozen small messages) jumped ~30 rows.
//   excl  — exclusion bits for the app (1 scrolling, 2 buttons).
struct RootInfo { HWND root = nullptr; bool prot = false, own = false, popup = false; int excl = 0; };
static RootInfo rootUnder(POINT pt) {
    static RootInfo last; static int lastGen = 0;
    static POINT    lastPt = { LONG_MIN, LONG_MIN };
    static LONGLONG lastAt = 0;
    // WindowFromPoint is a desktop-wide hit test and by far the most expensive thing
    // on this hook's hot path — and a low-level hook that overruns LowLevelHooksTimeout
    // gets silently dropped by Windows (the "scrolling randomly went native" failure
    // the HookThread watchdog exists to paper over). Scrolling happens with a
    // stationary cursor, so caching on the point removes the call from nearly every
    // notch of a burst; the short expiry keeps us honest if the window under a parked
    // cursor changes (a dialog opening, say).
    LONGLONG now = nowTicks();
    int gen = g_exclGen.load();
    if (gen == lastGen && pt.x == lastPt.x && pt.y == lastPt.y && lastAt && ticksToMs(now - lastAt) < 200.0)
        return last;
    lastPt = pt; lastAt = now;
    HWND w = WindowFromPoint(pt);
    HWND root = w ? GetAncestor(w, GA_ROOT) : nullptr;
    if (root == last.root && gen == lastGen) return last;
    lastGen = gen;
    RootInfo ri; ri.root = root;
    if (root) {
        ri.own = (g_wnd && root == g_wnd);
        wchar_t cls[32] = {}; GetClassNameW(root, cls, 31);
        ri.popup = !lstrcmpW(cls, L"ComboLBox") || !lstrcmpW(cls, L"#32768");
        DWORD pid = 0; GetWindowThreadProcessId(root, &pid);
        if (pid && pid != GetCurrentProcessId()) {
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (h) CloseHandle(h);
            else ri.prot = (GetLastError() == ERROR_ACCESS_DENIED);
            if (!ri.prot) ri.excl = exclFlagsFor(exeNameOf(root));
        }
    }
    last = ri;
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
static bool clickPassNative(POINT pt) {
    HWND w = WindowFromPoint(pt);
    if (!w) return false;
    HWND root = GetAncestor(w, GA_ROOT);
    if (g_wnd && root == g_wnd) return true;
    wchar_t cls[64] = {}; GetClassNameW(root, cls, 63);
    return !lstrcmpW(cls, L"Shell_TrayWnd") || !lstrcmpW(cls, L"Shell_SecondaryTrayWnd");
}

static void EmitWheel(bool horiz, int amount);   // defined with the other emitters
static std::atomic<int> g_displayGen{0};          // bumped on WM_DISPLAYCHANGE (refresh-rate cache)

// The VK a "Hold Ctrl/Shift/Alt/Win" action keeps down.
static int modVk(int a) {
    switch (a) { case 10: return VK_CONTROL; case 11: return VK_SHIFT; case 12: return VK_MENU; case 13: return VK_LWIN; }
    return 0;
}
// Queue discrete steps (volume / tab / desktop) for the anim thread.
static void queueSteps(std::atomic<int>& q, int n) { if (n) { q.fetch_add(n); wakeAnim(); } }

// ------------------------------------------------------------------ engine
LRESULT CALLBACK MouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    static bool suppressUp = false;   // swallow the release of a click we turned into a gesture
    if (nCode != HC_ACTION) return CallNextHookEx(g_hook, nCode, wParam, lParam);

    auto* ms = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
    if (ms->dwExtraInfo == kInjectTag)             // our own synthetic input: pass through
        return CallNextHookEx(g_hook, nCode, wParam, lParam);

    // Master switch off (tray, General page, Ctrl+Alt+Shift+S): hands off entirely. A
    // press that began while on still gets its release, or it would be stranded.
    if (!g_cfg.enabled && !g_pBtn.load())
        return CallNextHookEx(g_hook, nCode, wParam, lParam);

    // Foreground app is set to "Ignore everything": native wheel, native buttons, no
    // shake. Skipped while one of our buttons is still physically held, or its release
    // would strand the press state machine mid-gesture.
    if (g_appExcluded.load() && !g_pBtn.load())
        return CallNextHookEx(g_hook, nCode, wParam, lParam);

    const int inv = g_cfg.invertDrag ? -1 : 1;    // "Invert drag direction" (Buttons page)

    switch (wParam) {
    case WM_MOUSEMOVE: {
        // Only shake-detection needs to ignore synthetic movement (injected jitter would
        // false-trigger it). Drag MUST still run: mouse software that injects motion —
        // Razer Synapse, tablet drivers, remote desktop — flags every move as injected,
        // and bailing out here meant click-and-drag silently did nothing on those setups
        // while scrolling (which has no such guard) kept working. Our own synthetic input
        // is already filtered above by dwExtraInfo == kInjectTag, so there's no feedback risk.
        const bool injected = (ms->flags & LLMHF_INJECTED) != 0;
        if (g_cCopyArmed) {                        // C + left-drag: note that a selection is being made
            int ddx = ms->pt.x - g_cDownX, ddy = ms->pt.y - g_cDownY;
            if ((ddx < 0 ? -ddx : ddx) + (ddy < 0 ? -ddy : ddy) >= dragPx()) g_cCopyDragged = true;
        }
        if (g_pBtn.load()) {                       // a managed button is held
            int da = g_pDragAction.load();
            if (da == 6) break;                    // Precision: pointer already slowed on press; let it move freely
            if (da != 0) {
                const int zone = dragPx();
                int dx = ms->pt.x - g_dragLastX, dy = ms->pt.y - g_dragLastY;
                // The cursor only actually travels while we let the event through. Once a
                // freeze mode is engaged we swallow the move, so the cursor never reaches
                // ms->pt and Windows keeps reporting anchor + THIS event's raw delta — the
                // anchor has to stay put for dx/dy to be that delta. Advancing it
                // unconditionally made dx/dy a difference-of-deltas, which is ~0 for a
                // steady drag. Grab doesn't swallow, so its anchor must keep following.
                {
                    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
                    bool engaged = (g_dragTotal + adx + ady >= zone) || g_pDragged.load();
                    if (!(engaged && da != 2)) { g_dragLastX = ms->pt.x; g_dragLastY = ms->pt.y; }
                }
                if (da == 7) {                     // Gesture (flick)
                    g_gestDx += dx; g_gestDy += dy;
                    if (!g_gestFired) {
                        const int gmin = gestPx();
                        int adx = g_gestDx < 0 ? -g_gestDx : g_gestDx;
                        int ady = g_gestDy < 0 ? -g_gestDy : g_gestDy;
                        // Commit to an axis the first time either clears the threshold and
                        // STAY on it — re-deciding from whichever total was larger let a
                        // diagonal drag flip direction part-way through the flick.
                        if (!g_gestAxis && (adx >= gmin || ady >= gmin))
                            g_gestAxis = (adx >= ady) ? 1 : 2;
                        if (g_gestAxis) {
                            int act = 0;
                            { std::lock_guard<std::mutex> lock(g_mutex);
                              BtnMap* m = findMap(g_pBtn.load());
                              if (m) act = (g_gestAxis == 1) ? (g_gestDx > 0 ? m->gR : m->gL)
                                                             : (g_gestDy > 0 ? m->gD : m->gU); }
                            // Act the moment the direction is unambiguous — waiting for the
                            // release made every flick feel a beat late.
                            if (act > 0) { g_gestCmd.store(act); wakeAnim(); }
                            g_gestFired = true;
                        }
                    }
                }
                g_dragTotal += (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
                if (g_dragTotal >= zone || g_pDragged.load()) {
                    bool first = !g_pDragged.exchange(true);
                    if (da == 1 || da == 2) {      // pan: Scroll (1) frozen-cursor · Grab (2) cursor follows
                        if (da == 2 && first) g_grabWant.store(true);   // Grab shows the hand cursor
                        // Feed the drag through the smooth engine with a SHORT glide so the content
                        // tracks the hand tightly (a long glide balloons the pending distance and
                        // lags), and track velocity for the release coast. Drag down -> content down.
                        double uv = inv * dy * kDragPanUnits, uh = -inv * dx * kDragPanUnits;
                        LONGLONG t = nowTicks();
                        if (first) { g_dragVX = g_dragVY = 0; }
                        else { double dtm = ticksToMs(t - g_dragLastT);
                               if (dtm > 0.5) { g_dragVY = g_dragVY * 0.6 + (uv / dtm) * 0.4;
                                                g_dragVX = g_dragVX * 0.6 + (uh / dtm) * 0.4; } }
                        g_dragLastT = t;
                        { std::lock_guard<std::mutex> lock(g_mutex);
                          g_glideWheel = false;
                          queueScroll(g_axV, uv, kInertiaCap, kDragGlideMs);
                          queueScroll(g_axH, uh, kInertiaCap, kDragGlideMs); }
                        if (da == 2) break;        // Grab: let the pointer travel with the hand (no freeze, no snap)
                        return 1;                  // Scroll: freeze the pointer (classic pan)
                    }
                    else if (da == 3) {            // switch desktop
                        g_dragAccX += inv * dx;
                        if (g_dragAccX >= kDeskPx) { g_dragCmd.store(2); g_dragAccX = 0; }
                        else if (g_dragAccX <= -kDeskPx) { g_dragCmd.store(1); g_dragAccX = 0; }
                    }
                    else if (da == 5) {            // navigate back / forward on a horizontal swipe
                        g_dragAccX += inv * dx;
                        if (g_dragAccX >= kNavPx) { g_dragCmd.store(5); g_dragAccX = 0; }        // right -> forward
                        else if (g_dragAccX <= -kNavPx) { g_dragCmd.store(4); g_dragAccX = 0; }  // left -> back
                    }
                    else if (da == 4 && first) g_dragCmd.store(3);     // Task View
                    else if (da == 8) {            // Autoscroll: the offset from the anchor sets the speed
                        int ox = g_autoX.load() + inv * dx, oy = g_autoY.load() + inv * dy;
                        if (ox > 400) ox = 400; else if (ox < -400) ox = -400;
                        if (oy > 400) oy = 400; else if (oy < -400) oy = -400;
                        g_autoX.store(ox); g_autoY.store(oy);
                        if (first) { g_autoOn.store(true); wakeAnim(); }
                    }
                    else if (da == 9 || da == 10) {   // Zoom / Volume: vertical travel in steps, up = more
                        g_dragAccY -= inv * dy;
                        const int unit = (da == 9) ? kZoomDragPx : kVolumePx;
                        int n = 0;
                        while (g_dragAccY >= unit)  { g_dragAccY -= unit; n++; }
                        while (g_dragAccY <= -unit) { g_dragAccY += unit; n--; }
                        if (n) {
                            if (da == 9) { g_zoomDelta.fetch_add(n * WHEEL_DELTA); wakeAnim(); }
                            else queueSteps(g_volSteps, n);
                        }
                    }
                    return 1;                      // consume the move (freeze the cursor)
                }
            }
            break;                                 // held: pass move, don't shake
        }
        if (!injected) DetectShake(ms);             // real hand movement only
        break;
    }

    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN: {
        int btn = btnFromMsg(wParam, ms);
        if (btn <= 2) {   // a click stops a wheel glide dead, the way a tap stops a trackpad fling
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_glideWheel) {
                g_axV.rem = g_axV.vel = g_axV.cruise = 0.0;
                g_axH.rem = g_axH.vel = g_axH.cruise = 0.0;
                g_glideWheel = false;
            }
        }
        // Primary (left/right) safety: never swallow a click over our own UI or the shell.
        if (btn <= 2 && clickPassNative(ms->pt)) break;
        // The app under the cursor opted out of button remaps (CAD, Blender, games...):
        // the press stays native, and so does its release (g_pBtn is never set).
        if (btn > 2 && (rootUnder(ms->pt).excl & 2)) break;
        bool managed = false, pressFire = false;
        int  pressAct = 0, pressCombo = 0; std::wstring pressText;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            BtnMap* m = findMap(btn);
            // Only middle/back/forward are ever managed — the primary (left) and secondary
            // (right) buttons stay 100% native so you can never lock yourself out.
            bool needsCapture = btn > 2 && m && (m->click || m->dbl || m->tri || m->hold || m->drag || m->scroll);
            if (needsCapture) {
                g_pBtn.store(btn); g_pDownAt.store(nowTicks());
                g_pHoldFired.store(false); g_pScrolled.store(false); g_pDragged.store(false);
                g_pHoldAction.store(m->hold); g_pHoldCombo.store(m->keyH); g_pDragAction.store(m->drag);
                g_pHoldText = m->txtH;
                managed = true;
                // Mac Mouse Fix fires a click as early as it possibly can (Buttons.swift
                // picks one of .press / .release / .levelExpired from what else is mapped):
                //   · a higher click level exists  -> must wait out the double-click window
                //   · the button also acts while held (hold / drag / scroll)
                //                                  -> must wait for the release
                //   · nothing else it could become -> fire NOW, on the press
                pressFire = (m->click != 0 && !m->dbl && !m->tri && !m->hold && !m->drag && !m->scroll);
                if (pressFire) { pressAct = m->click; pressCombo = m->keyC; pressText = m->txtC; }
            }
        }
        if (managed && pressFire) {          // nothing else this button can become: act immediately
            g_pPressFired.store(true);
            if (actIsModifier(pressAct)) { g_modWant.store(modVk(pressAct)); wakeAnim(); }   // held until release
            else fireAct(pressAct, pressCombo, pressText);
            return 1;                        // swallow the press; the release is swallowed too
        }
        if (managed) {
            g_dragLastX = ms->pt.x; g_dragLastY = ms->pt.y; g_dragTotal = 0; g_dragAccX = 0; g_dragAccY = 0;
            g_gestDx = 0; g_gestDy = 0; g_gestFired = false; g_gestAxis = 0;
            g_autoX.store(0); g_autoY.store(0); g_wheelAcc = 0;
            int da0 = g_pDragAction.load();
            if (da0 == 6 || da0 == 7) g_pHoldAction.store(0);   // Precision/Gesture own the button: no Hold gesture
            if (da0 == 6) {                                     // engage Precision: slow the OS pointer while held
                int sp = 10; SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &sp, 0);
                g_precSaved = sp;
                int slow = (int)(sp * kPrecisionFactor + 0.5); if (slow < 1) slow = 1; if (slow > 20) slow = 20;
                SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)slow, 0);
            }
            wakeAnim();                        // the anim thread times the Hold gesture
            return 1;                          // swallow; decide click / hold / scroll / drag
        }
        // Unmanaged left button: click-selection gestures.
        if (wParam == WM_LBUTTONDOWN && g_cfg.gestures) {
            if (g_cHeld.load()) {                        // hold C + drag-select -> auto-copy on release
                g_cCopyArmed = true; g_cCopyDragged = false; g_cDownX = ms->pt.x; g_cDownY = ms->pt.y;
                g_cModifierActive.store(true);           // C is now the copy modifier: keep 'c' suppressed until released
            } else if (GetAsyncKeyState(VK_MENU) & 0x8000) {   // Alt-click selects a word
                g_gesture.store(2); suppressUp = true; wakeAnim(); return 1;
            }
        }
        break;                                 // native (also lets the capture box register the button)
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
    case WM_XBUTTONUP: {
        int btn = btnFromMsg(wParam, ms);
        if (wParam == WM_LBUTTONUP && g_cCopyArmed) {   // C + drag-select released -> copy the selection
            g_cCopyArmed = false;
            if (g_cCopyDragged) { g_copyDeadline.store(GetTickCount64() + 60); wakeAnim(); }  // let the selection settle, then Ctrl+C
        }
        if (g_pBtn.load() != btn) {
            if (wParam == WM_LBUTTONUP && suppressUp) { suppressUp = false; return 1; }  // the gesture's release
            break;
        }
        g_pBtn.store(0);
        if (g_pPressFired.exchange(false)) {             // already acted on the press — swallow the release
            if (g_modWant.exchange(0)) wakeAnim();       // a held modifier lets go with the button
            return 1;
        }
        if (int hb = g_holdHeldBtn.exchange(0)) MouseBtnUp(hb);   // release a mouse button held by a Hold gesture
        if (g_modWant.exchange(0)) wakeAnim();                    // ...or a modifier held by one
        if (g_autoOn.exchange(false)) wakeAnim();                 // end Autoscroll
        {   // Precision: restore the pointer speed. Gesture: resolve the flick direction.
            int da = g_pDragAction.load();
            if (da == 6) {
                if (g_precSaved) { SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)g_precSaved, 0); g_precSaved = 0; }
                return 1;                                  // dedicated Precision button: no click on release
            }
            if (da == 7 && g_gestFired) return 1;   // the flick already fired mid-drag: no click
            // da == 7 with no flick (movement never cleared the threshold) falls through
            // to normal click handling, so a plain press still does its Click action.
        }
        { int da = g_pDragAction.load();
          // Coast only if the finger was still moving at release; holding still first
          // (stale velocity) should stop dead.
          if (g_pDragged.load() && (da == 1 || da == 2) && ticksToMs(nowTicks() - g_dragLastT) < 40.0) {
              std::lock_guard<std::mutex> lock(g_mutex);
              launchInertia(g_axV, g_dragVY, kInertiaCap);
              launchInertia(g_axH, g_dragVX, kInertiaCap);
          } }
        if (g_grabWant.exchange(false)) wakeAnim();   // end a grab -> anim restores the theme cursors
        if (g_pScrolled.load() || g_pHoldFired.load() || g_pDragged.load()) return 1;  // consumed
        int act[3] = { 0, 0, 0 }, cmb[3] = { 0, 0, 0 };   // [0]=click [1]=double [2]=triple
        std::wstring txt[3];
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            BtnMap* m = findMap(btn);
            act[0] = (m && m->click != 0) ? m->click : nativeClick(btn);
            cmb[0] = m ? m->keyC : 0; txt[0] = m ? m->txtC : L"";
            act[1] = m ? m->dbl : 0; cmb[1] = m ? m->keyD : 0; txt[1] = m ? m->txtD : L"";
            act[2] = m ? m->tri : 0; cmb[2] = m ? m->keyT : 0; txt[2] = m ? m->txtT : L"";
        }
        LONGLONG now = nowTicks();
        const int dms = dblMs();
        // Mac Mouse Fix ClickCycle: presses landing within the double-click window raise the
        // click level. The level is capped by the highest one this button actually has
        // mapped, and AT that cap the action fires immediately — there is nothing higher
        // left to wait for. Below the cap we defer, because a further click may still come.
        int maxLevel = act[2] ? 3 : act[1] ? 2 : 1;
        if (btn == g_lastClickBtn && ticksToMs(now - g_lastClickAt) <= dms) {
            if (g_clickLevel < maxLevel) g_clickLevel++;
        } else g_clickLevel = 1;
        g_lastClickBtn = btn; g_lastClickAt = now;
        int lvl = g_clickLevel; if (lvl < 1) lvl = 1; else if (lvl > 3) lvl = 3;
        int a = act[lvl - 1], c = cmb[lvl - 1]; std::wstring t = txt[lvl - 1];
        if (lvl >= maxLevel) {                 // top of the cycle: act now
            g_lastClickBtn = 0; g_clickLevel = 0;
            { std::lock_guard<std::mutex> lock(g_mutex); g_pendAction.store(0); }   // drop the lower level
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
        const int mods   = modMask();
        bool  ctrl = mods & 1, shift = mods & 2, alt = mods & 4;
        // Modifier Keys page. Ctrl wins over Alt when both are down; 0 = leave the
        // modifier's native meaning alone (so Ctrl+wheel still zooms by default).
        int   modAct     = ctrl ? g_cfg.modCtrl : alt ? g_cfg.modAlt : 0;
        // Hi-res wheels (free-spinning / Logitech hi-res / Precision mice) report a FRACTION
        // of a notch per message — 8 messages of 15 for one detent. Treating each as a
        // full notch multiplied the distance 8x; scale by the share of a notch instead.
        double notch = std::fabs((double)delta) / WHEEL_DELTA;
        if (notch > 4.0) notch = 4.0;                       // a driver batching notches still can't leap

        int held = g_pBtn.load();                              // Click + Scroll gesture
        if (!held) {                                           // primary (left/right) held natively (not swallowed)
            int pb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 1 : (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ? 2 : 0;
            if (pb) { std::lock_guard<std::mutex> lock(g_mutex); BtnMap* m = findMap(pb); if (m && m->scroll) held = pb; }
        }
        if (!horizWheel && held) {
            int sa; { std::lock_guard<std::mutex> lock(g_mutex); BtnMap* m = findMap(held); sa = m ? m->scroll : 0; }
            if (sa != 0) {
                g_pScrolled.store(true);
                if (sa == 1) {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    double st = stepPx() * hMulCfg();
                    g_glideWheel = false;
                    queueScroll(g_axH, (delta > 0 ? -st : st) * notch, st * kMaxNotchStack);
                }
                else if (sa == 2) { g_zoomDelta.fetch_add(delta); wakeAnim(); }
                else if (sa == 3) {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    int dir = delta > 0 ? 1 : -1; if (g_cfg.reverse) dir = -dir;
                    double st = stepPx() * kSwiftMul;
                    g_glideWheel = false;
                    queueScroll(g_axV, dir * st * notch, st * kMaxNotchStack);
                }
                else {   // 4 Volume · 5 Switch tabs · 6 Switch desktop: one step per full notch
                    g_wheelAcc += delta;
                    int n = g_wheelAcc / WHEEL_DELTA; g_wheelAcc -= n * WHEEL_DELTA;
                    if (sa == 4)      queueSteps(g_volSteps, n);    // wheel up = louder
                    else if (sa == 5) queueSteps(g_tabSteps, -n);   // wheel up = previous tab
                    else              queueSteps(g_deskSteps, -n);  // wheel up = desktop to the left
                }
                return 1;
            }
        }

        RootInfo ri = rootUnder(ms->pt);
        // Our own settings window scrolls natively; elevated windows can't receive
        // injected wheel events (UIPI), so swallowing their notches would kill scrolling.
        if (ri.own || ri.prot) break;

        if (horizWheel && g_cfg.tilt >= 1) {                   // tilt wheel not used for scrolling
            if (g_cfg.tilt == 1 || ri.excl) break;             // native tilt, or the app opted out
            // Tilt as buttons. A held tilt streams HWHEEL messages, so the first one fires
            // and the rest autorepeat like a held key (longer wait before the first repeat).
            int dir = delta > 0 ? 1 : -1; if (g_cfg.reverseH) dir = -dir;
            LONGLONG now = nowTicks();
            bool fresh = dir != g_tiltDir || ticksToMs(now - g_tiltLastAt) > kTiltGapMs;
            g_tiltLastAt = now;
            if (fresh || now >= g_tiltNextAt) {
                g_tiltDir = dir;
                g_tiltNextAt = now + (LONGLONG)(fresh ? 2 * kTiltRepeatMs : kTiltRepeatMs) * g_qpcFreq / 1000;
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

        if (ri.excl & 1) break;                                // the app opted out of smooth scrolling
        if (ri.popup) break;                                   // drop-down list / menu: one item per message
        if (!g_cfg.scrollOn || g_cfg.smoothness == 0) {
            // Smoothing off still honours the direction settings: re-send the notch flipped
            // instead of dropping "Reverse" on the floor along with the animation.
            bool flip = horizWheel ? g_cfg.reverseH != 0 : (g_cfg.reverse != 0 && !(ctrl || alt));
            if (!flip) break;
            EmitWheel(horizWheel, -delta);
            return 1;
        }

        // A modifier left on its Native meaning must pass through UNSMOOTHED. Ctrl+wheel
        // is zoom in almost every app, and smoothing one notch into a dozen sub-unit
        // emissions turns a single zoom step into a dozen of them.
        if (modAct == 0 && (ctrl || alt)) break;

        // Shift+wheel -> horizontal is emitted as a *vertical* wheel so the app applies
        // its own Shift->horizontal flip. Emitting HWHEEL while Shift is physically held
        // makes apps (browsers) flip the axis back to vertical. Only the physical tilt
        // wheel emits HWHEEL directly (no modifier to confuse the app).
        bool shiftScroll = shift && g_cfg.shiftHoriz && !horizWheel;
        bool toHoriz = horizWheel || modAct == 3;
        double step  = stepPx();
        double hMul  = (toHoriz || shiftScroll) ? hMulCfg() : 1.0;

        LONGLONG  now  = nowTicks();
        LONGLONG& last = toHoriz ? g_lastH : g_lastV;
        double&   burst= toHoriz ? g_burstH : g_burstV;
        double interval = last ? ticksToMs(now - last) : 1e9;
        last = now;

        double amount = kAccelByLevel[clampIdx(g_cfg.accel, 4, 0)];
        double boost = 1.0;
        if (amount > 0.0) {
            double dtSec = interval / 1000.0; if (dtSec > 5.0) dtSec = 5.0;
            burst = burst * std::exp(-kAccelDecay * dtSec) + notch;   // rises with sustained scrolling
            double ramp = (burst - 1.0) / (kAccelRamp - 1.0);
            if (ramp < 0) ramp = 0; else if (ramp > 1) ramp = 1;
            boost = 1.0 + amount * ramp;
        }

        int dir;   // shift-scroll emits vertical (the app flips it), so it uses the vertical direction
        if (horizWheel)       { dir = (delta > 0) ? 1 : -1; if (g_cfg.reverseH) dir = -dir; }
        else if (modAct == 3)   dir = (delta > 0) ? 1 : -1;   // sideways: vertical reverse doesn't apply
        else                  { dir = (delta > 0) ? 1 : -1; if (g_cfg.reverse) dir = -dir; }

        double unit = step * boost * hMul;
        if (modAct == 1)      unit *= kTurboFactor;     // Turbo
        else if (modAct == 2) unit *= kPreciseFactor;   // Precise
        // Backlog cap: at most 9 FULL notches of this size owed. Sized from the notch, not
        // this message, or a hi-res wheel's tiny messages would clip the glide to nothing.
        double cap = unit * kMaxNotchStack;

        {
            std::lock_guard<std::mutex> lock(g_mutex);
            queueScroll(toHoriz ? g_axH : g_axV, dir * unit * notch, cap);
            g_glideWheel = true; g_glideRoot = ri.root; g_glideMods = mods;
        }
        return 1;   // swallow the raw notch
    }
    }
    return CallNextHookEx(g_hook, nCode, wParam, lParam);
}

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
    case 102: Chord(1, VK_TAB); break;                         // next tab
    case 103: Chord(1 | 2, VK_TAB); break;                     // previous tab
    }
}

// Gesture directions keep their own (older, stored) numbering; map onto the shared set.
static void PerformGestureAction(int a) {
    static const int kMap[] = {
        0, 4, 5, 22, 23, 20, 21, 18, 19, 17, 14, 15, 2, 3, 1,   // the original 15
        25, 26, 27, 28, 24, 29, 30, 16, 31, 32, 34, 35 };       // appended later
    if (a <= 0 || a >= (int)(sizeof(kMap) / sizeof(kMap[0]))) return;
    int b = kMap[a];
    if (b >= 1 && b <= 5) PerformButtonAction(b); else PerformSystemAction(b);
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
    else if (actIsModifier(action)) TapKey((WORD)modVk(action));   // a tap (Double/Triple); Click/Hold keep it held
    else if (action == 6) {}                                        // None
    else if ((action >= 1 && action <= 5) || action == ACT_NATIVE_LEFT || action == ACT_NATIVE_RIGHT) PerformButtonAction(action);
    else PerformSystemAction(action);
}
// Queue an action from the hook for the animation thread.
static void fireAct(int action, int combo, const std::wstring& text) {
    { std::lock_guard<std::mutex> lock(g_mutex); g_act.action = action; g_act.combo = combo; g_act.text = text; }
    g_actReady.store(true);
    wakeAnim();
}

// Refresh rate of the monitor under the cursor, clamped to [60, 240] Hz. Cached per
// monitor; asked once per glide (when the loop wakes from idle), never per frame.
static int RefreshHzUnderCursor() {
    static HMONITOR lastMon = nullptr; static int lastHz = kFrameHz, lastGen = -1;
    POINT pt; GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    int gen = g_displayGen.load();
    if (mon == lastMon && gen == lastGen) return lastHz;
    lastGen = gen;
    int hz = kFrameHz;
    MONITORINFOEXW mi; mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        DEVMODEW dm = {}; dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
            hz = (int)dm.dmDisplayFrequency;             // 0 / 1 mean "hardware default": keep 120
    }
    if (hz < 60) hz = 60; else if (hz > 240) hz = 240;
    lastMon = mon; lastHz = hz;
    return hz;
}

static void AnimationLoop() {
    // Evenly spaced synthetic events are what "smooth" means to the eye: raise the
    // priority so paints/IO can't preempt a frame, and pace with a high-resolution
    // waitable timer (sub-ms, Win10 1803+) instead of sleep_for (~1ms overshoot,
    // which ran the old loop at ~105Hz instead of 120).
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    timeBeginPeriod(1);
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
    HANDLE hrTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LONGLONG prev = nowTicks();
    LONGLONG frameTicks = (LONGLONG)(g_qpcFreq / (double)kFrameHz);
    LONGLONG nextDue = 0;   // absolute QPC deadline of the next frame (0 = re-anchor)

    while (g_running.load()) {
        LONGLONG cur = nowTicks();
        double dt = ticksToMs(cur - prev) / 1000.0;
        prev = cur;
        if (dt > 0.1) dt = 0.1;   // clamp scheduler hiccups

        if (int g = g_gesture.exchange(0)) PerformGesture(g);        // click selection gesture
        if (g_actReady.exchange(false)) {                            // queued button action
            int a, c; std::wstring t;
            { std::lock_guard<std::mutex> lock(g_mutex); a = g_act.action; c = g_act.combo; t = g_act.text; }
            performAct(a, c, t);
        }
        if (int zd = g_zoomDelta.exchange(0)) ZoomStep(zd);            // Click + Scroll / Drag = zoom
        if (int tc = g_tiltCmd.exchange(0)) {                         // tilt wheel used as buttons
            if (tc == 4 || tc == 5) PerformButtonAction(tc); else PerformSystemAction(tc);
        }
        // Step queues (Click + Scroll / Drag volume, tabs, desktops): drain a few per frame
        // so a fast spin can't fire a burst of 20 desktop switches in one go.
        if (int v = g_volSteps.exchange(0)) {
            int n = v > 0 ? v : -v; if (n > 10) n = 10;
            for (int i = 0; i < n; i++) TapKey(v > 0 ? VK_VOLUME_UP : VK_VOLUME_DOWN);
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
        }
        if (int gc = g_gestCmd.exchange(0)) PerformGestureAction(gc);   // Click + Drag = Gesture (flick)
        if (ULONGLONG cd = g_copyDeadline.load())                       // C + drag-select = auto-copy (deferred)
            if (GetTickCount64() >= cd) { g_copyDeadline.store(0); PerformButtonAction(2); }
        if (g_pBtn.load() && !g_pHoldFired.load() && !g_pScrolled.load() && !g_pDragged.load()) {   // hold
            int ha = g_pHoldAction.load();
            if (ha && ticksToMs(cur - g_pDownAt.load()) >= holdMs()) {
                g_pHoldFired.store(true);
                if (isMouseBtnAction(ha)) { MouseBtnDown(ha); g_holdHeldBtn.store(ha); }  // press & hold until release
                else if (actIsModifier(ha)) g_modWant.store(modVk(ha));                    // held until release
                else { std::wstring t; { std::lock_guard<std::mutex> lock(g_mutex); t = g_pHoldText; }
                       performAct(ha, g_pHoldCombo.load(), t); }                          // one-shot (copy/paste/shortcut/text)
            }
        }
        {   // Deferred click (a level below the button's max — see the click cycle in
            // MouseProc). Claim the action AND its deadline together under the same lock
            // the hook publishes them with: checking then exchanging without the lock let
            // a click arriving in between have its action fired before its own window had
            // elapsed, because the hook supersedes and re-arms as one non-atomic pair.
            int pa = 0, pc = 0; std::wstring t;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (g_pendAction.load() && cur >= g_pendDeadline.load()) {
                    pa = g_pendAction.exchange(0); pc = g_pendCombo.exchange(0);
                    t = g_pendText; g_pendText.clear();
                }
            }
            if (pa) performAct(pa, pc, t);
        }

        // shake-to-locate: smoothly zoom the cursor toward big / back to normal
        {
            bool wantBig  = g_cfg.shake && (g_bigUntil.load() > cur);
            double target = wantBig ? kShakeFactor : 1.0;
            double rate   = (target > g_shakeScale) ? kShakeGrowRate : kShakeShrinkRate;
            g_shakeScale += (target - g_shakeScale) * (1.0 - std::exp(-rate * dt));
            if (wantBig  && g_shakeScale > kShakeFactor - 0.03) g_shakeScale = kShakeFactor;
            if (!wantBig && g_shakeScale < 1.03)                g_shakeScale = 1.0;

            if (g_shakeScale <= 1.0) {
                if (g_cursorBig) { FreeShakeBase(); ReassertCursors(); g_cursorBig = false; g_othersBig = false; g_lastShakePx = 0; }
            } else {
                if (!g_cursorBig) { CaptureShakeBase(); g_cursorBig = true; }   // stable base, captured once
                int px = (int)(32 * g_shakeScale);   // reapply the arrow only when the size actually changes
                if (px != g_lastShakePx && g_shakeBase[0]) {
                    g_lastShakePx = px;
                    HCURSOR c = MakeScaledCursor(g_shakeBase[0], g_shakeScale);
                    if (c) SetSystemCursor(c, kThemeRoles[0].ocr);
                }
                if (!g_othersBig && g_shakeScale > kShakeFactor * 0.5) {   // other roles scaled once
                    for (int i = 1; i < kNumRoles; i++) {
                        if (kThemeRoles[i].anim || !g_shakeBase[i]) continue;
                        HCURSOR c = MakeScaledCursor(g_shakeBase[i], kShakeFactor);
                        if (c) SetSystemCursor(c, kThemeRoles[i].ocr);
                    }
                    g_othersBig = true;
                }
            }
        }

        // Grab (hand-pan): swap every cursor to a hand while a grab-drag is held, and
        // restore the theme cursors on release. Gated on !g_cursorBig so a finishing
        // shake zoom doesn't fight it (it re-applies a frame later once shake settles).
        {
            bool want = g_grabWant.load();
            if (want && !g_grabApplied.load() && !g_cursorBig) { ApplyGrabCursor(); g_grabApplied.store(true); }
            else if (!want && g_grabApplied.load())            { ReleaseGrabCursor(); g_grabApplied.store(false); }
        }

        double emitV = 0.0, emitH = 0.0;
        bool scrollBusy;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            double dtMs = dt * 1000.0;
            // Advance the hybrid curve across this frame: spend what's left of the
            // constant-speed cruise first, then integrate the drag ODE over whatever
            // slice of the frame remains. Integrating per frame (rather than
            // evaluating a closed-form d(t)) is what lets a new notch re-plan mid-
            // glide without ever having to reconstruct a start-of-animation pose.
            auto pay = [&](ScrollAxis& ax) -> double {
                if (ax.rem == 0.0) { ax.vel = 0.0; ax.cruise = 0.0; return 0.0; }
                const double sgn = ax.rem > 0.0 ? 1.0 : -1.0;
                double v = std::fabs(ax.vel), left = dtMs, move = 0.0;

                if (ax.cruise > 0.0 && v > 0.0) {          // base curve: constant speed
                    double seg = v * left;
                    if (seg >= ax.cruise) { seg = ax.cruise; left -= seg / v; }
                    else                    left = 0.0;
                    ax.cruise -= seg;
                    move      += seg;
                }
                if (left > 0.0 && v > 0.0) {               // drag curve: v' = -a·v^b
                    double vn = v - ax.a * std::pow(v, ax.b) * left;
                    if (vn < ax.vs) vn = 0.0;              // below stop speed: settle
                    move += 0.5 * (v + vn) * left;         // trapezoid across the frame
                    v = vn;
                }

                double D = std::fabs(ax.rem);
                if (move >= D || v <= 0.0) {               // landed (or settled): pay the rest
                    double m = ax.rem; ax.rem = 0.0; ax.vel = 0.0; ax.cruise = 0.0; return m;
                }
                ax.rem -= sgn * move;
                ax.vel  = sgn * v;
                if (std::fabs(ax.rem) < 0.5) {             // sub-unit dust: finish now
                    double m = sgn * move + ax.rem; ax.rem = 0.0; ax.vel = 0.0; ax.cruise = 0.0; return m;
                }
                return sgn * move;
            };
            // Glide guards. A wheel glide keeps emitting for a while after the last notch,
            // and every emitted message is read with the modifier state and the window
            // under the cursor AT THAT MOMENT. So:
            //   · pressing Ctrl mid-glide turned the tail into a zoom (Shift: a sideways
            //     jump, Alt: menu focus) — stop the glide on any newly pressed modifier,
            //     or when the Shift that a Shift-scroll glide relies on is let go;
            //   · moving onto another window carried the momentum into it — stop the
            //     glide when the window under the cursor changes.
            if (g_glideWheel && (g_axV.rem != 0.0 || g_axH.rem != 0.0)) {
                int m = modMask();
                bool stop = (m & ~g_glideMods) != 0 || ((g_glideMods & 2) && !(m & 2));
                if (!stop) {
                    static int n = 0;
                    if (++n >= 4) {                    // a hit test every 4th frame (~30 Hz) is plenty
                        n = 0;
                        POINT pt; GetCursorPos(&pt);
                        HWND w = WindowFromPoint(pt);
                        HWND root = w ? GetAncestor(w, GA_ROOT) : nullptr;
                        if (g_glideRoot && root && root != g_glideRoot) {
                            // A tooltip, hover card or menu popping up under a parked cursor
                            // is not "moving to another window": only a different app, or
                            // a regular (activatable) window of the same app, stops it.
                            DWORD pa = 0, pb = 0;
                            GetWindowThreadProcessId(g_glideRoot, &pa); GetWindowThreadProcessId(root, &pb);
                            LONG_PTR ex = GetWindowLongPtrW(root, GWL_EXSTYLE);
                            bool transient = (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED)) != 0;
                            stop = (pa != pb) || !transient;
                        }
                    }
                }
                if (stop) {
                    g_axV.rem = g_axV.vel = g_axV.cruise = 0.0;
                    g_axH.rem = g_axH.vel = g_axH.cruise = 0.0;
                    g_glideWheel = false;
                }
            }
            emitV = pay(g_axV);
            emitH = pay(g_axH);
            scrollBusy = (g_axV.rem != 0.0) || (g_axH.rem != 0.0);
        }
        // Autoscroll: constant speed proportional to how far the (frozen) pointer has been
        // pushed past a small dead zone, like the middle-click autoscroll in browsers but
        // in every app. Down/right of the anchor scrolls down/right.
        if (g_autoOn.load()) {
            auto speed = [](int off) -> double {
                double a = std::fabs((double)off) - kAutoDeadPx;
                if (a <= 0.0) return 0.0;
                double v = a * kAutoGain; if (v > kAutoMaxVel) v = kAutoMaxVel;
                return off > 0 ? v : -v;
            };
            double dtMs = dt * 1000.0;
            emitV -= speed(g_autoY.load()) * dtMs;
            emitH += speed(g_autoX.load()) * dtMs;
        }
        if (emitV != 0.0) { g_accV += emitV; int w = (int)g_accV; g_accV -= w; if (w) EmitWheel(false, w); }
        if (emitH != 0.0) { g_accH += emitH; int w = (int)g_accH; g_accH -= w; if (w) EmitWheel(true,  w); }

        // Idle park: nothing moving and nothing timed pending -> block on the wake
        // event (the hook signals it) instead of burning 120 frames/s forever.
        bool busy = scrollBusy || g_shakeScale > 1.0
                 || (g_cfg.shake && g_bigUntil.load() > cur)
                 || g_pBtn.load() || g_pendAction.load() || g_gesture.load() || g_actReady.load()
                 || g_zoomDelta.load() || g_dragCmd.load() || g_gestCmd.load() || g_copyDeadline.load()
                 || g_grabWant.load() || g_grabApplied.load()
                 || g_tiltCmd.load() || g_volSteps.load() || g_tabSteps.load() || g_deskSteps.load()
                 || g_autoOn.load() || g_modWant.load() != g_modApplied;
        if (!busy) {
            nextDue = 0;
            WaitForSingleObjectEx(g_wake, 100, FALSE);
            prev = nowTicks();   // don't count the park as animation time
            continue;
        }

        // Pace to an *absolute* frame deadline so events go out evenly spaced —
        // sleeping a fixed amount after variable work makes the period drift.
        // Pace to the refresh rate of the screen the cursor is on (Mac Mouse Fix drives its
        // animation from the display link for the same reason): a fixed 120 Hz beats
        // against a 144 / 165 / 240 Hz panel and reads as judder, and on a 60 Hz panel it
        // just makes the app repaint twice per frame for nothing.
        if (nextDue == 0) frameTicks = (LONGLONG)(g_qpcFreq / (double)RefreshHzUnderCursor());
        if (nextDue == 0) nextDue = cur + frameTicks;
        else { nextDue += frameTicks; if (nextDue < cur) nextDue = cur + frameTicks; }  // re-anchor after a stall
        LONGLONG wait = nextDue - nowTicks();
        if (wait > 0) {
            if (hrTimer) {
                LARGE_INTEGER due; due.QuadPart = -((wait * 10000000LL) / g_qpcFreq);   // relative, 100ns units
                SetWaitableTimer(hrTimer, &due, 0, nullptr, nullptr, FALSE);
                WaitForSingleObjectEx(hrTimer, 50, FALSE);
            } else {
                std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(ticksToMs(wait)));
            }
        }
    }
    if (int hb = g_holdHeldBtn.exchange(0)) MouseBtnUp(hb);   // don't leave a mouse button stuck down
    if (g_modApplied) { SendKey((WORD)g_modApplied, true); g_modApplied = 0; }   // ...or a modifier key
    if (g_grabApplied.load()) { ReleaseGrabCursor(); g_grabApplied.store(false); }
    if (g_cursorBig) { FreeShakeBase(); RestoreCursors(); g_cursorBig = false; }
    if (hrTimer) CloseHandle(hrTimer);
    timeEndPeriod(1);
}

// ---------------------------------------------------------------- hook thread
// The LL hook lives on its own always-pumping, time-critical thread so GUI work
// (paints, modal loops, config writes) can never delay mouse input. If a hook
// thread ever stalls past LowLevelHooksTimeout, Windows silently stops calling
// the hook and scrolling "randomly" reverts to native — invisible to us — so a
// watchdog timer also re-installs the hook every 2 minutes.
static HANDLE g_hookReady = nullptr;   // signaled once the install attempt finished
// Persistent keyboard hook: track the C key so a C+drag-select can auto-copy, and swallow
// the 'c' character while it's acting as that modifier (left button physically held).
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
            if (up) g_cModifierActive.store(false);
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
    if (!g_pBtn.exchange(0)) return;
    g_pPressFired.store(false);
    if (g_precSaved) { SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)g_precSaved, 0); g_precSaved = 0; }
    if (int hb = g_holdHeldBtn.exchange(0)) MouseBtnUp(hb);
    g_modWant.store(0); g_autoOn.store(false); g_grabWant.store(false);
    g_pendAction.store(0);
    wakeAnim();
}
static void HookThread(HINSTANCE hInst) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    g_hookTid = GetCurrentThreadId();
    g_hook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, hInst, 0);
    g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, KbProc, hInst, 0);
    SetEvent(g_hookReady);
    if (!g_hook) return;
    SetTimer(nullptr, 0, 120000, nullptr);       // watchdog ticks into this queue
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (m.message == WM_HOOK_RESET) { ResetPress(); continue; }
        if (m.message == WM_TIMER || m.message == WM_HOOK_REHOOK) {   // re-hook (harmless if still alive)
            // Install the new hook BEFORE dropping the old one, so there is no gap in
            // which a notch slips through unsmoothed (or a remapped press goes native).
            if (HHOOK nh = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, hInst, 0)) { if (g_hook) UnhookWindowsHookEx(g_hook); g_hook = nh; }
            if (HHOOK nk = SetWindowsHookExW(WH_KEYBOARD_LL, KbProc, hInst, 0)) { if (g_kbHook) UnhookWindowsHookEx(g_kbHook); g_kbHook = nk; }
            continue;
        }
        TranslateMessage(&m); DispatchMessageW(&m);
    }
    if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
    if (g_kbHook) { UnhookWindowsHookEx(g_kbHook); g_kbHook = nullptr; }
}

// ------------------------------------------------------------------ tray icon
static Gdiplus::Color gpc(COLORREF c);
static void drawSvgG(Gdiplus::Graphics& g, int x, int y, int size, COLORREF col, const SvgIcon& ic, double strokeW, bool solid);

// App/tray icon: accent rounded square + the white HugeIcons mouse on top.
static HICON CreateBrandIcon() {
    const int sz = 32;
    Gdiplus::Bitmap bmp(sz, sz, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        Gdiplus::GraphicsPath p; float d = 13;
        p.AddArc(0.f, 0.f, d, d, 180, 90); p.AddArc(sz - d, 0.f, d, d, 270, 90);
        p.AddArc((float)sz - d, (float)sz - d, d, d, 0, 90); p.AddArc(0.f, (float)sz - d, d, d, 90, 90); p.CloseFigure();
        Gdiplus::SolidBrush b(gpc(C_ACCENT)); g.FillPath(&b, &p);
        drawSvgG(g, 6, 6, 20, C_BG, kMouseIcon, 1.9, true);   // dark mouse on the light brand square
    }
    Gdiplus::BitmapData bd; Gdiplus::Rect rc(0, 0, sz, sz);
    HICON icon = nullptr;
    if (bmp.LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = sz; bi.bmiHeader.biHeight = -sz;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr; HDC dc = CreateCompatibleDC(nullptr);
        HBITMAP color = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (color && bits) {
            for (int y = 0; y < sz; y++) memcpy((BYTE*)bits + (size_t)y * sz * 4, (BYTE*)bd.Scan0 + (size_t)y * bd.Stride, (size_t)sz * 4);
            HBITMAP mask = CreateBitmap(sz, sz, 1, 1, nullptr);
            ICONINFO ii = { TRUE, 0, 0, mask, color };
            icon = CreateIconIndirect(&ii);
            DeleteObject(mask);
        }
        if (color) DeleteObject(color);
        DeleteDC(dc);
        bmp.UnlockBits(&bd);
    }
    return icon;
}

// ------------------------------------------------------------------ GUI
static const int SB_W = 200, ROW_H = 52, CARD_GAP = 16, WIN_W = 720, WIN_H = 620;
static const int CONTENT_TOP = 72, CONTENT_BOT = WIN_H - 40;   // vertical band the cards are centred within

static int* toggleCfg(int id) {
    switch (id) {
    case ID_ENABLE:  return &g_cfg.scrollOn;
    case ID_MASTER:  return &g_cfg.enabled;
    case ID_REVERSE: return &g_cfg.reverse;
    case ID_REVERSEH: return &g_cfg.reverseH;
    case ID_INVDRAG: return &g_cfg.invertDrag;
    case ID_HORIZ:   return &g_cfg.horizontal;
    case ID_SHIFTH:  return &g_cfg.shiftHoriz;
    case ID_GESTURE: return &g_cfg.gestures;
    case ID_NOACCEL: return &g_cfg.noAccel;
    case ID_SHAKE:   return &g_cfg.shake;
    case ID_STARTUP: return &g_cfg.startup;
    case ID_AUTOUPD: return &g_cfg.autoUpdate;
    }
    return nullptr;
}
struct DdInfo { int* val; const wchar_t* const* opts; int n; bool theme; };
static bool ddInfo(int id, DdInfo& d) {
    static const wchar_t* sm[] = { L"Off", L"Low", L"Medium", L"High", L"Very High", L"Buttery" };
    static const wchar_t* ac[] = { L"Off", L"Low", L"Medium", L"High" };
    d = {};
    if (id >= ID_DYN_BASE && id < ID_DYN_REMOVE) {
        int mi = (id - ID_DYN_BASE) / 16, tr = (id - ID_DYN_BASE) % 16;
        if (mi < 0 || mi >= (int)g_maps.size()) return false;
        BtnMap& m = g_maps[mi];
        switch (tr) {
        case 0: d.val = &m.click;  d.opts = kButtonActions; d.n = kNumButtonActions; return true;
        case 1: d.val = &m.dbl;    d.opts = kButtonActions; d.n = kNumButtonActions; return true;
        case 2: d.val = &m.tri;    d.opts = kButtonActions; d.n = kNumButtonActions; return true;
        case 3: d.val = &m.hold;   d.opts = kButtonActions; d.n = kNumButtonActions; return true;
        case 4: d.val = &m.scroll; d.opts = kScrollActions; d.n = kNumScrollActions; return true;
        case 5: d.val = &m.drag;   d.opts = kDragActions;   d.n = kNumDragActions; return true;
        case 6: d.val = &m.gU;     d.opts = kGestureActions; d.n = kNumGestureActions; return true;
        case 7: d.val = &m.gD;     d.opts = kGestureActions; d.n = kNumGestureActions; return true;
        case 8: d.val = &m.gL;     d.opts = kGestureActions; d.n = kNumGestureActions; return true;
        case 9: d.val = &m.gR;     d.opts = kGestureActions; d.n = kNumGestureActions; return true;
        }
        return false;
    }
    if (id >= ID_EXCL_BASE && id < ID_EXCL_BASE + kMaxExclusions) {    // per-app mode (+ "Remove")
        int i = id - ID_EXCL_BASE;
        if (i < 0 || i >= (int)g_cfg.exclMode.size()) return false;
        d.val = &g_cfg.exclMode[i]; d.opts = kExclModes; d.n = kNumExclModes + 1; return true;
    }
    switch (id) {
    case ID_SMOOTH: d.val = &g_cfg.smoothness; d.opts = sm; d.n = 6; return true;
    case ID_SPEED:  d.val = &g_cfg.speed;      d.opts = kSpeedNames; d.n = 5; return true;
    case ID_TILT:   d.val = &g_cfg.tilt;       d.opts = kTiltActions; d.n = kNumTiltActions; return true;
    case ID_HOLDDLY: d.val = &g_cfg.holdDelay; d.opts = kHoldDelayNames; d.n = 4; return true;
    case ID_DBLSPD:  d.val = &g_cfg.dblSpeed;  d.opts = kDblClickNames;  d.n = 4; return true;
    case ID_DRAGZONE: d.val = &g_cfg.dragZone; d.opts = kDragZoneNames;  d.n = 4; return true;
    case ID_HSPEED: d.val = &g_cfg.hspeed;     d.opts = kHSpeedNames; d.n = 3; return true;
    case ID_MODCTRL: d.val = &g_cfg.modCtrl;   d.opts = kModActions;  d.n = kNumModActions; return true;
    case ID_MODALT:  d.val = &g_cfg.modAlt;    d.opts = kModActions;  d.n = kNumModActions; return true;
    case ID_ACCEL:  d.val = &g_cfg.accel;      d.opts = ac; d.n = 4; return true;
    case ID_SIZE:   d.val = &g_cfg.size;       d.opts = kSizeNames;     d.n = 4; return true;
    case ID_THEME:  d.theme = true; return true;
    }
    return false;
}
static std::wstring comboText(int c) {
    if (!c) return L"Keyboard shortcut";
    int vk = c & 0xFF, mods = c >> 8;
    std::wstring s;
    if (mods & 1) s += L"Ctrl+"; if (mods & 4) s += L"Alt+";
    if (mods & 2) s += L"Shift+"; if (mods & 8) s += L"Win+";
    wchar_t ch = (wchar_t)MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR);
    const wchar_t* nm = nullptr;
    switch (vk) {
    case VK_LEFT: nm = L"Left"; break; case VK_RIGHT: nm = L"Right"; break;
    case VK_UP: nm = L"Up"; break; case VK_DOWN: nm = L"Down"; break;
    case VK_SPACE: nm = L"Space"; break; case VK_RETURN: nm = L"Enter"; break;
    case VK_TAB: nm = L"Tab"; break; case VK_ESCAPE: nm = L"Esc"; break;
    case VK_BACK: nm = L"Backspace"; break; case VK_DELETE: nm = L"Del"; break;
    case VK_HOME: nm = L"Home"; break; case VK_END: nm = L"End"; break;
    case VK_PRIOR: nm = L"PgUp"; break; case VK_NEXT: nm = L"PgDn"; break;
    }
    if (nm) s += nm;
    else if (vk >= VK_F1 && vk <= VK_F24) { wchar_t b[8]; wsprintfW(b, L"F%d", vk - VK_F1 + 1); s += b; }
    else if (ch > 32) s += ch;
    else { wchar_t b[8]; wsprintfW(b, L"0x%02X", vk); s += b; }
    return s;
}
static std::wstring ddText(int id) {
    DdInfo d;
    if (!ddInfo(id, d)) return L"";
    if (d.theme) return g_cfg.theme.empty() ? L"Windows Default" : g_cfg.theme;
    int v = *d.val; if (v < 0 || v >= d.n) v = 0;
    if ((v == ACT_SHORTCUT || actTakesText(v)) && id >= ID_DYN_BASE && id < ID_DYN_REMOVE
        && ((id - ID_DYN_BASE) % 16) <= 3) {           // only Click/Double/Triple/Hold carry combos/text
        int mi = (id - ID_DYN_BASE) / 16, tr = (id - ID_DYN_BASE) % 16;
        if (mi >= 0 && mi < (int)g_maps.size()) {
            const BtnMap& m = g_maps[mi];
            if (v == ACT_SHORTCUT) return comboText(tr == 0 ? m.keyC : tr == 1 ? m.keyD : tr == 2 ? m.keyT : m.keyH);
            std::wstring t = (tr == 0 ? m.txtC : tr == 1 ? m.txtD : tr == 2 ? m.txtT : m.txtH);   // text / target
            if (t.empty()) return d.opts[v];
            if (v == ACT_OPEN) {                         // show the program's name, not its whole path
                std::wstring n = t; if (!n.empty() && n[0] == L'"') { size_t q = n.find(L'"', 1); n = n.substr(1, q == std::wstring::npos ? std::wstring::npos : q - 1); }
                size_t sl = n.find_last_of(L"\\/"); if (sl != std::wstring::npos && sl + 1 < n.size()) n = n.substr(sl + 1);
                if (n.size() > 18) n = n.substr(0, 17) + L"…";
                return L"Open " + n;
            }
            if (t.size() > 16) t = t.substr(0, 15) + L"…";
            return L"“" + t + L"”";
        }
    }
    return d.opts[v];
}

LRESULT CALLBACK KeyCapProc(int nc, WPARAM wp, LPARAM lp) {
    if (nc == HC_ACTION && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN)) {
        int vk = ((KBDLLHOOKSTRUCT*)lp)->vkCode;
        switch (vk) {
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
        case VK_MENU: case VK_LMENU: case VK_RMENU:
        case VK_LWIN: case VK_RWIN: return CallNextHookEx(g_keyCapHook, nc, wp, lp);
        case VK_ESCAPE: g_capturedKey.store(0); return 1;
        }
        int mods = 0;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= 1;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) mods |= 2;
        if (GetAsyncKeyState(VK_MENU) & 0x8000) mods |= 4;
        if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) mods |= 8;
        g_capturedKey.store((mods << 8) | (vk & 0xFF));
        return 1;
    }
    return CallNextHookEx(g_keyCapHook, nc, wp, lp);
}
static int CaptureKeyCombo() {
    g_capturedKey.store(-1);
    g_keyCapHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyCapProc, GetModuleHandleW(nullptr), 0);
    if (!g_keyCapHook) return 0;
    wchar_t old[64]; GetWindowTextW(g_wnd, old, 64);
    SetWindowTextW(g_wnd, L"Press a shortcut…  (Esc to cancel)");
    ULONGLONG start = GetTickCount64();
    while (g_capturedKey.load() == -1 && GetTickCount64() - start < 6000) {
        MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        Sleep(8);
    }
    UnhookWindowsHookEx(g_keyCapHook); g_keyCapHook = nullptr;
    SetWindowTextW(g_wnd, old);
    int c = g_capturedKey.load();
    return c < 0 ? 0 : c;
}

// Modal dark text-input dialog (for the "Type text" action).
static HWND g_inputEdit = nullptr;
static int  g_inputState = 0;
LRESULT CALLBACK InputProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC: {
        static HBRUSH br = CreateSolidBrush(C_CARD);
        HDC dc = (HDC)w; SetTextColor(dc, C_TEXT); SetBkColor(dc, C_CARD); SetBkMode(dc, TRANSPARENT);
        return (LRESULT)br;
    }
    case WM_CLOSE: g_inputState = -1; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static std::wstring InputText(const wchar_t* title, const std::wstring& init,
                              const wchar_t* prompt = L"Text to type when the button fires:") {
    HINSTANCE hi = GetModuleHandleW(nullptr);
    int W = P(380), H = P(150);
    int x = (GetSystemMetrics(SM_CXSCREEN) - W) / 2, y = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;
    HWND win = CreateWindowExW(WS_EX_TOPMOST, L"SmoolyInput", title,
                               WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, W, H, g_wnd, nullptr, hi, nullptr);
    if (!win) return L"";
    BOOL dark = TRUE; DwmSetWindowAttribute(win, 20, &dark, sizeof(dark));
    HWND lbl = CreateWindowW(L"STATIC", prompt, WS_CHILD | WS_VISIBLE,
                             P(16), P(12), W - P(32), P(20), win, nullptr, hi, nullptr);
    g_inputEdit = CreateWindowW(L"EDIT", init.c_str(), WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                                P(16), P(40), W - P(32), P(30), win, (HMENU)1, hi, nullptr);
    HWND hint = CreateWindowW(L"STATIC", L"Enter to save  ·  Esc to cancel", WS_CHILD | WS_VISIBLE,
                              P(16), P(80), W - P(32), P(18), win, nullptr, hi, nullptr);
    SendMessageW(lbl, WM_SETFONT, (WPARAM)g_font, TRUE);
    SendMessageW(g_inputEdit, WM_SETFONT, (WPARAM)g_font, TRUE);
    SendMessageW(hint, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);
    ShowWindow(win, SW_SHOW); SetForegroundWindow(win);
    SetFocus(g_inputEdit); SendMessageW(g_inputEdit, EM_SETSEL, 0, -1);
    g_inputState = 0;
    MSG m;
    while (g_inputState == 0 && GetMessageW(&m, nullptr, 0, 0)) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN) { g_inputState = 1; continue; }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) { g_inputState = -1; continue; }
        TranslateMessage(&m); DispatchMessageW(&m);
    }
    std::wstring result;
    if (g_inputState == 1) { wchar_t buf[512]; GetWindowTextW(g_inputEdit, buf, 512); result = buf; }
    DestroyWindow(win); g_inputEdit = nullptr;
    return result;
}

// No scrolling anywhere: every page fits the fixed window (the Buttons page shows
// one registered button at a time via a selector), so we only ever show/hide the
// current page's controls — nothing moves, so there is nothing to flicker.
// Content scroll (only ever non-zero when a page is taller than the window can grow).
static int g_scrollY = 0, g_scrollMax = 0;

static void relayout(HWND h) {
    // Child controls are real windows, so the paint-side clip region does not contain
    // them: one that scrolls past the top would float over the page title. Hide any
    // control not fully inside the content band instead.
    int bandTop = P(CONTENT_TOP) - P(6), bandBot = INT_MAX;
    if (g_scrollY && h) { RECT cr; GetClientRect(h, &cr); bandBot = cr.bottom - P(30); }
    for (auto& r : g_rows) {
        bool vis = (r.page == g_page);
        int y = r.cy - g_scrollY;
        if (vis) SetWindowPos(r.ctrl, nullptr, r.cx, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (vis && g_scrollY && (y < bandTop || y + r.ch > bandBot)) vis = false;
        ShowWindow(r.ctrl, vis ? SW_SHOW : SW_HIDE);
    }
    if (h) InvalidateRect(h, nullptr, TRUE);
}
static void ShowPage(int p) {
    if (p != g_page) g_scrollY = 0;                        // a fresh page starts at the top
    g_page = p;
    if (!g_wnd) { relayout(g_wnd); return; }
    int mb = 0;                                            // deepest visible control on this page
    for (auto& r : g_rows) if (r.page == p) { int b = r.top + r.h; if (b > mb) mb = b; }
    int wantClient = mb + P(48);                           // leave room for the footer line
    if (wantClient < P(WIN_H)) wantClient = P(WIN_H);      // never shrink below the base height

    // Never grow past the monitor: a window taller than the work area puts its bottom
    // rows out of reach (a real risk on the Buttons page at 150% DPI, where the gesture
    // rows push the content to ~1250px). Whatever doesn't fit becomes wheel-scrollable.
    RECT wa = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    { MONITORINFO mi = { sizeof(mi) };
      HMONITOR mon = MonitorFromWindow(g_wnd, MONITOR_DEFAULTTONEAREST);
      if (mon && GetMonitorInfoW(mon, &mi)) wa = mi.rcWork; }
    RECT wr, cr; GetWindowRect(g_wnd, &wr); GetClientRect(g_wnd, &cr);
    int ncH = (wr.bottom - wr.top) - (cr.bottom - cr.top);
    int maxClient = (wa.bottom - wa.top) - ncH;
    int content = wantClient;
    if (wantClient > maxClient) wantClient = maxClient;
    g_scrollMax = content - wantClient; if (g_scrollMax < 0) g_scrollMax = 0;
    if (g_scrollY > g_scrollMax) g_scrollY = g_scrollMax;
    relayout(g_wnd);
    int nc = (wr.bottom - wr.top) - (cr.bottom - cr.top);  // title bar + borders
    int wantWin = wantClient + ncH;
    if (wr.bottom - wr.top != wantWin)
        SetWindowPos(g_wnd, nullptr, 0, 0, wr.right - wr.left, wantWin, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Scroll the content band (only possible when g_scrollMax > 0 — see ShowPage).
static void scrollContent(HWND h, int dy) {
    if (g_scrollMax <= 0) return;
    int ny = g_scrollY + dy;
    if (ny < 0) ny = 0; else if (ny > g_scrollMax) ny = g_scrollMax;
    if (ny == g_scrollY) return;
    g_scrollY = ny;
    relayout(h);
}

static Gdiplus::Color gpc(COLORREF c);
static void fillRound(HDC dc, RECT rc, int rad, COLORREF col);
static void fillEllipse(HDC dc, int x, int y, int w, int h, COLORREF col);

// Minimal dark slider (pointer speed 1..20). Pos lives in GWLP_USERDATA; drag
// notifies the parent via WM_HSCROLL(SB_THUMBTRACK, pos).
LRESULT CALLBACK SliderProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    const int lo = 1, hi = 20, pad = 8;
    auto setFromX = [&](int x) {
        RECT rc; GetClientRect(h, &rc);
        int span = rc.right - 2 * pad; if (span < 1) span = 1;
        int pos = lo + (int)((double)(x - pad) / span * (hi - lo) + 0.5);
        if (pos < lo) pos = lo; if (pos > hi) pos = hi;
        int old = (int)GetWindowLongPtrW(h, GWLP_USERDATA);
        SetWindowLongPtrW(h, GWLP_USERDATA, pos);
        if (pos != old) {                                   // only repaint / re-apply on a real change
            InvalidateRect(h, nullptr, FALSE);
            SendMessageW(GetParent(h), WM_HSCROLL, MAKEWPARAM(SB_THUMBTRACK, pos), (LPARAM)h);
        }
    };
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN: SetCapture(h); setFromX((short)LOWORD(l)); return 0;
    case WM_MOUSEMOVE:   if (w & MK_LBUTTON) setFromX((short)LOWORD(l)); return 0;
    case WM_LBUTTONUP: {                                    // persist once, on release (no per-pixel disk writes)
        ReleaseCapture();
        int pos = (int)GetWindowLongPtrW(h, GWLP_USERDATA);
        SendMessageW(GetParent(h), WM_HSCROLL, MAKEWPARAM(SB_THUMBPOSITION, pos), (LPARAM)h);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC hdc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HDC dc = CreateCompatibleDC(hdc);                  // double-buffer -> zero flicker while dragging
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom); HGDIOBJ ob = SelectObject(dc, bmp);
        HBRUSH bg = CreateSolidBrush(C_CARD); FillRect(dc, &rc, bg); DeleteObject(bg);
        int cy = rc.bottom / 2, span = rc.right - 2 * pad, th = P(4);
        int pos = (int)GetWindowLongPtrW(h, GWLP_USERDATA);
        int px = pad + (int)((double)(pos - lo) / (hi - lo) * span);
        RECT track = { pad, cy - th / 2, rc.right - pad, cy + th / 2 };  fillRound(dc, track, th / 2, C_LINE);
        RECT fill  = { pad, cy - th / 2, px, cy + th / 2 };              fillRound(dc, fill,  th / 2, C_ACCENT);
        int r = P(9); fillEllipse(dc, px - r, cy - r, 2 * r, 2 * r, RGB(255, 255, 255));
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
        EndPaint(h, &ps); return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

// Capture box: click a mouse button inside it to register that button.
LRESULT CALLBACK CaptureProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_MBUTTONDOWN: SendMessageW(GetParent(h), WM_APP + 2, 3, 0); return 0;
    case WM_XBUTTONDOWN: SendMessageW(GetParent(h), WM_APP + 2, (HIWORD(w) == XBUTTON1 ? 4 : 5), 0); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HBRUSH bg = CreateSolidBrush(C_BG); FillRect(dc, &rc, bg); DeleteObject(bg);
        Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::Pen pen(gpc(C_LINE), (Gdiplus::REAL)P(2)); pen.SetDashStyle(Gdiplus::DashStyleDash);
        float x = (float)P(2), y = (float)P(2), ww = (float)(rc.right - P(4)), hh = (float)(rc.bottom - P(4)), d = (float)P(24);
        Gdiplus::GraphicsPath pth;
        pth.AddArc(x, y, d, d, 180, 90); pth.AddArc(x + ww - d, y, d, d, 270, 90);
        pth.AddArc(x + ww - d, y + hh - d, d, d, 0, 90); pth.AddArc(x, y + hh - d, d, d, 90, 90); pth.CloseFigure();
        g.DrawPath(&pen, &pth);
        int gsz = P(26);   // "Mouse Icons" pack glyph, left of the hint text
        drawSvgG(g, rc.left + P(24), (rc.bottom - gsz) / 2, gsz, C_TEXT2, kMouseDeviceIcon, 1.9, false);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, C_TEXT2); SelectObject(dc, g_font);
        RECT tr = rc; tr.left += P(24) + gsz + P(10);   // clear the glyph: centring over the
        DrawTextW(dc, L"Click a mouse button here (middle / back / forward) to add it",
                  -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);   // full rect overlapped it
        EndPaint(h, &ps); return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static const wchar_t* cardHeader(int page, int card) {
    // Buttons page identifies the selection via the pills; no card header there.
    switch (page) {
    case 0: return card == 0 ? L"Momentum" : L"Direction & tilt";
    case 1: return card == 0 ? L"Movement" : card == 1 ? L"Find the cursor" : L"Appearance";
    case 3: return card == 0 ? L"Wheel modifiers" : L"Gestures";
    case 2: return card == 50 ? L"All buttons" : nullptr;
    case 4: return card == 0 ? L"General" : L"Apps to ignore";
    }
    return nullptr;
}

// Owner-draw BUTTONs erase to the default (light) background for one frame before
// WM_DRAWITEM repaints -> the white flash on show/create. WM_DRAWITEM fills the whole
// rect itself, so we subclass to swallow the erase entirely.
static WNDPROC g_btnProc = nullptr;
static LRESULT CALLBACK OwnerBtnProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_ERASEBKGND) return 1;
    return CallWindowProcW(g_btnProc, h, m, w, l);
}
static HWND makeOwnerBtn(HWND parent, int id, int x, int y, int w, int h) {
    HWND c = CreateWindowW(L"BUTTON", L"", WS_CHILD | BS_OWNERDRAW, x, y, w, h,
                           parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SetWindowTheme(c, L"", L"");
    if (!g_btnProc) g_btnProc = (WNDPROC)GetWindowLongPtrW(c, GWLP_WNDPROC);
    SetWindowLongPtrW(c, GWLP_WNDPROC, (LONG_PTR)OwnerBtnProc);
    return c;
}

// Create one control for a row + record its UiRow. Geometry is derived from `kind`
// so both the static pages and the dynamic Buttons page stay pixel-consistent.
//   kind: 0 toggle · 1 dropdown · 2 slider · 5 remove-button
static void addRow(HWND hwnd, int page, int card, int kind, int id, const wchar_t* label, int rowTop, const wchar_t* desc = L"") {
    HINSTANCE hi = GetModuleHandleW(nullptr);
    const int right = P(WIN_W - 28) - P(20), rowH = P(ROW_H);   // inset controls from the card's right edge
    int cw = kind == 0 ? P(44) : kind == 1 ? P(194) : (kind == 5 || kind == 8) ? P(120) : P(250);
    int ch = kind == 0 ? P(26) : kind == 2 ? P(24) : P(28);
    int cx = right - cw;
    int cy = rowTop + (rowH - ch) / 2;
    HWND c;
    if (kind == 2) {
        c = CreateWindowW(L"SmoolySlider", L"", WS_CHILD, cx, cy, cw, ch, hwnd, (HMENU)(INT_PTR)id, hi, nullptr);
        SetWindowLongPtrW(c, GWLP_USERDATA, g_cfg.pointerSpeed > 0 ? g_cfg.pointerSpeed : g_sysSpeed);
    } else {
        c = makeOwnerBtn(hwnd, id, cx, cy, cw, ch);
    }
    g_rows.push_back({ page, card, kind, rowTop, rowH, cx, cy, ch, c, label, desc });
}

// ---- exclusion list (General page, card 1) ---------------------------------
// Dynamic like the Buttons page, so it gets its own build/rebuild pair. g_exclTop
// is where BuildControls left off after the Startup card.
static int g_exclTop = 0;
static void BuildExclusionsPage(HWND hwnd) {
    int y = g_exclTop + P(CARD_GAP) + P(22) + P(8);   // card gap + header, matching BuildControls
    for (size_t i = 0; i < g_cfg.exclude.size(); i++) {
        int md = i < g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0;
        addRow(hwnd, 4, 1, 1, ID_EXCL_BASE + (int)i, g_cfg.exclude[i].c_str(), y,
               md == 1 ? L"Wheel stays native here; buttons still remapped"
             : md == 2 ? L"Buttons stay native here; wheel still smooth"
                       : L"Wheel and buttons stay native here");
        y += P(ROW_H);
    }
    if ((int)g_cfg.exclude.size() < kMaxExclusions) {
        addRow(hwnd, 4, 1, 8, ID_EXCL_RUN, L"Add a running app…", y, L"Pick from the apps open right now");
        y += P(ROW_H);
        addRow(hwnd, 4, 1, 8, ID_EXCL_ADD, L"Add an app…", y, L"Browse for a program");
    }
}
static void RebuildExclusions(HWND hwnd) {
    for (auto it = g_rows.begin(); it != g_rows.end();) {
        if (it->page == 4 && it->card == 1) { DestroyWindow(it->ctrl); it = g_rows.erase(it); }
        else ++it;
    }
    BuildExclusionsPage(hwnd);
    ShowPage(g_page);
}

// Timing shared by every registered button. Its own card below the selected button's.
static void BuildButtonTiming(HWND hwnd, int y) {
    y += P(CARD_GAP) + P(22) + P(8);
    addRow(hwnd, 2, 50, 1, ID_HOLDDLY,  L"Hold delay",            y, L"How long a press lasts before it counts as Hold"); y += P(ROW_H);
    addRow(hwnd, 2, 50, 1, ID_DBLSPD,   L"Double-click speed",    y, L"Time allowed between the clicks of a double-click"); y += P(ROW_H);
    addRow(hwnd, 2, 50, 1, ID_DRAGZONE, L"Drag sensitivity",      y, L"Movement needed before a held button drags"); y += P(ROW_H);
    addRow(hwnd, 2, 50, 0, ID_INVDRAG,  L"Invert drag direction", y, L"Flip pan, swipe, autoscroll, zoom and volume drags");
}
static std::wstring btnPillName(int b) {
    return b == 3 ? L"Middle" : b == 4 ? L"Back" : b == 5 ? L"Forward" : L"Button";
}
// One button at a time: capture box, a selector pill per registered button, and the
// selected button's card. Nothing overflows the fixed window -> no scrolling, no flicker.
static void BuildButtonsPage(HWND hwnd) {
    HINSTANCE hi = GetModuleHandleW(nullptr);
    const int left = P(SB_W + 28), right = P(WIN_W - 28), capH = P(58);
    int y = P(76);
    HWND cap = CreateWindowW(L"SmoolyCapture", L"", WS_CHILD, left, y, right - left, capH,
                             hwnd, (HMENU)(INT_PTR)ID_CAPTURE, hi, nullptr);
    g_rows.push_back({ 2, -1, 4, y, capH, left, y, capH, cap, L"" });
    y += capH + P(20);

    int n = (int)g_maps.size();
    if (n == 0) { BuildButtonTiming(hwnd, y - P(20)); return; }   // nothing registered yet
    if (g_selBtn < 0) g_selBtn = 0;
    if (g_selBtn >= n) g_selBtn = n - 1;

    int px = left, ph = P(34);                           // selector pills (tabs)
    for (int i = 0; i < n; i++) {
        int pw = P(100);
        HWND c = makeOwnerBtn(hwnd, ID_SEL_BASE + i, px, y, pw, ph);
        g_rows.push_back({ 2, -2, 6, y, ph, px, y, ph, c, btnPillName(g_maps[i].button) });
        px += pw + P(10);
    }
    y += ph + P(22);

    static const wchar_t* trg[6] = { L"Click", L"Double-Click", L"Triple-Click", L"Hold", L"Click + Scroll", L"Click + Drag" };
    static const wchar_t* trgD[6] = {
        L"Action when you press this button",
        L"Action for two quick presses",
        L"Action for three quick presses",
        L"Action when you press and hold",
        L"Hold the button, then spin the wheel",
        L"Hold the button, then move the mouse" };
    int mi = g_selBtn;                                   // only the selected button's card
    for (int tr = 0; tr < 6; tr++) { addRow(hwnd, 2, mi, 1, ID_DYN_BASE + mi * 16 + tr, trg[tr], y, trgD[tr]); y += P(ROW_H); }
    if (g_maps[mi].drag == 7) {                          // Gesture: 4 direction actions
        static const wchar_t* gname[4] = { L"Gesture ↑ Up", L"Gesture ↓ Down", L"Gesture ← Left", L"Gesture → Right" };
        static const wchar_t* gdesc[4] = { L"Flick up while holding the button", L"Flick down while holding the button",
                                           L"Flick left while holding the button", L"Flick right while holding the button" };
        for (int g = 0; g < 4; g++) { addRow(hwnd, 2, mi, 1, ID_DYN_BASE + mi * 16 + 6 + g, gname[g], y, gdesc[g]); y += P(ROW_H); }
    }
    addRow(hwnd, 2, mi, 5, ID_DYN_REMOVE + mi, L"Remove this button", y, L"Forget this mapping and restore default");
    y += P(ROW_H);
    BuildButtonTiming(hwnd, y);
}
static void RebuildButtons(HWND hwnd) {
    for (auto it = g_rows.begin(); it != g_rows.end();) {
        if (it->page == 2) { DestroyWindow(it->ctrl); it = g_rows.erase(it); }
        else ++it;
    }
    BuildButtonsPage(hwnd);
    ShowPage(g_page);
}

// About page: two cards. Card 1 (identity) holds a primary Donate button; card 2
// (Support & links) holds Website / GitHub / Email as full-width list rows. The
// static text (name, version, credit, contact, headers) is painted in drawAbout().
static void BuildAboutPage(HWND hwnd) {
    const int cardL = P(SB_W + 28), cardR = P(WIN_W - 28);
    HWND d = makeOwnerBtn(hwnd, ID_DONATE, cardL, P(250), P(150), P(42));   // compact, left-aligned pill
    g_rows.push_back({ PAGE_ABOUT, -3, 7, P(250), P(42), cardL, P(250), P(42), d, L"♥  Donate", L"" });
    struct { int id; const wchar_t* label; } sec[4] = { { ID_UPDATE, L"Check for updates" },
                                                        { ID_WEBSITE, L"Website" }, { ID_GITHUB, L"GitHub" }, { ID_EMAIL, L"Email" } };
    int y = P(346), h = P(52);                 // flat, contiguous list rows (dividers drawn per-row)
    for (int i = 0; i < 4; i++) {
        HWND c = makeOwnerBtn(hwnd, sec[i].id, cardL, y, cardR - cardL, h);
        g_rows.push_back({ PAGE_ABOUT, -3, 7, y, h, cardL, y, h, c, sec[i].label, L"" });
        y += h;
    }
}

static void BuildControls(HWND hwnd) {
    struct Def { int page, card, kind, id; const wchar_t* label; const wchar_t* desc; };
    static const Def defs[] = {
        { 0, 0, 0, ID_ENABLE,  L"Smooth scrolling",                   L"Add momentum and easing to the mouse wheel" },
        { 0, 0, 1, ID_SMOOTH,  L"Smoothness",                         L"How long each notch keeps gliding" },
        { 0, 0, 1, ID_SPEED,   L"Speed",                              L"Distance covered per wheel notch" },
        { 0, 0, 1, ID_ACCEL,   L"Acceleration",                       L"Flick faster to scroll farther" },
        { 0, 1, 0, ID_REVERSE, L"Reverse vertical scrolling",         L"Flip up / down (natural scrolling)" },
        { 0, 1, 0, ID_REVERSEH,L"Reverse horizontal scrolling",       L"Flip left / right on the tilt or thumb wheel" },
        { 0, 1, 1, ID_TILT,    L"Tilt / thumb wheel",                 L"Scroll sideways, or use each tilt as a button" },
        { 0, 1, 0, ID_SHIFTH,  L"Shift scrolls sideways",             L"Hold Shift and scroll to move horizontally" },
        { 0, 1, 1, ID_HSPEED,  L"Horizontal speed",                   L"Sideways distance per notch" },
        { 1, 0, 2, ID_PSPEED,  L"Pointer speed",                      L"Base cursor speed" },
        { 1, 0, 0, ID_NOACCEL, L"Disable pointer acceleration",       L"Move the cursor 1:1 with your hand" },
        { 1, 1, 0, ID_SHAKE,   L"Shake to locate",                    L"Briefly enlarge the cursor when you shake it" },
        { 1, 2, 1, ID_THEME,   L"Cursor theme",                       L"Pick a cursor art style" },
        { 1, 2, 1, ID_SIZE,    L"Cursor size",                        L"Overall cursor scale" },
        { 3, 0, 1, ID_MODCTRL, L"Ctrl + wheel",                       L"What holding Ctrl does to the wheel" },
        { 3, 0, 1, ID_MODALT,  L"Alt + wheel",                        L"What holding Alt does to the wheel" },
        { 3, 1, 0, ID_GESTURE, L"Click gestures",                     L"Alt-click selects a word; hold C and drag to copy" },
        { 4, 0, 0, ID_MASTER,  L"smooly is on",                       L"Pause everything with Ctrl+Alt+Shift+S" },
        { 4, 0, 0, ID_STARTUP, L"Launch when Windows starts",         L"Run smooly automatically after you sign in" },
        { 4, 0, 0, ID_AUTOUPD, L"Check for updates automatically",    L"Look for a new version after you sign in" },
        { 4, 0, 8, ID_EXPORT,  L"Back up settings",                   L"Save every setting to a file" },
        { 4, 0, 8, ID_IMPORT,  L"Restore settings",                   L"Load settings from a backup file" },
    };

    int py[kNumPages], lastCard[kNumPages];
    for (int i = 0; i < kNumPages; i++) { py[i] = P(CONTENT_TOP); lastCard[i] = -1; }

    for (auto& d : defs) {
        int& y = py[d.page];
        if (d.card != lastCard[d.page]) {
            if (lastCard[d.page] != -1) y += P(CARD_GAP);
            if (cardHeader(d.page, d.card)) y += P(22);
            y += P(8);
            lastCard[d.page] = d.card;
        }
        addRow(hwnd, d.page, d.card, d.kind, d.id, d.label, y, d.desc);
        y += P(ROW_H);
    }
    g_exclTop = py[4];
    BuildExclusionsPage(hwnd);
    BuildButtonsPage(hwnd);
    BuildAboutPage(hwnd);
    ShowPage(0);
}

static void ShowTrayMenu(HWND hwnd) {
    POINT p; GetCursorPos(&p);
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_OPEN, L"Open settings");
    AppendMenuW(m, MF_STRING | (g_cfg.enabled ? MF_CHECKED : MF_UNCHECKED), IDM_TOGGLE, L"Enabled\tCtrl+Alt+Shift+S");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    if (!g_lastAppExe.empty()) {
        bool listed = false;
        for (auto& e : g_cfg.exclude) if (!_wcsicmp(e.c_str(), g_lastAppExe.c_str())) { listed = true; break; }
        std::wstring t = (listed ? L"Already ignoring " : L"Ignore ") + g_lastAppExe;
        AppendMenuW(m, MF_STRING | (listed || (int)g_cfg.exclude.size() >= kMaxExclusions ? MF_GRAYED : 0), IDM_IGNORE, t.c_str());
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(m, MF_STRING, IDM_QUIT, L"Quit smooly");
    SetForegroundWindow(hwnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, nullptr);
    DestroyMenu(m);
}

static RECT sidebarItem(int i) {
    RECT r = { P(12), P(58) + i * P(46), P(SB_W - 12), P(58) + i * P(46) + P(40) };
    return r;
}
static Gdiplus::Color gpc(COLORREF c) { return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); }
static void roundPath(Gdiplus::GraphicsPath& p, RECT rc, int rad) {
    float x = (float)rc.left, y = (float)rc.top, w = (float)(rc.right - rc.left), h = (float)(rc.bottom - rc.top);
    float d = rad * 2.0f; if (d > w) d = w; if (d > h) d = h;
    p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}
static void fillRound(HDC dc, RECT rc, int rad, COLORREF col) {
    Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::GraphicsPath p; roundPath(p, rc, rad);
    Gdiplus::SolidBrush b(gpc(col)); g.FillPath(&b, &p);
}
static void strokeRound(HDC dc, RECT rc, int rad, COLORREF col, float width) {
    Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::GraphicsPath p; roundPath(p, rc, rad);
    Gdiplus::Pen pen(gpc(col), width); g.DrawPath(&pen, &p);
}
static void fillRoundGrad(HDC dc, RECT rc, int rad, COLORREF top, COLORREF bot) {
    Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::GraphicsPath p; roundPath(p, rc, rad);
    Gdiplus::LinearGradientBrush b(Gdiplus::Rect(rc.left, rc.top - 1, rc.right - rc.left, rc.bottom - rc.top + 2),
                                   gpc(top), gpc(bot), Gdiplus::LinearGradientModeVertical);
    g.FillPath(&b, &p);
}
static void fillEllipse(HDC dc, int x, int y, int w, int h, COLORREF col) {
    Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::SolidBrush b(gpc(col)); g.FillEllipse(&b, x, y, w, h);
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
static void drawSvgG(Gdiplus::Graphics& g, int x, int y, int size, COLORREF col, const SvgIcon& ic, double strokeW, bool solid) {
    Gdiplus::GraphicsState st = g.Save();
    g.TranslateTransform((float)x, (float)y);
    g.ScaleTransform((float)(size / 24.0), (float)(size / 24.0));
    if (solid) {
        Gdiplus::GraphicsPath gp; gp.SetFillMode(Gdiplus::FillModeAlternate);
        for (int i = 0; i < ic.n; i++) svgBuild(gp, ic.paths[i]);
        Gdiplus::SolidBrush b(gpc(col)); g.FillPath(&b, &gp);
    } else {
        Gdiplus::Pen pen(gpc(col), (float)strokeW);
        pen.SetLineJoin(Gdiplus::LineJoinRound); pen.SetStartCap(Gdiplus::LineCapRound); pen.SetEndCap(Gdiplus::LineCapRound);
        for (int i = 0; i < ic.n; i++) { Gdiplus::GraphicsPath gp; svgBuild(gp, ic.paths[i]); g.DrawPath(&pen, &gp); }
    }
    g.Restore(st);
}
static void drawSvg(HDC dc, int x, int y, int size, COLORREF col, const SvgIcon& ic, double strokeW = 1.6, bool solid = false) {
    Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    drawSvgG(g, x, y, size, col, ic, strokeW, solid);
}

// ---- Grab (hand-pan) cursor ------------------------------------------------
// Render the pan hand once into a system-sized ARGB cursor: a dark rim (wide
// stroke) under a white fill so it reads on any background, like a real cursor.
static HCURSOR BuildGrabCursor() {
    int w = GetSystemMetrics(SM_CXCURSOR), h = GetSystemMetrics(SM_CYCURSOR);
    if (w < 32) w = 32; if (h < 32) h = 32;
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
static void ApplyGrabCursor() {
    HCURSOR hand = BuildGrabCursor();
    if (!hand) return;
    for (auto& role : kThemeRoles) {
        if (role.anim) continue;
        if (HCURSOR c = CopyCursor(hand)) SetSystemCursor(c, role.ocr);
    }
    DestroyCursor(hand);
}

static void ReleaseGrabCursor() {
    ReassertCursors();   // reload the theme scheme + reapply the chosen size
}
static void drawToggle(const DRAWITEMSTRUCT* d) {
    HDC dc = d->hDC; RECT rc = d->rcItem;
    int* v = toggleCfg(d->CtlID); bool on = v && *v;
    HBRUSH bg = CreateSolidBrush(C_CARD); FillRect(dc, &rc, bg); DeleteObject(bg);
    int h = rc.bottom - rc.top;
    fillRound(dc, rc, h, on ? C_ACCENT : C_KNOB);
    int kr = h / 2 - P(3), cy = (rc.top + rc.bottom) / 2;
    int kx = on ? rc.right - h / 2 : rc.left + h / 2;
    // knob must contrast its track: dark on the light "on" track, light on the dark "off" track.
    fillEllipse(dc, kx - kr, cy - kr, 2 * kr, 2 * kr, on ? C_BG : RGB(0xcf, 0xcf, 0xcf));
}
static void drawDropdown(const DRAWITEMSTRUCT* d) {
    HDC dc = d->hDC; RECT rc = d->rcItem;
    HBRUSH bg = CreateSolidBrush(C_CARD); FillRect(dc, &rc, bg); DeleteObject(bg);
    fillRound(dc, rc, P(12), C_CARD2); strokeRound(dc, rc, P(12), C_LINE, 1.0f);
    SetBkMode(dc, TRANSPARENT);
    std::wstring t = ddText(d->CtlID);
    RECT tr = rc; tr.left += P(12); tr.right -= P(28);
    SelectObject(dc, g_font); SetTextColor(dc, C_TEXT);
    DrawTextW(dc, t.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT cr = rc; cr.right -= P(9);
    SelectObject(dc, g_fontIcon); SetTextColor(dc, C_TEXT2);
    wchar_t chev[2] = { 0xE70D, 0 };
    DrawTextW(dc, chev, 1, &cr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}
static void drawRemove(const DRAWITEMSTRUCT* d) {
    HDC dc = d->hDC; RECT rc = d->rcItem;
    HBRUSH bg = CreateSolidBrush(C_CARD); FillRect(dc, &rc, bg); DeleteObject(bg);
    fillRound(dc, rc, P(12), C_CARD2); strokeRound(dc, rc, P(12), C_LINE, 1.0f);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, C_DANGER);
    SelectObject(dc, g_font);
    DrawTextW(dc, L"Remove", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static void drawActionBtn(const DRAWITEMSTRUCT* d) {   // neutral pill action (e.g. "Add an app…")
    HDC dc = d->hDC; RECT rc = d->rcItem;
    HBRUSH bg = CreateSolidBrush(C_CARD); FillRect(dc, &rc, bg); DeleteObject(bg);
    fillRound(dc, rc, P(12), C_CARD2); strokeRound(dc, rc, P(12), C_LINE, 1.0f);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, C_TEXT);
    SelectObject(dc, g_font);
    DrawTextW(dc, L"Add…", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static void drawSelPill(const DRAWITEMSTRUCT* d) {   // Buttons-page selector tab
    HDC dc = d->hDC; RECT rc = d->rcItem;
    bool sel = (int)d->CtlID - ID_SEL_BASE == g_selBtn;
    HBRUSH bg = CreateSolidBrush(C_BG); FillRect(dc, &rc, bg); DeleteObject(bg);
    int pr = rc.bottom - rc.top;
    fillRound(dc, rc, pr, sel ? C_SELBG : C_CARD2); strokeRound(dc, rc, pr, C_LINE, 1.0f);
    std::wstring lbl; for (auto& r : g_rows) if (r.ctrl == d->hwndItem) { lbl = r.label; break; }
    COLORREF fg = sel ? C_TEXT : C_TEXT2;
    int mi = (int)d->CtlID - ID_SEL_BASE;                  // which registered button this pill is
    int btn = (mi >= 0 && mi < (int)g_maps.size()) ? g_maps[mi].button : 0;
    int gsz = P(16);                                       // "Mouse Icons" pack glyph on the pill
    drawSvg(dc, rc.left + P(12), (rc.top + rc.bottom - gsz) / 2, gsz, fg, mouseGlyphFor(btn), 1.6, false);
    SetBkMode(dc, TRANSPARENT); SelectObject(dc, g_font);
    SetTextColor(dc, fg);
    RECT tr = rc; tr.left += P(20);                        // center the label in the space beside the glyph
    DrawTextW(dc, lbl.c_str(), -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}
static const SvgIcon* linkIcon(int id) {
    return id == ID_WEBSITE ? &kGlobeIcon : id == ID_GITHUB ? &kGithubIcon
         : id == ID_EMAIL   ? &kMailIcon  : id == ID_UPDATE ? &kUpdateIcon : nullptr;
}

// Run the whole update on a worker thread: the GUI thread must stay responsive while
// we talk to the network. `silent` is the launch-time check — it says nothing at all
// unless there's actually an update, so being offline is quiet.
static std::atomic<bool> g_updBusy{false};
static void RunUpdateCheck(HWND owner, bool silent) {
    if (g_updBusy.exchange(true)) return;              // one at a time
    std::thread([owner, silent]() {
        UpdateInfo up;
        bool ok = CheckForUpdate(up);
        if (!ok) {
            if (!silent) MessageBoxW(owner, L"Couldn't reach GitHub to check for updates.\n"
                                            L"Check your connection and try again.",
                                     L"smooly", MB_ICONWARNING | MB_OK);
        } else if (!up.newer) {
            if (!silent) MessageBoxW(owner, L"smooly is up to date.", L"smooly", MB_ICONINFORMATION | MB_OK);
        } else if (up.assetUrl.empty()) {
            // A release exists but ships no installer — send them to the page instead.
            std::wstring m = L"smooly " + up.version + L" is available, but this release has no "
                             L"installer attached.\n\nOpen the releases page?";
            if (MessageBoxW(owner, m.c_str(), L"smooly", MB_ICONINFORMATION | MB_YESNO) == IDYES)
                ShellExecuteW(nullptr, L"open", (std::wstring(URL_GITHUB) + L"/releases").c_str(),
                              nullptr, nullptr, SW_SHOWNORMAL);
        } else {
            // Installing closes smooly and runs an installer, so always confirm — even
            // with auto-update on. Silently swapping the binary under someone mid-scroll
            // is not something to do without a yes.
            std::wstring m = L"smooly " + up.version + L" is available (you have " APP_VERSION L").\n\n"
                             L"Download and install it now? smooly will close and reopen.";
            if (MessageBoxW(owner, m.c_str(), L"Update available", MB_ICONQUESTION | MB_YESNO) == IDYES) {
                wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
                std::wstring path = std::wstring(tmp) + L"smooly-" + up.version + L"-setup.exe";
                if (DownloadTo(up.assetUrl, path)) {
                    // Inno Setup: /SILENT shows only a progress bar, and CloseApplications=force
                    // in the .iss lets it replace our exe. Quit so nothing is locked.
                    if ((INT_PTR)ShellExecuteW(nullptr, L"open", path.c_str(),
                                               L"/SILENT /NORESTART", nullptr, SW_SHOWNORMAL) > 32) {
                        PostMessageW(owner, WM_CLOSE_APP, 0, 0);
                    } else {
                        MessageBoxW(owner, L"Couldn't start the installer.", L"smooly", MB_ICONERROR | MB_OK);
                    }
                } else {
                    MessageBoxW(owner, L"Download failed. Please try again later.", L"smooly", MB_ICONERROR | MB_OK);
                }
            }
        }
        g_updBusy.store(false);
    }).detach();
}
static void drawLinkBtn(const DRAWITEMSTRUCT* d) {   // About-page action button
    HDC dc = d->hDC; RECT rc = d->rcItem;
    HBRUSH bg = CreateSolidBrush(C_CARD); FillRect(dc, &rc, bg); DeleteObject(bg);
    std::wstring lbl; for (auto& r : g_rows) if (r.ctrl == d->hwndItem) { lbl = r.label; break; }
    SetBkMode(dc, TRANSPARENT);
    if (d->CtlID == ID_DONATE) {                       // primary action pill (neutral, bordered)
        fillRound(dc, rc, P(10), C_CARD2); strokeRound(dc, rc, P(10), C_LINE, 1.0f);
        SelectObject(dc, g_font); SetTextColor(dc, C_TEXT);
        DrawTextW(dc, lbl.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        return;
    }
    // flat link row: top hairline separator · icon · label · chevron (no per-row card)
    int cy = (rc.top + rc.bottom) / 2;
    HPEN dv = CreatePen(PS_SOLID, 1, C_LINE); HGDIOBJ odv = SelectObject(dc, dv);
    MoveToEx(dc, rc.left + P(2), rc.top, nullptr); LineTo(dc, rc.right - P(2), rc.top);
    SelectObject(dc, odv); DeleteObject(dv);
    if (const SvgIcon* ic = linkIcon(d->CtlID))
        drawSvg(dc, rc.left + P(4), cy - P(10), P(20), C_TEXT, *ic, 1.7, d->CtlID == ID_GITHUB);
    SelectObject(dc, g_font); SetTextColor(dc, C_TEXT);
    RECT tr = rc; tr.left += P(38);
    DrawTextW(dc, lbl.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, g_fontIcon); SetTextColor(dc, C_TEXT2);
    RECT chr = rc; chr.right -= P(6);
    wchar_t chev[2] = { 0xE76C, 0 };
    DrawTextW(dc, chev, 1, &chr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}
// ---- custom dark dropdown popup ----
static std::vector<std::wstring> g_popItems;
static int g_popCur = 0, g_popHover = -1, g_popSel = -2, g_popItemH = 34, g_popTop = 8;
// The action list outgrew the screen, so a popup taller than the room it has scrolls:
// g_popScroll is the pixel offset of the list inside the popup.
static int g_popScroll = 0, g_popScrollMax = 0, g_popWheelAcc = 0;
LRESULT CALLBACK PopupProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto idxAt = [&](int my) { int i = (my + g_popScroll - P(g_popTop)) / g_popItemH; return (my >= 0 && i >= 0 && i < (int)g_popItems.size()) ? i : -1; };
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEWHEEL: {          // forwarded from doDropdown's loop (the popup never has focus)
        g_popWheelAcc += (short)HIWORD(w);
        int px = -g_popWheelAcc * g_popItemH * 3 / WHEEL_DELTA;   // 3 rows per notch, smooth for sub-notch deltas
        g_popWheelAcc = 0;
        int ns = g_popScroll + px; if (ns < 0) ns = 0; if (ns > g_popScrollMax) ns = g_popScrollMax;
        if (ns != g_popScroll) {
            g_popScroll = ns;
            POINT pt; GetCursorPos(&pt); ScreenToClient(h, &pt); g_popHover = idxAt(pt.y);
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSEMOVE: { int i = idxAt((short)HIWORD(l)); if (i != g_popHover) { g_popHover = i; InvalidateRect(h, nullptr, FALSE); } return 0; }
    case WM_LBUTTONUP: {
        int mx = (short)LOWORD(l), my = (short)HIWORD(l); RECT rc; GetClientRect(h, &rc);
        g_popSel = (mx < 0 || my < 0 || mx >= rc.right || my >= rc.bottom) ? -1 : idxAt(my);
        DestroyWindow(h); return 0;
    }
    case WM_LBUTTONDOWN: {
        int mx = (short)LOWORD(l), my = (short)HIWORD(l); RECT rc; GetClientRect(h, &rc);
        if (mx < 0 || my < 0 || mx >= rc.right || my >= rc.bottom) { g_popSel = -1; DestroyWindow(h); }
        return 0;
    }
    case WM_CAPTURECHANGED: if ((HWND)l != h && IsWindow(h)) { if (g_popSel == -2) g_popSel = -1; DestroyWindow(h); } return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC hdc = BeginPaint(h, &ps); RECT cr; GetClientRect(h, &cr);
        HDC dc = CreateCompatibleDC(hdc); HBITMAP bmp = CreateCompatibleBitmap(hdc, cr.right, cr.bottom); HGDIOBJ ob = SelectObject(dc, bmp);
        HBRUSH bg = CreateSolidBrush(RGB(0x1a, 0x1a, 0x1a)); FillRect(dc, &cr, bg); DeleteObject(bg);
        strokeRound(dc, cr, P(12), C_LINE, 1.0f);
        SetBkMode(dc, TRANSPARENT);
        for (int i = 0; i < (int)g_popItems.size(); i++) {
            int y = P(g_popTop) + i * g_popItemH - g_popScroll;
            if (y + g_popItemH < 0 || y > cr.bottom) continue;
            RECT ir = { P(6), y, cr.right - P(6), y + g_popItemH };
            if (i == g_popHover) fillRound(dc, ir, P(8), C_SELBG);
            SelectObject(dc, g_font); SetTextColor(dc, i == g_popHover ? RGB(255, 255, 255) : C_TEXT);
            RECT tr = { P(36), y, cr.right - P(10), y + g_popItemH };
            DrawTextW(dc, g_popItems[i].c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            if (i == g_popCur) {
                SelectObject(dc, g_fontIcon); SetTextColor(dc, i == g_popHover ? RGB(255, 255, 255) : C_ACCENT);
                RECT ck = { P(12), y, P(32), y + g_popItemH }; wchar_t chk[2] = { 0xE73E, 0 };
                DrawTextW(dc, chk, 1, &ck, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
        }
        if (g_popScrollMax > 0) {                       // scroll affordance: a thin thumb on the right
            int trackH = cr.bottom - 2 * P(g_popTop);
            int thumbH = trackH * cr.bottom / (cr.bottom + g_popScrollMax); if (thumbH < P(24)) thumbH = P(24);
            int ty = P(g_popTop) + (trackH - thumbH) * g_popScroll / g_popScrollMax;
            RECT th = { cr.right - P(5), ty, cr.right - P(2), ty + thumbH };
            fillRound(dc, th, P(2), C_LINE);
        }
        BitBlt(hdc, 0, 0, cr.right, cr.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
        EndPaint(h, &ps); return 0;
    }
    case WM_DESTROY: ReleaseCapture(); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Show g_popItems under (or, near the bottom of the screen, above) `anchor` and run a
// modal loop until a pick. Returns the index, or -1 when dismissed.
static int RunPopup(RECT anchor, int cur) {
    g_popCur = cur; g_popHover = cur; g_popSel = -2; g_popItemH = P(34);
    int w = anchor.right - anchor.left; if (w < P(194)) w = P(194);
    int full = 2 * P(g_popTop) + (int)g_popItems.size() * g_popItemH;
    MONITORINFO mi = { sizeof(mi) }; RECT wa = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    if (GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &mi)) wa = mi.rcWork;
    int below = wa.bottom - anchor.bottom - P(8), above = anchor.top - wa.top - P(8);
    bool up = full > below && above > below;
    int room = up ? above : below;
    int ph = full < room ? full : room;
    if (ph < 3 * g_popItemH) ph = full < 3 * g_popItemH ? full : 3 * g_popItemH;
    int py = up ? anchor.top - P(2) - ph : anchor.bottom + P(2);
    int px = anchor.left; if (px + w > wa.right) px = wa.right - w; if (px < wa.left) px = wa.left;
    g_popScrollMax = full - ph; if (g_popScrollMax < 0) g_popScrollMax = 0;
    // Open with the current choice in view (roughly centred) instead of at the top.
    g_popScroll = cur * g_popItemH - (ph - g_popItemH) / 2;
    if (g_popScroll < 0) g_popScroll = 0; if (g_popScroll > g_popScrollMax) g_popScroll = g_popScrollMax;
    g_popWheelAcc = 0;
    HWND pop = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"SmoolyPopup", L"", WS_POPUP,
                               px, py, w, ph, g_wnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, ph + 1, P(12), P(12)); SetWindowRgn(pop, rgn, TRUE);
    ShowWindow(pop, SW_SHOWNA); SetCapture(pop);
    MSG msg;
    while (IsWindow(pop) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_MOUSEWHEEL) { SendMessageW(pop, WM_MOUSEWHEEL, msg.wParam, msg.lParam); continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { g_popSel = -1; DestroyWindow(pop); continue; }
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    return g_popSel;
}

static void doDropdown(HWND hwnd, int id) {
    DdInfo d; if (!ddInfo(id, d)) return;
    g_popItems.clear(); int cur = 0;
    if (d.theme) {
        g_popItems.push_back(L"Windows Default");
        for (auto& t : scanThemes()) g_popItems.push_back(t);
        for (size_t i = 0; i < g_popItems.size(); i++)
            if (g_popItems[i] == g_cfg.theme || (g_cfg.theme.empty() && i == 0)) cur = (int)i;
    } else {
        for (int i = 0; i < d.n; i++) g_popItems.push_back(d.opts[i]);
        cur = (*d.val >= 0 && *d.val < d.n) ? *d.val : 0;
    }
    RECT rc; GetWindowRect(GetDlgItem(hwnd, id), &rc);
    int idx = RunPopup(rc, cur);
    if (idx < 0) return;
    if (d.theme) { std::wstring n = g_popItems[idx]; { std::lock_guard<std::mutex> lock(g_mutex); g_cfg.theme = n; } ApplyCursorTheme(n); }
    else {
        { std::lock_guard<std::mutex> lock(g_mutex); *d.val = idx; }
        if (id == ID_SIZE) ApplyCursorTheme(g_cfg.theme);
        if (id >= ID_DYN_BASE && id < ID_DYN_REMOVE) {
            int mi = (id - ID_DYN_BASE) / 16, tr = (id - ID_DYN_BASE) % 16;
            if ((idx == ACT_SHORTCUT || actTakesText(idx)) && tr <= 3) {   // only Click/Double/Triple/Hold capture a combo/text
                if (idx == ACT_SHORTCUT) {                           // Keyboard shortcut -> capture combo
                    int combo = CaptureKeyCombo();
                    std::lock_guard<std::mutex> lock(g_mutex);       // hook thread reads g_maps
                    if (combo) { if (tr == 0) g_maps[mi].keyC = combo; else if (tr == 1) g_maps[mi].keyD = combo; else if (tr == 2) g_maps[mi].keyT = combo; else g_maps[mi].keyH = combo; }
                    else *d.val = 0;
                } else {                                             // Type text / Open -> prompt for a string
                    std::wstring cur = tr == 0 ? g_maps[mi].txtC : tr == 1 ? g_maps[mi].txtD : tr == 2 ? g_maps[mi].txtT : g_maps[mi].txtH;
                    std::wstring t = (idx == ACT_OPEN)
                        ? InputText(L"Open program or URL", cur, L"Program, file, folder or URL (quote a path to add arguments):")
                        : InputText(L"Type text", cur);
                    std::lock_guard<std::mutex> lock(g_mutex);       // hook thread reads g_maps
                    if (!t.empty()) { if (tr == 0) g_maps[mi].txtC = t; else if (tr == 1) g_maps[mi].txtD = t; else if (tr == 2) g_maps[mi].txtT = t; else g_maps[mi].txtH = t; }
                    else *d.val = 0;
                }
            }
            if (tr == 5) {                                           // Click+Drag changed -> gesture rows appear/disappear
                if (idx == 7) {                                      // switched to Gesture: seed sensible defaults
                    std::lock_guard<std::mutex> lock(g_mutex);
                    BtnMap& m = g_maps[mi];
                    if (!m.gU && !m.gD && !m.gL && !m.gR) { m.gU = 5; m.gD = 6; m.gL = 1; m.gR = 2; }  // TaskView / ShowDesktop / Back / Forward
                }
                SaveConfig(); RebuildButtons(hwnd); return;
            }
        }
        if (id >= ID_EXCL_BASE && id < ID_EXCL_BASE + kMaxExclusions) {   // exclusion mode changed / removed
            int i = id - ID_EXCL_BASE;
            if (idx == kNumExclModes && i < (int)g_cfg.exclude.size()) {  // "Remove from list"
                std::lock_guard<std::mutex> lock(g_mutex);
                g_cfg.exclude.erase(g_cfg.exclude.begin() + i);
                g_cfg.exclMode.erase(g_cfg.exclMode.begin() + i);
            }
            g_exclGen.fetch_add(1); RefreshExcluded();
            SaveConfig();
            if (idx == kNumExclModes) RebuildExclusions(hwnd);
            else InvalidateRect(GetDlgItem(hwnd, id), nullptr, TRUE);
            return;
        }
    }
    SaveConfig();
    InvalidateRect(GetDlgItem(hwnd, id), nullptr, TRUE);
}
static void drawAbout(HDC dc, int cardL, int cardR) {
    SetBkMode(dc, TRANSPARENT);

    // ---- identity (flat — no card) ----
    RECT bd = { cardL, P(92), cardL + P(54), P(92) + P(54) };
    fillRound(dc, bd, P(13), C_CARD2); strokeRound(dc, bd, P(13), C_LINE, 1.0f);
    drawSvg(dc, bd.left + P(13), bd.top + P(13), P(28), C_TEXT, kMouseIcon, 1.9, false);
    int tx = bd.right + P(18);

    SelectObject(dc, g_fontTitle); SetTextColor(dc, C_TEXT);
    TextOutW(dc, tx, P(100), L"smooly", 6);
    SIZE nm; GetTextExtentPoint32W(dc, L"smooly", 6, &nm);
    SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
    TextOutW(dc, tx + nm.cx + P(10), P(108), L"v" APP_VERSION, lstrlenW(L"v" APP_VERSION));
    SelectObject(dc, g_font); SetTextColor(dc, C_TEXT2);
    const wchar_t* tag = L"Make any mouse feel premium on Windows.";
    TextOutW(dc, tx, P(126), tag, lstrlenW(tag));

    // hairline divider spanning the content column
    HPEN line = CreatePen(PS_SOLID, 1, C_LINE); HGDIOBJ op = SelectObject(dc, line);
    MoveToEx(dc, cardL, P(172), nullptr); LineTo(dc, cardR, P(172)); SelectObject(dc, op); DeleteObject(line);

    // "Made with ♥ by Nischal Dahal" — the heart in red.
    SelectObject(dc, g_font);
    const wchar_t* a = L"Made with "; const wchar_t* b = L"♥"; const wchar_t* c = L" by Nischal Dahal";
    SIZE s1, s2; GetTextExtentPoint32W(dc, a, lstrlenW(a), &s1); GetTextExtentPoint32W(dc, b, 1, &s2);
    int ly = P(192);
    SetTextColor(dc, C_TEXT);   TextOutW(dc, cardL, ly, a, lstrlenW(a));
    SetTextColor(dc, C_DANGER); TextOutW(dc, cardL + s1.cx, ly, b, 1);
    SetTextColor(dc, C_TEXT);   TextOutW(dc, cardL + s1.cx + s2.cx, ly, c, lstrlenW(c));

    SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
    std::wstring em = std::wstring(L"Contact  ") + CONTACT_EMAIL;
    TextOutW(dc, cardL, P(218), em.c_str(), (int)em.size());
    // Donate is a flat child button at y=P(250).

    // ---- support & links (flat list) ----
    SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
    TextOutW(dc, cardL, P(322), L"Support & links", 15);
    // Website / GitHub / Email are flat child rows; each draws its own top hairline.
}
static void PaintWindow(HWND hwnd, HDC hdc) {
    RECT cr; GetClientRect(hwnd, &cr);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, cr.right, cr.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);

    FillRect(dc, &cr, g_brBg);
    RECT sb = { 0, 0, P(SB_W), cr.bottom }; FillRect(dc, &sb, g_brSide);

    // wordmark: app badge + "smooly", with a hairline divider under it
    { RECT bd = { P(18), P(16), P(18) + P(30), P(16) + P(30) }; fillRound(dc, bd, P(9), C_CARD2); strokeRound(dc, bd, P(9), C_LINE, 1.0f);
      drawSvg(dc, bd.left + P(7), bd.top + P(7), P(16), C_TEXT, kMouseIcon, 1.9, false); }
    SelectObject(dc, g_fontTitle); SetTextColor(dc, C_TEXT);
    TextOutW(dc, P(56), P(20), L"smooly", 6);
    { HPEN ln = CreatePen(PS_SOLID, 1, C_LINE); HGDIOBJ o = SelectObject(dc, ln);
      MoveToEx(dc, P(18), P(54), nullptr); LineTo(dc, P(SB_W - 14), P(54)); SelectObject(dc, o); DeleteObject(ln); }

    for (int i = 0; i < kNumPages; i++) {
        RECT ir = sidebarItem(i);
        bool sel = (i == g_page);
        if (sel)                    fillRound(dc, ir, P(9), C_SELBG);
        else if (i == g_hoverItem)  fillRound(dc, ir, P(9), C_HOVER);
        int iy = ir.top + (ir.bottom - ir.top - P(20)) / 2;
        drawSvg(dc, ir.left + P(18), iy, P(20), sel ? C_TEXT : C_TEXT2, kIcons[i], 1.7, true);
        RECT tr = { ir.left + P(48), ir.top, ir.right, ir.bottom };
        SelectObject(dc, g_font); SetTextColor(dc, sel ? C_TEXT : C_TEXT2);
        DrawTextW(dc, kPageNames[i], -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    // sidebar footer: version tag
    SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
    TextOutW(dc, P(20), cr.bottom - P(34), L"v" APP_VERSION, lstrlenW(L"v" APP_VERSION));

    SelectObject(dc, g_fontTitle); SetTextColor(dc, C_TEXT);
    TextOutW(dc, P(SB_W + 28), P(20), kPageNames[g_page], lstrlenW(kPageNames[g_page]));
    SelectObject(dc, g_font); SetTextColor(dc, C_TEXT2);
    TextOutW(dc, P(SB_W + 28), P(47), kPageSubs[g_page], lstrlenW(kPageSubs[g_page]));

    int cardL = P(SB_W + 28), cardR = P(WIN_W - 28);
    if (g_page == PAGE_ABOUT) {
        drawAbout(dc, cardL, cardR);
        SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
        RECT af = { cardL, cr.bottom - P(28), cardR, cr.bottom - P(8) };
        DrawTextW(dc, L"Closing this window keeps smooly running in the tray.", -1, &af, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        BitBlt(hdc, 0, 0, cr.right, cr.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
        return;
    }
    auto isRow = [](const UiRow& r) { return r.kind != 4 && r.kind != 6; };   // capture/selector are standalone
    auto drawCard = [&](int card, int top, int bot) {
        if (const wchar_t* hdr = cardHeader(g_page, card)) {
            SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
            TextOutW(dc, cardL + P(4), top - P(20), hdr, lstrlenW(hdr));
        }
        RECT c = { cardL, top, cardR, bot }; fillRound(dc, c, P(14), C_CARD); strokeRound(dc, c, P(14), C_LINE, 1.0f);
    };
    // Everything below is laid out in absolute page coordinates, so one viewport shift
    // scrolls the whole content band. Clip it to that band first, or rows scrolled off
    // the top would paint over the page title (and off the bottom over the footer).
    HRGN clip = nullptr;
    if (g_scrollY) {
        // Band top sits below the page subtitle (drawn at P(47), ~P(65) tall) and above
        // the first card's section header (P(CONTENT_TOP) + P(22) + P(8) - P(8) - P(20)).
        clip = CreateRectRgn(P(SB_W), P(CONTENT_TOP) - P(6), cr.right, cr.bottom - P(30));
        SelectClipRgn(dc, clip);
    }
    POINT vpOrg = { 0, 0 };
    if (g_scrollY) SetViewportOrgEx(dc, 0, -g_scrollY, &vpOrg);

    int curCard = -999, top = 0, bot = 0;
    for (auto& r : g_rows) if (r.page == g_page && isRow(r)) {
        if (r.card != curCard) { if (curCard != -999) drawCard(curCard, top, bot); curCard = r.card; top = r.top - P(8); }
        bot = r.top + r.h + P(8);
    }
    if (curCard != -999) drawCard(curCard, top, bot);

    curCard = -999;
    HPEN line = CreatePen(PS_SOLID, 1, C_LINE);
    for (auto& r : g_rows) if (r.page == g_page && isRow(r)) {
        int ly = r.top;
        if (r.card == curCard) {
            HGDIOBJ op = SelectObject(dc, line);
            MoveToEx(dc, cardL + P(20), ly, nullptr); LineTo(dc, cardR - P(16), ly);
            SelectObject(dc, op);
        }
        curCard = r.card;
        int ctlW = r.kind == 0 ? P(46) : r.kind == 1 ? P(194) : r.kind == 5 ? P(120) : P(250);
        int lx = cardL + P(20), lrR = cardR - ctlW - P(32);
        if (!r.desc.empty()) {
            RECT l1 = { lx, ly + P(10), lrR, ly + P(30) };
            SelectObject(dc, g_font); SetTextColor(dc, C_TEXT);
            DrawTextW(dc, r.label.c_str(), -1, &l1, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            RECT l2 = { lx, ly + P(30), lrR, ly + P(48) };
            SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
            DrawTextW(dc, r.desc.c_str(), -1, &l2, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        } else {
            RECT lr = { lx, ly, lrR, ly + r.h };
            SelectObject(dc, g_font); SetTextColor(dc, C_TEXT);
            DrawTextW(dc, r.label.c_str(), -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
    }
    DeleteObject(line);

    if (g_scrollY) SetViewportOrgEx(dc, vpOrg.x, vpOrg.y, nullptr);   // back to window coords
    if (clip) { SelectClipRgn(dc, nullptr); DeleteObject(clip); }

    SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
    RECT fr = { cardL, cr.bottom - P(28), cardR, cr.bottom - P(8) };
    DrawTextW(dc, L"Closing this window keeps smooly running in the tray.", -1, &fr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    BitBlt(hdc, 0, 0, cr.right, cr.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
}

// ---------------------------------------------------------------- app-level helpers
static void UpdateTrayTip() {
    lstrcpynW(g_nid.szTip, g_cfg.enabled ? L"smooly" : L"smooly (paused)", (int)(sizeof(g_nid.szTip) / sizeof(wchar_t)));
    g_nid.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
}

// Master switch: the tray's Enabled, the General page toggle and Ctrl+Alt+Shift+S.
static void SetMaster(HWND hwnd, bool on) {
    { std::lock_guard<std::mutex> lock(g_mutex); g_cfg.enabled = on ? 1 : 0; }
    if (!on) {                                   // let go of anything mid-flight
        PostThreadMessageW(g_hookTid, WM_HOOK_RESET, 0, 0);
        std::lock_guard<std::mutex> lock(g_mutex);
        g_axV.rem = g_axV.vel = g_axV.cruise = 0.0;
        g_axH.rem = g_axH.vel = g_axH.cruise = 0.0;
    }
    if (HWND tw = GetDlgItem(hwnd, ID_MASTER)) { InvalidateRect(tw, nullptr, FALSE); UpdateWindow(tw); }
    UpdateTrayTip();
    SaveConfig();
}

// Re-establish everything Windows may have reset behind our back.
static void Recover(bool session) {
    PostThreadMessageW(g_hookTid, WM_HOOK_RESET, 0, 0);
    PostThreadMessageW(g_hookTid, WM_HOOK_REHOOK, 0, 0);
    if ((!g_cfg.theme.empty() && g_cfg.theme != L"Windows Default") || g_cfg.size != 1)
        ApplyCursorTheme(g_cfg.theme);
    if (session) {
        if (g_cfg.pointerSpeed > 0) ApplyPointerSpeed(g_cfg.pointerSpeed);
        if (g_cfg.noAccel)          ApplyNoAccel(true);
    }
    Shell_NotifyIconW(NIM_ADD, &g_nid);          // explorer may have restarted while we slept
    UpdateTrayTip();
}

static void AddExclusion(HWND hwnd, const std::wstring& nm) {
    if (nm.empty()) return;
    for (auto& e : g_cfg.exclude) if (_wcsicmp(e.c_str(), nm.c_str()) == 0) return;
    if ((int)g_cfg.exclude.size() >= kMaxExclusions) return;
    { std::lock_guard<std::mutex> lock(g_mutex); g_cfg.exclude.push_back(nm); g_cfg.exclMode.push_back(0); }  // hook reads this
    g_exclGen.fetch_add(1); RefreshExcluded(); RebuildExclusions(hwnd); SaveConfig();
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

// Backup / restore. The backup IS config.ini, so it stays readable and diffable.
static void ExportSettings(HWND hwnd) {
    wchar_t file[MAX_PATH] = L"smooly-settings.ini";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn); ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"smooly settings (*.ini)\0*.ini\0All files\0*.*\0";
    ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH; ofn.lpstrDefExt = L"ini";
    ofn.lpstrTitle = L"Back up smooly settings";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return;
    SaveConfig();
    if (!CopyFileW(cfgPath().c_str(), file, FALSE))
        MessageBoxW(hwnd, L"Couldn't write the backup file.", L"smooly", MB_ICONWARNING);
}
static void ImportSettings(HWND hwnd) {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn); ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"smooly settings (*.ini)\0*.ini\0All files\0*.*\0";
    ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Restore smooly settings";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    // Refuse anything that isn't a smooly config: copying a random .ini over ours would
    // silently reset every setting to its default.
    wchar_t sec[256] = {}; GetPrivateProfileSectionNamesW(sec, 256, file);
    bool ours = false;
    for (wchar_t* p = sec; *p; p += lstrlenW(p) + 1)
        if (!lstrcmpiW(p, L"scroll") || !lstrcmpiW(p, L"buttons")) { ours = true; break; }
    if (!ours) { MessageBoxW(hwnd, L"That file isn't a smooly settings backup.", L"smooly", MB_ICONWARNING); return; }
    std::wstring dst = cfgPath();
    CopyFileW(dst.c_str(), (dst + L".bak").c_str(), FALSE);   // one undo step
    if (!CopyFileW(file, dst.c_str(), FALSE)) { MessageBoxW(hwnd, L"Couldn't read the backup file.", L"smooly", MB_ICONWARNING); return; }
    { std::lock_guard<std::mutex> lock(g_mutex); LoadConfig(); }
    RestoreCursors();
    if ((!g_cfg.theme.empty() && g_cfg.theme != L"Windows Default") || g_cfg.size != 1) ApplyCursorTheme(g_cfg.theme);
    ApplyPointerSpeed(g_cfg.pointerSpeed > 0 ? g_cfg.pointerSpeed : g_sysSpeed);
    ApplyNoAccel(g_cfg.noAccel != 0);
    RefreshExcluded();
    // Rebuild every control: the button list, exclusions and every value changed.
    for (auto& r : g_rows) DestroyWindow(r.ctrl);
    g_rows.clear(); g_selBtn = 0;
    int page = g_page;
    BuildControls(hwnd);
    ShowPage(page);
    UpdateTrayTip();
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // A second copy was launched (double-click, or a leftover autostart entry). It
    // exits immediately after broadcasting this; we surface instead of duplicating.
    if (g_msgTaskbar && msg == g_msgTaskbar) {        // Explorer came back: put the tray icon back
        Shell_NotifyIconW(NIM_ADD, &g_nid); UpdateTrayTip();
        return 0;
    }
    if (g_msgShowUI && msg == g_msgShowUI) {
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE); else ShowWindow(hwnd, SW_SHOW);
        SetForegroundWindow(hwnd);
        return 0;
    }
    switch (msg) {
    case WM_CREATE:
        BuildControls(hwnd);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps; HDC hdc = BeginPaint(hwnd, &ps);
        PaintWindow(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* di = (const DRAWITEMSTRUCT*)lParam;
        for (auto& r : g_rows) if (r.ctrl == di->hwndItem) {
            if (r.kind == 0) drawToggle(di); else if (r.kind == 1) drawDropdown(di); else if (r.kind == 5) drawRemove(di); else if (r.kind == 6) drawSelPill(di); else if (r.kind == 7) drawLinkBtn(di); else if (r.kind == 8) drawActionBtn(di);
            return TRUE;
        }
        return TRUE;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
        for (int i = 0; i < kNumPages; i++) {
            RECT ir = sidebarItem(i);
            if (PtInRect(&ir, pt)) { if (i != g_page) ShowPage(i); break; }
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        int mx = (short)LOWORD(lParam), my = (short)HIWORD(lParam);
        int hov = -1;
        if (mx < P(SB_W)) { POINT pt = { mx, my }; for (int i = 0; i < kNumPages; i++) { RECT ir = sidebarItem(i); if (PtInRect(&ir, pt)) { hov = i; break; } } }
        if (hov != g_hoverItem) {
            g_hoverItem = hov;
            RECT s = { 0, 0, P(SB_W), 10000 }; InvalidateRect(hwnd, &s, TRUE);
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 }; TrackMouseEvent(&tme);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_hoverItem != -1) { g_hoverItem = -1; RECT s = { 0, 0, P(SB_W), 10000 }; InvalidateRect(hwnd, &s, TRUE); }
        return 0;

    case WM_MOUSEWHEEL:   // only does anything when the page couldn't fit the monitor
        scrollContent(hwnd, -((short)HIWORD(wParam) / WHEEL_DELTA) * P(ROW_H));
        return 0;

    case WM_HSCROLL:
        if ((HWND)lParam == GetDlgItem(hwnd, ID_PSPEED)) {
            int pos = HIWORD(wParam);
            { std::lock_guard<std::mutex> lock(g_mutex); g_cfg.pointerSpeed = pos; }
            ApplyPointerSpeed(pos);                     // live preview while dragging
            if (LOWORD(wParam) == SB_THUMBPOSITION) SaveConfig();   // persist once, on release
        }
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wParam), code = HIWORD(wParam);
        if (id == IDM_OPEN)   { ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd); return 0; }
        if (id == IDM_QUIT)   { DestroyWindow(hwnd); return 0; }
        if (id == IDM_IGNORE) { AddExclusion(hwnd, g_lastAppExe); return 0; }
        if (id == IDM_TOGGLE) { SetMaster(hwnd, !g_cfg.enabled); return 0; }
        if (code != BN_CLICKED) return 0;
        if (id == ID_DONATE)  { ShellExecuteW(hwnd, L"open", URL_DONATE,  nullptr, nullptr, SW_SHOWNORMAL); return 0; }
        if (id == ID_WEBSITE) { ShellExecuteW(hwnd, L"open", URL_WEBSITE, nullptr, nullptr, SW_SHOWNORMAL); return 0; }
        if (id == ID_GITHUB)  { ShellExecuteW(hwnd, L"open", URL_GITHUB,  nullptr, nullptr, SW_SHOWNORMAL); return 0; }
        if (id == ID_EMAIL)   { ShellExecuteW(hwnd, L"open", (std::wstring(L"mailto:") + CONTACT_EMAIL).c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0; }
        if (id == ID_UPDATE)  { RunUpdateCheck(hwnd, false); return 0; }
        if (id == ID_EXCL_ADD) {                                 // pick a program to ignore
            wchar_t file[MAX_PATH] = L"";
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner   = hwnd;
            ofn.lpstrFilter = L"Programs\0*.exe\0All files\0*.*\0";
            ofn.lpstrFile   = file;
            ofn.nMaxFile    = MAX_PATH;
            ofn.lpstrTitle  = L"Pick a program for smooly to ignore";
            ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameW(&ofn) && file[0]) {
                std::wstring nm = file;                          // match on the bare exe name
                size_t s = nm.find_last_of(L"\\/");
                if (s != std::wstring::npos) nm = nm.substr(s + 1);
                AddExclusion(hwnd, nm);
            }
            return 0;
        }
        if (id == ID_EXCL_RUN) {                                 // pick from the apps open right now
            std::vector<std::wstring> apps = RunningApps();
            if (apps.empty()) return 0;
            g_popItems = apps;
            RECT rc; GetWindowRect(GetDlgItem(hwnd, id), &rc);
            int i = RunPopup(rc, -1);
            if (i >= 0 && i < (int)apps.size()) AddExclusion(hwnd, apps[i]);
            return 0;
        }
        if (id == ID_EXPORT) { ExportSettings(hwnd); return 0; }
        if (id == ID_IMPORT) { ImportSettings(hwnd); return 0; }
        if (id >= ID_SEL_BASE && id < ID_SEL_BASE + 100) {       // pick which button to show
            int mi = id - ID_SEL_BASE;
            if (mi >= 0 && mi < (int)g_maps.size() && mi != g_selBtn) { g_selBtn = mi; RebuildButtons(hwnd); }
            return 0;
        }
        if (id >= ID_DYN_REMOVE && id < ID_DYN_REMOVE + 100) {   // remove a registered button
            int mi = id - ID_DYN_REMOVE;
            if (mi >= 0 && mi < (int)g_maps.size()) {
                { std::lock_guard<std::mutex> lock(g_mutex); g_maps.erase(g_maps.begin() + mi); }   // hook thread reads g_maps
                if (g_selBtn >= (int)g_maps.size()) g_selBtn = (int)g_maps.size() - 1;
                RebuildButtons(hwnd); SaveConfig();
            }
            return 0;
        }
        if (int* v = toggleCfg(id)) {
            { std::lock_guard<std::mutex> lock(g_mutex); *v = !*v; }
            HWND tw = GetDlgItem(hwnd, id);
            InvalidateRect(tw, nullptr, FALSE); UpdateWindow(tw);   // repaint the new state NOW, before any disk/registry I/O
            if (id == ID_NOACCEL) ApplyNoAccel(*v);
            if (id == ID_STARTUP) SetStartup(*v);
            if (id == ID_MASTER)  { SetMaster(hwnd, *v != 0); return 0; }
            SaveConfig();
            return 0;
        }
        DdInfo dd; if (ddInfo(id, dd)) doDropdown(hwnd, id);
        return 0;
    }

    case WM_APP + 2: {   // capture box registered a button
        int btn = (int)wParam;
        if (btn >= 3 && btn <= 5) {   // middle / back / forward only — never the primary/secondary click
            bool ex = false; for (auto& m : g_maps) if (m.button == btn) { ex = true; break; }
            if (!ex) {
                { std::lock_guard<std::mutex> lock(g_mutex); g_maps.push_back(BtnMap{ btn }); }     // hook thread reads g_maps
                g_selBtn = (int)g_maps.size() - 1; RebuildButtons(hwnd); SaveConfig();
            }
        }
        return 0;
    }

    case WM_TRAY:
        if (LOWORD(lParam) == WM_LBUTTONUP || LOWORD(lParam) == WM_LBUTTONDBLCLK) {
            ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd);
        } else if (LOWORD(lParam) == WM_RBUTTONUP) {
            ShowTrayMenu(hwnd);
        }
        return 0;

    case WM_HOTKEY:
        if (wParam == HOTKEY_PAUSE) { SetMaster(hwnd, !g_cfg.enabled); return 0; }   // Ctrl+Alt+Shift+S
        ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd);   // Ctrl+Alt+S — escape hatch if a remap breaks clicking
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
        Recover(false);
        return 0;

    case WM_INPUT:                 // a touchpad HID report arrived -> mark the touchpad recently active
        g_touchpadUntil.store(nowTicks() + (LONGLONG)kTouchpadWindowMs * g_qpcFreq / 1000);
        return DefWindowProcW(hwnd, msg, wParam, lParam);   // must clean up the raw-input buffer

    case WM_CLOSE:                 // keep running in the tray instead of quitting
        ShowWindow(hwnd, SW_HIDE);
        return 0;

    case WM_CLOSE_APP:             // the updater is about to replace our exe: get out of its way
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// Crash: write %APPDATA%\smooly\crash-<time>.dmp (dbghelp loaded at run time, so no
// link dependency), put back the system cursors and anything we were holding down, so
// a crash never leaves the desktop with a giant cursor or a stuck Ctrl.
static LONG WINAPI CrashHandler(EXCEPTION_POINTERS* ep) {
    if (g_modApplied) SendKey((WORD)g_modApplied, true);
    if (int hb = g_holdHeldBtn.load()) MouseBtnUp(hb);
    if (g_precSaved) SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)g_precSaved, 0);
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    typedef BOOL (WINAPI *DumpFn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                  PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    if (HMODULE dh = LoadLibraryW(L"dbghelp.dll"))
        if (auto dump = (DumpFn)GetProcAddress(dh, "MiniDumpWriteDump")) {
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
    return EXCEPTION_EXECUTE_HANDLER;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR lpCmd, int) {
    // ---- single instance ----------------------------------------------------
    // Two live copies mean two WH_MOUSE_LL hooks: every notch gets smoothed twice,
    // every remapped click fires twice, and there are two tray icons. Claim a
    // session-local mutex; if someone beat us to it, ask them to show their
    // settings window and quietly bow out.
    g_msgShowUI = RegisterWindowMessageW(L"SmoolyShowSettings");
    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");
    SetUnhandledExceptionFilter(CrashHandler);
    HANDLE once = CreateMutexW(nullptr, TRUE, L"Local\\smooly-single-instance");
    if (!once || GetLastError() == ERROR_ALREADY_EXISTS) {
        AllowSetForegroundWindow(ASFW_ANY);              // let the running copy take focus
        if (g_msgShowUI) PostMessageW(HWND_BROADCAST, g_msgShowUI, 0, 0);
        if (once) CloseHandle(once);
        return 0;
    }
    // Launched by the login sequence (see SetStartup) -> stay in the tray.
    const bool atLogin = lpCmd && strstr(lpCmd, "--startup") != nullptr;

    SetProcessDPIAware();
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_qpcFreq = f.QuadPart;
    HDC sdc = GetDC(nullptr); g_dpi = GetDeviceCaps(sdc, LOGPIXELSX); ReleaseDC(nullptr, sdc);
    S = g_dpi / 96.0;

    Gdiplus::GdiplusStartupInput gpsi;
    Gdiplus::GdiplusStartup(&g_gdiplus, &gpsi, nullptr);

    SystemParametersInfoW(SPI_GETMOUSE, 0, g_origMouse, 0);
    if (g_origMouse[2] == 0) { g_origMouse[0] = 6; g_origMouse[1] = 10; g_origMouse[2] = 1; }
    SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &g_sysSpeed, 0);

    LoadConfig();
    if (g_cfg.startup) SetStartup(true);   // keep registry in sync
    RestoreCursors();                      // clear any leftover big cursor from a prior hard-kill
    if ((!g_cfg.theme.empty() && g_cfg.theme != L"Windows Default") || g_cfg.size != 1)
        ApplyCursorTheme(g_cfg.theme);     // re-assert theme + size (also fixes paths if exe moved)
    if (g_cfg.pointerSpeed > 0) ApplyPointerSpeed(g_cfg.pointerSpeed);
    if (g_cfg.noAccel)          ApplyNoAccel(true);

    INITCOMMONCONTROLSEX ic = { sizeof(ic), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&ic);

    std::wstring fdir = exeDir() + L"\\fonts\\";   // load bundled Inter privately (works uninstalled)
    int loaded = AddFontResourceExW((fdir + L"Inter-Regular.ttf").c_str(), FR_PRIVATE, nullptr)
               + AddFontResourceExW((fdir + L"Inter-Medium.ttf").c_str(), FR_PRIVATE, nullptr)
               + AddFontResourceExW((fdir + L"Inter-SemiBold.ttf").c_str(), FR_PRIVATE, nullptr);
    // Inter static TTFs expose each weight as its OWN family; reference them exactly.
    const wchar_t* bodyFace  = loaded > 0 ? L"Inter Medium"   : L"Segoe UI";
    const wchar_t* titleFace = loaded > 0 ? L"Inter SemiBold" : L"Segoe UI Semibold";
    const wchar_t* smallFace = loaded > 0 ? L"Inter"          : L"Segoe UI";
    // NOTE: the whole window paints into an offscreen memory DC and is then BitBlt'd.
    // ClearType (subpixel) renders WRONG on a memory DC — it can't blend against the real
    // background, so text comes out muddy/fringed. Grayscale ANTIALIASED_QUALITY blends
    // correctly against the pixels we already drew, giving clean, crisp text everywhere.
    auto mkFont = [&](int pt, int weight, const wchar_t* f) {
        return CreateFontW(-MulDiv(pt, g_dpi, 72), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, f);
    };
    g_font      = mkFont(10, FW_NORMAL, bodyFace);
    g_fontTitle = mkFont(15, FW_NORMAL, titleFace);
    g_fontSmall = mkFont(9,  FW_NORMAL, smallFace);
    g_fontIcon  = mkFont(13, FW_NORMAL, L"Segoe MDL2 Assets");
    g_brSide = CreateSolidBrush(C_SIDE);
    g_brBg   = CreateSolidBrush(C_BG);
    g_icon = CreateBrandIcon();

    WNDCLASSW sc = {};
    sc.lpfnWndProc   = SliderProc;
    sc.hInstance     = hInst;
    sc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    sc.lpszClassName = L"SmoolySlider";
    RegisterClassW(&sc);

    WNDCLASSW cc = {};
    cc.lpfnWndProc   = CaptureProc;
    cc.hInstance     = hInst;
    cc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    cc.lpszClassName = L"SmoolyCapture";
    RegisterClassW(&cc);

    WNDCLASSW pc = {};
    pc.lpfnWndProc   = PopupProc;
    pc.hInstance     = hInst;
    pc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    pc.lpszClassName = L"SmoolyPopup";
    RegisterClassW(&pc);

    WNDCLASSW ec = {};
    ec.lpfnWndProc   = InputProc;
    ec.hInstance     = hInst;
    ec.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    ec.hbrBackground = g_brBg;
    ec.lpszClassName = L"SmoolyInput";
    RegisterClassW(&ec);

    WNDCLASSW wc = {};
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = g_brBg;
    wc.lpszClassName = L"SmoolyWindow";
    wc.hIcon         = g_icon;
    RegisterClassW(&wc);

    RECT rc = { 0, 0, P(WIN_W), P(WIN_H) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRect(&rc, style, FALSE);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    g_wnd = CreateWindowW(L"SmoolyWindow", L"smooly", style, x, y, w, h,
                          nullptr, nullptr, hInst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_wnd, 20, &dark, sizeof(dark));   // dark title bar (DWMWA_USE_IMMERSIVE_DARK_MODE)
    RegisterHotKey(g_wnd, HOTKEY_SETTINGS, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');   // always-available escape to open settings
    RegisterHotKey(g_wnd, HOTKEY_PAUSE, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'S');   // pause / resume everything
    // Lock / unlock / session switch notifications (see WM_WTSSESSION_CHANGE). Loaded at
    // run time so the build needs no extra import library.
    if (HMODULE wts = LoadLibraryW(L"wtsapi32.dll")) {
        typedef BOOL (WINAPI *RegFn)(HWND, DWORD);
        if (auto reg = (RegFn)GetProcAddress(wts, "WTSRegisterSessionNotification")) reg(g_wnd, 0 /* NOTIFY_FOR_THIS_SESSION */);
    }

    // Raw Input on the precision-touchpad HID collection: any report = the touchpad is in use,
    // so its (already-smooth) scroll is passed through instead of being double-smoothed.
    RAWINPUTDEVICE rid = {};
    rid.usUsagePage = 0x0D;   // Digitizers
    rid.usUsage     = 0x05;   // Touch Pad
    rid.dwFlags     = RIDEV_INPUTSINK;
    rid.hwndTarget  = g_wnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));

    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = g_wnd;
    g_nid.uID              = 1;
    g_nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon            = g_icon;
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    UpdateTrayTip();

    if (!atLogin) { ShowWindow(g_wnd, SW_SHOW); UpdateWindow(g_wnd); }

    // Silent launch check: says nothing unless there's actually a newer release, so a
    // missing connection stays quiet. Delayed so it never competes with startup work.
    if (g_cfg.autoUpdate) {
        HWND w = g_wnd;
        std::thread([w]() { Sleep(8000); RunUpdateCheck(w, true); }).detach();
    }

    // Watch foreground changes so the exclusion check stays off the hook's hot path.
    g_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                               FgProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    RefreshExcluded();

    g_wake      = CreateEventW(nullptr, FALSE, FALSE, nullptr);   // auto-reset anim wake
    g_hookReady = CreateEventW(nullptr, TRUE,  FALSE, nullptr);
    std::thread hookTh(HookThread, hInst);       // input on its own time-critical pump
    WaitForSingleObject(g_hookReady, 3000);
    if (!g_hook) {
        MessageBoxW(g_wnd, L"Failed to install the mouse hook.", L"smooly", MB_ICONERROR);
        hookTh.join();
        return 1;
    }

    std::thread anim(AnimationLoop);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {   // GUI only — input runs on HookThread
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    if (g_fgHook) UnhookWinEvent(g_fgHook);
    g_running.store(false);
    SetEvent(g_wake);                            // unpark the anim thread so it can exit
    PostThreadMessageW(g_hookTid, WM_QUIT, 0, 0);
    anim.join();
    hookTh.join();
    Gdiplus::GdiplusShutdown(g_gdiplus);
    return 0;
}
