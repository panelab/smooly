// engine.h: what the Qt app needs from a platform's input engine.
//
// One engine per platform:
//   Windows  src/engine/win    low-level mouse/keyboard hooks + SendInput (the original smooly)
//   Linux    src/engine/linux  evdev grab + a uinput virtual pointer (X11 and Wayland alike)
//
// The engine reads the live settings from store.h (g_cfg / g_maps under g_mutex). The app
// edits those, then calls settingsChanged() so the engine can re-apply anything that lives
// outside its hot path (pointer speed, cursor theme, HID++ diverts, device grabs, ...).
//
// Threads: every callback in EngineEvents may arrive on an engine thread. The app marshals
// them to the GUI thread; the engine never touches Qt.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace smooly {

// What this platform can do. The UI hides what is false instead of showing dead controls.
struct Capabilities {
    bool pointerSpeed   = false;   // OS pointer speed + "enhance pointer precision"
    bool pointerCurve   = false;   // custom acceleration curve
    bool cursorThemes   = false;   // bundled cursor themes and sizes
    bool shake          = false;   // shake to locate
    bool shakeBlur      = false;   // motion blur behind the shaken pointer (shakeBlur)
    bool logitech       = false;   // HID++ thumb / mode buttons and SmartShift
    bool touchRotate    = false;   // Rotate (touch) actions
    bool windowRules    = false;   // class: / title: / path rules on the Apps list
    bool deviceRules    = false;   // device: rules (a profile per mouse)
    bool autoUpdate     = false;   // the engine can check GitHub for a newer release itself
    bool wholeNotch     = false;   // "Scroll in whole notches" app mode
    bool trackpadDir    = false;   // trackpad scroll direction (tpDir), separate from the mouse's
    bool trackpadSpeed  = false;   // trackpad scroll speed (tpSpeed)
    bool trackpadMods   = false;   // Ctrl / Alt + scroll actions on the trackpad (tpMods)
    std::wstring trackpadHint;     // where the platform's own trackpad settings are, when smooly can't
    std::wstring appRuleHint;      // what an app pattern is called here ("program.exe", "window class")
};

struct DeviceInfo {
    std::wstring name;             // shown to the user
    std::wstring id;               // what a device: rule stores
    bool grabbed = false;          // Linux: smooly is driving this mouse right now
};

// The engine runs, but something keeps it from doing its job (Linux: it can't read the
// mice; macOS: Accessibility was turned off). Shown in the window and the tray, and logged.
struct EngineProblem {
    std::wstring text;        // empty: all is well
    std::wstring command;     // a terminal line that fixes it (the Copy button); may be empty
    std::wstring fixScript;   // the same fix as a root shell script (Allow access, via pkexec); may be empty
    bool relogin = false;     // the fix takes effect after logging out and back in
    bool operator==(const EngineProblem& o) const { return text == o.text && command == o.command && fixScript == o.fixScript && relogin == o.relogin; }
    bool operator!=(const EngineProblem& o) const { return !(*this == o); }
};

// Structured values for the translated details panel. The CLI status() stays
// available for logs and headless tests. Names here never enter copied reports.
struct InputHealth {
    bool running = false, mouse = false, keyboard = false;
    int timeouts = -1;
    std::wstring conflicts, desktop, logitech;
};

struct EngineEvents {
    std::function<void(const std::wstring& text)> notify;               // a tray notification
    // An offer the user can accept by clicking the notification: add `pattern` to the
    // Apps list with `mode` (kExclModes index, kExclWholeNotch, ...).
    std::function<void(const std::wstring& text, const std::wstring& pattern, int mode)> suggest;
    // Capture mode: button | mods<<4 | with<<8 on the press, then the same code with one of
    // the kCap* flags as that press goes on: dragged (once), wheel turned (once), let go.
    // The Buttons page reads the gesture from these (click, double, hold, drag, scroll).
    std::function<void(int code)> captured;
    std::function<void()> seen;                 // a managed button went down (live tester)
    std::function<void(const std::wstring& app)> frontApp;   // the app in front changed (tray "Ignore ...")
    std::function<void()> settingsChangedByEngine;           // e.g. "Cycle pointer speed", "Pause smooly" fired
    std::function<void()> profileChanged;                    // the live profile was swapped
    std::function<void()> showSettings;                      // hotkey asked for the settings window
    std::function<void()> devicesChanged;                    // a mouse came or went
    std::function<void()> problemChanged;                    // problem() has something new to say
};

class Engine {
public:
    virtual ~Engine() = default;

    // Start the input threads. False with *error set when it cannot run at all (Linux:
    // no access to /dev/uinput or /dev/input); the app shows that on the Status page.
    virtual bool start(const EngineEvents& ev, std::wstring* error) = 0;
    virtual void stop() = 0;                       // gives every device and system setting back

    virtual Capabilities caps() const = 0;
    virtual std::wstring platformName() const = 0;

    // Engines that snapshot button maps need the new bindings before the debounced save.
    virtual void buttonsChanged() {}
    virtual void settingsChanged() = 0;            // g_cfg / g_maps were edited (already saved)
    virtual void setMaster(bool on) = 0;           // master switch: off lets go of everything mid-flight
    virtual void reloadAll() = 0;                  // after Import: everything came from disk again
    virtual void setCapture(bool on) = 0;          // Buttons page open: report presses via `captured`
    // Where the "+" capture field is on screen, in global points (top-left origin); w <= 0
    // = unknown. An engine that sees the press position captures only presses inside it, so
    // a stale hover never swallows gestures made elsewhere in smooly's own window.
    virtual void setCaptureRect(double x, double y, double w, double h) { (void)x; (void)y; (void)w; (void)h; }
    virtual void applyProfileRules() = 0;          // g_rules changed (tray pin, settings window in front)
    virtual void previewPointerSpeed(int speed) { (void)speed; }   // slider being dragged

    virtual std::vector<DeviceInfo> mice() = 0;
    virtual std::vector<std::wstring> runningApps() = 0;   // candidates for the Apps list
    virtual std::wstring frontApp() = 0;                   // last app in front (not smooly itself)
    virtual std::wstring frontAppName() { return frontApp(); }   // the same app, as the menu shows it
    virtual std::vector<std::wstring> cursorThemes() { return {}; }
    // The files of the theme in use arrived after it was chosen (the app drew or downloaded
    // them): apply it again. Windows only.
    virtual void reapplyCursors() {}
    // kButtonActions entries this platform can't perform: hidden from the action menus, so
    // nothing offered there silently does nothing.
    virtual std::vector<int> unavailableActions() const { return {}; }
    virtual std::vector<int> unavailableDragActions() const { return {}; }     // kDragActions
    virtual std::vector<int> unavailableScrollActions() const { return {}; }   // kScrollActions
    virtual InputHealth inputHealth() = 0;
    virtual std::wstring status() = 0;                     // one paragraph: what the engine is doing
    // What keeps a running (or failed) engine from working, and how to fix it. Also valid
    // after start() returned false. Cheap: the app may ask every few seconds.
    virtual EngineProblem problem() { return {}; }

    virtual bool isStartupOn() = 0;                        // launch at login
    virtual void setStartup(bool on) = 0;
    virtual void checkForUpdates(bool quiet) { (void)quiet; }
    virtual void useExternalUpdater() {}           // the app updates itself: skip the engine's own check
};

std::unique_ptr<Engine> createEngine();

} // namespace smooly
