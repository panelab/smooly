// display.h: the monitors' refresh rates, so glides are paced at the rate of the screen
// the pointer is on (or the best guess where that isn't known).
//
// Where they come from, best first:
//   Hyprland   IPC: j/monitors (exact fractional rates, layout and focus) and j/cursorpos.
//   Wayland    wl_output from libwayland-client, loaded at run time: each output's current
//              mode in mHz. A Wayland client can't ask where the pointer is, so with
//              outputs at different rates the fastest wins (a few extra wheel events on the
//              slower screen beat a glide that steps on the faster one).
//   X11        RandR from libxcb-randr, loaded at run time: each CRTC's mode timing
//              (dot clock / (htotal x vtotal)) and position, and QueryPointer.
// No link-time dependency: a library that is missing just leaves the 120 Hz default.
// Everything that talks to a server blocks: the engine calls it from its aux thread only.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace smooly { namespace lnx {

// Frames are paced inside this range: below 30 a glide is a slideshow, above 500 the
// events only cost the app repaints. 120 Hz when nothing says otherwise.
static const double kMinRefreshHz = 30.0, kMaxRefreshHz = 500.0, kDefaultRefreshHz = 120.0;

struct Monitor {
    std::string name;
    double x = 0, y = 0, w = 0, h = 0;      // layout position and logical size (0 x 0: not known)
    double hz = 0;                           // exact current refresh rate
    double scale = 1;                        // Hyprland's scale (1 elsewhere)
    bool focused = false;
};

// The rate for a pointer at (px, py) (havePtr false: unknown): the monitor under it, else
// the focused one, else the fastest. 0 with no usable monitor.
double pickHz(const std::vector<Monitor>& mons, bool havePtr, double px, double py);
// Do the monitors run at different rates (so where the pointer is matters)?
bool ratesDiffer(const std::vector<Monitor>& mons);
// A display mode's rate from its timing (RandR mode info; DRM's has the same fields).
// flags: RandR's mode_flags (16 interlace, 32 double scan). 0 when the timing is empty.
double modeHz(uint32_t dotClock, uint32_t htotal, uint32_t vtotal, uint32_t flags);

namespace hypr {
// hyprctl j/monitors. Only each monitor object's own keys count (activeWorkspace has a
// "name" too); size is the mode size over the scale, swapped for a 90/270 degree transform.
std::vector<Monitor> parseMonitors(const std::string& json);
bool parseCursorPos(const std::string& json, double* x, double* y);
}

class Display {
public:
    virtual ~Display() = default;
    virtual const char* name() const = 0;
    // Readable when the monitors may have changed (-1: no events, ask again instead).
    virtual int fd() const { return -1; }
    // Call when fd() was readable: true when the monitors changed.
    virtual bool dispatch() { return false; }
    virtual bool monitors(std::vector<Monitor>* out) = 0;
    virtual bool pointer(double* x, double* y) { (void)x; (void)y; return false; }

    // Hyprland when `hyprland`, else Wayland (WAYLAND_DISPLAY), else X11 (DISPLAY). nullptr
    // when none can be reached.
    static std::unique_ptr<Display> create(bool hyprland);
    static std::unique_ptr<Display> createHyprland();
    static std::unique_ptr<Display> createWayland();
    static std::unique_ptr<Display> createX11();
};

}} // namespace smooly::lnx
