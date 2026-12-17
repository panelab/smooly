// rt.h: real-time scheduling for the threads the pointer and scrolling run on.
//
// On Linux smooly relays every mouse event (evdev grab -> uinput), so a thread that the
// scheduler leaves waiting is a pointer that stutters. At normal priority, with every
// core busy (a compile, a game), motion took up to 6 ms to get through and scroll frames
// went out up to 7 ms late. SCHED_RR fixes that: these threads sleep almost all the time
// and run for microseconds, so they never starve anything.
//
// Asked for directly first (root, or an rtprio limit from limits.conf / realtime-privileges),
// then from RealtimeKit over D-Bus the way PipeWire does (rtkit-daemon, on most desktops).
// The rtkit request runs busctl and waits for it, so it is made for a thread by another
// thread: the input thread reads the grabbed mice from its first moment instead of waiting
// on a subprocess with every mouse frozen.
// RLIMIT_RTTIME caps how long a real-time thread may run without sleeping; if one ever
// ran away, SIGXCPU drops our threads back to normal priority instead of freezing the desktop.
#pragma once
#include <string>
#include <sched.h>
#include <sys/types.h>

namespace smooly { namespace lnx { namespace rt {

// A policy from sched_getscheduler() that is real-time. rtkit grants SCHED_RR with
// SCHED_RESET_ON_FORK set, and the kernel reports that flag in the policy, so a plain
// `== SCHED_RR` never matches a thread rtkit raised.
inline bool isRealtimePolicy(int policy) {
    if (policy < 0) return false;
    policy &= ~SCHED_RESET_ON_FORK;
    return policy == SCHED_RR || policy == SCHED_FIFO;
}

pid_t selfTid();
// The calling thread, the direct way only (never blocks). True when it is now real-time.
bool raiseSelfDirect(int prio);
// Thread `tid` of this process through rtkit, or nice -10 when that fails. Spawns busctl
// and waits on it (up to 2 s): call it from a helper thread, never from the thread being
// raised while it has work. Returns how it went, for the log: "rtkit", "nice -10", "normal".
std::string raiseOther(pid_t tid, int prio, const char* name);
// A raised thread is exiting: SIGXCPU must no longer touch its id (the kernel reuses it).
void forget(pid_t tid);

}}} // namespace smooly::lnx::rt
