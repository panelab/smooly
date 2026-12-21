#include "devices.h"
#include "uinput.h"
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <sys/ioctl.h>

namespace smooly { namespace lnx {

namespace {
const int kLongBits = 8 * sizeof(unsigned long);
inline bool testBit(const unsigned long* b, int i) { return (b[i / kLongBits] >> (i % kLongBits)) & 1UL; }
std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
}

bool probeDevice(int fd, DevCaps* c) {
    char buf[256] = {};
    if (ioctl(fd, EVIOCGNAME(sizeof buf - 1), buf) < 0) return false;
    c->name = buf;
    std::memset(buf, 0, sizeof buf);
    if (ioctl(fd, EVIOCGPHYS(sizeof buf - 1), buf) >= 0) c->phys = buf; else c->phys.clear();
    c->ours = c->name == kPointerName || c->name == kKeyboardName;

    unsigned long ev[EV_CNT / kLongBits + 1] = {}, rel[REL_CNT / kLongBits + 1] = {},
                  key[KEY_CNT / kLongBits + 1] = {}, abs[ABS_CNT / kLongBits + 1] = {};
    ioctl(fd, EVIOCGBIT(0, sizeof ev), ev);
    if (testBit(ev, EV_REL)) ioctl(fd, EVIOCGBIT(EV_REL, sizeof rel), rel);
    if (testBit(ev, EV_KEY)) ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key);
    if (testBit(ev, EV_ABS)) ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);

    bool xy = testBit(rel, REL_X) && testBit(rel, REL_Y);
    // A touchpad / touchscreen / tablet reports absolute X/Y; a pen advertises BTN_TOOL_PEN.
    bool absolute = testBit(abs, ABS_X) || testBit(abs, ABS_Y) || testBit(abs, ABS_MT_POSITION_X);
    c->mouse = !c->ours && xy && testBit(key, BTN_LEFT) && !absolute && !testBit(key, BTN_TOOL_PEN);
    c->keyboard = !c->ours && (testBit(key, KEY_LEFTCTRL) || testBit(key, KEY_LEFTSHIFT));
    c->hiresV = testBit(rel, REL_WHEEL_HI_RES);
    c->hiresH = testBit(rel, REL_HWHEEL_HI_RES);
    return true;
}

bool wantMouse(const DevCaps& c) {
    if (!c.mouse) return false;
    if (const char* only = std::getenv("SMOOLY_DEVICES")) {
        if (*only) {
            std::string name = lower(c.name), list = only;
            size_t p = 0;
            while (p <= list.size()) {
                size_t q = list.find(',', p);
                std::string n = lower(list.substr(p, q == std::string::npos ? std::string::npos : q - p));
                if (!n.empty() && name.find(n) != std::string::npos) return true;
                if (q == std::string::npos) break;
                p = q + 1;
            }
            return false;
        }
    }
    return !c.isVirtual();
}

int keyboardMods(int fd) {
    unsigned long k[KEY_CNT / kLongBits + 1] = {};
    if (ioctl(fd, EVIOCGKEY(sizeof k), k) < 0) return 0;
    int m = 0;
    if (testBit(k, KEY_LEFTCTRL)  || testBit(k, KEY_RIGHTCTRL))  m |= 1;
    if (testBit(k, KEY_LEFTSHIFT) || testBit(k, KEY_RIGHTSHIFT)) m |= 2;
    if (testBit(k, KEY_LEFTALT)   || testBit(k, KEY_RIGHTALT))   m |= 4;
    if (testBit(k, KEY_LEFTMETA)  || testBit(k, KEY_RIGHTMETA))  m |= 8;
    return m;
}

bool ReportReader::feed(const input_event& e) {
    if (e.type == EV_SYN) {
        if (e.code == SYN_DROPPED) { dropping = true; rep.clear(); return false; }
        if (e.code != SYN_REPORT) return false;
        if (dropping) { dropping = false; resync = true; rep.clear(); return false; }
        return !rep.empty();
    }
    if (dropping) return false;
    switch (e.type) {
    case EV_REL:
        switch (e.code) {
        case REL_X: rep.dx += e.value; return false;
        case REL_Y: rep.dy += e.value; return false;
        // A device with both reports every detent twice: use the hi-res one.
        case REL_WHEEL:         if (!hiresV) rep.wheel += e.value * 120; return false;
        case REL_WHEEL_HI_RES:  if (hiresV)  rep.wheel += e.value;       return false;
        case REL_HWHEEL:        if (!hiresH) rep.hwheel += e.value * 120; return false;
        case REL_HWHEEL_HI_RES: if (hiresH)  rep.hwheel += e.value;       return false;
        }
        break;
    case EV_KEY:
        if (e.code >= BTN_MISC && e.code < KEY_OK) {
            if (rep.nbtn < 16) rep.btn[rep.nbtn++] = { e.code, e.value };
        } else if (rep.nkey < 16) rep.key[rep.nkey++] = { e.code, e.value };
        return false;
    case EV_MSC: return false;   // MSC_SCAN and friends: dropping them keeps the virtual reports clean
    }
    if (rep.nother < 16) rep.other[rep.nother++] = e;
    return false;
}

}} // namespace smooly::lnx
