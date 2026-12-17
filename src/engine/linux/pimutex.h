// pimutex.h: a mutex with priority inheritance (PTHREAD_PRIO_INHERIT).
//
// The input and frame threads run real-time; most other threads (the app, the action
// thread, Hyprland's and X11's event threads, the aux thread) don't. A lock the two kinds
// share can freeze the pointer: a normal thread takes it, gets preempted by a busy CPU,
// and the real-time thread waits behind it for as long as the scheduler likes. With
// priority inheritance the holder runs at the waiter's priority until it lets go.
// Only for locks a real-time thread actually shares with a normal one: a lock between
// the two real-time threads gains nothing from it.
#pragma once
#include <pthread.h>

namespace smooly { namespace lnx {

class PiMutex {
public:
    PiMutex() {
        pthread_mutexattr_t a;
        pthread_mutexattr_init(&a);
        pthread_mutexattr_setprotocol(&a, PTHREAD_PRIO_INHERIT);
        pthread_mutex_init(&m_, &a);
        pthread_mutexattr_destroy(&a);
    }
    ~PiMutex() { pthread_mutex_destroy(&m_); }
    PiMutex(const PiMutex&) = delete;
    PiMutex& operator=(const PiMutex&) = delete;
    void lock() { pthread_mutex_lock(&m_); }
    bool try_lock() { return pthread_mutex_trylock(&m_) == 0; }
    void unlock() { pthread_mutex_unlock(&m_); }
private:
    pthread_mutex_t m_;
};

}} // namespace smooly::lnx
