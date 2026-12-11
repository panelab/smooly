# smooly

**Make any mouse feel premium on Windows.** smooly adds buttery momentum
scrolling, pointer tuning, macOS-style shake-to-find, cursor themes, and
button remapping — in one tiny (~1 MB), native app that
lives in your tray.

<!-- Add a screenshot: docs/screenshot.png -->

---

## Features

### 🖱️ Smooth scrolling
- **Momentum scrolling**: chunky wheel notches become smooth, eased motion.
  Smoothness from *Low* (snappy) to *Buttery* (long glide); short scrolls stay
  responsive (no creeping tail).
- **Physical deceleration**: every notch cruises at a constant speed and then
  hands off to a real drag curve (`v' = −a·v^b`), the same hybrid model
  [Mac Mouse Fix](https://github.com/noah-nuebling/mac-mouse-fix) uses. The
  asymptotic tail is what makes a glide feel like momentum instead of a timed
  animation landing on a mark. Sustained scrolling keeps accelerating from the
  speed already on the axis, and a direction change resets it instantly.
- **Paced to your screen**: frames match the refresh rate of the monitor under
  the cursor (60 to 240 Hz), so a 144 Hz panel gets 144 evenly spaced steps.
- **Hi-res and free-spinning wheels** scroll the right distance: a message worth
  an eighth of a notch moves an eighth of a notch.
- **Glides stop when they should**: a click, a newly pressed Ctrl / Shift / Alt,
  or moving onto another app ends the glide, so the tail never turns into a zoom
  or scrolls a window you only passed over.
- **Speed & acceleration**: five speeds from *Low* to *Max*; acceleration builds
  with *sustained* fast scrolling, so a quick flick doesn't overshoot.
- **Direction**: reverse vertical and horizontal separately. Reverse keeps working
  with smoothing turned off.
- **Tilt / thumb wheel**: smooth sideways scrolling, native, or use each tilt as a
  button (Back / Forward, switch tabs, switch desktop, volume).
- **Shift + wheel → horizontal**.
- **Works in every app**. Drop-down lists and menus keep their native
  one-item-per-notch wheel.

### 🎯 Pointer
- Set the **OS pointer speed** and **disable "enhance pointer precision"** for
  linear 1:1 movement.
- **Shake to locate** — wiggle the mouse and the cursor smoothly zooms up so you
  can find it, then eases back (the macOS trick).

### 🎨 Cursor
- Bundled **cursor themes** (macOS-like light/dark, Linux-sharp, Amber) in
  **Small / Regular / Large / Extra-Large**, or drop your own `.cur`/`.ani` pack.

### 🔘 Buttons (remapping & gestures)
Register any side button (middle / back / forward) and bind:
- **Click**, **Double-Click**, **Triple-Click**, **Hold** to one of 50 actions:
  middle click, back / forward, copy / cut / paste / undo / redo, a captured
  **keyboard shortcut**, **type text**, **open a program, file or URL**, **hold
  Ctrl / Shift / Alt / Win** while the button is down, media and volume keys, Task
  View, show desktop, switch desktops, switch to the last app, close / reopen / new
  tab, refresh, minimize / maximize / close the window under the cursor, snip,
  lock, clipboard history, emoji panel, snap and move windows, page keys.
- **Click + Scroll**: horizontal scroll, zoom, fast scroll, volume, switch tabs,
  switch desktops.
- **Click + Drag**: pan the page (with release inertia), grab, **autoscroll** in
  any app, zoom or volume by dragging up and down, switch desktop, Task View,
  back / forward swipes, precision (slow pointer), or **flick gestures** with an
  action per direction.
- **Timing you control**: hold delay, double-click speed (or the Windows
  setting), drag sensitivity, and an *Invert drag direction* switch, shared by
  every button.
- **Fires as early as it can**: if a button has nothing else mapped (no
  double-click, hold, drag or scroll), its click fires on the *press* instead of
  waiting for the release, so a remap never feels a beat behind your finger.

### ⌨️ Wheel modifiers
- Choose what **Ctrl + wheel** and **Alt + wheel** do: leave them **Native** (so
  Ctrl keeps zooming), or make them **Turbo**, **Precise**, or **scroll sideways**.
- On *Native*, the notch passes through **unsmoothed** — smoothing a zoom would
  turn one step into a dozen.

### 🔄 Updates
- **Check for updates** on the About page asks this repo's GitHub releases, and if a
  newer version exists it downloads the installer and runs it silently — smooly closes
  and reopens on the new version.
- **Check automatically** (General page, on by default) does the same check quietly a
  few seconds after login, and only speaks up when there's actually something newer.
- Downloads are restricted to `https://github.com/…` release URLs, and installing
  always asks first — it closes the app and runs an installer.

### 🚫 Per-app exclusions
- Add any program on the **General** page, by browsing or from the list of apps
  running now, and choose what it gets back: **everything**, **scrolling only**
  or **buttons only**. Handy for games, Blender and CAD apps that own the middle
  button, or apps with their own smooth scrolling.
- The wheel and buttons follow the window **under the cursor**, which is where
  Windows sends them, so a background app you scroll over is treated correctly.

### ⏸️ Pause, backup, recovery
- **Ctrl+Alt+Shift+S** pauses and resumes everything (also in the tray menu and on
  the General page). **Ctrl+Alt+S** always opens settings.
- **Back up / restore settings** to an `.ini` file. smooly also keeps
  `config.ini.bak` and falls back to it if the config goes missing.
- After sleep, unlock, a session switch or a display change, smooly re-installs its
  hook, drops any half-finished press and re-applies cursors and pointer settings.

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
- `smooly-x.y.z-setup.exe` — installer (adds Start-menu entry, optional run-at-startup).
- `smooly-x.y.z-portable.zip` — unzip and run `smooly.exe`, no install.

Releases are **code-signed** (SignPath Foundation), so there's no "unknown
publisher" warning.

---

## Using it

Launch smooly — the settings window opens and it keeps running in the **tray**
(right-click the tray icon for Enabled / Quit). Closing the window just hides it.
Everything applies live and is saved to `%APPDATA%\smooly\config.ini`.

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

- `smooth.cpp` — engine (scroll physics, pointer, cursor, buttons) + the
  custom-drawn dark UI.
- `config.h` — tunables & presets.
- `cursors/`, `fonts/` — bundled assets (ship next to the exe).
- `installer/smooly.iss` — Inno Setup installer.
- `.github/workflows/` — CI + signed release pipeline.
- `packaging/` — Scoop & Winget manifests.

---

## License

MIT — see [`LICENSE`](LICENSE). Bundles the **Inter** font (SIL OFL 1.1) and
**Bibata** cursors (GPL-3.0 / OFL 1.1); see their license files under `fonts/`
and `cursors/`.
