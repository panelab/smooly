#include "rt.h"

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <mutex>
#include <pthread.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace smooly { namespace lnx { namespace rt {
namespace {

const rlim_t kRtTimeUs = 200000;                 // rtkit's own ceiling (RTTimeUSecMax)
// The real-time threads SIGXCPU demotes. A slot is 0 when free: threads come and go
// with every stop / start, so slots are released by forget() and reused.
const int kSlots = 16;
std::atomic<pid_t> g_tids[kSlots];

// Async-signal-safe: plain syscalls and lock-free atomics only.
void onXcpu(int) {
    sched_param p{}; p.sched_priority = 0;
    for (auto& slot : g_tids)
        if (pid_t t = slot.load()) sched_setscheduler(t, SCHED_OTHER, &p);
}

void prepare() {
    static std::once_flag once;
    std::call_once(once, [] {
        rlimit rl{};
        if (getrlimit(RLIMIT_RTTIME, &rl) == 0 && (rl.rlim_max == RLIM_INFINITY || rl.rlim_max > kRtTimeUs)) {
            rl.rlim_cur = kRtTimeUs * 9 / 10; rl.rlim_max = kRtTimeUs;
            setrlimit(RLIMIT_RTTIME, &rl);
        } else if (rl.rlim_cur > rl.rlim_max * 9 / 10) {
            rl.rlim_cur = rl.rlim_max * 9 / 10;
            setrlimit(RLIMIT_RTTIME, &rl);
        }
        struct sigaction sa{};
        sa.sa_handler = onXcpu;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGXCPU, &sa, nullptr);
    });
}

void remember(pid_t tid) {
    for (auto& slot : g_tids) if (slot.load() == tid) return;
    for (auto& slot : g_tids) {
        pid_t free = 0;
        if (slot.compare_exchange_strong(free, tid)) return;
    }
}

// busctl (systemd) asks rtkit-daemon; WithPID because the caller on the bus is busctl.
bool viaRtkit(pid_t tid, int prio) {
    const std::string pid = std::to_string(getpid()), t = std::to_string(tid), pr = std::to_string(prio);
    for (const char* bin : { "/usr/bin/busctl", "/bin/busctl" }) {
        if (access(bin, X_OK) != 0) continue;
        const char* argv[] = { bin, "--system", "--quiet", "--timeout=2", "call", "org.freedesktop.RealtimeKit1",
                               "/org/freedesktop/RealtimeKit1", "org.freedesktop.RealtimeKit1",
                               "MakeThreadRealtimeWithPID", "ttu", pid.c_str(), t.c_str(), pr.c_str(), nullptr };
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
        pid_t child = 0;
        int rc = posix_spawn(&child, bin, &fa, nullptr, const_cast<char* const*>(argv), environ);
        posix_spawn_file_actions_destroy(&fa);
        if (rc != 0) return false;
        int st = 0;
        while (waitpid(child, &st, 0) < 0 && errno == EINTR) {}
        if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) return false;
        // Check the thread itself, not the caller: rtkit raised `tid`.
        return isRealtimePolicy(sched_getscheduler(tid));
    }
    return false;
}

}  // namespace

pid_t selfTid() { return (pid_t)syscall(SYS_gettid); }

bool raiseSelfDirect(int prio) {
    if (const char* off = getenv("SMOOLY_NO_RT"); off && *off == '1') return false;
    prepare();
    sched_param p{}; p.sched_priority = prio;
    if (pthread_setschedparam(pthread_self(), SCHED_RR | SCHED_RESET_ON_FORK, &p) != 0) return false;
    remember(selfTid());
    return true;
}

std::string raiseOther(pid_t tid, int prio, const char* name) {
    if (const char* off = getenv("SMOOLY_NO_RT"); off && *off == '1') return "off (SMOOLY_NO_RT)";
    prepare();
    if (isRealtimePolicy(sched_getscheduler(tid))) { remember(tid); return "SCHED_RR"; }
    if (viaRtkit(tid, prio)) { remember(tid); return "rtkit"; }
    // Not real-time: at least ask for a better nice value (works with an RLIMIT_NICE).
    if (setpriority(PRIO_PROCESS, (id_t)tid, -10) == 0) return "nice -10";
    std::fprintf(stderr, "smooly: %s thread stays at normal priority (no rtprio limit and no rtkit-daemon)\n", name);
    return "normal";
}

void forget(pid_t tid) {
    if (tid <= 0) return;
    for (auto& slot : g_tids) {
        pid_t t = tid;
        slot.compare_exchange_strong(t, 0);
    }
}

}}} // namespace smooly::lnx::rt
