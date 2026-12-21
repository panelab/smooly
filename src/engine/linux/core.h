// core.h: the Linux engine's input logic, free of devices and threads.
//
// A port of MouseProc + AnimationLoop from the Windows engine (smooth.cpp). The engine
// feeds it one SYN_REPORT batch at a time from the grabbed mice (onReport) and calls
// tick() from its frame thread; everything it wants to send goes out through Host. Time
// is a plain millisecond clock passed in by the caller, so the tests drive it with a
// fake one.
//
// Not thread-safe on its own: the engine serialises onReport / tick / setters with one
// mutex (never g_mutex, so the hot path never waits on the app).
#pragma once
#include <linux/input.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "config.h"
#include "physics.h"
#include "draglock.h"
#include "buttonmotion.h"
#include "shapes.h"
#include "shake.h"

namespace smooly { namespace lnx {

static const double kIdle = INFINITY;   // tick(): nothing timed, park until woken

struct KeyEv { uint16_t code; int32_t value; };

// One SYN_REPORT-delimited batch from a mouse, sorted. Fixed size: no allocation per event.
// smooly's button number (1 left .. 5 forward) for a pointer EV_KEY code, 0 for others.
inline int buttonOfCode(int code) {
    switch (code) {
    case BTN_LEFT: return 1;
    case BTN_RIGHT: return 2;
    case BTN_MIDDLE: return 3;
    case BTN_SIDE: case BTN_BACK: return 4;
    case BTN_EXTRA: case BTN_FORWARD: return 5;
    }
    return 0;
}

struct Report {
    int dx = 0, dy = 0;
    int wheel = 0, hwheel = 0;          // 120 units per detent (hi-res, or legacy detents * 120)
    int nbtn = 0;   KeyEv btn[16];      // EV_KEY codes in the BTN_* range (pointer buttons)
    int nkey = 0;   KeyEv key[16];      // EV_KEY keyboard keys (some mice have them)
    int nother = 0; input_event other[16];   // anything else, forwarded verbatim
    double evMs = -1.0;                 // monotonic kernel event time when available (<0 = use processing now)
    void clear() { dx = dy = wheel = hwheel = nbtn = nkey = nother = 0; evMs = -1.0; }
    bool empty() const { return !dx && !dy && !wheel && !hwheel && !nbtn && !nkey && !nother; }
};

// Work for the action thread: anything that can take longer than a uinput write
// (subprocesses, Hyprland IPC, typing text, the settings store).
struct Cmd {
    enum Kind : uint8_t { Act, BtnDown, BtnUp, KeyDown, KeyUp, Zoom, Pause, DevRule, Captured, Notify };
    Kind kind = Act;
    int a = 0, b = 0;      // Act: action + combo · Btn*: button 1..5 · Key*: KEY_* · Zoom: wheel units · DevRule: profile index · Captured: code
    std::wstring text;
};

struct Host {
    virtual ~Host() = default;
    virtual void pointer(const input_event* ev, int n) = 0;    // one write; the batch ends with its own SYN
    virtual void keyboard(const input_event* ev, int n) = 0;
    virtual void run(Cmd&& c) = 0;                 // hand to the action thread (never blocks)
    // Held modifiers: 1 Ctrl 2 Shift 4 Alt 8 Super. Asked from onReport (a press or a
    // notch) and from tick() only when its caller passes kModsAsk.
    virtual int  mods() = 0;
    virtual void shake(double holdMs) = 0;         // highlight the pointer for this long
    virtual void captured(int code) = 0;
    virtual void notify(const std::wstring& text) = 0;
};

// tick()'s modifier argument when it isn't a sampled state.
static const int kModsAsk = -1;        // ask Host::mods() if this frame needs them (the tests)
static const int kModsUnknown = -2;    // the caller didn't sample: a guard that needs them waits a frame

// Everything one locked pass through Core writes, in order, so the engine can make the
// uinput writes after letting go of its lock. Consecutive writes to the same device are
// contiguous in `ev`, so they can go out as one write().
struct OutBatch {
    static const int kEvents = 512, kWrites = 64;
    struct Write { bool kbd; int16_t off, n; };
    input_event ev[kEvents];
    Write w[kWrites];
    int nev = 0, nw = 0;
    // false: no room (the caller sends what it holds, clears, and adds again).
    bool add(bool kbd, const input_event* e, int n) {
        if (n <= 0) return true;
        if (nw >= kWrites || nev + n > kEvents) return false;
        std::memcpy(ev + nev, e, sizeof(input_event) * (size_t)n);
        w[nw++] = { kbd, (int16_t)nev, (int16_t)n };
        nev += n;
        return true;
    }
    bool empty() const { return nw == 0; }
    void clear() { nev = nw = 0; }
    // f(kbd, events, count) per run of writes to one device, in order.
    template <class F> void each(F&& f) const {
        for (int i = 0; i < nw;) {
            int j = i + 1, n = w[i].n;
            while (j < nw && w[j].kbd == w[i].kbd) n += w[j++].n;
            f(w[i].kbd, ev + w[i].off, n);
            i = j;
        }
    }
};

class Core {
public:
    explicit Core(Host& h);

    void setSettings(Config cfg, std::vector<BtnMap> maps);   // a fresh snapshot of g_cfg / g_maps
    // The same, swapping: cfg and maps come back holding the old settings, so the caller
    // can free them after letting go of its lock.
    void swapSettings(Config& cfg, std::vector<BtnMap>& maps);
    // Settings each attached mouse's device profile would bring, ready before it is used, so
    // the report that switches mice already runs on them (the store swap follows on the
    // action thread). `decides`: no pin, settings window or app rule outranks a mouse.
    struct DevProfile { int prof = -1; bool valid = false; Config cfg; std::vector<BtnMap> maps; };
    void swapDevProfiles(std::vector<DevProfile>& v, bool decides) { std::swap(devProfs_, v); devDecides_ = decides; }
    bool useDevProfile(int prof);  // input thread: switch to a ready copy (false: none ready)
    const Config& cfg() const { return s_; }
    void setExcl(int flags);       // the app in front: 1 ignore scrolling · 2 ignore buttons · 4 whole notches
    int  excl() const { return excl_; }
    void setCapture(bool on) { capture_ = on; }
    void stopGlide();
    void reset();                  // let go of everything mid-flight (master off, settings reload, stop)
    bool busy() const;

    // One report from a grabbed mouse. True when the frame thread is parked and has to be
    // woken for what this report started.
    bool onReport(const Report& r, double now, uint32_t devId = 0);
    // A grabbed mouse disappeared: release any buttons held only by it and drop its state.
    void onDeviceRemoved(uint32_t devId);
    // The engine stops: every device goes, with what it held. A restart opens them afresh,
    // and a native button left in an old device's list suppressed that button on the new one.
    void forgetDevices() { while (!devs_.empty()) onDeviceRemoved(devs_.back().id); }
    // The kernel dropped events from this device (SYN_DROPPED): let go of every button smooly
    // holds as down that `down(code)` says is up now, as if its lost release had arrived.
    template <class Down> void resyncButtons(uint32_t devId, Down&& down, double now);
    // One frame (or a timed wake-up). Returns how long until it wants the next tick:
    // 0 = at the next frame, kIdle = nothing pending. `mods`: the modifiers held now, sampled
    // by the caller, or kModsAsk / kModsUnknown.
    double tick(double now, double dtMs, int mods = kModsAsk);
    // Does the next tick read the modifiers (the glide guards, or zoom waiting to see
    // whether the user holds Ctrl)? The caller samples them only then.
    bool tickNeedsMods() const;
    bool parked = true;            // the frame thread is not running frames (set by it)

    // Exposed for the tests.
    ScrollAxis axV, axH;
    int  pressedButton() const { return pBtn_; }

private:
    Host& h_;
    Config s_;
    std::vector<BtnMap> maps_;
    std::vector<DevProfile> devProfs_;
    bool devDecides_ = false;
    int  excl_ = 0;
    bool capture_ = false;
    bool kick_ = false;

    // output batch (pointer), flushed once per report / frame
    input_event pb_[96]; int pn_ = 0;
    void push(int type, int code, int value);
    void flush();
    void wheelOut(bool horiz, int units);       // REL_*_HI_RES + legacy detents as they add up

    // wheel state
    double accV_ = 0, accH_ = 0, loV_ = 0, loH_ = 0;
    WheelAccel burstV_, burstH_; double lastV_ = -1, lastH_ = -1;
    int slowLeftV_ = 0, slowLeftH_ = 0;   // hi-res units left in a notch that began slow (Precision)
    bool glideWheel_ = false, glideZoom_ = false, glideWhole_ = false;
    int  glideMods_ = 0, glideKeep_ = 0;
    double moveSinceNotch_ = 0;
    double stopAt_ = 0; int stopDir_ = 0, stopAcc_ = 0;
    int btnWheelAcc_ = 0, btnWheelBtn_ = 0, btnWheelAct_ = 0; uint32_t btnWheelDev_ = 0;
    int pageWheelAcc_ = 0, pageWheelMod_ = 0;
    int tiltDir_ = 0; double tiltLast_ = -1e18, tiltNext_ = 0;

    // per-device physical button ownership
    struct DevState {
        uint32_t id = 0;
        unsigned downMask = 0, swallowUp = 0;
        double upAt[10] = {};
        bool chatter[10] = {};
        double relDue[10] = {};             // debounce: a native release held back until then (0 none)
        uint16_t relCode[10] = {};
        std::vector<uint16_t> fwdBtns;
        std::vector<uint16_t> keysDown;     // keyboard keys on this mouse node, held on the virtual keyboard
    };
    std::vector<DevState> devs_;
    DevState& devState(uint32_t id);
    bool anyOtherFwd(uint32_t skipId, uint16_t code) const;
    void recomputeDownMask();
    void forwardBtn(DevState& dev, uint16_t code, int32_t value);
    bool relAny_ = false;                   // some DevState::relDue may be set
    double flushReleases(double now);       // sends the held-back releases due by now; the next due, or kIdle

    // buttons
    unsigned downMask_ = 0;
    int  pBtn_ = 0, pDrag_ = 0, pHoldAct_ = 0, pHoldCombo_ = 0;
    uint32_t pDev_ = 0;
    BtnMap pMap_;
    bool pHasMap_ = false;
    uint64_t settingsGen_ = 0, pGen_ = 0, lastClickGen_ = 0;
    std::wstring pHoldText_;
    double pDownAt_ = 0, pHoldMs_ = 220;
    bool pHoldRep_ = false, pHoldFired_ = false, pScrolled_ = false, pDragged_ = false, pPressFired_ = false;
    bool pPrecision_ = false;
    double holdRepNext_ = 0;
    int heldBtn_ = 0, heldKey_ = 0;             // a mouse button / modifier key a press keeps down
    DragStart dragStart_;
    int dragAccX_ = 0, dragAccY_ = 0;
    DragLock lock_;                                // Scroll & Navigate: scroll or swipe, per drag
    // Zoom = Ctrl + wheel. Ctrl goes out on the virtual keyboard and the wheel on the virtual
    // mouse: two devices, which the compositor doesn't promise to read in order, so a Ctrl
    // pressed and released around one wheel event in the same instant often arrived after it
    // (or its release before it) and the app scrolled instead of zooming. Ctrl is pressed
    // kZoomLeadMs before the first wheel event and held until kZoomHoldMs after the last.
    int    zoomQ_ = 0;                             // wheel units waiting to go out as zoom
    bool   zoomCtrl_ = false;                      // our Ctrl is down
    double zoomCtrlAt_ = 0, zoomCtrlUntil_ = 0;
    void   zoomKey(bool down);
    bool   zoomReady(double now, int& mods);       // Ctrl is down (ours, long enough, or the user's)
    DragStart capStart_; bool capDragged_ = false;
    int capBtn_ = 0, capCode_ = 0; uint32_t capDev_ = 0; bool capWheeled_ = false;   // a press taken by capture mode
    double dragVX_ = 0, dragVY_ = 0, dragLastT_ = 0;
    double dragWinT_ = 0, dragWinX_ = 0, dragWinY_ = 0;
    FlickActions flicks_;
    int gestDx_ = 0, gestDy_ = 0; bool gestFired_ = false, gestArmed_ = true; double gestLastT_ = 0;
    long trailX_ = 0, trailY_ = 0;
    std::vector<ShapePt> shapePts_;
    bool shapeOverflow_ = false;
    void recordShapePt(bool forceEndpoint = false);
    bool autoOn_ = false; int autoX_ = 0, autoY_ = 0;
    bool autoClickHeld_ = false, autoClickLatch_ = false; double autoClickNext_ = 0;
    int lastClickBtn_ = 0, lastClickMods_ = 0, lastClickWith_ = 0, clickLevel_ = 0; double lastClickAt_ = -1e18;
    int pendAct_ = 0, pendCombo_ = 0; std::wstring pendText_; double pendDeadline_ = 0;
    void flushPendingClick();
    // step queues, drained a step per frame
    int volQ_ = 0, tabQ_ = 0, deskQ_ = 0, pageQ_ = 0, undoQ_ = 0, brightQ_ = 0, appSwQ_ = 0;
    WheelActions customWheel_;
    bool appSwAlt_ = false, appSwEnd_ = false; int appSwBtn_ = 0; uint32_t appSwDev_ = 0;
    // pointer
    bool precToggle_ = false;
    double precRX_ = 0, precRY_ = 0, curveVel_ = 0, curveRX_ = 0, curveRY_ = 0, curveLastT_ = -1;
    double curveWinT_ = -1, curveWinDx_ = 0, curveWinDy_ = 0;
    smooly::ShakeDetector shake_;

    const BtnMap* mapAt(int i) const { return (i >= 0 && i < (int)maps_.size()) ? &maps_[i] : nullptr; }
    bool activePan() const;
    bool autoMoving() const;
    int  pickMap(int btn, int mods, int with) const;
    int  heldOther(int btn) const;
    int  holdMs(const BtnMap* m) const;
    int  dblMs(const BtnMap* m) const;
    int  dragPx() const;
    int  gestPx() const;
    double stepPx() const;
    double hMul() const;
    double deskMul() const;

    bool onPress(int b, double now, uint32_t devId);
    bool onRelease(int b, double now, uint32_t devId, double evNow);
    void onMotion(int& dx, int& dy, double now);
    void onWheel(bool horiz, int delta, double now, uint32_t devId);   // now: the report's event time
    void dropPressEffects();
    void fire(int a, int combo, const std::wstring& text);
    void queueScroll(ScrollAxis& ax, double dist, double cap, const Curve& c);
    int  gestSlot(const BtnMap* m, double dx, double dy) const;
    bool tiltDue(int dir, double now, int action = 0);
};


template <class Down> void Core::resyncButtons(uint32_t devId, Down&& down, double now) {
    Report r;
    bool seen[16] = {};
    for (const DevState& d : devs_) {
        if (d.id != devId) continue;
        for (int code = BTN_MOUSE; code < BTN_MOUSE + 16 && r.nbtn < 16; code++) {
            if (down(code)) continue;
            bool held = false;
            for (uint16_t f : d.fwdBtns) if (f == code) held = true;
            const int b = buttonOfCode(code);
            if (b && (d.downMask & (1u << b)) && !seen[b]) {
                bool other = false;              // BTN_SIDE / BTN_BACK are one button
                for (int c2 = BTN_MOUSE; c2 < BTN_MOUSE + 16; c2++) if (c2 != code && buttonOfCode(c2) == b && down(c2)) other = true;
                if (!other) { held = true; seen[b] = true; }
            }
            if (held) r.btn[r.nbtn++] = { (uint16_t)code, 0 };
        }
        break;
    }
    if (r.nbtn) { r.evMs = now; onReport(r, now, devId); }
}

}} // namespace smooly::lnx
