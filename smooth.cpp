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
#include "physics.h"
#include "sysctl.h"
#include "shapes.h"
#include <tlhelp32.h>
#include "hidpp.h"
#include "touch.h"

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
static ScrollAxis g_axV, g_axH;   // see physics.h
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
static int      g_precSaved = 0;                    // OS pointer speed saved while a Precision button is held (0 = not engaged)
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
#define WM_HOOK_HIDBTN (WM_APP + 22)                // to the hook thread: Logitech button 8 / 9 (wParam) went down / up (lParam)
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
static std::atomic<bool>     g_findReq{false}; // "Find cursor" action: grow even with shake-to-locate off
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
#define ID_DYN_BASE 10000  // per-button rows: 10000 + mapIndex*DYN_STRIDE + slot (see the SL_* slots)
#define DYN_STRIDE  64
#define ID_DYN_END  (ID_DYN_BASE + kMaxMaps * DYN_STRIDE)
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
#define ID_GLIDE    1053   // Scrolling: glide length slider
#define ID_ACCRAMP  1054   // Scrolling: acceleration build-up slider
#define ID_TURBO    1055   // Modifier Keys: Turbo strength slider
#define ID_PRECISE  1056   // Modifier Keys: Precise strength slider
#define ID_SHAKESENS 1057  // Pointer: shake sensitivity
#define ID_SHAKESIZE 1058  // Pointer: shake size
#define ID_REVCS    1059   // Buttons (all): reverse Click + Scroll
#define ID_AUTOSPD  1060   // Buttons (all): autoscroll speed
#define ID_DESKDIST 1061   // Buttons (all): swipe distance for desktop / navigate drags
#define ID_DEBOUNCE 1062   // Buttons (all): chatter filter
#define ID_ACLICKHZ 1063   // Buttons (all): auto-click speed
#define ID_TRAIL    1064   // Buttons (all): draw the gesture trail
#define ID_HOLDRING 1065   // Buttons (all): ring when Hold fires
#define ID_ALTDRAG  1066   // Modifier Keys: Alt + left drag
#define ID_EXCL_RULE 1067  // General: add a window class / title rule
#define ID_EXCL_DEV  1068  // General: add a mouse (per-device profile)
#define ID_PROFILE   1069  // General: which profile the pages show
#define ID_ONLYLISTED 1070 // General: only act in apps on the list
#define ID_SEARCH    1071  // header: find a setting
#define ID_STOPREV   1072  // Scrolling: a notch against the glide stops it
#define ID_STOPMOVE  1073  // Scrolling: moving the mouse stops the glide
#define ID_CURVE     1074  // Pointer: custom acceleration curve
#define ID_CURVESENS 1075
#define ID_CURVEACC  1076
#define ID_CURVECAP  1077
#define ID_CURVEOFF  1078
#define ID_LOGI      1079  // Buttons (all): talk HID++ to Logitech mice
#define ID_SMARTSHIFT 1080 // Scrolling: Logitech wheel mode
#define IDM_PROF_AUTO 2100 // tray: profiles follow the Apps list
#define IDM_PROF_BASE 2101 // tray: pin profile k (2101 + k)
#define TIMER_PROFILE 7    // retry a profile switch once no button is held
#define TIMER_RING    8    // Hold ring animation
#define TIMER_WATCH   9    // dead-hook check
#define TIMER_COEXIST 10   // look for other mouse software
#define TIMER_FLASH   11   // search result highlight
#define TIMER_LOGI    12   // devices changed: look for Logitech mice again once things settle
// Per-button row slots beyond the T_* action slots (ID_DYN_BASE + mi*DYN_STRIDE + slot).
enum : int { SL_SCROLL = 50, SL_DRAG = 51, SL_HOLDDLY = 52, SL_DBLSPD = 53, SL_REPEAT = 54, SL_RENAME = 55 };
static_assert((int)T_NUM <= (int)SL_SCROLL && SL_RENAME < DYN_STRIDE, "per-button row ids overlap");
#define HOTKEY_SETTINGS 1  // Ctrl+Alt+S
#define HOTKEY_PAUSE    2  // Ctrl+Alt+Shift+S
#define ID_SUB     1100
#define ID_FOOT    1101
#define WM_TRAY   (WM_APP + 1)
#define WM_CLOSE_APP (WM_APP + 3)   // really quit (WM_CLOSE only hides to the tray)
#define WM_APP_NOTIFY   (WM_APP + 4)   // lParam = new std::wstring: show it as a tray notification
#define WM_APP_SPEEDCYC (WM_APP + 5)   // "Cycle pointer speed" fired
#define WM_APP_SEEN     (WM_APP + 6)   // the hook saw a button (live tester on the Buttons page)
#define WM_APP_OVERLAY  (WM_APP + 7)   // overlay: wParam 0 hide · 1 trail · 2 autoscroll anchor · 3 hold ring · 4 refresh
#define WM_APP_HIDCAP   (WM_APP + 8)   // a Logitech button went down (wParam 8 / 9): register it if the capture box is under the pointer
#define WM_APP_WHOLE    (WM_APP + 9)   // lParam = top-level window that moves a full notch per wheel message
#define WM_APP_LOGI     (WM_APP + 10)  // lParam = new std::wstring: a Logitech mouse with a mappable thumb button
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

// ------------------------------------------------------------------ config I/O
static std::wstring cfgDir() {
    wchar_t buf[MAX_PATH]; buf[0] = 0;
    GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    std::wstring dir = std::wstring(buf) + L"\\smooly";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
static std::wstring cfgPath() { return cfgDir() + L"\\config.ini"; }
static bool g_firstRun = false;    // no config.ini existed at launch: show the welcome tip

// ---- profiles --------------------------------------------------------------------
// A profile is a full set of scroll, pointer-speed and button settings. Profile 0 is the
// main one and lives in config.ini; the rest live in profile-<id>.ini next to it. The
// Apps list switches profiles by the app in front (or the mouse in use), the tray can
// pin one. Settings that describe the machine rather than a way of working (themes,
// startup, the Apps list itself) are global and never change with the profile.
struct Profile { int id = 0; std::wstring name; Config cfg; std::vector<BtnMap> maps; };
static std::vector<Profile> g_profiles;   // [0] = main. GUI thread; swapped in under g_mutex
static int g_activeProf = 0;              // index of the profile whose settings are live in g_cfg / g_maps
static int g_nextProfId = 1;
static std::wstring profPath(int id) {
    if (id == 0) return cfgPath();
    wchar_t b[32]; wsprintfW(b, L"\\profile-%d.ini", id);
    return cfgDir() + b;
}
static std::wstring profileName(int id) {
    for (auto& p : g_profiles) if (p.id == id) return p.name;
    return L"Main";
}
static void copyGlobals(Config& dst, const Config& src) {
    dst.enabled = src.enabled; dst.startup = src.startup; dst.autoUpdate = src.autoUpdate;
    dst.theme = src.theme; dst.size = src.size;
    dst.shake = src.shake; dst.shakeSens = src.shakeSens; dst.shakeSize = src.shakeSize;
    dst.gestures = src.gestures; dst.debounce = src.debounce; dst.trail = src.trail; dst.holdPulse = src.holdPulse;
    dst.onlyListed = src.onlyListed; dst.logi = src.logi; dst.smartShift = src.smartShift;
    dst.exclude = src.exclude; dst.exclMode = src.exclMode; dst.exclProf = src.exclProf;
}

static bool IsStartupOn();

// INI keys for the action slots. Click / Double / Triple / Hold keep their pre-1.1 names
// so older configs load unchanged; the slots added later use a<slot>_<map>.
static void slotKeys(int t, int i, wchar_t* ka, wchar_t* kk, wchar_t* kt) {
    static const wchar_t* oa[4] = { L"c", L"d", L"tr", L"h" };
    static const wchar_t* ok[4] = { L"kc", L"kd", L"kt", L"kh" };
    static const wchar_t* ot[4] = { L"tc", L"td", L"tt", L"th" };
    if (t < 4) { wsprintfW(ka, L"%s%d", oa[t], i); wsprintfW(kk, L"%s%d", ok[t], i); wsprintfW(kt, L"%s%d", ot[t], i); }
    else       { wsprintfW(ka, L"a%d_%d", t, i);   wsprintfW(kk, L"k%d_%d", t, i);   wsprintfW(kt, L"t%d_%d", t, i); }
}

// Per-profile settings and buttons from one file. `main` = config.ini (first-run seeding
// and the old-format migrations only apply there).
static void LoadProfile(const std::wstring& p, Config& c, std::vector<BtnMap>& maps, bool main) {
    const wchar_t* f = p.c_str();
    auto I = [&](const wchar_t* sec, const wchar_t* k, int def) { return (int)GetPrivateProfileIntW(sec, k, def, f); };
    // Up to 0.3.0 "enabled" was the Scrolling page's smooth-scroll switch. It is the master
    // switch now, so an old config carries its value over to scrollOn instead.
    bool hasScrollOn = I(L"scroll", L"scrollOn", -1) != -1;
    c.scrollOn   = hasScrollOn ? I(L"scroll", L"scrollOn", 1) : I(L"scroll", L"enabled", 1);
    c.smoothness = I(L"scroll", L"smoothness", 3);
    c.speed      = I(L"scroll", L"speed",      1);
    c.accel      = I(L"scroll", L"accel",      2);
    c.reverse    = I(L"scroll", L"reverse",    0);
    c.horizontal = I(L"scroll", L"horizontal", 1);
    c.shiftHoriz = clampIdx(I(L"scroll", L"shiftHoriz", 1), 3, 1);
    c.hspeed     = clampIdx(I(L"scroll", L"hspeed",     1), 4, 1);
    c.reverseH   = I(L"scroll", L"reverseH",   0);
    // Speed and acceleration became sliders; the old preset index seeds them once.
    c.speedPx    = I(L"scroll", L"speedPx", (int)kStepBySpeed[clampIdx(c.speed, 5, 1)]);
    c.accelAmt   = I(L"scroll", L"accelAmt", (int)(kAccelByLevel[clampIdx(c.accel, 4, 2)] * 10 + 0.5));
    c.accelRamp  = I(L"scroll", L"accelRamp", 5);
    c.glide      = I(L"scroll", L"glide",   100);
    c.turbo      = I(L"scroll", L"turbo",    30);
    c.precise    = I(L"scroll", L"precise",  30);
    auto lim = [](int& v, int lo, int hi) { if (v < lo) v = lo; if (v > hi) v = hi; };
    lim(c.speedPx, 30, 600); lim(c.accelAmt, 0, 40); lim(c.accelRamp, 2, 12);
    lim(c.glide, 40, 250);   lim(c.turbo, 15, 80);   lim(c.precise, 10, 80);
    // "Smooth the tilt wheel" off used to mean native tilt; that is now a tilt mode.
    c.tilt       = clampIdx(I(L"scroll", L"tilt", c.horizontal ? 0 : 1), kNumTiltActions, 0);
    c.ctrlTurbo  = I(L"scroll", L"ctrlTurbo",  0);
    c.modCtrl    = clampIdx(I(L"scroll", L"modCtrl", c.ctrlTurbo ? 1 : 0), kNumModActions, 0);   // old Ctrl-turbo
    c.modAlt     = clampIdx(I(L"scroll", L"modAlt",  0), kNumModActions, 0);
    c.holdDelay  = clampIdx(I(L"buttons2", L"holdDelay", 1), 4, 1);
    c.dblSpeed   = clampIdx(I(L"buttons2", L"dblSpeed",  1), 4, 1);
    c.dragZone   = clampIdx(I(L"buttons2", L"dragZone",  1), 4, 1);
    c.invertDrag = I(L"buttons2", L"invertDrag", 0);
    c.reverseCS  = I(L"buttons2", L"reverseCS",  0);
    c.autoSpeed  = clampIdx(I(L"buttons2", L"autoSpeed", 1), 3, 1);
    c.deskDist   = clampIdx(I(L"buttons2", L"deskDist",  1), 3, 1);
    c.autoClickHz= clampIdx(I(L"buttons2", L"autoClickHz", 1), 4, 1);
    c.altDrag    = clampIdx(I(L"buttons2", L"altDrag", 0), 3, 0);
    c.pointerSpeed = I(L"pointer", L"speed",   0);
    c.noAccel      = I(L"pointer", L"noAccel", 0);
    if (c.pointerSpeed < 0 || c.pointerSpeed > 20) c.pointerSpeed = 0;
    c.stopRev      = I(L"scroll", L"stopRev", 1) ? 1 : 0;
    c.stopMove     = I(L"scroll", L"stopMove", 0) ? 1 : 0;
    c.curve        = I(L"pointer", L"curve", 0) ? 1 : 0;
    c.curveSens    = I(L"pointer", L"curveSens", 10);
    c.curveAccel   = I(L"pointer", L"curveAccel", 8);
    c.curveCap     = I(L"pointer", L"curveCap", 30);
    c.curveOffset  = I(L"pointer", L"curveOffset", 2);
    lim(c.curveSens, 2, 30); lim(c.curveAccel, 0, 50); lim(c.curveCap, 10, 60); lim(c.curveOffset, 0, 10);

    maps.clear();
    int n = I(L"buttons", L"count", -1);
    if (n < 0 && main) {                      // first run: seed MMF-style defaults so it works out of the box
        maps.push_back(BtnMap{ 4 });          // Back: native click
        BtnMap b5{ 5 }; b5.scroll = 2; b5.drag = 1;   // Forward: hold+scroll = Zoom, hold+drag = Scroll (pan)
        maps.push_back(b5);
        return;
    }
    if (n > kMaxMaps) n = kMaxMaps;
    for (int i = 0; i < n; i++) {
        wchar_t k[24], kk[24], kt[24], tb[512]; BtnMap m;
        wsprintfW(k, L"b%d", i);  m.button = I(L"buttons", k, 4);
        wsprintfW(k, L"m%d", i);  m.mods   = I(L"buttons", k, 0) & 15;
        wsprintfW(k, L"w%d", i);  m.with   = I(L"buttons", k, 0);
        wsprintfW(k, L"n%d", i);  GetPrivateProfileStringW(L"buttons", k, L"", tb, 64, f); m.name = tb;
        wsprintfW(k, L"s%d", i);  m.scroll = clampIdx(I(L"buttons", k, 0), kNumScrollActions, 0);
        wsprintfW(k, L"g%d", i);  m.drag   = clampIdx(I(L"buttons", k, 0), kNumDragActions, 0);
        wsprintfW(k, L"hd%d", i); m.holdDly = clampIdx(I(L"buttons", k, 0), 5, 0);
        wsprintfW(k, L"ds%d", i); m.dblSpd  = clampIdx(I(L"buttons", k, 0), 5, 0);
        wsprintfW(k, L"rp%d", i); m.rep     = I(L"buttons", k, 0) ? 1 : 0;
        for (int t = 0; t < T_NUM; t++) {
            wchar_t ka[24]; slotKeys(t, i, ka, kk, kt);
            m.act[t] = clampIdx(I(L"buttons", ka, 0), kNumButtonActions, 0);
            m.key[t] = I(L"buttons", kk, 0);
            GetPrivateProfileStringW(L"buttons", kt, L"", tb, 512, f); m.txt[t] = tb;
        }
        // Gesture directions used their own short action list before they moved onto
        // the full one. Translate them the first time this config is read.
        wchar_t ka[24]; slotKeys(T_GU, i, ka, kk, kt);
        if (I(L"buttons", ka, -1) == -1) {
            static const wchar_t* old[4] = { L"gu", L"gd", L"gl", L"gr" };
            for (int d = 0; d < 4; d++) {
                wsprintfW(k, L"%s%d", old[d], i);
                int g = I(L"buttons", k, 0);
                if (g > 0 && g < (int)(sizeof(kGestureToAction) / sizeof(kGestureToAction[0]))) m.act[T_GU + d] = kGestureToAction[g];
            }
        }
        if (m.button < 1 || m.button > 9) continue;            // 6 / 7 tilt left / right, 8 / 9 Logitech
        if (m.with == m.button || m.with < 0 || m.with > 5) m.with = 0;
        if (m.button == 1 && !m.mods && !m.with) continue;   // a plain left click always stays native
        maps.push_back(m);
    }
}

static void LoadConfig() {
    std::wstring p = cfgPath();
    // A crash or power cut mid-save can leave config.ini missing; SaveConfig keeps the
    // previous good copy next to it, so fall back to that before seeding defaults.
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES)
        CopyFileW((p + L".bak").c_str(), p.c_str(), TRUE);
    g_firstRun = GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES;
    const wchar_t* f = p.c_str();
    auto I = [&](const wchar_t* sec, const wchar_t* k, int def) { return (int)GetPrivateProfileIntW(sec, k, def, f); };

    Config c;
    LoadProfile(p, c, g_maps, true);
    bool hasScrollOn = I(L"scroll", L"scrollOn", -1) != -1;
    c.enabled    = hasScrollOn ? I(L"scroll", L"enabled", 1) : 1;
    c.gestures   = I(L"scroll", L"gestures",   0);
    c.shake      = I(L"scroll", L"shake",      1);
    c.shakeSens  = clampIdx(I(L"pointer", L"shakeSens", 1), 3, 1);
    c.shakeSize  = clampIdx(I(L"pointer", L"shakeSize", 1), 3, 1);
    c.debounce   = clampIdx(I(L"buttons2", L"debounce", 0), 3, 0);
    c.trail      = I(L"buttons2", L"trail", 1);
    c.holdPulse  = I(L"buttons2", L"holdPulse", 1);
    c.onlyListed = I(L"exclude", L"onlyListed", 0);
    c.logi       = I(L"logitech", L"hidpp", 1) ? 1 : 0;
    c.smartShift = clampIdx(I(L"logitech", L"smartShift", 0), 6, 0);
    c.startup    = IsStartupOn() ? 1 : 0;   // the registry, not the ini, is the truth here
    c.autoUpdate = I(L"scroll", L"autoUpdate", 1);
    wchar_t tb[128];
    GetPrivateProfileStringW(L"cursor", L"theme", L"", tb, 128, f);
    c.theme = tb;
    c.size  = I(L"cursor", L"size", 1);
    int ex = I(L"exclude", L"count", 0);
    if (ex > kMaxExclusions) ex = kMaxExclusions;
    for (int i = 0; i < ex; i++) {
        wchar_t k[16], v[MAX_PATH]; wsprintfW(k, L"e%d", i);
        GetPrivateProfileStringW(L"exclude", k, L"", v, MAX_PATH, f);
        wsprintfW(k, L"m%d", i);
        int md = clampIdx(I(L"exclude", k, 0), kExclWholeNotch + 1, 0);
        wsprintfW(k, L"p%d", i);
        int pr = I(L"exclude", k, 0);
        if (v[0]) { c.exclude.push_back(v); c.exclMode.push_back(md); c.exclProf.push_back(pr); }
    }
    g_cfg = c;

    g_profiles.clear();
    Profile main; main.id = 0; main.name = L"Main"; main.cfg = g_cfg; main.maps = g_maps;
    g_profiles.push_back(main);
    g_nextProfId = I(L"profiles", L"nextId", 1);
    int np = I(L"profiles", L"count", 0);
    if (np > kMaxProfiles - 1) np = kMaxProfiles - 1;
    for (int i = 0; i < np; i++) {
        wchar_t k[16], v[64]; Profile pr;
        wsprintfW(k, L"id%d", i);   pr.id = I(L"profiles", k, 0);
        wsprintfW(k, L"name%d", i); GetPrivateProfileStringW(L"profiles", k, L"", v, 64, f); pr.name = v;
        if (pr.id <= 0 || pr.name.empty()) continue;
        LoadProfile(profPath(pr.id), pr.cfg, pr.maps, false);
        copyGlobals(pr.cfg, g_cfg);
        if (pr.id >= g_nextProfId) g_nextProfId = pr.id + 1;
        g_profiles.push_back(pr);
    }
    g_activeProf = 0;
    g_exclGen.fetch_add(1);
}

static void SaveProfile(const std::wstring& p, const Config& c, const std::vector<BtnMap>& maps) {
    const wchar_t* f = p.c_str();
    auto Wc = [&](const wchar_t* sec, const wchar_t* k, int v) {
        wchar_t b[16]; wsprintfW(b, L"%d", v); WritePrivateProfileStringW(sec, k, b, f);
    };
    auto W = [&](const wchar_t* k, int v) { Wc(L"scroll", k, v); };
    W(L"scrollOn", c.scrollOn);     W(L"smoothness", c.smoothness);
    W(L"reverseH", c.reverseH);     W(L"tilt", c.tilt);
    W(L"speedPx", c.speedPx);       W(L"accelAmt", c.accelAmt);   W(L"accelRamp", c.accelRamp);
    W(L"glide", c.glide);           W(L"turbo", c.turbo);         W(L"precise", c.precise);
    W(L"speed",   c.speed);         W(L"accel",      c.accel);
    W(L"reverse", c.reverse);       W(L"horizontal", c.horizontal);
    W(L"shiftHoriz", c.shiftHoriz); W(L"hspeed", c.hspeed);
    W(L"ctrlTurbo", c.ctrlTurbo);
    W(L"modCtrl", c.modCtrl);       W(L"modAlt", c.modAlt);
    Wc(L"pointer", L"speed",   c.pointerSpeed);
    Wc(L"pointer", L"noAccel", c.noAccel);
    W(L"stopRev", c.stopRev);       W(L"stopMove", c.stopMove);
    Wc(L"pointer", L"curve", c.curve);           Wc(L"pointer", L"curveSens", c.curveSens);
    Wc(L"pointer", L"curveAccel", c.curveAccel); Wc(L"pointer", L"curveCap", c.curveCap);
    Wc(L"pointer", L"curveOffset", c.curveOffset);
    Wc(L"buttons2", L"holdDelay",  c.holdDelay);
    Wc(L"buttons2", L"dblSpeed",   c.dblSpeed);
    Wc(L"buttons2", L"dragZone",   c.dragZone);
    Wc(L"buttons2", L"invertDrag", c.invertDrag);
    Wc(L"buttons2", L"reverseCS",  c.reverseCS);
    Wc(L"buttons2", L"autoSpeed",  c.autoSpeed);
    Wc(L"buttons2", L"deskDist",   c.deskDist);
    Wc(L"buttons2", L"autoClickHz", c.autoClickHz);
    Wc(L"buttons2", L"altDrag",    c.altDrag);
    WritePrivateProfileStringW(L"buttons", nullptr, nullptr, f);   // clear stale entries
    Wc(L"buttons", L"count", (int)maps.size());
    for (size_t i = 0; i < maps.size(); i++) {
        wchar_t k[24], kk[24], kt[24]; const BtnMap& m = maps[i]; int n = (int)i;
        wsprintfW(k, L"b%d", n);  Wc(L"buttons", k, m.button);
        if (m.mods) { wsprintfW(k, L"m%d", n); Wc(L"buttons", k, m.mods); }
        if (m.with) { wsprintfW(k, L"w%d", n); Wc(L"buttons", k, m.with); }
        if (!m.name.empty()) { wsprintfW(k, L"n%d", n); WritePrivateProfileStringW(L"buttons", k, m.name.c_str(), f); }
        wsprintfW(k, L"s%d", n);  Wc(L"buttons", k, m.scroll);
        wsprintfW(k, L"g%d", n);  Wc(L"buttons", k, m.drag);
        if (m.holdDly) { wsprintfW(k, L"hd%d", n); Wc(L"buttons", k, m.holdDly); }
        if (m.dblSpd)  { wsprintfW(k, L"ds%d", n); Wc(L"buttons", k, m.dblSpd); }
        if (m.rep)     { wsprintfW(k, L"rp%d", n); Wc(L"buttons", k, m.rep); }
        for (int t = 0; t < T_NUM; t++) {
            slotKeys(t, n, k, kk, kt);
            if (t < 4 || m.act[t] || t == T_GU) Wc(L"buttons", k, m.act[t]);   // T_GU always: marks the new format
            if (m.key[t]) Wc(L"buttons", kk, m.key[t]);
            if (!m.txt[t].empty()) WritePrivateProfileStringW(L"buttons", kt, m.txt[t].c_str(), f);
        }
    }
}

static void SaveConfig() {
    std::wstring p = cfgPath();
    // Keep the last good copy: WritePrivateProfileString rewrites the file key by key,
    // so an interrupted save is the one way settings get lost.
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES)
        CopyFileW(p.c_str(), (p + L".bak").c_str(), FALSE);
    const wchar_t* f = p.c_str();
    auto Wc = [&](const wchar_t* sec, const wchar_t* k, int v) {
        wchar_t b[16]; wsprintfW(b, L"%d", v); WritePrivateProfileStringW(sec, k, b, f);
    };
    // The live settings belong to the active profile; the global part always goes to config.ini.
    if (g_activeProf >= 0 && g_activeProf < (int)g_profiles.size()) {
        Profile& pr = g_profiles[g_activeProf];
        pr.cfg = g_cfg; pr.maps = g_maps;
        SaveProfile(profPath(pr.id), g_cfg, g_maps);
    } else SaveProfile(p, g_cfg, g_maps);
    for (auto& pr : g_profiles) copyGlobals(pr.cfg, g_cfg);
    logi::Apply();                               // the wheel-mode button's mapping or SmartShift may have changed
    Wc(L"scroll", L"enabled", g_cfg.enabled);
    Wc(L"scroll", L"gestures", g_cfg.gestures);
    Wc(L"scroll", L"shake",   g_cfg.shake);
    Wc(L"scroll", L"startup", g_cfg.startup);
    Wc(L"scroll", L"autoUpdate", g_cfg.autoUpdate);
    WritePrivateProfileStringW(L"cursor", L"theme", g_cfg.theme.c_str(), f);
    Wc(L"cursor",  L"size",    g_cfg.size);
    Wc(L"pointer",  L"shakeSens",  g_cfg.shakeSens);
    Wc(L"pointer",  L"shakeSize",  g_cfg.shakeSize);
    Wc(L"buttons2", L"debounce",   g_cfg.debounce);
    Wc(L"buttons2", L"trail",      g_cfg.trail);
    Wc(L"buttons2", L"holdPulse",  g_cfg.holdPulse);
    Wc(L"logitech", L"hidpp",      g_cfg.logi);
    Wc(L"logitech", L"smartShift", g_cfg.smartShift);
    WritePrivateProfileStringW(L"exclude", nullptr, nullptr, f);   // clear stale entries
    Wc(L"exclude", L"count", (int)g_cfg.exclude.size());
    Wc(L"exclude", L"onlyListed", g_cfg.onlyListed);
    for (size_t i = 0; i < g_cfg.exclude.size(); i++) {
        wchar_t k[16]; wsprintfW(k, L"e%d", (int)i);
        WritePrivateProfileStringW(L"exclude", k, g_cfg.exclude[i].c_str(), f);
        wsprintfW(k, L"m%d", (int)i);
        Wc(L"exclude", k, i < g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0);
        wsprintfW(k, L"p%d", (int)i);
        Wc(L"exclude", k, i < g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0);
    }
    WritePrivateProfileStringW(L"profiles", nullptr, nullptr, f);
    Wc(L"profiles", L"count", (int)g_profiles.size() - 1);
    Wc(L"profiles", L"nextId", g_nextProfId);
    for (size_t i = 1; i < g_profiles.size(); i++) {
        wchar_t k[16]; wsprintfW(k, L"id%d", (int)i - 1); Wc(L"profiles", k, g_profiles[i].id);
        wsprintfW(k, L"name%d", (int)i - 1); WritePrivateProfileStringW(L"profiles", k, g_profiles[i].name.c_str(), f);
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

static bool isDeviceRule(const std::wstring& e) { return !_wcsnicmp(e.c_str(), L"device:", 7); }
// What a rule on the Apps list can match a window by.
struct AppId { std::wstring exe, path, cls, title; };
static AppId appIdOf(HWND w) {
    AppId a;
    if (!w) return a;
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (HANDLE h = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr) {
        wchar_t buf[MAX_PATH]; DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, buf, &n)) {
            a.path.assign(buf, n);
            size_t sl = a.path.find_last_of(L"\\/");
            a.exe = (sl == std::wstring::npos) ? a.path : a.path.substr(sl + 1);
        }
        CloseHandle(h);
    }
    wchar_t cls[128] = {}; GetClassNameW(w, cls, 127); a.cls = cls;
    // Another process's window: GetWindowText reads the stored caption without sending
    // it a message, so a hung app can't stall the hook.
    wchar_t t[256] = {}; GetWindowTextW(w, t, 255); a.title = t;
    return a;
}
// Case-insensitive match with * and ?.
static bool wildMatch(const wchar_t* p, const wchar_t* s) {
    const wchar_t* star = nullptr; const wchar_t* ss = s;
    while (*s) {
        if (*p == L'?' || towlower(*p) == towlower(*s)) { p++; s++; continue; }
        if (*p == L'*') { star = p++; ss = s; continue; }
        if (star) { p = star + 1; s = ++ss; continue; }
        return false;
    }
    while (*p == L'*') p++;
    return !*p;
}
static bool ruleMatches(const std::wstring& e, const AppId& a) {
    if (!_wcsnicmp(e.c_str(), L"class:", 6))  return wildMatch(e.c_str() + 6, a.cls.c_str());
    if (!_wcsnicmp(e.c_str(), L"title:", 6))  return wildMatch(e.c_str() + 6, a.title.c_str());
    if (!_wcsnicmp(e.c_str(), L"device:", 7)) return false;
    if (e.find_first_of(L"\\/") != std::wstring::npos) return !a.path.empty() && wildMatch(e.c_str(), a.path.c_str());
    return !a.exe.empty() && wildMatch(e.c_str(), a.exe.c_str());
}
// First Apps-list rule (not a mouse rule) matching the window, or -1. Caller holds g_mutex
// or is the GUI thread.
static int ruleIndexFor(const AppId& a) {
    for (size_t i = 0; i < g_cfg.exclude.size(); i++) if (ruleMatches(g_cfg.exclude[i], a)) return (int)i;
    return -1;
}

// Which parts of smooly an app opted out of: bit 1 = scrolling, bit 2 = buttons. With
// "Only in listed apps" anything not on the list is left alone entirely.
// Caller must not hold g_mutex.
static int exclFlagsFor(const AppId& a) {
    if (a.exe.empty() && a.cls.empty()) return 0;
    std::lock_guard<std::mutex> lock(g_mutex);
    int i = ruleIndexFor(a);
    if (i < 0) return g_cfg.onlyListed ? 3 : 0;
    int md = i < (int)g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0;
    return md == 0 ? 3 : md == 1 ? 1 : md == 2 ? 2 : md == kExclWholeNotch ? 4 : 0;
}

// The foreground flag only covers "Ignore everything": it keeps pointer-level features
// (shake-to-locate, held-button drags) out of a fullscreen game. Wheel and button
// decisions use the window under the cursor instead (see rootUnder), because that is
// the window Windows actually delivers them to.
static int          g_fgFlags = 0;     // GUI thread: exclusion bits of the app in front (tray tip)
static std::wstring g_fgExe;           // GUI thread: its exe name
static int          g_fgProf  = -1;    // GUI thread: profile index its rule asks for (-1 none)
static void RefreshExcluded() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) { g_appExcluded.store(false); return; }
    AppId a = appIdOf(fg);
    g_fgFlags = exclFlagsFor(a);
    g_fgExe = a.exe;
    g_fgProf = -1;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        int i = ruleIndexFor(a);
        if (i >= 0 && i < (int)g_cfg.exclMode.size() && g_cfg.exclMode[i] == kExclUseProfile) {
            int pid2 = i < (int)g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0;
            for (size_t k = 0; k < g_profiles.size(); k++) if (g_profiles[k].id == pid2) g_fgProf = (int)k;
        }
    }
    g_appExcluded.store(g_fgFlags == 3);
}

// Last app the user worked in (not the shell, not smooly): what the tray offers to ignore.
// Clicking the tray icon makes the taskbar the foreground, so it has to be remembered.
static std::wstring g_lastAppExe;   // GUI thread only (FgProc runs on it)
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
    if (!g_fgExe.empty()) { g_lastAppExe = g_fgExe; SuggestConflict(g_fgExe, cls); }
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
    if ((dx < 0 ? -dx : dx) < kShakeSensPx[clampIdx(g_cfg.shakeSens, 3, 1)]) return;

    int sign = dx > 0 ? 1 : -1;
    if (sSign != 0 && sign != sSign) {                 // a direction reversal
        LONGLONG now = nowTicks();
        sRev[sRevN++ & 7] = now;
        int cnt = 0;
        for (LONGLONG t : sRev)
            if (t != 0 && ticksToMs(now - t) <= kShakeWindowMs) cnt++;
        if (cnt >= kShakeSensRev[clampIdx(g_cfg.shakeSens, 3, 1)]) {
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
static BtnMap* mapAt(int idx) { return (idx >= 0 && idx < (int)g_maps.size()) ? &g_maps[idx] : nullptr; }
// The map a press belongs to: the most specific one whose modifiers and chord partner
// match what is held right now (Ctrl + Back beats Back). -1 = none, stay native.
static int pickMap(int btn, int mods, int with) {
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
            if (!ri.prot) ri.excl = exclFlagsFor(appIdOf(root));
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

// Nothing below may call SendInput from inside MouseProc: an injected event has to pass
// through this same hook, which is still busy with the current one, so Windows waits out
// LowLevelHooksTimeout (a 300 ms freeze per event) and, after a few, drops the hook.
// Every synthetic event is queued for the animation thread instead.
static std::atomic<int>  g_pMapIdx{-1};            // g_maps index of the active press
static std::atomic<int>  g_pHoldMs{220};           // hold delay of the active press
static std::atomic<bool> g_pHoldRep{false};        // the active press repeats its Hold action
static std::atomic<int>  g_rawV{0}, g_rawH{0};     // notches to re-send unsmoothed (Reverse with smoothing off)
static std::atomic<int>  g_btnRelease{0};          // mouse button a Hold gesture held down, to let go of
static std::atomic<int>  g_brightQ{0};             // Click + Scroll brightness steps (+ brighter)
static std::atomic<int>  g_undoSteps{0};           // Click + Scroll undo (+) / redo (-)
static std::atomic<int>  g_appSwSteps{0};          // Click + Scroll app switcher: + next / - previous
static std::atomic<bool> g_appSwOn{false}, g_appSwEnd{false};
static bool              g_appSwAlt = false;       // anim: Alt is held for the switcher
static std::atomic<int>  g_custSteps{0};           // Click + Scroll custom actions: + down / - up
static std::atomic<int>  g_custMap{-1};            // ...and the map they come from
static std::atomic<bool> g_maskKey{false};         // tap a no-op key so a released Alt doesn't open the menu bar
static std::atomic<int>  g_seen{0};                // live tester: button | mods<<4 (6/7 = tilt left/right)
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
static std::vector<POINT> g_shapePts;              // Shapes drag: the path drawn since the press (hook only)
static std::atomic<int>  g_rotQ{0};                // Rotate: hundredths of a degree still to turn (+ clockwise)
static std::atomic<LONG> g_rotCX{0}, g_rotCY{0};   // ...around this point
static std::atomic<bool> g_glideWhole{false};      // the running wheel glide goes out in whole notches
static double   g_moveSinceNotch = 0.0;            // hook: pointer travel since the last wheel message
// Custom pointer curve. The hook works out where the pointer should be and a helper
// thread puts it there: moving the cursor from inside the hook could stall it.
static const long long kNoCur = LLONG_MIN;
static std::atomic<long long> g_curT{kNoCur};      // packed (x << 32) | y, or kNoCur when nothing is pending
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
static void noteSeen(int code) {
    static LONGLONG last = 0; static int lastCode = 0;
    if (!g_wnd || !IsWindowVisible(g_wnd)) return;
    LONGLONG now = nowTicks();
    if (code == lastCode && ticksToMs(now - last) < 120.0) return;   // a held tilt streams messages
    last = now; lastCode = code;
    g_seen.store(code); PostMessageW(g_wnd, WM_APP_SEEN, 0, 0);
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
static bool wdBegin(POINT pt, int mode) {
    HWND w = WindowFromPoint(pt);
    HWND root = w ? GetAncestor(w, GA_ROOT) : nullptr;
    if (!root || root == g_wnd || IsZoomed(root)) return false;
    wchar_t cls[64] = {}; GetClassNameW(root, cls, 63);
    if (!lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW") || !lstrcmpW(cls, L"Shell_TrayWnd")
        || !lstrcmpW(cls, L"Shell_SecondaryTrayWnd")) return false;
    g_wd.w = root; g_wd.p = pt; g_wd.mode = mode;
    GetWindowRect(root, &g_wd.r);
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
        if (w < 160) w = 160; if (h < 100) h = 100;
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
// End the active press's side effects (a held mouse button or modifier, autoscroll,
// grab, precision...) without firing anything. Hook thread.
static void dropPressEffects() {
    if (int hb = g_holdHeldBtn.exchange(0)) { g_btnRelease.store(hb); }
    g_modWant.store(0); g_autoOn.store(false); g_grabWant.store(false); g_autoClickHeld.store(false);
    if (g_precSaved) { SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)g_precSaved, 0); g_precSaved = 0; }
    int da = g_pDragAction.load();
    if (da == 7 || da == 8 || da == 14) overlay(0);
    g_wd.w = nullptr;
    wakeAnim();
}

// What a Shapes drag drew (shapes.h): one stroke is a flick direction, two or three are
// looked up in kShapes. -1 = nothing recognised, or nothing mapped to it. Hook thread.
static int shapeSlot(const BtnMap* m, const std::vector<POINT>& pts) {
    std::vector<ShapePt> sp; sp.reserve(pts.size());
    for (const POINT& q : pts) sp.push_back({ q.x, q.y });
    ShapeHit h = readShape(sp, gestPx());
    if (h.n == 1) return gestSlot(m, h.dx, h.dy);
    if (h.shape >= 0 && m->act[T_SH0 + h.shape]) return T_SH0 + h.shape;
    return -1;
}

// Custom acceleration curve: Windows is set to 1:1 (speed 10, no "enhance pointer
// precision"), so a move's delta is the mouse's own counts. Scale it by a gain that grows
// with hand speed and move the pointer there. false = let Windows move it as it is.
static bool curveMove(const MSLLHOOKSTRUCT* ms) {
    static LONGLONG lastT = 0; static double vel = 0.0, remX = 0.0, remY = 0.0;
    POINT cur; if (!GetPhysicalCursorPos(&cur)) return false;
    const int dx = ms->pt.x - cur.x, dy = ms->pt.y - cur.y;
    if (!dx && !dy) return false;
    // A game hid the pointer or locked it to its window: it reads raw input, hands off.
    CURSORINFO ci = { sizeof(ci) };
    if (GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING)) { vel = remX = remY = 0.0; return false; }
    RECT clip;
    if (GetClipCursor(&clip) && (clip.right - clip.left < GetSystemMetrics(SM_CXVIRTUALSCREEN) - 2
                                 || clip.bottom - clip.top < GetSystemMetrics(SM_CYVIRTUALSCREEN) - 2)) return false;
    LONGLONG now = nowTicks();
    double dt = lastT ? ticksToMs(now - lastT) : 8.0; lastT = now;
    if (dt > 80.0) { vel = remX = remY = 0.0; dt = 8.0; }
    if (dt < 0.5) dt = 0.5;
    vel = vel * 0.6 + std::hypot((double)dx, (double)dy) / dt * 0.4;     // counts per ms
    const double sens = g_cfg.curveSens / 10.0, cap = g_cfg.curveCap / 10.0;
    double g = curveGain(vel, sens, g_cfg.curveAccel / 100.0, cap, g_cfg.curveOffset);
    double fx = dx * g + remX, fy = dy * g + remY;
    int ix = (int)fx, iy = (int)fy; remX = fx - ix; remY = fy - iy;
    long long pend = g_curT.load();
    if (pend == kNoCur && ix == dx && iy == dy) return false;           // what Windows would do anyway
    LONG bx = cur.x, by = cur.y;                                        // the last target if it hasn't landed yet
    if (pend != kNoCur) { bx = (LONG)(pend >> 32); by = (LONG)(int)(pend & 0xFFFFFFFF); }
    long long t = ((long long)(bx + ix) << 32) | (unsigned int)(by + iy);
    g_curT.store(t); SetEvent(g_curEv);
    return true;
}
static void CursorThread() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    while (g_running.load()) {
        WaitForSingleObject(g_curEv, 250);
        long long t = g_curT.exchange(kNoCur);
        if (t != kNoCur) SetPhysicalCursorPos((int)(t >> 32), (int)(t & 0xFFFFFFFF));
    }
}

// ------------------------------------------------------------------ engine
// Inside MouseProc, "let the event through". A Logitech button replayed from the hook
// thread's queue (g_virtBtn) is not a real hook call, so there is nothing to pass on.
#define PASS (g_virtBtn ? (LRESULT)0 : CallNextHookEx(g_hook, nCode, wParam, lParam))
LRESULT CALLBACK MouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    static bool     suppressUp = false;   // swallow the release of a click we turned into a gesture
    static LONGLONG s_upAt[10] = {};      // chatter filter: when each button last went up
    static bool     s_chatter[10] = {};   // ...and whether its next release belongs to a swallowed bounce
    static int      s_pauseUp = 0;        // the button that just resumed smooly: swallow its release
    static unsigned s_swallowUp = 0;      // bit b: swallow button b's next release (its press was taken over)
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
    if (isDown) noteSeen(btn | (modMask() << 4));

    // Master switch off (tray, General page, Ctrl+Alt+Shift+S): hands off entirely. A
    // press that began while on still gets its release, or it would be stranded. The one
    // exception is a button whose Click is "Pause smooly": it has to be able to resume.
    if (!g_cfg.enabled && !g_pBtn.load()) {
        if (isDown && btn >= 2) {
            bool hit = false;
            { std::lock_guard<std::mutex> lock(g_mutex);
              for (auto& m : g_maps) if (m.button == btn && !m.mods && !m.with && m.act[T_CLICK] == ACT_PAUSE) hit = true; }
            if (hit) { s_pauseUp = btn; PostMessageW(g_wnd, WM_COMMAND, IDM_TOGGLE, 0); return 1; }
        }
        if (isUp && btn == s_pauseUp) { s_pauseUp = 0; return 1; }
        return PASS;
    }

    // Foreground app is set to "Ignore everything": native wheel, native buttons, no
    // shake. Skipped while one of our buttons is still physically held, or its release
    // would strand the press state machine mid-gesture.
    if (g_appExcluded.load() && !g_pBtn.load() && !g_wd.w)
        return PASS;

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
            if (da != 0) {
                const int zone = dragPx();
                int dx = ms->pt.x - g_dragLastX, dy = ms->pt.y - g_dragLastY;
                // The cursor only travels while we let the event through. Once a freeze
                // mode is engaged we swallow the move, so Windows keeps reporting anchor +
                // THIS event's raw delta: the anchor has to stay put for dx/dy to be that
                // delta. Modes that let the pointer travel (Grab, window drags) follow it.
                const bool follows = (da == 2 || da == 11 || da == 12);
                {
                    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
                    bool engaged = (g_dragTotal + adx + ady >= zone) || g_pDragged.load();
                    if (!(engaged && !follows)) { g_dragLastX = ms->pt.x; g_dragLastY = ms->pt.y; }
                }
                if (da == 7) {                     // Gesture (flick)
                    LONGLONG now = nowTicks();
                    // Flick, pause, flick again = two actions: a pause re-arms.
                    if (!g_gestArmed && ticksToMs(now - g_gestLastT) > kGestRearmMs) { g_gestDx = g_gestDy = 0; g_gestArmed = true; }
                    g_gestLastT = now;
                    g_gestDx += dx; g_gestDy += dy; g_trailX += dx; g_trailY += dy;
                    if (g_gestArmed && std::hypot((double)g_gestDx, (double)g_gestDy) >= gestPx()) {
                        int a = 0, k = 0; std::wstring t;
                        { std::lock_guard<std::mutex> lock(g_mutex);
                          if (BtnMap* m = mapAt(g_pMapIdx.load())) { int sl = gestSlot(m, g_gestDx, g_gestDy); a = m->act[sl]; k = m->key[sl]; t = m->txt[sl]; } }
                        // Act the moment the direction is clear: waiting for the release
                        // made every flick feel a beat late.
                        if (a > 0) fireAct(a, k, t);
                        g_gestFired = true; g_gestArmed = false;
                    }
                }
                if (da == 14) {                    // Shapes: record the path, read it on release
                    g_trailX += dx; g_trailY += dy;
                    if (g_shapePts.size() < 4000) g_shapePts.push_back({ g_trailX, g_trailY });
                }
                g_dragTotal += (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
                if (g_dragTotal >= zone || g_pDragged.load()) {
                    bool first = !g_pDragged.exchange(true);
                    if (da == 1 || da == 2) {      // pan: Scroll (1) frozen-cursor · Grab (2) cursor follows
                        if (da == 2 && first) g_grabWant.store(true);   // Grab shows the hand cursor
                        // Feed the drag through the smooth engine with a SHORT glide so the content
                        // tracks the hand tightly, and track velocity for the release coast.
                        // Pan speed follows the Scrolling page's Speed (150 = 1:1 with the tuning).
                        const double pu = kDragPanUnits * stepPx() / 150.0;
                        double uv = inv * dy * pu, uh = -inv * dx * pu;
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
                        if (da == 2) break;        // Grab: let the pointer travel with the hand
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
                        if (first) { g_autoOn.store(true); g_ovlX.store(g_dragLastX); g_ovlY.store(g_dragLastY); overlay(2); wakeAnim(); }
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
                    else if (da == 11 || da == 12) {  // Move / Resize window: the window follows the pointer
                        if (first) { POINT pp = { g_pressX, g_pressY }; if (wdBegin(pp, da == 11 ? 1 : 2)) wdMove(ms->pt); }
                        break;
                    }
                    return 1;                      // consume the move (freeze the cursor)
                }
            }
            break;                                 // held: pass move, don't shake
        }
        if (!injected) DetectShake(ms);             // real hand movement only
        if (!injected && g_cfg.stopMove) {          // "Moving the mouse stops the glide"
            static POINT s_lastMv = { LONG_MIN, 0 };
            if (s_lastMv.x != LONG_MIN) g_moveSinceNotch += std::abs(ms->pt.x - s_lastMv.x) + std::abs(ms->pt.y - s_lastMv.y);
            s_lastMv = ms->pt;
            if (g_moveSinceNotch > 24.0) {
                g_moveSinceNotch = -1e12;              // once per glide
                std::lock_guard<std::mutex> lock(g_mutex);
                if (g_glideWheel) { stopAxis(g_axV); stopAxis(g_axH); g_glideWheel = false; }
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
            if (g_glideWheel) { stopAxis(g_axV); stopAxis(g_axH); g_glideWheel = false; }
        }
        // Safety: never swallow a click over our own UI or the shell. That keeps the
        // settings reachable whatever is mapped, and lets the capture box see every button.
        if (clickPassNative(ms->pt)) break;
        const int mods = modMask();
        const bool altDrag = btn == 1 && g_cfg.altDrag && mods == 4 && !g_pBtn.load();
        bool hasMap = false;
        { std::lock_guard<std::mutex> lock(g_mutex); for (auto& m : g_maps) if (m.button == btn) { hasMap = true; break; } }
        // The app under the cursor opted out of button remaps (CAD, Blender, games...):
        // the press stays native, and so does its release (g_pBtn is never set). Only
        // looked up when something could act on this press: it costs a window hit test.
        const bool exclBtns = (hasMap || altDrag) && (rootUnder(ms->pt).excl & 2) != 0;
        // Alt + left drag moves (or resizes) the window under the pointer, from anywhere
        // in it, the way Linux desktops do.
        if (altDrag && !exclBtns) {
            if (wdBegin(ms->pt, g_cfg.altDrag)) { g_wdAlt = true; g_maskKey.store(true); wakeAnim(); return 1; }
        }
        if (exclBtns) break;
        const int with = heldOther(btn);
        bool managed = false, pressFire = false;
        int  pressAct = 0, pressCombo = 0; std::wstring pressText;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            int mi = pickMap(btn, mods, with);
            BtnMap* m = mapAt(mi);
            bool needsCapture = m && (m->act[T_CLICK] || m->act[T_DBL] || m->act[T_TRI] || m->act[T_HOLD]
                                      || m->act[T_REL] || m->drag || m->scroll);
            if (needsCapture) {
                // A press already in progress (the chord partner, or just another held
                // button) is taken over: its effects end now and its release is swallowed,
                // since its down never reached the app either.
                if (int old = g_pBtn.load()) { if (old != btn) s_swallowUp |= 1u << old; dropPressEffects(); }
                g_pBtn.store(btn); g_pMapIdx.store(mi); g_pDownAt.store(nowTicks());
                g_pHoldFired.store(false); g_pScrolled.store(false); g_pDragged.store(false); g_pPressFired.store(false);
                g_pHoldAction.store(m->act[T_HOLD]); g_pHoldCombo.store(m->key[T_HOLD]); g_pDragAction.store(m->drag);
                g_pHoldText = m->txt[T_HOLD];
                g_pHoldMs.store(holdMsFor(m)); g_pHoldRep.store(m->rep != 0);
                managed = true;
                // Fire a click as early as possible (Mac Mouse Fix's rule):
                //   · a higher click level exists  -> must wait out the double-click window
                //   · the button also acts while held (hold / drag / scroll / release)
                //                                  -> must wait for the release
                //   · nothing else it could become -> fire NOW, on the press
                pressFire = (m->act[T_CLICK] != 0 && !m->act[T_DBL] && !m->act[T_TRI] && !m->act[T_HOLD]
                             && !m->act[T_REL] && !m->drag && !m->scroll);
                if (pressFire) { pressAct = m->act[T_CLICK]; pressCombo = m->key[T_CLICK]; pressText = m->txt[T_CLICK]; }
            }
        }
        if (managed && pressFire) {          // nothing else this button can become: act immediately
            g_pPressFired.store(true);
            if (actIsModifier(pressAct)) { g_modWant.store(modVk(pressAct)); wakeAnim(); }   // held until release
            else if (pressAct == ACT_AUTOCLICK) { g_autoClickHeld.store(true); wakeAnim(); }  // clicks until release
            else fireAct(pressAct, pressCombo, pressText);
            return 1;                        // swallow the press; the release is swallowed too
        }
        if (managed) {
            g_dragLastX = g_pressX = ms->pt.x; g_dragLastY = g_pressY = ms->pt.y;
            g_dragTotal = 0; g_dragAccX = 0; g_dragAccY = 0;
            g_gestDx = 0; g_gestDy = 0; g_gestFired = false; g_gestArmed = true; g_gestLastT = nowTicks();
            g_trailX = g_trailY = 0;
            g_autoX.store(0); g_autoY.store(0); g_wheelAcc = 0;
            int da0 = g_pDragAction.load();
            if (da0 == 6 || da0 == 7 || da0 == 13 || da0 == 14) g_pHoldAction.store(0);   // these own the button: no Hold gesture
            g_shapePts.clear();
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
        if (g_appSwOn.load()) { g_appSwEnd.store(true); wakeAnim(); }   // letting go picks the app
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
        g_pBtn.store(0);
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
        if (da == 7 && g_gestFired) return 1;   // a flick already fired mid-drag: no click
        if (da == 14 && g_pDragged.load()) {     // Shapes: read what was drawn and act on it
            int a = 0, k = 0; std::wstring t;
            { std::lock_guard<std::mutex> lock(g_mutex);
              if (BtnMap* m = mapAt(g_pMapIdx.load())) { int sl = shapeSlot(m, g_shapePts); if (sl >= 0) { a = m->act[sl]; k = m->key[sl]; t = m->txt[sl]; } } }
            g_shapePts.clear();
            if (a > 0) fireAct(a, k, t);
            return 1;
        }
        // Coast only if the finger was still moving at release; holding still first
        // (stale velocity) should stop dead.
        if (g_pDragged.load() && (da == 1 || da == 2) && ticksToMs(nowTicks() - g_dragLastT) < 40.0) {
            std::lock_guard<std::mutex> lock(g_mutex);
            launchInertia(g_axV, g_dragVY, kInertiaCap);
            launchInertia(g_axH, g_dragVX, kInertiaCap);
        }
        if (g_grabWant.exchange(false)) wakeAnim();   // end a grab -> anim restores the theme cursors
        int act[4] = { 0, 0, 0, 0 }, cmb[4] = { 0, 0, 0, 0 };   // click, double, triple, release-after-hold
        std::wstring txt[4]; int dms = dblMs();
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            BtnMap* m = mapAt(g_pMapIdx.load());
            static const int slot[4] = { T_CLICK, T_DBL, T_TRI, T_REL };
            for (int i = 0; i < 4; i++) if (m) { act[i] = m->act[slot[i]]; cmb[i] = m->key[slot[i]]; txt[i] = m->txt[slot[i]]; }
            if (!act[0]) act[0] = nativeClick(btn);
            dms = dblMsFor(m);
        }
        LONGLONG now = nowTicks();
        // "Release after hold": a long press acts when it ends (on its own, or after Hold).
        if (act[3] && !g_pScrolled.load() && !g_pDragged.load() && ticksToMs(now - g_pDownAt.load()) >= g_pHoldMs.load()) {
            fireAct(act[3], cmb[3], txt[3]);
            return 1;
        }
        if (g_pScrolled.load() || g_pHoldFired.load() || g_pDragged.load()) return 1;  // consumed
        // Click cycle: presses landing within the double-click window raise the click
        // level, capped by the highest level this button has mapped. AT that cap the
        // action fires immediately; below it we defer, since a further click may come.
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
        g_moveSinceNotch = 0.0;
        if (horizWheel) noteSeen(delta > 0 ? 7 : 6);
        const int mods   = modMask();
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
        int smi = -1, sa = 0;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_pBtn.load()) smi = g_pMapIdx.load();
            else {
                int pb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 1 : (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ? 2 : 0;
                if (pb) smi = pickMap(pb, mods, heldOther(pb));
            }
            if (BtnMap* m = mapAt(smi)) sa = m->scroll;
        }
        if (!horizWheel && sa != 0) {
            g_pScrolled.store(true);
            if (g_cfg.reverseCS) delta = (short)-delta;   // "Reverse Click + Scroll" (Buttons page)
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
            else {   // step actions: one per full notch
                g_wheelAcc += delta;
                int n = g_wheelAcc / WHEEL_DELTA; g_wheelAcc -= n * WHEEL_DELTA;
                switch (sa) {
                case 4:  queueSteps(g_volSteps, n); break;      // wheel up = louder
                case 5:  queueSteps(g_tabSteps, -n); break;     // wheel up = previous tab
                case 6:  queueSteps(g_deskSteps, -n); break;    // wheel up = desktop to the left
                case 7:  queueSteps(g_brightQ, n); break;       // wheel up = brighter
                case 8:  if (n) { g_appSwOn.store(true); queueSteps(g_appSwSteps, -n); } break;   // wheel down = next app
                case 9:  queueSteps(g_undoSteps, n); break;     // wheel up = undo, down = redo
                case 10: if (n) { g_custMap.store(smi); queueSteps(g_custSteps, -n); } break;     // + = down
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
        if (ri.own || ri.prot) break;

        // A held tilt streams HWHEEL messages: the first one fires and the rest autorepeat
        // like a held key (a longer wait before the first repeat).
        auto tiltDue = [&](int dir) {
            LONGLONG now = nowTicks();
            bool fresh = dir != g_tiltDir || ticksToMs(now - g_tiltLastAt) > kTiltGapMs;
            g_tiltLastAt = now;
            if (!fresh && now < g_tiltNextAt) return false;
            g_tiltDir = dir;
            g_tiltNextAt = now + (LONGLONG)(fresh ? 2 * kTiltRepeatMs : kTiltRepeatMs) * g_qpcFreq / 1000;
            return true;
        };
        if (horizWheel && !(ri.excl & 2)) {                    // tilt registered on the Buttons page
            int tb = delta > 0 ? 7 : 6;                        // physical direction, as the capture box saw it
            int a = 0, k = 0; std::wstring t;
            { std::lock_guard<std::mutex> lock(g_mutex);
              if (BtnMap* m = mapAt(pickMap(tb, mods, 0))) { a = m->act[T_CLICK]; k = m->key[T_CLICK]; t = m->txt[T_CLICK]; } }
            if (a) { if (tiltDue(tb == 7 ? 1 : -1)) fireAct(a, k, t); return 1; }
        }
        if (horizWheel && g_cfg.tilt >= 1) {                   // tilt wheel not used for scrolling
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

        if (ri.excl & 1) break;                                // the app opted out of smooth scrolling
        if (ri.popup) break;                                   // drop-down list / menu: one item per message
        if (!g_cfg.scrollOn || g_cfg.smoothness == 0) {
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
        if (modAct == 0 && (ctrl || alt)) break;

        if (modAct == 4 && !horizWheel) {                      // Page by page: one Page Up / Down per notch
            g_wheelAcc += delta;
            int n = g_wheelAcc / WHEEL_DELTA; g_wheelAcc -= n * WHEEL_DELTA;
            if (g_cfg.reverse) n = -n;
            queueSteps(g_pageSteps, -n);                       // wheel down (negative) = Page Down
            return 1;
        }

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
        double&   burst= toHoriz ? g_burstH : g_burstV;
        double interval = last ? ticksToMs(now - last) : 1e9;
        last = now;

        double boost = accelBoost(burst, interval, notch, g_cfg.accelAmt / 10.0, g_cfg.accelRamp, kAccelDecay);

        int dir;   // shift-scroll emits vertical (the app flips it), so it uses the vertical direction
        if (horizWheel)       { dir = (delta > 0) ? 1 : -1; if (g_cfg.reverseH) dir = -dir; }
        else if (modAct == 3 || shiftForce) dir = (delta > 0) ? -1 : 1;   // wheel down = right, like the apps' own flip
        else if (modAct == 5)   dir = (delta > 0) ? 1 : -1;   // zoom direction never follows natural scrolling
        else                  { dir = (delta > 0) ? 1 : -1; if (g_cfg.reverse) dir = -dir; }

        double unit = step * boost * hMul;
        if (modAct == 1)      unit *= g_cfg.turbo / 10.0;     // Turbo
        else if (modAct == 2) unit *= g_cfg.precise / 100.0;  // Precise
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
                    stopAxis(g_axV); stopAxis(g_axH); g_glideWheel = false;
                    s_stopDir = sd; s_stopAt = now; s_stopAcc = delta > 0 ? delta : -delta;
                    return 1;
                }
            }
        }

        {
            std::lock_guard<std::mutex> lock(g_mutex);
            // Precise drops to the snappiest curve too: fine placement wants no long tail.
            Curve pc = curveFor(1, 1.0);
            queueScroll(toHoriz ? g_axH : g_axV, dir * unit * notch, cap, 0.0, modAct == 2 ? &pc : nullptr);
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

// Tray notification from any thread (the GUI thread owns the icon).
static void Notify(const std::wstring& text) {
    if (g_wnd) PostMessageW(g_wnd, WM_APP_NOTIFY, 0, (LPARAM)new std::wstring(text));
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
static std::atomic<int> g_precToggleSaved{0};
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
        break;
    case ACT_PRECISION: TogglePrecision(); break;
    case ACT_PAUSE: if (g_wnd) PostMessageW(g_wnd, WM_COMMAND, IDM_TOGGLE, 0); break;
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

// Whole-notch detection. Some apps (old Java, VB6, many hand-rolled Win32 controls) move
// a full notch for EVERY wheel message, however small, so a smoothed notch sent as a
// dozen messages flies a dozen notches. Where the window has a standard scroll bar we can
// see it: compare how far it moved with how far it should have. Anim thread only.
struct NotchProbe { bool on = false; HWND w = nullptr, root = nullptr; int pos0 = 0, msgs = 0; double units = 0.0; };
static NotchProbe g_probe;
static bool g_rotOn = false;   // anim: a Rotate touch is down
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
        if (int r = g_rawV.exchange(0)) EmitWheel(false, r);           // unsmoothed, reversed notches
        if (int r = g_rawH.exchange(0)) EmitWheel(true, r);
        if (int b = g_btnRelease.exchange(0)) MouseBtnUp(b);           // let go of a button a Hold kept down
        if (g_maskKey.exchange(false)) { SendKey(0xE8, false); SendKey(0xE8, true); }   // unassigned VK: Alt stays "used"
        if (int b = g_brightQ.exchange(0)) QueueBrightness(b);
        if (int u = g_undoSteps.load()) {                              // Click + Scroll undo / redo
            int one = u > 0 ? 1 : -1; g_undoSteps.fetch_sub(one);
            Chord(1, one > 0 ? 'Z' : 'Y');
        }
        if (int c = g_custSteps.load()) {                              // Click + Scroll custom actions
            int one = c > 0 ? 1 : -1; g_custSteps.fetch_sub(one);
            int a = 0, k = 0; std::wstring t;
            { std::lock_guard<std::mutex> lock(g_mutex);
              if (BtnMap* m = mapAt(g_custMap.load())) { int sl = one > 0 ? T_SDN : T_SUP; a = m->act[sl]; k = m->key[sl]; t = m->txt[sl]; } }
            if (a) performAct(a, k, t);
        }
        if (int sw = g_appSwSteps.load()) {                            // Click + Scroll app switcher
            int one = sw > 0 ? 1 : -1; g_appSwSteps.fetch_sub(one);
            if (!g_appSwAlt) { SendKey(VK_MENU, false); g_appSwAlt = true; }
            if (one > 0) TapKey(VK_TAB); else { SendKey(VK_SHIFT, false); TapKey(VK_TAB); SendKey(VK_SHIFT, true); }
        } else if (g_appSwEnd.exchange(false)) {                       // button let go: Alt up picks the app
            if (g_appSwAlt) { SendKey(VK_MENU, true); g_appSwAlt = false; }
            g_appSwOn.store(false);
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
        }
        if (ULONGLONG cd = g_copyDeadline.load())                       // C + drag-select = auto-copy (deferred)
            if (GetTickCount64() >= cd) { g_copyDeadline.store(0); PerformButtonAction(2); }
        if (g_pBtn.load() && !g_pHoldFired.load() && !g_pScrolled.load() && !g_pDragged.load()) {   // hold
            int ha = g_pHoldAction.load();
            if (ha && ticksToMs(cur - g_pDownAt.load()) >= g_pHoldMs.load()) {
                g_pHoldFired.store(true);
                if (g_cfg.holdPulse) overlay(3);                                           // ring: "Hold fired"
                if (isMouseBtnAction(ha)) { MouseBtnDown(ha); g_holdHeldBtn.store(ha); }  // press & hold until release
                else if (actIsModifier(ha)) g_modWant.store(modVk(ha));                    // held until release
                else if (ha == ACT_AUTOCLICK) g_autoClickHeld.store(true);                 // clicks until release
                else { std::wstring t; { std::lock_guard<std::mutex> lock(g_mutex); t = g_pHoldText; }
                       performAct(ha, g_pHoldCombo.load(), t);                            // one-shot (copy/paste/shortcut/text)
                       if (g_pHoldRep.load()) g_holdRepNext = cur + (LONGLONG)kHoldRepeatMs * 3 * g_qpcFreq / 1000; }
            }
        }
        if (g_holdRepNext) {   // "Repeat while held": keep firing a one-shot Hold action
            if (!g_pBtn.load() || g_pScrolled.load() || g_pDragged.load()) g_holdRepNext = 0;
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
            const double shakeF = kShakeSizeMul[clampIdx(g_cfg.shakeSize, 3, 1)];
            bool wantBig  = (g_cfg.shake || g_findReq.load()) && (g_bigUntil.load() > cur);
            if (!wantBig) g_findReq.store(false);
            double target = wantBig ? shakeF : 1.0;
            double rate   = (target > g_shakeScale) ? kShakeGrowRate : kShakeShrinkRate;
            g_shakeScale += (target - g_shakeScale) * (1.0 - std::exp(-rate * dt));
            if (wantBig  && g_shakeScale > shakeF - 0.03) g_shakeScale = shakeF;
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
                if (!g_othersBig && g_shakeScale > shakeF * 0.5) {   // other roles scaled once
                    for (int i = 1; i < kNumRoles; i++) {
                        if (kThemeRoles[i].anim || !g_shakeBase[i]) continue;
                        HCURSOR c = MakeScaledCursor(g_shakeBase[i], shakeF);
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
        bool scrollBusy, whole = false, plain = false;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            double dtMs = dt * 1000.0;
            // Advance the hybrid curve across this frame: spend what's left of the
            // constant-speed cruise first, then integrate the drag ODE over whatever
            // slice of the frame remains. Integrating per frame (rather than
            // evaluating a closed-form d(t)) is what lets a new notch re-plan mid-
            // glide without ever having to reconstruct a start-of-animation pose.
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
                bool stop = (m & ~g_glideMods) != 0 || (g_glideKeep && (m & g_glideKeep) != g_glideKeep);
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
            emitV = stepAxis(g_axV, dtMs);
            emitH = stepAxis(g_axH, dtMs);
            scrollBusy = (g_axV.rem != 0.0) || (g_axH.rem != 0.0);
            whole = g_glideWheel && g_glideWhole.load();
            plain = g_glideWheel && !g_glideZoom && !g_glideKeep && !whole;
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
            int w = whole ? (int)(g_accV / WHEEL_DELTA) * WHEEL_DELTA : (int)g_accV;   // whole-notch apps: 120s only
            g_accV -= w;
            if (w && plain && !g_autoOn.load()) {              // watch for apps that take every message as a notch
                if (!g_probe.on) probeStart();
                g_probe.msgs++; g_probe.units += std::fabs((double)w);
            }
            if (w) {
                // Smooth zoom bound to Alt: the app needs Ctrl to read the wheel as zoom.
                bool wrap = g_glideZoom && !(GetAsyncKeyState(VK_CONTROL) & 0x8000);
                if (wrap) SendKey(VK_CONTROL, false);
                EmitWheel(false, w);
                if (wrap) SendKey(VK_CONTROL, true);
            }
        }
        if (emitH != 0.0) {
            g_accH += emitH;
            int w = whole ? (int)(g_accH / WHEEL_DELTA) * WHEEL_DELTA : (int)g_accH;
            g_accH -= w;
            if (w) EmitWheel(true, w);
        }
        if (!scrollBusy) {
            if (g_probe.on) probeEnd();
            if (whole) {                                       // the glide ended between notches: round it
                if (std::fabs(g_accV) >= WHEEL_DELTA / 2) EmitWheel(false, g_accV > 0 ? WHEEL_DELTA : -WHEEL_DELTA);
                if (std::fabs(g_accH) >= WHEEL_DELTA / 2) EmitWheel(true,  g_accH > 0 ? WHEEL_DELTA : -WHEEL_DELTA);
                g_accV = g_accH = 0.0;
            }
        } else if (!plain && g_probe.on) g_probe = NotchProbe{};

        {   // Rotate: two touch contacts around the press point, turned toward the target
            // angle a few degrees per frame, lifted once nothing new has come for a moment.
            static bool on = false; static double ang = 0.0, target = 0.0;
            static LONGLONG lastAt = 0; static POINT c = {}, saved = {};
            static bool warned = false;
            if (int q = g_rotQ.exchange(0)) {
                if (!on) {
                    c = { g_rotCX.load(), g_rotCY.load() }; GetPhysicalCursorPos(&saved);
                    ang = target = 0.0;
                    on = touch::Down(c, 0.0);
                    if (!on && !warned) { warned = true; Notify(L"Rotate needs touch input, which this copy of Windows doesn't offer."); }
                }
                target += q / 100.0; lastAt = cur;
            }
            if (on) {
                double step = target - ang;
                if (step > 6.0) step = 6.0; else if (step < -6.0) step = -6.0;
                ang += step;
                touch::Move(c, ang);
                bool held = g_pBtn.load() && g_pDragAction.load() == 13;
                if (std::fabs(target - ang) < 0.01 && !held && ticksToMs(cur - lastAt) > 300.0) {
                    touch::Up(c, ang); on = false;
                    SetPhysicalCursorPos(saved.x, saved.y);            // touch input moves the pointer: put it back
                }
            }
            g_rotOn = on;
        }

        // Idle park: nothing moving and nothing timed pending -> block on the wake
        // event (the hook signals it) instead of burning 120 frames/s forever.
        bool busy = scrollBusy || g_shakeScale > 1.0
                 || ((g_cfg.shake || g_findReq.load()) && g_bigUntil.load() > cur)
                 || g_pBtn.load() || g_pendAction.load() || g_gesture.load() || g_actReady.load()
                 || g_zoomDelta.load() || g_dragCmd.load() || g_copyDeadline.load()
                 || g_rawV.load() || g_rawH.load() || g_btnRelease.load() || g_maskKey.load() || g_brightQ.load()
                 || g_undoSteps.load() || g_custSteps.load() || g_appSwSteps.load() || g_appSwEnd.load()
                 || g_autoClickHeld.load() || g_autoClickLatch.load() || g_holdRepNext
                 || g_grabWant.load() || g_grabApplied.load()
                 || g_tiltCmd.load() || g_volSteps.load() || g_tabSteps.load() || g_deskSteps.load() || g_pageSteps.load()
                 || g_autoOn.load() || g_modWant.load() != g_modApplied
                 || g_rotQ.load() || g_rotOn;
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
    if (g_appSwAlt) { SendKey(VK_MENU, true); g_appSwAlt = false; }
    if (int sp = g_precToggleSaved.exchange(0)) SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)sp, 0);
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
    g_autoClickLatch.store(false);
    if (g_appSwOn.load()) { g_appSwSteps.store(0); g_appSwEnd.store(true); }
    g_wdAlt = false; g_wd.w = nullptr;
    if (!g_pBtn.exchange(0)) { wakeAnim(); return; }
    g_pPressFired.store(false);
    dropPressEffects();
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
    if (id >= ID_DYN_BASE && id < ID_DYN_END) {
        int mi = (id - ID_DYN_BASE) / DYN_STRIDE, sl = (id - ID_DYN_BASE) % DYN_STRIDE;
        if (sl == SL_REPEAT && mi < (int)g_maps.size()) return &g_maps[mi].rep;
        return nullptr;
    }
    switch (id) {
    case ID_TRAIL:   return &g_cfg.trail;
    case ID_STOPREV: return &g_cfg.stopRev;
    case ID_STOPMOVE: return &g_cfg.stopMove;
    case ID_CURVE:   return &g_cfg.curve;
    case ID_LOGI:    return &g_cfg.logi;
    case ID_ONLYLISTED: return &g_cfg.onlyListed;
    case ID_HOLDRING: return &g_cfg.holdPulse;
    case ID_ENABLE:  return &g_cfg.scrollOn;
    case ID_MASTER:  return &g_cfg.enabled;
    case ID_REVERSE: return &g_cfg.reverse;
    case ID_REVERSEH: return &g_cfg.reverseH;
    case ID_INVDRAG: return &g_cfg.invertDrag;
    case ID_REVCS:   return &g_cfg.reverseCS;
    case ID_HORIZ:   return &g_cfg.horizontal;
    case ID_GESTURE: return &g_cfg.gestures;
    case ID_NOACCEL: return &g_cfg.noAccel;
    case ID_SHAKE:   return &g_cfg.shake;
    case ID_STARTUP: return &g_cfg.startup;
    case ID_AUTOUPD: return &g_cfg.autoUpdate;
    }
    return nullptr;
}
struct DdInfo { int* val; const wchar_t* const* opts; int n; bool theme; bool actions; };
static const wchar_t* const kHoldDlyOpts[5] = { L"Same as all buttons", L"Short", L"Normal", L"Long", L"Very long" };
static const wchar_t* const kDblSpdOpts[5]  = { L"Same as all buttons", L"Fast", L"Normal", L"Relaxed", L"Windows setting" };
static bool ddInfo(int id, DdInfo& d) {
    static const wchar_t* sm[] = { L"Off", L"Low", L"Medium", L"High", L"Very High", L"Buttery" };
    d = {};
    if (id >= ID_DYN_BASE && id < ID_DYN_END) {
        int mi = (id - ID_DYN_BASE) / DYN_STRIDE, sl = (id - ID_DYN_BASE) % DYN_STRIDE;
        if (mi < 0 || mi >= (int)g_maps.size()) return false;
        BtnMap& m = g_maps[mi];
        if (sl < T_NUM) { d.val = &m.act[sl]; d.opts = kButtonActions; d.n = kNumButtonActions; d.actions = true; return true; }
        switch (sl) {
        case SL_SCROLL:  d.val = &m.scroll;  d.opts = kScrollActions; d.n = kNumScrollActions; return true;
        case SL_DRAG:    d.val = &m.drag;    d.opts = kDragActions;   d.n = kNumDragActions;   return true;
        case SL_HOLDDLY: d.val = &m.holdDly; d.opts = kHoldDlyOpts;   d.n = 5; return true;
        case SL_DBLSPD:  d.val = &m.dblSpd;  d.opts = kDblSpdOpts;    d.n = 5; return true;
        }
        return false;
    }
    if (id >= ID_EXCL_BASE && id < ID_EXCL_BASE + kMaxExclusions) {    // per-app rule (see appRuleItems)
        int i = id - ID_EXCL_BASE;
        if (i < 0 || i >= (int)g_cfg.exclMode.size()) return false;
        d.val = &g_cfg.exclMode[i]; d.opts = kExclModes; d.n = kNumExclModes; return true;
    }
    switch (id) {
    case ID_SMOOTH: d.val = &g_cfg.smoothness; d.opts = sm; d.n = 6; return true;
    case ID_SHIFTH: d.val = &g_cfg.shiftHoriz; d.opts = kShiftModes; d.n = 3; return true;
    case ID_SHAKESENS: d.val = &g_cfg.shakeSens; d.opts = kShakeSensNames; d.n = 3; return true;
    case ID_SHAKESIZE: d.val = &g_cfg.shakeSize; d.opts = kShakeSizeNames; d.n = 3; return true;
    case ID_AUTOSPD:  d.val = &g_cfg.autoSpeed;  d.opts = kAutoSpeedNames; d.n = 3; return true;
    case ID_DESKDIST: d.val = &g_cfg.deskDist;   d.opts = kDeskDistNames;  d.n = 3; return true;
    case ID_DEBOUNCE: d.val = &g_cfg.debounce;   d.opts = kDebounceNames;  d.n = 3; return true;
    case ID_ACLICKHZ: d.val = &g_cfg.autoClickHz; d.opts = kAutoClickNames; d.n = 4; return true;
    case ID_ALTDRAG:  d.val = &g_cfg.altDrag;    d.opts = kAltDragNames;   d.n = 3; return true;
    case ID_SMARTSHIFT: d.val = &g_cfg.smartShift; d.opts = kSmartShiftNames; d.n = 6; return true;
    case ID_TILT:   d.val = &g_cfg.tilt;       d.opts = kTiltActions; d.n = kNumTiltActions; return true;
    case ID_HOLDDLY: d.val = &g_cfg.holdDelay; d.opts = kHoldDelayNames; d.n = 4; return true;
    case ID_DBLSPD:  d.val = &g_cfg.dblSpeed;  d.opts = kDblClickNames;  d.n = 4; return true;
    case ID_DRAGZONE: d.val = &g_cfg.dragZone; d.opts = kDragZoneNames;  d.n = 4; return true;
    case ID_HSPEED: d.val = &g_cfg.hspeed;     d.opts = kHSpeedNames; d.n = 4; return true;
    case ID_MODCTRL: d.val = &g_cfg.modCtrl;   d.opts = kModActions;  d.n = kNumModActions; return true;
    case ID_MODALT:  d.val = &g_cfg.modAlt;    d.opts = kModActions;  d.n = kNumModActions; return true;
    case ID_SIZE:   d.val = &g_cfg.size;       d.opts = kSizeNames;     d.n = 4; return true;
    case ID_THEME:  d.theme = true; return true;
    }
    return false;
}
static const wchar_t* btnName(int b) {
    static const wchar_t* n[10] = { L"", L"Left", L"Right", L"Middle", L"Back", L"Forward", L"Tilt left", L"Tilt right",
                                    L"Thumb button", L"Wheel-mode button" };
    return (b >= 0 && b < 10) ? n[b] : L"Button";
}
static std::wstring modsText(int mods) {
    std::wstring s;
    if (mods & 1) s += L"Ctrl + "; if (mods & 4) s += L"Alt + ";
    if (mods & 2) s += L"Shift + "; if (mods & 8) s += L"Win + ";
    return s;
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
static std::wstring profileName(int id);
static std::wstring ddText(int id) {
    DdInfo d;
    if (!ddInfo(id, d)) return L"";
    if (d.theme) return g_cfg.theme.empty() ? L"Windows Default" : g_cfg.theme;
    if (id >= ID_EXCL_BASE && id < ID_EXCL_BASE + kMaxExclusions) {
        int i = id - ID_EXCL_BASE, md = g_cfg.exclMode[i];
        if (md == kExclUseProfile) return L"Use " + profileName(i < (int)g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0);
        if (md == kExclWholeNotch) return kExclWholeName;
        return kExclModes[clampIdx(md, kNumExclModes, 0)];
    }
    int v = *d.val; if (v < 0 || v >= d.n) v = 0;
    if (d.actions && (v == ACT_SHORTCUT || actTakesText(v))) {
        int mi = (id - ID_DYN_BASE) / DYN_STRIDE, sl = (id - ID_DYN_BASE) % DYN_STRIDE;
        const BtnMap& m = g_maps[mi];
        if (v == ACT_SHORTCUT) return comboText(m.key[sl]);
        std::wstring t = m.txt[sl];
        if (t.empty()) return d.opts[v];
        if (v == ACT_OPEN) {                         // show the program's name, not its whole path
            std::wstring n = t; if (!n.empty() && n[0] == L'"') { size_t q = n.find(L'"', 1); n = n.substr(1, q == std::wstring::npos ? std::wstring::npos : q - 1); }
            size_t sl2 = n.find_last_of(L"\\/"); if (sl2 != std::wstring::npos && sl2 + 1 < n.size()) n = n.substr(sl2 + 1);
            if (n.size() > 18) n = n.substr(0, 17) + L"…";
            return L"Open " + n;
        }
        if (v == ACT_RUN)   return L"Run: " + (t.size() > 14 ? t.substr(0, 13) + L"…" : t);
        if (v == ACT_MACRO) return L"Macro: " + (t.size() > 12 ? t.substr(0, 11) + L"…" : t);
        if (t.size() > 16) t = t.substr(0, 15) + L"…";
        return L"“" + t + L"”";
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
    {   // the wheel-mode button is diverted while the Buttons page is open, so it can be added
        bool want = p == 2 && g_wnd && IsWindowVisible(g_wnd);
        if (want != g_capMode.exchange(want)) logi::Apply();
    }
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
    int wantWin = wantClient + ncH;
    if (wr.bottom - wr.top != wantWin) {
        // Growing downward could push the bottom off the screen: slide up as far as needed.
        int top = wr.top;
        if (top + wantWin > wa.bottom) top = wa.bottom - wantWin;
        if (top < wa.top) top = wa.top;
        SetWindowPos(g_wnd, nullptr, wr.left, top, wr.right - wr.left, wantWin, SWP_NOZORDER | SWP_NOACTIVATE);
    }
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

// Every slider in the UI: which setting it edits, its range, and how its value reads.
//   fmt: 0 plain number · 1 tenths as "×1.5" · 2 hundredths as "×0.30" · 3 percent
//        4 "+1.6×" / "Off" (acceleration) · 5 notches · 6 wheel units as a share of a notch
struct SliderDef { int id; int* val; int lo, hi, step, fmt; };
static bool sliderDef(int id, SliderDef& d) {
    switch (id) {
    case ID_PSPEED:  d = { id, &g_cfg.pointerSpeed, 1, 20, 1, 0 };  return true;
    case ID_SPEED:   d = { id, &g_cfg.speedPx,     30, 600, 15, 6 }; return true;
    case ID_GLIDE:   d = { id, &g_cfg.glide,       40, 250, 5, 3 };  return true;
    case ID_ACCEL:   d = { id, &g_cfg.accelAmt,     0, 40, 1, 4 };   return true;
    case ID_ACCRAMP: d = { id, &g_cfg.accelRamp,    2, 12, 1, 5 };   return true;
    case ID_TURBO:   d = { id, &g_cfg.turbo,       15, 80, 1, 1 };   return true;
    case ID_PRECISE: d = { id, &g_cfg.precise,     10, 80, 1, 2 };   return true;
    case ID_CURVESENS: d = { id, &g_cfg.curveSens,  2, 30, 1, 1 };   return true;
    case ID_CURVEACC:  d = { id, &g_cfg.curveAccel, 0, 50, 1, 7 };   return true;
    case ID_CURVECAP:  d = { id, &g_cfg.curveCap,  10, 60, 1, 1 };   return true;
    case ID_CURVEOFF:  d = { id, &g_cfg.curveOffset, 0, 10, 1, 0 };  return true;
    }
    return false;
}
static int sliderValue(const SliderDef& d) {
    int v = *d.val;
    if (d.id == ID_PSPEED && v <= 0) v = g_sysSpeed;   // 0 = "leave Windows' value alone"
    return v < d.lo ? d.lo : v > d.hi ? d.hi : v;
}
static std::wstring sliderText(const SliderDef& d, int v) {
    wchar_t b[32];
    switch (d.fmt) {
    case 1: swprintf(b, 32, L"\u00D7%d.%d", v / 10, v % 10); break;
    case 2: swprintf(b, 32, L"\u00D70.%02d", v); break;
    case 3: swprintf(b, 32, L"%d%%", v); break;
    case 4: if (v == 0) return L"Off"; swprintf(b, 32, L"+%d.%d\u00D7", v / 10, v % 10); break;
    case 5: swprintf(b, 32, L"%d", v); break;
    case 6: swprintf(b, 32, L"\u00D7%.2f", v / 120.0); break;
    case 7: if (v == 0) return L"Off"; swprintf(b, 32, L"+%d.%02d", v / 100, v % 100); break;
    default: swprintf(b, 32, L"%d", v);
    }
    return b;
}

// Minimal dark slider with its value on the left. Pos lives in GWLP_USERDATA; a drag
// notifies the parent via WM_HSCROLL(SB_THUMBTRACK, pos), the release with SB_THUMBPOSITION.
LRESULT CALLBACK SliderProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    SliderDef d; if (!sliderDef(GetDlgCtrlID(h), d)) return DefWindowProcW(h, m, w, l);
    const int pad = P(8), txtW = P(58);
    auto setFromX = [&](int x) {
        RECT rc; GetClientRect(h, &rc);
        int x0 = txtW + pad, span = rc.right - pad - x0; if (span < 1) span = 1;
        double f = (double)(x - x0) / span; if (f < 0) f = 0; if (f > 1) f = 1;
        int steps = (d.hi - d.lo) / d.step;
        int pos = d.lo + (int)(f * steps + 0.5) * d.step;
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
        int pos = (int)GetWindowLongPtrW(h, GWLP_USERDATA);
        std::wstring t = sliderText(d, pos);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, C_TEXT2); SelectObject(dc, g_fontSmall);
        RECT tr = { 0, 0, txtW, rc.bottom }; DrawTextW(dc, t.c_str(), -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        int x0 = txtW + pad, cy = rc.bottom / 2, span = rc.right - pad - x0, th = P(4);
        int px = x0 + (int)((double)(pos - d.lo) / (d.hi - d.lo) * span);
        RECT track = { x0, cy - th / 2, rc.right - pad, cy + th / 2 }; fillRound(dc, track, th / 2, C_LINE);
        RECT fill  = { x0, cy - th / 2, px, cy + th / 2 };              fillRound(dc, fill,  th / 2, C_ACCENT);
        int r = P(9); fillEllipse(dc, px - r, cy - r, 2 * r, 2 * r, RGB(255, 255, 255));
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
        EndPaint(h, &ps); return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

// Capture box: click a mouse button inside it to register that button. Held modifiers
// or a second held button make a variant (Ctrl + Back, Left + Back). Its second line is
// a live tester: the last button the hook saw, so an unknown mouse can be identified.
static int captureCode(int btn) {
    int mods = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) mods |= 1;
    if (GetKeyState(VK_SHIFT) & 0x8000)   mods |= 2;
    if (GetKeyState(VK_MENU) & 0x8000)    mods |= 4;
    if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) mods |= 8;
    static const int vks[6] = { 0, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2 };
    int with = 0;
    for (int b = 1; b <= 5; b++) if (b != btn && (GetAsyncKeyState(vks[b]) & 0x8000)) { with = b; break; }
    return btn | (mods << 4) | (with << 8);
}
LRESULT CALLBACK CaptureProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN: SendMessageW(GetParent(h), WM_APP + 2, captureCode(1), 0); return 0;
    case WM_RBUTTONDOWN: SendMessageW(GetParent(h), WM_APP + 2, captureCode(2), 0); return 0;
    case WM_MBUTTONDOWN: SendMessageW(GetParent(h), WM_APP + 2, captureCode(3), 0); return 0;
    case WM_XBUTTONDOWN: SendMessageW(GetParent(h), WM_APP + 2, captureCode(HIWORD(w) == XBUTTON1 ? 4 : 5), 0); return TRUE;
    case WM_MOUSEHWHEEL: SendMessageW(GetParent(h), WM_APP + 2, captureCode((short)HIWORD(w) > 0 ? 7 : 6) & ~(15 << 8), 0); return 0;
    case WM_CONTEXTMENU: return 0;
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
        int gsz = P(26);
        drawSvgG(g, rc.left + P(24), (rc.bottom - gsz) / 2, gsz, C_TEXT2, kMouseDeviceIcon, 1.9, false);
        SetBkMode(dc, TRANSPARENT); SelectObject(dc, g_font); SetTextColor(dc, C_TEXT);
        RECT tr = rc; tr.left += P(24) + gsz + P(14); tr.bottom = rc.bottom / 2 + P(2);
        DrawTextW(dc, L"Click a mouse button (or tilt the wheel) here to add it", -1, &tr, DT_LEFT | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);
        int seen = g_seen.load();
        std::wstring sub = seen
            ? L"Last pressed: " + modsText(seen >> 4) + btnName(seen & 15)
            : L"Hold Ctrl, Alt, Shift or another button for a combo";
        RECT sr = tr; sr.top = rc.bottom / 2 + P(4); sr.bottom = rc.bottom;
        SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
        DrawTextW(dc, sub.c_str(), -1, &sr, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        EndPaint(h, &ps); return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static const wchar_t* cardHeader(int page, int card) {
    // Buttons page identifies the selection via the pills; no card header there.
    switch (page) {
    case 0: return card == 0 ? L"Momentum" : L"Direction & tilt";
    case 1: return card == 0 ? L"Movement" : card == 1 ? L"Find the cursor" : card == 2 ? L"Appearance" : L"Acceleration curve";
    case 3: return card == 0 ? L"Wheel modifiers" : L"Gestures";
    case 2: return card == 50 ? L"All buttons" : nullptr;
    case 4: return card == 0 ? L"General" : card == 2 ? L"Profiles" : L"Apps and mice";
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
        SliderDef sd; if (sliderDef(id, sd)) SetWindowLongPtrW(c, GWLP_USERDATA, sliderValue(sd));
    } else {
        c = makeOwnerBtn(hwnd, id, cx, cy, cw, ch);
    }
    g_rows.push_back({ page, card, kind, rowTop, rowH, cx, cy, ch, c, label, desc });
}

// ---- exclusion list (General page, card 1) ---------------------------------
// Profiles and the Apps list are dynamic like the Buttons page, so they get their own
// build/rebuild pair. g_exclTop is where BuildControls left off after the General card.
static int g_exclTop = 0;
static int g_editProf = 0;     // the profile the settings pages show (and edit)
static void BuildExclusionsPage(HWND hwnd) {
    int y = g_exclTop + P(CARD_GAP) + P(22) + P(8);   // card gap + header, matching BuildControls
    addRow(hwnd, 4, 2, 1, ID_PROFILE, L"Settings shown for", y, L"Every page edits this profile"); y += P(ROW_H);
    addRow(hwnd, 4, 2, 0, ID_ONLYLISTED, L"Only in listed apps", y, L"Leave every other app alone"); y += P(ROW_H);
    y += P(CARD_GAP) + P(22) + P(8);
    for (size_t i = 0; i < g_cfg.exclude.size(); i++) {
        int md = i < g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0;
        const wchar_t* desc = md == 1 ? L"Wheel native, buttons remapped"
                            : md == 2 ? L"Buttons native, wheel smooth"
                            : md == kExclWholeNotch ? L"Smooth, sent as whole notches"
                            : md == kExclUseProfile ? (isDeviceRule(g_cfg.exclude[i]) ? L"While this mouse is in use" : L"While this app is in front")
                            : L"Wheel and buttons native";
        addRow(hwnd, 4, 1, 1, ID_EXCL_BASE + (int)i, g_cfg.exclude[i].c_str(), y, desc);
        y += P(ROW_H);
    }
    if ((int)g_cfg.exclude.size() < kMaxExclusions) {
        addRow(hwnd, 4, 1, 8, ID_EXCL_RUN,  L"Add a running app…", y, L"Pick from the open apps");   y += P(ROW_H);
        addRow(hwnd, 4, 1, 8, ID_EXCL_ADD,  L"Add an app…",        y, L"Browse for a program");      y += P(ROW_H);
        addRow(hwnd, 4, 1, 8, ID_EXCL_RULE, L"Add a window rule…", y, L"Match a class, title or path"); y += P(ROW_H);
        addRow(hwnd, 4, 1, 8, ID_EXCL_DEV,  L"Add a mouse…",       y, L"Switch profile by device");
    }
}
static void UpdateRawMice();
static void RebuildExclusions(HWND hwnd) {
    UpdateRawMice();
    for (auto it = g_rows.begin(); it != g_rows.end();) {
        if (it->page == 4 && (it->card == 1 || it->card == 2)) { DestroyWindow(it->ctrl); it = g_rows.erase(it); }
        else ++it;
    }
    BuildExclusionsPage(hwnd);
    ShowPage(g_page);
}

// Settings shared by every registered button. Its own card below the selected button's.
static void BuildButtonTiming(HWND hwnd, int y) {
    y += P(CARD_GAP) + P(22) + P(8);
    struct R { int kind, id; const wchar_t* label; const wchar_t* desc; };
    static const R rows[] = {
        { 1, ID_HOLDDLY,  L"Hold delay",            L"Press length that counts as Hold" },
        { 1, ID_DBLSPD,   L"Double-click speed",    L"Time allowed between clicks" },
        { 1, ID_DRAGZONE, L"Drag sensitivity",      L"Travel before a drag starts" },
        { 1, ID_DEBOUNCE, L"Chatter filter",        L"Fix a worn switch double-clicking" },
        { 1, ID_ACLICKHZ, L"Auto-click speed",      L"For the Auto-click action" },
        { 1, ID_AUTOSPD,  L"Autoscroll speed",      L"Speed per pixel you push" },
        { 1, ID_DESKDIST, L"Swipe distance",        L"Drag per desktop or page switch" },
        { 0, ID_INVDRAG,  L"Invert drag direction", L"Flip every Click + Drag action" },
        { 0, ID_REVCS,    L"Reverse Click + Scroll", L"Flip every Click + Scroll action" },
        { 0, ID_TRAIL,    L"Show gesture trail",    L"Draw the flick while you make it" },
        { 0, ID_HOLDRING, L"Show when Hold fires",  L"A ring flashes around the pointer" },
        { 0, ID_LOGI,     L"Logitech thumb buttons", L"Map the MX thumb and wheel-mode buttons" },
    };
    for (auto& r : rows) { addRow(hwnd, 2, 50, r.kind, r.id, r.label, y, r.desc); y += P(ROW_H); }
}
static std::wstring btnPillName(const BtnMap& m) {
    if (!m.name.empty()) return m.name;
    std::wstring s = modsText(m.mods);
    if (m.with) s += std::wstring(btnName(m.with)) + L" + ";
    return s + btnName(m.button);
}
// One button at a time: capture box, a selector pill per registered button, and the
// selected button's card.
static void BuildButtonsPage(HWND hwnd) {
    HINSTANCE hi = GetModuleHandleW(nullptr);
    const int left = P(SB_W + 28), right = P(WIN_W - 28), capH = P(64);
    int y = P(76);
    HWND cap = CreateWindowW(L"SmoolyCapture", L"", WS_CHILD, left, y, right - left, capH,
                             hwnd, (HMENU)(INT_PTR)ID_CAPTURE, hi, nullptr);
    g_rows.push_back({ 2, -1, 4, y, capH, left, y, capH, cap, L"" });
    y += capH + P(20);

    int n = (int)g_maps.size();
    if (n == 0) { BuildButtonTiming(hwnd, y - P(20)); return; }   // nothing registered yet
    if (g_selBtn < 0) g_selBtn = 0;
    if (g_selBtn >= n) g_selBtn = n - 1;

    int px = left, ph = P(34);                           // selector pills, wrapping onto more rows
    HDC mdc = GetDC(hwnd); HGDIOBJ of = SelectObject(mdc, g_font);
    for (int i = 0; i < n; i++) {
        std::wstring nm = btnPillName(g_maps[i]);
        SIZE sz = {}; GetTextExtentPoint32W(mdc, nm.c_str(), (int)nm.size(), &sz);
        int pw = sz.cx + P(48); if (pw < P(100)) pw = P(100); if (pw > right - left) pw = right - left;
        if (px + pw > right) { px = left; y += ph + P(8); }
        HWND c = makeOwnerBtn(hwnd, ID_SEL_BASE + i, px, y, pw, ph);
        g_rows.push_back({ 2, -2, 6, y, ph, px, y, ph, c, nm });
        px += pw + P(10);
    }
    SelectObject(mdc, of); ReleaseDC(hwnd, mdc);
    y += ph + P(22);

    const int mi = g_selBtn;                             // only the selected button's card
    const BtnMap& m = g_maps[mi];
    auto row = [&](int kind, int slot, const wchar_t* label, const wchar_t* desc) {
        addRow(hwnd, 2, mi, kind, ID_DYN_BASE + mi * DYN_STRIDE + slot, label, y, desc); y += P(ROW_H);
    };
    if (m.button == 6 || m.button == 7) {                // a tilt direction: one action, autorepeating
        row(1, T_CLICK, L"Tilt", L"Fires per tilt, repeats while held");
        row(8, SL_RENAME, L"Name", L"How this tilt is labelled here");
        addRow(hwnd, 2, mi, 5, ID_DYN_REMOVE + mi, L"Remove this tilt", y, L"Back to the tilt wheel setting");
        y += P(ROW_H);
        BuildButtonTiming(hwnd, y);
        return;
    }
    row(1, T_CLICK, L"Click",          L"Press this button");
    row(1, T_DBL,   L"Double-Click",   L"Two quick presses");
    row(1, T_TRI,   L"Triple-Click",   L"Three quick presses");
    row(1, T_HOLD,  L"Hold",           L"Press and keep holding");
    if (m.act[T_HOLD] && m.act[T_HOLD] != ACT_AUTOCLICK && !actIsModifier(m.act[T_HOLD]) && !isMouseBtnAction(m.act[T_HOLD]))
        row(0, SL_REPEAT, L"Repeat Hold while held", L"Fire it again and again, like a held key");
    row(1, T_REL,   L"Release after hold", L"Let go after a long press");
    row(1, SL_SCROLL, L"Click + Scroll", L"Hold the button, spin the wheel");
    if (m.scroll == 10) {
        row(1, T_SUP, L"   Wheel up",   L"Once per notch up");
        row(1, T_SDN, L"   Wheel down", L"Once per notch down");
    }
    row(1, SL_DRAG, L"Click + Drag", L"Hold the button, move the mouse");
    if (m.drag == 7) {                                   // Gesture: up to 8 directions
        static const struct { int slot; const wchar_t* n; } dirs[8] = {
            { T_GU, L"   Flick ↑ up" }, { T_GD, L"   Flick ↓ down" }, { T_GL, L"   Flick ← left" }, { T_GR, L"   Flick → right" },
            { T_GUL, L"   Flick ↖ up-left" }, { T_GUR, L"   Flick ↗ up-right" }, { T_GDL, L"   Flick ↙ down-left" }, { T_GDR, L"   Flick ↘ down-right" } };
        for (int g = 0; g < 8; g++) row(1, dirs[g].slot, dirs[g].n, g < 4 ? L"" : L"Unset: goes to the nearest of the four");
    }
    if (m.drag == 14) {                                  // Shapes: straight strokes, then the shape list
        static const struct { int slot; const wchar_t* n; } st[4] = {
            { T_GU, L"   Stroke ↑ up" }, { T_GD, L"   Stroke ↓ down" }, { T_GL, L"   Stroke ← left" }, { T_GR, L"   Stroke → right" } };
        for (auto& d : st) row(1, d.slot, d.n, L"One straight line");
        static std::wstring lab[kNumShapes];
        for (int k = 0; k < kNumShapes; k++) {
            if (lab[k].empty()) lab[k] = L"   " + std::wstring(kShapes[k].name);
            row(1, T_SH0 + k, lab[k].c_str(), L"Draw it, then let go");
        }
    }
    row(1, SL_HOLDDLY, L"Hold delay",         L"For this button only");
    row(1, SL_DBLSPD,  L"Double-click speed", L"For this button only");
    row(8, SL_RENAME,  L"Name",               L"How this button is labelled here");
    addRow(hwnd, 2, mi, 5, ID_DYN_REMOVE + mi, L"Remove this button", y, L"Forget this mapping");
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
        { 0, 0, 1, ID_SMOOTH,  L"Smoothness",                         L"How long each notch glides" },
        { 0, 0, 2, ID_GLIDE,   L"Glide length",                       L"Stretch the glide" },
        { 0, 0, 2, ID_SPEED,   L"Speed",                              L"Distance per notch" },
        { 0, 0, 2, ID_ACCEL,   L"Acceleration",                       L"Boost for fast scrolling" },
        { 0, 0, 2, ID_ACCRAMP, L"Acceleration build-up",              L"Notches to full boost" },
        { 0, 0, 0, ID_STOPREV, L"Opposite notch stops the glide",     L"Like a finger on a trackpad" },
        { 0, 0, 0, ID_STOPMOVE,L"Moving the mouse stops the glide",   L"End the glide when the pointer moves" },
        { 0, 1, 0, ID_REVERSE, L"Reverse vertical scrolling",         L"Flip up / down (natural scrolling)" },
        { 0, 1, 0, ID_REVERSEH,L"Reverse horizontal scrolling",       L"Flip left / right on the tilt or thumb wheel" },
        { 0, 1, 1, ID_TILT,    L"Tilt / thumb wheel",                 L"Scroll, or act as buttons" },
        { 0, 1, 1, ID_SHIFTH,  L"Shift + wheel",                      L"Scroll sideways with Shift" },
        { 0, 1, 1, ID_HSPEED,  L"Horizontal speed",                   L"Sideways distance per notch" },
        { 0, 1, 1, ID_SMARTSHIFT, L"Logitech wheel mode",             L"SmartShift: ratchet or free spin" },
        { 1, 0, 2, ID_PSPEED,  L"Pointer speed",                      L"Base cursor speed" },
        { 1, 0, 0, ID_NOACCEL, L"Disable pointer acceleration",       L"Move the cursor 1:1 with your hand" },
        { 1, 1, 0, ID_SHAKE,   L"Shake to locate",                    L"Briefly enlarge the cursor when you shake it" },
        { 1, 1, 1, ID_SHAKESENS, L"Shake sensitivity",                L"How hard you have to shake" },
        { 1, 1, 1, ID_SHAKESIZE, L"Cursor growth",                    L"How big the cursor grows" },
        { 1, 2, 1, ID_THEME,   L"Cursor theme",                       L"Pick a cursor art style" },
        { 1, 2, 1, ID_SIZE,    L"Cursor size",                        L"Overall cursor scale" },
        { 1, 3, 0, ID_CURVE,   L"Custom acceleration curve",          L"Applied live, no sign-out needed" },
        { 1, 3, 2, ID_CURVESENS, L"Sensitivity",                      L"Speed with a slow, steady hand" },
        { 1, 3, 2, ID_CURVEACC,  L"Acceleration",                     L"Extra speed as the hand speeds up" },
        { 1, 3, 2, ID_CURVECAP,  L"Top speed",                        L"The most the boost can reach" },
        { 1, 3, 2, ID_CURVEOFF,  L"Boost starts at",                  L"Hand speed, in counts per ms" },
        { 3, 0, 1, ID_MODCTRL, L"Ctrl + wheel",                       L"What Ctrl does to the wheel" },
        { 3, 0, 1, ID_MODALT,  L"Alt + wheel",                        L"What Alt does to the wheel" },
        { 3, 0, 2, ID_TURBO,   L"Turbo strength",                     L"Turbo distance" },
        { 3, 0, 2, ID_PRECISE, L"Precise strength",                   L"Precise distance" },
        { 3, 0, 1, ID_ALTDRAG, L"Alt + left drag",                    L"Move or resize any window" },
        { 3, 1, 0, ID_GESTURE, L"Click gestures",                     L"Alt-click selects a word; hold C and drag to copy" },
        { 4, 0, 0, ID_MASTER,  L"smooly is on",                       L"Ctrl+Alt+Shift+S pauses everything" },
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
}

static int g_pinProf = -1;    // tray: pinned profile index (-1 = follow the Apps list)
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
    if (g_profiles.size() > 1) {
        HMENU pm = CreatePopupMenu();
        AppendMenuW(pm, MF_STRING | (g_pinProf < 0 ? MF_CHECKED : 0), IDM_PROF_AUTO, L"Follow the Apps list");
        AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
        for (size_t k = 0; k < g_profiles.size(); k++)
            AppendMenuW(pm, MF_STRING | (g_pinProf == (int)k ? MF_CHECKED : 0), IDM_PROF_BASE + (UINT)k, g_profiles[k].name.c_str());
        std::wstring t = L"Profile: " + g_profiles[clampIdx(g_activeProf, (int)g_profiles.size(), 0)].name;
        AppendMenuW(m, MF_POPUP, (UINT_PTR)pm, t.c_str());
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
static const wchar_t* actionBtnText(UINT id) { (void)id; return nullptr; }
static void drawActionBtn(const DRAWITEMSTRUCT* d) {   // neutral pill action (e.g. "Add an app…")
    HDC dc = d->hDC; RECT rc = d->rcItem;
    HBRUSH bg = CreateSolidBrush(d->CtlID == ID_SEARCH ? C_BG : C_CARD); FillRect(dc, &rc, bg); DeleteObject(bg);
    fillRound(dc, rc, P(12), C_CARD2); strokeRound(dc, rc, P(12), C_LINE, 1.0f);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, C_TEXT);
    SelectObject(dc, g_font);
    const wchar_t* t = L"Add…";
    switch (d->CtlID) {
    case ID_EXPORT: t = L"Back up…"; break;
    case ID_IMPORT: t = L"Restore…"; break;
    case ID_SEARCH: t = L"Search   Ctrl+F"; break;
    }
    if ((int)d->CtlID >= ID_DYN_BASE && (int)d->CtlID < ID_DYN_END) t = L"Rename…";
    if (actionBtnText(d->CtlID)) t = actionBtnText(d->CtlID);
    DrawTextW(dc, t, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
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
static std::vector<std::wstring> g_popItems;   // an item starting with \x01 is a group header
static std::vector<int>          g_popVals;    // value per item (-1 header); empty = the index is the value
static bool popHeader(int i) { return i >= 0 && i < (int)g_popItems.size() && !g_popItems[i].empty() && g_popItems[i][0] == L'\x01'; }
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
    case WM_MOUSEMOVE: { int i = idxAt((short)HIWORD(l)); if (popHeader(i)) i = -1; if (i != g_popHover) { g_popHover = i; InvalidateRect(h, nullptr, FALSE); } return 0; }
    case WM_LBUTTONUP: {
        int mx = (short)LOWORD(l), my = (short)HIWORD(l); RECT rc; GetClientRect(h, &rc);
        bool out = (mx < 0 || my < 0 || mx >= rc.right || my >= rc.bottom);
        if (!out && popHeader(idxAt(my))) return 0;          // a group header isn't a choice
        g_popSel = out ? -1 : idxAt(my);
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
            if (popHeader(i)) {                         // group header: small, dim, not hoverable
                SelectObject(dc, g_fontSmall); SetTextColor(dc, C_TEXT2);
                RECT hr = { P(14), y + P(6), cr.right - P(10), y + g_popItemH };
                DrawTextW(dc, g_popItems[i].c_str() + 1, -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                continue;
            }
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

// The action list, grouped. Every kButtonActions index appears once; anything a future
// append forgets to place lands in a trailing "More" group instead of vanishing.
static void actionItems() {
    static const wchar_t* names[] = { L"Mouse", L"Keys and text", L"Media and sound", L"Windows and desktops",
                                      L"Browser", L"Apps and system", L"smooly" };
    static const int groups[] = {
        -1, 0, 1, 4, 5, 64, 6,
        -2, 7, 8, 65, 2, 33, 3, 34, 35, 36, 40, 41, 51, 52, 53, 54, 47, 48, 49, 50, 10, 11, 12, 13,
        -3, 14, 15, 16, 17, 18, 19, 60, 61, 62, 63,
        -4, 20, 21, 22, 23, 24, 29, 30, 39, 42, 43, 44, 45, 46,
        -5, 25, 26, 27, 28, 37, 38,
        -6, 9, 59, 31, 32,
        -7, 58, 56, 57, 55 };
    std::vector<bool> seen(kNumButtonActions, false);
    for (int g : groups) {
        if (g < 0) { g_popItems.push_back(std::wstring(L"\x01") + names[-g - 1]); g_popVals.push_back(-1); continue; }
        if (g >= kNumButtonActions || seen[g]) continue;
        seen[g] = true; g_popItems.push_back(kButtonActions[g]); g_popVals.push_back(g);
    }
    bool more = false;
    for (int i = 0; i < kNumButtonActions; i++) if (!seen[i]) {
        if (!more) { g_popItems.push_back(L"\x01More"); g_popVals.push_back(-1); more = true; }
        g_popItems.push_back(kButtonActions[i]); g_popVals.push_back(i);
    }
}
// An Apps-list entry's choices: the three "ignore" modes (not for a mouse), one "Use
// <profile> settings" per profile, and Remove.
static const int kRuleRemove = 1000, kRuleProfile = 100;
static void appRuleItems(int i) {
    if (!isDeviceRule(g_cfg.exclude[i]))
        for (int k = 0; k < kNumExclModes; k++) { g_popItems.push_back(kExclModes[k]); g_popVals.push_back(k); }
    if (!isDeviceRule(g_cfg.exclude[i])) { g_popItems.push_back(kExclWholeName); g_popVals.push_back(kExclWholeNotch); }
    for (size_t k = 0; k < g_profiles.size(); k++) { g_popItems.push_back(L"Use " + g_profiles[k].name + L" settings"); g_popVals.push_back(kRuleProfile + (int)k); }
    g_popItems.push_back(L"Remove from list"); g_popVals.push_back(kRuleRemove);
}
static void RebuildExclusions(HWND hwnd);
static void ApplyProfileRules();
static void ApplyAppRule(HWND hwnd, int i, int val) {
    if (i < 0 || i >= (int)g_cfg.exclude.size()) return;
    {
        std::lock_guard<std::mutex> lock(g_mutex);   // the hook reads the list
        if (val == kRuleRemove) {
            g_cfg.exclude.erase(g_cfg.exclude.begin() + i);
            g_cfg.exclMode.erase(g_cfg.exclMode.begin() + i);
            if (i < (int)g_cfg.exclProf.size()) g_cfg.exclProf.erase(g_cfg.exclProf.begin() + i);
        } else if (val >= kRuleProfile) {
            g_cfg.exclMode[i] = kExclUseProfile;
            if ((int)g_cfg.exclProf.size() <= i) g_cfg.exclProf.resize(i + 1, 0);
            g_cfg.exclProf[i] = g_profiles[clampIdx(val - kRuleProfile, (int)g_profiles.size(), 0)].id;
        } else g_cfg.exclMode[i] = val;
    }
    g_exclGen.fetch_add(1);
    SaveConfig();
    RebuildExclusions(hwnd);
    ApplyProfileRules();
}

static void doDropdown(HWND hwnd, int id) {
    DdInfo d; if (!ddInfo(id, d)) return;
    const bool rule = id >= ID_EXCL_BASE && id < ID_EXCL_BASE + kMaxExclusions;
    g_popItems.clear(); g_popVals.clear(); int cur = 0;
    if (d.theme) {
        g_popItems.push_back(L"Windows Default");
        for (auto& t : scanThemes()) g_popItems.push_back(t);
        for (size_t i = 0; i < g_popItems.size(); i++)
            if (g_popItems[i] == g_cfg.theme || (g_cfg.theme.empty() && i == 0)) cur = (int)i;
    } else {
        if (rule) appRuleItems(id - ID_EXCL_BASE);
        else if (d.actions) actionItems();
        else for (int i = 0; i < d.n; i++) { g_popItems.push_back(d.opts[i]); g_popVals.push_back(i); }
        int want = *d.val;
        if (rule && want == kExclUseProfile) {
            int pid = g_cfg.exclProf[id - ID_EXCL_BASE];
            for (size_t k = 0; k < g_profiles.size(); k++) if (g_profiles[k].id == pid) want = kRuleProfile + (int)k;
        }
        for (size_t i = 0; i < g_popVals.size(); i++) if (g_popVals[i] == want) cur = (int)i;
    }
    RECT rc; GetWindowRect(GetDlgItem(hwnd, id), &rc);
    int idx = RunPopup(rc, cur);
    if (idx < 0 || idx >= (int)g_popItems.size()) return;
    if (d.theme) { std::wstring n = g_popItems[idx]; { std::lock_guard<std::mutex> lock(g_mutex); g_cfg.theme = n; } ApplyCursorTheme(n); SaveConfig(); InvalidateRect(GetDlgItem(hwnd, id), nullptr, TRUE); return; }
    int val = g_popVals[idx];
    if (val < 0) return;
    if (rule) { ApplyAppRule(hwnd, id - ID_EXCL_BASE, val); return; }
    int prev = *d.val;
    { std::lock_guard<std::mutex> lock(g_mutex); *d.val = val; }
    if (id == ID_SIZE) ApplyCursorTheme(g_cfg.theme);
    if (id == ID_SMARTSHIFT) logi::Apply();
    if (id >= ID_DYN_BASE && id < ID_DYN_END) {
        int mi = (id - ID_DYN_BASE) / DYN_STRIDE, sl = (id - ID_DYN_BASE) % DYN_STRIDE;
        if (sl < T_NUM && (val == ACT_SHORTCUT || actTakesText(val))) {
            if (val == ACT_SHORTCUT) {                               // capture the combo
                int combo = CaptureKeyCombo();
                std::lock_guard<std::mutex> lock(g_mutex);           // hook thread reads g_maps
                if (combo) g_maps[mi].key[sl] = combo; else *d.val = prev;
            } else {                                                 // prompt for the text / target / command / steps
                std::wstring cur0 = g_maps[mi].txt[sl], t;
                if (val == ACT_OPEN)       t = InputText(L"Open program or URL", cur0, L"Program, file, folder or URL (quote a path to add arguments):");
                else if (val == ACT_RUN)   t = InputText(L"Run command", cur0, L"Command line (runs through cmd.exe with no window):");
                else if (val == ACT_MACRO) t = InputText(L"Macro", cur0, L"Steps, comma-separated:  ctrl+c, wait 100, alt+tab, ctrl+v, \"text\"");
                else                       t = InputText(L"Type text", cur0);
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!t.empty()) g_maps[mi].txt[sl] = t; else *d.val = prev;
            }
        }
        if (sl == SL_SCROLL || sl == SL_DRAG) {                      // their extra rows appear / disappear
            if (sl == SL_DRAG && (val == 7 || val == 14)) {          // switched to Gesture / Shapes: seed sensible defaults
                std::lock_guard<std::mutex> lock(g_mutex);
                BtnMap& m = g_maps[mi];
                if (!m.act[T_GU] && !m.act[T_GD] && !m.act[T_GL] && !m.act[T_GR]) {
                    m.act[T_GU] = 20; m.act[T_GD] = 21; m.act[T_GL] = 4; m.act[T_GR] = 5;   // Task View / Show desktop / Back / Forward
                }
            }
            if (sl == SL_SCROLL && val == 10) {                      // custom: start from undo / redo
                std::lock_guard<std::mutex> lock(g_mutex);
                BtnMap& m = g_maps[mi];
                if (!m.act[T_SUP] && !m.act[T_SDN]) { m.act[T_SUP] = 34; m.act[T_SDN] = 35; }
            }
            SaveConfig(); RebuildButtons(hwnd); return;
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
static int g_flashRow = -1;          // g_rows index highlighted by a search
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
        int ctlW = r.kind == 0 ? P(46) : r.kind == 1 ? P(194) : (r.kind == 5 || r.kind == 8) ? P(120) : P(250);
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
    if (g_flashRow >= 0 && g_flashRow < (int)g_rows.size() && g_rows[g_flashRow].page == g_page) {   // search hit
        const UiRow& fr2 = g_rows[g_flashRow];
        RECT hr = { cardL + P(4), fr2.top + P(3), cardR - P(4), fr2.top + fr2.h - P(3) };
        strokeRound(dc, hr, P(10), C_ACCENT, 2.0f);
    }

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
    // Say what smooly is doing for the app in front: paused, ignoring it, or which profile.
    std::wstring t = L"smooly";
    if (!g_cfg.enabled) t += L" (paused)";
    else if (g_fgFlags == 3 && !g_fgExe.empty()) t += L": ignoring " + g_fgExe;
    else if (g_fgFlags == 1 && !g_fgExe.empty()) t += L": native wheel in " + g_fgExe;
    else if (g_fgFlags == 2 && !g_fgExe.empty()) t += L": native buttons in " + g_fgExe;
    else if (g_activeProf > 0 && g_activeProf < (int)g_profiles.size()) t += L": " + g_profiles[g_activeProf].name + L" profile";
    lstrcpynW(g_nid.szTip, t.c_str(), (int)(sizeof(g_nid.szTip) / sizeof(wchar_t)));
    g_nid.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
}

// Windows' pointer settings, with the custom curve in mind: the curve needs Windows at
// 1:1 (speed 10, no "enhance pointer precision") so it sees the mouse's own counts. Only
// touches what the settings ask for, or what the curve changed before.
static void ApplyPointerAll() {
    if (g_cfg.curve && g_cfg.enabled) { ApplyPointerSpeed(10); ApplyNoAccel(true); g_curveApplied = true; return; }
    if (g_curveApplied || g_cfg.pointerSpeed > 0) ApplyPointerSpeed(g_cfg.pointerSpeed > 0 ? g_cfg.pointerSpeed : g_sysSpeed);
    if (g_curveApplied || g_cfg.noAccel) ApplyNoAccel(g_cfg.noAccel != 0);
    g_curveApplied = false;
}

// Master switch: the tray's Enabled, the General page toggle and Ctrl+Alt+Shift+S.
static void SetMaster(HWND hwnd, bool on) {
    { std::lock_guard<std::mutex> lock(g_mutex); g_cfg.enabled = on ? 1 : 0; }
    if (!on) {                                   // let go of anything mid-flight
        g_autoClickLatch.store(false);
        PostThreadMessageW(g_hookTid, WM_HOOK_RESET, 0, 0);
        std::lock_guard<std::mutex> lock(g_mutex);
        g_axV.rem = g_axV.vel = g_axV.cruise = 0.0;
        g_axH.rem = g_axH.vel = g_axH.cruise = 0.0;
    }
    if (HWND tw = GetDlgItem(hwnd, ID_MASTER)) { InvalidateRect(tw, nullptr, FALSE); UpdateWindow(tw); }
    if (g_cfg.curve || g_curveApplied) ApplyPointerAll();   // paused: Windows' own pointer feel comes back
    UpdateTrayTip();
    SaveConfig();
}

// Re-establish everything Windows may have reset behind our back.
static void Recover(bool session) {
    PostThreadMessageW(g_hookTid, WM_HOOK_RESET, 0, 0);
    PostThreadMessageW(g_hookTid, WM_HOOK_REHOOK, 0, 0);
    if ((!g_cfg.theme.empty() && g_cfg.theme != L"Windows Default") || g_cfg.size != 1)
        ApplyCursorTheme(g_cfg.theme);
    if (session) ApplyPointerAll();
    logi::Rescan();                              // a mouse that slept forgot what we diverted
    Shell_NotifyIconW(NIM_ADD, &g_nid);          // explorer may have restarted while we slept
    UpdateTrayTip();
}

static void AddExclusion(HWND hwnd, const std::wstring& nm, int mode = 0) {
    if (nm.empty()) return;
    for (auto& e : g_cfg.exclude) if (_wcsicmp(e.c_str(), nm.c_str()) == 0) return;
    if ((int)g_cfg.exclude.size() >= kMaxExclusions) return;
    { std::lock_guard<std::mutex> lock(g_mutex);                                   // hook reads this
      g_cfg.exclude.push_back(nm); g_cfg.exclMode.push_back(mode);
      g_cfg.exclProf.resize(g_cfg.exclude.size(), 0); }
    g_exclGen.fetch_add(1); RefreshExcluded(); RebuildExclusions(hwnd); SaveConfig();
    UpdateTrayTip();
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
    if (!CopyFileW(cfgPath().c_str(), file, FALSE)) {
        MessageBoxW(hwnd, L"Couldn't write the backup file.", L"smooly", MB_ICONWARNING);
        return;
    }
    // Each extra profile travels next to the backup as <name>-profile-<id>.ini.
    std::wstring base = file; size_t dot = base.find_last_of(L'.'); if (dot != std::wstring::npos) base = base.substr(0, dot);
    for (size_t i = 1; i < g_profiles.size(); i++) {
        wchar_t suf[32]; wsprintfW(suf, L"-profile-%d.ini", g_profiles[i].id);
        CopyFileW(profPath(g_profiles[i].id).c_str(), (base + suf).c_str(), FALSE);
    }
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
    {   // profiles saved next to the backup (see ExportSettings)
        std::wstring base = file; size_t dot = base.find_last_of(L'.'); if (dot != std::wstring::npos) base = base.substr(0, dot);
        int np = GetPrivateProfileIntW(L"profiles", L"count", 0, file);
        for (int i = 0; i < np; i++) {
            wchar_t k[16]; wsprintfW(k, L"id%d", i);
            int id = GetPrivateProfileIntW(L"profiles", k, 0, file);
            wchar_t suf[32]; wsprintfW(suf, L"-profile-%d.ini", id);
            if (id > 0) CopyFileW((base + suf).c_str(), profPath(id).c_str(), FALSE);
        }
    }
    { std::lock_guard<std::mutex> lock(g_mutex); LoadConfig(); }
    RestoreCursors();
    if ((!g_cfg.theme.empty() && g_cfg.theme != L"Windows Default") || g_cfg.size != 1) ApplyCursorTheme(g_cfg.theme);
    ApplyPointerAll();
    RefreshExcluded();
    // Rebuild every control: the button list, exclusions and every value changed.
    for (auto& r : g_rows) DestroyWindow(r.ctrl);
    g_rows.clear(); g_selBtn = 0;
    int page = g_page;
    g_editProf = 0; g_pinProf = -1;
    BuildControls(hwnd);
    ShowPage(page);
    UpdateTrayTip();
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
    const int pad = P(14);
    if (g_ovlMode == 1) {
        if (pts.size() < 2) return;
        bb = { pts[0].x, pts[0].y, pts[0].x, pts[0].y };
        for (auto& p : pts) { if (p.x < bb.left) bb.left = p.x; if (p.x > bb.right) bb.right = p.x; if (p.y < bb.top) bb.top = p.y; if (p.y > bb.bottom) bb.bottom = p.y; }
    } else if (g_ovlMode == 2) {
        int x = g_ovlX.load(), y = g_ovlY.load(); bb = { x, y, x, y };
    } else if (g_ovlMode == 3) {
        bb = { g_ringAt.x, g_ringAt.y, g_ringAt.x, g_ringAt.y };
    } else return;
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
static int          g_balloonKind = 0;   // 0 plain · 1 offer to ignore g_balloonExe
static std::wstring g_balloonExe;
static void ShowBalloon(const std::wstring& text, int kind = 0) {
    g_balloonKind = kind;
    NOTIFYICONDATAW n = g_nid;
    n.uFlags = NIF_INFO;
    lstrcpynW(n.szInfo, text.c_str(), (int)(sizeof(n.szInfo) / sizeof(wchar_t)));
    lstrcpynW(n.szInfoTitle, L"smooly", (int)(sizeof(n.szInfoTitle) / sizeof(wchar_t)));
    n.dwInfoFlags = NIIF_NONE | NIIF_NOSOUND;
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

// An app that moves a full notch per wheel message: offer "Scroll in whole notches", once.
// `pattern` is the rule to add, `lead` starts the sentence ("Notepad++ moves").
static void SuggestWhole(const std::wstring& pattern, const std::wstring& lead) {
    for (auto& e : g_cfg.exclude) if (!_wcsicmp(e.c_str(), pattern.c_str())) return;
    std::wstring p = cfgPath(), key = L"whole " + pattern;
    if (GetPrivateProfileIntW(L"suggested", key.c_str(), 0, p.c_str())) return;
    WritePrivateProfileStringW(L"suggested", key.c_str(), L"1", p.c_str());
    g_balloonExe = pattern;
    ShowBalloon(lead + L" a full notch for every wheel message, so smooth scrolling overshoots. Click here to scroll it in whole notches.", 2);
}

// Known apps with their own wheel and middle-button handling (CAD, 3D): offered as an
// exclusion the first time each comes to the front, once. Old Java and VB6 windows get
// the whole-notch offer instead.
static void SuggestConflict(const std::wstring& exe, const wchar_t* cls) {
    if (cls && (!lstrcmpW(cls, L"SunAwtFrame") || !lstrcmpW(cls, L"SunAwtDialog"))) {
        AppId id; id.exe = exe; id.cls = cls;
        if (ruleIndexFor(id) < 0) SuggestWhole(L"class:SunAwtFrame", L"Java apps move");
        return;
    }
    if (cls && (!wcsncmp(cls, L"ThunderRT6", 10) || !lstrcmpW(cls, L"ThunderFormDC"))) {
        AppId id; id.exe = exe; id.cls = cls;
        if (ruleIndexFor(id) < 0) SuggestWhole(exe, exe + L" (Visual Basic 6) moves");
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
        if (ruleIndexFor(id) >= 0) return;                         // already on the list
        std::wstring p = cfgPath();
        if (GetPrivateProfileIntW(L"suggested", exe.c_str(), 0, p.c_str())) return;
        WritePrivateProfileStringW(L"suggested", exe.c_str(), L"1", p.c_str());
        g_balloonExe = exe;
        ShowBalloon(std::wstring(a.name) + L" handles the wheel and middle button itself. Click here to have smooly ignore it.", 1);
        return;
    }
}

// Other mouse software smoothing or remapping the same input makes everything happen
// twice. Look for the usual suspects a little after launch and every half hour; warn
// once per program.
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
    PROCESSENTRY32W pe = { sizeof(pe) };
    std::wstring p = cfgPath(), found;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && found.empty(); ok = Process32NextW(snap, &pe))
        for (auto& s2 : kSoft)
            if (!_wcsicmp(pe.szExeFile, s2.exe) && !GetPrivateProfileIntW(L"warned", s2.name, 0, p.c_str())) {
                WritePrivateProfileStringW(L"warned", s2.name, L"1", p.c_str());
                found = s2.name;
                break;
            }
    CloseHandle(snap);
    if (!found.empty())
        ShowBalloon(found + L" is running. If it also smooths scrolling or remaps buttons, turn that off there so the two don't stack.");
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
static int g_devProf = -1;           // profile the mouse in use asks for (-1 none)
static void RebuildAll(HWND hwnd) {
    int page = g_page, sy = g_scrollY;
    for (auto& r : g_rows) DestroyWindow(r.ctrl);
    g_rows.clear();
    if (g_selBtn >= (int)g_maps.size()) g_selBtn = 0;
    BuildControls(hwnd);
    ShowPage(page);
    if (sy) { g_scrollY = sy > g_scrollMax ? g_scrollMax : sy; relayout(hwnd); }
}
// Swap the live settings for profile k. Never while a button is held: the press is
// halfway through a map that would vanish under it, so retry once it's let go.
static void ActivateProfile(int k) {
    if (k < 0 || k >= (int)g_profiles.size()) k = 0;
    if (k == g_activeProf) return;
    if (g_pBtn.load()) { SetTimer(g_wnd, TIMER_PROFILE, 150, nullptr); return; }
    int oldSpeed = g_cfg.pointerSpeed, oldNoAccel = g_cfg.noAccel, oldCurve = g_cfg.curve;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_profiles[g_activeProf].cfg = g_cfg;
        g_profiles[g_activeProf].maps = g_maps;
        Config globals = g_cfg;
        g_cfg = g_profiles[k].cfg; copyGlobals(g_cfg, globals);
        g_maps = g_profiles[k].maps;
        g_activeProf = k;
        stopAxis(g_axV); stopAxis(g_axH);
    }
    if (g_cfg.pointerSpeed != oldSpeed || g_cfg.noAccel != oldNoAccel || g_cfg.curve != oldCurve) ApplyPointerAll();
    if (g_wnd && IsWindowVisible(g_wnd)) RedrawWindow(g_wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    UpdateTrayTip();
}
static bool settingsInFront() {
    HWND fg = GetForegroundWindow(); DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    return fg && pid == GetCurrentProcessId() && IsWindowVisible(g_wnd);
}
// Which profile should be live: a tray pin, else the settings window's own choice while
// it is in front, else the app in front's rule, else the mouse in use, else Main.
static void ApplyProfileRules() {
    int want = 0;
    if (g_pinProf >= 0) want = g_pinProf;
    else if (settingsInFront()) want = g_editProf;
    else if (g_fgProf >= 0) want = g_fgProf;
    else if (g_devProf >= 0) want = g_devProf;
    ActivateProfile(want);
    UpdateTrayTip();
}
static void EditProfile(HWND hwnd, int k) {
    g_editProf = clampIdx(k, (int)g_profiles.size(), 0);
    ActivateProfile(g_editProf);
    if (g_activeProf == g_editProf) RebuildAll(hwnd);
}
static void ProfileMenu(HWND hwnd) {
    g_popItems.clear(); g_popVals.clear();
    for (size_t k = 0; k < g_profiles.size(); k++) { g_popItems.push_back(g_profiles[k].name); g_popVals.push_back((int)k); }
    if ((int)g_profiles.size() < kMaxProfiles) { g_popItems.push_back(L"New profile…"); g_popVals.push_back(1000); }
    if (g_editProf > 0) {
        g_popItems.push_back(L"Rename this profile…"); g_popVals.push_back(1001);
        g_popItems.push_back(L"Delete this profile");  g_popVals.push_back(1002);
    }
    RECT rc; GetWindowRect(GetDlgItem(hwnd, ID_PROFILE), &rc);
    int i = RunPopup(rc, g_editProf);
    if (i < 0 || i >= (int)g_popVals.size()) return;
    int v = g_popVals[i];
    if (v < 1000) { if (v != g_editProf) EditProfile(hwnd, v); return; }
    if (v == 1000) {                                         // new: a copy of the one shown now
        std::wstring nm = InputText(L"New profile", L"", L"Name (it starts as a copy of the one shown now):");
        if (nm.empty()) return;
        SaveConfig();
        Profile np; np.id = g_nextProfId++; np.name = nm;
        np.cfg = g_profiles[g_activeProf].cfg; np.maps = g_profiles[g_activeProf].maps;
        g_profiles.push_back(np);
        SaveProfile(profPath(np.id), np.cfg, np.maps);
        SaveConfig();
        EditProfile(hwnd, (int)g_profiles.size() - 1);
        ShowBalloon(L"Profile \"" + nm + L"\" created. Pick it for an app or a mouse under Apps and mice.");
        return;
    }
    if (v == 1001) {
        std::wstring nm = InputText(L"Rename profile", g_profiles[g_editProf].name, L"Name:");
        if (nm.empty()) return;
        g_profiles[g_editProf].name = nm; SaveConfig(); RebuildAll(hwnd);
        return;
    }
    if (v == 1002) {
        std::wstring q = L"Delete the profile \"" + g_profiles[g_editProf].name + L"\"? Apps using it go back to Main.";
        if (MessageBoxW(hwnd, q.c_str(), L"smooly", MB_OKCANCEL | MB_ICONWARNING) != IDOK) return;
        int k = g_editProf, id = g_profiles[k].id;
        g_editProf = 0; g_pinProf = -1;
        ActivateProfile(0);
        if (g_activeProf != 0) return;                       // a button is held: try again after
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            for (size_t i2 = 0; i2 < g_cfg.exclProf.size(); i2++) if (g_cfg.exclProf[i2] == id) g_cfg.exclProf[i2] = 0;
            g_profiles.erase(g_profiles.begin() + k);
        }
        DeleteFileW(profPath(id).c_str());
        SaveConfig(); RebuildAll(hwnd);
    }
}

// ---- mice ----------------------------------------------------------------------
// Device rules need to know which mouse moved last: Raw Input reports the device handle
// of every move. Only registered while a device rule exists, since it wakes the GUI
// thread for every mouse report.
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
static void UpdateRawMice() {
    bool want = false;
    for (auto& e : g_cfg.exclude) if (isDeviceRule(e)) want = true;
    if (want == g_rawMice) return;
    RAWINPUTDEVICE rid = {};
    rid.usUsagePage = 0x01; rid.usUsage = 0x02;   // generic desktop / mouse
    rid.dwFlags = want ? RIDEV_INPUTSINK : RIDEV_REMOVE;
    rid.hwndTarget = want ? g_wnd : nullptr;
    if (RegisterRawInputDevices(&rid, 1, sizeof(rid))) g_rawMice = want;
    if (!want) g_devProf = -1;
}
static void OnMouseDevice(HANDLE dev) {
    static HANDLE last = nullptr;
    if (dev == last) return;
    last = dev;
    std::wstring vp = dev ? vidPidOf(rawDevicePath(dev)) : L"";
    int want = -1;
    for (size_t i = 0; i < g_cfg.exclude.size() && !vp.empty(); i++) {
        const std::wstring& e = g_cfg.exclude[i];
        if (!isDeviceRule(e) || _wcsicmp(e.c_str() + 7, vp.c_str())) continue;
        int pid = i < g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0;
        for (size_t k = 0; k < g_profiles.size(); k++) if (g_profiles[k].id == pid) want = (int)k;
        break;
    }
    if (want != g_devProf) { g_devProf = want; ApplyProfileRules(); }
}
// The connected mice as "Name (VID_xxxx&PID_xxxx)", one per device.
static std::vector<std::pair<std::wstring, std::wstring>> ConnectedMice() {
    std::vector<std::pair<std::wstring, std::wstring>> out;
    UINT n = 0; GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST));
    std::vector<RAWINPUTDEVICELIST> list(n);
    if (!n || GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1) return out;
    typedef BOOLEAN (WINAPI *ProdFn)(HANDLE, PVOID, ULONG);
    static HMODULE hid = LoadLibraryW(L"hid.dll");
    ProdFn prod = hid ? (ProdFn)GetProcAddress(hid, "HidD_GetProductString") : nullptr;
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

// ---------------------------------------------------------------- search
static const wchar_t* pageNameOf(int p) { return (p >= 0 && p < kNumPages) ? kPageNames[p] : L""; }
static void GoToRow(HWND hwnd, int ri) {
    const UiRow& r = g_rows[ri];
    ShowPage(r.page);
    int want = r.top - P(CONTENT_TOP) - P(60);
    if (want < 0) want = 0; if (want > g_scrollMax) want = g_scrollMax;
    if (want != g_scrollY) { g_scrollY = want; relayout(hwnd); }
    g_flashRow = ri;
    InvalidateRect(hwnd, nullptr, TRUE);
    SetTimer(hwnd, TIMER_FLASH, 1800, nullptr);
}
static void DoSearch(HWND hwnd) {
    std::wstring q = InputText(L"Find a setting", L"", L"A word from a setting's name or description:");
    if (q.empty()) return;
    for (auto& c : q) c = (wchar_t)towlower(c);
    std::vector<int> hits;
    for (size_t i = 0; i < g_rows.size(); i++) {
        const UiRow& r = g_rows[i];
        if (r.kind == 4 || r.kind == 6 || r.kind == 7 || r.label.empty()) continue;
        std::wstring t = r.label + L" " + r.desc;
        for (auto& c : t) c = (wchar_t)towlower(c);
        if (t.find(q) != std::wstring::npos) hits.push_back((int)i);
    }
    if (hits.empty()) { MessageBoxW(hwnd, L"No setting matches that.", L"smooly", MB_ICONINFORMATION); return; }
    if (hits.size() == 1) { GoToRow(hwnd, hits[0]); return; }
    g_popItems.clear(); g_popVals.clear();
    for (int h : hits) { g_popItems.push_back(g_rows[h].label + L"  ·  " + pageNameOf(g_rows[h].page)); g_popVals.push_back(h); }
    RECT rc; GetWindowRect(GetDlgItem(hwnd, ID_SEARCH), &rc);
    rc.left = rc.right - P(320);
    int i = RunPopup(rc, 0);
    if (i >= 0 && i < (int)hits.size()) GoToRow(hwnd, hits[i]);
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
        g_wnd = hwnd;               // ShowPage sizes the window through g_wnd: set it before the first page
        BuildControls(hwnd);
        ShowPage(0);
        { HWND sb = makeOwnerBtn(hwnd, ID_SEARCH, P(WIN_W - 28) - P(140), P(22), P(140), P(32)); ShowWindow(sb, SW_SHOW); }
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
        if (di->CtlID == ID_SEARCH) { drawActionBtn(di); return TRUE; }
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

    case WM_MOUSEHWHEEL:  // a tilt over the capture box registers it (wheel messages go to the focus window)
        if (g_page == 2) if (HWND c = GetDlgItem(hwnd, ID_CAPTURE)) {
            POINT pt; GetCursorPos(&pt); RECT rc; GetWindowRect(c, &rc);
            if (PtInRect(&rc, pt)) SendMessageW(c, WM_MOUSEHWHEEL, wParam, lParam);
        }
        return 0;
    case WM_MOUSEWHEEL:   // only does anything when the page couldn't fit the monitor
        scrollContent(hwnd, -((short)HIWORD(wParam) / WHEEL_DELTA) * P(ROW_H));
        return 0;

    case WM_HSCROLL: {
        SliderDef sd;
        if (lParam && sliderDef(GetDlgCtrlID((HWND)lParam), sd)) {
            int pos = (short)HIWORD(wParam);
            { std::lock_guard<std::mutex> lock(g_mutex); *sd.val = pos; }   // applies live: the hook reads it
            if (sd.id == ID_PSPEED && !g_curveApplied) ApplyPointerSpeed(pos); // live preview while dragging
            if (LOWORD(wParam) == SB_THUMBPOSITION) SaveConfig();             // persist once, on release
        }
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam), code = HIWORD(wParam);
        if (id == IDM_OPEN)   { ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd); return 0; }
        if (id == IDM_QUIT)   { DestroyWindow(hwnd); return 0; }
        if (id == IDM_IGNORE) { AddExclusion(hwnd, g_lastAppExe); return 0; }
        if (id == IDM_TOGGLE) { SetMaster(hwnd, !g_cfg.enabled); return 0; }
        if (id == IDM_PROF_AUTO) { g_pinProf = -1; ApplyProfileRules(); return 0; }
        if (id >= IDM_PROF_BASE && id < IDM_PROF_BASE + kMaxProfiles) {
            g_pinProf = id - IDM_PROF_BASE; if (g_pinProf >= (int)g_profiles.size()) g_pinProf = -1;
            ApplyProfileRules(); return 0;
        }
        if (id == ID_SEARCH) { DoSearch(hwnd); return 0; }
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
        if (id == ID_PROFILE) { ProfileMenu(hwnd); return 0; }
        if (id == ID_EXCL_RULE) {                                // class: / title: / path rule
            std::wstring t = InputText(L"Add a window rule", L"",
                                       L"class:Name, title:*words*, or a full path (* and ? work):");
            if (!t.empty()) AddExclusion(hwnd, t);
            return 0;
        }
        if (id == ID_EXCL_DEV) {                                 // a mouse: switches profile while in use
            auto mice = ConnectedMice();
            if (mice.empty()) { MessageBoxW(hwnd, L"No mouse with a hardware ID was found.", L"smooly", MB_ICONINFORMATION); return 0; }
            g_popItems.clear(); g_popVals.clear();
            for (auto& mm : mice) g_popItems.push_back(mm.first);
            RECT rc; GetWindowRect(GetDlgItem(hwnd, id), &rc);
            int i = RunPopup(rc, -1);
            if (i >= 0 && i < (int)mice.size()) AddExclusion(hwnd, L"device:" + mice[i].second, kExclUseProfile);
            return 0;
        }
        if (id == ID_EXPORT) { ExportSettings(hwnd); return 0; }
        if (id == ID_IMPORT) { ImportSettings(hwnd); return 0; }
        if (id >= ID_SEL_BASE && id < ID_SEL_BASE + 100) {       // pick which button to show
            int mi = id - ID_SEL_BASE;
            if (mi >= 0 && mi < (int)g_maps.size() && mi != g_selBtn) { g_selBtn = mi; RebuildButtons(hwnd); }
            return 0;
        }
        if (id >= ID_DYN_BASE && id < ID_DYN_END && (id - ID_DYN_BASE) % DYN_STRIDE == SL_RENAME) {   // name a button
            int mi = (id - ID_DYN_BASE) / DYN_STRIDE;
            if (mi < (int)g_maps.size()) {
                std::wstring t = InputText(L"Name this button", btnPillName(g_maps[mi]), L"Shown on its tab (empty = the default name):");
                if (g_inputState == 1 && t != btnPillName(g_maps[mi])) {
                    { std::lock_guard<std::mutex> lock(g_mutex); g_maps[mi].name = t; }
                    SaveConfig(); RebuildButtons(hwnd);
                }
            }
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
            if (id == ID_NOACCEL || id == ID_CURVE) ApplyPointerAll();
            if (id == ID_LOGI) logi::Rescan();
            if (id == ID_STARTUP) SetStartup(*v);
            if (id == ID_MASTER)  { SetMaster(hwnd, *v != 0); return 0; }
            if (id == ID_ONLYLISTED) { g_exclGen.fetch_add(1); RefreshExcluded(); UpdateTrayTip(); }
            SaveConfig();
            return 0;
        }
        DdInfo dd; if (ddInfo(id, dd)) doDropdown(hwnd, id);
        return 0;
    }

    case WM_APP + 2: {   // capture box registered a button (wParam = button | mods<<4 | with<<8)
        int code = (int)wParam, btn = code & 15, mods = (code >> 4) & 15, with = (code >> 8) & 15;
        if (btn < 1 || btn > 9) return 0;
        if (btn == 1 && !mods && !with) {     // a plain left click stays native, always
            Notify(L"The left button can only be added with a modifier or another button held");
            return 0;
        }
        for (size_t i = 0; i < g_maps.size(); i++)
            if (g_maps[i].button == btn && g_maps[i].mods == mods && g_maps[i].with == with) {
                if ((int)i != g_selBtn) { g_selBtn = (int)i; RebuildButtons(hwnd); }   // already there: show it
                return 0;
            }
        if ((int)g_maps.size() >= kMaxMaps) { Notify(L"That's the most buttons smooly can hold"); return 0; }
        BtnMap nm{ btn }; nm.mods = mods; nm.with = with;
        { std::lock_guard<std::mutex> lock(g_mutex); g_maps.push_back(nm); }     // hook thread reads g_maps
        g_selBtn = (int)g_maps.size() - 1; RebuildButtons(hwnd); SaveConfig();
        return 0;
    }
    case WM_APP_HIDCAP: {   // a Logitech button went down: add it if it was pressed over the capture box
        POINT pt; GetCursorPos(&pt);
        HWND cap = GetDlgItem(hwnd, ID_CAPTURE);
        if (cap && IsWindowVisible(cap) && WindowFromPoint(pt) == cap)
            SendMessageW(hwnd, WM_APP + 2, captureCode((int)wParam), 0);
        return 0;
    }
    case WM_APP_WHOLE: {    // the scroll bar shows an app jumping a notch per message
        HWND root = (HWND)lParam;
        if (!IsWindow(root)) return 0;
        AppId a = appIdOf(root);
        if (!a.exe.empty() && ruleIndexFor(a) < 0) SuggestWhole(a.exe, a.exe + L" moves");
        return 0;
    }
    case WM_APP_LOGI: {     // first time a Logitech mouse's thumb button shows up: say where to map it
        std::wstring* n = (std::wstring*)lParam;
        std::wstring p = cfgPath(), key = L"seen " + *n;
        if (!GetPrivateProfileIntW(L"logitech", key.c_str(), 0, p.c_str())) {
            WritePrivateProfileStringW(L"logitech", key.c_str(), L"1", p.c_str());
            ShowBalloon(*n + L": the thumb button can be mapped now. Open Buttons and press it over the box at the top.");
        }
        delete n;
        return 0;
    }
    case WM_SHOWWINDOW: {   // the wheel-mode button is only taken over while it could be added
        bool want = wParam && g_page == 2;
        if (want != g_capMode.exchange(want)) logi::Apply();
        break;
    }
    case WM_DEVICECHANGE:   // a mouse came or went: look again once the burst of changes is over
        SetTimer(hwnd, TIMER_LOGI, 1500, nullptr);
        break;
    case WM_ACTIVATE:    // the settings window shows (and edits) its chosen profile while in front
        if (LOWORD(wParam) != WA_INACTIVE) ApplyProfileRules();
        break;
    case WM_TIMER:
        switch (wParam) {
        case TIMER_PROFILE: KillTimer(hwnd, TIMER_PROFILE); ApplyProfileRules(); return 0;
        case TIMER_RING:
            if (g_ovlMode != 3 || ++g_ringFrame > 8) { KillTimer(hwnd, TIMER_RING); if (g_ovlMode == 3) ovlHide(); }
            else ovlRender();
            return 0;
        case TIMER_WATCH: if (g_cfg.enabled) WatchHook(); return 0;
        case TIMER_COEXIST: SetTimer(hwnd, TIMER_COEXIST, 30 * 60 * 1000, nullptr); CheckCoexistence(); return 0;
        case TIMER_FLASH: KillTimer(hwnd, TIMER_FLASH); g_flashRow = -1; InvalidateRect(hwnd, nullptr, TRUE); return 0;
        case TIMER_LOGI:  KillTimer(hwnd, TIMER_LOGI); logi::Rescan(); return 0;
        }
        break;
    case WM_APP_OVERLAY: OnOverlay(hwnd, (int)wParam); return 0;
    case WM_APP_NOTIFY: {
        std::wstring* t = (std::wstring*)lParam;
        if (t) { ShowBalloon(*t); delete t; }
        return 0;
    }
    case WM_APP_SPEEDCYC: {   // "Cycle pointer speed": step through five speeds
        static const int lv[5] = { 4, 7, 10, 13, 16 };
        int cur = g_cfg.pointerSpeed > 0 ? g_cfg.pointerSpeed : g_sysSpeed, next = lv[0];
        for (int v : lv) if (v > cur) { next = v; break; }
        { std::lock_guard<std::mutex> lock(g_mutex); g_cfg.pointerSpeed = next; }
        ApplyPointerSpeed(next); SaveConfig();
        if (HWND sl = GetDlgItem(hwnd, ID_PSPEED)) { SetWindowLongPtrW(sl, GWLP_USERDATA, next); InvalidateRect(sl, nullptr, FALSE); }
        ShowBalloon(L"Pointer speed " + std::to_wstring(next) + L" of 20");
        return 0;
    }
    case WM_APP_SEEN:    // live tester
        if (g_page == 2) if (HWND c = GetDlgItem(hwnd, ID_CAPTURE)) InvalidateRect(c, nullptr, FALSE);
        return 0;

    case WM_TRAY:
        if (LOWORD(lParam) == NIN_BALLOONUSERCLICK) {
            if (g_balloonKind == 1 && !g_balloonExe.empty()) AddExclusion(hwnd, g_balloonExe);
            if (g_balloonKind == 2 && !g_balloonExe.empty()) AddExclusion(hwnd, g_balloonExe, kExclWholeNotch);
            g_balloonKind = 0;
            return 0;
        }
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

    case WM_INPUT: {               // touchpad report (pass its scrolling through) or a mouse report (device rules)
        RAWINPUTHEADER hdr = {}; UINT sz = sizeof(hdr);
        if (GetRawInputData((HRAWINPUT)lParam, RID_HEADER, &hdr, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1
            && hdr.dwType == RIM_TYPEMOUSE) OnMouseDevice(hdr.hDevice);
        else g_touchpadUntil.store(nowTicks() + (LONGLONG)kTouchpadWindowMs * g_qpcFreq / 1000);
        return DefWindowProcW(hwnd, msg, wParam, lParam);   // must clean up the raw-input buffer
    }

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
    if (int sp = g_precToggleSaved.load()) SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)sp, 0);
    if (g_appSwAlt) SendKey(VK_MENU, true);
    if (g_curveApplied) {                        // the curve set Windows to 1:1: give its own feel back
        SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)g_sysSpeed, 0);
        SystemParametersInfoW(SPI_SETMOUSE, 0, g_origMouse, 0);
    }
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
    if (g_cfg.startup) SyncStartup();      // keep the registry pointing at a copy that exists
    RestoreCursors();                      // clear any leftover big cursor from a prior hard-kill
    if ((!g_cfg.theme.empty() && g_cfg.theme != L"Windows Default") || g_cfg.size != 1)
        ApplyCursorTheme(g_cfg.theme);     // re-assert theme + size (also fixes paths if exe moved)
    ApplyPointerAll();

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

    WNDCLASSW oc = {};
    oc.lpfnWndProc   = OverlayProc;
    oc.hInstance     = hInst;
    oc.lpszClassName = L"SmoolyOverlay";
    RegisterClassW(&oc);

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
    if (g_firstRun)
        ShowBalloon(L"smooly lives here in the tray. Ctrl+Alt+S opens settings, Ctrl+Alt+Shift+S pauses everything.");
    UpdateRawMice();
    SetTimer(g_wnd, TIMER_WATCH, 3000, nullptr);
    SetTimer(g_wnd, TIMER_COEXIST, 20000, nullptr);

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
    g_curEv = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::thread curTh(CursorThread);             // places the pointer for the custom curve

    logi::g_hooks.button = [](int b, bool down) {
        if (g_hookTid) PostThreadMessageW(g_hookTid, WM_HOOK_HIDBTN, (WPARAM)b, down ? 1 : 0);
        if (down && g_wnd) PostMessageW(g_wnd, WM_APP_HIDCAP, (WPARAM)b, 0);
    };
    logi::g_hooks.wantModeButton = []() -> bool {
        if (g_capMode.load()) return true;
        std::lock_guard<std::mutex> lock(g_mutex);
        for (auto& m : g_maps) if (m.button == 9) return true;
        return false;
    };
    logi::g_hooks.smartShift = []() -> int { return g_cfg.smartShift; };
    logi::g_hooks.enabled = []() -> bool { return g_cfg.logi != 0; };
    logi::g_hooks.found = [](const std::wstring& n) { if (g_wnd) PostMessageW(g_wnd, WM_APP_LOGI, 0, (LPARAM)new std::wstring(n)); };
    logi::Start();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {   // GUI only — input runs on HookThread
        if (msg.message == WM_KEYDOWN && msg.wParam == 'F' && (GetKeyState(VK_CONTROL) & 0x8000)
            && (msg.hwnd == g_wnd || IsChild(g_wnd, msg.hwnd))) { DoSearch(g_wnd); continue; }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    if (g_fgHook) UnhookWinEvent(g_fgHook);
    g_running.store(false);
    SetEvent(g_wake);                            // unpark the anim thread so it can exit
    PostThreadMessageW(g_hookTid, WM_QUIT, 0, 0);
    anim.join();
    SetEvent(g_curEv); curTh.join();
    logi::Stop();                                // hand the thumb / wheel-mode buttons back to the mouse
    if (g_curveApplied) { int c = g_cfg.curve; g_cfg.curve = 0; ApplyPointerAll(); g_cfg.curve = c; }
    hookTh.join();
    Gdiplus::GdiplusShutdown(g_gdiplus);
    return 0;
}
