// actions.h: running a kButtonActions entry on Linux.
//
// Runs on the engine's action thread, never the input thread: half of these talk to
// Hyprland or start a process, and a stall there must never be felt in the pointer.
#pragma once
#include <atomic>
#include <memory>
#include <string>
#include <vector>
#include "uinput.h"

namespace smooly { namespace lnx {

// fork/exec, detached (double fork: never a zombie, never our child), every fd closed.
void spawnDetached(const std::vector<std::string>& argv);

class Actions : public std::enable_shared_from_this<Actions> {
public:
    Actions(std::shared_ptr<VirtualDevices> out, bool hyprland)
        : out_(std::move(out)), hypr_(hyprland) {}
    void perform(int action, int combo, const std::wstring& text);
    void button(int b, bool down);             // b: 1 left 2 right 3 middle 4 back 5 forward
    void click(int b);
    void key(int code, bool down);             // tracks held modifiers for heldMods()
    void tap(int code);
    void chord(int mods, int code);            // mods: 1 Ctrl 2 Shift 4 Alt 8 Super
    void combo(int packed);                    // (mods << 8) | Windows VK
    void typeText(const std::wstring& s);
    void zoom(int units);                      // Ctrl + one wheel step
    void releaseHeld();                        // let go of every modifier we hold
    int  heldMods() const { return held_.load(std::memory_order_relaxed); }
    bool hyprland() const { return hypr_; }
private:
    std::shared_ptr<VirtualDevices> out_;
    bool hypr_;
    std::atomic<int> held_{0};
    std::atomic<bool> macroBusy_{false};
    double zoomLo_ = 0;
    void system(int a);
    void runMacro(const std::wstring& text);
    void openTarget(const std::wstring& t);
};

}} // namespace smooly::lnx
