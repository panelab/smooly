#include "access.h"
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <grp.h>
#include <pwd.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include "uinput.h"

namespace smooly { namespace lnx {

const char* const kMiceRuleName = "70-smooly-mice.rules";
// Keep in step with packaging/linux/70-smooly-mice.rules (a test compares them).
const char* const kMiceRule =
    "# smooly: let the person at the computer read their mice and create smooly's virtual\n"
    "# mouse, without joining the `input` group. Keyboards are left alone.\n"
    "# logind turns the uaccess tag into an ACL for the active session, so this file has to\n"
    "# sort before 73-seat-late.rules.\n"
    "SUBSYSTEM==\"input\", KERNEL==\"event*\", ENV{ID_INPUT_MOUSE}==\"1\", ENV{ID_INPUT_TOUCHPAD}!=\"1\", ENV{ID_INPUT_KEYBOARD}!=\"1\", TAG+=\"uaccess\"\n"
    "KERNEL==\"uinput\", SUBSYSTEM==\"misc\", TAG+=\"uaccess\", OPTIONS+=\"static_node=uinput\"\n";

static std::string readLine(const std::string& path) {
    std::ifstream f(path);
    std::string s;
    if (f) std::getline(f, s);
    return s;
}
static bool exists(const std::string& p) { struct stat st; return ::stat(p.c_str(), &st) == 0; }

bool sysfsBit(const std::string& bitmap, int bit) {
    // Words of sizeof(long)*8 bits, printed most significant first, separated by spaces.
    std::vector<std::string> words;
    std::istringstream in(bitmap);
    for (std::string w; in >> w;) words.push_back(w);
    const int bitsPerWord = 8 * (int)sizeof(unsigned long);
    size_t idx = (size_t)(bit / bitsPerWord);
    if (idx >= words.size()) return false;
    unsigned long v = std::strtoul(words[words.size() - 1 - idx].c_str(), nullptr, 16);
    return (v >> (bit % bitsPerWord)) & 1UL;
}

bool probeSysfs(const std::string& root, const std::string& ev, DevCaps* c) {
    const std::string dev = root + "/" + ev + "/device/";
    if (!exists(dev + "capabilities/ev")) return false;
    c->name = readLine(dev + "name");
    c->phys = readLine(dev + "phys");
    c->ours = c->name == kPointerName || c->name == kKeyboardName;
    const std::string rel = readLine(dev + "capabilities/rel"), key = readLine(dev + "capabilities/key"),
                      abs = readLine(dev + "capabilities/abs");
    bool xy = sysfsBit(rel, REL_X) && sysfsBit(rel, REL_Y);
    bool absolute = sysfsBit(abs, ABS_X) || sysfsBit(abs, ABS_Y) || sysfsBit(abs, ABS_MT_POSITION_X);
    c->mouse = !c->ours && xy && sysfsBit(key, BTN_LEFT) && !absolute && !sysfsBit(key, BTN_TOOL_PEN);
    c->keyboard = !c->ours && (sysfsBit(key, KEY_LEFTCTRL) || sysfsBit(key, KEY_LEFTSHIFT));
    c->hiresV = sysfsBit(rel, REL_WHEEL_HI_RES);
    c->hiresH = sysfsBit(rel, REL_HWHEEL_HI_RES);
    return true;
}

std::string processGroups() {
    gid_t gs[256];
    int n = getgroups(256, gs);
    std::string out;
    for (int i = 0; i < n; i++) {
        group* g = getgrgid(gs[i]);
        if (!out.empty()) out += ' ';
        out += g ? g->gr_name : std::to_string(gs[i]);
    }
    return out;
}

void gatherSystemFacts(AccessFacts* f) {
    if (group* g = getgrnam("input")) {
        const gid_t gid = g->gr_gid;
        passwd* pw = getpwuid(getuid());
        if (pw) {
            f->inGroupFile = pw->pw_gid == gid;
            for (char** m = g->gr_mem; m && *m && !f->inGroupFile; m++) f->inGroupFile = !std::strcmp(*m, pw->pw_name);
        }
        gid_t gs[256];
        int n = getgroups(256, gs);
        f->groupActive = getegid() == gid || std::find(gs, gs + std::max(n, 0), gid) != gs + std::max(n, 0);
    }
    for (const char* d : { "/etc/udev/rules.d/", "/run/udev/rules.d/", "/usr/lib/udev/rules.d/", "/lib/udev/rules.d/",
                           "/usr/local/lib/udev/rules.d/" })
        if (exists(std::string(d) + kMiceRuleName)) f->ruleInstalled = true;
    f->nixos = exists("/etc/NIXOS");
    f->canElevate = false;
    if (const char* path = std::getenv("PATH")) {
        std::string p = path;
        for (size_t a = 0; a <= p.size();) {
            size_t b = p.find(':', a);
            std::string dir = p.substr(a, b == std::string::npos ? std::string::npos : b - a);
            if (!dir.empty() && access((dir + "/pkexec").c_str(), X_OK) == 0) { f->canElevate = true; break; }
            if (b == std::string::npos) break;
            a = b + 1;
        }
    }
}

static std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) s += i + 1 == v.size() ? " and " : ", ";
        s += v[i].empty() ? "a mouse" : v[i];
    }
    return s;
}

static std::string ruleScript() {
    std::string s =
        "set -e\n"
        "mkdir -p /etc/udev/rules.d\n"
        "cat > /etc/udev/rules.d/";
    s += kMiceRuleName;
    s += " <<'SMOOLY_RULE'\n";
    s += kMiceRule;
    s += "SMOOLY_RULE\n"
         "modprobe uinput 2>/dev/null || true\n"
         "udevadm control --reload\n"
         "udevadm trigger --subsystem-match=input --action=change\n"
         "udevadm trigger --subsystem-match=misc --sysname-match=uinput --action=change || true\n"
         "udevadm settle --timeout=5 || true\n";
    return s;
}
static std::string asSudo(const std::string& script) {
    std::string q = "sudo sh -c '";
    for (char c : script) { if (c == '\'') q += "'\\''"; else q += c; }
    return q + "'";
}

AccessAdvice adviseAccess(const AccessFacts& f) {
    AccessAdvice a;
    const bool mice = !f.deniedMice.empty();
    if (!f.uinputDenied && !mice) {
        if (!f.busyMice.empty() && f.drivenMice == 0)
            a.text = "Another program is holding " + join(f.busyMice) + " (a second smooly, input-remapper, a game "
                     "or a remote-desktop tool), so smooly can't smooth it. Quit that program and smooly takes the mouse over by itself.";
        return a;
    }
    const std::string what = f.uinputDenied
        ? "smooly can't create its virtual mouse (/dev/uinput: " + (f.uinputError.empty() ? std::string("permission denied") : f.uinputError) + ")"
        : "smooly can't read " + join(f.deniedMice);
    const std::string effect = f.uinputDenied || f.drivenMice == 0
        ? ", so scrolling, acceleration and buttons pass through unchanged."
        : ". The other mice work.";

    if (f.nixos) {
        a.text = what + effect + " Add programs.smooly.enable = true; to your NixOS configuration and rebuild: "
                 "it installs smooly's udev rules, and smooly picks the mouse up as soon as they apply.";
        a.command = "programs.smooly.enable = true;";
        return a;
    }
    if (f.inGroupFile && !f.groupActive && !f.ruleInstalled) {
        a.text = what + effect + " You are in the input group, but this session started before you were added: "
                 "log out and back in. Or click Allow access, which works right away.";
        a.fixScript = ruleScript();
        a.command = asSudo(a.fixScript);
        a.relogin = true;
        return a;
    }
    if (f.ruleInstalled) {
        // The rule is there and the ACL still didn't come: no logind seat for this session
        // (ssh, a container, a non-systemd distro without elogind), or a combined
        // mouse/keyboard node the rule skips on purpose. The group is the fallback.
        a.text = what + effect + " Your system doesn't give this session access to the mouse, so add yourself "
                 "to the input group, then log out and back in. (That group can read keyboards too.)";
        a.command = "sudo usermod -aG input $USER";
        a.relogin = true;
        return a;
    }
    a.text = what + effect + (f.canElevate
        ? " Allow access lets you (not other users) read mice, not keyboards; it asks for your password once and works right away."
        : " Run the command below in a terminal; it lets you read mice, not keyboards, and works right away.");
    a.fixScript = ruleScript();
    a.command = asSudo(a.fixScript);
    if (!f.canElevate) a.fixScript.clear();
    return a;
}

}} // namespace smooly::lnx
