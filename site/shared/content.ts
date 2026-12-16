// Everything the site says about smooly, in one place. The pages render it, and
// /llms.txt and /llms-full.txt print it as Markdown for AI assistants and crawlers, so
// a fact changed here changes everywhere. Facts follow the project README.

export const REPO = 'https://github.com/panelab/smooly'
export const RELEASES = `${REPO}/releases/latest`

export const tagline = 'Any mouse, trackpad smooth.'
export const summary =
  'smooly is a free, open-source mouse utility for macOS, Windows and Linux. It adds momentum (smooth) scrolling to any mouse wheel, remaps every mouse button to 65+ actions, turns click-and-drag into trackpad-style gestures for Spaces and Mission Control, and keeps separate settings per app and per mouse.'

export const stats = [
  { n: '60–240', u: 'Hz', d: 'Scrolling paced to your display' },
  { n: '65', u: '+', d: 'Actions for any button' },
  { n: '14', u: '', d: 'Vector cursor themes' },
  { n: '0', u: '', d: 'Frames drawn while idle' },
] as const

export type Point = { t: string; d: string }
export type Chapter = {
  id: string; n: string; kicker: string; title: string; em: string; lede: string
  points: Point[]
}

export const chapters: Chapter[] = [
  {
    id: 'scrolling', n: '01', kicker: 'Smooth scrolling',
    title: 'Notches in,', em: 'a glide out.',
    lede: 'A mouse wheel moves in clicks, so pages jump. smooly turns each notch into eased motion at your display’s refresh rate, then lets it coast to a stop the way a trackpad does. Short scrolls stay crisp; long ones build momentum.',
    points: [
      { t: 'Momentum scrolling', d: 'Five smoothness levels from Low (snappy) to Buttery (long glide), plus a Glide slider that stretches or shortens any of them.' },
      { t: 'Physical deceleration', d: 'Each notch cruises, then hands off to a drag curve integrated in closed form, so a glide ends exactly where it should with no jump on the last frame.' },
      { t: 'Paced to the screen', d: 'Frames match the refresh rate of the monitor under the pointer, from 60 to 240 Hz.' },
      { t: 'Hi-res and free-spinning wheels', d: 'A message worth an eighth of a notch moves an eighth of a notch, so Logitech MX and other hyper-scroll wheels feel right.' },
      { t: 'Glides stop when they should', d: 'A click, a modifier key or moving onto another app ends the glide. One notch against a running glide stops it dead, like resting a finger on a trackpad.' },
      { t: 'Speed, acceleration and precision', d: 'Distance per notch, how quickly fast scrolling builds up, and a Precision mode where slow turns scroll a fraction of a notch.' },
      { t: 'Direction and tilt', d: 'Reverse vertical and horizontal separately. Tilt and thumb wheels scroll sideways smoothly, or act as buttons.' },
      { t: 'Apps that misread the wheel', d: 'Old Java, VB6 and some Win32 controls are detected and scrolled in whole notches, still with momentum.' },
    ],
  },
  {
    id: 'buttons', n: '02', kicker: 'Buttons and gestures',
    title: 'Every button,', em: 'a dozen jobs.',
    lede: 'Map middle, back, forward, tilt, the Logitech thumb button, a modifier + button or a chord of two buttons. Each one can react to a click, a double or triple click, a hold, scrolling while held, or dragging while held.',
    points: [
      { t: 'Click, double, triple, hold', d: 'Plus Repeat while held and Release after hold. A button with only a click mapped fires on the press, with no delay.' },
      { t: 'Click and Scroll', d: 'Hold a button and turn the wheel to zoom, switch tabs, change volume or brightness, undo and redo, flip through the app switcher or resize a window.' },
      { t: 'Click and Drag', d: 'Pan with inertia, autoscroll, move or resize windows, rotate photos and maps, or swipe between desktops with the hand.' },
      { t: 'Flicks and shapes', d: 'Flick in up to eight directions for eight actions, or draw an L, V, Z or N and the action fires on release.' },
      { t: '65+ actions', d: 'Keyboard shortcuts, typed text, open a program, file or URL, run a command, media and volume, mute microphone, next audio output, window snapping, screenshots, lock and more.' },
      { t: 'Macros', d: 'Chain steps with commas: ctrl+c, wait 100ms, alt+tab, "typed text", click, open notepad.exe.' },
      { t: 'Logitech without Logitech software', d: 'Thumb (gesture) button, wheel-mode button and SmartShift over HID++ on Windows, and smooly steps aside when Options+ or G HUB is running.' },
      { t: 'Debounce worn switches', d: 'A filter for old mice that double-click on their own.' },
    ],
  },
  {
    id: 'pointer', n: '03', kicker: 'Pointer and cursors',
    title: 'Pointer that lands', em: 'where you look.',
    lede: 'Set the pointer speed, switch to linear 1:1 movement or draw your own acceleration curve. Shake the mouse to find the pointer, and pick from fourteen sharp vector cursor themes at any size.',
    points: [
      { t: 'Custom acceleration curve', d: 'Sensitivity, acceleration, top speed and where the boost starts, applied live from the mouse’s own counts. Games that lock the pointer get raw movement.' },
      { t: 'Per-profile pointer speed', d: 'One app can have its own pointer speed and precision setting.' },
      { t: 'Shake to locate', d: 'Wiggle the mouse and the pointer grows so it is easy to spot, then eases back.' },
      { t: '14 vector cursor themes', d: 'Onyx, Pearl, Graphite, Ocean, Rose, Mint, Sunset, Violet, Neon, Contrast, HugeIcons and Phosphor, sharp from 32 to 256 px.' },
      { t: 'Pointer size', d: 'From 50 to 400 percent, and any Windows .cur or .ani cursor pack you add.' },
    ],
  },
  {
    id: 'profiles', n: '04', kicker: 'Per-app profiles',
    title: 'Right for each app,', em: 'out of the way in games.',
    lede: 'Every scroll, pointer and button setting can live in a profile. Rules pick the profile by app, window or mouse, or switch smooly off where an app handles the mouse itself.',
    points: [
      { t: 'Match anything', d: 'On Windows by program, path with wildcards (C:\\Games\\*), window class (class:SunAwtFrame) or title (title:*Figma*); on macOS by app name or bundle id; on Linux by window class or title. On every platform, by mouse.' },
      { t: 'Per-rule behaviour', d: 'Ignore everything, ignore scrolling, ignore buttons, scroll in whole notches, or switch to a profile.' },
      { t: 'A profile per mouse', d: 'Your travel mouse and your desk mouse keep their own settings.' },
      { t: 'Only in listed apps', d: 'Turn smooly off everywhere except the apps you choose.' },
      { t: 'Conflict warnings', d: 'Blender, CAD tools and games get a one-time suggestion to add a rule, and smooly warns when another tool is also smoothing the wheel.' },
    ],
  },
]

// Messages sent per wheel notch, measured by the physics test harness.
export const smoothness = {
  head: ['Smoothness', '60 Hz', '120 Hz', '144 Hz', 'Glide at 120 Hz'],
  rows: [
    ['Low', '10', '20', '24', '167 ms'],
    ['Medium', '13', '26', '30', '217 ms'],
    ['High', '17', '34', '39', '283 ms'],
    ['Very High', '19', '36', '42', '308 ms'],
    ['Buttery', '23', '44', '52', '383 ms'],
  ],
}

export const modifiers = [
  { key: 'Shift', sym: '⇧', name: 'Scroll horizontally', note: 'The wheel moves sideways' },
  { key: 'Meta', sym: '⌘', name: 'Zoom in or out', note: 'Smooth, pinch-like zoom' },
  { key: 'Control', sym: '⌃', name: 'Scroll swiftly', note: 'Covers long pages fast' },
  { key: 'Alt', sym: '⌥', name: 'Scroll precisely', note: 'A fraction of a notch' },
] as const

// What each platform supports ('✓', a note, or '' for not available).
export const matrix = {
  head: ['', 'macOS 12+', 'Windows 10 and 11', 'Linux (X11, Wayland)'],
  rows: [
    ['Momentum scrolling', '✓', '✓', '✓'],
    ['Keyboard modifiers + wheel', '✓', '✓', '✓'],
    ['Click, double, triple, hold, Click and Scroll, Click and Drag', '✓', '✓', '✓'],
    ['Trackpad-style Spaces and Mission Control swipes', '✓', 'Task View, desktops', 'Switch desktops'],
    ['Flick gestures and shapes, macros', '✓', '✓', '✓'],
    ['Per-app rules and per-mouse profiles', '✓', '✓', '✓ (Hyprland, X11)'],
    ['Custom pointer acceleration curve', 'System setting', '✓', '✓'],
    ['Shake to find the pointer', 'System feature', '✓', '✓ on Hyprland'],
    ['Cursor themes and pointer size', '', '✓', '✓'],
    ['Logitech HID++ (thumb button, SmartShift)', '', '✓', ''],
    ['Automatic updates', '✓', '✓', '✓ AppImage'],
  ],
}

export type OS = 'macos' | 'windows' | 'linux'
export const platforms: Record<OS, {
  slug: string; name: string; title: string; h1: string; em: string; description: string; intro: string
  requires: string; file: string; highlights: Point[]
  install: { k: string; c: string }[]; note: string; faq: { q: string; a: string }[]
}> = {
  macos: {
    slug: 'mac', name: 'macOS',
    title: 'Smooth scrolling for a mouse on Mac: smooly for macOS',
    h1: 'Smooth scrolling and mouse buttons', em: 'for Mac.',
    description: 'Free, open-source Mac mouse utility: smooth momentum scrolling for any mouse, button remapping, trackpad-style swipes between Spaces and Mission Control, keyboard modifiers and per-app profiles. macOS 12 or later, Apple silicon and Intel.',
    intro: 'macOS scrolls a mouse wheel in coarse steps and gives extra buttons nothing to do. smooly makes the wheel glide like a trackpad, maps every button, and lets a click and drag swipe between Spaces exactly as three fingers would.',
    requires: 'macOS 12 Monterey or later, Apple silicon or Intel', file: '.dmg',
    highlights: [
      { t: 'Trackpad-smooth wheel', d: 'Momentum scrolling for real mouse wheels. Trackpad scrolling is left exactly as macOS does it.' },
      { t: 'Real trackpad swipes', d: 'Hold a button and drag: the Space slides with your hand and Mission Control opens as far as you pull, then finishes or springs back.' },
      { t: 'Keyboard modifiers', d: '⇧ scrolls sideways, ⌘ zooms, ⌃ scrolls swiftly, ⌥ precisely. Your trackpad can use them too.' },
      { t: 'Desktop and Launchpad', d: 'Scroll while holding a button to show the desktop, open Launchpad, move between Spaces or resize the window under the pointer.' },
      { t: 'Lock pointer while dragging', d: 'Keep the pointer still during gesture drags (handy on trackballs), or let it move with your hand.' },
      { t: 'Menu bar switches', d: 'Turn Buttons or Smooth scrolling off from the menu bar in one click.' },
    ],
    install: [{ k: 'Homebrew', c: 'brew tap panelab/smooly https://github.com/panelab/smooly && brew install --cask smooly' }, { k: 'Script', c: 'curl -fsSL https://raw.githubusercontent.com/panelab/smooly/master/install.sh | sh' }],
    note: 'Or download the .dmg and drag smooly to Applications. On first launch macOS asks for Accessibility access once; updates keep it.',
    faq: [
      { q: 'Why does smooly need Accessibility access on Mac?', a: 'smooly reads and replaces mouse events with an event tap, which macOS allows only with the Accessibility permission. You grant it once in System Settings › Privacy & Security › Accessibility, and updates keep it because every release is signed with the same certificate.' },
      { q: 'Does it work on Apple silicon?', a: 'Yes. smooly runs natively on Apple silicon and on Intel Macs with macOS 12 Monterey or later.' },
      { q: 'Does it change my trackpad or Magic Mouse?', a: 'No. Trackpad scrolling is left as macOS does it. Only keyboard modifiers you choose apply to the trackpad.' },
    ],
  },
  windows: {
    slug: 'windows', name: 'Windows',
    title: 'Smooth scrolling for Windows 10 and 11: smooly',
    h1: 'Smooth scrolling and mouse buttons', em: 'for Windows.',
    description: 'Free, open-source smooth scrolling for Windows 10 and 11: momentum scrolling in every app, button remapping with 65+ actions, gestures, Logitech thumb button without Logitech software, cursor themes and per-app profiles.',
    intro: 'Windows scrolls three lines at a time in a jolt. smooly gives every app eased momentum scrolling paced to your monitor, maps every mouse button, and brings Logitech thumb buttons, SmartShift and cursor themes without extra software.',
    requires: 'Windows 10 or 11, 64-bit', file: 'installer',
    highlights: [
      { t: 'Smooth scrolling everywhere', d: 'Browsers, Office, Explorer, IDEs and old Win32 apps, paced to 60–240 Hz monitors.' },
      { t: 'Logitech without Options+', d: 'Thumb (gesture) button, wheel-mode button and SmartShift over HID++. smooly steps aside when Options+ or G HUB is running.' },
      { t: 'Gestures and Task View', d: 'Flick to switch virtual desktops, open Task View, snap windows or show the desktop.' },
      { t: 'Cursor themes', d: 'Fourteen sharp vector themes, a pointer size slider and any .cur or .ani pack.' },
      { t: 'Custom acceleration', d: 'A live acceleration curve with no registry edits and no sign-out, or linear 1:1 movement.' },
      { t: 'Pause in one key', d: 'Ctrl+Alt+Shift+S pauses and resumes everything; Ctrl+Alt+S opens settings.' },
    ],
    install: [{ k: 'Scoop', c: 'scoop bucket add smooly https://github.com/panelab/smooly && scoop install smooly' }, { k: 'PowerShell', c: 'irm https://raw.githubusercontent.com/panelab/smooly/master/install.ps1 | iex' }],
    note: 'Or download the installer or the portable zip. smooly checks for updates and asks before installing them.',
    faq: [
      { q: 'Does smooly work in every Windows app?', a: 'In nearly all of them. Apps running as administrator are the exception, because Windows blocks other programs from affecting them. Apps that misread smooth wheel messages are detected and scrolled in whole notches.' },
      { q: 'Can I use it instead of Logitech Options+?', a: 'For the thumb button, wheel-mode button and SmartShift, yes: smooly talks to Logitech mice over HID++ directly.' },
      { q: 'Is there a portable version?', a: 'Yes. Unzip smooly-x.y.z-portable.zip and run smooly.exe.' },
    ],
  },
  linux: {
    slug: 'linux', name: 'Linux',
    title: 'Smooth scrolling for Linux on Wayland and X11: smooly',
    h1: 'Smooth scrolling and mouse buttons', em: 'for Linux.',
    description: 'Free, open-source smooth scrolling for Linux on Wayland and X11: momentum scrolling, button remapping, gestures, per-app rules on Hyprland and X11, cursor themes. AppImage, AUR and a NixOS module.',
    intro: 'smooly reads your mouse below the compositor, so smooth scrolling and button mapping work the same on GNOME, KDE, Hyprland, Sway and X11, with no kernel module and no compositor patch.',
    requires: 'Any x86_64 distribution, Wayland or X11', file: 'AppImage',
    highlights: [
      { t: 'Wayland and X11', d: 'Works below the compositor through evdev and a uinput virtual pointer, so every desktop gets the same behaviour.' },
      { t: 'Hi-res wheel events', d: 'Smooth, high-resolution scroll events that GTK, Qt and browsers render as real momentum.' },
      { t: 'Per-app rules', d: 'Match by window class or title on Hyprland and X11.' },
      { t: 'Cursor themes', d: 'Converts Windows cursor packs into a cursor theme for GNOME, KDE, Hyprland, Sway, Cinnamon and MATE.' },
      { t: 'No root at run time', d: 'udev rules give the person at the computer access to their mice; Allow access… sets it up with your password.' },
      { t: 'Packages', d: 'AppImage with its own updater, smooly and smooly-bin on the AUR, and a NixOS module.' },
    ],
    install: [{ k: 'Script', c: 'curl -fsSL https://raw.githubusercontent.com/panelab/smooly/master/install.sh | sh' }, { k: 'AUR', c: 'paru -S smooly-bin' }, { k: 'Nix', c: 'nix run github:panelab/smooly' }],
    note: 'The script installs the AppImage, the udev rules and a user service. Fedora, Debian, Ubuntu, openSUSE and the rest use the AppImage.',
    faq: [
      { q: 'Does smooly work on Wayland?', a: 'Yes. smooly works below the compositor, so it behaves the same on GNOME, KDE Plasma, Hyprland, Sway and other Wayland compositors, and on X11.' },
      { q: 'Does it need root?', a: 'Only once, to install udev rules that let you read your own mice. smooly itself runs as your user, with no kernel module.' },
      { q: 'How do I run it as a service?', a: 'systemctl --user enable --now smooly starts it with your session.' },
    ],
  },
}

export const faq = [
  { g: 'About', q: 'What is smooly?', a: summary },
  { g: 'About', q: 'Is smooly free?', a: 'Yes. smooly is free and open source under the MIT License, with no account, trial, ads or telemetry.' },
  { g: 'About', q: 'Which mice does it work with?', a: 'Any mouse with a wheel, from a basic office mouse to Logitech MX, Razer and other gaming mice. Free-spinning and high-resolution wheels scroll the right distance.' },
  { g: 'About', q: 'Is smooly an alternative to Mac Mouse Fix, Mos, SmoothScroll or Logitech Options+?', a: 'It covers the same ground: smooth scrolling like Mos and SmoothScroll, button remapping and trackpad-style gestures like Mac Mouse Fix, and Logitech thumb buttons like Options+. smooly is free and open source and runs on macOS, Windows and Linux with the same settings.' },
  { g: 'Using it', q: 'Will it change how my trackpad scrolls?', a: 'No. Trackpad scrolling is left as your system does it. Only the keyboard modifiers you choose apply to the trackpad.' },
  { g: 'Using it', q: 'Can I turn it off for one app or game?', a: 'Yes. Rules match an app, window or mouse and can turn off scrolling, buttons or both, or switch to another profile. The menu bar or tray has quick switches too.' },
  { g: 'Using it', q: 'Does it slow my computer down?', a: 'No. smooly is a small native C++ engine. When the mouse is still it does no work and draws no frames, and the settings window frees its memory a minute after you close it.' },
  { g: 'Updates and privacy', q: 'Does smooly collect any data?', a: 'No. There is no account, no ads and no telemetry. The only request smooly makes on its own is the daily update check, and Check automatically on the General page turns that off.' },
  { g: 'Updates and privacy', q: 'How do updates work?', a: 'smooly checks once a day and asks before installing. Every update is verified against an Ed25519 signature. Installed with Homebrew, Scoop, the AUR or Nix, it leaves updates to that package manager.' },
] as const

export const install = [
  { os: 'macos' as OS, label: 'macOS' },
  { os: 'windows' as OS, label: 'Windows' },
  { os: 'linux' as OS, label: 'Linux' },
]

export const faqGroups = ['About', 'Using it', 'Updates and privacy'] as const

// The ways a button can fire, and a sample of what it can do: shown as chips.
export const triggers = ['click', 'double click', 'triple click', 'hold', 'repeat while held', 'release after hold', 'click + scroll', 'click + drag', 'flick', 'draw L V Z N', 'modifier + button', 'chord'] as const
export const actions = ['Mission Control', 'Launchpad', 'switch Space', 'Task View', 'show desktop', 'back', 'forward', 'new tab', 'close tab', 'zoom', 'volume', 'brightness', 'play / pause', 'mute mic', 'next audio output', 'snap window', 'snip', 'lock', 'open URL', 'run command', 'type text', 'macro'] as const
export const macro = 'ctrl+c, wait 100ms, alt+tab, "typed text", click'
export const rules = ['Figma', 'com.apple.Safari', 'C:\\Games\\*', 'class:SunAwtFrame', 'title:*Figma*'] as const

// A flick of the held button in eight directions: an example map for the demo (every
// direction is yours to assign).
export const flicks = [
  { dir: 'up', a: 'Mission Control' },
  { dir: 'up-right', a: 'Next tab' },
  { dir: 'right', a: 'Next Space' },
  { dir: 'down-right', a: 'Show desktop' },
  { dir: 'down', a: 'Minimize window' },
  { dir: 'down-left', a: 'Close tab' },
  { dir: 'left', a: 'Previous Space' },
  { dir: 'up-left', a: 'Previous tab' },
] as const

