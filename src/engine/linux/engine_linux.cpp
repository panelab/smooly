// engine_linux.cpp: smooly's Linux engine. evdev grab + uinput virtual pointer, so it
// works the same under X11 and every Wayland compositor.
//
// Threads, each blocked in the kernel while there is nothing to do (0 wakeups at idle):
//   input   epoll over the grabbed mice + a hotplug eventfd + a stop eventfd. Reads a
//           report, runs it through Core (motion goes straight back out), done. Hotplug
//           work reaches it ready to use: it only grabs a new mouse and adds it to epoll.
//   frame   the wheel glide / hold timers. Parked on an eventfd while nothing is in
//           flight; runs at the display's frame rate only while an axis is moving.
//   action  everything slow: key combos, Hyprland IPC, starting programs, settings writes.
//   hypr    Hyprland's event socket (which window is in front). Blocking reads.
//   x11     the same for X11 (_NET_ACTIVE_WINDOW), when there is no Hyprland.
//   effect  shake to locate: grows the pointer along a bezier curve (Hyprland only), parked until a shake.
//   aux     normal priority helper for what the real-time threads must never wait on: the
//           rtkit request that makes them real-time (busctl), hotplug (inotify on
//           /dev/input: opening and probing new nodes, the access problem report), and the
//           refresh rate frames are paced at (display.h). Parked in poll() on inotify, the
//           display connection and an eventfd.
#include "engine.h"
#include "store.h"
#include "ini.h"
#include "core.h"
#include "devices.h"
#include "uinput.h"
#include "actions.h"
#include "hypr.h"
#include "rules.h"
#include "x11focus.h"
#include "access.h"
#include "ease.h"
#include "shakecursor.h"
#include "rt.h"
#include "pimutex.h"
#include "pacing.h"
#include "display.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <thread>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <unistd.h>

namespace smooly {
namespace lnx {

static double monoMs() {
    timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}
static int64_t monoNs() {
    timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}
// Arm `tfd` to fire at an absolute CLOCK_MONOTONIC time (0 disarms).
static void armAt(int tfd, int64_t ns) {
    itimerspec it{};
    if (ns > 0) { int64_t sec; long nsec; splitNs(ns, &sec, &nsec); it.it_value.tv_sec = (time_t)sec; it.it_value.tv_nsec = nsec; }
    timerfd_settime(tfd, TFD_TIMER_ABSTIME, &it, nullptr);
}
static void signalFd(int fd) { if (fd >= 0) { uint64_t one = 1; ssize_t r = ::write(fd, &one, sizeof one); (void)r; } }
static void drainFd(int fd) { uint64_t v; ssize_t r = ::read(fd, &v, sizeof v); (void)r; }

struct Dev {
    uint32_t id = 0;
    std::string path;
    DevCaps caps;
    int fd = -1;
    bool grabbed = false;
    bool monoClock = false;
    bool want = false;             // a mouse to grab (wantMouse), decided when it was probed
    ReportReader rd;
    std::atomic<int> prof{-1};     // profile its device: rule asks for (-1 none)
};

class LinuxEngine final : public Engine, private Host {
public:
    LinuxEngine() : core_(*this) {}
    ~LinuxEngine() override { stop(); }

    bool start(const EngineEvents& ev, std::wstring* error) override;
    void stop() override;
    Capabilities caps() const override;
    std::vector<int> unavailableActions() const override;
    // Move / Resize window belong to the compositor (Super + drag); Rotate needs touch injection.
    std::vector<int> unavailableDragActions() const override { return { 11, 12, 13, 16 }; }   // 16 Pinch zoom: macOS only
    std::vector<int> unavailableScrollActions() const override { return { 11, 12, 13, 15 }; }   // Resize window, Desktop & Launchpad: macOS only
    std::wstring platformName() const override { return L"Linux"; }
    void buttonsChanged() override { refreshSnapshot(); }
    void settingsChanged() override { refreshSnapshot(); reapplyFront(); applyTrackpad(); }
    void setMaster(bool on) override {
        (void)on;                  // the app has already set g_cfg.enabled
        refreshSnapshot();
        Pass p; CoreLock(*this, p)->reset();
    }
    void reloadAll() override {
        { Pass p; CoreLock(*this, p)->reset(); }
        refreshSnapshot(); reapplyFront();
    }
    void setCapture(bool on) override { Pass p; CoreLock(*this, p)->setCapture(on); }
    void applyProfileRules() override {
        bool swapped;
        { std::lock_guard<std::mutex> lk(g_mutex); swapped = SwapProfile(g_rules.wanted()); }
        if (swapped) { refreshSnapshot(); if (ev_.profileChanged) ev_.profileChanged(); }
    }
    std::vector<DeviceInfo> mice() override;
    std::vector<std::wstring> runningApps() override;
    std::wstring frontApp() override { std::lock_guard<std::mutex> lk(appMx_); return lastApp_; }
    InputHealth inputHealth() override {
        InputHealth h;
        h.running = running_.load();
        for (const auto& d : mice()) if (d.grabbed) h.mouse = true;
        h.desktop = fromUtf8(desktop_);
        std::lock_guard<std::mutex> lk(accMx_);
        h.keyboard = h.running && deniedKbds_.empty();
        return h;
    }
    std::wstring status() override;
    EngineProblem problem() override { std::lock_guard<std::mutex> lk(accMx_); return problem_; }
    bool isStartupOn() override;
    void setStartup(bool on) override;

private:
    // ---- Host: called by Core, always inside a CoreLock ----
    // Nothing here writes, posts or wakes anything while coreMx_ is held: it all lands in
    // the lock holder's Pass and goes out once the lock is released (CoreLock's end).
    void pointer(const input_event* ev, int n) override { emit(false, ev, n); }
    void keyboard(const input_event* ev, int n) override { emit(true, ev, n); }
    void run(Cmd&& c) override { pass_->cmds.push_back(std::move(c)); }
    // Only onReport asks (a press or a notch), so only on the input thread, which is the
    // one thread that changes kbds_: it reads the list without a lock. The frame thread
    // samples with sampleMods() before taking coreMx_ and passes the result to tick().
    int mods() override {
        const int m = actions_ ? actions_->heldMods() : 0;
        return m | kbdMods([this] { int k = 0; for (int fd : kbds_) k |= keyboardMods(fd); return k; });
    }
    void shake(double holdMs) override { pass_->shakeMs = std::max(pass_->shakeMs, holdMs); }
    void captured(int code) override { Cmd c; c.kind = Cmd::Captured; c.a = code; pass_->cmds.push_back(std::move(c)); }
    void notify(const std::wstring& t) override { Cmd c; c.kind = Cmd::Notify; c.text = t; pass_->cmds.push_back(std::move(c)); }

    // What one locked pass through Core produced (Host calls), delivered after the lock.
    struct Pass {
        OutBatch out;
        std::vector<Cmd> cmds;          // with the app callbacks (Captured, Notify): the action thread makes them, in order
        double shakeMs = 0.0;
        Pass() { cmds.reserve(16); }
        void clear() { out.clear(); cmds.clear(); shakeMs = 0.0; }
    };
    // Holds coreMx_ for one pass. On the way out it takes outMx_ before letting go of
    // coreMx_ and makes the uinput writes after: the other real-time thread can run Core
    // while this one writes, and writes still leave in the order Core made them.
    class CoreLock {
    public:
        CoreLock(LinuxEngine& e, Pass& p) : e_(e), p_(p), lk_(e.coreMx_) { p_.clear(); e_.pass_ = &p_; }
        ~CoreLock() { e_.pass_ = nullptr; e_.deliver(lk_, p_); }
        Core* operator->() { return &e_.core_; }
        CoreLock(const CoreLock&) = delete;
        CoreLock& operator=(const CoreLock&) = delete;
    private:
        LinuxEngine& e_; Pass& p_; std::unique_lock<PiMutex> lk_;
    };
    Pass* pass_ = nullptr;                      // the coreMx_ holder's
    Pass inPass_, framePass_;                   // the input and frame threads' own, reused
    std::atomic<bool> frameWantsMods_{false};   // the next tick reads the modifiers
    // Write order between passes. PI: mostly the two real-time threads, but the app and the
    // event threads deliver their (rare) passes through it too.
    PiMutex outMx_;
    void emit(bool kbd, const input_event* ev, int n);
    void deliver(std::unique_lock<PiMutex>& core, Pass& p);
    void enqueue(Cmd&& c);
    void shakeNow(double holdMs);
    int sampleMods();
    // Keyboard modifiers, cached for kModsFreshNs: a spinning hi-res wheel asked every
    // keyboard node (one EVIOCGKEY each) per event. Shared by the input and frame threads.
    // (sample time ns << 4) | mods, 0 = none.
    static constexpr int64_t kModsFreshNs = 2000000;
    std::atomic<uint64_t> kbdMods_{0};
    template <class Ask> int kbdMods(Ask&& ask) {
        const int64_t now = monoNs();
        const uint64_t c = kbdMods_.load(std::memory_order_relaxed);
        if (c && now - (int64_t)(c >> 4) < kModsFreshNs) return (int)(c & 15);
        const int m = ask();
        kbdMods_.store(((uint64_t)now << 4) | (uint64_t)(m & 15), std::memory_order_relaxed);
        return m;
    }

    // ---- state ----
    EngineEvents ev_;
    std::shared_ptr<VirtualDevices> out_ = std::make_shared<VirtualDevices>();
    std::shared_ptr<Actions> actions_;
    // Core's state. PI: the real-time input and frame threads share it with the app,
    // Hyprland's and X11's event threads and the action thread (settings, the app in
    // front, capture, status), any of which can be preempted while holding it.
    PiMutex coreMx_;
    Core core_;
    std::atomic<bool> running_{false};
    bool hyprland_ = false;
    // The rate frames are paced at: the monitor under the pointer where that is known
    // (display.h). Written by the aux thread, read by the frame and effect threads.
    std::atomic<double> frameHz_{kDefaultRefreshHz};
    std::unique_ptr<Display> display_;          // aux thread
    std::vector<Monitor> mons_;                 // aux thread
    std::atomic<bool> multiRate_{false};        // monitors differ: a glide asks where the pointer is
    std::atomic<bool> ratePoke_{false};         // aux: pick the rate for where the pointer is now
    std::atomic<bool> monsStale_{false};        // aux: the monitors changed, ask again
    void refreshRate(bool requery);

    // devs_ structure. The input thread is the only writer (start() before it runs); the
    // app reads it for mice() and status(). PI: the input thread takes it on a hotplug,
    // and a preempted app thread holding it would otherwise freeze the pointer.
    PiMutex devMx_;
    std::vector<std::unique_ptr<Dev>> devs_;
    // Keyboard nodes asked for modifier state. Written by the input thread under kbMx_;
    // both real-time threads read it, so no priority inheritance is needed.
    std::mutex kbMx_;
    std::vector<int> kbds_;
    std::atomic<uint32_t> nextDevId_{1};        // monotonic id per opened device
    double lastReportMs_ = 0.0;                 // input thread: monotonic floor for kernel event timestamps
    int curDevProf_ = -1;                       // input thread: the profile the mouse in use asked for

    // Why mice aren't driven (access.h): nodes we may not open, mice another program holds,
    // and what the app is told about it. Written by start() and the aux thread.
    std::mutex accMx_;
    std::map<std::string, std::string> deniedMice_, busyMice_;   // path -> name
    std::set<std::string> deniedKbds_;
    bool uinputDenied_ = false;
    std::string uinputErr_;
    EngineProblem problem_;
    void forgetAccess(const std::string& path);
    void noteDenied(const std::string& path, int err);
    void updateProblem();
    double problemDue_ = 0;                     // aux thread: when to recompute it after a hotplug burst

    // Hotplug, across threads. The aux thread opens and probes a new node (discover) and
    // queues it; the input thread grabs it and adds it to epoll (attach), or takes one out
    // (detach), and queues back what happened for the aux thread to report.
    struct HpReq { std::unique_ptr<Dev> dev; std::string gone; };    // a device to attach, or a path that went away
    // closeFd: a node the input thread is done with. close() on an evdev fd waits out an RCU
    // grace period in the kernel (evdev_detach_client -> synchronize_rcu, often several ms),
    // so the aux thread closes it.
    struct HpRes { std::string path, name; bool mouse = false, grabbed = false, busy = false, removed = false; int closeFd = -1; };
    PiMutex hpMx_;                               // aux (normal) <-> input (real-time)
    std::vector<HpReq> hpIn_;
    std::vector<HpRes> hpOut_;
    std::unique_ptr<Dev> discover(const std::string& path);
    HpRes attach(std::unique_ptr<Dev> d);
    HpRes detach(Dev* d);
    void takeHotplug();
    void postResults(std::vector<HpRes>& res);
    void reportResults(std::vector<HpRes>& res);

    int epfd_ = -1, inofd_ = -1, stopfd_ = -1, framefd_ = -1, auxfd_ = -1, hpfd_ = -1;
    char stopTag_ = 0, hpTag_ = 0;
    std::thread input_, frame_, worker_, hyprThr_, effect_, x11_, aux_;
    // The real-time threads, and whether they still want the aux thread to ask rtkit.
    std::atomic<pid_t> inputTid_{0}, frameTid_{0};
    std::atomic<bool> inputWantsRt_{false}, frameWantsRt_{false};
    void raiseSelf(std::atomic<pid_t>& tid, std::atomic<bool>& wants, int prio, const char* name);
    void auxLoop();

    // The action thread's queue. PI: the real-time threads push, the normal action thread
    // pops. It waits on qfd_ (an eventfd), so a push never waits for it to wake.
    PiMutex qMx_; std::deque<Cmd> q_; int qfd_ = -1;
    std::atomic<bool> workerStop_{false};       // set once everything left to release is queued
    std::mutex stopMx_; std::condition_variable stopCv_;
    std::atomic<int> hyprFd_{-1};
    std::mutex hyprFdMx_;                       // stop() shuts the socket down; the thread closes it: never a reused number
    std::unique_ptr<X11Focus> x11focus_;

    // Shake to locate (Hyprland). fxUntil_: stay big until then (monotonic ms, 0: not
    // shaking). fxParked_: the effect thread waits on fxCv_ and needs a notify to see a
    // change. fxGen_: bumped when what a shake draws must be worked out again.
    std::mutex fxMx_; std::condition_variable fxCv_;
    std::atomic<double> fxUntil_{0.0}, fxFactor_{2.9};
    std::atomic<bool> fxParked_{false};
    std::atomic<uint64_t> fxGen_{0};
    std::mutex fxScalesMx_; std::vector<int> fxScales_{ 1 };   // ceil(monitor scale)s in use (Hyprland asks size x scale)
    std::wstring fxKey_;            // the settings the zoom was last prepared from (under fxScalesMx_)
    void fxInvalidate();

    std::mutex appMx_;
    std::string frontCls_, frontTitle_;          // what is in front now (UTF-8)
    std::wstring lastApp_;                       // last app in front that isn't smooly
    std::string desktop_;
    // Touchpads stay with libinput and the compositor (smooly grabs mice only), so their
    // direction and speed are set through the desktop: Hyprland's keywords or GNOME's
    // gsettings. What was last applied, so a settings change only touches what changed.
    int tpDirApplied_ = 0, tpSpeedApplied_ = 100;
    void applyTrackpad(bool force = false);

    // ---- pieces ----
    void inputLoop();
    void handleInotify();
    bool readDevice(Dev* d);
    void frameLoop();
    void workerLoop();
    void execute(Cmd& c, bool stopping);
    void hyprLoop();
    void effectLoop();
    void refreshSnapshot();
    void applyFront(const std::string& cls, const std::string& title);
    void reapplyFront() { std::string c, t; { std::lock_guard<std::mutex> lk(appMx_); c = frontCls_; t = frontTitle_; } applyFront(c, t); }
    bool waitStop(int ms) {
        std::unique_lock<std::mutex> lk(stopMx_);
        return stopCv_.wait_for(lk, std::chrono::milliseconds(ms), [&] { return !running_.load(); });
    }
};

// ---- Core passes ----------------------------------------------------------------------
void LinuxEngine::emit(bool kbd, const input_event* ev, int n) {
    if (pass_->out.add(kbd, ev, n)) return;
    // Full (a long burst in one read): send what is queued first, so the order holds. outMx_
    // as in deliver(): a pass another thread is still writing goes out before this.
    std::lock_guard<PiMutex> order(outMx_);
    pass_->out.each([&](bool k, const input_event* e, int m) { k ? out_->keyboard(e, m) : out_->pointer(e, m); });
    pass_->out.clear();
    if (!pass_->out.add(kbd, ev, n)) kbd ? out_->keyboard(ev, n) : out_->pointer(ev, n);
}

void LinuxEngine::deliver(std::unique_lock<PiMutex>& core, Pass& p) {
    if (!p.out.empty()) {
        std::lock_guard<PiMutex> order(outMx_);
        core.unlock();
        p.out.each([&](bool k, const input_event* e, int m) { k ? out_->keyboard(e, m) : out_->pointer(e, m); });
    } else {
        core.unlock();
    }
    for (Cmd& c : p.cmds) enqueue(std::move(c));
    if (p.shakeMs > 0.0) shakeNow(p.shakeMs);
}

// Frame thread, outside coreMx_. kbMx_ keeps a keyboard the input thread is detaching
// from being asked after it closed.
int LinuxEngine::sampleMods() {
    const int m = actions_ ? actions_->heldMods() : 0;
    return m | kbdMods([this] {
        std::lock_guard<std::mutex> lk(kbMx_);
        int k = 0;
        for (int fd : kbds_) k |= keyboardMods(fd);
        return k;
    });
}

// ---- start / stop ---------------------------------------------------------------------
static const wchar_t* kAccessHelp =
    L" Add yourself to the input group (sudo usermod -aG input $USER, then log out and back in), and install "
    L"the udev rule from packaging/linux/99-smooly-uinput.rules (sudo cp 99-smooly-uinput.rules /etc/udev/rules.d/ "
    L"&& sudo udevadm control --reload-rules && sudo udevadm trigger).";

bool LinuxEngine::start(const EngineEvents& ev, std::wstring* error) {
    if (running_) return true;
    ev_ = ev;
    // An entry written by an older smooly may start /opt/smooly/usr/bin/smooly directly
    // (skipping AppRun): point it at the launcher's command.
    if (isStartupOn()) setStartup(true);
    std::string err;
    if (!out_->open(&err)) {
        { std::lock_guard<std::mutex> lk(accMx_); uinputDenied_ = true; uinputErr_ = err; }
        updateProblem();
        if (error) *error = problem().text;
        if (error && error->empty()) *error = L"smooly can't create its virtual mouse: /dev/uinput isn't writable (" + fromUtf8(err) + L")." + kAccessHelp;
        return false;
    }
    { std::lock_guard<std::mutex> lk(accMx_); uinputDenied_ = false; uinputErr_.clear(); }
    hyprland_ = hypr::available();
    fxUntil_ = 0.0;                         // a shake from before a restart is stale
    const char* xdgDesk = std::getenv("XDG_CURRENT_DESKTOP");
    desktop_ = hyprland_ ? "Hyprland" : xdgDesk && *xdgDesk ? xdgDesk : std::getenv("WAYLAND_DISPLAY") ? "Wayland" : std::getenv("DISPLAY") ? "X11" : "unknown";
    actions_ = std::make_shared<Actions>(out_, hyprland_);

    epfd_ = epoll_create1(EPOLL_CLOEXEC);
    stopfd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    framefd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    qfd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    auxfd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    hpfd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    inofd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inofd_ >= 0) inotify_add_watch(inofd_, "/dev/input", IN_CREATE | IN_ATTRIB | IN_DELETE);
    epoll_event e{}; e.events = EPOLLIN;
    e.data.ptr = &stopTag_; epoll_ctl(epfd_, EPOLL_CTL_ADD, stopfd_, &e);
    e.data.ptr = &hpTag_; epoll_ctl(epfd_, EPOLL_CTL_ADD, hpfd_, &e);

    refreshSnapshot();
    // Nodes we may not open are not an error here: updateProblem() says which mice they
    // are and how to fix it, and the inotify watch picks them up once access is granted.
    DIR* dir = opendir("/dev/input");
    if (dir) {
        while (dirent* de = readdir(dir))
            if (!std::strncmp(de->d_name, "event", 5))
                if (auto d = discover(std::string("/dev/input/") + de->d_name)) {   // no input thread yet: attach here
                    std::vector<HpRes> res{ attach(std::move(d)) };
                    reportResults(res);
                }
        closedir(dir);
    }
    updateProblem();
    if (!dir) {
        running_ = true;      // so stop() tears down what was set up
        stop();
        if (error) *error = L"smooly can't open /dev/input (" + fromUtf8(std::strerror(errno)) + L")." + std::wstring(kAccessHelp);
        return false;
    }
    running_ = true;
    applyTrackpad(true);
    aux_ = std::thread([this] { auxLoop(); });
    worker_ = std::thread([this] { workerLoop(); });
    frame_ = std::thread([this] { frameLoop(); });
    input_ = std::thread([this] { inputLoop(); });
    if (hyprland_) {
        hyprThr_ = std::thread([this] { hyprLoop(); });
        effect_ = std::thread([this] { effectLoop(); });
    } else if (std::getenv("DISPLAY")) {
        x11focus_ = X11Focus::create();
        if (x11focus_) x11_ = std::thread([this] {
            x11focus_->run([this](const std::string& c, const std::string& t) { applyFront(c, t); });
        });
    }
    return true;
}

void LinuxEngine::stop() {
    if (!running_.exchange(false)) return;
    signalFd(auxfd_);                       // first, so no rtkit request is in flight for a thread that is exiting
    if (aux_.joinable()) aux_.join();
    signalFd(stopfd_);
    if (input_.joinable()) input_.join();
    { Pass p; CoreLock cl(*this, p); cl->reset(); cl->forgetDevices(); }   // queues the release of anything held
    signalFd(framefd_);
    if (frame_.joinable()) frame_.join();
    // The releases are out: hand the mice back now. Nobody reads them from here on, and the
    // joins below can wait up to a second or two (a Hyprland request, a theme build), which
    // froze the pointer for that long on every Retry and quit.
    {
        std::lock_guard<PiMutex> lk(devMx_);
        for (auto& d : devs_) if (d->fd >= 0) { if (d->grabbed) ioctl(d->fd, EVIOCGRAB, 0); ::close(d->fd); }
        devs_.clear();
    }
    workerStop_ = true;                     // everything to release is queued now
    signalFd(qfd_);
    if (worker_.joinable()) worker_.join();
    workerStop_ = false;
    if (actions_) actions_->releaseHeld();
    { std::lock_guard<std::mutex> lk(stopMx_); } stopCv_.notify_all();
    { std::lock_guard<std::mutex> lk(hyprFdMx_); if (int fd = hyprFd_.load(); fd >= 0) ::shutdown(fd, SHUT_RDWR); }
    if (hyprThr_.joinable()) hyprThr_.join();
    { std::lock_guard<std::mutex> lk(fxMx_); } fxCv_.notify_all();
    if (effect_.joinable()) effect_.join();
    if (x11focus_) x11focus_->stop();
    if (x11_.joinable()) x11_.join();
    x11focus_.reset();
    { std::lock_guard<std::mutex> lk(kbMx_); kbds_.clear(); }
    {
        std::lock_guard<PiMutex> lk(hpMx_);                // discovered but never attached
        for (auto& r : hpIn_) if (r.dev && r.dev->fd >= 0) ::close(r.dev->fd);
        for (auto& r : hpOut_) if (r.closeFd >= 0) ::close(r.closeFd);
        hpIn_.clear(); hpOut_.clear();
    }
    problemDue_ = 0;
    { std::lock_guard<std::mutex> lk(accMx_); deniedMice_.clear(); busyMice_.clear(); deniedKbds_.clear(); }
    out_->close();
    rt::forget(inputTid_.exchange(0)); rt::forget(frameTid_.exchange(0));
    inputWantsRt_ = false; frameWantsRt_ = false;
    for (int* fd : { &epfd_, &inofd_, &stopfd_, &framefd_, &auxfd_, &hpfd_, &qfd_ }) if (*fd >= 0) { ::close(*fd); *fd = -1; }
    curDevProf_ = -1;
    lastReportMs_ = 0.0;
}

static bool gnomeDesktop() {
    const char* d = std::getenv("XDG_CURRENT_DESKTOP");
    return d && std::strstr(d, "GNOME");
}

// Mirrors the no-op cases in actions.cpp.
std::vector<int> LinuxEngine::unavailableActions() const {
    std::vector<int> v = { 40, 41, ACT_SPEEDCYCLE, ACT_AUDIOOUT, ACT_APPWINDOWS, ACT_LOOKUP, ACT_SMARTZOOM };
    if (hypr::available()) { v.push_back(29); v.push_back(46); }
    return v;
}

void LinuxEngine::applyTrackpad(bool force) {
    int dir, speed;
    { std::lock_guard<std::mutex> l(g_mutex); dir = g_cfg.tpDir; speed = g_cfg.tpSpeed; }
    const bool hypr = hypr::available();
    if (dir != tpDirApplied_ || (force && dir != 0)) {
        tpDirApplied_ = dir;
        if (dir != 0) {
            const bool natural = dir == 1;
            if (hypr) hypr::keyword("input:touchpad:natural_scroll", natural ? "true" : "false");
            else if (gnomeDesktop())
                spawnDetached({ "gsettings", "set", "org.gnome.desktop.peripherals.touchpad", "natural-scroll", natural ? "true" : "false" });
        }
    }
    if (hypr && (speed != tpSpeedApplied_ || (force && speed != 100))) {
        tpSpeedApplied_ = speed;
        char v[32]; std::snprintf(v, sizeof v, "%.2f", speed / 100.0);
        hypr::keyword("input:touchpad:scroll_factor", v);
    }
}

Capabilities LinuxEngine::caps() const {
    Capabilities c;
    // Asked before start(), so detect the desktop here rather than from start()'s state.
    const bool hypr = hypr::available();
    c.trackpadDir = hypr || gnomeDesktop();
    c.trackpadSpeed = hypr;
    c.trackpadHint = L"Other touchpad settings are in your desktop's settings (Touchpad, or Input Devices on KDE).";
    c.pointerSpeed = false;      // libinput / the compositor own pointer speed
    c.pointerCurve = true;       // we own the device: the curve just scales its deltas
    c.cursorThemes = false;      // XCursor themes are the desktop's
    c.shake = hypr;              // growing the pointer needs Hyprland's IPC (setcursor)
    c.logitech = false;
    c.touchRotate = false;
    c.windowRules = true;
    c.deviceRules = true;
    c.autoUpdate = false;        // distro packages / AppImage update themselves
    c.wholeNotch = true;
    c.appRuleHint = L"window class";
    return c;
}

// ---- devices --------------------------------------------------------------------------
// Aux thread (or start()): open and classify a node, everything that may block or take a
// lock the app holds. nullptr when there is nothing to attach.
std::unique_ptr<Dev> LinuxEngine::discover(const std::string& path) {
    {
        std::lock_guard<PiMutex> lk(devMx_);
        for (auto& d : devs_) if (d->path == path) return nullptr;
    }
    forgetAccess(path);
    int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { noteDenied(path, errno); return nullptr; }
    auto d = std::make_unique<Dev>();
    d->id = nextDevId_++;
    d->path = path;
    if (!probeDevice(fd, &d->caps) || d->caps.ours || (!d->caps.mouse && !d->caps.keyboard)) { ::close(fd); return nullptr; }
    d->fd = fd;
    d->rd.hiresV = d->caps.hiresV; d->rd.hiresH = d->caps.hiresH;
    d->want = d->caps.mouse && wantMouse(d->caps);
    if (!d->want && !d->caps.keyboard) { ::close(fd); d->fd = -1; }   // a mouse we leave alone: listed, never opened again
    if (d->caps.mouse) {
        std::lock_guard<std::mutex> lk(g_mutex);
        d->prof.store(deviceProfileFor(g_cfg, fromUtf8(d->caps.name)));
    }
    return d;
}

// Input thread (or start()): grab it and start reading. Only syscalls on the fd, and the
// device lists' own locks.
LinuxEngine::HpRes LinuxEngine::attach(std::unique_ptr<Dev> d) {
    HpRes r; r.path = d->path; r.name = d->caps.name; r.mouse = d->caps.mouse;
    // The input thread is devs_'s only writer, so it reads it without the lock. The same
    // node can be queued twice (IN_CREATE, then IN_ATTRIB before this ran).
    for (auto& x : devs_) if (x->path == d->path) { r.closeFd = d->fd; r.mouse = false; return r; }
    const int fd = d->fd;
    epoll_event e{}; e.data.ptr = d.get();
    const bool grab = d->want && ioctl(fd, EVIOCGRAB, 1) == 0;
    const bool busy = d->want && !grab && errno == EBUSY;   // another program grabbed it first: say so, don't just pass it by
    if (grab) {
        d->grabbed = true;
        int clk = CLOCK_MONOTONIC;
        d->monoClock = (ioctl(fd, EVIOCSCLOCKID, &clk) == 0);
        e.events = EPOLLIN;
        epoll_ctl(epfd_, EPOLL_CTL_ADD, fd, &e);
    } else if (d->caps.keyboard) {
        r.busy = busy;                        // a mouse + keyboard node: still the busy mouse it is
        // Never read: only asked for its modifier state. Registered with no events so
        // epoll still reports its unplug (EPOLLHUP) while typing wakes nothing.
        e.events = 0;
        epoll_ctl(epfd_, EPOLL_CTL_ADD, fd, &e);
    } else if (fd >= 0) {
        r.busy = busy;
        r.closeFd = fd; d->fd = -1;           // a mouse we leave alone: listed, not driven
    }
    r.grabbed = d->grabbed;
    if (d->caps.keyboard && d->fd >= 0) { std::lock_guard<std::mutex> lk(kbMx_); kbds_.push_back(d->fd); kbdMods_ = 0; }
    std::lock_guard<PiMutex> lk(devMx_);
    devs_.push_back(std::move(d));
    return r;
}

// Input thread: take a device out (unplugged, or its node went away).
LinuxEngine::HpRes LinuxEngine::detach(Dev* d) {
    HpRes r; r.path = d->path; r.name = d->caps.name; r.mouse = d->caps.mouse; r.grabbed = d->grabbed; r.removed = true;
    const uint32_t devId = d->id;
    const int fd = d->fd;
    if (fd >= 0) { std::lock_guard<std::mutex> lk(kbMx_); kbds_.erase(std::remove(kbds_.begin(), kbds_.end(), fd), kbds_.end()); kbdMods_ = 0; }
    {
        std::lock_guard<PiMutex> lk(devMx_);           // out of the lists first, so nobody asks a closed fd
        devs_.erase(std::remove_if(devs_.begin(), devs_.end(), [d](const std::unique_ptr<Dev>& p) { return p.get() == d; }), devs_.end());
    }
    if (fd >= 0) { epoll_ctl(epfd_, EPOLL_CTL_DEL, fd, nullptr); r.closeFd = fd; }
    if (r.grabbed) CoreLock(*this, inPass_)->onDeviceRemoved(devId);   // its release will never come
    return r;
}

// Input thread: the aux thread queued new devices or gone nodes.
void LinuxEngine::takeHotplug() {
    drainFd(hpfd_);
    std::vector<HpReq> reqs;
    { std::lock_guard<PiMutex> lk(hpMx_); reqs.swap(hpIn_); }
    std::vector<HpRes> res;
    for (auto& q : reqs) {
        if (q.dev) { res.push_back(attach(std::move(q.dev))); continue; }
        Dev* gone = nullptr;
        for (auto& d : devs_) if (d->path == q.gone) gone = d.get();
        if (gone) res.push_back(detach(gone));
    }
    postResults(res);
}

// Input thread: hand what happened to the aux thread, which reports it.
void LinuxEngine::postResults(std::vector<HpRes>& res) {
    if (res.empty()) return;
    {
        std::lock_guard<PiMutex> lk(hpMx_);
        for (auto& r : res) hpOut_.push_back(std::move(r));
    }
    signalFd(auxfd_);
}

// Aux thread (or start()): log and announce attach / detach results.
void LinuxEngine::reportResults(std::vector<HpRes>& res) {
    bool mice = false;
    for (auto& r : res) {
        if (r.closeFd >= 0) ::close(r.closeFd);
        if (r.busy) {
            std::lock_guard<std::mutex> lk(accMx_);
            busyMice_[r.path] = r.name;
            std::fprintf(stderr, "smooly: %s (%s) is grabbed by another program\n", r.path.c_str(), r.name.c_str());
        }
        if (r.removed) forgetAccess(r.path);
        if (r.mouse) mice = true;
    }
    if (mice && running_ && ev_.devicesChanged) ev_.devicesChanged();
}

void LinuxEngine::forgetAccess(const std::string& path) {
    std::lock_guard<std::mutex> lk(accMx_);
    deniedMice_.erase(path); busyMice_.erase(path); deniedKbds_.erase(path);
}

void LinuxEngine::noteDenied(const std::string& path, int err) {
    if (err != EACCES && err != EPERM) return;              // ENODEV / ENOENT: it just went away
    DevCaps c;
    if (!probeSysfs("/sys/class/input", path.substr(path.rfind('/') + 1), &c)) return;
    std::lock_guard<std::mutex> lk(accMx_);
    if (c.mouse && wantMouse(c)) {
        if (deniedMice_.emplace(path, c.name).second)
            std::fprintf(stderr, "smooly: can't open %s (%s): %s\n", path.c_str(), c.name.c_str(), std::strerror(err));
    } else if (c.keyboard) {
        deniedKbds_.insert(path);
    }
}

// Recomputes what the app is told, and logs and announces it only when it changed, so a
// burst of udev events (or a retry every few seconds) costs no log lines.
void LinuxEngine::updateProblem() {
    AccessFacts f;
    {
        std::lock_guard<PiMutex> lk(devMx_);
        for (auto& d : devs_) if (d->grabbed) f.drivenMice++;
    }
    {
        std::lock_guard<std::mutex> lk(accMx_);
        for (auto& [p, n] : deniedMice_) if (std::find(f.deniedMice.begin(), f.deniedMice.end(), n) == f.deniedMice.end()) f.deniedMice.push_back(n);
        for (auto& [p, n] : busyMice_) if (std::find(f.busyMice.begin(), f.busyMice.end(), n) == f.busyMice.end()) f.busyMice.push_back(n);
        f.deniedKeyboards = (int)deniedKbds_.size();
        f.uinputDenied = uinputDenied_;
        f.uinputError = uinputErr_;
    }
    if (!f.deniedMice.empty() || f.uinputDenied) gatherSystemFacts(&f);   // a few stat()s, only when something is wrong
    AccessAdvice a = adviseAccess(f);
    EngineProblem p;
    p.text = fromUtf8(a.text); p.command = fromUtf8(a.command); p.fixScript = fromUtf8(a.fixScript); p.relogin = a.relogin;
    {
        std::lock_guard<std::mutex> lk(accMx_);
        if (p == problem_) return;
        const bool had = !problem_.text.empty();
        problem_ = p;
        if (!a.text.empty())
            std::fprintf(stderr, "smooly: %s [groups: %s; input group in /etc/group: %s; mice rule installed: %s]\n",
                         a.text.c_str(), processGroups().c_str(), f.inGroupFile ? "yes" : "no", f.ruleInstalled ? "yes" : "no");
        else if (had)
            std::fprintf(stderr, "smooly: mouse access is fine again\n");
    }
    if (ev_.problemChanged) ev_.problemChanged();
}

// Real-time the direct way when that works (instant), else through rtkit on the aux thread:
// the caller goes straight on to its loop instead of waiting on busctl.
void LinuxEngine::raiseSelf(std::atomic<pid_t>& tid, std::atomic<bool>& wants, int prio, const char* name) {
    tid = rt::selfTid();
    if (rt::raiseSelfDirect(prio)) {
        if (std::getenv("SMOOLY_DEBUG")) std::fprintf(stderr, "smooly: %s thread: SCHED_RR\n", name);
        return;
    }
    wants = true;
    signalFd(auxfd_);
}

// A hotplug burst (udev adds a node, then fixes its permissions; a receiver brings up
// several nodes) is reported once it settles, so a node that is briefly unreadable
// between IN_CREATE and udev's chmod doesn't flash an access problem.
static const double kProblemSettleMs = 500.0;

void LinuxEngine::auxLoop() {
    display_ = Display::create(hyprland_);
    refreshRate(true);
    while (running_) {
        if (inputWantsRt_.exchange(false)) {
            const std::string how = rt::raiseOther(inputTid_, 11, "input");
            if (std::getenv("SMOOLY_DEBUG")) std::fprintf(stderr, "smooly: input thread: %s\n", how.c_str());
        }
        if (frameWantsRt_.exchange(false)) {
            const std::string how = rt::raiseOther(frameTid_, 10, "scroll frame");
            if (std::getenv("SMOOLY_DEBUG")) std::fprintf(stderr, "smooly: scroll frame thread: %s\n", how.c_str());
        }
        std::vector<HpRes> res;
        { std::lock_guard<PiMutex> lk(hpMx_); res.swap(hpOut_); }
        if (!res.empty()) {
            reportResults(res);
            if (problemDue_ == 0) problemDue_ = monoMs() + kProblemSettleMs;
        }
        if (problemDue_ != 0 && monoMs() >= problemDue_) { problemDue_ = 0; updateProblem(); }
        if (monsStale_.exchange(false)) { ratePoke_ = false; refreshRate(true); }
        else if (ratePoke_.exchange(false)) refreshRate(false);

        const int dfd = display_ ? display_->fd() : -1;
        pollfd pf[3] = { { auxfd_, POLLIN, 0 }, { inofd_, POLLIN, 0 }, { dfd, POLLIN, 0 } };
        const int timeout = problemDue_ == 0 ? -1 : std::max(0, (int)std::ceil(problemDue_ - monoMs()));
        if (poll(pf, 3, timeout) <= 0) continue;          // a negative fd is skipped
        if (pf[0].revents) drainFd(auxfd_);
        if (pf[1].revents) handleInotify();
        if (pf[2].revents && display_->dispatch()) refreshRate(true);
    }
    display_.reset();
    mons_.clear();
}

// Aux thread: the rate to pace frames at. `requery`: the monitors themselves changed.
void LinuxEngine::refreshRate(bool requery) {
    if (!display_) return;
    if (requery) {
        std::vector<Monitor> m;
        if (display_->monitors(&m)) mons_ = std::move(m);
        multiRate_ = ratesDiffer(mons_);
        if (hyprland_) {                                // shake to locate builds a size per scale
            std::vector<int> scales{ 1 };
            for (const Monitor& x : mons_) {
                const int sc = std::clamp((int)std::ceil(x.scale - 1e-6), 1, 4);
                if (std::find(scales.begin(), scales.end(), sc) == scales.end()) scales.push_back(sc);
            }
            bool changed;
            { std::lock_guard<std::mutex> lk(fxScalesMx_); changed = scales != fxScales_; if (changed) fxScales_ = scales; }
            if (changed) fxInvalidate();
        }
    }
    double x = 0, y = 0;
    const bool ptr = multiRate_ && display_->pointer(&x, &y);
    const double hz = frameHz(pickHz(mons_, ptr, x, y), kDefaultRefreshHz, kMinRefreshHz, kMaxRefreshHz);
    if (hz != frameHz_.load() && std::getenv("SMOOLY_DEBUG"))
        std::fprintf(stderr, "smooly: frames at %.3f Hz (%s, %zu monitor%s%s)\n", hz, display_->name(), mons_.size(),
                     mons_.size() == 1 ? "" : "s", ptr ? ", the one under the pointer" : "");
    frameHz_ = hz;
}

void LinuxEngine::inputLoop() {
    raiseSelf(inputTid_, inputWantsRt_, 11, "input");             // the pointer never waits on a busy CPU
    epoll_event evs[16];
    for (;;) {
        int n = epoll_wait(epfd_, evs, 16, -1);
        if (n < 0) { if (errno == EINTR) continue; return; }
        Dev* gone[16]; int ng = 0;
        bool hotplug = false;
        for (int i = 0; i < n; i++) {
            void* p = evs[i].data.ptr;
            if (p == &stopTag_) return;
            if (p == &hpTag_) { hotplug = true; continue; }
            Dev* d = static_cast<Dev*>(p);
            bool alive = !(evs[i].events & (EPOLLHUP | EPOLLERR));
            if (alive && (evs[i].events & EPOLLIN)) alive = readDevice(d);
            if (!alive && std::find(gone, gone + ng, d) == gone + ng) gone[ng++] = d;
        }
        if (ng) {
            std::vector<HpRes> res;
            for (int i = 0; i < ng; i++) res.push_back(detach(gone[i]));
            postResults(res);
        }
        if (hotplug) takeHotplug();
    }
}

// Aux thread: nodes appeared, changed permissions or went away under /dev/input.
void LinuxEngine::handleInotify() {
    alignas(inotify_event) char buf[4096];
    std::vector<HpReq> reqs;
    for (;;) {
        ssize_t len = ::read(inofd_, buf, sizeof buf);
        if (len <= 0) break;
        for (char* p = buf; p < buf + len;) {
            auto* ie = reinterpret_cast<inotify_event*>(p);
            p += sizeof(inotify_event) + ie->len;
            if (!ie->len || std::strncmp(ie->name, "event", 5)) continue;
            std::string path = std::string("/dev/input/") + ie->name;
            HpReq q;
            if (ie->mask & IN_DELETE) {
                forgetAccess(path);
                q.gone = path;              // usually EPOLLHUP got there first; then this finds nothing
            } else if (!(q.dev = discover(path))) {
                continue;                   // IN_CREATE, or IN_ATTRIB once udev has set its permissions (or an ACL)
            }
            reqs.push_back(std::move(q));
        }
    }
    if (!reqs.empty()) {
        {
            std::lock_guard<PiMutex> lk(hpMx_);
            for (auto& q : reqs) hpIn_.push_back(std::move(q));
        }
        signalFd(hpfd_);
    }
    // Recompute the access problem once the burst settles (a node that was denied, or a
    // denial that IN_ATTRIB just cleared).
    if (problemDue_ == 0) problemDue_ = monoMs() + kProblemSettleMs;
}

bool LinuxEngine::readDevice(Dev* d) {
    input_event buf[64];
    for (;;) {
        ssize_t r = ::read(d->fd, buf, sizeof buf);
        if (r < 0) {
            if (errno == EINTR) continue;
            return errno == EAGAIN;              // ENODEV: unplugged
        }
        const double readNow = monoMs();
        int n = (int)(r / (ssize_t)sizeof(input_event));
        bool anyWake = false;
        {
            // Process one read() batch atomically against frameLoop(), keeping button timers on
            // readNow (same clock as tick) while passing kernel monotonic evMs for motion velocity.
            CoreLock core(*this, inPass_);
            for (int i = 0; i < n; i++) {
                const bool done = d->rd.feed(buf[i]);
                if (d->rd.resync) {                      // events were lost: one of them may be a release
                    d->rd.resync = false;
                    unsigned long keys[KEY_CNT / (8 * sizeof(long)) + 1] = {};
                    if (ioctl(d->fd, EVIOCGKEY(sizeof keys), keys) >= 0) {
                        auto down = [&keys](int code) { return (keys[code / (8 * sizeof(long))] >> (code % (8 * sizeof(long)))) & 1UL; };
                        core->resyncButtons(d->id, down, readNow);
                    }
                }
                if (!done) continue;
                // The mouse in use decides the device profile.
                int prof = d->prof.load(std::memory_order_relaxed);
                if (prof != curDevProf_) {
                    curDevProf_ = prof;
                    core->useDevProfile(prof);           // this report already runs on the new mouse's settings
                    Cmd c; c.kind = Cmd::DevRule; c.a = prof; inPass_.cmds.push_back(std::move(c));
                }
                double ts = readNow;
                if (d->monoClock && (buf[i].time.tv_sec != 0 || buf[i].time.tv_usec != 0)) {
                    const double evMs = buf[i].time.tv_sec * 1e3 + buf[i].time.tv_usec / 1e3;
                    if (evMs <= readNow + 1.0 && readNow - evMs < 500.0) ts = evMs;
                }
                if (ts < lastReportMs_) ts = lastReportMs_;
                lastReportMs_ = ts;
                d->rd.rep.evMs = ts;
                if (core->onReport(d->rd.rep, readNow, d->id)) anyWake = true;
                d->rd.rep.clear();
            }
            // A glide or a zoom this started reads the modifiers on its first frame.
            if (anyWake && core->tickNeedsMods()) frameWantsMods_.store(true, std::memory_order_relaxed);
        }
        if (anyWake) signalFd(framefd_);
        if (r < (ssize_t)sizeof buf) return true;  // drained: epoll will say when there is more
    }
}

// ---- frame thread ---------------------------------------------------------------------
// Frames run on a timerfd armed at absolute deadlines (FrameClock, pacing.h). While a glide
// runs only the timer starts a frame: a stray framefd write or a signal (EINTR) waits
// again without moving the schedule. Before, either ran a frame with dt about 0 and pushed
// the deadline a period past the one it was waiting for, so the next frame moved two
// periods' worth at once. Parked, framefd (new work) or the timer (a hold, a click
// deadline) starts the next frame, which integrates a whole period: a glide emits on the wake.
void LinuxEngine::frameLoop() {
    raiseSelf(frameTid_, frameWantsRt_, 10, "scroll frame");      // frames on time with every core busy
    // A normal thread's timers may fire up to 50 us late so the kernel can batch wakeups.
    // Real-time threads get no slack anyway; this keeps frames tight when rtkit said no.
    prctl(PR_SET_TIMERSLACK, 1UL, 0UL, 0UL, 0UL);
    const int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    FrameClock clk;
    double hz = 0.0;
    auto waitFor = [&](bool frames) {
        for (;;) {
            pollfd pf[2] = { { framefd_, POLLIN, 0 }, { tfd, POLLIN, 0 } };
            const int r = ppoll(pf, tfd >= 0 ? 2 : 1, nullptr, nullptr);
            if (!running_) return;
            if (r < 0) continue;                                    // EINTR: wait again, the schedule stays
            if (pf[1].revents) { uint64_t n; ssize_t k = ::read(tfd, &n, sizeof n); (void)k; }
            if (pf[0].revents) {
                if (!frames) return;                                // parked: new work, run a frame now
                drainFd(framefd_);                                  // running: the coming frame picks it up
            }
            if (!frames ? pf[1].revents != 0 : clk.due(monoNs())) return;
        }
    };
    while (running_) {
        if (const double want = (double)frameHz_.load(); want != hz) { hz = want; clk.setHz(hz); }
        // Drained before the tick: a wake that lands during it stays pending for the wait.
        drainFd(framefd_);
        const int64_t now = monoNs();
        const double dt = clk.begin(now);
        // Modifiers only while a glide or a zoom needs them, and sampled before taking
        // coreMx_: one EVIOCGKEY per keyboard is never done under the lock.
        const int mods = frameWantsMods_.load(std::memory_order_relaxed) ? sampleMods() : kModsUnknown;
        double wait;
        {
            CoreLock core(*this, framePass_);
            wait = core->tick((double)now / 1e6, dt, mods);
            core->parked = wait != 0.0;
            frameWantsMods_.store(core->tickNeedsMods(), std::memory_order_relaxed);
        }
        if (tfd < 0) {                                              // no timerfd (never on a real kernel): sleep it out
            const double ms = wait == 0.0 ? 1000.0 / hz : std::isinf(wait) ? 1000.0 : wait;
            timespec ts{ (time_t)(ms / 1000), (long)(std::fmod(ms, 1000.0) * 1e6) };
            pollfd pf{ framefd_, POLLIN, 0 };
            if (ppoll(&pf, 1, &ts, nullptr) > 0) drainFd(framefd_);
            if (wait != 0.0) clk.park(); else clk.next(now);
            continue;
        }
        if (wait == 0.0) {
            // A glide starts. With monitors at different rates, the aux thread looks up the
            // one under the pointer; the new rate applies from the frame after it lands.
            if (clk.parked && multiRate_.load(std::memory_order_relaxed)) { ratePoke_ = true; signalFd(auxfd_); }
            armAt(tfd, clk.next(now));
            waitFor(true);
        } else {
            clk.park();
            armAt(tfd, std::isinf(wait) ? 0 : now + (int64_t)std::ceil(wait * 1e6));
            waitFor(false);
        }
    }
    if (tfd >= 0) ::close(tfd);
}

// ---- action thread --------------------------------------------------------------------
void LinuxEngine::enqueue(Cmd&& c) {
    {
        std::lock_guard<PiMutex> lk(qMx_);
        if (q_.size() >= 256 && c.kind == Cmd::Act) return;   // a runaway spin: drop, never block
        q_.push_back(std::move(c));
    }
    signalFd(qfd_);
}

void LinuxEngine::workerLoop() {
    for (;;) {
        Cmd c; bool have = false, stopping;
        {
            std::lock_guard<PiMutex> lk(qMx_);
            if (!q_.empty()) { c = std::move(q_.front()); q_.pop_front(); have = true; }
            stopping = !running_;
        }
        if (have) { execute(c, stopping); continue; }
        if (workerStop_) return;                 // stopping, and everything is released
        pollfd pf{ qfd_, POLLIN, 0 };
        if (poll(&pf, 1, -1) > 0) drainFd(qfd_);
    }
}

void LinuxEngine::execute(Cmd& c, bool stopping) {
    switch (c.kind) {
    case Cmd::BtnUp: actions_->button(c.a, false); return;    // releases always go out, even when stopping
    case Cmd::KeyUp: actions_->key(c.a, false); return;
    default: break;
    }
    if (stopping) return;
    switch (c.kind) {                          // app callbacks: off the real-time threads
    case Cmd::Captured: if (ev_.captured) ev_.captured(c.a); return;
    case Cmd::Notify: if (ev_.notify) ev_.notify(c.text); return;
    default: break;
    }
    switch (c.kind) {
    case Cmd::Act: actions_->perform(c.a, c.b, c.text); break;
    case Cmd::BtnDown: actions_->button(c.a, true); break;
    case Cmd::KeyDown: actions_->key(c.a, true); break;
    case Cmd::Zoom: actions_->zoom(c.a); break;
    case Cmd::Pause: {                                         // "Pause smooly": flip the master switch and save it
        PendingSave ps; bool on;
        { std::lock_guard<std::mutex> lk(g_mutex); g_cfg.enabled = !g_cfg.enabled; on = g_cfg.enabled != 0; ps = BuildSave(); }
        WriteSave(ps);
        refreshSnapshot();
        if (ev_.notify) ev_.notify(on ? L"smooly is back on" : L"smooly is paused");
        if (ev_.settingsChangedByEngine) ev_.settingsChangedByEngine();
        break;
    }
    case Cmd::DevRule: {                                       // the mouse in use asks for a profile
        bool swapped;
        { std::lock_guard<std::mutex> lk(g_mutex); g_rules.dev = c.a; swapped = SwapProfile(g_rules.wanted()); }
        refreshSnapshot();   // even unswapped: Core may have run ahead on a ready copy that the rules overrule
        if (swapped && ev_.profileChanged) ev_.profileChanged();
        break;
    }
    default: break;
    }
}

// ---- settings -------------------------------------------------------------------------
void LinuxEngine::refreshSnapshot() {
    std::vector<std::pair<Dev*, std::wstring>> names;
    {
        std::lock_guard<PiMutex> lk(devMx_);
        for (auto& d : devs_) if (d->caps.mouse) names.emplace_back(d.get(), fromUtf8(d->caps.name));
    }
    Config c; std::vector<BtnMap> m; std::vector<int> profs;
    std::vector<Core::DevProfile> dp; bool decides;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        c = g_cfg; m = g_maps;
        for (auto& n : names) profs.push_back(deviceProfileFor(g_cfg, n.second));
        decides = g_rules.pin < 0 && !g_rules.uiFront && g_rules.fg < 0;
        for (int p : profs) {
            if (!decides || std::any_of(dp.begin(), dp.end(), [p](const Core::DevProfile& e) { return e.prof == p; })) continue;
            int k = p < 0 || p >= (int)g_profiles.size() ? 0 : p;   // no device rule: the main profile
            Core::DevProfile e; e.prof = p; e.valid = true;
            if (k == g_activeProf) { e.cfg = g_cfg; e.maps = g_maps; }
            else { e.cfg = g_profiles[k].cfg; copyGlobals(e.cfg, g_cfg); e.maps = g_profiles[k].maps; }
            dp.push_back(std::move(e));
        }
    }
    {
        std::lock_guard<PiMutex> lk(devMx_);     // a device may have gone meanwhile: only touch live ones
        for (size_t i = 0; i < names.size(); i++)
            for (auto& d : devs_) if (d.get() == names[i].first) d->prof.store(profs[i]);
    }
    fxFactor_ = c.shakeZoom / 100.0;
    {   // Only what the zoom draws from: a profile or front-app switch lands here too.
        std::wstring key = c.theme + L'|' + std::to_wstring(c.cursorScale) + L'|' + std::to_wstring(c.shakeZoom) + L'|' + std::to_wstring(c.shake);
        bool changed;
        { std::lock_guard<std::mutex> lk(fxScalesMx_); changed = key != fxKey_; if (changed) fxKey_.swap(key); }
        if (changed) fxInvalidate();
    }
    // Shake to locate needs Hyprland's IPC. Elsewhere the effect thread doesn't exist, so
    // Core shouldn't spend a reversal count on every move for it (the setting defaults to
    // on, and the app hides it where it can't run).
    if (!hyprland_) { c.shake = 0; for (auto& e : dp) e.cfg.shake = 0; }
    { Pass p; CoreLock cl(*this, p); cl->swapSettings(c, m); cl->swapDevProfiles(dp, decides); }
    // c and m hold the old settings now: freed here, after the lock.
}

// The window in front changed (or the Apps list did): exclusions and the app's profile.
void LinuxEngine::applyFront(const std::string& cls, const std::string& title) {
    std::wstring wc = fromUtf8(cls), wt = fromUtf8(title);
    // smooly's own settings window keeps whatever was active (the app tracks it itself).
    if (wildMatch(L"*smooly*", wc.c_str())) return;
    int flags; bool swapped;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        int i = ruleIndexFor(g_cfg, wc, wt);
        flags = exclFlagsFor(g_cfg, i, !wc.empty() || !wt.empty());
        g_rules.recordMatch(wc, i, flags);
        g_rules.fg = profileFor(g_cfg, i);
        swapped = SwapProfile(g_rules.wanted());
    }
    if (swapped) refreshSnapshot();
    bool moved;
    {
        std::lock_guard<std::mutex> lk(appMx_);
        moved = cls != frontCls_;
        frontCls_ = cls; frontTitle_ = title;
        if (!wc.empty()) lastApp_ = wc;
    }
    {
        Pass p; CoreLock core(*this, p);
        core->setExcl(flags);
        if (moved) core->stopGlide();           // momentum never carries into another window
    }
    if (swapped && ev_.profileChanged) ev_.profileChanged();
    if (moved && !wc.empty() && ev_.frontApp) ev_.frontApp(wc);
}

// ---- Hyprland -------------------------------------------------------------------------
void LinuxEngine::hyprLoop() {
    int backoff = 1000;
    while (running_) {
        std::string r;
        if (hypr::request("j/activewindow", &r)) {
            auto c = hypr::jsonStrings(r, "class"), t = hypr::jsonStrings(r, "title");
            applyFront(c.empty() ? std::string() : c[0], t.empty() ? std::string() : t[0]);
        }
        monsStale_ = true; signalFd(auxfd_);     // Hyprland may have restarted with other monitors
        int fd = hypr::connectEvents();
        if (fd >= 0) {
            { std::lock_guard<std::mutex> lk(hyprFdMx_); hyprFd_ = fd; }
            if (!running_) ::shutdown(fd, SHUT_RDWR);
            backoff = 1000;
            std::string pending;
            char buf[4096];
            for (;;) {
                ssize_t n = ::recv(fd, buf, sizeof buf, 0);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) break;
                pending.append(buf, (size_t)n);
                size_t nl;
                while ((nl = pending.find('\n')) != std::string::npos) {
                    std::string line = pending.substr(0, nl);
                    pending.erase(0, nl + 1);
                    std::string cls, title;
                    if (hypr::parseActiveWindow(line, &cls, &title)) applyFront(cls, title);
                    else if (!line.compare(0, 14, "monitoradded>>") || !line.compare(0, 16, "monitorremoved>>")
                             || !line.compare(0, 16, "configreloaded>>")) {
                        monsStale_ = true; signalFd(auxfd_);
                        if (line[0] == 'c') fxInvalidate();  // the config may name another cursor theme
                    } else if (!line.compare(0, 12, "focusedmon>>") && multiRate_) {
                        ratePoke_ = true; signalFd(auxfd_);   // the pointer reached another monitor
                    }
                }
            }
            { std::lock_guard<std::mutex> lk(hyprFdMx_); hyprFd_ = -1; }
            ::close(fd);
        }
        if (waitStop(backoff)) break;            // Hyprland restarting: reconnect, backing off
        backoff = std::min(backoff * 2, 30000);
    }
}

// Shake to locate on Hyprland: the pointer itself grows, like macOS. Hyprland has no
// cursor scale; `setcursor <theme> <size>` is the only way to change the size, and it
// reloads the whole theme each call (5-29 ms of compositor time on Hyprland 0.56 with a
// full theme). So the zoom runs through "smooly-shake" (shakecursor.h): only the arrow,
// at every size on the way, which loads in a fraction of that, sent at most 60 times a
// second in steps of 2 px or more (ShakeSteps). The user's exact theme and size are put
// back at the end. When the theme's arrow can't be read (a hyprcursor-only theme), it
// falls back to stepping the real theme in coarse steps, at most one every 45 ms.
// Parked on a condition variable the rest of the time.
static const char* const kShakeTheme = "smooly-shake";
using shakecursor::ShakeSteps;

static void currentCursor(std::string* theme, int* size, bool* explicitTheme) {
    std::string t; int pct = 100;
    { std::lock_guard<std::mutex> lk(g_mutex); t = toUtf8(g_cfg.theme); pct = g_cfg.cursorScale; }
    if (!t.empty() && t != "System default" && t != "Windows Default") {
        std::string id = "smooly-";
        for (unsigned char c : t) id += (std::isalnum(c) || c == '-' || c == '_' || c >= 0x80) ? (char)c : '-';
        *theme = id;
        *size = std::clamp((int)std::lround(24.0 * pct / 100.0), 12, 96);
        *explicitTheme = true;
        return;
    }
    shakecursor::CursorInfo ci = shakecursor::detectDesktopCursor();
    *theme = ci.theme;
    *size = ci.size;
    *explicitTheme = ci.explicitTheme;
}

// Any thread: a shake (or Find my pointer). Lock-free while the zoom runs: the effect
// thread reads fxUntil_ every step, so only a parked thread needs waking.
void LinuxEngine::shakeNow(double holdMs) {
    if (!hyprland_) return;                     // no effect thread on this desktop
    const double until = monoMs() + holdMs;
    double cur = fxUntil_.load();
    while (cur < until && !fxUntil_.compare_exchange_weak(cur, until)) {}
    if (fxParked_.load()) { std::lock_guard<std::mutex> lk(fxMx_); fxCv_.notify_one(); }
}

// Settings, monitors or Hyprland's config changed: what the zoom draws must be worked
// out again (theme, size, smooly-shake's sizes). Done ahead, while parked, so a shake
// never waits on it.
void LinuxEngine::fxInvalidate() {
    fxGen_.fetch_add(1);
    if (fxParked_.load()) { std::lock_guard<std::mutex> lk(fxMx_); fxCv_.notify_one(); }
}

void LinuxEngine::effectLoop() {
    EasedValue zoom; zoom.reset(1.0);
    int lastPx = 0;                 // size last sent; 0 = the user's own, untouched
    // What a shake draws, worked out once per settings / monitor generation.
    struct Prep { std::string theme, anim; int base = 24; ShakeSteps::Mode mode = ShakeSteps::Builtin; std::vector<int> sizes; uint64_t gen = ~0ULL; };
    Prep prep;
    uint64_t parkedGen = ~0ULL;     // the generation the parked thread has dealt with
    ShakeSteps steps;
    auto prepare = [&](double f) {
        Prep p;
        p.gen = fxGen_.load();
        bool explicitTheme = false;
        currentCursor(&p.theme, &p.base, &explicitTheme);
        p.anim = p.theme;
        if (!explicitTheme && p.theme == "default") {
            // Nothing configured a cursor theme: keep Hyprland's native default instead of
            // pulling Adwaita from /usr/share/icons/default.
            p.mode = ShakeSteps::Builtin;
        } else if (const std::string hyprArrow = shakecursor::findHyprArrow(p.theme); !hyprArrow.empty()) {
            const bool ok = shakecursor::buildHypr(shakecursor::userIconsDir(), kShakeTheme, hyprArrow);
            p.mode = ok ? ShakeSteps::Smooth : ShakeSteps::FullTheme;     // the .hlc scales to any size
            if (ok) p.anim = kShakeTheme;
        } else if (const std::string arrow = shakecursor::findArrow(p.theme); !arrow.empty()) {
            std::vector<int> scales;
            { std::lock_guard<std::mutex> lk(fxScalesMx_); scales = fxScales_; }
            const bool ok = shakecursor::build(shakecursor::userIconsDir(), kShakeTheme, arrow, shakecursor::sizesFor(p.base, f, scales));
            p.mode = ok ? ShakeSteps::Smooth : ShakeSteps::FullTheme;
            if (ok) { p.anim = kShakeTheme; p.sizes = shakecursor::sizesFor(p.base, f, { 1 }); }   // the logical sizes setcursor asks for
        } else {
            p.mode = ShakeSteps::FullTheme;
        }
        prep = std::move(p);
    };
    auto shakeOn = [] { std::lock_guard<std::mutex> lk(g_mutex); return g_cfg.shake != 0; };
    auto send = [&](const std::string& t, int px) { hypr::request("setcursor " + t + " " + std::to_string(px)); };
    using Clock = std::chrono::steady_clock;        // CLOCK_MONOTONIC, as monoMs()

    while (running_) {
        if (lastPx == 0 && fxUntil_.load() <= 0) {
            // Nothing showing and nothing asked. Rebuild what a shake draws if it went stale
            // (ahead of the shake that needs it), then park until a shake or a change.
            // With shake off it waits for Find my pointer instead, which is rare enough to
            // prepare on the spot.
            if (parkedGen != fxGen_.load()) {
                parkedGen = fxGen_.load();
                if (shakeOn()) prepare(std::max(1.0, fxFactor_.load()));
                continue;
            }
            std::unique_lock<std::mutex> lk(fxMx_);
            fxParked_ = true;
            fxCv_.wait(lk, [&] { return !running_ || fxUntil_.load() > 0 || parkedGen != fxGen_.load(); });
            fxParked_ = false;
            continue;
        }
        const double f = std::max(1.0, fxFactor_.load());
        if (lastPx == 0) {                                   // a new shake
            // The theme and size come from a few small files (GTK, KDE, ~/.icons/default) no
            // event covers, so they are read again; the arrow lookup and the smooly-shake
            // build only run again when those, the settings or the monitors changed.
            std::string theme; int base = 0; bool explicitTheme = false;
            currentCursor(&theme, &base, &explicitTheme);
            if (prep.gen != fxGen_.load() || theme != prep.theme || base != prep.base) prepare(f);
            zoom.reset(1.0);
            steps.reset(prep.mode, prep.base, prep.sizes);
            lastPx = prep.base;
        }
        const double now = monoMs();
        const double until = fxUntil_.load();
        const bool big = until > now;
        if (big) zoom.retarget(f, now, kShakeGrowMs, kShakeGrowCurve, f - 1.0);
        else     zoom.retarget(1.0, now, kShakeShrinkMs, kShakeShrinkCurve, f - 1.0);
        const int want = (int)std::lround(prep.base * zoom.at(now));

        if (!big && (zoom.done(now) || want <= prep.base)) {  // back to the user's own as soon as it reaches base size
            double seen = until;
            if (!fxUntil_.compare_exchange_strong(seen, 0.0)) continue;   // a new shake landed meanwhile: keep going
            if (steps.last >= 0) send(prep.theme, prep.base);   // only when something was sent
            lastPx = 0;
            continue;
        }
        const bool settled = zoom.done(now);
        if (const int px = steps.step(want, now, settled)) { send(prep.anim, px); lastPx = px; }
        // The next step one period after this one started (not after the IPC returned).
        // Fully grown with the exact size showing, nothing changes until the hold ends.
        const double next = big && settled && lastPx == want ? until : now + steps.periodMs(frameHz_.load());
        const double left = next - monoMs();
        if (left > 0.0) {
            std::unique_lock<std::mutex> lk(fxMx_);
            // Only stop() ends this wait early: a shake while the zoom runs is read from
            // fxUntil_ on the next step, it doesn't need to (and must not) cut the wait short.
            fxCv_.wait_until(lk, Clock::now() + std::chrono::microseconds((long long)(left * 1000.0)), [&] { return !running_.load(); });
        }
    }
    if (lastPx != 0 && steps.last >= 0) send(prep.theme, prep.base);
}

// ---- queries --------------------------------------------------------------------------
std::vector<DeviceInfo> LinuxEngine::mice() {
    std::vector<DeviceInfo> out;
    std::lock_guard<PiMutex> lk(devMx_);
    for (auto& d : devs_) {
        if (!d->caps.mouse) continue;
        DeviceInfo di; di.name = fromUtf8(d->caps.name); di.id = di.name; di.grabbed = d->grabbed;
        out.push_back(di);
    }
    return out;
}

std::vector<std::wstring> LinuxEngine::runningApps() {
    std::vector<std::wstring> out;
    std::string r;
    if (hyprland_ && hypr::request("j/clients", &r)) {
        for (auto& c : hypr::jsonStrings(r, "class")) {
            std::wstring w = fromUtf8(c);
            if (!w.empty() && std::find(out.begin(), out.end(), w) == out.end() && !wildMatch(L"*smooly*", w.c_str())) out.push_back(w);
        }
        std::sort(out.begin(), out.end());
    }
    return out;
}

std::wstring LinuxEngine::status() {
    std::wstring grabbed, left;
    {
        std::lock_guard<PiMutex> lk(devMx_);
        for (auto& d : devs_) {
            if (!d->caps.mouse) continue;
            std::wstring& s = d->grabbed ? grabbed : left;
            if (!s.empty()) s += L", ";
            s += fromUtf8(d->caps.name);
        }
    }
    std::wstring st;
    if (!running_) st = L"Not running. ";
    st += grabbed.empty() ? L"No mouse to drive yet (plug one in and smooly picks it up)." : L"Driving: " + grabbed + L".";
    if (!left.empty()) st += L" Left alone: " + left + L".";
    {
        std::lock_guard<std::mutex> lk(accMx_);
        if (!problem_.text.empty()) st += L" " + problem_.text;
        if (!deniedKbds_.empty())
            st += L" smooly can't read your keyboard, so its own Ctrl / Alt / Shift + wheel and key + button actions "
                  L"don't fire (the app still sees your keys as usual). The input group allows that: "
                  L"sudo usermod -aG input $USER, then log out and back in.";
    }
    st += L" Desktop: " + fromUtf8(desktop_.empty() ? "unknown" : desktop_) + L".";
    std::lock_guard<std::mutex> lk(appMx_);
    if (!frontCls_.empty()) st += L" In front: " + fromUtf8(frontCls_) + L".";
    else if (!hyprland_ && !x11focus_) st += L" The app in front isn't visible to smooly on this desktop, so app rules don't apply.";
    {
        std::lock_guard<PiMutex> lk2(coreMx_);
        if (!core_.cfg().enabled) st += L" Paused.";
    }
    return st;
}

// ---- launch at login: an XDG autostart entry -------------------------------------------
static std::string autostartPath() {
    const char* x = std::getenv("XDG_CONFIG_HOME");
    const char* h = std::getenv("HOME");
    std::string base = x && *x ? x : std::string(h ? h : "") + "/.config";
    return base + "/autostart/smooly.desktop";
}
// The command that starts smooly the way the launcher does. Run from an AppDir (the
// AppImage, or smooly-bin's /opt/smooly) the binary itself skips AppRun and its hooks
// (qt.conf, the library path): use the AppImage, the /usr/bin/smooly that runs this
// AppDir's AppRun, or that AppRun.
static std::string selfExe() {
    if (const char* ai = std::getenv("APPIMAGE")) if (*ai) return ai;     // the AppImage, not its mount
    if (const char* ad = std::getenv("APPDIR"); ad && *ad == '/') {
        const std::string dir = ad, apprun = dir + "/AppRun";
        if (access(apprun.c_str(), X_OK) == 0) {
            char lb[4096] = {}; char rp[PATH_MAX] = {};
            std::string launcher;
            if (FILE* f = std::fopen("/usr/bin/smooly", "r")) { size_t n = std::fread(lb, 1, sizeof lb - 1, f); lb[n] = 0; std::fclose(f); launcher = lb; }
            const bool wraps = launcher.find(apprun) != std::string::npos
                            || (realpath("/usr/bin/smooly", rp) && std::string(rp) == apprun);
            return wraps ? "/usr/bin/smooly" : apprun;
        }
    }
    char buf[4096]; ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n > 0) {
        buf[n] = 0; std::string p = buf;
        size_t sl = p.find_last_of('/');
        if (p.substr(sl + 1) == "smooly") return p;
    }
    return "smooly";
}

bool LinuxEngine::isStartupOn() {
    FILE* f = std::fopen(autostartPath().c_str(), "r");
    if (!f) return false;
    char line[512]; bool on = true;
    while (std::fgets(line, sizeof line, f))
        if (!std::strncmp(line, "Hidden=true", 11) || !std::strncmp(line, "X-GNOME-Autostart-enabled=false", 31)) on = false;
    std::fclose(f);
    return on;
}

void LinuxEngine::setStartup(bool on) {
    std::string p = autostartPath();
    if (!on) { ::unlink(p.c_str()); return; }
    std::string dir = p.substr(0, p.find_last_of('/'));
    for (size_t i = 1; i <= dir.size(); i++) if (i == dir.size() || dir[i] == '/') ::mkdir(dir.substr(0, i).c_str(), 0755);
    std::string exe = selfExe();
    if (exe.find(' ') != std::string::npos) exe = "\"" + exe + "\"";
    const std::string text = "[Desktop Entry]\nType=Application\nName=smooly\nComment=Smooth scrolling and mouse buttons\n"
                             "Exec=" + exe + " --background\nIcon=smooly\nTerminal=false\nX-GNOME-Autostart-enabled=true\n";
    if (FILE* cur = std::fopen(p.c_str(), "r")) {         // already right: leave the file alone
        std::string have; char b[1024]; size_t n;
        while ((n = std::fread(b, 1, sizeof b, cur)) > 0) have.append(b, n);
        std::fclose(cur);
        if (have == text) return;
    }
    std::string tmp = p + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return;
    std::fputs(text.c_str(), f);
    bool ok = std::fclose(f) == 0;
    if (ok) std::rename(tmp.c_str(), p.c_str()); else ::unlink(tmp.c_str());
}

} // namespace lnx

std::unique_ptr<Engine> createEngine() { return std::make_unique<lnx::LinuxEngine>(); }

} // namespace smooly
