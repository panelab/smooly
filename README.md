# smooly

**Make any mouse feel premium on Windows.** smooly adds momentum scrolling,
pointer tuning, shake-to-find, cursor themes, button remapping, gestures and
per-app profiles in one small native app that lives in the tray.

<!-- Add a screenshot: docs/screenshot.png -->

---

## Features

### 🖱️ Smooth scrolling
- **Momentum scrolling**: chunky wheel notches become smooth, eased motion.
  Smoothness from *Low* (snappy) to *Buttery* (long glide), plus a **Glide**
  slider that stretches or shortens any preset. Short scrolls stay responsive.
- **Physical deceleration**: every notch cruises at a constant speed and then
  hands off to a drag curve (`v' = -a·v^b`). The tail is integrated in closed
  form, so a glide ends exactly where it should with no jump on the last frame.
  Sustained scrolling keeps accelerating from the speed already on the axis, and
  a direction change resets it instantly.
- **Paced to the screen**: frames match the refresh rate of the monitor under
  the cursor (60 to 240 Hz). Messages per notch, measured by the test harness in
  `tests/physics_test.cpp`:

  | Smoothness | 60 Hz | 120 Hz | 144 Hz | Glide at 120 Hz |
  |---|---|---|---|---|
  | Low | 10 | 20 | 24 | 167 ms |
  | Medium | 13 | 26 | 30 | 217 ms |
  | High | 17 | 34 | 39 | 283 ms |
  | Very High | 19 | 36 | 42 | 308 ms |
  | Buttery | 23 | 44 | 52 | 383 ms |

- **Hi-res and free-spinning wheels** scroll the right distance: a message worth
  an eighth of a notch moves an eighth of a notch.
- **Glides stop when they should**: a click, a newly pressed Ctrl / Shift / Alt,
  or moving onto another app ends the glide, so the tail never turns into a zoom
  or scrolls a window I only passed over. One notch against a running glide stops
  it dead, like resting a finger on a trackpad, and moving the mouse can stop it too.
- **Speed and acceleration sliders**: distance per notch (30 to 600 units),
  acceleration strength and how many quick notches it takes to reach full
  acceleration. A quick flick doesn't overshoot.
- **Direction**: reverse vertical and horizontal separately. Reverse keeps working
  with smoothing turned off.
- **Tilt / thumb wheel**: smooth sideways scrolling, native, tabs, desktops or
  volume, or use each tilt as a button with the full action list.
- **Logitech SmartShift**: always ratchet, always free spin, or ratchet that frees
  on a fast flick (three thresholds), set over HID++ without Logitech's software.
- **Apps that take every message as a notch** (old Java, VB6, some Win32 controls)
  get detected: smooly watches the window's scroll bar, and when it jumps a full
  notch per message it offers to scroll that app in **whole notches**, still with
  momentum.
- **Shift + wheel scrolls sideways**. Drop-down lists and menus keep their native
  one-item-per-notch wheel. Pen and touch input is left alone.

### ⌨️ Wheel modifiers
- **Ctrl + wheel** and **Alt + wheel** can stay **Native** (so Ctrl keeps zooming)
  or become **Turbo**, **Precise**, **scroll sideways**, **page by page** or
  **smooth zoom**. Turbo and Precise strength are sliders.

### 🎯 Pointer
- Set the **OS pointer speed** and turn off **enhance pointer precision** for
  linear 1:1 movement. Both can differ per profile, so one app can get its own
  pointer speed.
- **Custom acceleration curve**: sensitivity, acceleration, top speed and the hand
  speed where the boost starts. smooly applies it live from the mouse's own counts,
  so there's no registry curve and no sign-out. Games that hide or lock the pointer
  get raw movement untouched.
- **Shake to locate**: wiggle the mouse and the cursor grows so it's easy to find,
  then eases back. Sensitivity and size are adjustable.

### 🎨 Cursor
- Bundled **cursor themes** (macOS-like light/dark, Linux-sharp, Amber) in
  **Small / Regular / Large / Extra-Large**, or drop in any `.cur`/`.ani` pack.

### 🔘 Buttons
Register middle, back, forward, either tilt direction, the **Logitech thumb
(gesture) button and wheel-mode button** (over HID++, no Logitech software
needed; smooly stays out of the way when Options+ or G HUB is running), a **modifier + button**
(Ctrl + Back), a **chord** (Back held, then Forward) or **left button with a
modifier**. Each registered button gets a pill I can rename, and the capture box
shows the last button pressed. Per button:
- **Click**, **Double**, **Triple**, **Hold**, **Repeat while held** and
  **Release after hold**, each bound to one of 65 actions in a grouped menu:
  middle click, back / forward, clipboard and undo keys, a captured **keyboard
  shortcut**, **type text**, **open a program, file or URL**, **run a command
  hidden**, **macro**, hold Ctrl / Shift / Alt / Win, media and volume, **mute
  microphone**, **next audio output**, **brightness**, arrows and page keys, Task
  View, desktops, tabs, window snap / move / minimize / close, snip, lock,
  **cycle pointer speed**, **find the cursor**, **precision mode**, **auto-click
  while held** and **pause smooly**.
- **Click + Scroll**: horizontal scroll, zoom, fast scroll, volume, tabs,
  desktops, brightness, **app switcher** (Alt+Tab while scrolling), undo / redo,
  rotate, or a custom action per wheel direction.
- **Click + Drag**: pan with release inertia, grab, **autoscroll** with an anchor
  indicator, zoom or volume drag, switch desktop, Task View, back / forward swipes,
  precision, **move or resize the window**, **rotate** (a two-finger touch rotation
  for photo viewers, maps and drawing apps), **flick gestures** with an action per
  direction (8 directions once a diagonal is mapped; pause mid-drag and flick again
  for a second action), or **shapes**: draw an L, a V, a Z, an N or any two-stroke
  turn and the action fires when the button is let go, so shapes never fight the
  instant flicks. A trail follows the pointer while drawing.
- **Timing**: hold delay and double-click speed globally or per button, drag
  sensitivity, autoscroll speed, desktop switch distance, invert drag, and a
  **debounce** filter for worn switches that double-click on their own.
- **Fires as early as it can**: if a button has nothing else mapped (no double,
  hold, drag or scroll), its click fires on the *press* instead of waiting for the
  release.
- A ring flashes around the cursor when a Hold fires.
- **Alt + left drag** moves or resizes the window under the cursor.

### 🧩 Macros
The Macro action runs steps separated by commas:
`ctrl+c, wait 100ms, alt+tab, "typed text", click, double click, right click,
back, forward, open notepad.exe, run powershell -c ...`

### 📁 Profiles, apps and mice
- **Profiles**: every scroll, pointer and button setting can differ per profile.
  Pick the profile shown in the settings window on the General page, or pin one
  from the tray.
- **Apps and mice list**: match an app by exe name, full path with wildcards
  (`C:\Games\*`), window class (`class:SunAwtFrame`) or title
  (`title:*Figma*`), or a specific mouse (`device:VID_046D&PID_C52B`). Each rule
  ignores everything, ignores scrolling, ignores buttons, scrolls in whole notches,
  or switches to a profile. **Only in listed apps** turns smooly off everywhere else.
- Known conflicts (Blender, CAD apps, games) get a one-time suggestion to add a
  rule, and smooly warns when Logitech Options+, Razer Synapse or similar tools
  are also smoothing the wheel.
- The wheel and buttons follow the window **under the cursor**, which is where
  Windows sends them.

### 🔄 Updates
- **Check for updates** on the About page asks this repo's GitHub releases, and if a
  newer version exists it downloads the installer and runs it silently. smooly
  closes and reopens on the new version.
- **Check automatically** (General page, on by default) does the same check
  quietly a few seconds after login.
- Downloads are restricted to `https://github.com/` release URLs, and installing
  always asks first.

### ⏸️ Pause, search, backup, recovery
- **Ctrl+Alt+Shift+S** pauses and resumes everything (also in the tray menu, on the
  General page, or from a button). **Ctrl+Alt+S** opens settings.
- **Ctrl+F** in the settings window searches every setting and jumps to it.
- **Back up / restore settings** to an `.ini` file, profiles included. smooly also
  keeps `config.ini.bak` and falls back to it if the config goes missing.
- After sleep, unlock, a session switch or a display change, smooly re-installs its
  hook, drops any half-finished press and re-applies cursors and pointer settings.
  A watchdog re-installs the hook if Windows drops it.

---

## Install

### Winget
```powershell
winget install NischalDahal.smooly
```

### Scoop
```powershell
scoop bucket add extras
scoop install smooly
```

### Installer / portable
Grab the latest from **[Releases](https://github.com/nischal-dahal/smooly/releases)**:
- `smooly-x.y.z-setup.exe`: installer (adds Start-menu entry, optional run-at-startup).
- `smooly-x.y.z-portable.zip`: unzip and run `smooly.exe`, no install.

Releases are **code-signed** (SignPath Foundation), so there's no "unknown
publisher" warning.

---

## Using it

Launch smooly. The settings window opens and it keeps running in the **tray**
(right-click the tray icon for Enabled, Profile, Ignore and Quit). Closing the window just hides it.
Everything applies live and is saved to `%APPDATA%\smooly\config.ini`, with
extra profiles in `profile-<id>.ini` next to it.

It installs a global mouse hook, so it works in every app. No admin needed except
it can't affect apps running **as administrator** (Windows blocks that).

---

## Build from source

Windows + a C++ toolchain (MinGW-w64 / w64devkit, or MSVC). No external libraries.

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

`build.ps1` auto-detects `g++` (PATH, w64devkit, msys2, MinGW) or MSVC and
produces a standalone `smooly.exe`. All tunables live in `config.h`.

- `smooth.cpp`: engine (hooks, buttons, gestures, pointer, cursor) and the
  custom-drawn dark UI.
- `physics.h`: scroll physics, shared with the tests.
- `sysctl.h`: microphone, audio output and brightness control.
- `hidpp.h`: Logitech HID++ (thumb buttons, SmartShift).
- `touch.h`: injected two-finger rotation.
- `shapes.h`: reads drawn shapes, shared with the tests.
- `config.h`: tunables and presets.
- `tests/`: headless checks for the scroll physics, the pointer curve and the shape
  reader (run in CI).
- `cursors/`, `fonts/`: bundled assets (ship next to the exe).
- `installer/smooly.iss`: Inno Setup installer.
- `.github/workflows/`: CI and the signed release pipeline.
- `packaging/`: Scoop and Winget manifests.

---

## License

MIT, see [`LICENSE`](LICENSE). Bundles the **Inter** font (SIL OFL 1.1) and
**Bibata** cursors (GPL-3.0 / OFL 1.1); see their license files under `fonts/`
and `cursors/`.
