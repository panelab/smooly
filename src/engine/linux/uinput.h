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

namespace smooly { namespace lnx {

extern const char* const kPointerName;    // "smooly virtual pointer"
extern const char* const kKeyboardName;   // "smooly virtual keyboard"

class VirtualDevices {
public:
    ~VirtualDevices() { close(); }
    // false with *err set when /dev/uinput can't be opened or a device can't be created.
    bool open(std::string* err);
    void close();                           // UI_DEV_DESTROY both (the compositor releases what they held)
    bool isOpen() { std::lock_guard<std::mutex> lk(m_); return ptr_ >= 0; }
    // One write per batch: uinput injects a whole write under one lock, so a batch that
    // ends in SYN_REPORT arrives as one frame even with several writer threads.
    void pointer(const input_event* ev, int n)  { write(true, ev, n); }
    void keyboard(const input_event* ev, int n) { write(false, ev, n); }
private:
    std::mutex m_;                          // only against close(): writes are otherwise lock-free in the kernel
    int ptr_ = -1, kbd_ = -1;
    void write(bool pointer, const input_event* ev, int n);
};

// Create a uinput device from a setup callback (also used by the loopback test's fake
// mouse). Returns the fd, or -1 with errno set.
int createUinput(const char* name, void (*setup)(int fd), unsigned short bus = BUS_VIRTUAL);

}} // namespace smooly::lnx
