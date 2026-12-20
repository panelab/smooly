// config.h — tunables + persisted settings for smooly.
#pragma once
#include <string>
#include <vector>

// Wheel defaults (High smoothness, medium speed): 90 px a notch at a
// reading pace, up to twice that on a fast spin. macOS draws 2 units to the pixel; on
// Windows and Linux a native 120-unit notch is already about that far in most apps.
#ifdef __APPLE__
static const int kDefaultSpeedPx = 180;
#else
static const int kDefaultSpeedPx = 120;
#endif
static const int kDefaultAccelAmt = 10;

struct Config {
    int enabled      = 1;   // master on/off: off = every hook path passes input through untouched
    int scrollOn     = 1;   // smooth scrolling on/off (Scrolling page); buttons keep working when off
    int buttonsOn    = 1;   // button actions on/off (Buttons page, menu): off = every button is a stock button
    int smoothness   = 3;   // 0=Off 1=Low 2=Medium 3=High 4=Very High 5=Buttery
    int speed        = 1;   // legacy preset 0..4; migrated into speedPx on load
    int speedPx      = kDefaultSpeedPx; // wheel units per notch (Speed slider, 30..600; a native notch is 120)
    int glide        = 100; // glide length, % of the smoothness preset (Glide slider, 40..250)
    int accel        = 2;   // legacy preset 0..3; migrated into accelAmt on load
    int accelAmt     = kDefaultAccelAmt; // acceleration in tenths: extra distance per notch at a fast spin (0..40)
    int accelRamp    = 5;   // legacy: no longer read (acceleration follows the tick rate, physics.h)
    int turbo        = 30;  // Turbo modifier distance multiplier, tenths (15..80)
    int zoomSpeed    = 100; // Smooth zoom and pinch wheel distance, percent
    int precise      = 30;  // Precise modifier distance multiplier, hundredths (10..80)
    int reverse      = 0;   // natural (reversed) vertical direction
    int reverseH     = 0;   // reverse the horizontal (tilt / thumb wheel) direction on its own
    int tpDir        = 0;   // trackpad direction: index into kTpDirNames (0 = leave the system's)
    int tpSpeed      = 100; // trackpad scroll speed, percent (25..300; where the platform allows)
    int tpMods       = 1;   // Ctrl / Alt + scroll actions apply to the trackpad too (where allowed)
    int tilt         = 0;   // tilt / thumb wheel: index into kTiltActions
    int horizontal   = 1;   // smooth the horizontal (tilt) wheel too
    int shiftHoriz   = 1;   // Shift + vertical wheel scrolls horizontally
    int hspeed       = 1;   // horizontal scroll speed: 0=Slow 1=Medium 2=Fast 3=Very fast
    int ctrlTurbo    = 0;   // legacy: migrated into modCtrl on load, no longer read by the engine
    int modCtrl      = 0;   // Ctrl + wheel  : index into kModActions
    int modAlt       = 0;   // Alt + wheel   : index into kModActions
    int modCmd       = 0;   // Command + wheel (macOS): index into kModActions; 0 = the app's own
    int slowPrecise  = 0;   // "Precision": a wheel turned slowly scrolls precisely, no key needed
    int gestures     = 0;   // Shift/Alt/Alt+Shift + click selection gestures
    int shake        = 1;   // shake the mouse to locate: cursor grows big
    int shakeSens    = 1;   // index into kShakeSensNames (how hard you have to shake)
    int shakeSize    = 1;   // index into kShakeSizeNames: kept for older smooly reading the file
    int shakeZoom    = 240; // how big the cursor grows when shaken, in percent (Pointer page slider)
    int shakeBlur    = 1;   // motion blur trailing the shaken pointer (Windows)
    int startup      = 0;   // launch with Windows
    int autoUpdate   = 1;   // check GitHub for a newer release shortly after launch
    int lang         = 0;   // interface language: index into smooly::i18n::kLanguages (0 = the system's)
    std::wstring theme;     // cursor theme name ("" / "Windows Default" = system default)
    int size         = 1;   // legacy cursor size (0=Small .. 3=Extra-Large), kept for older versions
    int cursorScale  = 100; // pointer size in percent (Pointer page slider, like macOS' Pointer size)
    int pointerSpeed = 0;   // OS pointer speed 1..20 (0 = leave the system value alone)
    int noAccel      = 0;   // disable "enhance pointer precision" (linear movement)
    int holdDelay    = 1;   // index into kHoldDelayMs  (how long a press must last to count as Hold)
    int dblSpeed     = 1;   // index into kDblClickMs   (window for double / triple clicks)
    int dragZone     = 1;   // index into kDragZonePx   (movement before a held button counts as a drag)
    int invertDrag   = 0;   // flip the direction of every Click + Drag action
    int reverseCS    = 0;   // flip the direction of every Click + Scroll action
    int autoSpeed    = 1;   // index into kAutoSpeedNames (Autoscroll drag)
    int deskDist     = 1;   // index into kDeskDistNames  (Switch desktop / Navigate drag distance)
    int debounce     = 0;   // index into kDebounceNames: swallow a button's chatter (worn switches)
    int autoClickHz  = 1;   // index into kAutoClickHz   (Auto-click while held)
    int trail        = 1;   // draw the flick path while a Gesture button is held
    int holdPulse    = 1;   // flash a ring around the cursor when a Hold action fires
    int lockPointer  = 0;   // keep the pointer still during gesture-like Click + Drag actions
    int trackpadSwipe = 1;  // macOS: Spaces / Mission Control drags move like a trackpad swipe (off = shortcuts)
    int altDrag      = 0;   // Alt + left drag: index into kAltDragNames
    int onlyListed   = 0;   // 1 = smooly only acts in apps on the Apps list ("Use ... settings" rules)
    int stopRev      = 1;   // a notch against a running glide stops it instead of reversing (trackpad touch)
    int stopMove     = 0;   // moving the mouse stops a running glide
    int curve        = 0;   // custom pointer acceleration curve (applied by smooly, no sign-out)
    int curveSens    = 10;  // curve: base sensitivity, tenths (2..30)
    int curveAccel   = 8;   // curve: gain added per count/ms past the offset, hundredths (0..50)
    int curveCap     = 30;  // curve: highest total gain, tenths (10..60)
    int curveOffset  = 2;   // curve: hand speed (counts/ms) where acceleration starts (0..10)
    int logi         = 1;   // talk HID++ to Logitech mice: thumb / mode-shift buttons become mappable
    int smartShift   = 0;   // Logitech wheel mode: index into kSmartShiftNames (0 = leave the mouse alone)
    // Executables (bare file name, lower-cased, e.g. "valorant.exe") that smooly leaves
    // completely alone — no smoothing, no button remaps. Games and anything with its own
    // raw-input handling want the untouched hardware wheel.
    std::vector<std::wstring> exclude;
    std::vector<int>          exclMode;   // per entry: index into kExclModes (parallel to `exclude`)
    std::vector<int>          exclProf;   // per entry: profile id when the mode is kExclUseProfile
};

// What an app on the Apps list gets. 0-2 hand parts of the input back to Windows; 3 swaps
// in a settings profile while the app is in front (the profile id lives in exclProf).
// An entry is a pattern: "app.exe", a full path ("C:\\Tools\\launcher.exe", * and ? allowed),
// "class:SunAwtFrame", "title:*Figma*" or "device:VID_046D&PID_C52B" (a mouse).
static const wchar_t* const kExclModes[3] = { L"Ignore everything", L"Ignore scrolling", L"Ignore buttons" };
static const int kNumExclModes = 3;
static const int kExclUseProfile = 3;
// 4: smooth scrolling, but sent as whole notches, for apps that treat every wheel message
// as a full notch no matter how small (old Java, VB6 and some Win32 apps).
static const int kExclWholeNotch = 4;
static const int kExclSmooth = 5; // explicitly allow smoothing, even for known viewers
static const wchar_t* const kExclWholeName = L"Scroll in whole notches";
static const int kMaxProfiles = 12;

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

static const int kMaxExclusions = 32;  // the page grows to fit, then scrolls (see ShowPage)
static const int kMaxMaps       = 20;  // registered buttons (incl. modifier and chord variants)

static const wchar_t* const kDebounceNames[3] = { L"Off", L"Light (35 ms)", L"Strong (70 ms)" };
static const int            kDebounceMs[3]    = { 0, 35, 70 };
static const wchar_t* const kAutoClickNames[4] = { L"5 clicks / s", L"10 clicks / s", L"20 clicks / s", L"30 clicks / s" };
static const int            kAutoClickHz[4]    = { 5, 10, 20, 30 };
static const wchar_t* const kAltDragNames[3]   = { L"Off", L"Move window", L"Resize window" };
static const int            kHoldRepeatMs      = 110;   // Hold repeating: one action every this often

// Per-button action slots. Each holds a kButtonActions index plus the captured shortcut
// (packed (mods<<8)|vk) or text that index may need.
//   T_GU..T_GDR  gesture directions (Click + Drag = Gesture); diagonals only count once set
//   T_REL        fires on release, only when the press lasted past the hold delay
//   T_SUP/T_SDN  Click + Scroll = "Custom actions": one per notch up / down
//   T_SH0..      shapes (Click + Drag = Shapes): one slot per kShapes entry
enum : int { T_CLICK, T_DBL, T_TRI, T_HOLD, T_GU, T_GD, T_GL, T_GR, T_GUL, T_GUR, T_GDL, T_GDR,
             T_REL, T_SUP, T_SDN, T_SH0, T_NUM = T_SH0 + 14 };

// Shapes drawn with a held button, recognised when it is let go (so they never fight the
// instant flicks). Strokes are directions: 0 right 1 down-right 2 down 3 down-left
// 4 left 5 up-left 6 up 7 up-right. -1 ends a shorter shape.
struct Shape { const wchar_t* name; int s[3]; };
static const Shape kShapes[14] = {
    { L"L: down, right",      { 2, 0, -1 } }, { L"Down, left",          { 2, 4, -1 } },
    { L"Up, right",           { 6, 0, -1 } }, { L"Up, left",            { 6, 4, -1 } },
    { L"Right, down",         { 0, 2, -1 } }, { L"Right, up",           { 0, 6, -1 } },
    { L"Left, down",          { 4, 2, -1 } }, { L"Left, up",            { 4, 6, -1 } },
    { L"V: up, down",         { 6, 2, -1 } }, { L"Down, up",            { 2, 6, -1 } },
    { L"Left, right",         { 4, 0, -1 } }, { L"Right, left",         { 0, 4, -1 } },
    { L"Z: right, down-left, right", { 0, 3, 0 } }, { L"N: up, down-right, up", { 6, 1, 6 } },
};
static const int kNumShapes = 14;

// A registered mouse button and what it does.
//   button: 1 left · 2 right · 3 middle · 4 back (X1) · 5 forward (X2) · 6 / 7 tilt left /
//           right · 8 thumb (gesture) button · 9 wheel-mode button (both Logitech, via HID++)
//   mods / with make variants: Ctrl + Back, or Back while Left is held (a chord). The left
//   button is only ever managed as such a variant, so a plain left click always works.
struct BtnMap {
    int button = 0;
    int mods   = 0;              // modifier keys that must be down: 1 Ctrl 2 Shift 4 Alt 8 Win
    int with   = 0;              // button that must already be held, 0 = none
    std::wstring name;           // pill label; empty = derived from button / mods / with
    int act[T_NUM] = {};
    int key[T_NUM] = {};
    std::wstring txt[T_NUM];
    int scroll = 0, drag = 0;    // kScrollActions / kDragActions
    int holdDly = 0;             // 0 = the global setting, else kHoldDelayMs index + 1
    int dblSpd  = 0;             // 0 = the global setting, else kDblClickNames index + 1
    int rep     = 0;             // keep firing the Hold action while the button stays down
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
    L"Arrow up", L"Arrow down", L"Arrow left", L"Arrow right",
    L"Cycle pointer speed", L"Find the cursor", L"Precision mode on / off", L"Pause smooly",
    L"Run command (hidden)", L"Mute microphone", L"Next audio output", L"Brightness up", L"Brightness down",
    L"Auto-click while held", L"Macro", L"App windows", L"Look up & Quick Look",
    L"Smart zoom", L"Stop scrolling",
};
static const int kNumButtonActions = (int)(sizeof(kButtonActions) / sizeof(kButtonActions[0]));
enum : int { ACT_SHORTCUT = 7, ACT_TEXT = 8, ACT_OPEN = 9, ACT_HOLD_CTRL = 10, ACT_HOLD_WIN = 13,
             ACT_MUTE = 16, ACT_PLAYPAUSE = 17, ACT_SPEEDCYCLE = 55, ACT_FIND = 56, ACT_PRECISION = 57, ACT_PAUSE = 58, ACT_RUN = 59,
             ACT_MICMUTE = 60, ACT_AUDIOOUT = 61, ACT_BRIGHTUP = 62, ACT_BRIGHTDN = 63,
             ACT_AUTOCLICK = 64, ACT_MACRO = 65, ACT_APPWINDOWS = 66, ACT_LOOKUP = 67,
             ACT_SMARTZOOM = 68,   // a trackpad's two-finger double tap: zoom to what is under the pointer (macOS)
             ACT_STOPSCROLL = 69,  // end smooly's glide / drag coast at once, like a finger landing on a trackpad
             ACT_NATIVE_LEFT = 100, ACT_NATIVE_RIGHT = 101 };
static inline bool actTakesText(int a)  { return a == ACT_TEXT || a == ACT_OPEN || a == ACT_RUN || a == ACT_MACRO; }
// Capture mode (Buttons page "+" field): flags on EngineEvents::captured codes after the press.
enum : int { kCapUp = 0x1000, kCapScroll = 0x2000, kCapDrag = 0x4000 };
static const int kCapDragPx = 12;   // travel during a captured press that makes it a drag
static inline bool actIsModifier(int a) { return a >= ACT_HOLD_CTRL && a <= ACT_HOLD_WIN; }
// Actions a held button keeps repeating, the way the key itself would autorepeat: volume,
// undo / redo, zoom, paging and arrows, brightness. Others fire once per hold unless the
// button's "Repeat Hold while held" option is on.
static inline bool actRepeats(int a) {
    return a == 14 || a == 15 || a == 34 || a == 35 || a == 37 || a == 38 || (a >= 47 && a <= 54) || a == 62 || a == 63;
}

// A stream of repeat events must not immediately undo a media toggle.
static inline bool mediaToggle(int a) { return a == ACT_MUTE || a == ACT_PLAYPAUSE || a == ACT_MICMUTE; }
static inline bool repeatHold(int a, bool requested) { return !mediaToggle(a) && (requested || actRepeats(a)); }

// A pause can re-arm a gesture while the same button is still down. Allow a
// different action, but require a new press to repeat the same media toggle.
struct FlickActions {
    int last = 0;
    bool accept(int action) {
        if (!action || (action == last && mediaToggle(action))) return false;
        last = action;
        return true;
    }
};

// Action while the button is held and the wheel is turned (Click and Scroll).
//   0 None · 1 Horizontal scroll · 2 Zoom (Ctrl+wheel) · 3 Fast (swift) scroll · 4 Volume · 5 Switch tabs · 6 Switch desktop
//   7 Brightness · 8 Switch apps (Alt+Tab held until the button is let go) · 9 Undo / redo · 10 per-notch actions (T_SUP / T_SDN)
//   11 Rotate (a two-finger touch rotation, for apps that take touch gestures)
//   12 Pinch zoom (a trackpad pinch, eased; macOS)
//   13 Resize window (wheel up grows the window under the pointer, down shrinks it, around
//      its centre; macOS)
static const wchar_t* const kScrollActions[16] = { L"None", L"Horizontal scroll", L"Zoom", L"Fast scroll", L"Volume", L"Switch tabs", L"Switch desktop",
                                                   L"Brightness", L"Switch apps", L"Undo / redo", L"Custom up / down actions", L"Rotate (touch)",
                                                   L"Pinch zoom", L"Resize window", L"Precise scroll",
                                                   L"Desktop & Launchpad" };
static const int kNumScrollActions = 16;
// 14 Precise scroll: the wheel moves a fraction of a notch (the Precise strength), no long tail.
// 15 Desktop & Launchpad (macOS): wheel up opens Launchpad / Apps, down shows the desktop;
//    the other way closes what is open, the way a trackpad's thumb-and-three-fingers pinch does.
// Action while the button is held and the mouse is dragged (Click and Drag).
//   0 None · 1 Scroll (pan) · 2 Grab · 3 Switch desktop · 4 Task View · 5 Navigate · 6 Precision · 7 Gesture
//   8 Autoscroll · 9 Zoom · 10 Volume · 11 Move window · 12 Resize window
//   13 Rotate (drag sideways = two-finger touch rotation) · 14 Shapes (act on release)
//   16 Pinch zoom (drag up / down = a trackpad pinch; macOS)
//   17 Zoom sideways (drag right = zoom in, left = out: how timelines and maps zoom)
//   18 Scroll & Navigate (up/down scrolls, a sideways swipe goes back /
//      forward; the first few pixels decide, see draglock.h)
static const wchar_t* const kDragActions[19] = { L"None", L"Scroll (drag to pan)", L"Grab (hand pan)", L"Switch desktop", L"Task View", L"Navigate (back/forward)", L"Precision (slow pointer)", L"Gesture (flick)", L"Autoscroll", L"Zoom (drag up/down)", L"Volume (drag up/down)", L"Move window", L"Resize window",
                                                 L"Rotate (touch)", L"Shapes (draw, then let go)", L"Desktops & Task View",
                                                 L"Pinch zoom (drag up/down)", L"Zoom (drag left/right)",
                                                 L"Scroll & Navigate" };
static const int kNumDragActions = 19;
// 15 Desktops & Task View: drag sideways to change desktop (the hand pushes it away, as a
// trackpad swipe does; each kDeskPx of travel is one desktop), up once for Task View /
// Mission Control, down once for App windows (macOS) or Show desktop.
static const double kRotateDegPerPx    = 0.5;   // Rotate drag: degrees per pixel of sideways travel
static const double kRotateDegPerNotch = 15.0;  // Rotate scroll: degrees per wheel notch

// Logitech SmartShift (HID++ 0x2110 / 0x2111). Auto modes ratchet until a flick faster
// than the threshold frees the wheel.
static const wchar_t* const kSmartShiftNames[6] = { L"Leave as is", L"Always ratchet", L"Always free spin", L"Auto: frees easily", L"Auto: normal", L"Auto: hard flicks only" };
static const int            kSmartShiftThr[6]   = { 0, 0, 0, 8, 16, 30 };

// Gesture directions used this short list until they moved onto kButtonActions; kept to
// migrate old configs (see kGestureToAction).
static const wchar_t* const kGestureActions[] = {
    L"None", L"Back", L"Forward", L"Desktop left", L"Desktop right", L"Task View",
    L"Show desktop", L"Next track", L"Previous track", L"Play / Pause",
    L"Volume up", L"Volume down", L"Copy", L"Paste", L"Middle click",
    L"Close tab", L"Reopen closed tab", L"New tab", L"Refresh", L"Switch to last app",
    L"Minimize window", L"Maximize / restore", L"Mute", L"Screenshot (snip)", L"Lock PC", L"Undo", L"Redo"
};
static const int kNumGestureActions = (int)(sizeof(kGestureActions) / sizeof(kGestureActions[0]));
static const int kGestureToAction[] = {
    0, 4, 5, 22, 23, 20, 21, 18, 19, 17, 14, 15, 2, 3, 1,
    25, 26, 27, 28, 24, 29, 30, 16, 31, 32, 34, 35 };

// What holding a modifier does to the wheel (Modifier Keys page). "Native" leaves the
// modifier's own meaning intact — Ctrl+wheel keeps zooming, Alt+wheel keeps whatever the
// app does with it — because overriding those by default would break muscle memory.
//   0 Native · 1 Turbo · 2 Precise · 3 Horizontal · 4 Page by page · 5 Smooth zoom
static const wchar_t* const kTpDirNames[3] = { L"Leave as is", L"Natural (content follows your fingers)", L"Traditional (like a mouse wheel)" };
static const wchar_t* const kModActions[6] = { L"Native (app decides)", L"Turbo: scroll far", L"Precise: scroll slowly", L"Scroll sideways", L"Page by page", L"Smooth zoom" };
static const int kNumModActions = 6;
// Shift + wheel: 0 off · 1 vertical wheel the app flips (browsers, Office) · 2 send a real horizontal wheel
static const wchar_t* const kShiftModes[3] = { L"Off", L"Let the app flip it", L"Send horizontal wheel" };
static const double kPreciseFactor = 0.30;
// "Precision" (slowPrecise): a notch that comes this long after the previous one is a slow,
// deliberate turn and scrolls at the Precise strength; quicker notches scroll as usual.
static const double kSlowNotchMs = 160.0;
static inline bool slowNotch(int on, int modAct, double intervalMs) { return on && modAct == 0 && intervalMs > kSlowNotchMs; }   // wheel distance multiplier for "Precise"

static const int    kGestureMinPx   = 24;    // min net travel (px) for a flick at the Normal drag zone (scales with it)
static const double kPrecisionFactor = 0.35; // OS pointer speed multiplier while a Precision button is held

// Hold / double-click / drag thresholds are user settings now (kHoldDelayMs etc.).
static const int kDeskPx     = 180; // horizontal drag per desktop switch
static const int kNavPx      = 120; // horizontal drag per back/forward navigation

// Does a Click + Drag mode hold the pointer still while it acts? Scroll, Autoscroll and
// Scroll & Navigate always do: the content (or the speed) follows the hand, and the window
// being scrolled has to stay under the pointer. Grab, Precision and the window drags never
// do. Every other mode (Gesture, Shapes, desktops, zoom, volume, rotate...) only reads the
// hand's travel, so the pointer moves with it unless "lockPointer" is on (trackballs).
static inline bool dragHoldsPointer(int da, bool lock) {
    if (da == 1 || da == 8 || da == 18) return true;
    if (da <= 0 || da == 2 || da == 6 || da == 11 || da == 12) return false;
    return lock;
}
static const int kSwiftMul   = 4;   // Fast (swift) scroll distance multiplier

// Drag-to-scroll (pan/grab) feel — routes through the smooth engine.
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

// Cursor sizes. A theme ships Regular/Large/Extra-Large folders (Large and Extra-Large
// draw the art 1.2x and 1.4x bigger on the same canvas). The pointer size is a percentage
// (cursorScale): smooly draws each cursor that big from the theme's largest frame. The old
// size choices map to kSizeScale percent when an older config is read.
static const wchar_t* const kSizeNames[4] = { L"Small", L"Regular", L"Large", L"Extra-Large" };
static const int            kSizeScale[4] = { 75, 100, 140, 185 };
static const int            kCursorScaleMin = 50, kCursorScaleMax = 400;
static const double         kSizeFolderMul[4] = { 1.0, 1.0, 1.2, 1.4 };   // art size in each folder

// Shake-to-locate: detect rapid back-and-forth wiggling and grow the cursor.
// How much bigger the cursor grows is kShakeSizeMul (Pointer page).
static const int    kShakeWindowMs     = 600;   // reversals must land within this window
static const int    kShakeHoldMs       = 700;   // stay big this long after the last wiggle
static const double kShakeGrowRate     = 22.0;  // ease-in speed of the zoom (per second)
static const double kShakeShrinkRate   = 15.0;  // ease-out speed back to normal (per second)
// Windows draws the zoom with a spring: it grows with a small overshoot and settles back
// without one. Stiffness in 1/s^2; damping ratios below 1 overshoot.
static const double kShakeSpringK      = 380.0;
static const double kShakeGrowDamping  = 0.6;
static const double kShakeShrinkDamping = 1.0;

// A glide stops once the pointer travels this far from where the last notch was spun:
// you've gone to another window or part of the screen, and the rest of the momentum
// would scroll whatever is under the pointer now (always on; "Stop a glide when the
// mouse moves" stops it after kGlideNudgePx instead). Linux reads raw device counts,
// before the desktop's pointer acceleration, so it has its own figure.
static const double kGlideLeavePx     = 90.0;
static const double kGlideLeaveCounts = 180.0;
static const double kGlideNudgePx     = 24.0;

// Scroll physics (curves, drag constants) live in physics.h.

// Base scroll distance per physical notch (a native notch is 120 units).
static const wchar_t* const kSpeedNames[5] = { L"Low", L"Medium", L"High", L"Very High", L"Max" };
static const double kStepBySpeed[5] = { 90.0, 150.0, 240.0, 360.0, 540.0 };

// Horizontal scroll speed multiplier (tilt wheel + Shift+wheel). Horizontal tends
// to feel slow, so even "Slow" is 1:1 and the default steps it up.
static const wchar_t* const kHSpeedNames[4] = { L"Slow", L"Medium", L"Fast", L"Very fast" };
static const double         kHSpeedMul[4]   = { 1.0, 1.8, 3.0, 4.5 };

static const wchar_t* const kAutoSpeedNames[3] = { L"Slow", L"Normal", L"Fast" };
static const double         kAutoSpeedMul[3]   = { 0.6, 1.0, 1.7 };
static const wchar_t* const kDeskDistNames[3]  = { L"Short", L"Normal", L"Long" };
static const double         kDeskDistMul[3]    = { 0.6, 1.0, 1.6 };   // scales kDeskPx / kNavPx
static const wchar_t* const kShakeSensNames[3] = { L"Gentle shake", L"Normal", L"Hard shake" };
static const int            kShakeSensRev[3]   = { 2, 3, 4 };         // direction flips needed
static const int            kShakeSensPx[3]    = { 4, 6, 10 };        // px of travel that counts as a move
static const wchar_t* const kShakeSizeNames[3] = { L"Small", L"Normal", L"Large" };
static const double         kShakeSizeMul[3]   = { 1.8, 2.4, 3.2 };
static const int            kShakeZoomMin = 150, kShakeZoomMax = 500;   // shakeZoom range

// Legacy acceleration levels (Off/Low/Medium/High): seed accelAmt in configs from before
// the slider. Acceleration itself is wheelBoost in physics.h.
static const double kAccelByLevel[4] = { 0.0, 0.8, 1.6, 2.6 };
static const double kTurboFactor = 3.0;    // Ctrl-scroll distance multiplier

static const double kMaxNotchStack = 10.0; // owed-distance ceiling, in notch-equivalents
static const int    kFrameHz       = 120;  // animation frame rate
