// engine_mac.mm: smooly's macOS input engine.
//
//   input      CGEventTaps on one thread with its own CFRunLoop. The main tap sees the
//              wheel, button presses and modifier changes. Pointer motion reaches us only
//              while something needs it, so idle motion never wakes us: the move tap (which
//              can change or swallow a move) while a held Click + Drag button needs it, the
//              listen-only watch tap (which delays nothing) while moving should stop a glide.
//   scrolling  real wheel notches are swallowed and replayed as pixel-based continuous scroll
//              events, one per refresh of the display, by a frame loop that exists only
//              while something moves (idle = no timer, no wakeups).
//              Trackpads and Magic Mice (continuous / phased events) pass through untouched.
//   gestures   pinch and rotate are trackpad gesture events made in the same frame loop.
//   actions    keyboard / media / mouse events are posted from a serial dispatch queue, never
//              from the tap callback, so a slow post can't time the tap out.
//   rules      the app in front comes from NSWorkspace notifications (no polling); the app a
//              wheel or button event goes to is the owner of the window under the pointer,
//              asked of the window server when the pointer or the app in front has changed,
//              and only while the Apps list has a rule. Each app's flags are kept by the main
//              thread from launch and quit notifications; the tap thread never asks
//              LaunchServices anything.
//
// Every synthetic event carries kTag in kCGEventSourceUserData and the taps pass those on.
// Sign conventions are macOS's: axis 1 positive = scroll up, axis 2 positive = scroll left.
// Deltas reaching a session tap already include the system's natural-scrolling flip, so
// keeping their sign keeps the user's preference; Reverse flips on top of that.
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <CoreVideo/CVDisplayLink.h>
#include <mach/mach_time.h>
#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/hid/IOHIDManager.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <IOKit/hidsystem/ev_keymap.h>
#include <dispatch/dispatch.h>
#include <crt_externs.h>
#include <dlfcn.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <pthread.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "engine.h"
#include "store.h"
#include "physics.h"
#include "shapes.h"
#include "mac_keys.h"
#include "mac_logic.h"
#include "draglock.h"
#include "lookupcache.h"

// A display link's target (macOS 14+): passes each vsync's time and period on. See "frames".
@interface SmoolyVsyncTarget : NSObject {
@public
    void (^onTick)(double g, double period);
}
- (void)tick:(CADisplayLink*)l API_AVAILABLE(macos(14.0));
@end
@implementation SmoolyVsyncTarget
- (void)tick:(CADisplayLink*)l {
    @autoreleasepool {   // the vsync thread's CFRunLoop drains none by itself
        onTick(l.timestamp * 1000.0, (l.targetTimestamp - l.timestamp) * 1000.0);
    }
}
@end

namespace smooly {
namespace {

using namespace smooly::mac;

static const int64_t kTag = 0x534D4F4F4C59LL;   // "SMOOLY": our own synthetic events
static const double  kGestRearmMs = 140.0;      // a pause this long between moves arms the next flick
enum : int { kActRawBack = 110, kActRawFwd = 111, kActNextTab = 102, kActPrevTab = 103 };   // internal codes

static double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}
// Uptime in ms on the clock display links and dispatch timers run on (mach_absolute_time).
static double machMs(uint64_t t) {
    static const mach_timebase_info_data_t tb = [] { mach_timebase_info_data_t b; mach_timebase_info(&b); return b; }();
    return (double)t * tb.numer / tb.denom / 1e6;
}
static double machMs() { return machMs(mach_absolute_time()); }
static inline int sgn(double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

// ---- strings ---------------------------------------------------------------------
// wchar_t is UTF-32 on macOS.
static std::string toUtf8(const std::wstring& w) {
    std::string s;
    for (wchar_t wc : w) {
        uint32_t c = (uint32_t)wc;
        if (c < 0x80) s += (char)c;
        else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
        else { s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 0x3F)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
    }
    return s;
}
static std::wstring toW(NSString* s) {
    std::wstring w;
    if (!s) return w;
    NSData* d = [s dataUsingEncoding:NSUTF32LittleEndianStringEncoding];
    const uint32_t* p = (const uint32_t*)d.bytes;
    for (NSUInteger i = 0; i < d.length / 4; i++) w += (wchar_t)p[i];
    return w;
}

// ---- settings helpers (caller holds g_mutex) ---------------------------------------
// The system's double-click interval, read on the main thread (start, settings, a change of
// app in front), not by a release on the tap thread while it holds g_mutex.
static std::atomic<int> s_sysDblMs{500};
static void refreshSysDblClick() {   // main thread
    const int ms = (int)([NSEvent doubleClickInterval] * 1000.0);
    s_sysDblMs.store(ms < 100 ? 100 : ms > 2000 ? 2000 : ms);
}
static int dblMsIdx(int i) {   // kDblClickNames index; 3 = the system's double-click interval
    if (i == 3) return s_sysDblMs.load();
    return kDblClickMs[clampIdx(i, 3, 1)];
}
static int    dblMsOf(const Config& c)  { return dblMsIdx(clampIdx(c.dblSpeed, 4, 1)); }
static int    holdMsOf(const Config& c) { return kHoldDelayMs[clampIdx(c.holdDelay, 4, 1)]; }
static int    dragPxOf(const Config& c) { return kDragZonePx[clampIdx(c.dragZone, 4, 1)]; }
static int    gestPxOf(const Config& c) { int g = kGestureMinPx + (dragPxOf(c) - 6) * 2; return g < 12 ? 12 : g; }
static double stepPxOf(const Config& c) { int v = c.speedPx; return v < 30 ? 30.0 : v > 600 ? 600.0 : (double)v; }
static double hMulOf(const Config& c)   { return kHSpeedMul[clampIdx(c.hspeed, 4, 1)]; }
static double deskMulOf(const Config& c){ return kDeskDistMul[clampIdx(c.deskDist, 3, 1)]; }
static int holdMsFor(const BtnMap* m) {
    return (m && m->holdDly) ? kHoldDelayMs[clampIdx(m->holdDly - 1, 4, 1)] : holdMsOf(g_cfg);
}
static int dblMsFor(const BtnMap* m) {
    return (m && m->dblSpd) ? dblMsIdx(clampIdx(m->dblSpd - 1, 4, 1)) : dblMsOf(g_cfg);
}
static const BtnMap* mapAt(int i) { return (i >= 0 && i < (int)g_maps.size()) ? &g_maps[i] : nullptr; }
// The map a press belongs to, or -1 (also while Buttons is switched off: stock buttons).
static int pickBtn(int btn, int mods, int with) { return g_cfg.buttonsOn ? pickMap(g_maps, btn, mods, with) : -1; }

// The action that gives a remapped button its native click back.
static int nativeClick(int b) {
    switch (b) { case 1: return ACT_NATIVE_LEFT; case 2: return ACT_NATIVE_RIGHT; case 3: return 1;
                 case 4: return kActRawBack; case 5: return kActRawFwd; }
    return 6;
}
static bool isMouseBtnAction(int a) { return a == 1 || a == kActRawBack || a == kActRawFwd; }
// Apple's own browsers and file windows ignore the mouse's back / forward buttons and go back
// with Cmd+[ / Cmd+]: there the buttons' native click is sent as those keys.
static bool navByKeys(const std::wstring& app) {
    return app == L"com.apple.Safari" || app == L"com.apple.SafariTechnologyPreview" || app == L"com.apple.finder"
        || app == L"com.apple.AppStore" || app == L"com.apple.systempreferences";
}

static int modsOf(CGEventFlags f) {
    int m = 0;
    if (f & kCGEventFlagMaskControl)   m |= 1;
    if (f & kCGEventFlagMaskShift)     m |= 2;
    if (f & kCGEventFlagMaskAlternate) m |= 4;
    if (f & kCGEventFlagMaskCommand)   m |= 8;
    return m;
}

// ---- posting -----------------------------------------------------------------------
static std::atomic<uint64_t> s_heldFlags{0};   // modifiers we hold down ourselves ("Hold Ctrl", app switcher)

static CGEventSourceRef evSource() {
    static CGEventSourceRef s = [] {
        CGEventSourceRef r = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
        if (r) CGEventSourceSetUserData(r, kTag);
        return r;
    }();
    return s;
}
static void post(CGEventRef e) {
    if (!e) return;
    CGEventSetIntegerValueField(e, kCGEventSourceUserData, kTag);
    CGEventPost(kCGHIDEventTap, e);
    CFRelease(e);
}
static CGPoint cursorPos() {
    CGEventRef e = CGEventCreate(NULL);
    CGPoint p = e ? CGEventGetLocation(e) : CGPointZero;
    if (e) CFRelease(e);
    return p;
}
static void postKey(int key, bool down, CGEventFlags fl) {
    CGEventRef e = CGEventCreateKeyboardEvent(evSource(), (CGKeyCode)key, down);
    if (!e) return;
    fl |= (CGEventFlags)s_heldFlags.load();
    if (isModifierKey(key)) CGEventSetType(e, kCGEventFlagsChanged);   // what a real modifier sends
    else {
        if (isArrowKey(key)) fl |= kCGEventFlagMaskNumericPad;
        if (hasFnFlag(key))  fl |= kCGEventFlagMaskSecondaryFn;
    }
    CGEventSetFlags(e, fl);
    post(e);
}
// A key with modifiers (1 Control 2 Shift 4 Option 8 Command). The flags are set on every
// event explicitly, so a modifier the user is physically holding can't leak into it.
static void chord(int mods, int key) {
    static const struct { int bit; int key; CGEventFlags f; } kM[4] = {
        { 1, mk::Control, kCGEventFlagMaskControl }, { 2, mk::Shift, kCGEventFlagMaskShift },
        { 4, mk::Option, kCGEventFlagMaskAlternate }, { 8, mk::Command, kCGEventFlagMaskCommand } };
    CGEventFlags fl = 0;
    for (auto& m : kM) if (mods & m.bit) { fl |= m.f; postKey(m.key, true, fl); }
    postKey(key, true, fl); postKey(key, false, fl);
    for (int i = 3; i >= 0; i--) if (mods & kM[i].bit) { fl &= ~kM[i].f; postKey(kM[i].key, false, fl); }
}
// Volume, media, brightness: NX_KEYTYPE_* as system-defined events (subtype 8), the way the
// keyboard's own media keys arrive. Uses real monotonic uptime timestamps, explicit flags
// (so physically held modifiers like Command don't leak into it), and a brief Down->Up gap
// so WindowServer / BezelServices never drops KeyUp and latches infinite auto-repeat.
static void mediaKey(int nxKey) {
    for (int down = 1; down >= 0; down--) {
        @autoreleasepool {
            const NSTimeInterval ts = [[NSProcessInfo processInfo] systemUptime];
            const NSEventModifierFlags fl = (NSEventModifierFlags)(down ? 0xa00 : 0xb00);
            NSEvent* e = [NSEvent otherEventWithType:NSEventTypeSystemDefined
                                            location:NSZeroPoint
                                       modifierFlags:fl
                                           timestamp:ts
                                        windowNumber:0
                                             context:nil
                                             subtype:8
                                               data1:(NSInteger)((nxKey << 16) | ((down ? 0xa : 0xb) << 8))
                                               data2:-1];
            CGEventRef cg = e ? [e CGEvent] : NULL;   // owned by the NSEvent
            if (cg) {
                CGEventSetFlags(cg, (CGEventFlags)fl);
                CGEventSetIntegerValueField(cg, kCGEventSourceUserData, kTag);
                CGEventPost(kCGHIDEventTap, cg);
            }
        }
        if (down) std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
}
// A tap of a translated key (kVK or kMedia | NX_KEYTYPE_*).
static void tapMac(int mods, int code) {
    if (code < 0) return;
    if (isMedia(code)) mediaKey(code & 0xFF);
    else chord(mods, code);
}
// Mouse buttons: 0 left, 1 right, 2 middle, 3 back, 4 forward.
static void mouseBtn(int b, bool down, int clicks = 1) {
    CGEventType t = b == 0 ? (down ? kCGEventLeftMouseDown : kCGEventLeftMouseUp)
                  : b == 1 ? (down ? kCGEventRightMouseDown : kCGEventRightMouseUp)
                           : (down ? kCGEventOtherMouseDown : kCGEventOtherMouseUp);
    CGEventRef e = CGEventCreateMouseEvent(evSource(), t, cursorPos(), (CGMouseButton)b);
    if (!e) return;
    CGEventSetIntegerValueField(e, kCGMouseEventButtonNumber, b);
    CGEventSetIntegerValueField(e, kCGMouseEventClickState, clicks);
    post(e);
}
static void mouseClick(int b, int clicks = 1) { mouseBtn(b, true, clicks); mouseBtn(b, false, clicks); }
static void typeText(const std::wstring& s) {
    std::vector<UniChar> u;
    for (wchar_t wc : s) {
        uint32_t c = (uint32_t)wc;
        if (c >= 0x10000) { c -= 0x10000; u.push_back((UniChar)(0xD800 + (c >> 10))); u.push_back((UniChar)(0xDC00 + (c & 0x3FF))); }
        else u.push_back((UniChar)c);
    }
    for (size_t i = 0; i < u.size();) {   // 20 UTF-16 units per event is the documented limit
        size_t n = u.size() - i; if (n > 20) n = 20;
        if (n == 20 && u[i + 19] >= 0xD800 && u[i + 19] <= 0xDBFF) n = 19;   // don't split a surrogate pair
        for (int down = 1; down >= 0; down--) {
            CGEventRef e = CGEventCreateKeyboardEvent(evSource(), 0, down);
            if (!e) return;
            CGEventKeyboardSetUnicodeString(e, (UniCharCount)n, u.data() + i);
            CGEventSetFlags(e, 0);
            post(e);
        }
        i += n;
    }
}
// Pixel events are continuous and carry no phase (GlideOut in mac_logic.h says why).
static void postScroll(CGScrollEventUnit unit, int dy, int dx, CGEventFlags fl) {
    CGEventRef e = CGEventCreateScrollWheelEvent2(evSource(), unit, 2, dy, dx, 0);
    if (!e) return;
    if (unit == kCGScrollEventUnitPixel) CGEventSetIntegerValueField(e, kCGScrollWheelEventIsContinuous, 1);
    CGEventSetFlags(e, fl);
    post(e);
}

// ---- trackpad gestures ---------------------------------------------------------------
// A pinch or a rotation is a gesture event (type 29) whose subtype says which; AppKit hands
// it to the view as magnifyWithEvent: / rotateWithEvent:, the same as from a trackpad.
// These fields have no public names. Checked against a trackpad's own events on macOS 27.
enum : int { kGestMagnify = 8, kGestRotate = 5, kGestSmartZoom = 22 };   // the subtype: an IOHIDEventType
static const CGEventType  kEvGesture       = (CGEventType)29;
static const CGEventField kGestFieldType   = (CGEventField)110;
static const CGEventField kGestFieldValue  = (CGEventField)113;   // magnification, or degrees (counterclockwise)
static const CGEventField kGestFieldPhase  = (CGEventField)132;
static const CGEventField kEvFieldWindow   = (CGEventField)51;    // the window the event is for
// The window server sends a trackpad's gesture to the window under the pointer, but a posted
// one to the app in front, whatever the pointer is over. So the gesture is posted straight
// to the process that owns the window under the pointer, with the window and the place in
// it filled in as the window server would have (AppKit drops a gesture it cannot place in
// a window). The place has no public setter; without it the gesture goes to the app in front.
struct GestTarget { pid_t pid = 0; long win = 0; double x = 0, y = 0; };   // x, y: the window's top left
static GestTarget windowUnderPointer(CGPoint p) {
    GestTarget t;
    @autoreleasepool {
        const double h = CGDisplayBounds(CGMainDisplayID()).size.height;
        const long win = (long)[NSWindow windowNumberAtPoint:NSMakePoint(p.x, cgToAppKitY(p.y, h)) belowWindowWithWindowNumber:0];
        if (win <= 0) return t;
        if (CFArrayRef a = CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow, (CGWindowID)win)) {
            if (CFArrayGetCount(a) > 0) {
                CFDictionaryRef d = (CFDictionaryRef)CFArrayGetValueAtIndex(a, 0);
                CFNumberRef n = (CFNumberRef)CFDictionaryGetValue(d, kCGWindowOwnerPID);
                CFDictionaryRef b = (CFDictionaryRef)CFDictionaryGetValue(d, kCGWindowBounds);
                CGRect r = CGRectZero; int pid = 0;
                if (n && b && CFNumberGetValue(n, kCFNumberIntType, &pid) && CGRectMakeWithDictionaryRepresentation(b, &r)) {
                    t.pid = pid; t.win = win; t.x = r.origin.x; t.y = r.origin.y;
                }
            }
            CFRelease(a);
        }
    }
    return t;
}
// `p`: where the pointer is (cursorPos), read once per frame by the caller.
static void postGesture(int type, double value, int phase, const GestTarget& t, CGPoint p) {
    using SetWinLoc = void (*)(CGEventRef, CGPoint);
    static const SetWinLoc setWinLoc = reinterpret_cast<SetWinLoc>(dlsym(RTLD_DEFAULT, "CGEventSetWindowLocation"));
    CGEventRef e = CGEventCreate(evSource());
    if (!e) return;
    CGEventSetType(e, kEvGesture);
    CGEventSetIntegerValueField(e, kGestFieldType, type);
    CGEventSetIntegerValueField(e, kGestFieldPhase, phase);
    CGEventSetDoubleValueField(e, kGestFieldValue, value);
    CGEventSetIntegerValueField(e, kCGEventSourceUserData, kTag);
    CGEventSetLocation(e, p);
    if (t.pid > 0 && t.pid != getpid() && setWinLoc) {
        CGEventSetIntegerValueField(e, kEvFieldWindow, t.win);
        setWinLoc(e, CGPointMake(p.x - t.x, p.y - t.y));
        CGEventPostToPid(t.pid, e);
    } else CGEventPost(kCGHIDEventTap, e);
    CFRelease(e);
}

// ---- Dock swipes ----------------------------------------------------------------------
// What a three or four finger swipe sends the Dock (SwipeTrack in mac_logic.h says what the
// numbers mean). Up to macOS 26 the Dock reads it from fields of two events, a gesture
// (type 29) and a dock control event (type 30). macOS 27 ignores those fields: it reads an
// IOHIDEvent of type DockSwipe attached to the type 30 event, with a Velocity event as its
// child on the last one. None of it is public, so the functions are looked up at run time,
// and without them the drags press the keyboard shortcuts as before.
static const CGEventType kEvDock = (CGEventType)30;
enum : int { kHidVelocity = 9, kHidDockSwipe = 23, kFlavorDockPrimary = 3 };
static const int    kHidPhaseShift = 24;      // an IOHIDEvent's phase lives in its options, this far up
static const double kDockMagic = 33231.0;     // field 41 of a trackpad's dock swipe events, meaning unknown
static uint32_t hidField(int type, int i) { return ((uint32_t)type << 16) | (uint32_t)i; }
enum : int { kDsMotion = 1, kDsProgress = 2, kDsFlavor = 5, kVelX = 0, kVelY = 1 };   // hidField indexes
struct HidApi {
    using Create   = CFTypeRef (*)(CFAllocatorRef, uint32_t type, uint64_t time, uint32_t options);
    using SetInt   = void (*)(CFTypeRef, uint32_t field, CFIndex);
    using SetFloat = void (*)(CFTypeRef, uint32_t field, double);
    using Append   = void (*)(CFTypeRef parent, CFTypeRef child, uint32_t options);
    using Attach   = void (*)(CGEventRef, CFTypeRef);   // takes a copy: the caller still releases its own
    Create create = nullptr; SetInt setInt = nullptr; SetFloat setFloat = nullptr; Append append = nullptr; Attach attach = nullptr;
    bool ok() const { return create && setInt && setFloat && append && attach; }
};
static bool atLeastMac27() {
    static const bool v = [[NSProcessInfo processInfo] isOperatingSystemAtLeastVersion:(NSOperatingSystemVersion){ 27, 0, 0 }];
    return v;
}
static void* findSym(const char* lib, const char* name) {
    if (void* f = dlsym(RTLD_DEFAULT, name)) return f;
    void* h = dlopen(lib, RTLD_LAZY);   // kept open for good: these live as long as the app
    return h ? dlsym(h, name) : nullptr;
}
static const char* const kSkyLight = "/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight";
static const HidApi& hidApi() {
    static const HidApi a = [] {
        const char* io = "/System/Library/Frameworks/IOKit.framework/IOKit";
        HidApi h;
        h.create   = reinterpret_cast<HidApi::Create>(findSym(io, "IOHIDEventCreate"));
        h.setInt   = reinterpret_cast<HidApi::SetInt>(findSym(io, "IOHIDEventSetIntegerValue"));
        h.setFloat = reinterpret_cast<HidApi::SetFloat>(findSym(io, "IOHIDEventSetFloatValue"));
        h.append   = reinterpret_cast<HidApi::Append>(findSym(io, "IOHIDEventAppendEvent"));
        h.attach   = reinterpret_cast<HidApi::Attach>(findSym(kSkyLight, "SLEventSetIOHIDEvent"));
        return h;
    }();
    return a;
}
static bool dockSwipeReady() { return !atLeastMac27() || hidApi().ok(); }
static void dockNotify(CFStringRef note, const char* appArg);

// One dock swipe event. `vel` only goes out with Ended / Cancelled.
static void postDockSwipe(int motion, double prog, int phase, double vel) {
    const bool last = phase == kPhaseEnded || phase == kPhaseCancelled;
    if (atLeastMac27()) {
        const HidApi& h = hidApi();
        if (!h.ok()) return;
        const uint64_t now = mach_absolute_time();   // a zero time stamp makes the Dock lag behind
        CFTypeRef sw = h.create(kCFAllocatorDefault, kHidDockSwipe, now, (uint32_t)phase << kHidPhaseShift);
        if (!sw) return;
        h.setInt(sw, hidField(kHidDockSwipe, kDsMotion), motion);
        h.setInt(sw, hidField(kHidDockSwipe, kDsFlavor), kFlavorDockPrimary);
        h.setFloat(sw, hidField(kHidDockSwipe, kDsProgress), prog);
        if (last) {
            if (CFTypeRef v = h.create(kCFAllocatorDefault, kHidVelocity, now, 0)) {
                h.setFloat(v, hidField(kHidVelocity, kVelX), vel);
                h.setFloat(v, hidField(kHidVelocity, kVelY), vel);
                h.append(sw, v, 0);
                CFRelease(v);
            }
        }
        if (CGEventRef e = CGEventCreate(nullptr)) { CGEventSetType(e, kEvDock); h.attach(e, sw); post(e); }
        CFRelease(sw);
        return;
    }
    // Up to macOS 26: the same in event fields. 135 holds the progress again as the bits of a
    // 32-bit float; 119 and 139 the motion as the bits of one (read back as a tiny float).
    auto bitsOf = [](float f) { uint32_t u; std::memcpy(&u, &f, sizeof u); return (int64_t)u; };
    auto floatOfBits = [](uint32_t u) { float f; std::memcpy(&f, &u, sizeof f); return (double)f; };
    CGEventRef d = CGEventCreate(nullptr);
    CGEventRef g = CGEventCreate(nullptr);
    if (d) {
        CGEventSetType(d, kEvDock);
        CGEventSetIntegerValueField(d, kGestFieldType, kHidDockSwipe);
        CGEventSetIntegerValueField(d, kGestFieldPhase, phase);
        CGEventSetIntegerValueField(d, (CGEventField)134, phase);
        CGEventSetDoubleValueField(d, (CGEventField)124, prog);
        CGEventSetIntegerValueField(d, (CGEventField)135, bitsOf((float)prog));
        CGEventSetIntegerValueField(d, (CGEventField)123, motion);
        CGEventSetIntegerValueField(d, (CGEventField)165, motion);
        CGEventSetDoubleValueField(d, (CGEventField)119, floatOfBits((uint32_t)motion));
        CGEventSetDoubleValueField(d, (CGEventField)139, floatOfBits((uint32_t)motion));
        CGEventSetIntegerValueField(d, (CGEventField)136, 0);   // not inverted: progress and velocity are as given
        CGEventSetDoubleValueField(d, (CGEventField)41, kDockMagic);
        if (last) { CGEventSetDoubleValueField(d, (CGEventField)129, vel); CGEventSetDoubleValueField(d, (CGEventField)130, vel); }
        post(d);
    }
    if (g) { CGEventSetType(g, kEvGesture); CGEventSetDoubleValueField(g, (CGEventField)41, kDockMagic); post(g); }
}

// How many Spaces the Dock lays out side by side (the most on any display, with "Displays
// have separate Spaces"). It sets how far one Space is in progress (swipeUnit). 0 = unknown.
static int countSpaces() {   // main thread
    using Conn = int (*)();
    using Copy = CFArrayRef (*)(int);
    static const Conn conn = reinterpret_cast<Conn>(findSym(kSkyLight, "CGSMainConnectionID"));
    static const Copy copy = reinterpret_cast<Copy>(findSym(kSkyLight, "CGSCopyManagedDisplaySpaces"));
    if (!conn || !copy) return 0;
    CFArrayRef a = copy(conn());
    if (!a) return 0;
    int most = 0;
    for (CFIndex i = 0; i < CFArrayGetCount(a); i++) {
        CFTypeRef d = CFArrayGetValueAtIndex(a, i);
        if (!d || CFGetTypeID(d) != CFDictionaryGetTypeID()) continue;
        CFTypeRef s = CFDictionaryGetValue((CFDictionaryRef)d, CFSTR("Spaces"));
        if (s && CFGetTypeID(s) == CFArrayGetTypeID()) most = std::max(most, (int)CFArrayGetCount((CFArrayRef)s));
    }
    CFRelease(a);
    return most;
}

// ---- windows (Accessibility) ----------------------------------------------------------
// Move / Resize window talk to the app that owns the window, which answers when it gets to
// it: every call here runs on the window queue (m_axQ), never on the tap thread.
static const float kAxTimeoutS = 0.25f;   // a hung app costs a drag at most this per call
static bool axRect(AXUIElementRef w, PxRect* r) {
    CFTypeRef p = nullptr, s = nullptr;
    CGPoint pt = CGPointZero; CGSize sz = CGSizeZero;
    bool ok = AXUIElementCopyAttributeValue(w, kAXPositionAttribute, &p) == kAXErrorSuccess && p
           && AXValueGetValue((AXValueRef)p, kAXValueTypeCGPoint, &pt)
           && AXUIElementCopyAttributeValue(w, kAXSizeAttribute, &s) == kAXErrorSuccess && s
           && AXValueGetValue((AXValueRef)s, kAXValueTypeCGSize, &sz);
    if (p) CFRelease(p);
    if (s) CFRelease(s);
    if (ok) { r->x = pt.x; r->y = pt.y; r->w = sz.width; r->h = sz.height; }
    return ok;
}
static void axSetPos(AXUIElementRef w, double x, double y) {
    CGPoint p = CGPointMake(x, y);
    if (AXValueRef v = AXValueCreate(kAXValueTypeCGPoint, &p)) { AXUIElementSetAttributeValue(w, kAXPositionAttribute, v); CFRelease(v); }
}
static void axSetSize(AXUIElementRef w, double cx, double cy) {
    CGSize s = CGSizeMake(cx, cy);
    if (AXValueRef v = AXValueCreate(kAXValueTypeCGSize, &s)) { AXUIElementSetAttributeValue(w, kAXSizeAttribute, v); CFRelease(v); }
}
// The window at `p` (global display coordinates), retained, or null: nothing there, a
// full-screen window, one that can't be moved, or smooly's own.
static AXUIElementRef axWindowAt(CGPoint p) {
    AXUIElementRef sys = AXUIElementCreateSystemWide();
    if (!sys) return nullptr;
    AXUIElementSetMessagingTimeout(sys, kAxTimeoutS);   // on the system-wide element: every call of ours
    AXUIElementRef el = nullptr;
    const AXError err = AXUIElementCopyElementAtPosition(sys, (float)p.x, (float)p.y, &el);
    CFRelease(sys);
    if (err != kAXErrorSuccess || !el) return nullptr;
    AXUIElementRef win = nullptr;
    for (int i = 0; i < 16 && el && !win; i++) {   // the element itself, its window, or up the tree
        CFTypeRef v = nullptr;
        if (AXUIElementCopyAttributeValue(el, kAXRoleAttribute, &v) == kAXErrorSuccess && v) {
            const bool isWin = CFEqual(v, kAXWindowRole);
            CFRelease(v); v = nullptr;
            if (isWin) { win = el; el = nullptr; break; }
        }
        if (AXUIElementCopyAttributeValue(el, kAXWindowAttribute, &v) == kAXErrorSuccess && v && CFGetTypeID(v) == AXUIElementGetTypeID()) {
            win = (AXUIElementRef)v; break;
        }
        if (v) { CFRelease(v); v = nullptr; }
        AXUIElementCopyAttributeValue(el, kAXParentAttribute, &v);
        CFRelease(el);
        el = (v && CFGetTypeID(v) == AXUIElementGetTypeID()) ? (AXUIElementRef)v : nullptr;
        if (v && !el) CFRelease(v);
    }
    if (el) CFRelease(el);
    if (!win) return nullptr;
    pid_t pid = 0;
    AXUIElementGetPid(win, &pid);
    CFTypeRef fs = nullptr;
    const bool full = AXUIElementCopyAttributeValue(win, CFSTR("AXFullScreen"), &fs) == kAXErrorSuccess && fs == kCFBooleanTrue;
    if (fs) CFRelease(fs);
    Boolean movable = false;
    AXUIElementIsAttributeSettable(win, kAXPositionAttribute, &movable);
    if (pid == getpid() || full || !movable) { CFRelease(win); return nullptr; }
    return win;
}

// ---- processes ---------------------------------------------------------------------
// Start a program detached; a throwaway thread reaps it so no zombie is left.
static void spawnDetached(std::vector<std::string> argv) {
    std::thread([argv]() {
        std::vector<char*> a;
        for (auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
        a.push_back(nullptr);
        pid_t pid = 0;
        if (posix_spawn(&pid, a[0], nullptr, nullptr, a.data(), *_NSGetEnviron()) == 0) {
            int st = 0; waitpid(pid, &st, 0);
        }
    }).detach();
}
static std::string expandHome(std::string s) {
    if (!s.empty() && s[0] == '~') { const char* h = getenv("HOME"); if (h) s = std::string(h) + s.substr(1); }
    return s;
}
// "Open program or URL": a URL or path goes to `open`; a bare name is an app ("Safari");
// a quoted path may be followed by arguments for the program.
static void openTarget(const std::wstring& tw) {
    std::string t = toUtf8(tw);
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
    if (t.empty()) return;
    std::vector<std::string> argv = { "/usr/bin/open" };
    if (t[0] == '"') {
        size_t q = t.find('"', 1);
        std::string file = expandHome(t.substr(1, q == std::string::npos ? std::string::npos : q - 1));
        argv.push_back(file);
        if (q != std::string::npos) {
            std::string rest = t.substr(q + 1), cur;
            std::vector<std::string> args;
            for (char c : rest) { if (c == ' ') { if (!cur.empty()) args.push_back(cur); cur.clear(); } else cur += c; }
            if (!cur.empty()) args.push_back(cur);
            if (!args.empty()) { argv.push_back("--args"); argv.insert(argv.end(), args.begin(), args.end()); }
        }
    } else if (t.find("://") != std::string::npos || t[0] == '/' || t[0] == '~' || t.compare(0, 7, "mailto:") == 0) {
        argv.push_back(expandHome(t));
    } else {
        argv.push_back("-a"); argv.push_back(t);
    }
    spawnDetached(argv);
}
static void runCommand(const std::wstring& cmd) {
    if (!cmd.empty()) spawnDetached({ "/bin/sh", "-c", toUtf8(cmd) });
}

// ---- macros --------------------------------------------------------------------------
static std::wstring trimWs(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}
static std::vector<std::wstring> splitSteps(const std::wstring& m) {
    std::vector<std::wstring> out; std::wstring cur; bool q = false;
    for (wchar_t c : m) {
        if (c == L'"') q = !q;
        if (!q && (c == L',' || c == L';' || c == L'\n')) { out.push_back(trimWs(cur)); cur.clear(); continue; }
        cur += c;
    }
    out.push_back(trimWs(cur));
    return out;
}
static std::atomic<bool> s_macroBusy{false};
// Same syntax as Windows (see smooth.cpp RunMacro). Own thread, so waits never hold up
// the action queue; one macro at a time.
static void runMacro(const std::wstring& text) {
    if (s_macroBusy.exchange(true)) return;
    std::thread([text]() {
        for (const std::wstring& st : splitSteps(text)) {
            if (st.empty()) continue;
            std::wstring lo = st; for (auto& c : lo) c = (wchar_t)towlower((wint_t)c);
            auto unq = [](std::wstring t) { t = trimWs(t); if (t.size() >= 2 && t.front() == L'"' && t.back() == L'"') t = t.substr(1, t.size() - 2); return t; };
            if (st[0] == L'"') { typeText(unq(st)); continue; }
            if (!lo.compare(0, 5, L"type ")) { typeText(unq(st.substr(5))); continue; }
            if (!lo.compare(0, 5, L"wait ") || (lo.size() > 2 && !lo.compare(lo.size() - 2, 2, L"ms") && iswdigit((wint_t)lo[0]))) {
                long ms = wcstol(lo.c_str() + (iswdigit((wint_t)lo[0]) ? 0 : 5), nullptr, 10);
                if (ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms > 60000 ? 60000 : ms));
                continue;
            }
            if (!lo.compare(0, 5, L"open ")) { openTarget(trimWs(st.substr(5))); continue; }
            if (!lo.compare(0, 4, L"run "))  { runCommand(trimWs(st.substr(4))); continue; }
            if (lo == L"click" || lo == L"left click") { mouseClick(0); continue; }
            if (lo == L"double click") {
                for (int i = 1; i <= 2; i++) for (int d = 1; d >= 0; d--) {
                    CGEventRef e = CGEventCreateMouseEvent(evSource(), d ? kCGEventLeftMouseDown : kCGEventLeftMouseUp, cursorPos(), kCGMouseButtonLeft);
                    if (e) { CGEventSetIntegerValueField(e, kCGMouseEventClickState, i); post(e); }
                }
                continue;
            }
            if (lo == L"right click" || lo == L"rightclick") { mouseClick(1); continue; }
            if (lo == L"middle click" || lo == L"middleclick") { mouseClick(2); continue; }
            if (lo == L"back")    { chord(8, mk::LeftBracket); continue; }
            if (lo == L"forward") { chord(8, mk::RightBracket); continue; }
            // A key or shortcut: every part but the last is a modifier, the last is tapped.
            std::vector<int> vks; size_t p0 = 0; bool bad = false;
            while (p0 <= lo.size()) {
                size_t pl = lo.find(L'+', p0 + (p0 < lo.size() && lo[p0] == L'+' ? 1 : 0));
                std::wstring part = trimWs(lo.substr(p0, pl == std::wstring::npos ? std::wstring::npos : pl - p0));
                int vk = winVkFromName(part);
                if (!vk) { bad = true; break; }
                vks.push_back(vk);
                if (pl == std::wstring::npos) break;
                p0 = pl + 1;
            }
            if (bad || vks.empty()) continue;   // unknown step: skip it rather than guess
            int mods = 0;
            for (size_t i = 0; i + 1 < vks.size(); i++) {
                switch (vks[i]) { case 0x11: mods |= 1; break; case 0x10: mods |= 2; break; case 0x12: mods |= 4; break; case 0x5B: mods |= 8; break; }
            }
            tapMac(mods, winVkToMac(vks.back()));
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        s_macroBusy.store(false);
    }).detach();
}

// ---- Apps-list rules --------------------------------------------------------------------
// The Apps-list entry for an app, or -1. `appSuffix` also matches "Name.app". g_mutex held.
static int appRuleIndex(const std::wstring& bundle, const std::wstring& name, bool appSuffix) {
    for (size_t i = 0; i < g_cfg.exclude.size(); i++) {
        const std::wstring& e = g_cfg.exclude[i];
        if (isDeviceRule(e) || e.find(L':') != std::wstring::npos) continue;
        if ((!bundle.empty() && wildMatch(e.c_str(), bundle.c_str())) || (!name.empty() && wildMatch(e.c_str(), name.c_str()))
            || (appSuffix && !name.empty() && wildMatch(e.c_str(), (name + L".app").c_str()))) return (int)i;
    }
    return -1;
}
// The flags an entry gives (-1: no entry): 1 scrolling off, 2 buttons off (3 = all), 4 whole
// notches. g_mutex held.
static int appRuleFlags(int idx) {
    if (idx < 0) return g_cfg.onlyListed ? 3 : 0;
    const int md = idx < (int)g_cfg.exclMode.size() ? g_cfg.exclMode[idx] : 0;
    return md == 0 ? 3 : md == 1 ? 1 : md == 2 ? 2 : md == kExclWholeNotch ? 4 : 0;
}
// An event's app, by bundle id and name; a process that is no app gets 0. g_mutex held.
static int appFlagsFor(const std::wstring& bundle, const std::wstring& name) {
    if (bundle.empty() && name.empty()) return 0;
    return appRuleFlags(appRuleIndex(bundle, name, true));
}
// Whether any app can get flags other than 0. Without that, which app an event goes to
// doesn't matter and nobody asks. g_mutex held.
static bool anyAppRule() {
    if (g_cfg.onlyListed) return true;
    for (const std::wstring& e : g_cfg.exclude) if (!isDeviceRule(e) && e.find(L':') == std::wstring::npos) return true;
    return false;
}
// Every running app's flags, built on the main thread and handed to the tap thread whole.
// Never changed once handed over: a change makes a new table.
struct AppTable {
    int  gen = -1;                          // MacEngine::rulesGen() it was built for
    bool any = false;                       // anyAppRule(); false: every app is 0, the rest is empty
    int  dflt = 0;                          // flags of an app no entry names
    std::unordered_map<pid_t, int> flags;   // by process, while `any`
};

// The owner of the window at `p` (global display coordinates), 0 = none or not known.
// `known` remembers which process owns each window seen lately, so a window met before costs
// the hit test alone: about 0.06 ms of window server round trip, against 0.2 ms with the
// window list query a new one needs. The hit test is the window server's own, so windows
// that let the mouse through don't count. Any thread but the main one's events.
static pid_t windowOwnerAt(CGPoint p, SmallCache<long, pid_t, 32>& known, double mainH) {
    if (mainH <= 0.0) mainH = CGDisplayBounds(CGMainDisplayID()).size.height;
    long win = 0;
    @autoreleasepool {
        win = (long)[NSWindow windowNumberAtPoint:NSMakePoint(p.x, cgToAppKitY(p.y, mainH)) belowWindowWithWindowNumber:0];
    }
    if (win <= 0) return 0;
    if (const pid_t* c = known.find(win)) return *c;
    pid_t pid = 0;
    if (CFArrayRef a = CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow, (CGWindowID)win)) {   // Copy: ours to release
        if (CFArrayGetCount(a) > 0) {
            CFNumberRef n = (CFNumberRef)CFDictionaryGetValue((CFDictionaryRef)CFArrayGetValueAtIndex(a, 0), kCGWindowOwnerPID);
            if (n) CFNumberGetValue(n, kCFNumberIntType, &pid);   // Get: borrowed from the array
        }
        CFRelease(a);
    }
    if (pid > 0) known.put(win, pid);   // window numbers aren't reused for a long time
    return pid;
}

// ---- the engine ------------------------------------------------------------------------
static std::wstring otherScrollTools();

class MacEngine final : public Engine {
public:
    MacEngine() {
        m_frameQ = dispatch_queue_create("com.smooly.frame",
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
        m_actQ = dispatch_queue_create("com.smooly.actions",
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
        m_mediaQ = dispatch_queue_create("com.smooly.media",
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
        m_axQ = dispatch_queue_create("com.smooly.windows",
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
        m_hoverQ = dispatch_queue_create("com.smooly.hover",
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
        m_hidQ = dispatch_queue_create("com.smooly.hid",
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
        m_slot = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, DISPATCH_TIMER_STRICT, m_frameQ);
        dispatch_source_set_timer(m_slot, DISPATCH_TIME_FOREVER, DISPATCH_TIME_FOREVER, 0);
        dispatch_source_set_event_handler(m_slot, ^{ slotFired(); });
        dispatch_resume(m_slot);
    }
    ~MacEngine() override {
        stop();
        // Blocks already scheduled (dispatch_after) check this flag on their own queue.
        dispatch_sync(m_actQ, ^{ m_alive->store(false); });
        dispatch_sync(m_mediaQ, ^{});
        dispatch_source_cancel(m_slot);
        dispatch_sync(m_frameQ, ^{});
        dispatch_sync(m_axQ, ^{ axDrop(); });
        dispatch_sync(m_hoverQ, ^{});
        dispatch_sync(m_hidQ, ^{});
    }

    bool start(const EngineEvents& ev, std::wstring* error) override;
    void stop() override;
    Capabilities caps() const override {
        Capabilities c;
        c.deviceRules = true;
        c.wholeNotch  = true;
        c.trackpadDir = c.trackpadSpeed = c.trackpadMods = true;   // the tap reshapes trackpad events
        c.touchRotate = true;                                      // as a trackpad rotation gesture
        c.appRuleHint = L"bundle id (com.apple.Safari)";
        return c;
    }
    std::wstring platformName() const override { return L"macOS"; }
    void settingsChanged() override;
    void setMaster(bool on) override;
    void reloadAll() override { settingsChanged(); refreshFront(); }
    void setCapture(bool on) override { m_capture.store(on); }
    void setCaptureRect(double x, double y, double w, double h) override {
        std::lock_guard<std::mutex> l(m_capRectMx); m_capRect = CGRectMake(x, y, w, h);
    }
    // Capture mode applies to this press: the field is hovered and, when its place is
    // known, the press is inside it. Qt's global coordinates on macOS are the same points,
    // top-left origin, as an event's location.
    bool capturesAt(CGEventRef ev) {
        if (!m_capture.load()) return false;
        std::lock_guard<std::mutex> l(m_capRectMx);
        if (m_capRect.size.width <= 0 || m_capRect.size.height <= 0) return true;
        return CGRectContainsPoint(CGRectInset(m_capRect, -2, -2), CGEventGetLocation(ev));
    }
    void applyProfileRules() override { applyRules(); }
    std::vector<DeviceInfo> mice() override;
    std::vector<std::wstring> runningApps() override;
    std::wstring frontApp() override { std::lock_guard<std::mutex> l(m_frontMx); return m_front; }
    // No-ops on macOS (see performSystem): clipboard history, snap / next monitor,
    // Notification Center, pointer speed / find / precision, mic mute, audio output.
    std::vector<int> unavailableActions() const override {
        return { 40, 42, 43, 44, 46, ACT_SPEEDCYCLE, ACT_FIND, ACT_PRECISION, ACT_MICMUTE, ACT_AUDIOOUT };
    }
    std::wstring frontAppName() override { std::lock_guard<std::mutex> l(m_frontMx); return m_frontName.empty() ? m_front : m_frontName; }
    InputHealth inputHealth() override {
        InputHealth h;
        h.running = m_running.load();
        h.mouse = h.keyboard = h.running && AXIsProcessTrusted() && m_tap && CGEventTapIsEnabled(m_tap);
        h.timeouts = int(m_tapTimeouts.load());
        h.conflicts = otherScrollTools();
        return h;
    }
    std::wstring status() override;
    // Accessibility switched off while running: the tap goes quiet without an error, so
    // the app asks every few seconds and restarts the engine (which then reports why).
    EngineProblem problem() override {
        if (!m_running.load() || AXIsProcessTrusted()) return {};
        EngineProblem p;
        p.text = L"macOS turned off smooly's Accessibility access, so scrolling and buttons pass through unchanged. "
                 L"Turn smooly on again in System Settings > Privacy & Security > Accessibility.";
        return p;
    }
    bool isStartupOn() override;
    void setStartup(bool on) override;

    // tap thread
    CGEventRef onMain(CGEventType type, CGEventRef ev);
    CGEventRef onMove(CGEventType type, CGEventRef ev);
    CGEventRef onWatch(CGEventType type, CGEventRef ev);
    // m_hidQ
    void onHidValue(IOHIDValueRef v);
    void onHidDevice() { if (m_running.load() && nowMs() - m_startAt > 1500.0 && m_ev.devicesChanged) m_ev.devicesChanged(); }
    void onHidDeviceRemoved(IOHIDDeviceRef dev);

private:
    // --- tap side
    CGEventRef onWheel(CGEventRef ev, int mods, int excl, const Config& c);
    CGEventRef onTrackpad(CGEventRef ev, int mods, int excl, int64_t phase, const Config& c);
    CGEventRef onDown(int btn, int mods, CGEventRef ev, int excl);
    CGEventRef onUp(int btn, CGEventRef ev);
    int  exclFor(CGEventRef ev);               // Apps-list bits for the app an event goes to (8 = smooly itself)
    pid_t hoverPid(CGEventRef ev);             // owner of the window under the pointer (cached), 0 = not known
    void hoverRefresh(CGPoint p, int gen);     // ask again on m_hoverQ, keep the cached answer meanwhile
    int  heldOther(int btn) const;
    void stopGlideLocked();                    // caller holds g_mutex
    void flushPendingClick();                  // tap thread
    void queueMediaSteps(bool bright, int n);  // coalesced volume / brightness steps
    void drainMediaSteps(bool bright);         // m_mediaQ
    void dropPressEffects(bool mutexHeld = false);   // mutexHeld: the caller holds g_mutex
    void updateMoveTap();                      // tap thread, takes no lock
    void requestMoveTapSync();                 // any thread: updateMoveTap on the tap thread soon
    void glideMoved(int dx, int dy);           // tap thread: the pointer moved during a glide
    void freeze(bool on);
    bool tiltDue(int dir, int action = 0);
    // --- actions
    void fire(int a, int k, const std::wstring& t);
    void after(double ms, dispatch_block_t b);
    void perform(int a, int k, const std::wstring& t);
    void replayClick(int b);                   // actQ
    void performSystem(int a);
    void holdMod(int a, bool down);
    void releaseHeld();                        // actQ
    void autoClickUpdate();                    // actQ
    void holdFire(unsigned gen);               // actQ
    void holdRepeat(unsigned gen);             // actQ
    void togglePause();
    // --- Dock swipes (Spaces & Mission Control drags)
    void queueSwipe(int motion, double px);    // tap thread: px of travel along the swipe, + = progress
    void endSwipe(bool cancel, bool mutexHeld = false);                // tap thread: let go (finish or spring back), or cancel
    void wheelSwipe(int ds, CGPoint at);       // tap thread: Move Between Spaces, one notch of a wheel swipe (at: the pointer)
    void wheelDeskLaunch(int ds);              // tap thread: Desktop & Launchpad, one notch
    std::atomic<unsigned> m_wheelSwGen{0};     // the latest wheel-swipe notch: a pause after it lets go
    double m_dlLastAt = 0;                     // Desktop & Launchpad: last notch, its direction, what is open
    int    m_dlLastDir = 0, m_dlState = 0;     //   (1 Launchpad, -1 the desktop, 0 neither)
    void finishSwipe(bool cancel, double now); // frameQ
    // --- Move / Resize window (the AX calls run on m_axQ)
    void winStart(int mode, CGPoint at);       // tap thread: 11 / 12 drag, 13 wheel resize
    void winEnd();                             // tap thread
    bool winFrame();                           // frameQ: hand the window queue the latest, once per frame
    void axDrop();                             // m_axQ: let go of the window
    // --- frames
    void queueScroll(ScrollAxis& ax, double dist, double cap, double rOverride = 0.0, const Curve* c = nullptr);
    void queueGesture(int kind, double amount, int hold);
    void endGesture(bool mutexHeld = false);                         // the button behind a pinch / rotation was let go
    void kick();
    void startFrames();                        // frameQ
    void stopFrames(bool again = true);        // frameQ
    bool frameStep(double dt);                 // frameQ
    void startTimer();                         // frameQ
    void timerTick();                          // frameQ
    void onVsync(uint32_t display, double g, double period);   // a display link's thread
    void vsyncTick(uint32_t display, double g, double period); // frameQ
    void armSlot(double at);                   // frameQ
    void slotFired();                          // frameQ
    bool linkResume(uint32_t display);         // frameQ
    bool cvStart(uint32_t display);            // frameQ
    void vsyncThreadStart();
    void vsyncThreadStop();
    void rebuildLinks();                       // main thread
    void refreshDisplays();                    // main thread: m_rates, m_mainH
    double refreshHz(CGDirectDisplayID* display);   // frameQ: from m_rates, no window server call
    // --- rules
    void onFront(NSRunningApplication* app);   // main thread
    void refreshFront();
    int  rulesGen() const { return g_exclGen.load() * 4096 + (m_cfgGen.load() & 4095); }
    std::shared_ptr<const AppTable> buildApps();       // main thread: every running app again
    std::shared_ptr<const AppTable> snapshotApps();    // main thread
    void publishApps(std::shared_ptr<const AppTable> t);   // main thread: hand it to the tap thread
    void appChanged(NSRunningApplication* app, bool launched);   // main thread
    void appAsked(pid_t pid);                  // main thread: the tap thread met a process it has no flags for
    void askMain(dispatch_block_t b);
    void applyRules();
    void refreshHidWatch();                    // m_hidQ
    void hidStart();                           // main thread
    void hidStop();                            // main thread
    void dropUnpluggedButtons();               // tap thread: a mouse went away holding a button
    bool hasDeviceRule();
    void writeLaunchAgent();

    EngineEvents m_ev;
    std::shared_ptr<std::atomic<bool>> m_alive = std::make_shared<std::atomic<bool>>(true);
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_capture{false};
    std::mutex        m_capRectMx;               // guards m_capRect (UI thread writes, tap thread reads)
    CGRect            m_capRect = CGRectNull;     // the "+" field on screen; null = unknown
    std::atomic<int>  m_capBtn{0};            // a press taken by capture mode, until its release (tap thread)
    std::atomic<bool> m_capWheeled{false};
    int               m_capCode = 0;
    DragStart         m_capStart;
    bool              m_capDragged = false;
    std::atomic<int>  m_cfgGen{0};            // bumped by settingsChanged: drops cached app lookups
    double m_startAt = 0.0;

    // taps (created in start, run on m_thread)
    CFMachPortRef      m_tap = nullptr, m_moveTap = nullptr, m_watchTap = nullptr;
    CFRunLoopSourceRef m_src = nullptr, m_moveSrc = nullptr, m_watchSrc = nullptr;
    // The tap thread's run loop, retained: other threads queue blocks on it, and stop() lets
    // go of it only once none of them can still be holding it.
    std::atomic<CFRunLoopRef> m_rl{nullptr};
    std::thread        m_thread;
    bool               m_moveOn = false;     // tap thread
    std::atomic<bool>  m_watchOn{false};     // written by the tap thread
    std::atomic<bool>  m_tapSyncQueued{false};
    std::atomic<bool>  m_tapAlive{false};
    std::atomic<unsigned> m_tapTimeouts{0};  // times macOS switched a tap off for answering too slowly
    id                 m_activity = nil;     // the NSProcessInfo activity held while running

    // HID: the manager delivers on m_hidQ, never on the tap thread's run loop. With a device
    // rule it reports every input value of every mouse, hundreds a second.
    IOHIDManagerRef   m_hid = nullptr;       // created and released on the main thread
    dispatch_queue_t  m_hidQ = nil;
    dispatch_semaphore_t m_hidGone = nil;    // signalled by the manager's cancel handler
    std::atomic<bool> m_hidOpen{false};      // m_hidQ writes it
    IOHIDDeviceRef    m_lastDev = nullptr;   // m_hidQ

    // queues
    dispatch_queue_t  m_frameQ = nil, m_actQ = nil;
    dispatch_queue_t  m_mediaQ = nil;        // paced volume / brightness steps: their sleeps never hold up actQ
    dispatch_queue_t  m_axQ = nil;           // Move / Resize window: Accessibility calls can block
    dispatch_source_t m_timer = nil;         // frameQ: the frame timer, when no display link drives the frames
    dispatch_source_t m_slot = nil;          // frameQ: one shot, the next frame's slot or the watchdog
    enum : int { kSrcNone = 0, kSrcLink, kSrcCv, kSrcTimer };
    int        m_frameSrc = kSrcNone;        // frameQ: what drives the frames of this glide
    uint32_t   m_frameDisplay = 0;           // frameQ: the display whose link that is
    mac::FramePacer m_pacer;                 // frameQ (pacing.h has a FramePacer of its own)
    double     m_framePeriod = 1000.0 / 60.0;   // frameQ: the display's own period (ms) for this glide
    IdleGrace  m_grace;                      // frameQ: empty frames ridden out during a drag
    double     m_slotAt = 0.0, m_slotDt = 0.0;   // frameQ: the armed slot (0 = none) and its physics step
    double     m_watchAt = 0.0;              // frameQ: when the timer fires as the watchdog (no slot armed)
    double     m_lastPost = 0.0;             // frameQ: when the last frame ran (uptime ms)
    double     m_vsyncAt = 0.0;              // frameQ: when the link last gave a vsync (or the glide began)
    static constexpr double kLinkQuietMs = 100.0;   // no vsync for this long = the link is gone
    std::atomic<bool> m_vsyncQueued{false};  // a vsync is on its way to frameQ
    CVDisplayLinkRef  m_cv = nullptr;        // frameQ: macOS 12 / 13
    std::atomic<uint32_t> m_cvDisplay{0};
    // Display links (macOS 14+): one per screen, paused unless a glide runs. They live on
    // their own run loop thread; m_linkIds says which displays have one.
    std::thread          m_vsThread;
    CFRunLoopRef         m_vsRl = nullptr;   // set before start() returns
    NSMutableDictionary* m_links = nil;      // vsync thread: display id -> CADisplayLink
    std::mutex           m_linkMx;
    std::vector<uint32_t> m_linkIds;         // m_linkMx
    std::vector<DisplayRate> m_rates;        // m_linkMx: each display's place and refresh rate (refreshDisplays)
    std::atomic<double>  m_ptX{-1e9}, m_ptY{-1e9};   // where the taps last saw the pointer (-1e9: not yet)
    id                   m_screenObs = nil;  // main thread
    dispatch_source_t m_acTimer = nil;       // actQ: auto-click
    std::atomic<bool> m_frameOn{false};
    double   m_lastFrame = 0.0;              // frameQ
    GlideOut m_out;                          // frameQ
    GestureEase m_gest;                      // frameQ: the pinch or rotation in flight
    int        m_gestLive = 0;               // frameQ: its kind (kGestMagnify / kGestRotate)
    GestTarget m_gestTo;                     // frameQ: the window it began over
    NotchOut m_nv, m_nh;                     // frameQ
    // Dock swipe. The tap thread hands travel over under g_mutex; the frame loop sends at most
    // one event a frame, carrying everything that came in since the last.
    double     m_swAdd = 0.0;                // g_mutex: px along the swipe since the last frame
    int        m_swMotion = 0;               // g_mutex: kSwipeH / kSwipeV while one is wanted
    int        m_swEnd = 0;                  // g_mutex: 1 let go · 2 cancel
    SwipeTrack m_sw;                         // frameQ: the swipe in flight
    int        m_swLive = 0;                 // frameQ: its motion
    double     m_swPerPx = 0.0, m_swUnit = 1.0;   // frameQ: progress per px; what one Space is
    unsigned   m_swGen = 0;                  // frameQ: bumped per swipe (a late resend of the last one drops out)
    std::atomic<int> m_spaces{0};            // Spaces in the Dock's strip (main thread counts them)
    id         m_spaceObs = nil;             // main thread
    // Move / Resize window. The tap thread publishes the travel, the frame loop passes the
    // latest to m_axQ once a frame while none is in flight, so a slow app never queues up.
    std::atomic<int>      m_winMode{0};      // 11 move · 12 resize (drag) · 13 resize (wheel) · 0 none
    std::atomic<unsigned> m_winGen{0};       // bumped as one starts and ends: stale window work drops out
    std::atomic<int>      m_winTx{0}, m_winTy{0};   // the hand's travel since the press
    std::atomic<int>      m_winSteps{0};     // wheel notches not yet sent
    std::atomic<bool>     m_axBusy{false};   // an update is queued on m_axQ or running
    int        m_winSentX = 0, m_winSentY = 0;   // frameQ: the travel of the last update sent
    unsigned   m_winSentGen = 0;             // frameQ: the drag those belong to
    int        m_winBtn = 0;                 // tap thread: the button holding a wheel resize
    AXUIElementRef m_axWin = nullptr;        // m_axQ: the window, for one drag or one held button
    PxRect     m_axStart, m_axCur;           // m_axQ: its frame when found / now
    double     m_axMaxW = 0, m_axMaxH = 0;   // m_axQ: its display's size
    // Precision drag: the cursor is detached and put where the slowed hand is, once a frame.
    PrecisePointer m_prec;                   // tap thread
    std::atomic<bool>   m_precOn{false};
    std::atomic<double> m_warpX{0.0}, m_warpY{0.0};
    std::atomic<bool>   m_warpDue{false};

    // scroll physics (g_mutex)
    ScrollAxis   m_axV, m_axH;
    // Changed under g_mutex; read without it where an answer a moment old does no harm (the
    // move taps, and skipping the lock when there is no glide to stop).
    std::atomic<bool> m_glideWheel{false};
    int          m_glideMods = 0;
    int          m_glideKeep = 0;
    CGEventFlags m_glideFlags = 0;
    bool         m_glideWhole = false;
    bool         m_clearAcc = false;
    std::atomic<bool> m_panActive{false};
    // coalesced media step queues (volume / brightness drags and fast wheel spins)
    std::mutex     m_mediaMx;
    CoalescedSteps m_volSteps, m_brightSteps;
    bool           m_volDraining = false, m_brightDraining = false;
    // pinch / rotate (g_mutex): what the wheel or the drag has added since the last frame
    enum : int { kGestWheel = 0, kGestHeld, kGestLetGo };
    double       m_gestAdd = 0.0;
    int          m_gestKind = 0;             // kGestMagnify / kGestRotate
    int          m_gestHold = kGestWheel;    // wheel: ends by itself · a held drag: stays open · let go: ends now
    // wheel bookkeeping (tap thread)
    double m_lastV = 0, m_lastH = 0; WheelAccel m_burstV, m_burstH;
    TrackpadShaper m_tp;                     // tap thread: trackpad gestures in flight
    int    m_tpInverted = -1;                // tap thread: that gesture's isDirectionInvertedFromDevice (-1 = not read)
    double m_stopAt = 0; int m_stopDir = 0, m_stopAcc = 0;
    double m_tiltLastAt = 0, m_tiltNextAt = 0; int m_tiltDir = 0;
    double m_moveSinceNotch = 0;
    double m_glideStopPx = kGlideLeavePx;    // tap thread: travel that stops a glide (kGlideNudgePx with stopMove)
    double m_seenAt = 0; int m_seenCode = 0;

    // the active press. m_pm guards the hand-over between the tap thread and the hold timer.
    std::mutex m_pm;
    std::atomic<int>  m_pBtn{0};
    unsigned          m_pressGen = 0;        // m_pm
    BtnMap            m_pMapSnap;            // m_pm: value snapshot of the active press's BtnMap
    bool              m_pHasMap = false;     // m_pm
    uint64_t          m_pGen = 0;            // m_pm: settings generation when press began
    std::atomic<uint64_t> m_settingsGen{0};  // bumped on settings / profile changes
    double            m_pDownAt = 0;         // m_pm
    bool              m_pHoldFired = false, m_pPressFired = false;   // m_pm
    std::atomic<bool> m_pScrolled{false}, m_pDragged{false};
    int               m_pHoldAct = 0, m_pHoldKey = 0, m_pHoldMs = 220; bool m_pHoldRep = false;   // m_pm
    std::wstring      m_pHoldTxt;            // m_pm
    std::atomic<int>  m_pDragAct{0};
    int               m_pendAct = 0, m_pendKey = 0; std::wstring m_pendTxt;   // m_pm: deferred single click
    // tap thread only
    unsigned m_held = 0;                     // bit b: button b is physically down
    unsigned m_swallowUp = 0;                // bit b: swallow button b's next release
    int      m_pauseUp = 0;
    double   m_upAt[10] = {}; bool m_chatter[10] = {};
    int      m_lastClickBtn = 0, m_lastClickMods = 0, m_lastClickWith = 0, m_clickLevel = 0;
    uint64_t m_lastClickGen = 0;
    double   m_lastClickAt = 0;
    std::atomic<unsigned> m_pendGen{0};
    bool     m_frozen = false;
    DragStart m_dragStart;
    int      m_dragAccX = 0, m_dragAccY = 0;
    int      m_pressDx = 0, m_pressDy = 0;   // the hand's travel since the press
    CGPoint  m_pressAt = CGPointZero;        // where the press was
    // The settings a managed drag reads on every move, taken at the press (tap thread), so a
    // move never takes g_mutex for them.
    struct DragCfg { int zone = 0, gpx = 0, inv = 1; double pu = 0.0, dmul = 1.0; bool holds = false, swipeOn = false; };
    DragCfg  m_dragCfg;
    std::atomic<int> m_swAxis{0};            // this drag's swipe motion, once picked (0 = not a swipe)
    double   m_swSign = 1.0;                 // Mission Control drag: the first direction opens it
    DragLock m_lock;                                   // Scroll & Navigate: scroll or swipe
    RateVel2D m_dragVel;
    int      m_gestDx = 0, m_gestDy = 0; FlickActions m_flicks; bool m_gestArmed = true, m_gestFired = false; double m_gestLastT = 0;
    long     m_trailX = 0, m_trailY = 0;
    ShapeRecorder m_shapeRec;
    int      m_wheelAcc = 0;
    bool     m_gestPress = false;            // this press made a pinch or a rotation
    std::atomic<int>  m_appSwBtn{0};         // initiating button of active Switch apps session
    // autoscroll: offset of the (frozen) pointer from its anchor
    std::atomic<bool> m_autoOn{false};
    std::atomic<int>  m_autoX{0}, m_autoY{0};
    // actQ only
    int  m_holdHeldBtn = 0, m_modHeldAct = 0;
    ClickCount m_replayClicks;               // actQ: the click count of replayed native clicks
    bool m_appSwCmd = false;
    std::atomic<bool> m_autoClickHeld{false}, m_autoClickLatch{false};

    // rules
    std::mutex   m_frontMx;
    std::wstring m_front, m_frontName;       // m_frontMx
    std::atomic<int> m_fgFlags{0};
    id           m_wsObs = nil, m_launchObs = nil, m_quitObs = nil;   // main thread
    std::atomic<int> m_frontGen{0};          // bumped when another app comes to the front (or one quits)
    std::shared_ptr<const AppTable> m_apps;  // tap thread: the main thread replaces it, never changes it
    int          m_appsAsked = -1;           // tap thread: the rules generation a new table was asked for
    SmallCache<pid_t, double, 8> m_pidAsked; // tap thread: processes asked about, and when
    std::unordered_map<pid_t, int> m_appsMain;   // main thread: what the next table holds
    int          m_appsMainGen = -1, m_appsMainDflt = 0;   // main thread
    bool         m_appsMainAny = false;      // main thread
    HoverCache   m_hover;                    // tap thread
    SmallCache<long, pid_t, 32> m_winPid;    // tap thread: window -> owner
    SmallCache<long, pid_t, 32> m_winPidQ;   // m_hoverQ: window -> owner
    dispatch_queue_t  m_hoverQ = nil;        // background refreshes of the window under the pointer
    std::atomic<bool> m_hoverBusy{false};    // one is queued
    std::atomic<double> m_mainH{0.0};        // the main display's height (main thread keeps it)
    bool         m_trusted = false;
};

// ======================================================================= start / stop
// A CFRunLoop on a thread of our own drains no autorelease pool, so anything autoreleased in
// a callback would pile up until the thread ends. Each callback gets its own pool.
static CGEventRef mainTapCb(CGEventTapProxy, CGEventType type, CGEventRef ev, void* ctx) {
    @autoreleasepool { return static_cast<MacEngine*>(ctx)->onMain(type, ev); }
}
static CGEventRef moveTapCb(CGEventTapProxy, CGEventType type, CGEventRef ev, void* ctx) {
    @autoreleasepool { return static_cast<MacEngine*>(ctx)->onMove(type, ev); }
}
static CGEventRef watchTapCb(CGEventTapProxy, CGEventType type, CGEventRef ev, void* ctx) {
    @autoreleasepool { return static_cast<MacEngine*>(ctx)->onWatch(type, ev); }
}
static void hidValueCb(void* ctx, IOReturn, void*, IOHIDValueRef v) { static_cast<MacEngine*>(ctx)->onHidValue(v); }
static void hidDeviceCb(void* ctx, IOReturn, void*, IOHIDDeviceRef) { static_cast<MacEngine*>(ctx)->onHidDevice(); }
static void hidDeviceRemoveCb(void* ctx, IOReturn, void*, IOHIDDeviceRef d) { static_cast<MacEngine*>(ctx)->onHidDeviceRemoved(d); }


// macOS keeps a granted Accessibility entry after the app's signature changes, still
// switched on but no longer matching, so smooly looks allowed in System Settings and isn't.
// Without access, drop smooly's own entry before prompting: the prompt then adds a fresh
// one and turning it on works the first time. Once per launch, only while not allowed.
static void forgetStaleAccessibilityEntry() {
    NSString* bundleId = NSBundle.mainBundle.bundleIdentifier;
    if (!bundleId.length) return;                       // unbundled dev build: no entry by id
    NSTask* t = [NSTask new];
    t.executableURL = [NSURL fileURLWithPath:@"/usr/bin/tccutil"];
    t.arguments = @[ @"reset", @"Accessibility", bundleId ];
    t.standardOutput = NSFileHandle.fileHandleWithNullDevice;
    t.standardError = NSFileHandle.fileHandleWithNullDevice;
    if ([t launchAndReturnError:nil]) [t waitUntilExit];
}

bool MacEngine::start(const EngineEvents& ev, std::wstring* error) {
    if (m_running.load()) return true;
    m_ev = ev;
    // A restart (access re-checked, settings reloaded) starts from no button down: a swallow
    // or capture left from the last run would eat the next click's release or every wheel event.
    m_held = 0; m_swallowUp = 0; m_pauseUp = 0; m_capBtn.store(0);
    for (bool& c : m_chatter) c = false;
    // Prompt once per launch; a retry (the Status page's "Check again") just re-checks.
    static bool prompted = false;
    if (!prompted && !AXIsProcessTrusted()) forgetStaleAccessibilityEntry();
    NSDictionary* opts = @{ (__bridge id)kAXTrustedCheckOptionPrompt : @(!prompted) };
    prompted = true;
    m_trusted = AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts);
    if (!m_trusted) {
        if (error) *error = L"Turn on smooly in System Settings > Privacy & Security > Accessibility. If it is already on, macOS is remembering an older copy: select smooly there, remove it with the minus button, and allow it again.";
        return false;
    }
    const CGEventMask mainMask = CGEventMaskBit(kCGEventScrollWheel)
        | CGEventMaskBit(kCGEventOtherMouseDown) | CGEventMaskBit(kCGEventOtherMouseUp)
        | CGEventMaskBit(kCGEventLeftMouseDown)  | CGEventMaskBit(kCGEventLeftMouseUp)
        | CGEventMaskBit(kCGEventRightMouseDown) | CGEventMaskBit(kCGEventRightMouseUp)
        | CGEventMaskBit(kCGEventFlagsChanged);
    const CGEventMask moveMask = CGEventMaskBit(kCGEventMouseMoved)
        | CGEventMaskBit(kCGEventLeftMouseDragged) | CGEventMaskBit(kCGEventRightMouseDragged)
        | CGEventMaskBit(kCGEventOtherMouseDragged);
    m_tap = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap, kCGEventTapOptionDefault, mainMask, mainTapCb, this);
    m_moveTap = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap, kCGEventTapOptionDefault, moveMask, moveTapCb, this);
    if (!m_tap || !m_moveTap) {
        if (m_tap) { CFMachPortInvalidate(m_tap); CFRelease(m_tap); m_tap = nullptr; }
        if (m_moveTap) { CFMachPortInvalidate(m_moveTap); CFRelease(m_moveTap); m_moveTap = nullptr; }
        if (error) *error = L"macOS refused smooly's event tap. " "Turn on smooly in System Settings > Privacy & Security > Accessibility. If it is already on, macOS is remembering an older copy: select smooly there, remove it with the minus button, and allow it again.";
        return false;
    }
    // Listen only: macOS hands it a copy and sends the event on without waiting for us. If
    // macOS refuses it, the move tap watches glides instead, as it used to.
    m_watchTap = CGEventTapCreate(kCGSessionEventTap, kCGTailAppendEventTap, kCGEventTapOptionListenOnly, moveMask, watchTapCb, this);
    m_src = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, m_tap, 0);
    m_moveSrc = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, m_moveTap, 0);
    m_watchSrc = m_watchTap ? CFMachPortCreateRunLoopSource(kCFAllocatorDefault, m_watchTap, 0) : nullptr;
    CGEventTapEnable(m_moveTap, false);
    if (m_watchTap) CGEventTapEnable(m_watchTap, false);
    m_moveOn = false; m_watchOn.store(false); m_tapSyncQueued.store(false);
    refreshDisplays();
    refreshSysDblClick();
    m_hover = HoverCache{}; m_winPid.clear(); m_pidAsked.clear(); m_appsAsked = -1;
    m_apps = buildApps();   // in place before the tap sees its first event
    m_running.store(true);
    m_startAt = nowMs();
    vsyncThreadStart();

    std::promise<void> ready;
    std::future<void> readyF = ready.get_future();
    // An LSUIElement app with no window open is what App Nap naps: timers coalesced, the
    // process throttled, and the tap thread with it. Held until stop(). Idle system sleep
    // stays allowed; the display link and timers keep their precision.
    m_activity = [[NSProcessInfo processInfo] beginActivityWithOptions:(NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical)
                                                                reason:@"Smoothing scrolling and mouse buttons"];
    m_thread = std::thread([this, &ready]() {
        pthread_setname_np("smooly event tap");
        // Every event the taps see waits for this thread: never queue it behind work that can wait.
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        CFRunLoopRef rl = CFRunLoopGetCurrent();
        CFRetain(rl);
        m_rl.store(rl);
        CFRunLoopAddSource(rl, m_src, kCFRunLoopCommonModes);
        CFRunLoopAddSource(rl, m_moveSrc, kCFRunLoopCommonModes);
        if (m_watchSrc) CFRunLoopAddSource(rl, m_watchSrc, kCFRunLoopCommonModes);
        CGEventTapEnable(m_tap, true);
        m_tapAlive.store(true);
        ready.set_value();
        while (m_running.load()) CFRunLoopRun();
        CFRunLoopRemoveSource(rl, m_src, kCFRunLoopCommonModes);
        CFRunLoopRemoveSource(rl, m_moveSrc, kCFRunLoopCommonModes);
        if (m_watchSrc) CFRunLoopRemoveSource(rl, m_watchSrc, kCFRunLoopCommonModes);
        m_tapAlive.store(false);
    });
    readyF.wait();
    hidStart();   // after the tap thread: an unplugged mouse's buttons are cleaned up there

    NSNotificationCenter* nc = [[NSWorkspace sharedWorkspace] notificationCenter];
    m_wsObs = [nc addObserverForName:NSWorkspaceDidActivateApplicationNotification object:nil
                               queue:[NSOperationQueue mainQueue]
                          usingBlock:^(NSNotification* n) {
        NSRunningApplication* app = n.userInfo[NSWorkspaceApplicationKey];
        m_frontGen++;   // windows changed order: what is under the pointer may have too
        onFront(app);
    }];
    m_launchObs = [nc addObserverForName:NSWorkspaceDidLaunchApplicationNotification object:nil
                                   queue:[NSOperationQueue mainQueue]
                              usingBlock:^(NSNotification* n) { appChanged(n.userInfo[NSWorkspaceApplicationKey], true); }];
    m_quitObs = [nc addObserverForName:NSWorkspaceDidTerminateApplicationNotification object:nil
                                 queue:[NSOperationQueue mainQueue]
                            usingBlock:^(NSNotification* n) {
        m_frontGen++;   // its windows are gone from under the pointer
        appChanged(n.userInfo[NSWorkspaceApplicationKey], false);
    }];
    // Spaces are added and removed in Mission Control, which a Space change follows.
    m_spaceObs = [nc addObserverForName:NSWorkspaceActiveSpaceDidChangeNotification object:nil
                                  queue:[NSOperationQueue mainQueue]
                             usingBlock:^(NSNotification*) { m_spaces.store(countSpaces()); }];
    m_spaces.store(countSpaces());
    (void)dockSwipeReady();   // looks its functions up now, not on the tap thread mid-drag
    refreshFront();
    if (isStartupOn()) writeLaunchAgent();   // keep the path current if the app was moved
    // Say once, in the tray, when another app also rewrites scrolling: the usual reason
    // smooly's scroll settings seem to do nothing.
    const std::wstring others = otherScrollTools();
    if (!others.empty() && m_ev.notify)
        m_ev.notify(others.find(L", ") == std::wstring::npos
            ? others + L" also changes scrolling. Quit it or turn its scrolling off, or the two will fight."
            : others + L" also change scrolling. Quit them or turn their scrolling off, or they will fight.");
    return true;
}

void MacEngine::stop() {
    if (!m_running.exchange(false)) return;
    if (m_wsObs) { [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:m_wsObs]; m_wsObs = nil; }
    if (m_spaceObs) { [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:m_spaceObs]; m_spaceObs = nil; }
    if (m_launchObs) { [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:m_launchObs]; m_launchObs = nil; }
    if (m_quitObs) { [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:m_quitObs]; m_quitObs = nil; }
    hidStop();   // before the tap thread: its callbacks queue work there
    if (CFRunLoopRef rl = m_rl.load()) {   // queued, so it can't be lost if the loop hasn't started running yet
        CFRunLoopPerformBlock(rl, kCFRunLoopDefaultMode, ^{ CFRunLoopStop(CFRunLoopGetCurrent()); });
        CFRunLoopWakeUp(rl);
    }
    if (m_thread.joinable()) m_thread.join();
    CFRunLoopRef oldRl = m_rl.exchange(nullptr);   // released at the end, once the queues are drained
    if (m_tap) { CGEventTapEnable(m_tap, false); CFMachPortInvalidate(m_tap); CFRelease(m_tap); m_tap = nullptr; }
    if (m_moveTap) { CGEventTapEnable(m_moveTap, false); CFMachPortInvalidate(m_moveTap); CFRelease(m_moveTap); m_moveTap = nullptr; }
    if (m_watchTap) { CGEventTapEnable(m_watchTap, false); CFMachPortInvalidate(m_watchTap); CFRelease(m_watchTap); m_watchTap = nullptr; }
    if (m_src) { CFRelease(m_src); m_src = nullptr; }
    if (m_moveSrc) { CFRelease(m_moveSrc); m_moveSrc = nullptr; }
    if (m_watchSrc) { CFRelease(m_watchSrc); m_watchSrc = nullptr; }
    m_watchOn.store(false);
    // Let go of everything: the press, the glide, held keys and buttons, the pointer.
    { std::lock_guard<std::mutex> l(g_mutex); stopAxis(m_axV); stopAxis(m_axH); m_glideWheel = false; m_glideFlags = 0; m_glideWhole = false; m_glideKeep = 0; m_clearAcc = true; m_gestAdd = 0.0;
      m_swAdd = 0.0; m_swMotion = 0; m_swEnd = 0; }
    { std::lock_guard<std::mutex> l(m_mediaMx); m_volSteps.clear(); m_brightSteps.clear(); }
    m_panActive.store(false);
    m_autoOn.store(false); m_precOn.store(false); m_warpDue.store(false);
    m_swAxis = 0;
    m_winMode.store(0); m_winGen++; m_autoClickLatch.store(false); m_autoClickHeld.store(false);
    { std::lock_guard<std::mutex> l(m_pm); m_pBtn.store(0); m_pHasMap = false; m_pendAct = 0; m_pendTxt.clear(); m_pressGen++; }
    m_pendGen++;
    if (m_frozen) freeze(false);
    m_appSwBtn.store(0);
    dispatch_sync(m_actQ, ^{ releaseHeld(); });
    dispatch_sync(m_frameQ, ^{
        stopFrames(false);
        if (m_cv) { CVDisplayLinkRelease(m_cv); m_cv = nullptr; m_cvDisplay.store(0); }
        if (m_gest.active) postGesture(m_gestLive, 0.0, kPhaseEnded, m_gestTo, cursorPos());
        if (m_sw.live) postDockSwipe(m_swLive, m_sw.prog, kPhaseCancelled, 0.0);   // the Dock springs back
        m_sw.reset(); m_swGen++;
        m_gest.reset(); m_out.reset(); m_nv = NotchOut{}; m_nh = NotchOut{};
        m_frameOn.store(false);
    });
    dispatch_async(m_axQ, ^{ axDrop(); });
    vsyncThreadStop();
    if (m_activity) { [[NSProcessInfo processInfo] endActivity:m_activity]; m_activity = nil; }
    dispatch_sync(m_hoverQ, ^{});   // the last queue that may still hold the run loop
    if (oldRl) CFRelease(oldRl);
}

// ======================================================================= taps
CGEventRef MacEngine::onMain(CGEventType type, CGEventRef ev) {
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        if (type == kCGEventTapDisabledByTimeout) m_tapTimeouts++;
        if (m_running.load() && m_tap) {
            CGEventTapEnable(m_tap, true);
            dropUnpluggedButtons();   // a release that passed while the tap was off would leave a press stuck
        }
        return ev;
    }
    if (CGEventGetIntegerValueField(ev, kCGEventSourceUserData) == kTag) return ev;   // our own
    const int mods = modsOf(CGEventGetFlags(ev));
    { const CGPoint lp = CGEventGetLocation(ev); m_ptX.store(lp.x, std::memory_order_relaxed); m_ptY.store(lp.y, std::memory_order_relaxed); }

    if (type == kCGEventFlagsChanged) {
        // A modifier pressed mid-glide (or releasing a Smooth Zoom modifier) stops the glide.
        if (!m_glideWheel.load()) return ev;   // no glide: nothing to stop, no lock
        std::lock_guard<std::mutex> l(g_mutex);
        if (m_glideWheel && ((mods & ~m_glideMods) != 0 || (m_glideKeep && (mods & m_glideKeep) != m_glideKeep)))
            stopGlideLocked();
        return ev;
    }

    int btn = 0; bool down = false;
    switch (type) {
    case kCGEventLeftMouseDown:  btn = 1; down = true; break;
    case kCGEventLeftMouseUp:    btn = 1; break;
    case kCGEventRightMouseDown: btn = 2; down = true; break;
    case kCGEventRightMouseUp:   btn = 2; break;
    case kCGEventOtherMouseDown: case kCGEventOtherMouseUp: {
        int64_t n = CGEventGetIntegerValueField(ev, kCGMouseEventButtonNumber);   // 2 middle, 3 back, 4 forward
        if (n < 2 || n > 4) return ev;                                            // other extra buttons: native
        btn = (int)n + 1; down = type == kCGEventOtherMouseDown;
        break;
    }
    case kCGEventScrollWheel:
        if (int cb = m_capBtn.load()) {   // the wheel turned during a captured press: Click and Scroll
            if (!m_capWheeled.exchange(true) && m_ev.captured) m_ev.captured(m_capCode | kCapScroll);
            return NULL;
        }
        break;
    default: return ev;
    }

    if (btn && !down && btn == m_capBtn.load()) {   // a captured press ends
        m_held &= ~(1u << btn);
        m_swallowUp &= ~(1u << btn);
        m_capBtn.store(0);
        if (m_ev.captured) m_ev.captured(m_capCode | kCapUp);
        updateMoveTap();
        return NULL;
    }
    if (btn) {
        const unsigned bit = 1u << btn;
        if (down) m_held |= bit; else m_held &= ~bit;
        const int with = down ? heldOther(btn) : 0;
        // Capture mode (Buttons page open): the next manageable press is reported, not acted on.
        if (down && (btn >= 3 || mods || with) && capturesAt(ev)) {
            m_swallowUp |= bit;
            m_capCode = btn | (mods << 4) | (with << 8);
            m_capStart = {}; m_capDragged = false; m_capWheeled.store(false); m_capBtn.store(btn);
            if (m_ev.captured) m_ev.captured(m_capCode);
            if (m_ev.seen) m_ev.seen();
            updateMoveTap();
            return NULL;
        }
        if (down && btn >= 3 && m_ev.seen) m_ev.seen();
        // A plain left / right click is never ours: pass it before any lookup. Only the
        // modifier and chord variants (and the release of a press we took) go further.
        if (btn <= 2 && !m_pBtn.load()) {
            if (down && !mods && !with) {   // ...but it stops a wheel glide, like a tap on a trackpad
                if (m_glideWheel.load()) { std::lock_guard<std::mutex> l(g_mutex); if (m_glideWheel) stopGlideLocked(); }
                return ev;
            }
            // A plain release goes straight through, unless this button started Switch apps or
            // a wheel resize (left / right held + wheel): onUp lets go of Command / ends it.
            if (!down && !(m_swallowUp & bit) && btn != m_pauseUp && btn != m_appSwBtn.load()
                && !(m_winMode.load() == 13 && btn == m_winBtn)) return ev;
        }
    }

    // Everything this event reads from the settings, copied under one lock: a wheel notch used
    // to take g_mutex six or seven times, a trackpad event three.
    Config c;
    {
        std::lock_guard<std::mutex> l(g_mutex);
        c.enabled = g_cfg.enabled; c.debounce = g_cfg.debounce;
        if (type == kCGEventScrollWheel) {
            c.tilt = g_cfg.tilt; c.reverse = g_cfg.reverse; c.reverseH = g_cfg.reverseH; c.reverseCS = g_cfg.reverseCS;
            c.scrollOn = g_cfg.scrollOn; c.smoothness = g_cfg.smoothness; c.shiftHoriz = g_cfg.shiftHoriz;
            c.modCtrl = g_cfg.modCtrl; c.modAlt = g_cfg.modAlt; c.modCmd = g_cfg.modCmd;
            c.speedPx = g_cfg.speedPx; c.hspeed = g_cfg.hspeed; c.accelAmt = g_cfg.accelAmt; c.accelRamp = g_cfg.accelRamp;
            c.zoomSpeed = g_cfg.zoomSpeed; c.turbo = g_cfg.turbo; c.precise = g_cfg.precise; c.stopRev = g_cfg.stopRev; c.stopMove = g_cfg.stopMove;
            c.slowPrecise = g_cfg.slowPrecise; c.tpDir = g_cfg.tpDir; c.tpSpeed = g_cfg.tpSpeed; c.tpMods = g_cfg.tpMods;
        }
    }
    const int enabled = c.enabled, debounce = c.debounce;
    // Master switch off: hands off, except a press already in flight gets its release, and
    // a button whose Click is "Pause smooly" can still resume.
    if (!enabled && !m_pBtn.load()) {
        if (btn && down && btn >= 3) {
            bool hit = false;
            { std::lock_guard<std::mutex> l(g_mutex);
              for (auto& m : g_maps) if (m.button == btn && !m.mods && !m.with && m.act[T_CLICK] == ACT_PAUSE) hit = true; }
            if (hit) { m_pauseUp = btn; fire(ACT_PAUSE, 0, L""); return NULL; }
        }
        if (btn && !down && btn == m_pauseUp) { m_pauseUp = 0; return NULL; }
        if (btn && !down && (m_swallowUp & (1u << btn))) { m_swallowUp &= ~(1u << btn); return NULL; }
        return ev;
    }

    const int excl = exclFor(ev);
    if ((excl & 3) == 3 && !(excl & 8) && !m_pBtn.load()) {   // "Ignore everything"
        if (btn && !down && (m_swallowUp & (1u << btn))) { m_swallowUp &= ~(1u << btn); return NULL; }
        return ev;
    }

    if (type == kCGEventScrollWheel) {
        CGEventRef r = onWheel(ev, mods, excl, c);
        updateMoveTap();
        return r;
    }

    // Chatter filter for worn switches: a press right after the same button's release is
    // the contact bouncing. Drop it and its release.
    if (debounce) {
        double now = nowMs();
        if (down && m_upAt[btn] > 0 && now - m_upAt[btn] < kDebounceMs[clampIdx(debounce, 3, 0)]) { m_chatter[btn] = true; return NULL; }
        if (!down) {
            if (m_chatter[btn]) { m_chatter[btn] = false; return NULL; }
            m_upAt[btn] = now;
        }
    }
    CGEventRef r = down ? onDown(btn, mods, ev, excl) : onUp(btn, ev);
    updateMoveTap();
    return r;
}

// The process that owns the window under the pointer: where a wheel or button event goes,
// whichever app is in front. Asked on the spot (windowOwnerAt) only when HoverCache has no
// answer for about this point: the pointer moved, or another app came to the front. An
// answer that is merely old is used while m_hoverQ asks again, so a scroll with the hand
// resting on the mouse never waits for the window server. Tap thread.
pid_t MacEngine::hoverPid(CGEventRef ev) {
    const CGPoint p = CGEventGetLocation(ev);
    const double now = nowMs();
    const int gen = m_frontGen.load();
    if (m_hover.fresh(p.x, p.y, now, gen)) return (pid_t)m_hover.pid;
    if (m_hover.reusable(p.x, p.y, now, gen)) {   // about here, and not new: use it, and past a second ask again
        if (now - m_hover.at >= kHoverStillMs) hoverRefresh(p, gen);
        return (pid_t)m_hover.pid;
    }
    const pid_t pid = windowOwnerAt(p, m_winPid, m_mainH.load());
    m_hover.set(p.x, p.y, now, gen, pid);
    return pid;
}
void MacEngine::hoverRefresh(CGPoint p, int gen) {   // tap thread
    if (m_hoverBusy.exchange(true)) return;
    CFRunLoopRef rl = m_rl.load();
    if (!rl) { m_hoverBusy.store(false); return; }
    CFRetain(rl);   // the answer comes back on this run loop, which may be gone by then
    const double ax = m_hover.x, ay = m_hover.y, h = m_mainH.load();
    dispatch_async(m_hoverQ, ^{
        const pid_t pid = windowOwnerAt(p, m_winPidQ, h);
        m_hoverBusy.store(false);
        CFRunLoopPerformBlock(rl, kCFRunLoopCommonModes, ^{
            // Only onto the answer it refreshes: a lookup on the spot since then is newer.
            if (m_hover.valid && m_hover.gen == gen && m_hover.x == ax && m_hover.y == ay) m_hover.set(p.x, p.y, nowMs(), gen, pid);
        });
        CFRunLoopWakeUp(rl);
        CFRelease(rl);
    });
}

// Apps-list bits for the app an event is going to: 1 scrolling off, 2 buttons off (3 = all),
// 4 whole notches. smooly's own window gets smooth scrolling and buttons like any app (the
// Buttons page's "+" field sees its presses first, in capture mode, before any of this).
// That app is the one under the pointer; the event's target process (the app in front) and
// then the app in front's rules are the fallbacks. With no app rule at all nothing is looked
// up. The flags come from the main thread's table; a process it lacks is asked about there
// and gets the flags of an unlisted app until the answer comes. Tap thread.
int MacEngine::exclFor(CGEventRef ev) {
    const AppTable* t = m_apps.get();
    if (!t) return 0;
    const int gen = rulesGen();
    if (t->gen != gen && m_appsAsked != gen) {   // the Apps list changed and no new table has come yet
        m_appsAsked = gen;
        askMain(^{ publishApps(buildApps()); });
    }
    if (!t->any) return 0;
    const pid_t me = getpid();
    const pid_t pid = (pid_t)rulePid(hoverPid(ev), (long)CGEventGetIntegerValueField(ev, kCGEventTargetUnixProcessID), me);
    if (pid <= 0) return m_fgFlags.load();
    if (pid == me) return 0;
    const auto it = t->flags.find(pid);
    if (it != t->flags.end()) return it->second;
    const double now = nowMs();
    const double* asked = m_pidAsked.find(pid);
    if (!asked || now - *asked > 1000.0) {
        m_pidAsked.put(pid, now);
        askMain(^{ appAsked(pid); });
    }
    return t->dflt;
}

int MacEngine::heldOther(int btn) const {
    int pb = m_pBtn.load(); if (pb && pb != btn) return pb;
    for (int b = 1; b <= 5; b++) if (b != btn && (m_held & (1u << b))) return b;
    return 0;
}

// Pointer motion reaches us only while something needs it:
//   m_moveTap   (filtering: every move waits for us) a captured press, or a managed press
//               whose drags are changed or swallowed: Click + Drag, and a left or right
//               button we took (its drags are retyped)
//   m_watchTap  (listen only: macOS sends the move on without waiting) a wheel glide that
//               moving the mouse should stop
// Called after every event the taps handle, so it reads atomics only: a lock or a window
// server call here would be paid per wheel notch. CGEventTapEnable runs only on a change.
void MacEngine::updateMoveTap() {   // tap thread
    const int pb = m_pBtn.load();
    bool filter = m_capBtn.load() != 0 || (pb && (m_pDragAct.load() != 0 || pb <= 2));
    bool watch = !filter && !pb && m_glideWheel.load();
    if (!m_watchTap) { filter = filter || watch; watch = false; }   // no listening tap: the move tap watches
    if (filter != m_moveOn && m_moveTap) { CGEventTapEnable(m_moveTap, filter); m_moveOn = filter; }
    if (watch != m_watchOn.load() && m_watchTap) { CGEventTapEnable(m_watchTap, watch); m_watchOn.store(watch); }
}
// A glide that ended elsewhere (the frame loop, a click, another app in front) switches the
// watch tap off now, not on the next move. Safe under g_mutex: it only queues a block.
void MacEngine::requestMoveTapSync() {   // any thread
    if (m_tapSyncQueued.exchange(true)) return;
    CFRunLoopRef rl = m_rl.load();
    if (!rl) { m_tapSyncQueued.store(false); return; }
    CFRunLoopPerformBlock(rl, kCFRunLoopCommonModes, ^{ m_tapSyncQueued.store(false); updateMoveTap(); });
    CFRunLoopWakeUp(rl);
}
// "Moving the mouse stops the glide": after kGlideLeavePx of travel (kGlideNudgePx with
// stopMove, read at the notch). The lock is taken once per glide, when it stops.
void MacEngine::glideMoved(int dx, int dy) {   // tap thread
    m_moveSinceNotch += std::abs(dx) + std::abs(dy);
    if (m_moveSinceNotch <= m_glideStopPx) return;
    m_moveSinceNotch = -1e12;   // once per glide
    if (!m_glideWheel.load()) return;
    std::lock_guard<std::mutex> l(g_mutex);
    if (m_glideWheel) stopGlideLocked();
}
CGEventRef MacEngine::onWatch(CGEventType type, CGEventRef ev) {   // tap thread; the event has gone on already
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        if (type == kCGEventTapDisabledByTimeout) m_tapTimeouts++;
        if (m_running.load() && m_watchTap && m_watchOn.load()) CGEventTapEnable(m_watchTap, true);
        return ev;
    }
    if (CGEventGetIntegerValueField(ev, kCGEventSourceUserData) == kTag) return ev;
    { const CGPoint lp = CGEventGetLocation(ev); m_ptX.store(lp.x, std::memory_order_relaxed); m_ptY.store(lp.y, std::memory_order_relaxed); }
    if (!m_glideWheel.load() || m_pBtn.load() || m_capBtn.load()) { updateMoveTap(); return ev; }   // normally off already
    glideMoved((int)CGEventGetIntegerValueField(ev, kCGMouseEventDeltaX), (int)CGEventGetIntegerValueField(ev, kCGMouseEventDeltaY));
    return ev;
}

// Every mode: 6 Precision warps the detached cursor, 11 / 12 go through the Accessibility
// window API on the window queue.
static bool dragSupported(int da) { return da >= 1 && da <= 18; }

void MacEngine::freeze(bool on) {
    if (on == m_frozen) return;
    CGAssociateMouseAndMouseCursorPosition(on ? false : true);
    m_frozen = on;
}

CGEventRef MacEngine::onMove(CGEventType type, CGEventRef ev) {
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        if (type == kCGEventTapDisabledByTimeout) m_tapTimeouts++;
        if (m_running.load() && m_moveTap && m_moveOn) CGEventTapEnable(m_moveTap, true);
        return ev;
    }
    if (CGEventGetIntegerValueField(ev, kCGEventSourceUserData) == kTag) return ev;
    { const CGPoint lp = CGEventGetLocation(ev); m_ptX.store(lp.x, std::memory_order_relaxed); m_ptY.store(lp.y, std::memory_order_relaxed); }
    int dx = (int)CGEventGetIntegerValueField(ev, kCGMouseEventDeltaX);
    int dy = (int)CGEventGetIntegerValueField(ev, kCGMouseEventDeltaY);
    const int pb = m_pBtn.load();

    if (m_capBtn.load()) {   // a captured press that travels far enough is Click and Drag
        if (!m_capDragged && m_capStart.feed(dx, dy, kCapDragPx)) {
            m_capDragged = true;
            if (m_ev.captured) m_ev.captured(m_capCode | kCapDrag);
        }
        return ev;
    }
    if (!pb) {   // the watch tap's job, unless macOS refused it; or a press that just ended
        if (!m_watchTap && m_glideWheel.load()) glideMoved(dx, dy);
        updateMoveTap();   // switches this tap off once nothing needs it
        return ev;
    }
    // The app never saw the managed button go down, so its drags reach it as plain moves.
    if ((type == kCGEventOtherMouseDragged && pb >= 3) || (type == kCGEventLeftMouseDragged && pb == 1)
        || (type == kCGEventRightMouseDragged && pb == 2))
        CGEventSetType(ev, kCGEventMouseMoved);

    const int da = m_pDragAct.load();
    if (!dragSupported(da)) return ev;
    if (!dragLive(m_pScrolled.load(), m_pDragged.load())) return ev;   // this press is a Click and Scroll
    const DragCfg& dc = m_dragCfg;   // taken at the press
    const int zone = dc.zone, gpx = dc.gpx, inv = dc.inv;
    const double pu = dc.pu, dmul = dc.dmul;
    const bool holds = dc.holds, swipeOn = dc.swipeOn;   // gestures let the pointer move unless locked
    m_pressDx += dx; m_pressDy += dy;
    if (da == 7) {   // Gesture (flick): act the moment the direction is clear
        double now = nowMs();
        if (!m_gestArmed && now - m_gestLastT > kGestRearmMs) { m_gestDx = m_gestDy = 0; m_gestArmed = true; }   // flick, pause, flick again
        m_gestLastT = now;
        m_gestDx += dx; m_gestDy += dy;
        if (m_gestArmed && std::hypot((double)m_gestDx, (double)m_gestDy) >= gpx) {
            int a = 0, k = 0; std::wstring t;
            { std::lock_guard<std::mutex> p(m_pm);
              if (m_pHasMap) { int sl = gestSlot(m_pMapSnap, m_gestDx, m_gestDy); a = m_pMapSnap.act[sl]; k = m_pMapSnap.key[sl]; t = m_pMapSnap.txt[sl]; } }
            if (m_flicks.accept(a)) fire(a, k, t);
            m_gestFired = true; m_gestArmed = false;
        }
    }
    if (da == 14) {   // Shapes: record the compacted path, read it on release
        m_trailX += dx; m_trailY += dy;
        m_shapeRec.record(m_trailX, m_trailY);
    }
    if (!m_pDragged.load() && !m_dragStart.feed(dx, dy, zone)) return ev;
    bool first = !m_pDragged.exchange(true);
    if (first && holds) freeze(true);

    if (da == 6) {   // Precision: the cursor is detached and put where the slowed hand is
        if (first) {
            const CGPoint p = CGEventGetLocation(ev);
            CGDirectDisplayID ids[PrecisePointer::kMaxDisplays]; uint32_t n = 0;
            if (CGGetActiveDisplayList(PrecisePointer::kMaxDisplays, ids, &n) != kCGErrorSuccess) n = 0;
            m_prec.nd = (int)n;
            for (uint32_t i = 0; i < n; i++) { const CGRect b = CGDisplayBounds(ids[i]); m_prec.disp[i] = { b.origin.x, b.origin.y, b.size.width, b.size.height }; }
            m_prec.begin(p.x, p.y);
            freeze(true);
            m_precOn.store(true);
        }
        // The fractional deltas where there are any: whole ones lose what acceleration made of a slow hand.
        double fx = CGEventGetDoubleValueField(ev, kCGMouseEventDeltaX), fy = CGEventGetDoubleValueField(ev, kCGMouseEventDeltaY);
        if (fx == 0.0 && fy == 0.0) { fx = dx; fy = dy; }
        m_prec.move(fx, fy, kPrecisionFactor);
        CGEventSetLocation(ev, CGPointMake(m_prec.x, m_prec.y));   // apps see where the cursor is going
        m_warpX.store(m_prec.x); m_warpY.store(m_prec.y); m_warpDue.store(true);
        kick();   // the frame loop warps, once a frame
        return ev;
    }
    if (da == 11 || da == 12) {   // Move / Resize window: the window follows the hand from the press
        if (first) winStart(da, m_pressAt);
        m_winTx.store(m_pressDx); m_winTy.store(m_pressDy);
        kick();
        return ev;
    }
    if ((da == 3 || da == 4 || da == 15) && first) {   // Spaces / Mission Control: a trackpad swipe, when it can be
        m_swAxis = 0; m_swSign = 1.0;
        if (swipeOn && dockSwipeReady()) {
            m_swAxis = da == 3 ? kSwipeH : da == 4 ? kSwipeV : std::abs(m_pressDx) >= std::abs(m_pressDy) ? kSwipeH : kSwipeV;
            if (da == 4 && inv * m_pressDy > 0) m_swSign = -1.0;   // Mission Control opens whichever way the hand goes
            // The travel it took to start the drag counts: the Space starts moving where the hand did.
            queueSwipe(m_swAxis, m_swAxis == kSwipeH ? inv * m_pressDx : -inv * m_swSign * m_pressDy);
            return holds ? NULL : ev;
        }
    }
    if (m_swAxis) {   // hand right = the Spaces slide right; hand up = Mission Control
        queueSwipe(m_swAxis, m_swAxis == kSwipeH ? inv * dx : -inv * m_swSign * dy);
        return holds ? NULL : ev;
    }

    int mode = da;
    if (da == 18) {   // Scroll & Navigate: lock the direction first
        const bool decided = m_lock.feed(dx, dy);
        if (m_lock.mode == DragLock::Scroll) {
            mode = 1;
            if (decided) { dx = (int)m_lock.bx; dy = (int)m_lock.by; first = true; }   // pay the travel it took to decide
        } else {
            if (int sw = m_lock.swipeStep(decided ? 0 : dx, kNavPx * dmul, inv)) fire(sw > 0 ? 4 : 5, 0, L"");   // hand right = back, like a trackpad swipe
            return NULL;
        }
    }

    switch (mode) {
    case 1: case 2: {   // pan: content follows the hand (Scroll freezes the pointer, Grab lets it travel)
        m_panActive.store(true);
        double uv = inv * dy * pu, uh = inv * dx * pu;   // drag down = content down; drag right = content right
        double t = nowMs();
        if (first) m_dragVel.begin(t);
        else       m_dragVel.feed(uh, uv, t);
        { std::lock_guard<std::mutex> l(g_mutex);
          if (first) { stopAxis(m_axV); stopAxis(m_axH); m_clearAcc = true; }   // grabbing again catches a coast
          m_glideWheel = false; m_glideFlags = 0; m_glideWhole = false; m_glideKeep = 0;
          queueScroll(m_axV, uv, kInertiaCap, kDragGlideMs);
          queueScroll(m_axH, uh, kInertiaCap, kDragGlideMs); }
        kick();
        return mode == 2 ? ev : NULL;
    }
    case 3: {   // switch desktop
        m_dragAccX += inv * dx;
        const int dp = (int)(kDeskPx * dmul);
        if (m_dragAccX >= dp) { fire(23, 0, L""); m_dragAccX = 0; }
        else if (m_dragAccX <= -dp) { fire(22, 0, L""); m_dragAccX = 0; }
        break;
    }
    case 4: if (first) fire(20, 0, L""); break;   // Mission Control
    case 15: {   // Spaces & Mission Control
        m_dragAccX += inv * dx; m_dragAccY += inv * dy;
        const int dp = (int)(kDeskPx * dmul);
        if (m_dragAccX >= dp) { fire(22, 0, L""); m_dragAccX = 0; m_dragAccY = 0; }        // push right: the Space to the left
        else if (m_dragAccX <= -dp) { fire(23, 0, L""); m_dragAccX = 0; m_dragAccY = 0; }
        else if (!m_gestFired && std::abs(m_dragAccY) >= dp * 0.6 && std::abs(m_dragAccY) > 2 * std::abs(m_dragAccX)) {
            fire(m_dragAccY < 0 ? 20 : ACT_APPWINDOWS, 0, L"");                         // up: Mission Control · down: App Exposé
            m_gestFired = true; m_dragAccY = 0;
        }
        break;
    }
    case 5: {   // navigate: swipe right = forward
        m_dragAccX += inv * dx;
        const int np = (int)(kNavPx * dmul);
        if (m_dragAccX >= np) { fire(5, 0, L""); m_dragAccX = 0; }
        else if (m_dragAccX <= -np) { fire(4, 0, L""); m_dragAccX = 0; }
        break;
    }
    case 8: {   // Autoscroll: the offset from the anchor sets the speed (the frame loop applies it)
        int ox = m_autoX.load() + inv * dx, oy = m_autoY.load() + inv * dy;
        ox = ox > 400 ? 400 : ox < -400 ? -400 : ox;
        oy = oy > 400 ? 400 : oy < -400 ? -400 : oy;
        m_autoX.store(ox); m_autoY.store(oy);
        if (first) {
            { std::lock_guard<std::mutex> l(g_mutex); m_glideWheel = false; m_glideFlags = 0; m_glideWhole = false; m_glideKeep = 0; }
            m_autoOn.store(true);
        }
        if (autoMoving(true, ox, oy)) kick();   // stay parked while resting in the dead zone
        break;
    }
    case 9: case 10: case 17: {   // Zoom / Volume: travel in steps, up (or right) = more
        if (da == 17) m_dragAccY += inv * dx;   // Zoom sideways: right = in
        else          m_dragAccY -= inv * dy;
        const int unit = da == 10 ? kVolumePx : kZoomDragPx;
        int n = 0;
        while (m_dragAccY >= unit)  { m_dragAccY -= unit; n++; }
        while (m_dragAccY <= -unit) { m_dragAccY += unit; n--; }
        if (n) {
            if (da == 10) queueMediaSteps(false, n);   // coalesced & paced: never drops KeyUp or floods actQ
            else {
                for (int i = 0; i < std::abs(n) && i < 10; i++)
                    fire(n > 0 ? 37 : 38, 0, L"");
            }
        }
        break;
    }
    case 16:   // Pinch zoom: the hand's vertical travel is the pinch, up = closer
        m_gestPress = true;
        if (dy) queueGesture(kGestMagnify, -inv * dy * kPinchPerPx, kGestHeld);
        break;
    case 13:   // Rotate: sideways travel turns the content, right = clockwise
        m_gestPress = true;
        if (dx) queueGesture(kGestRotate, -inv * dx * kRotateDegPerPx, kGestHeld);
        break;
    default: break;   // 7 / 14 work above
    }
    return holds ? NULL : ev;
}

// ======================================================================= wheel
bool MacEngine::tiltDue(int dir, int action) {   // a held tilt autorepeats like a held key
    double now = nowMs();
    bool fresh = dir != m_tiltDir || now - m_tiltLastAt > kTiltGapMs;
    m_tiltLastAt = now;
    if (!fresh && (mediaToggle(action) || now < m_tiltNextAt)) return false;
    m_tiltDir = dir;
    m_tiltNextAt = now + (fresh ? 2 * kTiltRepeatMs : kTiltRepeatMs);
    return true;
}

void MacEngine::queueScroll(ScrollAxis& ax, double dist, double cap, double rOverride, const Curve* c) {
    Curve cv = rOverride > 0.0 ? Curve{ rOverride, kDragPanA, kDragPanB, kDragPanVs }
             : c ? *c : curveFor(g_cfg.smoothness, g_cfg.glide / 100.0);
    planScroll(ax, dist, cap, cv);
}

// Adds to the pinch (magnification) or rotation (degrees, counterclockwise) the frame loop
// is easing out. Changing kind mid-gesture drops what the old one still owed.
void MacEngine::queueGesture(int kind, double amount, int hold) {
    {
        std::lock_guard<std::mutex> l(g_mutex);
        if (kind != m_gestKind) { m_gestKind = kind; m_gestAdd = 0.0; }
        m_gestAdd += amount;
        m_gestHold = hold;
    }
    kick();
}
void MacEngine::endGesture(bool mutexHeld) {
    if (mutexHeld) m_gestHold = kGestLetGo;
    else { std::lock_guard<std::mutex> l(g_mutex); m_gestHold = kGestLetGo; }
    kick();   // a frame sends the Ended
}

// ---- Dock swipes: the tap thread adds travel, the frame loop sends it (frameStep)
void MacEngine::queueSwipe(int motion, double px) {   // tap thread
    { std::lock_guard<std::mutex> l(g_mutex); m_swMotion = motion; m_swAdd += px; }
    kick();
}
// Move Between Spaces on the wheel (Click and Scroll): each notch slides the Spaces most of
// the way, as a trackpad swipe does, and a short pause lets go: past half way, the move
// finishes. Quick notches in a row stay one swipe, which stops at one Space.
static const double kWheelSwipeShare  = 0.6;    // of a Space per notch (past half: one notch moves one Space)
static const double kWheelSwipeIdleMs = 140.0;  // pause after the last notch that ends the swipe
void MacEngine::wheelSwipe(int ds, CGPoint at) {   // tap thread
    CGDirectDisplayID d = CGMainDisplayID(); uint32_t n = 0;
    CGGetDisplaysWithPoint(at, 1, &d, &n);
    const double w = CGDisplayBounds(n ? d : CGMainDisplayID()).size.width;
    double dmul; { std::lock_guard<std::mutex> l(g_mutex); dmul = deskMulOf(g_cfg); }
    queueSwipe(kSwipeH, ds * (w + kSwipeGapPx) * dmul * kWheelSwipeShare);   // wheel up = the Space to the left
    const unsigned gen = ++m_wheelSwGen;
    auto alive = m_alive;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(kWheelSwipeIdleMs * NSEC_PER_MSEC)), m_actQ, ^{
        if (alive->load() && gen == m_wheelSwGen.load() && !m_swAxis) endSwipe(false);
    });
}

// Desktop & Launchpad on the wheel: up opens Launchpad (Apps), down shows the desktop, and
// turning back closes what is open first, like a trackpad's thumb-and-three-fingers pinch.
// One step per turn: notches the same way within 300 ms are the same turn.
void MacEngine::wheelDeskLaunch(int ds) {   // tap thread
    const double now = nowMs();
    const bool sameTurn = ds == m_dlLastDir && now - m_dlLastAt < 300.0;
    m_dlLastAt = now; m_dlLastDir = ds;
    if (sameTurn) return;
    bool launch;
    if (ds > 0) { launch = m_dlState != -1; m_dlState = m_dlState == -1 ? 0 : m_dlState == 1 ? 0 : 1; }
    else        { launch = m_dlState == 1;  m_dlState = m_dlState == 1 ? 0 : m_dlState == -1 ? 0 : -1; }
    if (launch) dispatch_async(m_actQ, ^{ dockNotify(CFSTR("com.apple.launchpad.toggle"), nullptr); });
    else fire(21, 0, L"");   // Show desktop (a toggle)
}

void MacEngine::endSwipe(bool cancel, bool mutexHeld) {   // tap thread
    if (mutexHeld) { if (m_swMotion) m_swEnd = cancel ? 2 : 1; }
    else { std::lock_guard<std::mutex> l(g_mutex); if (m_swMotion) m_swEnd = cancel ? 2 : 1; }
    kick();   // a frame sends the Ended / Cancelled
}
// The swipe's last event. Up to macOS 26 a busy Dock could miss it and leave the Space half
// way; a trackpad's driver sends it again, so this does too, once, 200 ms on. (Untested on
// macOS 27, which takes the gesture differently, so not there.)
void MacEngine::finishSwipe(bool cancel, double now) {   // frameQ
    const double v = m_sw.velocity(now);
    const bool done = !cancel && swipeCompletes(m_sw.prog, v, m_swUnit);
    const double out = m_sw.prog == 0.0 ? 0.0 : swipeExitVelocity(m_sw.prog, v, done);
    const int motion = m_swLive, phase = done ? kPhaseEnded : kPhaseCancelled;
    const double prog = m_sw.prog;
    postDockSwipe(motion, prog, phase, out);
    m_sw.reset();
    const unsigned gen = ++m_swGen;
    auto alive = m_alive;
    if (!atLeastMac27())
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC), m_frameQ, ^{
            if (alive->load() && gen == m_swGen && !m_sw.live) postDockSwipe(motion, prog, phase, out);
        });
    // A Space may have been added since the last count; the next swipe gets a fresh one.
    dispatch_async(dispatch_get_main_queue(), ^{ if (alive->load() && m_running.load()) m_spaces.store(countSpaces()); });
}

// ---- Move / Resize window
void MacEngine::winStart(int mode, CGPoint at) {   // tap thread
    if (m_winMode.load()) winEnd();
    const unsigned gen = ++m_winGen;
    m_winTx.store(0); m_winTy.store(0); m_winSteps.store(0);
    m_winMode.store(mode);
    dispatch_async(m_axQ, ^{
        axDrop();
        if (gen != m_winGen.load()) return;   // over before it was found
        m_axWin = axWindowAt(at);             // once per drag: it, where it is and how big
        if (m_axWin && !axRect(m_axWin, &m_axStart)) axDrop();
        if (!m_axWin) return;
        m_axCur = m_axStart;
        CGDirectDisplayID d = CGMainDisplayID(); uint32_t n = 0;
        CGGetDisplaysWithPoint(CGPointMake(m_axStart.x + m_axStart.w * 0.5, m_axStart.y + m_axStart.h * 0.5), 1, &d, &n);
        if (n == 0) d = CGMainDisplayID();
        const CGRect b = CGDisplayBounds(d);
        m_axMaxW = b.size.width; m_axMaxH = b.size.height;
    });
}
// One update: the drag's travel since the press, or `steps` wheel notches (13). m_axQ.
static void axApply(AXUIElementRef w, int mode, int tx, int ty, int steps, const PxRect& start, PxRect& cur, double maxW, double maxH) {
    if (mode == 11) { axSetPos(w, start.x + tx, start.y + ty); return; }
    if (mode == 12) { const PxRect r = winDragRect(start, 12, tx, ty); axSetSize(w, r.w, r.h); return; }
    if (!steps) return;
    PxRect r = winStepRect(cur, steps, maxW, maxH);
    axSetSize(w, r.w, r.h);
    PxRect got;   // an app can refuse a size (a minimum, a fixed width): centre what it took
    if (axRect(w, &got)) { r.w = got.w; r.h = got.h; }
    r.x = cur.x + (cur.w - r.w) * 0.5; r.y = cur.y + (cur.h - r.h) * 0.5;
    axSetPos(w, r.x, r.y);
    cur = r;
}
void MacEngine::winEnd() {   // tap thread
    const int mode = m_winMode.exchange(0);
    const int tx = m_winTx.load(), ty = m_winTy.load(), steps = m_winSteps.exchange(0);
    ++m_winGen;   // an update still in flight drops out; this one lands the last of the travel
    dispatch_async(m_axQ, ^{
        if (m_axWin) axApply(m_axWin, mode, tx, ty, steps, m_axStart, m_axCur, m_axMaxW, m_axMaxH);
        axDrop();
    });
}
void MacEngine::axDrop() {   // m_axQ
    if (m_axWin) { CFRelease(m_axWin); m_axWin = nullptr; }
}
// Once a frame: the newest travel goes to the window queue, unless an update is still in
// flight (a busy app), in which case a later frame sends whatever is newest by then.
bool MacEngine::winFrame() {   // frameQ
    const int mode = m_winMode.load();
    if (!mode) return false;
    const unsigned gen = m_winGen.load();
    if (gen != m_winSentGen) { m_winSentGen = gen; m_winSentX = m_winSentY = 0; }
    int tx = 0, ty = 0, steps = 0;
    if (mode == 13) { if (!(steps = m_winSteps.load())) return m_axBusy.load(); }
    else {
        tx = m_winTx.load(); ty = m_winTy.load();
        if (tx == m_winSentX && ty == m_winSentY) return m_axBusy.load();
    }
    if (m_axBusy.exchange(true)) return true;
    if (mode == 13) m_winSteps -= steps;
    else { m_winSentX = tx; m_winSentY = ty; }
    dispatch_async(m_axQ, ^{   // queued ahead of the drag's winEnd, so still its window
        if (m_axWin) axApply(m_axWin, mode, tx, ty, steps, m_axStart, m_axCur, m_axMaxW, m_axMaxH);
        m_axBusy.store(false);
    });
    return true;
}

CGEventRef MacEngine::onTrackpad(CGEventRef ev, int mods, int excl, int64_t phase, const Config& c) {
    if (excl & 1) return ev;   // the app opted out of smooly's scrolling
    const bool began = phase == 1 /* Began */ || phase == 128 /* MayBegin */;
    if (began) { m_tpInverted = -1; m_tp.reset(); }   // a new gesture, maybe from another device: read its direction again
    const bool ctrl = mods & 1, alt = mods & 4, cmd = mods & 8;
    // The usual case, 120 times a second while two fingers move: own direction, 100 %, and no
    // modifier with an action held. Nothing to change.
    if (c.tpDir == 0 && c.tpSpeed == 100 && (!c.tpMods || !(ctrl || alt || cmd))) return ev;
    const int modAct = c.tpMods ? (ctrl ? c.modCtrl : alt ? c.modAlt : cmd ? c.modCmd : 0) : 0;
    // A modifier with no action here (or Page by page) keeps the system's meaning:
    // Control + trackpad scroll is macOS's own zoom, for one.
    if ((ctrl || alt || cmd) && (modAct == 0 || modAct == 4)) return ev;

    bool flip = false;
    if (c.tpDir != 0 && modAct != 5) {   // zoom keeps its own sense, as with the wheel
        if (m_tpInverted < 0) {   // AppKit is the only reader of it: one NSEvent per gesture, not per event
            NSEvent* ne = [NSEvent eventWithCGEvent:ev];
            m_tpInverted = ne.isDirectionInvertedFromDevice ? 1 : 0;
        }
        flip = trackpadFlip(c.tpDir, m_tpInverted == 1);
    }
    double scale = c.tpSpeed / 100.0;
    if (modAct == 5) scale *= c.zoomSpeed / 100.0;
    if (modAct == 1) scale *= c.turbo / 10.0;
    else if (modAct == 2) scale *= c.precise / 100.0;
    const bool swap = modAct == 3;
    if (!flip && scale == 1.0 && !swap && modAct != 5) return ev;

    TrackpadIn in;
    in.fy = CGEventGetDoubleValueField(ev, kCGScrollWheelEventFixedPtDeltaAxis1);
    in.fx = CGEventGetDoubleValueField(ev, kCGScrollWheelEventFixedPtDeltaAxis2);
    in.ly = (long)CGEventGetIntegerValueField(ev, kCGScrollWheelEventDeltaAxis1);
    in.lx = (long)CGEventGetIntegerValueField(ev, kCGScrollWheelEventDeltaAxis2);
    in.py = (long)CGEventGetIntegerValueField(ev, kCGScrollWheelEventPointDeltaAxis1);
    in.px = (long)CGEventGetIntegerValueField(ev, kCGScrollWheelEventPointDeltaAxis2);
    const TrackpadOut o = m_tp.apply(in, flip, scale, swap);
    // Line deltas first: setting one also overwrites that axis's fixed-point delta.
    CGEventSetIntegerValueField(ev, kCGScrollWheelEventDeltaAxis1, o.ly);
    CGEventSetIntegerValueField(ev, kCGScrollWheelEventDeltaAxis2, o.lx);
    CGEventSetDoubleValueField(ev, kCGScrollWheelEventFixedPtDeltaAxis1, o.fy);
    CGEventSetDoubleValueField(ev, kCGScrollWheelEventFixedPtDeltaAxis2, o.fx);
    CGEventSetIntegerValueField(ev, kCGScrollWheelEventPointDeltaAxis1, o.py);
    CGEventSetIntegerValueField(ev, kCGScrollWheelEventPointDeltaAxis2, o.px);
    if (modAct != 0) {
        // The action replaces the modifier: apps must not also read Control / Option.
        CGEventFlags f = CGEventGetFlags(ev) & ~(kCGEventFlagMaskControl | kCGEventFlagMaskAlternate | kCGEventFlagMaskCommand);
        if (modAct == 5) f |= kCGEventFlagMaskCommand;   // Smooth zoom is Command + scroll on macOS
        CGEventSetFlags(ev, f);
    }
    return ev;
}

// Flip a scroll event's direction in place, on every field apps read.
static void flipScroll(CGEventRef ev, bool v, bool h) {
    auto flipI = [ev](CGEventField f) { CGEventSetIntegerValueField(ev, f, -CGEventGetIntegerValueField(ev, f)); };
    auto flipD = [ev](CGEventField f) { CGEventSetDoubleValueField(ev, f, -CGEventGetDoubleValueField(ev, f)); };
    if (v) { flipI(kCGScrollWheelEventDeltaAxis1); flipD(kCGScrollWheelEventFixedPtDeltaAxis1); flipI(kCGScrollWheelEventPointDeltaAxis1); }
    if (h) { flipI(kCGScrollWheelEventDeltaAxis2); flipD(kCGScrollWheelEventFixedPtDeltaAxis2); flipI(kCGScrollWheelEventPointDeltaAxis2); }
}

CGEventRef MacEngine::onWheel(CGEventRef ev, int mods, int excl, const Config& c) {
    if (excl & 8) return ev;   // smooly's own window scrolls natively
    // Trackpads and Magic Mice send phased gestures: already smooth, so never re-timed.
    // smooly reshapes each event instead: the trackpad's own direction and speed, and the
    // Control / Option + scroll actions.
    const int64_t phase = CGEventGetIntegerValueField(ev, kCGScrollWheelEventScrollPhase);
    const int64_t momentum = CGEventGetIntegerValueField(ev, kCGScrollWheelEventMomentumPhase);
    if (phase != 0 || momentum != 0) return onTrackpad(ev, mods, excl, phase, c);
    // Continuous but unphased: a mouse whose wheel (free-spin, or its maker's software)
    // already sends smooth pixels, or another scroll tool in front of smooly. smooly doesn't
    // smooth it twice, but Reverse still applies, so the setting works on every mouse.
    if (CGEventGetIntegerValueField(ev, kCGScrollWheelEventIsContinuous) != 0) {
        if (excl & 1) return ev;
        const bool rv = c.reverse != 0, rh = c.reverseH != 0;
        const bool mod = mods & (1 | 4 | 8);   // Control / Option / Command + scroll keep the app's meaning
        if ((rv && !mod) || rh) flipScroll(ev, rv && !mod && !(mods & 2), rh);
        return ev;
    }
    int64_t d1 = CGEventGetIntegerValueField(ev, kCGScrollWheelEventDeltaAxis1);
    int64_t d2 = CGEventGetIntegerValueField(ev, kCGScrollWheelEventDeltaAxis2);
    if (!d1 && !d2) {   // a hi-res wheel's fraction of a line
        d1 = sgn(CGEventGetDoubleValueField(ev, kCGScrollWheelEventFixedPtDeltaAxis1));
        d2 = sgn(CGEventGetDoubleValueField(ev, kCGScrollWheelEventFixedPtDeltaAxis2));
        if (!d1 && !d2) return ev;
    }
    const bool ctrl = mods & 1, shift = mods & 2, alt = mods & 4, cmd = mods & 8;
    bool horizWheel = d1 == 0;
    // One event = one notch. macOS already accelerates the line count of a fast spin, so only
    // the sign is used; smooly's own acceleration applies.
    const int sv = horizWheel ? sgn((double)d2) : sgn((double)d1);   // +1 up (axis 1) / left (axis 2)
    // macOS moves Shift + wheel onto axis 2 by itself: undo that, smooly decides below.
    bool shifted = false;
    if (horizWheel && shift) { horizWheel = false; shifted = true; }
    m_moveSinceNotch = 0.0;

    if (horizWheel) {   // tilt: the live tester / capture box sees it like a button
        int tb = sv > 0 ? 6 : 7;
        double now = nowMs();
        if (tb != m_seenCode || now - m_seenAt > 120.0) {
            m_seenCode = tb; m_seenAt = now;
            if (capturesAt(ev) && m_ev.captured) { m_ev.captured(tb | (mods << 4)); if (m_ev.seen) m_ev.seen(); return NULL; }
            if (m_ev.seen) m_ev.seen();
        } else if (capturesAt(ev)) return NULL;
    }

    // Click + Scroll: the active managed press, or a held left / right with a scroll variant.
    BtnMap sMap; bool sHasMap = false;
    int sa = 0, sbtn = 0;
    const int rcs = c.reverseCS;
    if (m_pBtn.load() || (m_held & 6)) {   // nothing held: no Click + Scroll, no lock
        std::lock_guard<std::mutex> l(g_mutex);
        if (int pb = m_pBtn.load()) {
            std::lock_guard<std::mutex> p(m_pm);
            if (m_pHasMap) { sMap = m_pMapSnap; sHasMap = true; sa = sMap.scroll; sbtn = pb; }
        } else {
            int pb2 = (m_held & 2) ? 1 : (m_held & 4) ? 2 : 0;
            if (pb2) {
                if (const BtnMap* m = mapAt(pickBtn(pb2, mods, heldOther(pb2)))) { sMap = *m; sHasMap = true; sa = sMap.scroll; sbtn = pb2; }
            }
        }
    }
    if (!horizWheel && sa != 0) {
        m_pScrolled.store(true);
        int ds = rcs ? -sv : sv;   // +1 = wheel up
        if (sa == 1 || sa == 3 || sa == 14) {
            std::lock_guard<std::mutex> l(g_mutex);
            m_glideWheel = false; m_glideFlags = 0; m_glideWhole = false; m_glideKeep = 0;
            if (sa == 1) {   // horizontal: wheel up = left
                double st = stepPxOf(g_cfg) * hMulOf(g_cfg);
                queueScroll(m_axH, ds * st, st * kMaxNotchStack);
            } else {         // fast scroll (3) / precise scroll (14): the snappiest curve for fine placement
                int dir = g_cfg.reverse ? -ds : ds;
                double st = stepPxOf(g_cfg) * (sa == 3 ? (double)kSwiftMul : g_cfg.precise / 100.0);
                Curve pc = curveFor(1, 1.0);
                queueScroll(m_axV, dir * st, st * kMaxNotchStack, 0.0, sa == 3 ? nullptr : &pc);
            }
        }
        if (sa == 1 || sa == 3 || sa == 14) kick();
        else if (sa == 15) wheelDeskLaunch(ds);                           // Desktop & Launchpad
        else if (sa == 12) { m_gestPress = true; queueGesture(kGestMagnify, ds * kPinchPerNotch * c.zoomSpeed / 100.0, kGestWheel); }      // pinch: wheel up = closer
        else if (sa == 11) { m_gestPress = true; queueGesture(kGestRotate, ds * kRotateDegPerNotch, kGestWheel); }   // wheel down turns clockwise
        else if (sa == 13) {                                              // resize the window under the pointer: wheel up = bigger
            if (m_winMode.load() != 13) {
                m_winBtn = m_pBtn.load() ? m_pBtn.load() : (m_held & 2) ? 1 : 2;
                winStart(13, CGEventGetLocation(ev));
            }
            m_winSteps += ds;
            kick();
        }
        else if (sa == 2) fire(ds > 0 ? 37 : 38, 0, L"");                 // zoom in / out
        else if (sa == 4) queueMediaSteps(false, ds);                     // volume (coalesced & paced)
        else if (sa == 5) fire(ds > 0 ? kActPrevTab : kActNextTab, 0, L"");   // wheel up = previous tab
        else if (sa == 6) {                                               // wheel up = the Space to the left
            bool swipeOn; { std::lock_guard<std::mutex> l(g_mutex); swipeOn = g_cfg.trackpadSwipe != 0; }
            if (swipeOn && dockSwipeReady() && !m_swAxis) wheelSwipe(ds, CGEventGetLocation(ev));  // slides, as a trackpad swipe does
            else fire(ds > 0 ? 22 : 23, 0, L"");
        }
        else if (sa == 7) queueMediaSteps(true, ds);                      // brightness (coalesced & paced)
        else if (sa == 8) {                                               // app switcher: Cmd held until the initiating button is let go
            m_appSwBtn.store(sbtn);
            bool next = ds < 0;
            dispatch_async(m_actQ, ^{
                if (!m_appSwCmd) { s_heldFlags |= kCGEventFlagMaskCommand; postKey(mk::Command, true, 0); m_appSwCmd = true; }
                postKey(mk::Tab, true, next ? 0 : kCGEventFlagMaskShift);
                postKey(mk::Tab, false, next ? 0 : kCGEventFlagMaskShift);
            });
        }
        else if (sa == 9) fire(ds > 0 ? 34 : 35, 0, L"");                 // undo / redo
        else if (sa == 10 && sHasMap) {                                   // custom up / down actions (snapshotted)
            int sl = ds > 0 ? T_SUP : T_SDN;
            if (sMap.act[sl]) fire(sMap.act[sl], sMap.key[sl], sMap.txt[sl]);
        }
        return NULL;
    }

    if (horizWheel && !(excl & 2)) {   // a tilt registered on the Buttons page
        int tb = sv > 0 ? 6 : 7;       // axis 2 positive = tilt left
        int a = 0, k = 0; std::wstring t;
        { std::lock_guard<std::mutex> l(g_mutex);
          if (const BtnMap* m = mapAt(pickBtn(tb, mods, 0))) { a = m->act[T_CLICK]; k = m->key[T_CLICK]; t = m->txt[T_CLICK]; } }
        if (a) { if (tiltDue(tb == 7 ? 1 : -1, a)) fire(a, k, t); return NULL; }
    }

    m_glideStopPx = c.stopMove ? kGlideNudgePx : kGlideLeavePx;

    if (horizWheel && c.tilt >= 1) {   // tilt wheel used as buttons
        if (c.tilt == 1 || (excl & 3)) return ev;
        int dir = sv > 0 ? -1 : 1;     // +1 = right
        if (c.reverseH) dir = -dir;
        if (tiltDue(dir)) {
            int act = 0;
            switch (c.tilt) {
            case 2: act = dir > 0 ? 5 : 4; break;
            case 3: act = dir > 0 ? kActNextTab : kActPrevTab; break;
            case 4: act = dir > 0 ? 23 : 22; break;
            case 5: act = dir > 0 ? 14 : 15; break;
            }
            if (act) fire(act, 0, L"");
        }
        return NULL;
    }
    if (excl & 1) return ev;   // the app opted out of smooth scrolling

    if (!c.scrollOn || c.smoothness == 0) {
        // Smoothing off still honours Reverse: flip the notch in place.
        bool flip = horizWheel ? c.reverseH != 0 : (c.reverse != 0 && !(ctrl || alt || cmd) && !shifted);
        if (flip) flipScroll(ev, true, true);
        return ev;
    }

    // Keyboard modifiers: Control -> modCtrl, Option -> modAlt, Command -> modCmd. "Native"
    // keeps the app's own meaning, unsmoothed (Command + wheel zooms in some apps).
    const int modAct = ctrl ? c.modCtrl : alt ? c.modAlt : cmd ? c.modCmd : 0;
    if (modAct == 0 && (ctrl || alt || cmd)) return ev;
    if (shifted && c.shiftHoriz == 0 && modAct == 0) return ev;   // Shift + wheel left to macOS

    if (modAct == 4 && !horizWheel) {   // Page by page
        int n = c.reverse ? -sv : sv;
        fire(n > 0 ? 47 : 48, 0, L"");
        return NULL;
    }

    // Shift + wheel (either mode) goes out as a real horizontal scroll with Shift taken off
    // the event: continuous scroll events are not flipped by apps the way notches are.
    const bool shiftH = shift && !horizWheel && c.shiftHoriz >= 1 && modAct == 0;
    const bool toHoriz = horizWheel || modAct == 3 || shiftH;
    const double hMul = toHoriz ? hMulOf(c) : 1.0;
    const double now = nowMs();
    double& last = toHoriz ? m_lastH : m_lastV;
    WheelAccel& burst = toHoriz ? m_burstH : m_burstV;
    double interval = last > 0 ? now - last : 1e9;
    last = now;
    double boost = wheelBoost(burst, interval, 1.0, c.accelAmt / 10.0);

    int dir;
    if (horizWheel)       { dir = sv; if (c.reverseH) dir = -dir; }
    else if (toHoriz)       dir = sv;           // wheel down = right (axis 2 negative), like the apps' own flip
    else if (modAct == 5)   dir = sv;           // zoom never follows Reverse
    else                  { dir = sv; if (c.reverse) dir = -dir; }

    double unit = stepPxOf(c) * boost * hMul;
    if (modAct == 5) unit *= c.zoomSpeed / 100.0;
    const bool slow = slowNotch(c.slowPrecise, modAct, interval);   // "Precision": a slow, deliberate turn
    if (modAct == 1)      unit *= c.turbo / 10.0;
    else if (modAct == 2 || slow) unit *= c.precise / 100.0;
    const double cap = unit * kMaxNotchStack;

    // A notch against a running glide stops it, like a finger on a trackpad.
    if (m_stopDir && (sv != m_stopDir || now - m_stopAt > 250.0 || m_stopAcc >= 120)) m_stopDir = 0;
    if (m_stopDir) { m_stopAcc += 120; return NULL; }
    {
        std::lock_guard<std::mutex> l(g_mutex);   // the check and the queueing under one lock
        if (c.stopRev) {
            const ScrollAxis& ax = toHoriz ? m_axH : m_axV;
            if (m_glideWheel && std::fabs(ax.rem) > unit * 0.25 && ((ax.rem > 0.0) != (dir > 0))) {
                stopGlideLocked();
                m_stopDir = sv; m_stopAt = now; m_stopAcc = 120;
                return NULL;
            }
        }
        Curve pc = curveFor(1, 1.0);   // Precise: the snappiest curve, no long tail
        queueScroll(toHoriz ? m_axH : m_axV, dir * unit, cap, 0.0, (modAct == 2 || slow) ? &pc : nullptr);
        m_glideWheel = true;
        m_glideMods = mods;
        // The glide's events carry no modifiers (so Control or Option can't zoom the app),
        // except Smooth zoom, which is Command + scroll on macOS.
        m_glideFlags = modAct == 5 ? kCGEventFlagMaskCommand : 0;
        m_glideKeep = modAct == 5 ? (mods & (1 | 4 | 8)) : 0;
        m_glideWhole = (excl & 4) != 0;
    }
    kick();
    return NULL;   // swallow the notch
}

// ======================================================================= buttons
void MacEngine::stopGlideLocked() {   // caller holds g_mutex
    if (!m_glideWheel && (m_panActive.load() || m_autoOn.load())) return;
    stopAxis(m_axV); stopAxis(m_axH);
    m_glideWheel = false; m_glideFlags = 0; m_glideWhole = false; m_glideKeep = 0;
    m_clearAcc = true;
    if (m_watchOn.load()) requestMoveTapSync();
}

void MacEngine::flushPendingClick() {   // tap thread
    m_pendGen++;
    int pa = 0, pk = 0; std::wstring pt;
    {
        std::lock_guard<std::mutex> p(m_pm);
        pa = m_pendAct; pk = m_pendKey; pt = std::move(m_pendTxt);
        m_pendAct = 0; m_pendKey = 0; m_pendTxt.clear();
    }
    m_lastClickBtn = 0; m_lastClickMods = 0; m_lastClickWith = 0; m_clickLevel = 0;
    if (pa) fire(pa, pk, pt);
}

void MacEngine::queueMediaSteps(bool bright, int n) {
    if (!n) return;
    bool start = false;
    {
        std::lock_guard<std::mutex> l(m_mediaMx);
        CoalescedSteps& q = bright ? m_brightSteps : m_volSteps;
        bool& draining = bright ? m_brightDraining : m_volDraining;
        q.add(n);
        if (!draining) { draining = true; start = true; }
    }
    if (start) {
        auto alive = m_alive;
        dispatch_async(m_mediaQ, ^{ if (alive->load()) drainMediaSteps(bright); });
    }
}

void MacEngine::drainMediaSteps(bool bright) {   // m_mediaQ
    for (;;) {
        int step = 0;
        {
            std::lock_guard<std::mutex> l(m_mediaMx);
            CoalescedSteps& q = bright ? m_brightSteps : m_volSteps;
            bool& draining = bright ? m_brightDraining : m_volDraining;
            if (!m_running.load()) { q.clear(); draining = false; return; }
            step = q.takeOne();
            if (!step) { draining = false; return; }
        }
        mediaKey(bright ? (step > 0 ? nx::BrightnessUp : nx::BrightnessDown)
                        : (step > 0 ? nx::SoundUp : nx::SoundDown));
        // Brief pacing after KeyUp so consecutive steps never coalesce into a stuck repeat.
        std::this_thread::sleep_for(std::chrono::milliseconds(6));
    }
}

void MacEngine::dropPressEffects(bool mutexHeld) {   // tap thread: end what the active press holds, fire nothing
    m_autoOn.store(false);
    m_autoClickHeld.store(false);
    m_precOn.store(false);
    m_panActive.store(false);
    m_shapeRec.clear();
    { std::lock_guard<std::mutex> l(m_mediaMx); m_volSteps.clear(); m_brightSteps.clear(); }
    const int pb = m_pBtn.load();
    const bool dropAppSw = pb && m_appSwBtn.load() == pb;
    if (dropAppSw) m_appSwBtn.store(0);
    if (m_frozen) freeze(false);
    if (m_swAxis) { m_swAxis = 0; endSwipe(true, mutexHeld); }
    if (m_winMode.load()) winEnd();
    if (m_gestPress) { m_gestPress = false; endGesture(mutexHeld); }
    dispatch_async(m_actQ, ^{
        if (m_holdHeldBtn) { mouseBtn(m_holdHeldBtn, false); m_holdHeldBtn = 0; }
        if (m_modHeldAct) { holdMod(m_modHeldAct, false); m_modHeldAct = 0; }
        if (dropAppSw && m_appSwCmd) { s_heldFlags &= ~(uint64_t)kCGEventFlagMaskCommand; postKey(mk::Command, false, 0); m_appSwCmd = false; }
        autoClickUpdate();
    });
}

CGEventRef MacEngine::onDown(int btn, int mods, CGEventRef ev, int excl) {
    if (btn <= 2 && m_glideWheel.load()) {   // a click stops a wheel glide dead, the way a tap stops a trackpad fling
        std::lock_guard<std::mutex> l(g_mutex);
        if (m_glideWheel) stopGlideLocked();
    }
    if (excl & 2) return ev;   // the app opted out of button remaps (or it is smooly's window)
    const int with = heldOther(btn);
    bool managed = false, pressFire = false, needFlush = false;
    int pa = 0, pk = 0, holdAct = 0, holdMs = 0, da = 0; std::wstring pt;
    {
        std::lock_guard<std::mutex> l(g_mutex);
        int mi = pickBtn(btn, mods, with);
        const BtnMap* m = mapAt(mi);
        bool needs = m && (m->act[T_CLICK] || m->act[T_DBL] || m->act[T_TRI] || m->act[T_HOLD]
                           || m->act[T_REL] || m->drag || m->scroll);
        // The held half of a chord (Back in "Back + Forward") keeps its click until it is let
        // go, so a chord doesn't also go back. Left and right always stay native.
        if (!needs && btn >= 3 && !with)
            for (const BtnMap& o : g_maps) if (o.with == btn) { needs = true; break; }
        static const BtnMap kNoActions;
        if (needs && !m) m = &kNoActions;
        if (needs) {
            const uint64_t curGen = m_settingsGen.load();
            {
                std::lock_guard<std::mutex> p(m_pm);
                if (m_pendAct && (btn != m_lastClickBtn || m->mods != m_lastClickMods || m->with != m_lastClickWith || curGen != m_lastClickGen))
                    needFlush = true;
            }
            // A press already in progress is taken over: its effects end now and its
            // release is swallowed, since its down never reached the app either.
            if (int old = m_pBtn.load()) { if (old != btn) m_swallowUp |= 1u << old; dropPressEffects(true); }   // g_mutex is held here
            da = dragSupported(m->drag) ? m->drag : 0;
            m_dragCfg = { dragPxOf(g_cfg), gestPxOf(g_cfg), g_cfg.invertDrag ? -1 : 1,
                          kDragPanUnits * stepPxOf(g_cfg) / 150.0, deskMulOf(g_cfg),
                          dragHoldsPointer(da, g_cfg.lockPointer), g_cfg.trackpadSwipe != 0 };
            holdAct = m->act[T_HOLD];
            holdMs = holdMsFor(m);
            {
                std::lock_guard<std::mutex> p(m_pm);
                m_pBtn.store(btn); m_pressGen++; m_pMapSnap = *m; m_pHasMap = true; m_pGen = curGen; m_pDownAt = nowMs();
                m_pHoldFired = false; m_pPressFired = false;
                m_pHoldAct = holdAct; m_pHoldKey = m->key[T_HOLD]; m_pHoldTxt = m->txt[T_HOLD];
                m_pHoldMs = holdMs; m_pHoldRep = repeatHold(m->act[T_HOLD], m->rep);
            }
            m_pScrolled.store(false); m_pDragged.store(false); m_pDragAct.store(da);
            managed = true;
            // Fire on the press when nothing else this button can become.
            pressFire = m->act[T_CLICK] != 0 && !m->act[T_DBL] && !m->act[T_TRI] && !m->act[T_HOLD]
                        && !m->act[T_REL] && !m->drag && !m->scroll;
            if (pressFire) { pa = m->act[T_CLICK]; pk = m->key[T_CLICK]; pt = m->txt[T_CLICK]; }
        }
    }
    if (needFlush) flushPendingClick();
    if (!managed) {
        if ((btn == 4 || btn == 5) && navByKeys(frontApp())) {   // Default Back / Forward
            m_swallowUp |= 1u << btn;
            fire(btn == 4 ? kActRawBack : kActRawFwd, 0, L"");
            return NULL;
        }
        return ev;
    }
    if (pressFire) {
        { std::lock_guard<std::mutex> p(m_pm); m_pPressFired = true; }
        if (actIsModifier(pa)) dispatch_async(m_actQ, ^{ holdMod(pa, true); m_modHeldAct = pa; });   // held until release
        else if (pa == ACT_AUTOCLICK) { m_autoClickHeld.store(true); dispatch_async(m_actQ, ^{ autoClickUpdate(); }); }
        else fire(pa, pk, pt);
        return NULL;   // the release is swallowed too
    }
    m_dragStart = {}; m_dragAccX = m_dragAccY = 0; m_lock.reset();
    m_pressDx = m_pressDy = 0; m_pressAt = CGEventGetLocation(ev); m_swAxis = 0;
    m_gestDx = m_gestDy = 0; m_flicks = {}; m_gestFired = false; m_gestArmed = true; m_gestLastT = nowMs();
    m_trailX = m_trailY = 0;
    m_shapeRec.clear(); if (da == 14) m_shapeRec.begin();
    m_autoX.store(0); m_autoY.store(0); m_wheelAcc = 0;
    if (holdAct) {   // time the Hold gesture
        unsigned gen; { std::lock_guard<std::mutex> p(m_pm); gen = m_pressGen; }
        after(holdMs, ^{ holdFire(gen); });
    }
    return NULL;   // swallow; click / hold / scroll / drag is decided later
}

CGEventRef MacEngine::onUp(int btn, CGEventRef ev) {
    if (btn && m_appSwBtn.load() == btn) {   // only the initiating button commits Switch apps
        m_appSwBtn.store(0);
        dispatch_async(m_actQ, ^{ if (m_appSwCmd) { s_heldFlags &= ~(uint64_t)kCGEventFlagMaskCommand; postKey(mk::Command, false, 0); m_appSwCmd = false; } });
    }
    if (m_winMode.load() == 13 && btn == m_winBtn) winEnd();   // a wheel resize ends with its button
    if (m_swallowUp & (1u << btn)) { m_swallowUp &= ~(1u << btn); return NULL; }
    if (m_pBtn.load() != btn) return ev;

    BtnMap snap; bool hasMap = false; uint64_t gen = 0;
    double downAt; bool holdFired, pressFired; int holdMs;
    {
        std::lock_guard<std::mutex> p(m_pm);
        m_pBtn.store(0); m_pressGen++;
        snap = m_pMapSnap; hasMap = m_pHasMap; m_pHasMap = false; gen = m_pGen;
        downAt = m_pDownAt; holdFired = m_pHoldFired; pressFired = m_pPressFired; holdMs = m_pHoldMs;
        m_pPressFired = false;
    }
    const BtnMap* m = hasMap ? &snap : nullptr;
    const int da = m_pDragAct.exchange(0);
    m_panActive.store(false);
    bool dragged = m_pDragged.load(); const bool scrolled = m_pScrolled.load();
    if (m_gestPress) { m_gestPress = false; endGesture(); }   // a pinch or rotation ends with its button
    m_precOn.store(false);
    if (m_frozen) freeze(false);   // Precision: the cursor stays where the slowed hand took it
    if (m_swAxis) { m_swAxis = 0; endSwipe(false); }           // a swipe finishes or springs back
    if (m_winMode.load()) winEnd();
    m_autoOn.store(false);
    m_autoClickHeld.store(false);
    dispatch_async(m_actQ, ^{
        if (m_holdHeldBtn) { mouseBtn(m_holdHeldBtn, false); m_holdHeldBtn = 0; }
        if (m_modHeldAct) { holdMod(m_modHeldAct, false); m_modHeldAct = 0; }
        autoClickUpdate();
    });   // a modifier / button / auto-click held by this press (Switch apps released above only for its owner)
    if (pressFired) return NULL;
    if (da == 7) {   // Gesture: a flick already fired mid-drag means no click...
        if (m_gestFired) return NULL;
        dragged = false;   // ...but a wobble too short to flick is still a click
    }
    if (da == 14 && dragged) {                 // Shapes: read what was drawn
        int a = 0, k = 0; std::wstring t;
        if (m && !m_shapeRec.overflow) {
            m_shapeRec.record(m_trailX, m_trailY, true);
            if (!m_shapeRec.overflow) {
                int gpx; { std::lock_guard<std::mutex> l(g_mutex); gpx = gestPxOf(g_cfg); }
                ShapeHit h = readShape(m_shapeRec.pts, gpx);
                int sl = -1;
                if (h.n == 1) sl = gestSlot(*m, h.dx, h.dy);
                else if (h.shape >= 0 && m->act[T_SH0 + h.shape]) sl = T_SH0 + h.shape;
                if (sl >= 0) { a = m->act[sl]; k = m->key[sl]; t = m->txt[sl]; }
            }
        }
        m_shapeRec.clear();
        if (a > 0) fire(a, k, t);
        return NULL;
    }
    // Coast only if the hand was still moving at release.
    if (dragged && (da == 1 || da == 2 || (da == 18 && m_lock.mode == DragLock::Scroll)) && m_dragVel.movingAt(nowMs(), 40.0)) {
        bool go;
        { std::lock_guard<std::mutex> l(g_mutex);
          go = planInertia(m_axV, m_dragVel.vy, kInertiaCap, kInertiaMinVel);
          go = planInertia(m_axH, m_dragVel.vx, kInertiaCap, kInertiaMinVel) || go;
          if (go) { m_glideWheel = true; m_glideMods = 0; m_glideFlags = 0; m_glideWhole = false; m_glideKeep = 0; } }
        if (go) kick();
    }
    int act[4] = {}, cmb[4] = {}; std::wstring txt[4];
    static const int slot[4] = { T_CLICK, T_DBL, T_TRI, T_REL };
    for (int i = 0; i < 4; i++) if (m) { act[i] = m->act[slot[i]]; cmb[i] = m->key[slot[i]]; txt[i] = m->txt[slot[i]]; }
    if (!act[0]) act[0] = nativeClick(btn);
    int dms; { std::lock_guard<std::mutex> l(g_mutex); dms = dblMsFor(m); }
    const double now = nowMs();
    if (act[3] && !scrolled && !dragged && now - downAt >= holdMs) { fire(act[3], cmb[3], txt[3]); return NULL; }   // release after hold
    if (scrolled || holdFired || dragged) return NULL;   // consumed
    // A press from an older settings generation cannot start or join a new profile's click cycle.
    if (gen != m_settingsGen.load()) {
        flushPendingClick();
        fire(act[0], cmb[0], txt[0]);
        return NULL;
    }
    // Click cycle: presses within the double-click window raise the level, capped by the
    // highest level this button has mapped; at the cap act now, below it wait the window out.
    const int curMods = m ? m->mods : 0;
    const int curWith = m ? m->with : 0;
    const int maxLevel = act[2] ? 3 : act[1] ? 2 : 1;
    const bool sameSeq = (btn == m_lastClickBtn && curMods == m_lastClickMods && curWith == m_lastClickWith
                          && gen == m_lastClickGen && now - m_lastClickAt <= dms);
    if (sameSeq) {
        if (m_clickLevel < maxLevel) m_clickLevel++;
    } else {
        flushPendingClick();
        m_clickLevel = 1;
    }
    m_lastClickBtn = btn; m_lastClickMods = curMods; m_lastClickWith = curWith; m_lastClickGen = gen; m_lastClickAt = now;
    int lvl = m_clickLevel < 1 ? 1 : m_clickLevel > 3 ? 3 : m_clickLevel;
    int a = act[lvl - 1], k = cmb[lvl - 1]; std::wstring t = txt[lvl - 1];
    unsigned g = ++m_pendGen;   // supersedes a pending lower level
    if (lvl >= maxLevel) {
        m_lastClickBtn = 0; m_lastClickMods = 0; m_lastClickWith = 0; m_clickLevel = 0;
        { std::lock_guard<std::mutex> p(m_pm); m_pendAct = 0; m_pendKey = 0; m_pendTxt.clear(); }
        fire(a, k, t);
    } else {
        { std::lock_guard<std::mutex> p(m_pm); m_pendAct = a; m_pendKey = k; m_pendTxt = t; }
        after(dms, ^{
            int pa = 0, pk = 0; std::wstring pt;
            {
                std::lock_guard<std::mutex> p(m_pm);
                if (m_pendGen.load() != g || !m_pendAct) return;
                pa = m_pendAct; pk = m_pendKey; pt = std::move(m_pendTxt);
                m_pendAct = 0; m_pendKey = 0; m_pendTxt.clear();
            }
            perform(pa, pk, pt);
        });
    }
    return NULL;
}

// ======================================================================= actions
void MacEngine::fire(int a, int k, const std::wstring& t) {
    std::wstring tt = t;
    auto alive = m_alive;
    dispatch_async(m_actQ, ^{ if (alive->load()) perform(a, k, tt); });
}
// Run `b` on the action queue after `ms`, unless the engine is gone by then.
void MacEngine::after(double ms, dispatch_block_t b) {
    auto alive = m_alive;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(ms * NSEC_PER_MSEC)), m_actQ, ^{ if (alive->load()) b(); });
}

void MacEngine::holdFire(unsigned gen) {   // actQ
    int ha, hk; std::wstring ht; bool rep;
    {
        std::lock_guard<std::mutex> p(m_pm);
        if (!m_pBtn.load() || gen != m_pressGen || m_pHoldFired || m_pScrolled.load() || m_pDragged.load()) return;
        m_pHoldFired = true;
        ha = m_pHoldAct; hk = m_pHoldKey; ht = m_pHoldTxt; rep = m_pHoldRep;
    }
    if (!ha) return;
    if (isMouseBtnAction(ha)) {   // press and hold until the release
        int b = ha == 1 ? 2 : ha == kActRawBack ? 3 : 4;
        mouseBtn(b, true); m_holdHeldBtn = b;
    }
    else if (actIsModifier(ha)) { holdMod(ha, true); m_modHeldAct = ha; }
    else if (ha == ACT_AUTOCLICK) { m_autoClickHeld.store(true); autoClickUpdate(); }
    else {
        perform(ha, hk, ht);
        if (rep) after(kHoldRepeatMs * 3, ^{ holdRepeat(gen); });
    }
}
void MacEngine::holdRepeat(unsigned gen) {   // actQ: "Repeat while held"
    int ha, hk; std::wstring ht;
    {
        std::lock_guard<std::mutex> p(m_pm);
        if (!m_pBtn.load() || gen != m_pressGen || m_pScrolled.load() || m_pDragged.load()) return;
        ha = m_pHoldAct; hk = m_pHoldKey; ht = m_pHoldTxt;
    }
    perform(ha, hk, ht);
    after(kHoldRepeatMs, ^{ holdRepeat(gen); });
}
void MacEngine::releaseHeld() {   // actQ
    if (m_holdHeldBtn) { mouseBtn(m_holdHeldBtn, false); m_holdHeldBtn = 0; }
    if (m_modHeldAct) { holdMod(m_modHeldAct, false); m_modHeldAct = 0; }
    if (m_appSwCmd) { s_heldFlags &= ~(uint64_t)kCGEventFlagMaskCommand; postKey(mk::Command, false, 0); m_appSwCmd = false; }
    autoClickUpdate();
}
void MacEngine::holdMod(int a, bool down) {   // actQ: Hold Ctrl / Shift / Alt / Win = Control / Shift / Option / Command
    static const int keys[4] = { mk::Control, mk::Shift, mk::Option, mk::Command };
    static const CGEventFlags fl[4] = { kCGEventFlagMaskControl, kCGEventFlagMaskShift, kCGEventFlagMaskAlternate, kCGEventFlagMaskCommand };
    int i = a - ACT_HOLD_CTRL;
    if (i < 0 || i > 3) return;
    if (down) s_heldFlags |= (uint64_t)fl[i]; else s_heldFlags &= ~(uint64_t)fl[i];
    postKey(keys[i], down, 0);   // postKey adds the held flags
}
void MacEngine::autoClickUpdate() {   // actQ: left clicks at the chosen rate while held or latched
    bool want = m_autoClickHeld.load() || m_autoClickLatch.load();
    if (want && !m_acTimer) {
        int hz; { std::lock_guard<std::mutex> l(g_mutex); hz = kAutoClickHz[clampIdx(g_cfg.autoClickHz, 4, 1)]; }
        m_acTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, m_actQ);
        uint64_t iv = NSEC_PER_SEC / (uint64_t)hz;
        dispatch_source_set_timer(m_acTimer, dispatch_time(DISPATCH_TIME_NOW, 0), iv, iv / 10);
        dispatch_source_set_event_handler(m_acTimer, ^{
            if (m_autoClickHeld.load() || m_autoClickLatch.load()) mouseClick(0);
            else autoClickUpdate();
        });
        dispatch_resume(m_acTimer);
    } else if (!want && m_acTimer) {
        dispatch_source_cancel(m_acTimer);
        m_acTimer = nil;
    }
}

void MacEngine::togglePause() {
    // The engine changed a setting itself: serialise under the lock, write without it.
    auto ps = std::make_shared<PendingSave>();
    bool on;
    {
        std::lock_guard<std::mutex> l(g_mutex);
        g_cfg.enabled = g_cfg.enabled ? 0 : 1;
        on = g_cfg.enabled != 0;
        if (!on) { stopAxis(m_axV); stopAxis(m_axH); m_glideWheel = false; }
        *ps = BuildSave();
    }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ WriteSave(*ps); });
    if (m_ev.settingsChangedByEngine) m_ev.settingsChangedByEngine();
}

// A button's native click, replayed: quick repeats carry the click count of a real double click.
void MacEngine::replayClick(int b) {   // actQ
    const CGPoint p = cursorPos();
    mouseClick(b, m_replayClicks.next(b, nowMs(), p.x, p.y, [NSEvent doubleClickInterval] * 1000.0));
}
void MacEngine::perform(int a, int k, const std::wstring& t) {   // actQ
    switch (a) {
    case 0: case 6: return;                                          // Default (nothing to replay) / None
    case 1: replayClick(2); return;                                  // Middle click
    case 4: chord(8, mk::LeftBracket); return;                       // Back = Cmd+[
    case 5: chord(8, mk::RightBracket); return;                      // Forward = Cmd+]
    case kActRawBack: if (navByKeys(frontApp())) chord(8, mk::LeftBracket); else replayClick(3); return;   // the back button's own click, replayed
    case kActRawFwd:  if (navByKeys(frontApp())) chord(8, mk::RightBracket); else replayClick(4); return;
    case ACT_NATIVE_LEFT:  replayClick(0); return;
    case ACT_NATIVE_RIGHT: replayClick(1); return;
    case ACT_SHORTCUT: {                                             // packed (mods<<8)|vk, Windows VK and mods
        if (!k) return;
        int vk = k & 0xFF, m = (k >> 8) & 0xF;                       // 1 Ctrl 2 Shift 4 Alt 8 Win -> Control Shift Option Command
        tapMac(m, winVkToMac(vk));
        return;
    }
    case ACT_TEXT:  typeText(t); return;
    case ACT_OPEN:  openTarget(t); return;
    case ACT_RUN:   runCommand(t); return;
    case ACT_MACRO: runMacro(t); return;
    case ACT_PAUSE: togglePause(); return;
    case ACT_STOPSCROLL: { std::lock_guard<std::mutex> l(g_mutex); stopAxis(m_axV); stopAxis(m_axH); m_glideWheel = false; m_glideFlags = 0; m_glideWhole = false; m_glideKeep = 0; m_clearAcc = true; return; }
    case ACT_AUTOCLICK: m_autoClickLatch.store(!m_autoClickLatch.load()); autoClickUpdate(); return;
    }
    if (actIsModifier(a)) { holdMod(a, true); holdMod(a, false); return; }   // a tap (Double / Triple)
    performSystem(a);
}

// Mission Control / Show desktop. Ctrl+Up and F11 only work while those keyboard shortcuts are
// on (and F11 is a media key on most Mac keyboards), so ask the Dock directly, as the Mission
// Control app does. If that private entry point ever goes away, run the Mission Control app
// itself (argument 1 = show desktop, 2 = app windows).
static void dockNotify(CFStringRef note, const char* appArg) {
    using SendFn = void (*)(CFStringRef, int);
    static SendFn send = [] {
        void* h = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_LAZY);
        void* f = dlsym(RTLD_DEFAULT, "CoreDockSendNotification");
        if (!f && h) f = dlsym(h, "CoreDockSendNotification");
        if (!f) { void* d = dlopen("/System/Library/Frameworks/ApplicationServices.framework/ApplicationServices", RTLD_LAZY);
                  if (d) f = dlsym(d, "CoreDockSendNotification"); }
        return reinterpret_cast<SendFn>(f);
    }();
    if (send) { send(note, 0); return; }
    const char* path = "/System/Applications/Mission Control.app/Contents/MacOS/Mission Control";
    char* argv[] = { const_cast<char*>(path), const_cast<char*>(appArg), nullptr };   // appArg null = no argument
    pid_t pid = 0;
    if (posix_spawn(&pid, path, nullptr, nullptr, argv, *_NSGetEnviron()) == 0)
        std::thread([pid] { int st; waitpid(pid, &st, 0); }).detach();
}

void MacEngine::performSystem(int a) {   // actQ
    switch (a) {
    case 2:  chord(8, mk::C); break;                     // Copy
    case 3:  chord(8, mk::V); break;                     // Paste
    case 14: mediaKey(nx::SoundUp); break;
    case 15: mediaKey(nx::SoundDown); break;
    case 16: mediaKey(nx::Mute); break;
    case 17: mediaKey(nx::Play); break;
    case 18: mediaKey(nx::Next); break;
    case 19: mediaKey(nx::Previous); break;
    case 20: dockNotify(CFSTR("com.apple.expose.awake"), nullptr); break;        // Mission Control
    case 21: dockNotify(CFSTR("com.apple.showdesktop.awake"), "1"); break;    // Show desktop
    case ACT_LOOKUP:   // Quick Look in Finder (Space), Look Up anywhere else (Ctrl+Cmd+D)
        if (frontApp() == L"com.apple.finder") chord(0, mk::Space); else chord(8 | 1, mk::D);
        break;
    case ACT_SMARTZOOM: { const CGPoint p = cursorPos(); postGesture(kGestSmartZoom, 0.0, 0, windowUnderPointer(p), p); break; }   // one event, no phase
    case ACT_APPWINDOWS: dockNotify(CFSTR("com.apple.expose.front.awake"), "2"); break;   // App Exposé
    case 22: chord(1, mk::LeftArrow); break;             // Space to the left (Ctrl+Left)
    case 23: chord(1, mk::RightArrow); break;            // Space to the right (Ctrl+Right)
    case 24: chord(8, mk::Tab); break;                   // Cmd+Tab tapped once = the last app
    case 25: chord(8, mk::W); break;                     // Close tab
    case 26: chord(8 | 2, mk::T); break;                 // Reopen closed tab
    case 27: chord(8, mk::T); break;                     // New tab
    case 28: chord(8, mk::R); break;                     // Refresh
    case 29: chord(8, mk::M); break;                     // Minimize
    case 30: chord(8 | 1, mk::F); break;                 // Maximize / restore = full screen (Ctrl+Cmd+F)
    case 31: chord(8 | 2, mk::N4); break;                // Screenshot of a selection (Cmd+Shift+4)
    case 32: chord(8 | 1, mk::Q); break;                 // Lock screen (Ctrl+Cmd+Q)
    case 33: chord(8, mk::X); break;                     // Cut
    case 34: chord(8, mk::Z); break;                     // Undo
    case 35: chord(8 | 2, mk::Z); break;                 // Redo
    case 36: chord(8, mk::A); break;                     // Select all
    case 37: chord(8, mk::Equal); break;                 // Zoom in (Cmd+=)
    case 38: chord(8, mk::Minus); break;                 // Zoom out (Cmd+-)
    case 39: chord(8, mk::W); break;                     // Close window
    case 40: break;                                      // Clipboard history: macOS has none
    case 41: chord(8 | 1, mk::Space); break;             // Emoji & symbols (Ctrl+Cmd+Space)
    case 42: case 43: case 44: break;                    // Snap / next monitor: no shortcut before macOS 15
    case 45: chord(8, mk::Space); break;                 // Start menu = Spotlight
    case 46: break;                                      // Notification Center: no default shortcut
    case 47: chord(0, mk::PageUp); break;
    case 48: chord(0, mk::PageDown); break;
    case 49: chord(0, mk::Home); break;
    case 50: chord(0, mk::End); break;
    case 51: chord(0, mk::UpArrow); break;
    case 52: chord(0, mk::DownArrow); break;
    case 53: chord(0, mk::LeftArrow); break;
    case 54: chord(0, mk::RightArrow); break;
    case ACT_SPEEDCYCLE: case ACT_FIND: case ACT_PRECISION: break;   // pointer speed / cursor size are not ours on macOS
    case ACT_MICMUTE: case ACT_AUDIOOUT: break;          // needs CoreAudio device control: not offered
    case ACT_BRIGHTUP: mediaKey(nx::BrightnessUp); break;   // built-in / Apple displays only
    case ACT_BRIGHTDN: mediaKey(nx::BrightnessDown); break;
    case kActNextTab: chord(1, mk::Tab); break;          // Ctrl+Tab
    case kActPrevTab: chord(1 | 2, mk::Tab); break;      // Ctrl+Shift+Tab
    }
}

// ======================================================================= frames
// A glide goes out one frame per refresh of the display the pointer is on, each frame at a
// fixed point between two vsyncs (FramePacer in mac_logic.h says where and why). The vsyncs
// come from that display's link:
//   macOS 14+      a CADisplayLink per screen, made on the main thread, kept paused, and
//                  resumed for the length of a glide. Asked for the screen's top rate, so a
//                  variable-refresh panel stays there while the page moves.
//   macOS 12, 13   a CVDisplayLink, started and stopped per glide. Its first callback takes
//                  5 to 13 ms and its timestamps wander by half a millisecond, so it is second.
//   neither        the dispatch timer below, at the display's nominal rate, not locked to it.
// The rate is worked out per display on the main thread when the screens change
// (refreshDisplays): a ProMotion panel's display mode says 0 Hz, NSScreen says 120.
// SMOOLY_FRAME_SOURCE=cv / timer picks the second or third by hand (to compare, and the only
// way to run them on a newer macOS).
//
// Threads: every frame runs on frameQ, which owns all frame state. A link's callback (the
// vsync thread, or CoreVideo's) never waits for anything: it hands the vsync's time to
// frameQ and returns, and drops the vsync if the last one is still on its way. So frameQ
// can stop a link (CVDisplayLinkStop waits for a running callback) without a deadlock.
// frameQ arms a one-shot timer for the slot; the frame runs when it fires. The same timer,
// armed further out, is the watchdog: a link that goes quiet mid-glide (its screen went
// away or to sleep) hands the rest of the glide to the dispatch timer.
// The slow way, for a display refreshDisplays hasn't seen yet: window server calls.
static double refreshHzSlow(CGDirectDisplayID* display) {
    CGPoint p = cursorPos();
    CGDirectDisplayID d = CGMainDisplayID(); uint32_t n = 0;
    CGGetDisplaysWithPoint(p, 1, &d, &n);
    if (n == 0) d = CGMainDisplayID();
    double hz = 0.0;
    if (CGDisplayModeRef m = CGDisplayCopyDisplayMode(d)) { hz = CGDisplayModeGetRefreshRate(m); CGDisplayModeRelease(m); }
    if (hz < 1.0) hz = 60.0;   // built-in panels report 0
    *display = d;
    return hz < 60.0 ? 60.0 : hz > 240.0 ? 240.0 : hz;
}
void MacEngine::refreshDisplays() {   // main thread
    std::vector<DisplayRate> rs;
    @autoreleasepool {
        for (NSScreen* sc in [NSScreen screens]) {
            NSNumber* n = sc.deviceDescription[@"NSScreenNumber"];
            if (!n) continue;
            DisplayRate r;
            r.id = n.unsignedIntValue;
            const CGRect b = CGDisplayBounds(r.id);
            r.b = PxRect{ b.origin.x, b.origin.y, b.size.width, b.size.height };
            double modeHz = 0.0;
            if (CGDisplayModeRef m = CGDisplayCopyDisplayMode(r.id)) { modeHz = CGDisplayModeGetRefreshRate(m); CGDisplayModeRelease(m); }   // Copy: released here
            r.hz = screenHz((double)sc.maximumFramesPerSecond, modeHz);   // macOS 12+
            rs.push_back(r);
        }
    }
    m_mainH.store(CGDisplayBounds(CGMainDisplayID()).size.height);
    std::lock_guard<std::mutex> l(m_linkMx);
    m_rates = std::move(rs);
}
// The display the pointer is on (where the taps last saw it) and its rate.
double MacEngine::refreshHz(CGDirectDisplayID* display) {   // frameQ
    double x = m_ptX.load(std::memory_order_relaxed), y = m_ptY.load(std::memory_order_relaxed);
    if (x < -1e8) { const CGPoint p = cursorPos(); x = p.x; y = p.y; }
    {
        std::lock_guard<std::mutex> l(m_linkMx);
        if (const DisplayRate* r = displayAt(m_rates, x, y)) { *display = r->id; return r->hz; }
    }
    return refreshHzSlow(display);
}
static int frameSourcePref() {   // 0 = the best there is, else a kSrc value forced by hand
    static const int v = [] {
        const char* e = getenv("SMOOLY_FRAME_SOURCE");
        return !e ? 0 : !strcmp(e, "timer") ? 3 : !strcmp(e, "cv") ? 2 : 0;
    }();
    return v;
}

void MacEngine::kick() {
    if (!m_frameOn.exchange(true)) dispatch_async(m_frameQ, ^{ startFrames(); });
}
void MacEngine::startFrames() {   // frameQ
    if (m_frameSrc != kSrcNone) return;
    CGDirectDisplayID d = 0;
    double period = 1000.0 / refreshHz(&d);
    const double now = machMs();
    if (d == m_frameDisplay) period = m_pacer.period(now, period);   // the rate its link really ticks at (ProMotion held at 60)
    m_framePeriod = period;
    m_grace.reset();
    // A notch that came in as the last glide ended: its final frame is less than a frame
    // old, and a first frame now would be two in one.
    const bool fresh = now - m_lastPost >= period;
    const int pref = frameSourcePref();
    const int src = pref == 0 && linkResume(d) ? kSrcLink : pref != kSrcTimer && cvStart(d) ? kSrcCv : kSrcTimer;
    if (src == kSrcTimer) {
        if (fresh) { m_lastPost = now; if (!frameStep(period)) { stopFrames(); return; } }   // the first frame moves at once
        startTimer();
        return;
    }
    m_frameSrc = src;
    if (d != m_frameDisplay) { m_frameDisplay = d; m_pacer.forget(); }
    // The first frame moves at once, or waits a few ms for its slot (FramePacer says which).
    // A frame that moved at once, or one less than a period ago (not fresh), is followed by
    // the slot after it when a slot is known, instead of waiting for the link's first vsync
    // after the resume, which can take a frame or more.
    double slot = 0.0, dt = period;
    if (fresh && m_pacer.begin(now, period, &slot)) {
        m_lastPost = now;
        if (!frameStep(period)) { stopFrames(); return; }
        slot = m_pacer.predict(now, period, &dt);
    } else if (!fresh) {
        slot = m_pacer.predict(now, period, &dt);
    }
    m_vsyncAt = now;
    m_slotAt = slot; m_slotDt = slot != 0.0 ? std::min(dt, 100.0) : period;
    armSlot(slot);      // 0 = the watchdog, until the first vsync
}
void MacEngine::stopFrames(bool again) {   // frameQ
    if (m_frameSrc == kSrcLink) {
        const uint32_t d = m_frameDisplay;
        if (m_vsRl) {
            CFRunLoopPerformBlock(m_vsRl, kCFRunLoopCommonModes, ^{ @autoreleasepool { if (@available(macOS 14.0, *)) [(CADisplayLink*)m_links[@(d)] setPaused:YES]; } });
            CFRunLoopWakeUp(m_vsRl);
        }
    } else if (m_frameSrc == kSrcCv) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"   // see cvStart
        if (m_cv) CVDisplayLinkStop(m_cv);
#pragma clang diagnostic pop
    }
    if (m_timer) { dispatch_source_cancel(m_timer); m_timer = nil; }
    dispatch_source_set_timer(m_slot, DISPATCH_TIME_FOREVER, DISPATCH_TIME_FOREVER, 0);
    m_slotAt = m_watchAt = 0.0;
    m_frameSrc = kSrcNone;
    m_frameOn.store(false);
    if (!again) return;
    // A notch queued between the last frame and the flag going down would otherwise wait.
    bool busy;
    { std::lock_guard<std::mutex> l(g_mutex); busy = m_axV.rem != 0.0 || m_axH.rem != 0.0 || m_gestAdd != 0.0 || m_swAdd != 0.0 || m_swEnd != 0; }
    busy = busy || m_warpDue.load() || m_winSteps.load() != 0
        || (m_winMode.load() && (m_winTx.load() != m_winSentX || m_winTy.load() != m_winSentY));
    // Autoscroll resting in the dead zone stays parked: the tap kicks again once it leaves.
    if (busy || autoMoving(m_autoOn.load(), m_autoX.load(), m_autoY.load())) kick();
}

// ---- display links
void MacEngine::vsyncThreadStart() {
    if (m_vsThread.joinable()) return;
    std::promise<void> ready;
    std::future<void> readyF = ready.get_future();
    m_vsThread = std::thread([this, &ready]() {
        pthread_setname_np("smooly vsync");
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        m_vsRl = CFRunLoopGetCurrent();
        CFRunLoopSourceContext ctx = {};   // a source that never fires keeps the loop alive (and asleep)
        CFRunLoopSourceRef keep = CFRunLoopSourceCreate(kCFAllocatorDefault, 0, &ctx);
        CFRunLoopAddSource(m_vsRl, keep, kCFRunLoopCommonModes);
        ready.set_value();
        CFRunLoopRun();
        CFRunLoopRemoveSource(m_vsRl, keep, kCFRunLoopCommonModes);
        CFRelease(keep);
    });
    readyF.wait();
    m_screenObs = [[NSNotificationCenter defaultCenter] addObserverForName:NSApplicationDidChangeScreenParametersNotification
        object:nil queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification*) { rebuildLinks(); }];
    auto alive = m_alive;
    dispatch_async(dispatch_get_main_queue(), ^{ if (alive->load()) rebuildLinks(); });
}
void MacEngine::vsyncThreadStop() {
    if (!m_vsThread.joinable()) return;
    if (m_screenObs) { [[NSNotificationCenter defaultCenter] removeObserver:m_screenObs]; m_screenObs = nil; }
    { std::lock_guard<std::mutex> l(m_linkMx); m_linkIds.clear(); }
    CFRunLoopPerformBlock(m_vsRl, kCFRunLoopCommonModes, ^{
        @autoreleasepool {
            if (@available(macOS 14.0, *)) for (CADisplayLink* l in m_links.allValues) [l invalidate];
            m_links = nil;
        }
        CFRunLoopStop(CFRunLoopGetCurrent());
    });
    CFRunLoopWakeUp(m_vsRl);
    m_vsThread.join();
    m_vsRl = nullptr;
}
// One paused link per screen. A link can only be made from its NSScreen, which belongs to
// the main thread; it then lives on the vsync thread's run loop.
void MacEngine::rebuildLinks() {   // main thread
    if (!m_running.load() || !m_vsRl) return;
    refreshDisplays();
    if (@available(macOS 14.0, *)) {
        NSMutableDictionary* fresh = [NSMutableDictionary dictionary];
        for (NSScreen* s in [NSScreen screens]) {
            NSNumber* n = s.deviceDescription[@"NSScreenNumber"];
            if (!n) continue;
            const uint32_t d = n.unsignedIntValue;
            SmoolyVsyncTarget* t = [SmoolyVsyncTarget new];
            t->onTick = ^(double g, double period) { onVsync(d, g, period); };
            CADisplayLink* l = [s displayLinkWithTarget:t selector:@selector(tick:)];
            if (!l) continue;
            const float top = (float)s.maximumFramesPerSecond;
            if (top >= 1.0f) l.preferredFrameRateRange = CAFrameRateRangeMake(top, top, top);
            l.paused = YES;
            fresh[n] = l;
        }
        CFRunLoopPerformBlock(m_vsRl, kCFRunLoopCommonModes, ^{ @autoreleasepool {
            for (CADisplayLink* l in m_links.allValues) [l invalidate];
            m_links = fresh;
            std::vector<uint32_t> ids;
            for (NSNumber* n in fresh) {
                [(CADisplayLink*)fresh[n] addToRunLoop:[NSRunLoop currentRunLoop] forMode:NSRunLoopCommonModes];
                ids.push_back(n.unsignedIntValue);
            }
            { std::lock_guard<std::mutex> lk(m_linkMx); m_linkIds = ids; }
            // A glide on a link just invalidated: resume its display's new one, or it runs on
            // predicted slots until the watchdog hands it to the timer.
            dispatch_async(m_frameQ, ^{ if (m_running.load() && m_frameSrc == kSrcLink) linkResume(m_frameDisplay); });
        } });
        CFRunLoopWakeUp(m_vsRl);
    }
}
bool MacEngine::linkResume(uint32_t d) {   // frameQ
    {
        std::lock_guard<std::mutex> l(m_linkMx);
        if (std::find(m_linkIds.begin(), m_linkIds.end(), d) == m_linkIds.end()) return false;
    }
    if (!m_vsRl) return false;
    CFRunLoopPerformBlock(m_vsRl, kCFRunLoopCommonModes, ^{ @autoreleasepool { if (@available(macOS 14.0, *)) [(CADisplayLink*)m_links[@(d)] setPaused:NO]; } });
    CFRunLoopWakeUp(m_vsRl);
    return true;
}
// CVDisplayLink is deprecated in the macOS 15 SDK, and the only display link macOS 12 and 13 have.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
bool MacEngine::cvStart(uint32_t d) {   // frameQ
    if (!m_cv || m_cvDisplay.load() != d) {
        if (m_cv) { CVDisplayLinkStop(m_cv); CVDisplayLinkRelease(m_cv); m_cv = nullptr; }
        if (CVDisplayLinkCreateWithCGDisplay(d, &m_cv) != kCVReturnSuccess || !m_cv) { m_cv = nullptr; return false; }
        m_cvDisplay.store(d);
        CVDisplayLinkSetOutputCallback(m_cv, [](CVDisplayLinkRef, const CVTimeStamp*, const CVTimeStamp* out, CVOptionFlags, CVOptionFlags*, void* ctx) -> CVReturn {
            MacEngine* self = static_cast<MacEngine*>(ctx);
            if (out->videoTimeScale > 0 && out->videoRefreshPeriod > 0)
                self->onVsync(self->m_cvDisplay.load(), machMs(out->hostTime), 1000.0 * (double)out->videoRefreshPeriod / (double)out->videoTimeScale);
            return kCVReturnSuccess;
        }, this);
    }
    return CVDisplayLinkStart(m_cv) == kCVReturnSuccess;
}
#pragma clang diagnostic pop

void MacEngine::onVsync(uint32_t display, double g, double period) {   // a link's thread: never waits
    if (m_vsyncQueued.exchange(true)) return;   // frameQ has not taken the last one yet: drop this one
    dispatch_async(m_frameQ, ^{ m_vsyncQueued.store(false); vsyncTick(display, g, period); });
}
void MacEngine::vsyncTick(uint32_t display, double g, double period) {   // frameQ
    if ((m_frameSrc != kSrcLink && m_frameSrc != kSrcCv) || display != m_frameDisplay) return;   // a straggler
    double dt = 0.0;
    const double now = machMs();
    if (!(std::fabs(g - now) < 1000.0)) return;   // a vsync time nowhere near now is a bad timestamp: the watchdog decides
    period = linkPeriod(period, m_framePeriod);   // a 0 or wild period (first tick after a resume) would misplace every slot
    m_vsyncAt = now;
    const double at = m_pacer.next(g, period, now, &dt);
    m_slotAt = at; m_slotDt = dt > 100.0 ? 100.0 : dt;   // clamp hiccups, as the timer does
    armSlot(at);
}
// Arms the one-shot timer: for the slot at `at`, or (0) as the watchdog.
void MacEngine::armSlot(double at) {   // frameQ
    const double now = machMs();
    if (at == 0.0) { m_watchAt = now + kLinkQuietMs; at = m_watchAt; }
    else if (at - now < 0.05) { slotFired(); return; }
    dispatch_source_set_timer(m_slot, dispatch_time(DISPATCH_TIME_NOW, (int64_t)((at - now) * 1e6)), DISPATCH_TIME_FOREVER, 0);
}
void MacEngine::slotFired() {   // frameQ
    if (m_frameSrc != kSrcLink && m_frameSrc != kSrcCv) return;
    const double now = machMs();
    if (now < (m_slotAt != 0.0 ? m_slotAt - 0.5 : m_watchAt - 1.0)) return;   // a fire from before the timer was set again
    if (m_slotAt == 0.0 || now - m_vsyncAt > kLinkQuietMs) {
        // The link is gone (its screen went away, or to sleep). The timer takes the glide from here.
        stopFrames(false);
        m_frameOn.store(true);
        startTimer();
        return;
    }
    const double dt = m_slotDt;
    m_pacer.ran(m_slotAt); m_lastPost = now;
    if (!frameStep(dt)) { stopFrames(); return; }
    // The next slot is one period on; the next vsync says exactly where. Arming it now keeps
    // the frames even when a vsync comes late or not at all.
    m_slotAt = m_pacer.last + m_pacer.anchorP; m_slotDt = m_pacer.anchorP;
    armSlot(m_slotAt);
}

// ---- no display link: a timer at the display's nominal rate
void MacEngine::startTimer() {   // frameQ
    if (m_timer) return;
    CGDirectDisplayID d = 0;
    const double hz = refreshHz(&d);
    m_frameSrc = kSrcTimer;
    m_lastFrame = nowMs();
    m_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, DISPATCH_TIMER_STRICT, m_frameQ);   // no coalescing
    const uint64_t iv = (uint64_t)(NSEC_PER_SEC / hz);
    dispatch_source_set_timer(m_timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)iv), iv, 0);
    dispatch_source_set_event_handler(m_timer, ^{ timerTick(); });
    dispatch_resume(m_timer);
}
void MacEngine::timerTick() {   // frameQ
    const double now = nowMs();
    double dt = now - m_lastFrame; m_lastFrame = now;
    if (dt < 0.0) dt = 0.0; else if (dt > 100.0) dt = 100.0;   // clamp scheduler hiccups
    m_lastPost = machMs();
    if (!frameStep(dt)) stopFrames();
}

// One frame: step the physics by dt and post what moved. False = nothing is left to do.
bool MacEngine::frameStep(double dt) {   // frameQ
    double ev, eh, gadd, swAdd, distMul; bool busy, whole, clearAcc, wheel; CGEventFlags fl; int autoSpeed, gkind, ghold, swMotion, swEnd;
    {
        std::lock_guard<std::mutex> l(g_mutex);
        clearAcc = m_clearAcc; m_clearAcc = false;
        wheel = m_axV.glide || m_axH.glide;
        ev = stepAxis(m_axV, dt);
        eh = stepAxis(m_axH, dt);
        busy = m_axV.rem != 0.0 || m_axH.rem != 0.0;
        whole = m_glideWheel && m_glideWhole;
        fl = m_glideWheel ? m_glideFlags : 0;
        if (!busy) { m_glideWheel = false; m_glideFlags = 0; m_glideWhole = false; m_glideKeep = 0; }
        autoSpeed = clampIdx(g_cfg.autoSpeed, 3, 1);
        gadd = m_gestAdd; m_gestAdd = 0.0; gkind = m_gestKind; ghold = m_gestHold;
        swAdd = m_swAdd; m_swAdd = 0.0; swMotion = m_swMotion; swEnd = m_swEnd;
        if (swEnd) { m_swMotion = 0; m_swEnd = 0; }
        distMul = deskMulOf(g_cfg);
    }
    if (!m_glideWheel.load() && m_watchOn.load()) requestMoveTapSync();   // the glide is over: stop watching moves
    if (clearAcc) { m_nv.acc = m_nh.acc = 0.0; m_out.reset(); }
    const bool autoOn = m_autoOn.load();
    const int ax = autoOn ? m_autoX.load() : 0, ay = autoOn ? m_autoY.load() : 0;
    const bool autoAct = autoMoving(autoOn, ax, ay);
    if (autoAct) {   // Autoscroll: speed proportional to how far past the dead zone the hand went
        auto speed = [autoSpeed](int off) -> double {
            double a = std::fabs((double)off) - kAutoDeadPx;
            if (a <= 0.0) return 0.0;
            const double m = kAutoSpeedMul[autoSpeed];
            double v = a * kAutoGain * m; if (v > kAutoMaxVel * m) v = kAutoMaxVel * m;
            return off > 0 ? v : -v;
        };
        ev -= speed(ay) * dt;   // below the anchor = scroll down
        eh -= speed(ax) * dt;   // right of it = scroll right (axis 2 negative)
    }
    const bool going = busy || autoAct;
    if (!whole) m_nv.acc = m_nh.acc = 0.0;   // a whole-notch glide cut short leaves nothing behind
    if (whole && !autoAct) {
        int nv = m_nv.take(ev, busy), nh = m_nh.take(eh, busy);
        if (nv || nh) postScroll(kCGScrollEventUnitLine, nv, nh, fl);
    } else {
        FrameOut o = m_out.step(ev, eh, going, wheel);
        if (o.dy || o.dx) postScroll(kCGScrollEventUnitPixel, o.dy, o.dx, fl);
    }
    // Pinch / rotate: this frame's share of what the wheel or the drag has asked for.
    bool gesturing = false;
    if (gadd != 0.0 || m_gest.active) {
        const CGPoint gp = cursorPos();               // once for every event this frame posts
        if (m_gest.active && gkind != m_gestLive) {   // the other kind takes over
            postGesture(m_gestLive, 0.0, kPhaseEnded, m_gestTo, gp);
            m_gest.reset();
        }
        const bool rot = gkind == kGestRotate;
        const GestureEase::Out g = m_gest.step(gadd, dt, ghold == kGestWheel ? kGestWheelTau : kGestDragTau, ghold == kGestHeld,
                                               ghold == kGestWheel ? kGestQuietMs : 0.0, rot ? 0.05 : 0.0005);
        if (g.begin) {
            m_gestLive = gkind; m_gestTo = windowUnderPointer(gp);   // one gesture stays with the window it began over
            postGesture(m_gestLive, 0.0, kPhaseBegan, m_gestTo, gp);
        }
        if (g.value != 0.0) postGesture(m_gestLive, g.value, kPhaseChanged, m_gestTo, gp);
        if (g.end) postGesture(m_gestLive, 0.0, kPhaseEnded, m_gestTo, gp);
        gesturing = g.going;
    }
    // Dock swipe: one event a frame carrying all the travel since the last, as a trackpad
    // sends (one per mouse report swamps the macOS 27 Dock, which then stutters behind).
    bool swiping = false;
    if (swMotion || m_sw.live) {
        const double now = machMs();
        if (!m_sw.live && swAdd != 0.0) {
            CGDirectDisplayID d = CGMainDisplayID(); uint32_t n = 0;
            CGGetDisplaysWithPoint(cursorPos(), 1, &d, &n);
            const CGRect b = CGDisplayBounds(n ? d : CGMainDisplayID());
            const int spaces = m_spaces.load();
            m_swLive = swMotion;
            m_swUnit = swMotion == kSwipeH ? swipeUnit(spaces) : 1.0;
            m_swPerPx = swipePerPx(swMotion, b.size.width, b.size.height, spaces, distMul);
            m_sw.begin(now, swAdd * m_swPerPx, m_swUnit);
            ++m_swGen;   // a late resend of the last swipe's end must not land in this one
            postDockSwipe(m_swLive, m_sw.prog, kPhaseBegan, 0.0);
            swiping = true;
        } else if (m_sw.live && swAdd != 0.0) {
            m_sw.add(now, swAdd * m_swPerPx);
            postDockSwipe(m_swLive, m_sw.prog, kPhaseChanged, 0.0);
            swiping = true;
        }
        if (swEnd && m_sw.live) { finishSwipe(swEnd == 2, now); swiping = false; }
        else if (swEnd) m_sw.reset();
    }
    // Precision drag: the detached cursor goes where the slowed hand is, once a frame.
    bool warped = false;
    if (m_warpDue.exchange(false) && m_precOn.load()) {
        CGWarpMouseCursorPosition(CGPointMake(m_warpX.load(), m_warpY.load()));
        warped = true;
    }
    const bool windowing = winFrame();
    const bool moved = going || gesturing || swiping || warped || windowing;
    // A drag the frame loop serves rides out the frames where the hand sent nothing, so the
    // display link isn't paused and resumed every few frames (IdleGrace).
    const bool interactive = m_precOn.load() || m_winMode.load() != 0 || m_panActive.load() || m_sw.live || swMotion != 0
                             || (m_gest.active && ghold == kGestHeld);
    return m_grace.keep(moved, interactive, dt, kIdleGraceMs);
}

// ======================================================================= settings
void MacEngine::settingsChanged() {
    m_cfgGen++;
    m_settingsGen.fetch_add(1);
    if (m_running.load()) publishApps(buildApps());
    refreshSysDblClick();
    bool on;
    { std::lock_guard<std::mutex> l(g_mutex); on = g_cfg.enabled != 0; }
    if (!on) setMaster(false);
    if (m_hid) dispatch_async(m_hidQ, ^{ refreshHidWatch(); });
    refreshFront();
}
void MacEngine::setMaster(bool on) {
    if (on) return;
    { std::lock_guard<std::mutex> l(g_mutex); stopAxis(m_axV); stopAxis(m_axH); m_glideWheel = false; m_glideFlags = 0; m_glideWhole = false; m_glideKeep = 0; m_clearAcc = true; }
    { std::lock_guard<std::mutex> l(m_mediaMx); m_volSteps.clear(); m_brightSteps.clear(); }
    m_autoClickLatch.store(false);
    m_appSwBtn.store(0);
    if (CFRunLoopRef rl = m_rl.load()) {   // the press state belongs to the tap thread
        CFRunLoopPerformBlock(rl, kCFRunLoopDefaultMode, ^{
            if (m_pBtn.load()) {
                dropPressEffects();
                { std::lock_guard<std::mutex> p(m_pm); m_swallowUp |= 1u << m_pBtn.load(); m_pBtn.store(0); m_pHasMap = false; m_pressGen++; }
                m_pDragAct.store(0); updateMoveTap();
            }
        });
        CFRunLoopWakeUp(rl);
    }
    dispatch_async(m_actQ, ^{ releaseHeld(); });
}

// ======================================================================= rules
std::shared_ptr<const AppTable> MacEngine::buildApps() {   // main thread
    const int gen = rulesGen();   // read first: a change while this runs leaves it stale, and it is asked for again
    bool any;
    { std::lock_guard<std::mutex> l(g_mutex); any = anyAppRule(); m_appsMainDflt = appRuleFlags(-1); }
    std::vector<std::pair<pid_t, std::pair<std::wstring, std::wstring>>> apps;
    if (any) {
        @autoreleasepool {
            for (NSRunningApplication* a in [[NSWorkspace sharedWorkspace] runningApplications])
                apps.push_back({ a.processIdentifier, { toW(a.bundleIdentifier), toW(a.localizedName) } });
        }
    }
    m_appsMain.clear();
    {
        std::lock_guard<std::mutex> l(g_mutex);
        for (const auto& a : apps) m_appsMain[a.first] = appFlagsFor(a.second.first, a.second.second);
    }
    m_appsMainAny = any;
    m_appsMainGen = gen;
    return snapshotApps();
}
std::shared_ptr<const AppTable> MacEngine::snapshotApps() {   // main thread
    auto t = std::make_shared<AppTable>();
    t->gen = m_appsMainGen; t->any = m_appsMainAny; t->dflt = m_appsMainDflt; t->flags = m_appsMain;
    return t;
}
void MacEngine::publishApps(std::shared_ptr<const AppTable> t) {   // main thread
    CFRunLoopRef rl = m_rl.load();
    if (!rl) return;
    CFRunLoopPerformBlock(rl, kCFRunLoopCommonModes, ^{ m_apps = t; });
    CFRunLoopWakeUp(rl);
}
void MacEngine::appChanged(NSRunningApplication* app, bool launched) {   // main thread
    if (!app || !m_running.load()) return;
    if (m_appsMainGen != rulesGen()) { publishApps(buildApps()); return; }
    if (!m_appsMainAny) return;   // no app rules: the tap thread never looks
    const pid_t pid = app.processIdentifier;
    if (launched) {
        const std::wstring b = toW(app.bundleIdentifier), n = toW(app.localizedName);
        std::lock_guard<std::mutex> l(g_mutex);
        m_appsMain[pid] = appFlagsFor(b, n);
    } else if (!m_appsMain.erase(pid)) return;
    publishApps(snapshotApps());
}
void MacEngine::appAsked(pid_t pid) {   // main thread
    if (m_appsMainGen != rulesGen()) { publishApps(buildApps()); return; }
    if (!m_appsMainAny || m_appsMain.count(pid)) return;   // nothing to look up, or already on its way
    std::wstring b, n;
    @autoreleasepool {
        NSRunningApplication* a = [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
        b = toW(a.bundleIdentifier); n = toW(a.localizedName);
    }
    { std::lock_guard<std::mutex> l(g_mutex); m_appsMain[pid] = appFlagsFor(b, n); }   // not an app: 0, remembered
    publishApps(snapshotApps());
}
void MacEngine::askMain(dispatch_block_t b) {   // any thread
    auto alive = m_alive;
    dispatch_async(dispatch_get_main_queue(), ^{ if (alive->load() && m_running.load()) b(); });
}

static int profileIndexForId(int pid) {   // g_mutex held
    for (size_t k = 0; k < g_profiles.size(); k++) if (g_profiles[k].id == pid) return (int)k;
    return -1;
}

void MacEngine::refreshFront() {
    NSRunningApplication* app = [[NSWorkspace sharedWorkspace] frontmostApplication];
    if (app && app.processIdentifier != getpid()) onFront(app); else applyRules();
}

void MacEngine::onFront(NSRunningApplication* app) {   // main thread
    refreshSysDblClick();   // cheap, and a change in System Settings comes with a change of app
    if (!app || app.processIdentifier == getpid()) return;   // smooly's own window: the app sets uiFront
    std::wstring bundle = toW(app.bundleIdentifier), name = toW(app.localizedName);
    int flags = 0, prof = -1;
    {
        std::lock_guard<std::mutex> l(g_mutex);
        const int idx = appRuleIndex(bundle, name, false);
        flags = appRuleFlags(idx);
        g_rules.recordMatch(bundle.empty() ? name : bundle, idx, flags);
        if (idx >= 0) {
            const int md = idx < (int)g_cfg.exclMode.size() ? g_cfg.exclMode[idx] : 0;
            if (md == kExclUseProfile) prof = profileIndexForId(idx < (int)g_cfg.exclProf.size() ? g_cfg.exclProf[idx] : 0);
        }
        g_rules.fg = prof;
    }
    const int prevFlags = m_fgFlags.exchange(flags);
    std::wstring ident = bundle.empty() ? name : bundle;
    bool changed;
    { std::lock_guard<std::mutex> l(m_frontMx); changed = ident != m_front; m_front = ident; m_frontName = name; }
    if (changed || flags != prevFlags) {
        std::lock_guard<std::mutex> l(g_mutex);
        stopGlideLocked();   // wheel glides & released drag inertia never carry into another app
    }
    if (changed && m_ev.frontApp) m_ev.frontApp(ident);
    applyRules();
}

// Swap in the profile g_rules asks for. Never mid-press (the press's map would change
// under it): retried shortly after on the main queue.
void MacEngine::applyRules() {
    bool swapped = false, busy = m_pBtn.load() != 0;
    if (!busy) {
        std::lock_guard<std::mutex> l(g_mutex);
        swapped = SwapProfile(g_rules.wanted());
        if (swapped) { m_settingsGen.fetch_add(1); stopGlideLocked(); }
    }
    if (busy) {
        auto alive = m_alive;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (alive->load() && m_running.load()) applyRules(); });
        return;
    }
    if (swapped && m_ev.profileChanged) m_ev.profileChanged();
}

bool MacEngine::hasDeviceRule() {
    std::lock_guard<std::mutex> l(g_mutex);
    for (auto& e : g_cfg.exclude) if (isDeviceRule(e)) return true;
    return false;
}

static int hidInt(IOHIDDeviceRef d, CFStringRef key) {
    CFTypeRef v = IOHIDDeviceGetProperty(d, key);
    int n = 0;
    if (v && CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)v, kCFNumberIntType, &n);
    return n;
}
static std::wstring hidId(IOHIDDeviceRef d) {
    wchar_t b[32];
    swprintf(b, 32, L"VID_%04X&PID_%04X", hidInt(d, CFSTR(kIOHIDVendorIDKey)) & 0xFFFF, hidInt(d, CFSTR(kIOHIDProductIDKey)) & 0xFFFF);
    return b;
}
static std::wstring hidName(IOHIDDeviceRef d) {
    CFTypeRef v = IOHIDDeviceGetProperty(d, CFSTR(kIOHIDProductKey));
    if (v && CFGetTypeID(v) == CFStringGetTypeID()) return toW((__bridge NSString*)v);
    return L"Mouse";
}

// Mice coming and going, and (only while a device rule exists) which one is in use. The
// manager runs on m_hidQ: Activate once, Open while a device rule exists, Close when it goes,
// and Cancel at the end, waiting for the cancel handler before the manager is released.
void MacEngine::hidStart() {   // main thread
    m_hid = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);   // Create: ours, released in hidStop
    if (!m_hid) return;
    @autoreleasepool {
        NSDictionary* match = @{ @kIOHIDDeviceUsagePageKey : @1, @kIOHIDDeviceUsageKey : @2 };   // generic desktop / mouse
        IOHIDManagerSetDeviceMatching(m_hid, (__bridge CFDictionaryRef)match);   // copies the dictionary
    }
    IOHIDManagerRegisterDeviceMatchingCallback(m_hid, hidDeviceCb, this);
    IOHIDManagerRegisterDeviceRemovalCallback(m_hid, hidDeviceRemoveCb, this);
    IOHIDManagerRegisterInputValueCallback(m_hid, hidValueCb, this);
    IOHIDManagerSetDispatchQueue(m_hid, m_hidQ);
    dispatch_semaphore_t gone = dispatch_semaphore_create(0);
    m_hidGone = gone;
    IOHIDManagerSetCancelHandler(m_hid, ^{ dispatch_semaphore_signal(gone); });
    IOHIDManagerActivate(m_hid);
    dispatch_async(m_hidQ, ^{ refreshHidWatch(); });
}
void MacEngine::hidStop() {   // main thread
    if (!m_hid) return;
    dispatch_sync(m_hidQ, ^{
        if (m_hidOpen.load()) IOHIDManagerClose(m_hid, kIOHIDOptionsTypeNone);
        m_hidOpen.store(false); m_lastDev = nullptr;
    });
    IOHIDManagerCancel(m_hid);
    dispatch_semaphore_wait(m_hidGone, DISPATCH_TIME_FOREVER);   // no callback runs after this
    m_hidGone = nil;
    CFRelease(m_hid);
    m_hid = nullptr;
}

// Which mouse is in use: HID input values, only listened to while a device rule exists
// (they arrive for every report of every mouse).
void MacEngine::refreshHidWatch() {   // m_hidQ
    if (!m_hid) return;
    bool want = hasDeviceRule();
    if (want && !m_hidOpen.load()) m_hidOpen.store(IOHIDManagerOpen(m_hid, kIOHIDOptionsTypeNone) == kIOReturnSuccess);
    else if (!want && m_hidOpen.load()) {
        IOHIDManagerClose(m_hid, kIOHIDOptionsTypeNone);
        m_hidOpen.store(false); m_lastDev = nullptr;
        bool had;
        { std::lock_guard<std::mutex> l(g_mutex); had = g_rules.dev >= 0; g_rules.dev = -1; }
        if (had) dispatch_async(dispatch_get_main_queue(), ^{ applyRules(); });
    }
}
void MacEngine::onHidValue(IOHIDValueRef v) {   // m_hidQ
    IOHIDElementRef el = IOHIDValueGetElement(v);
    IOHIDDeviceRef d = el ? IOHIDElementGetDevice(el) : nullptr;
    if (!d || d == m_lastDev) return;   // the common case: same mouse as last time
    m_lastDev = d;
    std::wstring dev = hidId(d);
    int want = -1, cur;
    {
        std::lock_guard<std::mutex> l(g_mutex);
        for (size_t i = 0; i < g_cfg.exclude.size(); i++) {
            const std::wstring& e = g_cfg.exclude[i];
            if (!isDeviceRule(e) || e.size() != 7 + dev.size()) continue;
            bool same = true;
            for (size_t j = 0; j < dev.size() && same; j++) same = towupper((wint_t)e[7 + j]) == (wint_t)dev[j];
            if (!same) continue;
            want = profileIndexForId(i < g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0);
            break;
        }
        cur = g_rules.dev;
        g_rules.dev = want;
    }
    if (want != cur) dispatch_async(dispatch_get_main_queue(), ^{ applyRules(); });
}

void MacEngine::onHidDeviceRemoved(IOHIDDeviceRef dev) {   // m_hidQ
    if (dev && dev == m_lastDev) m_lastDev = nullptr;
    if (CFRunLoopRef rl = m_rl.load()) {   // the press state is the tap thread's
        CFRunLoopPerformBlock(rl, kCFRunLoopDefaultMode, ^{ dropUnpluggedButtons(); });
        CFRunLoopWakeUp(rl);
    }
    onHidDevice();
}
void MacEngine::dropUnpluggedButtons() {   // tap thread
    // If a mouse was unplugged while holding a button, CGEventTap will never see its Up event:
    // check physical HID button state and clean up any orphaned held button / press / Switch apps.
    for (int b = 1; b <= 5; b++) {
        if (CGEventSourceButtonState(kCGEventSourceStateHIDSystemState, (CGMouseButton)(b - 1))) continue;
        m_held &= ~(1u << b);
        m_swallowUp &= ~(1u << b);
        if (m_capBtn.load() == b) {
            m_capBtn.store(0);
            if (m_ev.captured) m_ev.captured(m_capCode | kCapUp);
        }
        if (m_pBtn.load() == b) {
            const bool wasPan = m_panActive.load();
            dropPressEffects();
            if (wasPan) { std::lock_guard<std::mutex> l(g_mutex); stopAxis(m_axV); stopAxis(m_axH); m_clearAcc = true; }
            { std::lock_guard<std::mutex> p(m_pm); m_pBtn.store(0); m_pHasMap = false; m_pPressFired = false; m_pressGen++; }
            m_pDragAct.store(0);
        }
        if (m_winMode.load() == 13 && m_winBtn == b) winEnd();
        if (m_appSwBtn.load() == b) {
            m_appSwBtn.store(0);
            dispatch_async(m_actQ, ^{ if (m_appSwCmd) { s_heldFlags &= ~(uint64_t)kCGEventFlagMaskCommand; postKey(mk::Command, false, 0); m_appSwCmd = false; } });
        }
    }
    updateMoveTap();
}

std::vector<DeviceInfo> MacEngine::mice() {
    std::vector<DeviceInfo> out;
    IOHIDManagerRef mgr = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!mgr) return out;
    NSDictionary* match = @{ @kIOHIDDeviceUsagePageKey : @1, @kIOHIDDeviceUsageKey : @2 };
    IOHIDManagerSetDeviceMatching(mgr, (__bridge CFDictionaryRef)match);
    CFSetRef set = IOHIDManagerCopyDevices(mgr);
    if (set) {
        CFIndex n = CFSetGetCount(set);
        std::vector<const void*> devs((size_t)n);
        CFSetGetValues(set, devs.data());
        for (const void* p : devs) {
            IOHIDDeviceRef d = (IOHIDDeviceRef)p;
            DeviceInfo di; di.name = hidName(d); di.id = hidId(d);
            bool dup = false;
            for (auto& o : out) if (o.id == di.id) dup = true;   // a receiver shows up once per interface
            if (!dup) out.push_back(di);
        }
        CFRelease(set);
    }
    CFRelease(mgr);
    return out;
}

std::vector<std::wstring> MacEngine::runningApps() {
    std::vector<std::wstring> out;
    @autoreleasepool {
        for (NSRunningApplication* a in [[NSWorkspace sharedWorkspace] runningApplications]) {
            if (a.activationPolicy != NSApplicationActivationPolicyRegular || a.processIdentifier == getpid() || !a.bundleIdentifier) continue;
            std::wstring bid = toW(a.bundleIdentifier);
            bool dup = false; for (auto& o : out) if (o == bid) dup = true;
            if (!dup) out.push_back(bid);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Other apps with an active (event-changing) tap on scroll events. Two such tools fight:
// the one in front hands the other already-smoothed events, so settings seem to do
// nothing. Names come from the running app, so nothing here is tied to a product.
static std::wstring otherScrollTools() {
    uint32_t n = 0;
    if (CGGetEventTapList(0, nullptr, &n) != kCGErrorSuccess || n == 0) return L"";
    std::vector<CGEventTapInformation> taps(n);
    if (CGGetEventTapList(n, taps.data(), &n) != kCGErrorSuccess) return L"";
    const pid_t me = getpid();
    std::vector<pid_t> seen;
    std::wstring names;
    for (uint32_t i = 0; i < n; i++) {
        const CGEventTapInformation& t = taps[i];
        if (!t.enabled || t.tappingProcess == me || t.options != kCGEventTapOptionDefault) continue;
        if (!(t.eventsOfInterest & CGEventMaskBit(kCGEventScrollWheel))) continue;
        if (std::find(seen.begin(), seen.end(), t.tappingProcess) != seen.end()) continue;
        seen.push_back(t.tappingProcess);
        NSRunningApplication* app = [NSRunningApplication runningApplicationWithProcessIdentifier:t.tappingProcess];
        if (!app || [app.bundleIdentifier hasPrefix:@"com.apple."]) continue;   // the system's own taps
        std::wstring nm = toW(app.localizedName ?: app.bundleIdentifier);
        if (nm.empty()) continue;
        if (!names.empty()) names += L", ";
        names += nm;
    }
    return names;
}

std::wstring MacEngine::status() {
    bool trusted = AXIsProcessTrusted();
    std::wstring s = L"Event tap: ";
    if (!m_running.load()) s += L"not running";
    else if (m_tap && CGEventTapIsEnabled(m_tap)) s += L"active";
    else s += L"disabled by macOS (re-enabling on the next event)";
    s += L". Accessibility: ";
    s += trusted ? L"allowed" : L"not allowed (System Settings > Privacy & Security > Accessibility)";
    { std::lock_guard<std::mutex> l(m_frontMx); if (!m_front.empty()) s += L". App in front: " + m_front; }
    int f = m_fgFlags.load();
    if (f == 3) s += L" (ignored)"; else if (f == 1) s += L" (scrolling ignored)"; else if (f == 2) s += L" (buttons ignored)";
    { std::lock_guard<std::mutex> l(g_mutex);
      if (!g_cfg.enabled) s += L". Paused";
      else if (!g_cfg.scrollOn || !g_cfg.smoothness) s += L". Smooth scrolling off"; }
    if (m_hidOpen.load()) s += L". Watching which mouse is in use";
    if (const unsigned n = m_tapTimeouts.load())
        s += L". macOS switched the event tap off " + std::to_wstring(n) + (n == 1 ? L" time" : L" times") + L" for answering too slowly";
    s += L".";
    const std::wstring others = otherScrollTools();
    if (!others.empty())
        s += L" Also changing scrolling: " + others + (others.find(L", ") == std::wstring::npos
            ? L". Quit it or turn its scrolling off" : L". Quit them or turn their scrolling off")
            + L"; scroll tools fight, and smooly's scrolling settings will seem to do nothing.";
    return s;
}

// ---- launch at login: a per-user LaunchAgent (works on every macOS this supports) ----
static NSString* agentPath() {
    return [NSHomeDirectory() stringByAppendingPathComponent:@"Library/LaunchAgents/com.smooly.app.plist"];
}
bool MacEngine::isStartupOn() {
    return [[NSFileManager defaultManager] fileExistsAtPath:agentPath()];
}
void MacEngine::writeLaunchAgent() {
    NSString* exe = [[NSBundle mainBundle] executablePath];
    if (!exe) return;
    NSDictionary* plist = @{
        @"Label": @"com.smooly.app",
        @"ProgramArguments": @[ exe, @"--background" ],
        @"RunAtLoad": @YES,
        @"ProcessType": @"Interactive",
        @"LimitLoadToSessionType": @"Aqua",
    };
    NSString* dir = [agentPath() stringByDeletingLastPathComponent];
    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    [plist writeToFile:agentPath() atomically:YES];
}
void MacEngine::setStartup(bool on) {
    if (on) writeLaunchAgent();
    else [[NSFileManager defaultManager] removeItemAtPath:agentPath() error:nil];
}

} // namespace

std::unique_ptr<Engine> createEngine() { return std::unique_ptr<Engine>(new MacEngine()); }

} // namespace smooly
