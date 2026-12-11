// config.h — tunables + persisted settings for smooly.
#pragma once
#include <string>
#include <vector>

struct Config {
    int enabled      = 1;   // master on/off: off = every hook path passes input through untouched
    int scrollOn     = 1;   // smooth scrolling on/off (Scrolling page); buttons keep working when off
    int smoothness   = 3;   // 0=Off 1=Low 2=Medium 3=High 4=Very High 5=Buttery
    int speed        = 1;   // 0=Low 1=Medium 2=High 3=Very High 4=Max (distance per notch)
    int accel        = 2;   // 0=Off 1=Low 2=Medium 3=High   (builds with sustained scrolling)
    int reverse      = 0;   // natural (reversed) vertical direction
    int reverseH     = 0;   // reverse the horizontal (tilt / thumb wheel) direction on its own
    int tilt         = 0;   // tilt / thumb wheel: index into kTiltActions
    int horizontal   = 1;   // smooth the horizontal (tilt) wheel too
    int shiftHoriz   = 1;   // Shift + vertical wheel scrolls horizontally
    int hspeed       = 1;   // horizontal scroll speed: 0=Slow 1=Medium 2=Fast
    int ctrlTurbo    = 0;   // legacy: migrated into modCtrl on load, no longer read by the engine
    int modCtrl      = 0;   // Ctrl + wheel  : index into kModActions
    int modAlt       = 0;   // Alt + wheel   : index into kModActions
    int gestures     = 0;   // Shift/Alt/Alt+Shift + click selection gestures
    int shake        = 1;   // shake the mouse to locate: cursor grows big
    int startup      = 0;   // launch with Windows
    int autoUpdate   = 1;   // check GitHub for a newer release shortly after launch
    std::wstring theme;     // cursor theme name ("" / "Windows Default" = system default)
    int size         = 1;   // cursor size: 0=Small 1=Regular 2=Large 3=Extra-Large
    int pointerSpeed = 0;   // OS pointer speed 1..20 (0 = leave the system value alone)
    int noAccel      = 0;   // disable "enhance pointer precision" (linear movement)
    int holdDelay    = 1;   // index into kHoldDelayMs  (how long a press must last to count as Hold)
    int dblSpeed     = 1;   // index into kDblClickMs   (window for double / triple clicks)
    int dragZone     = 1;   // index into kDragZonePx   (movement before a held button counts as a drag)
    int invertDrag   = 0;   // flip the direction of every Click + Drag action
    // Executables (bare file name, lower-cased, e.g. "valorant.exe") that smooly leaves
    // completely alone — no smoothing, no button remaps. Games and anything with its own
    // raw-input handling want the untouched hardware wheel.
    std::vector<std::wstring> exclude;
    std::vector<int>          exclMode;   // per exclusion: index into kExclModes (parallel to `exclude`)
};

// What an excluded app gets back to native. Last entry is a UI command, not a mode.
static const wchar_t* const kExclModes[4] = { L"Ignore everything", L"Ignore scrolling", L"Ignore buttons", L"Remove from list" };
static const int kNumExclModes = 3;

// Global button timing (Buttons page). Index 1 is the old hard-coded value.
static const wchar_t* const kHoldDelayNames[4] = { L"Short", L"Normal", L"Long", L"Very long" };
static const int            kHoldDelayMs[4]    = { 160, 220, 350, 500 };
static const wchar_t* const kDblClickNames[4]  = { L"Fast", L"Normal", L"Relaxed", L"Windows setting" };
static const int            kDblClickMs[3]     = { 200, 260, 380 };   // [3] = GetDoubleClickTime()
static const wchar_t* const kDragZoneNames[4]  = { L"Sensitive", L"Normal", L"Relaxed", L"Very relaxed" };
static const int            kDragZonePx[4]     = { 3, 6, 12, 20 };

// Tilt / thumb wheel (WM_MOUSEHWHEEL). Scroll = smooth sideways scrolling (the classic
// behaviour). The rest turn a tilt into discrete presses: one action per tilt, with
// autorepeat while it stays tilted.
static const wchar_t* const kTiltActions[6] = { L"Scroll sideways", L"Native (unsmoothed)", L"Back / Forward", L"Switch tabs", L"Switch desktop", L"Volume" };
static const int kNumTiltActions = 6;

static const int kMaxExclusions = 16;  // the page grows to fit, then scrolls (see ShowPage)

// A dynamically-registered mouse button and the actions bound to its triggers.
//   button: 3 = Middle, 4 = Back (X1), 5 = Forward (X2)
// keyC/keyD/keyH hold a captured shortcut (packed: (mods<<8)|vk) used when the
// matching Click/Double/Hold action is "Keyboard shortcut".
struct BtnMap {
    int button = 0;
    int click = 0, dbl = 0, tri = 0, hold = 0, scroll = 0, drag = 0;
    int keyC = 0, keyD = 0, keyT = 0, keyH = 0;      // captured combo when action = Keyboard shortcut
    std::wstring txtC, txtD, txtT, txtH;             // text to type when action = Type text
    int gU = 0, gD = 0, gL = 0, gR = 0;              // gesture direction actions (when drag = Gesture)
};

// Actions for Click / Double-Click / Triple-Click / Hold. The index is what config.ini
// stores, so entries are only ever APPENDED. 7 captures a key combo; 8 and 9 take text.
// 10-13 hold a modifier down for as long as the mouse button is held.
//   (100 / 101 are internal-only codes for a real left / right click.)
static const wchar_t* const kButtonActions[] = {
    L"Default", L"Middle click", L"Copy", L"Paste", L"Back", L"Forward", L"None", L"Keyboard shortcut", L"Type text",
    L"Open program or URL",
    L"Hold Ctrl", L"Hold Shift", L"Hold Alt", L"Hold Win",
    L"Volume up", L"Volume down", L"Mute", L"Play / Pause", L"Next track", L"Previous track",
    L"Task View", L"Show desktop", L"Desktop left", L"Desktop right", L"Switch to last app",
    L"Close tab", L"Reopen closed tab", L"New tab", L"Refresh", L"Minimize window", L"Maximize / restore",
    L"Screenshot (snip)", L"Lock PC", L"Cut", L"Undo", L"Redo", L"Select all", L"Zoom in", L"Zoom out",
    L"Close window",
    L"Clipboard history", L"Emoji panel", L"Snap window left", L"Snap window right", L"Move to next monitor",
    L"Start menu", L"Notifications", L"Page up", L"Page down", L"Home", L"End",
};
static const int kNumButtonActions = (int)(sizeof(kButtonActions) / sizeof(kButtonActions[0]));
enum : int { ACT_SHORTCUT = 7, ACT_TEXT = 8, ACT_OPEN = 9, ACT_HOLD_CTRL = 10, ACT_HOLD_WIN = 13,
             ACT_NATIVE_LEFT = 100, ACT_NATIVE_RIGHT = 101 };
static inline bool actTakesText(int a)  { return a == ACT_TEXT || a == ACT_OPEN; }
static inline bool actIsModifier(int a) { return a >= ACT_HOLD_CTRL && a <= ACT_HOLD_WIN; }

// Action while the button is held and the wheel is turned (Click and Scroll).
//   0 None · 1 Horizontal scroll · 2 Zoom (Ctrl+wheel) · 3 Fast (swift) scroll · 4 Volume · 5 Switch tabs · 6 Switch desktop
static const wchar_t* const kScrollActions[7] = { L"None", L"Horizontal scroll", L"Zoom", L"Fast scroll", L"Volume", L"Switch tabs", L"Switch desktop" };
static const int kNumScrollActions = 7;
// Action while the button is held and the mouse is dragged (Click and Drag).
//   0 None · 1 Scroll (pan) · 2 Grab · 3 Switch desktop · 4 Task View · 5 Navigate · 6 Precision · 7 Gesture
//   8 Autoscroll · 9 Zoom · 10 Volume
static const wchar_t* const kDragActions[11] = { L"None", L"Scroll (drag to pan)", L"Grab (hand pan)", L"Switch desktop", L"Task View", L"Navigate (back/forward)", L"Precision (slow pointer)", L"Gesture (flick)", L"Autoscroll", L"Zoom (drag up/down)", L"Volume (drag up/down)" };
static const int kNumDragActions = 11;

// Actions a gesture direction (Up/Down/Left/Right) can trigger. A curated system
// set — no per-direction key capture needed (keeps the UI simple).
static const wchar_t* const kGestureActions[] = {
    L"None", L"Back", L"Forward", L"Desktop left", L"Desktop right", L"Task View",
    L"Show desktop", L"Next track", L"Previous track", L"Play / Pause",
    L"Volume up", L"Volume down", L"Copy", L"Paste", L"Middle click",
    L"Close tab", L"Reopen closed tab", L"New tab", L"Refresh", L"Switch to last app",
    L"Minimize window", L"Maximize / restore", L"Mute", L"Screenshot (snip)", L"Lock PC", L"Undo", L"Redo"
};
static const int kNumGestureActions = (int)(sizeof(kGestureActions) / sizeof(kGestureActions[0]));

// What holding a modifier does to the wheel (Modifier Keys page). "Native" leaves the
// modifier's own meaning intact — Ctrl+wheel keeps zooming, Alt+wheel keeps whatever the
// app does with it — because overriding those by default would break muscle memory.
//   0 Native · 1 Turbo · 2 Precise · 3 Horizontal
static const wchar_t* const kModActions[4] = { L"Native (app decides)", L"Turbo — scroll far", L"Precise — scroll slowly", L"Scroll sideways" };
static const int kNumModActions = 4;
static const double kPreciseFactor = 0.30;   // wheel distance multiplier for "Precise"

static const int    kGestureMinPx   = 24;    // min net travel (px) for a flick at the Normal drag zone (scales with it)
static const double kPrecisionFactor = 0.35; // OS pointer speed multiplier while a Precision button is held

// Hold / double-click / drag thresholds are user settings now (kHoldDelayMs etc.).
static const int kDeskPx     = 180; // horizontal drag per desktop switch
static const int kNavPx      = 120; // horizontal drag per back/forward navigation
static const int kSwiftMul   = 4;   // Fast (swift) scroll distance multiplier

// Drag-to-scroll (pan/grab) feel — routes through the smooth engine, MMF-style.
static const double kDragPanUnits  = 2.2;   // wheel units emitted per pixel of drag (~content vs hand speed)
static const double kDragGlideMs   = 16.0;  // SHORT cruise while dragging — tight tracking, no lag balloon
static const double kInertiaMinVel = 1.2;   // min release speed (units/ms) to start a coast
static const double kInertiaCap    = 4000.0;// max coast distance (wheel units)
static const int    kTouchpadWindowMs = 150; // after touchpad activity, pass wheel through untouched this long
static const double kAutoDeadPx   = 10.0;   // Autoscroll: no motion within this radius of the anchor
static const double kAutoGain     = 0.018;  // Autoscroll: wheel units per ms per pixel past the dead zone
static const double kAutoMaxVel   = 14.0;   // Autoscroll: speed ceiling (units/ms)
static const int    kVolumePx     = 14;     // Volume drag: px of vertical travel per volume step
static const int    kZoomDragPx   = 40;     // Zoom drag: px of vertical travel per zoom notch
static const int    kTiltRepeatMs = 300;    // tilt held: repeat its action this often
static const int    kTiltGapMs    = 120;    // tilt events further apart than this start a new tilt

// Cursor sizes. Regular/Large/Extra-Large are bundled folders; "Small" has no
// folder and is produced by runtime-downscaling. kSizeScale is the scale applied
// when there's no native folder for the chosen size (always for Small, and for
// every non-Regular size of the bare Windows scheme).
static const wchar_t* const kSizeNames[4] = { L"Small", L"Regular", L"Large", L"Extra-Large" };
static const double         kSizeScale[4] = { 0.72,     1.0,        1.4,      1.85 };

// Shake-to-locate: detect rapid back-and-forth wiggling and grow the cursor.
static const double kShakeFactor       = 2.9;   // how many times bigger the cursor gets
static const int    kShakeMinDx        = 6;     // px of horizontal travel that counts as a move
static const int    kShakeWindowMs     = 600;   // reversals must land within this window
static const int    kShakeMinReversals = 3;     // direction flips needed to trigger
static const int    kShakeHoldMs       = 900;   // stay big this long after the last wiggle
static const double kShakeGrowRate     = 22.0;  // ease-in speed of the zoom (per second)
static const double kShakeShrinkRate   = 15.0;  // ease-out speed back to normal (per second)

// ---- scroll physics: the Mac Mouse Fix "HybridCurve" model ------------------
// A notch first CRUISES at a constant speed (MMF's linear "base curve"), then hands
// off to a physical DRAG curve
//        v'(t) = -a · v(t)^b
// that decays to a stop. The cruise gives an immediate, controlled response; the
// drag tail is what makes the glide read as real momentum rather than a timed
// animation landing on a mark — that asymptotic tail is the thing a fixed-duration
// ease can never reproduce, and it is the core of how MMF feels.
//
// The split is chosen per notch so the two phases together cover exactly the owed
// distance: cruise pays (D - dragDistance(v)), then drag pays the rest.
//
// Constants are ported from Mac Mouse Fix's ScrollConfig.swift, which works in px/s.
// Converting to smooly's units/ms (120 wheel units = one notch, ~2 units per pixel):
//        a_ms = a_px · 500^(b-1) / 1000        v_ms = v_px · 0.002
// e.g. MMF's most-used pair (dragCoefficient 15, dragExponent 1.05) -> a_ms 0.0205.
//   0 Off · 1 Low · 2 Medium · 3 High · 4 Very High · 5 Buttery
static const double kBaseMsBySmoothness[6] = { 0.0, 90.0,   140.0,  190.0,  220.0,   260.0   };
static const double kDragExp[6]            = { 1.0, 1.05,   1.05,   1.00,   0.90,    0.70    };
static const double kDragCoef[6]           = { 0.0, 0.0205, 0.0205, 0.0170, 0.01343, 0.00620 };
// Speed below which the curve is considered stopped (units/ms). A sub-linear
// exponent decays very slowly at the tail, so the gentler levels need this floor
// to actually settle; the snappier levels use a higher one to cut the tail short.
static const double kDragStop[6]           = { 0.0, 0.15,   0.10,   0.06,   0.06,    0.06    };

// Drag-to-scroll (pan/grab) uses the same machinery with a much heavier drag, so
// the content stays glued to the hand instead of floating behind it.
static const double kDragPanA  = 0.08;
static const double kDragPanB  = 1.0;
static const double kDragPanVs = 0.30;

// Base scroll distance per physical notch (a native notch is 120 units).
static const wchar_t* const kSpeedNames[5] = { L"Low", L"Medium", L"High", L"Very High", L"Max" };
static const double kStepBySpeed[5] = { 90.0, 150.0, 240.0, 360.0, 540.0 };

// Horizontal scroll speed multiplier (tilt wheel + Shift+wheel). Horizontal tends
// to feel slow, so even "Slow" is 1:1 and the default steps it up.
static const wchar_t* const kHSpeedNames[3] = { L"Slow", L"Medium", L"Fast" };
static const double         kHSpeedMul[3]   = { 1.0, 1.8, 3.0 };

// Acceleration builds with *sustained* fast scrolling rather than reacting to a
// single notch, so a short quick flick no longer overshoots. A per-axis counter
// rises with each notch and decays over time; the boost ramps in with it.
//   accel level -> extra multiplier at full ramp (Off/Low/Medium/High)
static const double kAccelByLevel[4] = { 0.0, 0.8, 1.6, 2.6 };
static const double kAccelRamp   = 5.0;    // rapid notches needed to reach full boost
static const double kAccelDecay  = 5.0;    // per-second decay of the built-up scroll rate
static const double kTurboFactor = 3.0;    // Ctrl-scroll distance multiplier

static const double kMaxNotchStack = 9.0;  // owed-distance ceiling, in notch-equivalents
static const int    kFrameHz       = 120;  // animation frame rate
