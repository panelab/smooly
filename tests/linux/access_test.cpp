// Mouse access: sysfs classification of nodes we can't open, the advice the app shows,
// and that the packaged udev rule is the one the app installs.
//
//   linux_access_test          unit checks (CI)
//   linux_access_test --live   start the real engine and print what it would tell the user
#include "access.h"
#include "engine.h"
#include "ini.h"
#include "check.h"
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace smooly::lnx;

static void writeFile(const std::string& p, const std::string& s) {
    std::string dir = p.substr(0, p.rfind('/'));
    std::string cur;
    for (size_t i = 1; i <= dir.size(); i++)
        if (i == dir.size() || dir[i] == '/') { cur = dir.substr(0, i); mkdir(cur.c_str(), 0755); }
    std::ofstream(p) << s << "\n";
}

static void fakeNode(const std::string& root, const std::string& ev, const std::string& name, const std::string& phys,
                     const std::string& rel, const std::string& key, const std::string& abs) {
    std::string d = root + "/" + ev + "/device/";
    writeFile(d + "name", name);
    writeFile(d + "phys", phys);
    writeFile(d + "capabilities/ev", "17");
    writeFile(d + "capabilities/rel", rel);
    writeFile(d + "capabilities/key", key);
    writeFile(d + "capabilities/abs", abs);
}

static bool has(const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; }

static int live() {
    auto eng = smooly::createEngine();
    smooly::EngineEvents ev;
    std::wstring err;
    bool ok = eng->start(ev, &err);
    std::printf("started: %s\n", ok ? "yes" : "no");
    if (!err.empty()) std::printf("error: %s\n", ::toUtf8(err).c_str());
    auto p = eng->problem();
    std::printf("problem: %s\n", p.text.empty() ? "(none)" : ::toUtf8(p.text).c_str());
    std::printf("command: %s\n", ::toUtf8(p.command).c_str());
    std::printf("one-click fix: %s, relogin: %s\n", p.fixScript.empty() ? "no" : "yes", p.relogin ? "yes" : "no");
    std::printf("status: %s\n", ::toUtf8(eng->status()).c_str());
    eng->stop();
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--live") return live();

    // ---- bitmaps: words of a long, most significant first
    CHECK(sysfsBit("3", 0) && sysfsBit("3", 1) && !sysfsBit("3", 2));
    CHECK(!sysfsBit("", 0));
    const int W = 8 * (int)sizeof(unsigned long);
    CHECK(sysfsBit("1 0", W) && !sysfsBit("1 0", 0));
    CHECK(sysfsBit("ffff0000 0 0 0 0", 4 * W + 16));

    // ---- a fake /sys/class/input
    char tmpl[] = "/tmp/smooly-access-XXXXXX";
    std::string root = mkdtemp(tmpl);
    // A mouse: REL_X|REL_Y|REL_WHEEL (bits 0,1,8) = 0x103; BTN_LEFT = bit 272 (word 4 on 64-bit).
    std::string key272;
    {
        int word = 272 / W, bit = 272 % W;
        std::ostringstream o;
        o << std::hex << (0x1fUL << bit);        // BTN_LEFT..BTN_EXTRA
        key272 = o.str();
        for (int i = 0; i < word; i++) key272 += " 0";
    }
    fakeNode(root, "event5", "Logitech MX Master 3", "usb-0000:00:14.0-1/input0", "103", key272, "0");
    fakeNode(root, "event6", "SynPS/2 Touchpad", "isa0060/serio1/input0", "0", key272, "3");      // absolute X/Y
    fakeNode(root, "event7", "AT Keyboard", "isa0060/serio0/input0", "0", "20000000", "0");     // KEY_LEFTCTRL (bit 29)
    fakeNode(root, "event8", "smooly virtual pointer", "", "103", key272, "0");
    fakeNode(root, "event9", "Virtual remote pointer", "", "103", key272, "0");

    DevCaps c;
    CHECK(probeSysfs(root, "event5", &c) && c.mouse && !c.keyboard && c.name == "Logitech MX Master 3" && wantMouse(c));
    c = {};
    CHECK(probeSysfs(root, "event6", &c) && !c.mouse);
    c = {};
    CHECK(probeSysfs(root, "event7", &c) && !c.mouse && c.keyboard);
    c = {};
    CHECK(probeSysfs(root, "event8", &c) && c.ours && !c.mouse);
    c = {};
    CHECK(probeSysfs(root, "event9", &c) && c.mouse && !wantMouse(c));                          // someone else's virtual pointer
    c = {};
    CHECK(!probeSysfs(root, "event42", &c));

    // ---- the same verdict as the ioctl probe, for every node this machine lets us open
    int compared = 0;
    if (DIR* d = opendir("/dev/input")) {
        while (dirent* de = readdir(d)) {
            if (std::string(de->d_name).rfind("event", 0) != 0) continue;
            int fd = open((std::string("/dev/input/") + de->d_name).c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            DevCaps a, b;
            if (probeDevice(fd, &a) && probeSysfs("/sys/class/input", de->d_name, &b)) {
                CHECK(a.mouse == b.mouse);
                CHECK(a.keyboard == b.keyboard);
                CHECK(a.name == b.name);
                compared++;
            }
            close(fd);
        }
        closedir(d);
    }
    std::printf("sysfs and ioctl agree on %d node(s) here\n", compared);

    // ---- advice
    AccessFacts f;
    CHECK(adviseAccess(f).text.empty());                          // nothing wrong
    f.deniedKeyboards = 2;
    CHECK(adviseAccess(f).text.empty());                          // keyboards alone: a status note, not an alarm

    f = {};
    f.deniedMice = { "Logitech MX Master 3" };
    AccessAdvice a = adviseAccess(f);
    CHECK(has(a.text, "can't read Logitech MX Master 3"));
    CHECK(has(a.text, "pass through unchanged"));
    CHECK(!a.fixScript.empty() && has(a.fixScript, "70-smooly-mice.rules") && has(a.fixScript, "udevadm trigger"));
    CHECK(has(a.command, "sudo sh -c '") && !a.relogin);
    // The quoted command survives the shell: the rule's single-quoted heredoc marker is escaped.
    CHECK(has(a.command, "'\\''SMOOLY_RULE'\\''"));

    f.canElevate = false;
    a = adviseAccess(f);
    CHECK(a.fixScript.empty() && !a.command.empty() && has(a.text, "terminal"));

    f = {}; f.deniedMice = { "M" }; f.inGroupFile = true; f.groupActive = false;
    a = adviseAccess(f);
    CHECK(has(a.text, "log out and back in") && a.relogin && !a.fixScript.empty());

    f = {}; f.deniedMice = { "M" }; f.ruleInstalled = true;
    a = adviseAccess(f);
    CHECK(a.command == "sudo usermod -aG input $USER" && a.relogin && a.fixScript.empty());

    f = {}; f.deniedMice = { "M" }; f.nixos = true;
    a = adviseAccess(f);
    CHECK(has(a.text, "programs.smooly.enable") && a.fixScript.empty());

    f = {}; f.deniedMice = { "A" }; f.drivenMice = 1;
    CHECK(has(adviseAccess(f).text, "other mice work"));

    f = {}; f.deniedMice = { "A", "B", "C" };
    CHECK(has(adviseAccess(f).text, "A, B and C"));

    f = {}; f.uinputDenied = true; f.uinputError = "Permission denied";
    a = adviseAccess(f);
    CHECK(has(a.text, "/dev/uinput: Permission denied") && !a.fixScript.empty() && has(a.fixScript, "modprobe uinput"));

    f = {}; f.busyMice = { "M" };
    CHECK(has(adviseAccess(f).text, "Another program is holding M"));
    f.drivenMice = 1;
    CHECK(adviseAccess(f).text.empty());

    // ---- the packaged rule is the one Allow access writes
    std::ifstream in(SMOOLY_SOURCE_DIR "/packaging/linux/70-smooly-mice.rules");
    std::stringstream ss; ss << in.rdbuf();
    CHECK(ss.str() == kMiceRule);
    CHECK(has(kMiceRule, "TAG+=\"uaccess\"") && has(kMiceRule, "ID_INPUT_MOUSE") && has(kMiceRule, "ID_INPUT_KEYBOARD}!=\"1\""));

    std::string rm = "rm -rf '" + root + "'";
    if (system(rm.c_str())) {}
    return finish("linux_access");
}
