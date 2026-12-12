// End to end through the kernel: a synthetic uinput mouse in, the engine's virtual
// pointer out. Proves the grab, the passthrough, the smoothing and the idle behaviour on
// a real input stack. Exit 77 (ctest: skipped) when /dev/uinput or /dev/input aren't usable.
#include "engine.h"
#include "store.h"
#include "uinput.h"
#include "check.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <poll.h>
#include <set>
#include <string>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

static const char* kSource = "smooly loopback mouse";

static double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static std::vector<std::string> nodesNamed(const char* name) {
    std::vector<std::string> out;
    if (DIR* d = opendir("/dev/input")) {
        while (dirent* de = readdir(d)) {
            if (std::strncmp(de->d_name, "event", 5)) continue;
            std::string p = std::string("/dev/input/") + de->d_name;
            int fd = open(p.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0) continue;
            char n[256] = {};
            ioctl(fd, EVIOCGNAME(sizeof n - 1), n);
            close(fd);
            if (!std::strcmp(n, name)) out.push_back(p);
        }
        closedir(d);
    }
    return out;
}
static void setupSource(int fd) {
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    for (int b : { BTN_LEFT, BTN_RIGHT, BTN_MIDDLE, BTN_SIDE, BTN_EXTRA }) ioctl(fd, UI_SET_KEYBIT, b);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    for (int r : { REL_X, REL_Y, REL_WHEEL, REL_WHEEL_HI_RES }) ioctl(fd, UI_SET_RELBIT, r);
}
static void emit(int fd, std::initializer_list<input_event> evs) {
    std::vector<input_event> v(evs);
    input_event syn{}; syn.type = EV_SYN; syn.code = SYN_REPORT;
    v.push_back(syn);
    ssize_t r = write(fd, v.data(), v.size() * sizeof(input_event)); (void)r;
}
static input_event ev(int type, int code, int value) { input_event e{}; e.type = (uint16_t)type; e.code = (uint16_t)code; e.value = value; return e; }

// Voluntary + involuntary context switches of this process's threads except `skip`.
static long long ctxSwitches(pid_t skip) {
    long long total = 0;
    if (DIR* d = opendir("/proc/self/task")) {
        while (dirent* de = readdir(d)) {
            if (de->d_name[0] == '.' || atoi(de->d_name) == skip) continue;
            std::string p = std::string("/proc/self/task/") + de->d_name + "/status";
            if (FILE* f = fopen(p.c_str(), "r")) {
                char line[256];
                while (fgets(line, sizeof line, f))
                    if (!strncmp(line, "voluntary_ctxt_switches:", 24) || !strncmp(line, "nonvoluntary_ctxt_switches:", 27))
                        total += atoll(strchr(line, ':') + 1);
                fclose(f);
            }
        }
        closedir(d);
    }
    return total;
}

int main() {
    if (access("/dev/uinput", W_OK) != 0) { std::puts("skipped: /dev/uinput is not writable"); return 77; }
    setenv("SMOOLY_DEVICES", kSource, 1);         // grab only our synthetic mouse, never the real one
    unsetenv("HYPRLAND_INSTANCE_SIGNATURE");
    unsetenv("DISPLAY");
    char home[] = "/tmp/smooly-loopback-XXXXXX";
    if (!mkdtemp(home)) return 1;
    setenv("SMOOLY_HOME", home, 1);              // never touch real settings
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        LoadConfig();
        g_cfg.smoothness = 3; g_cfg.speedPx = 150; g_cfg.accelAmt = 0; g_cfg.shake = 0; g_cfg.stopRev = 1;
        g_maps.clear();
    }

    std::vector<std::string> before = nodesNamed(smooly::lnx::kPointerName);
    int src = smooly::lnx::createUinput(kSource, setupSource, BUS_USB);
    if (src < 0) { std::puts("skipped: can't create a uinput device"); return 77; }
    std::vector<std::string> srcNodes;
    for (int i = 0; i < 40 && srcNodes.empty(); i++) { srcNodes = nodesNamed(kSource); if (srcNodes.empty()) usleep(50000); }
    if (srcNodes.empty()) { std::puts("skipped: /dev/input/event* is not readable"); close(src); return 77; }

    auto engine = smooly::createEngine();
    smooly::EngineEvents evs;
    std::wstring err;
    if (!engine->start(evs, &err)) { std::printf("skipped: %ls\n", err.c_str()); close(src); return 77; }

    bool grabbed = false;
    for (int i = 0; i < 100 && !grabbed; i++) {
        for (auto& m : engine->mice()) if (m.grabbed && m.name == L"smooly loopback mouse") grabbed = true;
        if (!grabbed) usleep(20000);
    }
    CHECK(grabbed);
    std::string sinkPath;
    for (int i = 0; i < 100 && sinkPath.empty(); i++) {
        for (auto& p : nodesNamed(smooly::lnx::kPointerName))
            if (std::find(before.begin(), before.end(), p) == before.end()) sinkPath = p;
        if (sinkPath.empty()) usleep(20000);
    }
    CHECK(!sinkPath.empty());
    int sink = open(sinkPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    CHECK(sink >= 0);
    if (!grabbed || sink < 0) { engine->stop(); return finish("linux_loopback"); }
    input_event buf[256];
    usleep(100000);
    while (read(sink, buf, sizeof buf) > 0) {}

    // 1. Motion passes straight through: latency from the source write to the sink read.
    std::vector<double> lat;
    for (int i = 0; i < 300; i++) {
        double t0 = nowMs();
        emit(src, { ev(EV_REL, REL_X, 3) });
        bool got = false;
        while (!got && nowMs() - t0 < 500) {
            pollfd pf{ sink, POLLIN, 0 };
            poll(&pf, 1, 100);
            ssize_t r = read(sink, buf, sizeof buf);
            for (ssize_t k = 0; k < r / (ssize_t)sizeof(input_event); k++) if (buf[k].type == EV_REL && buf[k].code == REL_X) got = true;
        }
        CHECK(got);
        lat.push_back(nowMs() - t0);
    }
    std::sort(lat.begin(), lat.end());
    std::printf("motion passthrough latency (source write -> sink read, 300 moves): median %.3f ms, p99 %.3f ms, max %.3f ms\n",
                lat[lat.size() / 2], lat[lat.size() * 99 / 100], lat.back());

    // 2. A plain middle click passes through untouched.
    emit(src, { ev(EV_KEY, BTN_MIDDLE, 1) });
    emit(src, { ev(EV_KEY, BTN_MIDDLE, 0) });
    usleep(50000);
    int btnEvents = 0;
    for (ssize_t r; (r = read(sink, buf, sizeof buf)) > 0;)
        for (ssize_t k = 0; k < r / (ssize_t)sizeof(input_event); k++) if (buf[k].type == EV_KEY && buf[k].code == BTN_MIDDLE) btnEvents++;
    CHECK_EQ(btnEvents, 2);

    // 3. Three detents become a smooth glide adding up to exactly 3 * speedPx.
    long hi = 0, lo = 0, frames = 0;
    double first = -1, last = 0, start = nowMs();
    for (int d = 0; d < 3; d++) {
        emit(src, { ev(EV_REL, REL_WHEEL, -1), ev(EV_REL, REL_WHEEL_HI_RES, -120) });
        double until = nowMs() + 300;
        while (nowMs() < until) {
            pollfd pf{ sink, POLLIN, 0 };
            poll(&pf, 1, 20);
            for (ssize_t r; (r = read(sink, buf, sizeof buf)) > 0;)
                for (ssize_t k = 0; k < r / (ssize_t)sizeof(input_event); k++) {
                    if (buf[k].type == EV_REL && buf[k].code == REL_WHEEL_HI_RES) {
                        hi += buf[k].value; frames++;
                        if (first < 0) first = nowMs() - start;
                        last = nowMs() - start;
                    }
                    if (buf[k].type == EV_REL && buf[k].code == REL_WHEEL) lo += buf[k].value;
                }
        }
    }
    double until = nowMs() + 1500;
    while (nowMs() < until) {
        pollfd pf{ sink, POLLIN, 0 };
        poll(&pf, 1, 50);
        for (ssize_t r; (r = read(sink, buf, sizeof buf)) > 0;)
            for (ssize_t k = 0; k < r / (ssize_t)sizeof(input_event); k++) {
                if (buf[k].type == EV_REL && buf[k].code == REL_WHEEL_HI_RES) { hi += buf[k].value; frames++; last = nowMs() - start; }
                if (buf[k].type == EV_REL && buf[k].code == REL_WHEEL) lo += buf[k].value;
            }
    }
    std::printf("3 detents -> hi-res total %ld, legacy %ld, in %ld frames; first emission after %.2f ms, glide ended at %.0f ms\n",
                hi, lo, frames, first, last);
    CHECK_EQ(hi, -450L);
    CHECK_EQ(lo, -3L);
    CHECK(frames > 10);              // smoothed, not passed through
    CHECK(first >= 0 && first < 20); // the glide starts within about a frame

    // 4. Idle: with nothing moving, the engine's threads don't wake at all.
    usleep(300000);
    pid_t self = (pid_t)getpid();    // the main thread (this test) is excluded
    long long c0 = ctxSwitches(self);
    sleep(3);
    long long c1 = ctxSwitches(self);
    std::printf("idle: %lld context switches in the engine's threads over 3 s\n", c1 - c0);
    CHECK_EQ(c1 - c0, 0LL);

    // 5. Stop gives the mouse back: we can grab it ourselves afterwards.
    engine->stop();
    int probe = open(srcNodes[0].c_str(), O_RDONLY | O_CLOEXEC);
    CHECK(probe >= 0 && ioctl(probe, EVIOCGRAB, 1) == 0);
    if (probe >= 0) { ioctl(probe, EVIOCGRAB, 0); close(probe); }
    CHECK(nodesNamed(smooly::lnx::kPointerName).size() == before.size());   // virtual pointer destroyed

    close(sink);
    ioctl(src, UI_DEV_DESTROY);
    close(src);
    return finish("linux_loopback");
}
