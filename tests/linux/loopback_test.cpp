// End to end through the kernel: a synthetic uinput mouse in, the engine's virtual
// pointer out. Proves the grab, the passthrough, the smoothing and the idle behaviour on
// a real input stack. Exit 77 (ctest: skipped) when /dev/uinput or /dev/input aren't usable.
#include "engine.h"
#include "store.h"
#include "uinput.h"
#include "check.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <atomic>
#include <mutex>
#include <poll.h>
#include <sched.h>
#include <set>
#include <string>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

static const char* kSource = "smooly loopback mouse";
static std::mutex g_capMx;
static std::vector<int> g_capCodes;   // EngineEvents::captured, from the engine's thread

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
static double evMs(const input_event& e) { return e.time.tv_sec * 1e3 + e.time.tv_usec / 1e3; }
static double pct(std::vector<double> v, int p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, v.size() * (size_t)p / 100)];
}

// One move through the engine, in ms (-1: never arrived): from just before the source
// write to the kernel's timestamp on the engine's output (both CLOCK_MONOTONIC), so how
// fast this test thread wakes up to read it doesn't count.
static double roundTrip(int src, int sink) {
    input_event buf[256];
    const double t0 = nowMs();
    emit(src, { ev(EV_REL, REL_X, 3) });
    while (nowMs() - t0 < 500) {
        pollfd pf{ sink, POLLIN, 0 };
        poll(&pf, 1, 100);
        ssize_t r = read(sink, buf, sizeof buf);
        for (ssize_t k = 0; k < r / (ssize_t)sizeof(input_event); k++)
            if (buf[k].type == EV_REL && buf[k].code == REL_X) return std::max(0.0, evMs(buf[k]) - t0);
    }
    return -1.0;
}
static void printLatency(const char* what, const std::vector<double>& lat) {
    std::printf("%s: median %.3f ms, p99 %.3f ms, max %.3f ms (%zu moves)\n", what, pct(lat, 50), pct(lat, 99), pct(lat, 100), lat.size());
}

// Read wheel frames from the sink for `ms`, with their kernel timestamps (CLOCK_MONOTONIC).
struct Frame { double t; int v; };
static void collectFrames(int sink, double ms, std::vector<Frame>* out) {
    input_event buf[256];
    const double until = nowMs() + ms;
    while (nowMs() < until) {
        pollfd pf{ sink, POLLIN, 0 };
        poll(&pf, 1, 20);
        for (ssize_t r; (r = read(sink, buf, sizeof buf)) > 0;)
            for (ssize_t k = 0; k < r / (ssize_t)sizeof(input_event); k++)
                if (buf[k].type == EV_REL && buf[k].code == REL_WHEEL_HI_RES) out->push_back({ evMs(buf[k]), buf[k].value });
    }
}
// Frame spacing while a glide moves fast enough to send something every frame (|v| >= 4 on
// both sides): the typical period, the worst deviation from it, and frames that came late
// by half a period or more (a dropped or slipped frame).
static void printPacing(const char* what, const std::vector<Frame>& f) {
    std::vector<double> iv;
    for (size_t i = 1; i < f.size(); i++)
        if (std::abs(f[i].v) >= 4 && std::abs(f[i - 1].v) >= 4) iv.push_back(f[i].t - f[i - 1].t);
    if (iv.size() < 4) { std::printf("%s: too few frames (%zu)\n", what, iv.size()); return; }
    const double med = pct(iv, 50);
    std::vector<double> dev; int late = 0;
    for (double d : iv) { dev.push_back(std::fabs(d - med)); if (d > med * 1.5) late++; }
    std::printf("%s: period %.3f ms (%.2f Hz), jitter p99 %.3f ms, max %.3f ms, %d of %zu frames late\n",
                what, med, 1000.0 / med, pct(dev, 99), pct(dev, 100), late, iv.size());
}

// Scheduling policy of every engine thread (rtkit grants SCHED_RR | SCHED_RESET_ON_FORK).
static void printPolicies(pid_t skip) {
    int rr = 0, other = 0;
    if (DIR* d = opendir("/proc/self/task")) {
        while (dirent* de = readdir(d)) {
            if (de->d_name[0] == '.' || atoi(de->d_name) == skip) continue;
            int p = sched_getscheduler(atoi(de->d_name));
            if (p < 0) continue;
            if ((p & ~SCHED_RESET_ON_FORK) == SCHED_RR || (p & ~SCHED_RESET_ON_FORK) == SCHED_FIFO) rr++; else other++;
        }
        closedir(d);
    }
    std::printf("engine threads: %d real-time, %d normal\n", rr, other);
}

// Busy threads at normal priority on every core, the way a compile or a game loads the CPU.
struct Load {
    std::atomic<bool> stop{false};
    std::vector<std::thread> t;
    explicit Load(unsigned n) { for (unsigned i = 0; i < n; i++) t.emplace_back([this] { volatile unsigned long x = 0; while (!stop.load(std::memory_order_relaxed)) x = x + 1; }); }
    ~Load() { stop = true; for (auto& th : t) th.join(); }
};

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
    evs.captured = [](int code) { std::lock_guard<std::mutex> lk(g_capMx); g_capCodes.push_back(code); };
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
    { int clk = CLOCK_MONOTONIC; ioctl(sink, EVIOCSCLOCKID, &clk); }
    input_event buf[256];
    usleep(100000);
    while (read(sink, buf, sizeof buf) > 0) {}

    printPolicies((pid_t)getpid());
    // 1. Motion passes straight through: latency from the source write to the sink read.
    std::vector<double> lat;
    for (int i = 0; i < 300; i++) {
        double l = roundTrip(src, sink);
        CHECK(l >= 0);
        lat.push_back(l);
    }
    std::sort(lat.begin(), lat.end());
    std::printf("motion passthrough latency (source write -> engine output, 300 moves): median %.3f ms, p99 %.3f ms, max %.3f ms\n",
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
    std::vector<Frame> glide;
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
                        glide.push_back({ evMs(buf[k]), buf[k].value });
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
    printPacing("glide pacing", glide);

    // 3b. The same under load: every core busy at normal priority. Motion and frames
    // should still go out on time when the input and frame threads are real-time.
    {
        Load load(std::max(1u, std::thread::hardware_concurrency()));
        usleep(100000);
        std::vector<double> l;
        for (int i = 0; i < 150; i++) { double v = roundTrip(src, sink); if (v >= 0) l.push_back(v); usleep(2000); }
        printLatency("motion latency, all cores busy", l);
        std::vector<Frame> f;
        emit(src, { ev(EV_REL, REL_WHEEL, -1), ev(EV_REL, REL_WHEEL_HI_RES, -120) });
        collectFrames(sink, 300, &f);
        emit(src, { ev(EV_REL, REL_WHEEL, -1), ev(EV_REL, REL_WHEEL_HI_RES, -120) });
        collectFrames(sink, 900, &f);
        printPacing("glide pacing, all cores busy", f);
    }
    {   // let the loaded glide finish
        std::vector<Frame> f; collectFrames(sink, 600, &f);
    }

    // 3c. Motion while a glide runs: the frame thread ticks and writes every frame, and
    // must not hold the pointer up.
    {
        std::vector<double> l;
        for (int round = 0; round < 4; round++) {
            emit(src, { ev(EV_REL, REL_WHEEL, -1), ev(EV_REL, REL_WHEEL_HI_RES, -120) });
            for (int i = 0; i < 60; i++) { double v = roundTrip(src, sink); if (v >= 0) l.push_back(v); usleep(1500); }
        }
        printLatency("motion latency during a glide", l);
        std::vector<Frame> f; collectFrames(sink, 1200, &f);
    }

    // 3d. Hotplug while moving: other devices appearing and going (a dock, a receiver
    // waking) must not hold up the grabbed mouse.
    {
        std::vector<double> l;
        for (int round = 0; round < 8; round++) {
            int extra = smooly::lnx::createUinput("smooly loopback churn", setupSource, BUS_USB);
            for (int i = 0; i < 15; i++) { double v = roundTrip(src, sink); if (v >= 0) l.push_back(v); usleep(1000); }
            if (extra >= 0) { ioctl(extra, UI_DEV_DESTROY); close(extra); }
            for (int i = 0; i < 15; i++) { double v = roundTrip(src, sink); if (v >= 0) l.push_back(v); usleep(1000); }
        }
        printLatency("motion latency while devices come and go", l);
        usleep(1000000);              // the engine reports the access state once a hotplug burst settles
    }

    // 3e. Capture mode (the Buttons page's "+" field): a Back press is reported, not
    // passed on, followed by its drag, wheel and release.
    {
        g_capCodes.clear();
        engine->setCapture(true);
        while (read(sink, buf, sizeof buf) > 0) {}
        emit(src, { ev(EV_KEY, BTN_SIDE, 1) });
        emit(src, { ev(EV_REL, REL_X, 20) });
        emit(src, { ev(EV_REL, REL_WHEEL, -1), ev(EV_REL, REL_WHEEL_HI_RES, -120) });
        emit(src, { ev(EV_KEY, BTN_SIDE, 0) });
        usleep(100000);
        int leaked = 0;
        for (ssize_t r; (r = read(sink, buf, sizeof buf)) > 0;)
            for (ssize_t k = 0; k < r / (ssize_t)sizeof(input_event); k++) if (buf[k].type == EV_KEY && buf[k].code == BTN_SIDE) leaked++;
        engine->setCapture(false);
        std::vector<int> got;
        { std::lock_guard<std::mutex> lk(g_capMx); got = g_capCodes; }
        std::printf("capture: %zu codes:", got.size());
        for (int c : got) std::printf(" 0x%x", c);
        std::printf("\n");
        CHECK_EQ(leaked, 0);
        CHECK(got.size() == 4);
        if (got.size() == 4) {
            CHECK_EQ(got[0], 4);
            CHECK_EQ(got[1], 4 | kCapDrag);
            CHECK_EQ(got[2], 4 | kCapScroll);
            CHECK_EQ(got[3], 4 | kCapUp);
        }
    }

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
