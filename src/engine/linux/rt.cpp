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
#include <sched.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace smooly { namespace lnx { namespace rt {
namespace {

const rlim_t kRtTimeUs = 200000;                 // rtkit's own ceiling (RTTimeUSecMax)
std::atomic<pid_t> g_tids[8];
std::atomic<int>   g_ntids{0};

// Async-signal-safe: plain syscalls only.
void onXcpu(int) {
    sched_param p{}; p.sched_priority = 0;
    for (int i = 0, n = g_ntids.load(); i < n && i < 8; i++)
        if (pid_t t = g_tids[i].load()) sched_setscheduler(t, SCHED_OTHER, &p);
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
    int i = g_ntids.fetch_add(1);
    if (i < 8) g_tids[i].store(tid);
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
        return sched_getscheduler(0) == SCHED_RR || sched_getscheduler(0) == SCHED_FIFO;
    }
    return false;
}

}  // namespace

std::string raiseSelf(int prio, const char* name) {
    if (const char* off = getenv("SMOOLY_NO_RT"); off && *off == '1') return "off (SMOOLY_NO_RT)";
    prepare();
    const pid_t tid = (pid_t)syscall(SYS_gettid);
    sched_param p{}; p.sched_priority = prio;
    std::string how;
    if (pthread_setschedparam(pthread_self(), SCHED_RR | SCHED_RESET_ON_FORK, &p) == 0) how = "SCHED_RR";
    else if (viaRtkit(tid, prio)) how = "rtkit";
    if (!how.empty()) { remember(tid); return how; }
    // Not real-time: at least ask for a better nice value (works with an RLIMIT_NICE).
    if (setpriority(PRIO_PROCESS, (id_t)tid, -10) == 0) return "nice -10";
    std::fprintf(stderr, "smooly: %s thread stays at normal priority (no rtprio limit and no rtkit-daemon)\n", name);
    return "normal";
}

}}} // namespace smooly::lnx::rt
