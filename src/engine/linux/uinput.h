// uinput.h: the two virtual devices everything is emitted through.
//
// Two of them, because libinput classifies a device by what it advertises: a pointer
// that also claimed every KEY_* would be treated as a keyboard-with-mouse.
// Wheel output is high resolution (REL_WHEEL_HI_RES, 120 units per detent, the same
// unit Windows uses), with a legacy REL_WHEEL alongside every whole detent.
#pragma once
#include <linux/input.h>
#include <mutex>
#include <string>
#include "pimutex.h"

namespace smooly { namespace lnx {

extern const char* const kPointerName;    // "smooly virtual pointer"
extern const char* const kKeyboardName;   // "smooly virtual keyboard"

class VirtualDevices {
public:
    ~VirtualDevices() { close(); }
    // false with *err set when /dev/uinput can't be opened or a device can't be created.
    bool open(std::string* err);
    void close();                           // UI_DEV_DESTROY both (the compositor releases what they held)
    bool isOpen() { std::lock_guard<PiMutex> lk(pm_); return ptr_ >= 0; }
    // One write per batch: uinput injects a whole write under one lock, so a batch that
    // ends in SYN_REPORT arrives as one frame even with several writer threads.
    void pointer(const input_event* ev, int n)  { write(pm_, ptr_, ev, n); }
    void keyboard(const input_event* ev, int n) { write(km_, kbd_, ev, n); }
private:
    // Each lock only keeps a write off a device close() is destroying. One per device, so a
    // macro typing on the keyboard never holds up the pointer. Priority inheritance: the
    // real-time input and frame threads share them with the normal action and macro threads.
    PiMutex pm_, km_;
    int ptr_ = -1, kbd_ = -1;
    static void write(PiMutex& m, const int& fd, const input_event* ev, int n);
};

// Create a uinput device from a setup callback (also used by the loopback test's fake
// mouse). Returns the fd, or -1 with errno set.
int createUinput(const char* name, void (*setup)(int fd), unsigned short bus = BUS_VIRTUAL);

}} // namespace smooly::lnx
