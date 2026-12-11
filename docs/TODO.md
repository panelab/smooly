# smooly TODO: 200 items from Mac Mouse Fix's tracker

I went through all 1,791 issues on [noah-nuebling/mac-mouse-fix](https://github.com/noah-nuebling/mac-mouse-fix/issues),
dropped the macOS-only ones (licensing, Gatekeeper, Ventura permissions, Spaces internals, App Store)
and grouped the rest by what a Windows mouse app has to get right. Numbers like `#226` point at MMF issues;
the most-requested themes sit at the top of each section.

Legend: `[x]` done (on `feat/mmf-parity` unless marked as older) · `[ ]` open · `[-]` won't do / not possible on Windows, with the reason.

## A. Scroll engine and feel

- [x] 001 Momentum scrolling with MMF's hybrid cruise + drag curve (#53). Older.
- [x] 002 Smoothness levels Off / Low / Medium / High / Very High / Buttery (#214, #766). Older.
- [x] 003 Hi-res wheel deltas count as a fraction of a notch, not a full notch. Free-spinning and Logitech hi-res wheels scrolled ~8x too far (#438, #389, #746).
- [x] 004 Accel burst counter weighs hi-res messages by their notch fraction, so hi-res wheels don't hit full acceleration on one detent.
- [x] 005 Backlog cap sized from a full notch, so tiny hi-res messages don't clip the glide to nothing.
- [x] 006 Animation paced to the refresh rate of the monitor under the cursor, 60-240 Hz (#560, #805, #1036).
- [x] 007 Refresh-rate cache invalidated on display changes.
- [x] 008 Stop a glide when a modifier is pressed mid-glide. The tail turned into a zoom with Ctrl (#1847, #36).
- [x] 009 Stop a Shift-scroll glide when Shift is released, so it can't turn vertical.
- [x] 010 Stop a glide when the cursor moves onto another app's window (#1234).
- [x] 011 Tooltips, hover cards and menus under a parked cursor don't count as "another window".
- [x] 012 Crisp reversal: a notch the other way cancels the glide immediately (#2118). Older.
- [x] 013 Combo-box drop-downs and menus scroll natively, one item per notch instead of ~30 (#746).
- [x] 014 Two faster speeds, Very High and Max (#123, #857, #960, #978, #1258, #723).
- [x] 015 Acceleration can be turned off completely (#1512, #533, #485). Older.
- [x] 016 Touchpad scroll passes through untouched, no double smoothing. Older.
- [x] 017 Native Ctrl+wheel and Alt+wheel pass through unsmoothed so zoom steps stay one step (#235, #737, #1126, #1430). Older.
- [x] 018 Elevated windows (Task Manager, admin terminals) get native scrolling instead of none. Older.
- [x] 019 Turbo and Precise wheel modifiers (#250, #697). Older.
- [x] 020 Reverse still works with smoothing turned off (#461, #884).
- [ ] 021 Custom speed slider instead of fixed steps (#445, #604).
- [ ] 022 Custom smoothness slider (glide length) alongside the presets.
- [ ] 023 Separate acceleration curve editor (#1512).
- [x] 024 "Stop on click": a mouse click during a glide stops it.
- [ ] 025 "Stop on hold still": resting a finger on the wheel stops the coast, like a trackpad. Needs hardware support; investigate Raw Input zero-delta reports.
- [ ] 026 Per-app speed multiplier, for apps that scroll very far per line (Excel, terminals).
- [ ] 027 Page-based scrolling option (one notch = one screen), like the Windows "one screen at a time" setting.
- [ ] 028 Respect the Windows "lines to scroll" setting as the base unit (SPI_GETWHEELSCROLLLINES).
- [ ] 029 Rubber-band style overscroll indicator (#296). Low priority; apps own their overscroll.
- [-] 030 Firefox stutter from Firefox's own smooth scrolling (#875, #1496). Firefox animates each wheel message itself; the fix is the per-app "Ignore scrolling" mode or turning off Firefox's smooth scrolling.
- [ ] 031 Detect apps that treat every wheel message as a full notch (legacy Win32, some Java) and auto-suggest an exclusion.
- [ ] 032 Precise scrolling for drawing apps: Alt-hold precise mode that also shortens the glide.
- [ ] 033 Scroll physics unit tests: a headless harness that drives queueScroll and the frame integrator and checks distances.
- [ ] 034 Measure and document emitted message rate per smoothness level.
- [ ] 035 Lower CPU while gliding: skip emission frames when the owed delta is under one unit.
- [ ] 036 Smooth scrolling for Shift+wheel in apps that don't flip Shift themselves (option to emit HWHEEL instead).
- [ ] 037 Option to keep Ctrl+wheel zoom smooth (some apps zoom continuously and look better smoothed).
- [ ] 038 Option: scroll the window under the cursor even when it is a background window on older Windows setups. Windows 10+ already does this.
- [ ] 039 Google Maps / map apps: zoom per notch instead of smoothed wheel (#77). Per-app "Ignore scrolling" covers it today.
- [ ] 040 Turbo and Precise factors adjustable.

## B. Direction and horizontal scrolling

- [x] 041 Reverse horizontal on its own (#989, #1538, #753, #115, #482, #1213, #1274, #1723, #829, #938, #1551, #1751, #1755, #1308, #1732).
- [x] 042 Smooth horizontal (tilt / thumb) wheel (#91, #1640, #1204, #1300). Older.
- [x] 043 Horizontal speed setting (#1758, #1729). Older.
- [x] 044 Tilt wheel as Back / Forward (#272, #614, #699, #601, #1302, #1698, #379, #328).
- [x] 045 Tilt wheel as Switch tabs.
- [x] 046 Tilt wheel as Switch desktop.
- [x] 047 Tilt wheel as Volume.
- [x] 048 Tilt wheel native (unsmoothed) mode; migrates the old "Smooth the tilt wheel" off setting.
- [x] 049 Tilt autorepeat while held, with a longer first delay like a held key.
- [x] 050 Shift + wheel scrolls sideways. Older.
- [ ] 051 Tilt left/right as separately mappable buttons with the full action list (#163, #158, #1704).
- [ ] 052 Reverse direction for zoom and Click + Scroll horizontal (#963).
- [ ] 053 Thumb-wheel specific acceleration (MX Master thumb wheel is slow).
- [ ] 054 Option: vertical reverse applies to Shift+wheel horizontal too.
- [ ] 055 Diagonal scrolling for apps that support both axes from one gesture.

## C. Per-app behaviour

- [x] 056 Per-app exclusions (#933, #973, #892, #903, #1001, #598, #1130, #1084, and about 40 duplicates). Older.
- [x] 057 Exclusion modes: ignore everything, scrolling only or buttons only (#1115, #1322, #1192, #1211, #209, #292, #621).
- [x] 058 Wheel and button exclusions follow the window under the cursor, which is where Windows sends them, not the focused app (#1644).
- [x] 059 "Ignore everything" also follows the foreground app, so fullscreen games get no shake-to-locate or drag capture.
- [x] 060 Add an app from the list of running apps instead of browsing for an exe.
- [x] 061 Remove an exclusion from its mode menu.
- [ ] 062 Per-app button actions (#279, #696, #162, #85, #551, #1200, #1284).
- [ ] 063 Per-app scroll settings: speed, smoothness, reverse (#1635).
- [ ] 064 Whitelist mode: only active in the listed apps (#2069, #1010).
- [ ] 065 Match apps by window class or title, for Java and Electron apps that share one exe (#547, #55).
- [ ] 066 Built-in defaults for known conflicts (Blender, Fusion 360, CAD apps) offered on first run (#538, #311, #767, #1100).
- [ ] 067 Raise the 16-app exclusion limit.
- [ ] 068 Exclusion by full path for portable apps with generic names (launcher.exe).
- [ ] 069 Show the exclusion state in the tray tooltip when the current app is ignored.
- [ ] 070 Quick "ignore this app" from the tray menu for the app under the cursor or in front.

## D. Button triggers and timing

- [x] 071 Click, Double, Triple, Hold, Click + Scroll, Click + Drag per button (#54, #419, #1000). Older.
- [x] 072 Fire a click on the press when nothing else is mapped (#301, #208, #225). Older.
- [x] 073 Adjustable hold delay (#398, #1450, #1263, #1111, #1453).
- [x] 074 Adjustable double-click speed, including "use the Windows setting" (#1357, #1736).
- [x] 075 Adjustable drag sensitivity / dead zone (#1692, #1355, #1071, #1304, #1190).
- [x] 076 Gesture threshold scales with drag sensitivity (#1689).
- [x] 077 Invert Click + Drag direction (#661, #481, #747, #1466, #1578, #785, #665, #705, #1030).
- [x] 078 "None" (do nothing) action (#476, #568, #764). Older.
- [x] 079 Leave a trigger on Default to keep the native button (#303, #213, #702). Older.
- [ ] 080 On-release trigger as its own action slot (#1608).
- [ ] 081 Per-button timing instead of global.
- [ ] 082 Modifier + button combos: Ctrl+Back does something different (#29, #1445).
- [ ] 083 Button chords: two buttons pressed together (#248).
- [ ] 084 Left + side button combos without remapping the primary button (#1445).
- [ ] 085 Primary / secondary button remapping (#364, #370, #1118). Deliberately off today so nobody locks themselves out; would need an always-native escape.
- [ ] 086 Renameable buttons in the UI (#118).
- [ ] 087 Show which physical button was pressed in a live tester.
- [ ] 088 Middle button 'debounce' for worn switches that double-click (#589, #287).
- [ ] 089 Hardware double-click fix for left button chatter (#589).
- [ ] 090 Long-press repeat: hold fires the action repeatedly (volume, arrows).
- [ ] 091 Hold-then-release on its own (fire on release only if held).
- [ ] 092 Visual hint when a Hold fires (cursor badge).
- [ ] 093 Triple-click on middle button without delaying single click when unmapped (#390, #157, #295).
- [ ] 094 Trigger middle click at the press position, not the release (#399).
- [ ] 095 Lower the default double-click wait for buttons that only map Double (#1357).

## E. Actions

- [x] 096 Keyboard shortcut capture (#74). Older.
- [x] 097 Type text. Older.
- [x] 098 Open a program, file, folder or URL, with arguments (#561).
- [x] 099 Hold Ctrl while the button is held (#1679, #1393, #529, #1069, #637, #619).
- [x] 100 Hold Shift while held.
- [x] 101 Hold Alt while held.
- [x] 102 Hold Win while held.
- [x] 103 Volume up / down / mute (#195, #1294, #1743).
- [x] 104 Play / pause, next and previous track (#806, #393, #668).
- [x] 105 Task View (#387). Older as a drag action, now a click action too.
- [x] 106 Show desktop (#1340).
- [x] 107 Desktop left / right.
- [x] 108 Switch to last app, a single Alt+Tab (#1749, #1897, #1415).
- [x] 109 Close tab, reopen closed tab, new tab.
- [x] 110 Refresh.
- [x] 111 Minimize and maximize / restore the window under the cursor.
- [x] 112 Screenshot (snip, Win+Shift+S) (#756).
- [x] 113 Lock PC.
- [x] 114 Cut, undo, redo, select all.
- [x] 115 Zoom in / out as one Ctrl+wheel notch, which every app understands.
- [x] 116 Close the window under the cursor (never the desktop or taskbar).
- [x] 117 Copy / paste (#105). Older.
- [x] 118 Back / Forward that works in VS Code and browsers (#1165, #1333, #456). Older.
- [x] 119 Injected arrow and Win keys carry the extended-key flag. Without it, Ctrl+Win+Left was sent as Ctrl+Win+Numpad4 and typed a digit with NumLock on.
- [ ] 120 Multi-step macros (#951, #602).
- [ ] 121 Auto clicker (#602).
- [ ] 122 Run a PowerShell / shell command with output hidden.
- [ ] 123 Brightness up / down (#1392). Needs WMI or DDC/CI.
- [ ] 124 Switch audio output device.
- [ ] 125 Mic mute toggle.
- [ ] 126 Toggle smooly's own pause from a button.
- [x] 127 Open the Windows clipboard history (Win+V).
- [x] 128 Emoji panel (Win+.).
- [x] 129 Snap window left / right (Win+Left / Win+Right).
- [x] 130 Move window to next monitor (Win+Shift+Arrow).
- [x] 131 Start menu / search.
- [x] 132 Notifications (Win+N).
- [ ] 133 Arrow key actions (#463, #996).
- [x] 134 Page up / page down / home / end.
- [ ] 135 DPI / pointer speed cycle button (#1605, #627).
- [ ] 136 Show the cursor finder (the shake effect) on demand.
- [ ] 137 Precision mode toggle (sticky, not only while held).
- [ ] 138 Group the action list with section headers once it passes 40 entries.

## F. Click and Drag

- [x] 139 Scroll (drag to pan) with release inertia (#28, #194, #1561). Older.
- [x] 140 Grab (hand pan). Older.
- [x] 141 Switch desktop, Task View, Navigate back / forward. Older.
- [x] 142 Precision (slow pointer while held). Older.
- [x] 143 Gesture (flick up/down/left/right). Older.
- [x] 144 Autoscroll in every app, like the browser middle-click autoscroll (#1834, #1809).
- [x] 145 Zoom by dragging up / down (#1699, #664).
- [x] 146 Volume by dragging up / down (#1392).
- [x] 147 Drag works when mouse software injects motion (Razer Synapse, tablets, RDP). Older.
- [ ] 148 Custom shortcuts per drag direction (#1052, #1210, #1098, #1378).
- [ ] 149 Drag to scroll uses the Scrolling page speed and smoothness (#434).
- [ ] 150 Autoscroll anchor indicator (the round pan icon) like browsers draw.
- [ ] 151 Autoscroll speed setting.
- [ ] 152 Rotate gesture for apps that accept it (#664).
- [ ] 153 Click + Drag on a primary button with modifier (#2005).
- [ ] 154 Desktop switch distance setting (#469).

## G. Click and Scroll

- [x] 155 Horizontal scroll, Zoom, Fast scroll. Older.
- [x] 156 Volume (#979, #471, #462, #1188, #1207, #1731).
- [x] 157 Switch tabs.
- [x] 158 Switch desktop (#26).
- [x] 159 Hi-res wheels count steps by full notches for volume / tabs / desktops.
- [ ] 160 Keyboard shortcut per scroll direction (#1516, #1326, #1056).
- [ ] 161 App switcher scrolling (hold Alt+Tab while scrolling) (#363, #252).
- [ ] 162 Brightness on scroll.
- [ ] 163 Undo / redo on scroll.

## H. Gestures

- [x] 164 Fire the flick the moment the direction is clear. Older.
- [x] 165 New flick actions: tabs, refresh, last app, minimize, maximize, mute, snip, lock, undo, redo.
- [ ] 166 Diagonal flick directions.
- [ ] 167 Two-stage flick (flick then continue for a second action).
- [ ] 168 Gesture trail overlay while drawing a flick.
- [ ] 169 Mouse gestures with shapes (L, Z), browser-extension style.

## I. Reliability

- [x] 170 Recover after sleep: re-hook, re-apply cursors, pointer speed and acceleration (#1255, #1299, #330).
- [x] 171 Recover after unlock and session switch (#93, #789, #624, #622, #550, #769, #773, #317, #230).
- [x] 172 Drop a half-finished press on lock, so Precision, held keys and held buttons can't get stuck (#141).
- [x] 173 Recover after display changes (#330).
- [x] 174 Re-install the hook before removing the old one, so the watchdog never leaves a gap.
- [x] 175 Watchdog re-hook every 2 minutes against Windows silently dropping slow hooks (#1313, #1247, #522). Older.
- [x] 176 Single instance; no double hooks from duplicate autostart entries. Older.
- [x] 177 Keep config.ini.bak and restore it when config.ini goes missing (#1510, #863, #1568, #480).
- [x] 178 Stored settings clamped on load, so a hand-edited or newer config can't index past a table.
- [x] 179 Re-add the tray icon after recovery (Explorer restarts).
- [x] 180 Release any held modifier or mouse button when smooly exits.
- [x] 181 Crash minidump in %APPDATA%\smooly, and put back cursors, held keys and pointer speed on a crash (#988, #1029, #925).
- [ ] 182 Detect a dead hook directly (no events for N seconds while the cursor moves) instead of relying on the timer.
- [x] 183 Handle "TaskbarCreated" to re-add the tray icon on every Explorer restart.
- [ ] 184 Coexist with Logitech Options+ / Razer Synapse: detect them and warn about double smoothing (#1141, #635, #990, #1422).

## J. Devices

- [ ] 185 Per-device profiles via Raw Input device handles (#640, #1517, #864, #675, #982, #945, #1374, #1282, #1275, #488).
- [ ] 186 Buttons 6-9 and the MX Master thumb / gesture button (#226, #253, #450, #885, #1220, #316, #1252, #1253). Windows only reports X1/X2 to hooks; needs Raw Input HID parsing or HID++ for Logitech.
- [ ] 187 Logitech HID++ for SmartShift and thumb wheel modes (#406, #1277).
- [ ] 188 Ignore pen / tablet wheel events (#1233, #249).
- [-] 189 Fast user switching per macOS user (#93). Windows hooks are per session already; covered by item 171.
- [-] 190 Universal Control / Sidecar / iPhone Mirroring (#365). Apple-only.

## K. Pointer and cursor

- [x] 191 Pointer speed and "enhance pointer precision" off (#14, #460, #403, #254, #1796). Older.
- [x] 192 Shake to locate. Older.
- [ ] 193 Custom pointer acceleration curve (#14).
- [ ] 194 Per-app pointer speed (#876).
- [ ] 195 Shake sensitivity and size setting.

## L. App and settings

- [x] 196 Master pause from the tray, the General page and Ctrl+Alt+Shift+S (#1140, #632, #458, #804, #639, #1622).
- [x] 197 Back up and restore settings to a file (#1312, #1879, #1600, #631).
- [x] 198 Long dropdowns scroll and stay on screen.
- [ ] 199 Profiles / presets switchable from the tray (#770, #859, #388, #794).
- [ ] 200 Settings search box and a first-run tour.
