#include "uinput.h"
#include <linux/uinput.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace smooly { namespace lnx {

const char* const kPointerName  = "smooly virtual pointer";
const char* const kKeyboardName = "smooly virtual keyboard";

int createUinput(const char* name, void (*setup)(int fd), unsigned short bus) {
    int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    setup(fd);
    uinput_setup us;
    std::memset(&us, 0, sizeof us);
    us.id.bustype = bus;
    us.id.vendor = 0x1209; us.id.product = 0x5300; us.id.version = 1;
    std::strncpy(us.name, name, UINPUT_MAX_NAME_SIZE - 1);
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        int e = errno; ::close(fd); errno = e; return -1;
    }
    return fd;
}

static void setupPointer(int fd) {
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    // Every mouse button the kernel names (BTN_MOUSE + 0..15): codes the device lacks are
    // dropped silently, so buttons 9-16 of a many-button mouse never reached apps. Not past
    // 0x11f: BTN_JOYSTICK and up make udev take the device for a joystick.
    for (int b = BTN_MOUSE; b <= BTN_MOUSE + 15; b++) ioctl(fd, UI_SET_KEYBIT, b);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    static const int rels[] = { REL_X, REL_Y, REL_WHEEL, REL_HWHEEL, REL_WHEEL_HI_RES, REL_HWHEEL_HI_RES };
    for (int r : rels) ioctl(fd, UI_SET_RELBIT, r);
    ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_POINTER);
}
static void setupKeyboard(int fd) {
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    for (int k = 1; k < 256; k++) ioctl(fd, UI_SET_KEYBIT, k);            // every ordinary key + media keys
    for (int k = KEY_OK; k < KEY_MAX; k++) ioctl(fd, UI_SET_KEYBIT, k);   // the extended ones a mouse may carry
}

bool VirtualDevices::open(std::string* err) {
    std::lock_guard<PiMutex> lp(pm_);
    std::lock_guard<PiMutex> lk(km_);
    if (ptr_ >= 0) return true;
    ptr_ = createUinput(kPointerName, setupPointer);
    if (ptr_ < 0) { if (err) *err = std::strerror(errno); return false; }
    kbd_ = createUinput(kKeyboardName, setupKeyboard);
    if (kbd_ < 0) {
        if (err) *err = std::strerror(errno);
        ioctl(ptr_, UI_DEV_DESTROY); ::close(ptr_); ptr_ = -1;
        return false;
    }
    return true;
}

void VirtualDevices::close() {
    std::lock_guard<PiMutex> lp(pm_);
    std::lock_guard<PiMutex> lk(km_);
    for (int* fd : { &ptr_, &kbd_ })
        if (*fd >= 0) { ioctl(*fd, UI_DEV_DESTROY); ::close(*fd); *fd = -1; }
}

void VirtualDevices::write(PiMutex& m, const int& fdRef, const input_event* ev, int n) {
    std::lock_guard<PiMutex> lk(m);
    const int fd = fdRef;
    if (fd < 0 || n <= 0) return;           // closed (stop) or nothing to send
    const char* p = reinterpret_cast<const char*>(ev);
    size_t left = sizeof(input_event) * (size_t)n;
    while (left) {
        ssize_t w = ::write(fd, p, left);
        if (w < 0) { if (errno == EINTR) continue; return; }
        p += w; left -= (size_t)w;
    }
}

}} // namespace smooly::lnx
