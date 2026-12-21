// x11focus.h: the window in front on X11 (_NET_ACTIVE_WINDOW + WM_CLASS, and its title as
// it changes), for app rules.
//
// libxcb is loaded at run time (dlopen), so the engine has no X dependency and runs the
// same on a Wayland-only system. xcb rather than Xlib: Xlib reports errors through one
// process-wide handler (whose default exits), which would fight the Qt app's own.
// Blocks in poll() on the X connection: no polling, no wakeups while focus stays put.
#pragma once
#include <functional>
#include <memory>
#include <string>

namespace smooly { namespace lnx {

class X11Focus {
public:
    static std::unique_ptr<X11Focus> create();    // nullptr: no libxcb or no X display
    ~X11Focus();
    // Calls cb(class, title) now, on every focus change and when the active window retitles, until stop().
    void run(const std::function<void(const std::string&, const std::string&)>& cb);
    void stop();
private:
    X11Focus() = default;
    struct Impl;
    Impl* d_ = nullptr;
};

}} // namespace smooly::lnx
