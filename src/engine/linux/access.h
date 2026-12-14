// access.h: when smooly can't open a mouse, why, and what fixes it.
//
// A node we can't open can't be asked what it is (EVIOCGBIT needs an fd), so it is
// classified from sysfs instead (/sys/class/input/eventN/device/{name,phys,capabilities}),
// which every user can read. That way "can't read your mouse" is told apart from "can't
// read the power button", and the app can say so instead of silently passing input through.
//
// The fix smooly offers (packaging/linux/70-smooly-mice.rules) tags mice, not keyboards,
// with `uaccess`, so logind grants the person at the computer an ACL on them, the same way
// it already does for /dev/uinput. It takes effect at once (udev re-applies the ACL, the
// engine sees IN_ATTRIB and grabs the mouse): no `input` group, no logging out.
#pragma once
#include <string>
#include <vector>
#include "devices.h"

namespace smooly { namespace lnx {

// Fills name / phys / mouse / keyboard / ours from sysfs, as probeDevice would from the
// node. `sysClassInput` is normally "/sys/class/input" (tests pass a fake tree).
bool probeSysfs(const std::string& sysClassInput, const std::string& eventName, DevCaps* caps);
// One line of a sysfs capability bitmap ("120013 0 ... 3" : words, most significant first).
bool sysfsBit(const std::string& bitmap, int bit);

struct AccessFacts {
    std::vector<std::string> deniedMice;   // mice we may drive but can't open (EACCES / EPERM)
    std::vector<std::string> busyMice;     // mice another program holds (EVIOCGRAB: EBUSY)
    int  drivenMice = 0;                   // mice grabbed and smoothed right now
    int  deniedKeyboards = 0;              // keyboards we can't open: modifier keys unseen
    bool uinputDenied = false;             // the virtual mouse can't be created
    std::string uinputError;
    bool inGroupFile = false;              // /etc/group lists the user in `input`
    bool groupActive = false;              // ... and this process has it (logged in since)
    bool ruleInstalled = false;            // 70-smooly-mice.rules is in a udev rules dir
    bool nixos = false;                    // /etc is generated: no rule files by hand
    bool canElevate = true;                // pkexec is installed
};

struct AccessAdvice {
    std::string text;       // empty: nothing wrong
    std::string command;    // for the Copy button (a terminal line), may be empty
    std::string fixScript;  // the same fix as a root shell script, run through pkexec; may be empty
    bool relogin = false;   // the fix needs logging out and back in
};

AccessAdvice adviseAccess(const AccessFacts& f);
// Reads group membership, installed rules, NixOS and pkexec into `f`.
void gatherSystemFacts(AccessFacts* f);
// "nees wheel video" : this process' groups, for the log.
std::string processGroups();

extern const char* const kMiceRule;     // the rule file's contents (also packaged)
extern const char* const kMiceRuleName; // "70-smooly-mice.rules"

}} // namespace smooly::lnx
