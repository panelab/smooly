// devices.h: classifying /dev/input/event* nodes and reading them into Reports.
//
// Mice are grabbed (EVIOCGRAB) so the compositor never sees their raw wheel; their
// events are re-emitted, transformed, on the virtual pointer. Keyboards are only opened
// to ask for their modifier state (EVIOCGKEY) when the wheel or a button needs it: they
// are never grabbed and never read, so typing costs smooly nothing.
// Touchpads and tablets are skipped: libinput already scrolls them smoothly.
#pragma once
#include <string>
#include "core.h"

namespace smooly { namespace lnx {

struct DevCaps {
    std::string name, phys;
    bool mouse = false;       // REL_X + REL_Y + BTN_LEFT, no absolute X/Y, no pen
    bool keyboard = false;    // can report Ctrl or Shift
    bool hiresV = false, hiresH = false;
    bool ours = false;        // one of smooly's own virtual devices
    bool isVirtual() const { return phys.empty(); }   // uinput leaves EVIOCGPHYS empty; hardware names its port
};

bool probeDevice(int fd, DevCaps* caps);
// Should this mouse be grabbed? Other tools' virtual pointers are left alone (remote
// desktop, automation; smoothing them could loop two daemons). SMOOLY_DEVICES (a comma-
// separated list of name substrings) overrides that and restricts grabbing to those names:
// how the loopback test drives a synthetic mouse without touching the real one.
bool wantMouse(const DevCaps& caps);
// Held modifiers on a keyboard node: 1 Ctrl 2 Shift 4 Alt 8 Super.
int keyboardMods(int fd);

// Accumulates one device's events into Reports. Returns true when `ev` completed one.
struct ReportReader {
    Report rep;
    bool hiresV = false, hiresH = false;
    bool dropping = false;    // after SYN_DROPPED: discard until the next SYN_REPORT
    bool resync = false;      // ...then set: the dropped events may hold a release, read the key state
    bool feed(const input_event& ev);
};

}} // namespace smooly::lnx
