# smooly

**Make any mouse feel premium on Windows, macOS and Linux.** smooly adds momentum
scrolling, button remapping, gestures, pointer tuning and per-app profiles in one
small native app that lives in the tray (the menu bar on macOS).

One C++ engine per platform, one Qt Quick settings window for all three:

| | Windows 10/11 | macOS 12+ | Linux (X11 and Wayland) |
|---|---|---|---|
| How it sees the mouse | low-level hooks | event tap (Accessibility) | evdev grab + a uinput virtual pointer |
| Momentum scrolling, speed, acceleration, glide | ✓ | ✓ (real wheels; trackpads untouched) | ✓ (hi-res wheel events) |
| Modifier + wheel, tilt wheel, Shift + wheel | ✓ | ✓ | ✓ |
| Buttons: click / double / triple / hold, Click + Scroll, Click + Drag, flicks, shapes, macros | ✓ | ✓ (Spaces and Mission Control drags swipe like a trackpad) | ✓ (no window drag, rotate, on-screen trail) |
| Per-app rules and profiles | ✓ program, path, class, title | ✓ bundle id or app name | ✓ window class / title (Hyprland, X11) |
| A profile per mouse | ✓ | ✓ | ✓ |
| Pointer speed, custom acceleration curve | ✓ | system setting | curve ✓, speed is the desktop's |
| Shake to find the pointer | ✓ | system feature | ✓ on Hyprland |
| Cursor themes and pointer size | ✓ | | ✓ (GNOME, KDE, Hyprland, Sway, Cinnamon, MATE) |
| Logitech HID++ (thumb button, SmartShift) | ✓ | | |
| Updates | in-app | Releases | Releases |

## Tune your wheel

Open **Scrolling** and try Natural, Responsive, Smooth or Precision. Scroll over the two columns to compare a native wheel step with the current settings. The preview simulates wheel input locally. Speed sets distance, glide changes how long the motion lasts, and acceleration adds distance on repeated turns. **Restore defaults** resets the preset controls in the current profile. It keeps direction, zoom, button mappings and trackpad settings.

If a viewer zooms too fast, add it under **Apps** and select **Native (unsmoothed)**. Choose **Scroll in whole notches** for apps that need full steps but still benefit from acceleration. **Smooth scrolling** follows the profile and overrides automatic viewer handling. On Windows, recognized viewers receive plain vertical wheel turns without smoothing by default. **Zoom sensitivity** scales the Smooth zoom modifier and macOS wheel pinch. It leaves the viewer’s own zoom and discrete zoom shortcuts alone.

Under **General → Status**, check the last detected foreground app, the matching rule and the profile that applies when you return to it. On desktops without foreground detection the app field shows a dash. **Copy diagnostics** puts version, platform, rule flags and numeric settings on the clipboard. It omits names, paths, commands and window titles. Nothing is uploaded. If you report a zoom problem, include the viewer and OS, whether you held a key, and what happens with smooly paused.

Change the interface language under **General → Language**. See the [translation guide](docs/TRANSLATING.md) to suggest a correction or add another language.

---

## Features

The full list, as the Windows build has it. The table above says what each other platform leaves out.

### 🖱️ Smooth scrolling
- **Momentum scrolling**: chunky wheel notches become smooth, eased motion.
  Smoothness from *Low* (snappy) to *Buttery* (long glide), plus a **Glide**
  slider that stretches or shortens any preset. Short scrolls stay responsive.
- **Glide and momentum**. A short ramp gets the wheel moving on the first frame.
  Repeated turns build on the current velocity. The cruise lasts longer between
  reading-speed turns and shortens during a fast spin. The coast eases to zero,
  with its distance calculated from elapsed time so the same turn travels the
  same distance across refresh rates. Glide stretches the coast more than the
  initial response. Dragging and release inertia use separate friction curves.
- **Paced to the screen**: frames match the refresh rate of the monitor under
  the cursor (60 to 240 Hz). Messages per notch, measured by the test harness in
  `tests/physics_test.cpp`:

  | Smoothness | 60 Hz | 120 Hz | 144 Hz | Glide at 120 Hz |
  |---|---|---|---|---|
  | Low | 8 | 16 | 19 | 142 ms |
  | Medium | 11 | 22 | 26 | 200 ms |
  | High | 14 | 27 | 32 | 258 ms |
  | Very High | 18 | 34 | 39 | 325 ms |
  | Buttery | 22 | 42 | 49 | 417 ms |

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
  then eases back. Sensitivity and size are adjustable. On Windows the zoom runs on a
  spring (a small overshoot, then it settles) and the arrow leaves a short motion trail
  while it moves; it's drawn from the theme's largest frame, so it stays sharp.

### 🎨 Cursor
- **14 vector cursor themes**: Onyx (black arrow, white rim, the classic desktop look),
  Pearl, Graphite, Ocean, Rose, Mint, Sunset, Violet, Neon and high-visibility Contrast,
  drawn for smooly, plus **HugeIcons** and **Phosphor** (light and dark) built from those
  open icon sets. Every cursor role is covered: arrow, help, busy, text, resize, move,
  link (a glove hand), pen, pin, person, open and grabbing hands.
- **Vector themes work offline** and render locally at multiple sizes for standard and high-DPI displays.
- **Pointer size slider** (50–400 %), like macOS' Pointer size.
- **Add cursor pack…**: any Windows `.cur`/`.ani` pack you've downloaded. On Linux smooly
  converts it into a cursor theme for your desktop.
- On Windows and in the Linux AppImage, Amber, Linux (Sharp), macOS Light and macOS Dark
  download on first use. The picker shows each download size. The app verifies the pack
  and caches it locally for later use. Other Linux builds bundle these themes by default.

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
  rotate, resize the window under the pointer (macOS), or a custom action per
  wheel direction.
- **Click + Drag**: pan with release inertia, grab, **autoscroll** with an anchor
  indicator, zoom or volume drag, switch desktop, Task View (on macOS a real
  trackpad swipe: the Space slides with the hand and Mission Control opens as far
  as you drag, then finishes or springs back on release), back / forward swipes,
  precision, **move or resize the window**, **rotate** (a two-finger touch rotation
  for photo viewers, maps and drawing apps), **flick gestures** with an action per
  direction (8 directions once a diagonal is mapped; pause mid-drag and flick again
  for a second action), or **shapes**: draw an L, a V, a Z, an N or any two-stroke
  turn and the action fires when the button is let go, so shapes never fight the
  instant flicks. A trail follows the pointer while drawing.
- A stationary hold can share a button with flicks or shapes. Once you use
  Click + Scroll, small pointer movements won't start a new drag on that press.
  Mute and Play / Pause fire once per hold or continuous tilt, even with repeat enabled.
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
  from the tray / menu bar.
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
- smooly checks once a day and asks before installing a new version: **Install and
  Relaunch**, **Skip This Version** or **Later**. **Check for Updates…** is in the tray /
  menu-bar menu and on the About page; **Check automatically** is on the General page.
- macOS uses Sparkle, Windows (installed copy) WinSparkle, and the Linux AppImage its own
  updater that swaps the AppImage in place. Every update is checked against an Ed25519
  signature before it runs, so a tampered download is refused.
- Installed with Homebrew, Scoop, the AUR or Nix, smooly leaves updates to that package
  manager.

### ⏸️ Pause, search, backup, recovery
- **Ctrl+Alt+Shift+S** pauses and resumes everything (also in the tray menu, on the
  General page, or from a button). **Ctrl+Alt+S** opens settings.
- **Back up / restore settings** to an `.ini` file, profiles included. smooly also
  keeps `config.ini.bak` and falls back to it if the config goes missing.
- After sleep, unlock, a session switch or a display change, smooly re-installs its
  hook, drops any half-finished press and re-applies cursors and pointer settings.
  A watchdog re-installs the hook if Windows drops it.

---

## Install

**macOS and Linux**

```sh
curl -fsSL https://raw.githubusercontent.com/panelab/smooly/master/install.sh | sh
```

**Windows** (PowerShell)

```powershell
irm https://raw.githubusercontent.com/panelab/smooly/master/install.ps1 | iex
```

The script picks the right package for your system: Homebrew on macOS (or the disk image
without it), Scoop on Windows (or the installer), the AUR on Arch-based systems, a module
snippet on NixOS, and the AppImage everywhere else. Or install it yourself:

| System | Command |
|---|---|
| macOS (Homebrew) | `brew tap panelab/smooly https://github.com/panelab/smooly && brew install --cask smooly` |
| Windows (Scoop) | `scoop bucket add smooly https://github.com/panelab/smooly && scoop install smooly` |
| Arch, Omarchy, Manjaro, EndeavourOS | `paru -S smooly-bin` (prebuilt) or `paru -S smooly` (from source) |
| NixOS | the flake: see [NixOS](#nixos) |
| Any Linux | the AppImage below |

Downloads are on **[Releases](https://github.com/panelab/smooly/releases)**.

### Windows
- `smooly-x.y.z-setup.exe`: installer (Start-menu entry, optional start with Windows).
- `smooly-x.y.z-portable.zip`: unzip and run `smooly.exe`.

Settings live in `%APPDATA%\smooly\config.ini` (unchanged from earlier versions, so
an upgrade keeps them). smooly can't affect apps running as administrator; Windows
blocks that.

### macOS
Open `smooly-x.y.z-macos.dmg` and drag smooly to Applications. On first launch macOS
asks for **Accessibility** access (System Settings › Privacy & Security ›
Accessibility); smooly needs it to see and send mouse events, and picks it up as soon
as you come back to its window. Settings live in `~/.config/smooly/config.ini`.

After an update, macOS can show smooly as allowed while still refusing it: the switch
belongs to the previous copy. Select smooly in that list, remove it with **−**, and
allow it again.

### Linux
`smooly-x.y.z-x86_64.AppImage` runs on any distribution. smooly reads your mouse
below the compositor, so it needs access to the mice once. If it doesn't have it, the
window and the tray icon say so (and the log: `journalctl --user -u smooly`), and
**Allow access…** fixes it with your password, working right away, without logging out.
By hand:

```sh
sudo cp 70-smooly-mice.rules 99-smooly-uinput.rules /etc/udev/rules.d/
sudo udevadm control --reload && sudo udevadm trigger
```

`70-smooly-mice.rules` lets whoever sits at the computer read their **mice** (not
keyboards), the way logind already hands out `/dev/uinput`. smooly's own Ctrl / Alt +
wheel actions and key + button combinations also need the keyboard; for those add
yourself to the `input` group (`sudo usermod -aG input $USER`, then log out and back in).
That group can read every keyboard, so it's your call.

The rules are in `smooly-x.y.z-linux-setup-files.tar.gz`, along with a systemd user
unit if you'd rather run it as a service (`systemctl --user enable --now smooly`).
No root at run time, no kernel module, no compositor patch. Settings live in
`~/.config/smooly/config.ini`; a config from the old Rust **smooly-linux**
(`config.toml`) is imported on first launch.

Your mice reach the desktop as `smooly virtual pointer`. On Hyprland, a `device { }`
block keyed to the old mouse name no longer applies: move those settings to `input { }`.
Pick **one** place to reverse scrolling (smooly or the desktop), not both.

On Wayland (Hyprland, GNOME, KDE, Sway…) the window is a native Wayland window; XWayland
is only the fallback, so smooly opens even when XWayland is off or its socket is gone.
`QT_QPA_PLATFORM=xcb` forces X11 if you ever need it.

The one-line installer does all of this for the AppImage: it puts it in
`~/.local/share/smooly`, adds `smooly` to `~/.local/bin` and your app launcher, installs the
udev rules, adds you to `input` (asks for sudo once) and starts smooly with your session.
`SMOOLY_UNINSTALL=1` with the same command removes it again.

#### Arch, Omarchy and other Arch-based systems
`smooly-bin` (the release AppImage, unpacked to `/opt/smooly`) or `smooly` (built from
source against your Qt) on the AUR. Both install the udev rules (your mice work at once),
load `uinput` at boot and ship the user service. Then:

```sh
systemctl --user enable --now smooly  # start with your session (Hyprland, KDE, GNOME…)
sudo usermod -aG input $USER          # optional: keyboard combinations; log out and back in
```

#### NixOS
```nix
# flake.nix
inputs.smooly.url = "github:panelab/smooly";

# in your nixosSystem modules
smooly.nixosModules.default
{
  programs.smooly.enable = true;                # app, udev rules (mice), uinput, user service
  users.users.<you>.extraGroups = [ "input" ];  # optional: keyboard combinations
}
```

`nix run github:panelab/smooly` tries it without installing (it still needs the udev
rules, or the `input` group, and `/dev/uinput` access).

#### Other distributions
Fedora, openSUSE, Debian, Ubuntu, Void and the rest: the AppImage, through the installer
script or by hand as above. Without FUSE 2 (`libfuse2`) the script unpacks the AppImage
instead of running it in place.

---

## Using it

Launch smooly. The settings window opens and smooly keeps running in the tray / menu
bar (Enabled, Profile, Ignore the app in front, Quit). Closing the window only hides
it, and smooly frees the window's memory a minute later.

- **General**: the master switch, start at login, profiles, backup / restore.
- **Buttons**: move the pointer into the **+** field and click any mouse button
  (hold a key or another button for a combination). Each button gets rows for Click,
  Double Click, Hold, Click and Scroll, Click and Drag and more.
- **Scrolling**, **Pointer**, **Apps**, **About**.

Everything applies live. **Ctrl+Alt+Shift+S** pauses and resumes smooly (Windows),
`smooly --toggle` does the same from a shell or a desktop shortcut on any platform.

---

## Build from source

Needs CMake 3.21+, a C++17 compiler and Qt 6.4+ (Core, Gui, Widgets, Qml, Quick,
QuickControls2, Svg).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- Windows: MSVC 2022 with Qt for MSVC; `windeployqt build\src\app\smooly.exe` makes it portable.
- macOS: Xcode command line tools; `macdeployqt build/src/app/smooly.app` bundles Qt.
  Add `-DSMOOLY_CODESIGN_IDENTITY="Apple Development: …"` to sign every build the same
  way, so the Accessibility permission survives rebuilds.
- Linux (Debian/Ubuntu): `apt install qt6-base-dev qt6-declarative-dev qt6-svg-dev
  qt6-wayland qml6-module-qtquick-controls qml6-module-qtquick-layouts
  qml6-module-qtquick-dialogs`.
  Fedora/RHEL: `dnf install qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtsvg-devel
  qt6-qtwayland`. Arch: `pacman -S qt6-base qt6-declarative qt6-svg qt6-wayland`.
  Without the Qt Wayland plugin the app needs XWayland on a Wayland desktop.
- Linux AppImage: `DESTDIR=AppDir cmake --install build`, then
  `scripts/linux_appimage.sh AppDir <version>` with linuxdeploy and linuxdeploy-plugin-qt
  next to it (what the release job runs).
- `-DSMOOLY_STUB_ENGINE=ON` builds the app with an engine that touches no device,
  for UI work. `SMOOLY_HOME=<dir>` keeps every run's settings away from your real
  ones; `SMOOLY_SHOT_DIR=<dir>` screenshots each page and prints how long it took.
- **Updates:** Sparkle (macOS) and WinSparkle (Windows) are downloaded at configure time
  and built in; Linux uses `src/app/updater_linux.cpp`. `-DSMOOLY_UPDATER=OFF` leaves the
  updater out, as distribution packages do. Each release publishes `appcast.xml`,
  `appcast-windows.xml` and `appcast-linux.xml`, signed with the `SPARKLE_ED_PRIVATE_KEY`
  repository secret; the app reads its feed from the latest release. Keep
  `project(VERSION)` in `CMakeLists.txt` equal to the tag: the release job checks this.
- **Packages:** after a release, the workflow writes `Casks/smooly.rb`, `bucket/smooly.json`
  and `packaging/aur/*` with `scripts/packages.py` and commits them to `master`. Add an
  `AUR_SSH_PRIVATE_KEY` secret to push the AUR packages too.

### Layout

- `src/core/`: settings model (`config.h`), `config.ini` storage and profiles
  (`store`, `ini`), scroll physics (`physics.h`), shape reader (`shapes.h`), and the
  engine interface (`engine.h`). Portable, no Qt.
- `src/engine/win/`: hooks, SendInput, cursor themes, Logitech HID++ (`hidpp.h`),
  audio / brightness (`sysctl.h`), touch rotation (`touch.h`).
- `src/engine/mac/`: CGEventTap engine; key and scroll-phase logic in plain C++.
- `src/engine/linux/`: evdev / uinput engine, Hyprland and X11 focus tracking.
- `src/app/`: the Qt Quick app: tray, single instance, settings window (`qml/`).
- `tests/`: physics, shapes, store, plus per-engine tests (the Linux one drives the
  real kernel through uinput when it can).
- `installer/`, `packaging/`: Inno Setup, Winget, Scoop, the Linux udev rule,
  systemd unit and desktop entry.
- `tools/`: `cursorgen` (the vector cursor themes, see below), the PNG cursor pipeline,
  `btnprobe` (what Windows' hooks see from your mouse).

### Cursor themes

The themes are drawn in `tools/cursorgen/cursorgen.py`. Git keeps the SVG masters
(`cursors/<Theme>/svg`, which Linux renders at run time); the Windows `.cur`/`.ani` files
are rendered from them, in CI before staging, or locally:

```sh
python3 -m venv .venv && .venv/bin/pip install resvg-py pillow
.venv/bin/python tools/cursorgen/cursorgen.py              # all themes (~25 s on 14 cores)
.venv/bin/python tools/cursorgen/cursorgen.py --preview sheet.png Onyx
```

Icon themes take their art from [Iconify](https://iconify.design); fetched icons are kept
in `tools/cursorgen/icons/` with their licence, so builds work offline.

---

## License

MIT, see [`LICENSE`](LICENSE). Bundles **Bibata** cursors (GPL-3.0 / OFL 1.1) and cursor
themes built from **Hugeicons** (MIT) and **Phosphor** (MIT) icons; see
`cursors/ATTRIBUTION.txt`.
