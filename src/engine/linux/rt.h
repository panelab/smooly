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
// RLIMIT_RTTIME caps how long a real-time thread may run without sleeping; if one ever
// ran away, SIGXCPU drops our threads back to normal priority instead of freezing the desktop.
#pragma once
#include <string>

namespace smooly { namespace lnx { namespace rt {

// Raise the calling thread to real-time priority `prio` (1-99, kept low: 10ish).
// Returns how it went, for the log: "SCHED_RR", "rtkit", or why not.
std::string raiseSelf(int prio, const char* name);

}}} // namespace smooly::lnx::rt
