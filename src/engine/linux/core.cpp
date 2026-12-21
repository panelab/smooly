#include "core.h"
#include "store.h"   // clampIdx
#include <algorithm>
#include <cstring>

namespace smooly { namespace lnx {

namespace {
int btnOf(int code) { return buttonOfCode(code); }
int iabs(int v) { return v < 0 ? -v : v; }
// The action that gives a button its native click back (kButtonActions / internal codes).
int nativeClick(int b) {
    switch (b) { case 1: return ACT_NATIVE_LEFT; case 2: return ACT_NATIVE_RIGHT; case 3: return 1; case 4: return 4; case 5: return 5; }
    return 6;
}
bool isMouseBtnAction(int a) { return a == 1 || a == 4 || a == 5; }
int modKey(int a) {   // the key a "Hold Ctrl/Shift/Alt/Win" action keeps down
    switch (a) { case 10: return KEY_LEFTCTRL; case 11: return KEY_LEFTSHIFT; case 12: return KEY_LEFTALT; case 13: return KEY_LEFTMETA; }
    return 0;
}
const int kDblFallbackMs = 400;   // "Windows setting": GTK's and KDE's default double-click time
} // namespace

Core::Core(Host& h) : h_(h) { shapePts_.reserve(4000); }

void Core::setSettings(Config cfg, std::vector<BtnMap> maps) { swapSettings(cfg, maps); }
void Core::swapSettings(Config& cfg, std::vector<BtnMap>& maps) {
    const bool wasCurve = s_.curve != 0;
    std::swap(s_, cfg);
    std::swap(maps_, maps);
    ++settingsGen_;
    lastClickBtn_ = 0; lastClickMods_ = 0; lastClickWith_ = 0; clickLevel_ = 0; lastClickGen_ = 0;
    if (wasCurve && !s_.curve) {
        curveVel_ = curveRX_ = curveRY_ = 0.0;
        curveWinDx_ = curveWinDy_ = 0.0;
        curveLastT_ = curveWinT_ = -1.0;
    }
    if (!s_.enabled) reset();
}
bool Core::useDevProfile(int prof) {
    if (!devDecides_) return false;
    for (auto& p : devProfs_)
        if (p.prof == prof && p.valid) { p.valid = false; swapSettings(p.cfg, p.maps); return true; }   // swaps: no allocation here
    return false;
}
void Core::setExcl(int flags) {
    if (flags == excl_) return;
    excl_ = flags;
    stopGlide();   // momentum never carries into another app
}
bool Core::activePan() const {
    return pBtn_ && pDragged_ && (pDrag_ == 1 || pDrag_ == 2 || (pDrag_ == 18 && lock_.mode == DragLock::Scroll));
}
bool Core::autoMoving() const {
    return autoOn_ && (std::fabs((double)autoX_) > kAutoDeadPx || std::fabs((double)autoY_) > kAutoDeadPx);
}
void Core::stopGlide() {
    if (!glideWheel_ && (activePan() || autoOn_)) return;
    stopAxis(axV); stopAxis(axH);
    accV_ = accH_ = 0.0;
    glideWheel_ = false; glideZoom_ = false; glideWhole_ = false; glideKeep_ = 0;
}

// ---- output -----------------------------------------------------------------------
void Core::push(int type, int code, int value) {
    if (pn_ >= (int)(sizeof pb_ / sizeof pb_[0]) - 1) flush();
    input_event& e = pb_[pn_++];
    e.time.tv_sec = 0; e.time.tv_usec = 0;
    e.type = (uint16_t)type; e.code = (uint16_t)code; e.value = value;
}
void Core::flush() {
    if (!pn_) return;
    input_event& e = pb_[pn_++];
    e.time.tv_sec = 0; e.time.tv_usec = 0; e.type = EV_SYN; e.code = SYN_REPORT; e.value = 0;
    h_.pointer(pb_, pn_);
    pn_ = 0;
}
// Hi-res units out, plus a legacy detent each time they add up to 120 (what hid-input
// does for a real hi-res mouse, so clients that never learned hi-res still scroll).
void Core::wheelOut(bool horiz, int units) {
    if (!units) return;
    push(EV_REL, horiz ? REL_HWHEEL_HI_RES : REL_WHEEL_HI_RES, units);
    double& lo = horiz ? loH_ : loV_;
    lo += units;
    int d = (int)(lo / 120.0);
    if (d) { lo -= d * 120.0; push(EV_REL, horiz ? REL_HWHEEL : REL_WHEEL, d); }
}

// ---- settings helpers ---------------------------------------------------------------
int Core::holdMs(const BtnMap* m) const {
    if (m && m->holdDly) return kHoldDelayMs[clampIdx(m->holdDly - 1, 4, 1)];
    return kHoldDelayMs[clampIdx(s_.holdDelay, 4, 1)];
}
int Core::dblMs(const BtnMap* m) const {
    int i = (m && m->dblSpd) ? clampIdx(m->dblSpd - 1, 4, 1) : clampIdx(s_.dblSpeed, 4, 1);
    return i == 3 ? kDblFallbackMs : kDblClickMs[i];
}
int Core::dragPx() const { return kDragZonePx[clampIdx(s_.dragZone, 4, 1)]; }
int Core::gestPx() const { int g = kGestureMinPx + (dragPx() - 6) * 2; return g < 12 ? 12 : g; }
double Core::stepPx() const { int v = s_.speedPx; return v < 30 ? 30.0 : v > 600 ? 600.0 : (double)v; }
double Core::hMul() const { return kHSpeedMul[clampIdx(s_.hspeed, 4, 1)]; }
double Core::deskMul() const { return kDeskDistMul[clampIdx(s_.deskDist, 3, 1)]; }

// The map a press belongs to: the most specific one whose modifiers and chord partner
// match (Ctrl + Back beats Back). A plain left or right click is never managed.
int Core::pickMap(int btn, int mods, int with) const {
    if (!s_.buttonsOn) return -1;                       // Buttons off: every button is stock
    int best = -1, bestScore = -1;
    for (int i = 0; i < (int)maps_.size(); i++) {
        const BtnMap& m = maps_[i];
        if (m.button != btn) continue;
        if (m.with && m.with != with) continue;
        if (m.mods && m.mods != mods) continue;
        if (btn <= 2 && !m.mods && !m.with) continue;
        int sc = (m.with ? 2 : 0) + (m.mods ? 1 : 0);
        if (sc > bestScore) { best = i; bestScore = sc; }
    }
    return best;
}
int Core::heldOther(int btn) const {
    if (pBtn_ && pBtn_ != btn) return pBtn_;
    for (int b = 1; b <= 5; b++) if (b != btn && (downMask_ & (1u << b))) return b;
    return 0;
}
int Core::gestSlot(const BtnMap* m, double dx, double dy) const {
    int oct = shapeOctant(dx, dy);    // 0 R 1 DR 2 D 3 DL 4 L 5 UL 6 U 7 UR
    static const int k8[8] = { T_GR, T_GDR, T_GD, T_GDL, T_GL, T_GUL, T_GU, T_GUR };
    if ((oct & 1) && m->act[k8[oct]]) return k8[oct];
    if (std::fabs(dx) >= std::fabs(dy)) return dx > 0 ? T_GR : T_GL;
    return dy > 0 ? T_GD : T_GU;
}

void Core::queueScroll(ScrollAxis& ax, double dist, double cap, const Curve& c) {
    planScroll(ax, dist, cap, c);
    kick_ = true;
}

Core::DevState& Core::devState(uint32_t id) {
    for (auto& d : devs_) if (d.id == id) return d;
    DevState d;
    d.id = id;
    devs_.push_back(std::move(d));
    return devs_.back();
}
bool Core::anyOtherFwd(uint32_t skipId, uint16_t code) const {
    for (const auto& d : devs_) {
        if (d.id == skipId) continue;
        if (std::find(d.fwdBtns.begin(), d.fwdBtns.end(), code) != d.fwdBtns.end()) return true;
    }
    return false;
}
void Core::recomputeDownMask() {
    unsigned m = 0;
    for (const auto& d : devs_) m |= d.downMask;
    downMask_ = m;
}
void Core::forwardBtn(DevState& dev, uint16_t code, int32_t value) {
    if (value == 1) {
        if (std::find(dev.fwdBtns.begin(), dev.fwdBtns.end(), code) == dev.fwdBtns.end()) {
            const bool alreadyDown = anyOtherFwd(dev.id, code);
            dev.fwdBtns.push_back(code);
            if (!alreadyDown) push(EV_KEY, code, 1);
        }
    } else if (value == 0) {
        dev.fwdBtns.erase(std::remove(dev.fwdBtns.begin(), dev.fwdBtns.end(), code), dev.fwdBtns.end());
        if (!anyOtherFwd(dev.id, code)) push(EV_KEY, code, 0);
    }
}

// Debounce for a button the app gets: its release waits out the window, and a press
// inside it was the contact bouncing, so the app keeps seeing it held.
double Core::flushReleases(double now) {
    if (!relAny_) return kIdle;
    relAny_ = false;
    double next = kIdle;
    for (auto& d : devs_)
        for (int b = 0; b < 10; b++) {
            if (d.relDue[b] <= 0.0) continue;
            if (now >= d.relDue[b]) { d.relDue[b] = 0.0; forwardBtn(d, d.relCode[b], 0); }
            else { relAny_ = true; next = std::min(next, d.relDue[b]); }
        }
    return next;
}

void Core::recordShapePt(bool forceEndpoint) {
    static const size_t kMaxShapePts = 4000;
    static const long long kShapeMinStepSq = 16;   // 4 counts: filters high-rate micro-steps without losing corners
    if (shapeOverflow_) return;
    if (shapePts_.empty()) shapePts_.push_back({ 0, 0 });
    const ShapePt cur{ trailX_, trailY_ };
    const ShapePt& last = shapePts_.back();
    const long long dx = cur.x - last.x, dy = cur.y - last.y;
    if (dx == 0 && dy == 0) return;
    if (!forceEndpoint && dx * dx + dy * dy < kShapeMinStepSq) return;
    if (shapePts_.size() >= 2) {
        const ShapePt& prev = shapePts_[shapePts_.size() - 2];
        const int o1 = shapeOctant((double)(last.x - prev.x), (double)(last.y - prev.y));
        const int o2 = shapeOctant((double)dx, (double)dy);
        const int oAll = shapeOctant((double)(cur.x - prev.x), (double)(cur.y - prev.y));
        if (o1 == o2 && o1 == oAll) { shapePts_.back() = cur; return; }
    }
    if (shapePts_.size() >= kMaxShapePts) { shapeOverflow_ = true; return; }
    shapePts_.push_back(cur);
}

void Core::flushPendingClick() {
    if (!pendAct_) return;
    const int a = pendAct_, c = pendCombo_;
    std::wstring t = std::move(pendText_);
    pendAct_ = 0; pendCombo_ = 0; pendText_.clear(); pendDeadline_ = 0;
    lastClickBtn_ = 0; lastClickMods_ = 0; lastClickWith_ = 0; clickLevel_ = 0;
    fire(a, c, t);
}

// ---- actions ------------------------------------------------------------------------
void Core::fire(int a, int combo, const std::wstring& text) {
    if (a <= 0 || a == 6) return;                       // Default (nothing to give back) / None
    switch (a) {
    case ACT_PRECISION:                                  // we own the device: just scale the deltas
        precToggle_ = !precToggle_; precRX_ = precRY_ = 0;
        h_.notify(precToggle_ ? L"Precision mode on" : L"Precision mode off");
        return;
    case ACT_AUTOCLICK: autoClickLatch_ = !autoClickLatch_; autoClickNext_ = 0; kick_ = true; return;
    case ACT_FIND: h_.shake(kShakeHoldMs * 1.5); return;
    case ACT_PAUSE: { Cmd c; c.kind = Cmd::Pause; h_.run(std::move(c)); return; }
    case ACT_STOPSCROLL: stopAxis(axV); stopAxis(axH); accV_ = accH_ = 0.0; glideWheel_ = glideZoom_ = glideWhole_ = false; glideKeep_ = 0; kick_ = true; return;   // a finger on the trackpad
    }
    Cmd c; c.kind = Cmd::Act; c.a = a; c.b = combo;
    if (actTakesText(a)) c.text = text;
    h_.run(std::move(c));
}

// End the active press's side effects without firing anything.
void Core::dropPressEffects() {
    if (heldBtn_) { Cmd c; c.kind = Cmd::BtnUp; c.a = heldBtn_; h_.run(std::move(c)); heldBtn_ = 0; }
    if (heldKey_) { Cmd c; c.kind = Cmd::KeyUp; c.a = heldKey_; h_.run(std::move(c)); heldKey_ = 0; }
    if (appSwBtn_ && pBtn_ && appSwBtn_ == pBtn_ && appSwDev_ == pDev_) {
        if (appSwAlt_) { Cmd c; c.kind = Cmd::KeyUp; c.a = KEY_LEFTALT; h_.run(std::move(c)); appSwAlt_ = false; }
        appSwQ_ = 0; appSwEnd_ = false; appSwBtn_ = 0; appSwDev_ = 0;
    }
    autoClickHeld_ = false; autoOn_ = false; pPrecision_ = false; holdRepNext_ = 0;
    shapePts_.clear(); shapeOverflow_ = false;
}

void Core::onDeviceRemoved(uint32_t devId) {
    if (pBtn_ && pDev_ == devId) {
        const bool wasPan = activePan();
        dropPressEffects();
        if (wasPan) { stopAxis(axV); stopAxis(axH); accV_ = accH_ = 0.0; }
        pBtn_ = 0; pDev_ = 0; pPressFired_ = false; pHasMap_ = false;
    }
    if (appSwBtn_ && appSwDev_ == devId) {
        if (appSwAlt_) { Cmd c; c.kind = Cmd::KeyUp; c.a = KEY_LEFTALT; h_.run(std::move(c)); appSwAlt_ = false; }
        appSwQ_ = 0; appSwEnd_ = false; appSwBtn_ = 0; appSwDev_ = 0;
    }
    if (btnWheelBtn_ && btnWheelDev_ == devId) {
        btnWheelAcc_ = 0; btnWheelBtn_ = 0; btnWheelAct_ = 0; btnWheelDev_ = 0;
    }
    if (capBtn_ && capDev_ == devId) {
        capBtn_ = 0; capDev_ = 0;
        h_.captured(capCode_ | kCapUp);
    }
    for (auto it = devs_.begin(); it != devs_.end(); ++it) {
        if (it->id != devId) continue;
        for (uint16_t code : it->fwdBtns)
            if (!anyOtherFwd(devId, code)) push(EV_KEY, code, 0);
        if (!it->keysDown.empty()) {                 // keys held on the unplugged mouse let go too
            input_event kb[17]; int n = 0;
            for (uint16_t code : it->keysDown) {
                if (n == 16) break;
                input_event& e = kb[n++]; e.time.tv_sec = 0; e.time.tv_usec = 0;
                e.type = EV_KEY; e.code = code; e.value = 0;
            }
            input_event& e = kb[n++]; e.time.tv_sec = 0; e.time.tv_usec = 0; e.type = EV_SYN; e.code = SYN_REPORT; e.value = 0;
            h_.keyboard(kb, n);
        }
        devs_.erase(it);
        break;
    }
    recomputeDownMask();
    flush();
}

void Core::reset() {
    flushReleases(INFINITY); flush();                   // held-back releases go out now
    for (auto& d : devs_) d.swallowUp = 0;
    if (pBtn_) {   // its release still comes: swallow it, its press never reached the app
        dropPressEffects();
        devState(pDev_).swallowUp |= 1u << pBtn_;
        pBtn_ = 0; pDev_ = 0; pPressFired_ = false; pHasMap_ = false;
    }
    if (appSwAlt_) { Cmd c; c.kind = Cmd::KeyUp; c.a = KEY_LEFTALT; h_.run(std::move(c)); appSwAlt_ = false; }
    appSwEnd_ = false; appSwBtn_ = 0; appSwDev_ = 0;
    autoClickLatch_ = false; precToggle_ = false;
    pendAct_ = 0; pendCombo_ = 0; pendText_.clear(); pendDeadline_ = 0;
    lastClickBtn_ = 0; lastClickMods_ = 0; lastClickWith_ = 0; clickLevel_ = 0;
    volQ_ = tabQ_ = deskQ_ = pageQ_ = undoQ_ = brightQ_ = appSwQ_ = 0;
    customWheel_.clear();
    btnWheelAcc_ = 0; btnWheelBtn_ = 0; btnWheelAct_ = 0; btnWheelDev_ = 0;
    pageWheelAcc_ = 0; pageWheelMod_ = 0;
    stopAxis(axV); stopAxis(axH); glideWheel_ = glideZoom_ = glideWhole_ = false; glideKeep_ = 0;
    accV_ = accH_ = 0;
    zoomQ_ = 0;
    if (zoomCtrl_) zoomKey(false);
    curveVel_ = curveRX_ = curveRY_ = 0.0;
    curveWinDx_ = curveWinDy_ = 0.0;
    curveLastT_ = curveWinT_ = -1.0;
}

bool Core::busy() const {
    return axV.rem != 0.0 || axH.rem != 0.0 || pBtn_ || pendAct_ || relAny_ || autoMoving() || autoClickHeld_ || autoClickLatch_
        || volQ_ || tabQ_ || deskQ_ || pageQ_ || undoQ_ || brightQ_ || !customWheel_.empty() || appSwQ_ || appSwEnd_
        || zoomQ_ || zoomCtrl_;
}

static const double kZoomLeadMs = 8.0;     // Ctrl down this long before the first zoom wheel event
static const double kZoomHoldMs = 120.0;   // ...and up this long after the last
void Core::zoomKey(bool down) {
    input_event k[2] = {};
    k[0].type = EV_KEY; k[0].code = KEY_LEFTCTRL; k[0].value = down ? 1 : 0;
    k[1].type = EV_SYN; k[1].code = SYN_REPORT;
    h_.keyboard(k, 2);
    zoomCtrl_ = down;
}
bool Core::zoomReady(double now, int& mods) {
    if (zoomCtrl_) return now - zoomCtrlAt_ >= kZoomLeadMs;
    if (mods == kModsAsk) mods = h_.mods();
    if (mods == kModsUnknown) return false;                   // not sampled this frame: decide on the next
    if (mods & 1) return true;                                // the user holds Ctrl already
    zoomKey(true); zoomCtrlAt_ = now;
    return false;
}

// ---- input --------------------------------------------------------------------------
bool Core::onReport(const Report& r, double now, uint32_t devId) {
    kick_ = false;
    if (relAny_) flushReleases(now);
    const bool off = !s_.enabled, exclAll = (excl_ & 3) == 3;
    if ((off || exclAll) && !pBtn_) {
        // Master switch off, or the app in front is set to "Ignore everything": hands
        // off. The one exception is a button whose Click is "Pause smooly": it has to be
        // able to resume.
        for (int i = 0; i < r.nbtn; i++) {
            const KeyEv& k = r.btn[i];
            if (k.value == 2) continue;
            int b = btnOf(k.code);
            DevState& dev = devState(devId);
            if (off && b >= 3 && k.value == 1) {
                bool hit = false;
                for (auto& m : maps_) if (m.button == b && !m.mods && !m.with && m.act[T_CLICK] == ACT_PAUSE) hit = true;
                if (hit) { dev.swallowUp |= 1u << b; Cmd c; c.kind = Cmd::Pause; h_.run(std::move(c)); continue; }
            }
            if (b && k.value == 0 && (dev.swallowUp & (1u << b))) { dev.swallowUp &= ~(1u << b); dev.downMask &= ~(1u << b); recomputeDownMask(); continue; }
            if (b && k.value == 1) { dev.downMask |= 1u << b; recomputeDownMask(); }
            if (b && k.value == 0) { dev.downMask &= ~(1u << b); recomputeDownMask(); }
            forwardBtn(dev, k.code, k.value);
        }
        if (r.dx) push(EV_REL, REL_X, r.dx);
        if (r.dy) push(EV_REL, REL_Y, r.dy);
        for (int i = 0; i < r.nother; i++) push(r.other[i].type, r.other[i].code, r.other[i].value);
        wheelOut(false, r.wheel);
        wheelOut(true, r.hwheel);
        flush();
    } else {
        const double evNow = r.evMs >= 0.0 ? r.evMs : now;
        for (int i = 0; i < r.nbtn; i++) {
            const KeyEv& k = r.btn[i];
            if (k.value == 2) continue;                       // autorepeat means nothing for a button
            int b = btnOf(k.code);
            bool swallowed = b ? (k.value ? onPress(b, now, devId) : onRelease(b, now, devId, evNow)) : false;
            if (swallowed) continue;
            DevState& dev = devState(devId);
            if (b && !k.value && s_.debounce) {               // held back: flushReleases() sends it
                dev.relDue[b] = now + kDebounceMs[clampIdx(s_.debounce, 3, 0)]; dev.relCode[b] = k.code;
                relAny_ = true; kick_ = true;
                continue;
            }
            forwardBtn(dev, k.code, k.value);
        }
        int dx = r.dx, dy = r.dy;
        if (dx || dy) onMotion(dx, dy, evNow);
        if (dx) push(EV_REL, REL_X, dx);
        if (dy) push(EV_REL, REL_Y, dy);
        for (int i = 0; i < r.nother; i++) push(r.other[i].type, r.other[i].code, r.other[i].value);
        // Event time: two reports in one read() are still their real interval apart.
        if (r.wheel)  onWheel(false, r.wheel, evNow, devId);
        if (r.hwheel) onWheel(true, r.hwheel, evNow, devId);
        flush();
    }
    if (r.nkey) {                                             // keyboard keys on a mouse node
        input_event kb[17]; int n = 0;
        auto& held = devState(devId).keysDown;
        for (int i = 0; i < r.nkey; i++) {
            input_event& e = kb[n++]; e.time.tv_sec = 0; e.time.tv_usec = 0;
            e.type = EV_KEY; e.code = r.key[i].code; e.value = r.key[i].value;
            if (e.value == 1) { if (std::find(held.begin(), held.end(), e.code) == held.end()) held.push_back(e.code); }
            else if (e.value == 0) held.erase(std::remove(held.begin(), held.end(), e.code), held.end());
        }
        input_event& e = kb[n++]; e.time.tv_sec = 0; e.time.tv_usec = 0; e.type = EV_SYN; e.code = SYN_REPORT; e.value = 0;
        h_.keyboard(kb, n);
    }
    bool wake = kick_ && parked;
    if (wake) parked = false;
    kick_ = false;
    return wake;
}

bool Core::onPress(int b, double now, uint32_t devId) {
    DevState& dev = devState(devId);
    if (s_.debounce) {   // a press within a few ms of the same button's release is the contact bouncing
        if (dev.relDue[b] > 0.0) {                            // its release is still held back: never sent
            dev.relDue[b] = 0.0;
            dev.downMask |= 1u << b;
            recomputeDownMask();
            return true;
        }
        if (dev.upAt[b] > 0 && now - dev.upAt[b] < kDebounceMs[clampIdx(s_.debounce, 3, 0)]) { dev.chatter[b] = true; return true; }
    }
    dev.downMask |= 1u << b;
    recomputeDownMask();
    if (b <= 2 && glideWheel_) stopGlide();                   // a click stops a glide dead
    const int mods = h_.mods();
    const int with = heldOther(b);
    // Buttons page: report it and keep it from the app. A plain left or right click stays
    // the app's (the field says why it can't be added); with a modifier or another button
    // held it is a combination to add, as on Windows and macOS.
    if (capture_ && (b >= 3 || mods || with)) {
        capCode_ = b | (mods << 4) | (with << 8); capBtn_ = b; capDev_ = devId; capStart_ = {}; capDragged_ = false; capWheeled_ = false;
        h_.captured(capCode_);
        dev.swallowUp |= 1u << b;
        return true;
    }
    if (excl_ & 2) return false;                              // the app opted out of button remaps
    const int mi = pickMap(b, mods, with);
    const BtnMap* m = mapAt(mi);
    bool needs = m && (m->act[T_CLICK] || m->act[T_DBL] || m->act[T_TRI] || m->act[T_HOLD] || m->act[T_REL] || m->drag || m->scroll);
    if (!needs) return false;
    // A pending single click on a different binding can no longer become a multi-click: resolve it in order.
    if (pendAct_ && (b != lastClickBtn_ || m->mods != lastClickMods_ || m->with != lastClickWith_))
        flushPendingClick();
    // A press already in progress is taken over: its effects end now and its release
    // is swallowed, since its down never reached the app either.
    if (pBtn_) { if (pBtn_ != b || pDev_ != devId) devState(pDev_).swallowUp |= 1u << pBtn_; dropPressEffects(); }
    pBtn_ = b; pDev_ = devId; pMap_ = *m; pHasMap_ = true; pGen_ = settingsGen_; pDownAt_ = now;
    pHoldFired_ = pScrolled_ = pDragged_ = pPressFired_ = false;
    pHoldAct_ = pMap_.act[T_HOLD]; pHoldCombo_ = pMap_.key[T_HOLD]; pDrag_ = pMap_.drag;
    if (actTakesText(pHoldAct_)) pHoldText_ = pMap_.txt[T_HOLD]; else pHoldText_.clear();
    pHoldMs_ = holdMs(&pMap_); pHoldRep_ = repeatHold(pMap_.act[T_HOLD], pMap_.rep);
    pPrecision_ = false; holdRepNext_ = 0;
    // Fire a click as early as possible: when nothing else this
    // button could become (no double/triple, hold, release, drag or scroll), act on the press.
    bool pressFire = pMap_.act[T_CLICK] != 0 && !pMap_.act[T_DBL] && !pMap_.act[T_TRI] && !pMap_.act[T_HOLD]
                     && !pMap_.act[T_REL] && !pMap_.drag && !pMap_.scroll;
    if (pressFire) {
        pPressFired_ = true;
        int a = pMap_.act[T_CLICK];
        if (actIsModifier(a)) { heldKey_ = modKey(a); Cmd c; c.kind = Cmd::KeyDown; c.a = heldKey_; h_.run(std::move(c)); }
        else if (a == ACT_AUTOCLICK) { autoClickHeld_ = true; autoClickNext_ = 0; kick_ = true; }
        else fire(a, pMap_.key[T_CLICK], pMap_.txt[T_CLICK]);
        return true;
    }
    dragStart_ = {}; dragAccX_ = dragAccY_ = 0;
    lock_.reset();
    flicks_ = {}; gestDx_ = gestDy_ = 0; gestFired_ = false; gestArmed_ = true; gestLastT_ = now;
    trailX_ = trailY_ = 0;
    autoX_ = autoY_ = 0;
    btnWheelAcc_ = 0; btnWheelBtn_ = 0; btnWheelAct_ = 0; btnWheelDev_ = 0;
    shapePts_.clear(); shapeOverflow_ = false;
    if (pDrag_ == 14) shapePts_.push_back({ 0, 0 });
    if (pDrag_ == 6 || pDrag_ == 13) pHoldAct_ = 0;   // these own the button: no Hold
    if (pDrag_ == 6) { pPrecision_ = true; precRX_ = precRY_ = 0; }
    if (pHoldAct_) kick_ = true;
    return true;
}

bool Core::onRelease(int b, double now, uint32_t devId, double evNow) {
    DevState& dev = devState(devId);
    if (s_.debounce) {
        if (dev.chatter[b]) { dev.chatter[b] = false; return true; }
        dev.upAt[b] = now;
    }
    dev.downMask &= ~(1u << b);
    recomputeDownMask();
    if (b == btnWheelBtn_ && devId == btnWheelDev_) {
        btnWheelAcc_ = 0; btnWheelBtn_ = 0; btnWheelAct_ = 0; btnWheelDev_ = 0;
    }
    if (b == appSwBtn_ && devId == appSwDev_ && (appSwAlt_ || appSwQ_)) { appSwEnd_ = true; appSwBtn_ = 0; appSwDev_ = 0; kick_ = true; }   // letting go picks the app
    if (b == capBtn_ && devId == capDev_) { capBtn_ = 0; capDev_ = 0; h_.captured(capCode_ | kCapUp); }   // a captured press ends
    if (dev.swallowUp & (1u << b)) { dev.swallowUp &= ~(1u << b); return true; }
    if (pBtn_ != b || pDev_ != devId) return false;
    const BtnMap snap = pMap_;
    const BtnMap* m = pHasMap_ ? &snap : nullptr;
    const uint64_t gen = pGen_;
    pBtn_ = 0; pDev_ = 0; pHasMap_ = false;
    const int da = pDrag_;
    if (pPressFired_) {                                       // already acted on the press
        pPressFired_ = false;
        if (heldKey_) { Cmd c; c.kind = Cmd::KeyUp; c.a = heldKey_; h_.run(std::move(c)); heldKey_ = 0; }
        autoClickHeld_ = false;
        return true;
    }
    if (heldBtn_) { Cmd c; c.kind = Cmd::BtnUp; c.a = heldBtn_; h_.run(std::move(c)); heldBtn_ = 0; }
    if (heldKey_) { Cmd c; c.kind = Cmd::KeyUp; c.a = heldKey_; h_.run(std::move(c)); heldKey_ = 0; }
    const bool wasAuto = autoOn_;
    autoClickHeld_ = false; autoOn_ = false; holdRepNext_ = 0;
    if (wasAuto && (accV_ != 0.0 || accH_ != 0.0)) kick_ = true;
    if (da == 6) { pPrecision_ = false; return true; }        // dedicated Precision button: no click
    if (da == 7) {
        if (gestFired_) return true;
        pDragged_ = false;   // a wobble too short to flick is still a click
    }
    if (da == 14 && pDragged_) {                              // Shapes: read what was drawn
        int slot = -1;
        if (m && !shapeOverflow_) {
            recordShapePt(true);
            if (!shapeOverflow_) {
                ShapeHit hit = readShape(shapePts_, gestPx());
                if (hit.n == 1) slot = gestSlot(m, hit.dx, hit.dy);
                else if (hit.shape >= 0 && m->act[T_SH0 + hit.shape]) slot = T_SH0 + hit.shape;
                if (slot >= 0) fire(m->act[slot], m->key[slot], m->txt[slot]);
            }
        }
        shapePts_.clear(); shapeOverflow_ = false;
        return true;
    }
    // Coast only if the hand was still moving at release.
    if (pDragged_ && (da == 1 || da == 2 || (da == 18 && lock_.mode == DragLock::Scroll)) && evNow - dragLastT_ < 40.0) {
        bool cV = planInertia(axV, dragVY_, kInertiaCap, kInertiaMinVel);
        bool cH = planInertia(axH, dragVX_, kInertiaCap, kInertiaMinVel);
        if (cV || cH) kick_ = true;
    }
    static const int slot[4] = { T_CLICK, T_DBL, T_TRI, T_REL };
    int act[4] = { 0, 0, 0, 0 };
    if (m) for (int i = 0; i < 4; i++) act[i] = m->act[slot[i]];
    if (!act[0]) act[0] = nativeClick(b);
    // "Release after hold": a long press acts when it ends.
    if (act[3] && !pScrolled_ && !pDragged_ && now - pDownAt_ >= pHoldMs_) {
        fire(act[3], m->key[T_REL], m->txt[T_REL]);
        return true;
    }
    if (pScrolled_ || pHoldFired_ || pDragged_) return true;
    // Click cycle: presses within the double-click window raise the level, capped by the
    // highest level this button has mapped. At the cap act now; below it, wait it out.
    // A press from an older settings generation cannot start or join a new profile's cycle.
    if (gen != settingsGen_) {
        if (pendAct_) flushPendingClick();
        static const std::wstring kNone;
        fire(act[0], m ? m->key[T_CLICK] : 0, m ? m->txt[T_CLICK] : kNone);
        return true;
    }
    const int curMods = m ? m->mods : 0;
    const int curWith = m ? m->with : 0;
    const int maxLevel = act[2] ? 3 : act[1] ? 2 : 1;
    const bool sameSeq = (b == lastClickBtn_ && curMods == lastClickMods_ && curWith == lastClickWith_ && lastClickGen_ == gen && now - lastClickAt_ <= dblMs(m));
    if (sameSeq) {
        if (clickLevel_ < maxLevel) clickLevel_++;
    } else {
        if (pendAct_) flushPendingClick();
        clickLevel_ = 1;
    }
    lastClickBtn_ = b; lastClickMods_ = curMods; lastClickWith_ = curWith; lastClickGen_ = gen; lastClickAt_ = now;
    int lvl = std::min(std::max(clickLevel_, 1), 3);
    int a = act[lvl - 1];
    int k = m ? m->key[slot[lvl - 1]] : 0;
    static const std::wstring kNone;
    const std::wstring& t = m ? m->txt[slot[lvl - 1]] : kNone;
    if (lvl >= maxLevel) {
        lastClickBtn_ = 0; lastClickMods_ = 0; lastClickWith_ = 0; clickLevel_ = 0;
        pendAct_ = 0; pendCombo_ = 0; pendText_.clear(); pendDeadline_ = 0;   // drop the lower level
        fire(a, k, t);
    } else {
        pendAct_ = a; pendCombo_ = k;
        if (actTakesText(a)) pendText_ = t; else pendText_.clear();
        pendDeadline_ = now + dblMs(m);
        kick_ = true;
    }
    return true;
}

void Core::onMotion(int& dx, int& dy, double now) {
    if (capBtn_ && !capDragged_ && capStart_.feed(dx, dy, kCapDragPx)) {
        capDragged_ = true;
        h_.captured(capCode_ | kCapDrag);
    }
    bool inDrag = false;
    if (pBtn_) {                                              // a managed button is held
        if (pPrecision_) {                                    // Precision: a smaller delta, the remainder kept
            double sx = dx * kPrecisionFactor + precRX_, sy = dy * kPrecisionFactor + precRY_;
            dx = (int)sx; dy = (int)sy; precRX_ = sx - dx; precRY_ = sy - dy;
            return;
        }
        const int da = pDrag_;
        if (da != 0 && dragLive(pScrolled_, pDragged_)) {
            const int zone = dragPx();
            const int inv = s_.invertDrag ? -1 : 1;
            const BtnMap* m = pHasMap_ ? &pMap_ : nullptr;
            if (da == 7 && m) {                               // Gesture (flick)
                if (!gestArmed_ && now - gestLastT_ > 140.0) { gestDx_ = gestDy_ = 0; gestArmed_ = true; }   // a pause re-arms
                gestLastT_ = now;
                gestDx_ += dx; gestDy_ += dy;
                if (gestArmed_ && std::hypot((double)gestDx_, (double)gestDy_) >= gestPx()) {
                    int sl = gestSlot(m, gestDx_, gestDy_);
                    if (flicks_.accept(m->act[sl])) fire(m->act[sl], m->key[sl], m->txt[sl]);   // act the moment the direction is clear
                    gestFired_ = true; gestArmed_ = false;
                }
            }
            if (da == 14) {                                   // Shapes: record the path
                trailX_ += dx; trailY_ += dy;
                recordShapePt();
            }
            if (pDragged_ || dragStart_.feed(dx, dy, zone)) {
                inDrag = true;
                bool first = !pDragged_;
                pDragged_ = true;
                int mode = da;
                if (da == 18) {                               // Scroll & Navigate: lock the direction first
                    const bool decided = lock_.feed(dx, dy);
                    if (lock_.mode == DragLock::Scroll) {
                        mode = 1;
                        if (decided) { dx = (int)lock_.bx; dy = (int)lock_.by; first = true; }   // pay the travel it took to decide
                    } else {
                        if (int s = lock_.swipeStep(decided ? 0 : dx, kNavPx * deskMul(), inv)) fire(s > 0 ? 4 : 5, 0, {});   // right = back
                        dx = dy = 0;                          // undecided or swiping: the pointer holds still
                        return;
                    }
                }
                switch (mode) {
                case 1: case 2: {                             // Scroll (frozen pointer) / Grab (pointer follows)
                    const double pu = kDragPanUnits * stepPx() / 150.0;
                    double uv = inv * dy * pu, uh = -inv * dx * pu;
                    if (first) {
                        dragVX_ = dragVY_ = 0.0;
                        dragWinX_ = dragWinY_ = 0.0;
                        dragWinT_ = now;
                    } else {
                        dragWinY_ += uv;
                        dragWinX_ += uh;
                        double dtm = now - dragWinT_;
                        if (dtm >= 0.5 - 1e-6) {
                            const double alpha = 1.0 - std::exp(-dtm / 2.0);
                            dragVY_ += alpha * (dragWinY_ / dtm - dragVY_);
                            dragVX_ += alpha * (dragWinX_ / dtm - dragVX_);
                            dragWinX_ = dragWinY_ = 0.0;
                            dragWinT_ = now;
                        }
                    }
                    dragLastT_ = now;
                    glideWheel_ = false; glideZoom_ = false; glideWhole_ = false; glideKeep_ = 0;
                    const Curve pan{ kDragGlideMs, kDragPanA, kDragPanB, kDragPanVs };
                    queueScroll(axV, uv, kInertiaCap, pan);
                    queueScroll(axH, uh, kInertiaCap, pan);
                    if (mode == 1) { dx = dy = 0; return; }   // Scroll (and Scroll & Navigate) freeze the pointer
                    break;
                }
                case 3: {                                     // switch desktop
                    dragAccX_ += inv * dx;
                    const int dp = (int)(kDeskPx * deskMul());
                    if (dragAccX_ >= dp) { dragAccX_ = 0; fire(23, 0, {}); }
                    else if (dragAccX_ <= -dp) { dragAccX_ = 0; fire(22, 0, {}); }
                    break;
                }
                case 4: if (first) fire(20, 0, {}); break;    // Task View / overview
                case 15: {                                    // Workspaces & Overview
                    dragAccX_ += inv * dx; dragAccY_ += inv * dy;
                    const int dp = (int)(kDeskPx * deskMul());
                    if (dragAccX_ >= dp) { dragAccX_ = 0; dragAccY_ = 0; fire(22, 0, {}); }   // push right: the workspace to the left
                    else if (dragAccX_ <= -dp) { dragAccX_ = 0; dragAccY_ = 0; fire(23, 0, {}); }
                    else if (!gestFired_ && std::abs(dragAccY_) >= dp * 0.6 && std::abs(dragAccY_) > 2 * std::abs(dragAccX_)) {
                        fire(dragAccY_ < 0 ? 20 : 21, 0, {}); // up: overview · down: show desktop
                        gestFired_ = true; dragAccY_ = 0;
                    }
                    break;
                }
                case 5: {                                     // navigate back / forward
                    dragAccX_ += inv * dx;
                    const int np = (int)(kNavPx * deskMul());
                    if (dragAccX_ >= np) { dragAccX_ = 0; fire(5, 0, {}); }
                    else if (dragAccX_ <= -np) { dragAccX_ = 0; fire(4, 0, {}); }
                    break;
                }
                case 8: {                                     // Autoscroll: offset from the anchor sets the speed
                    autoX_ = std::max(-400, std::min(400, autoX_ + inv * dx));
                    autoY_ = std::max(-400, std::min(400, autoY_ + inv * dy));
                    autoOn_ = true;
                    glideWheel_ = false; glideZoom_ = false; glideWhole_ = false; glideKeep_ = 0;
                    if (autoMoving()) kick_ = true;
                    break;
                }
                case 9: case 10: case 17: {                   // Zoom / Volume: travel in steps, up (or right) = more
                    if (da == 17) dragAccY_ += inv * dx;      // Zoom sideways: right = in
                    else          dragAccY_ -= inv * dy;
                    const int unit = da == 10 ? kVolumePx : kZoomDragPx;
                    int n = 0;
                    while (dragAccY_ >= unit)  { dragAccY_ -= unit; n++; }
                    while (dragAccY_ <= -unit) { dragAccY_ += unit; n--; }
                    if (n && da != 10) { zoomQ_ += n * 120; kick_ = true; }
                    else if (n) { volQ_ += n; kick_ = true; }
                    break;
                }
                case 11: case 12: break;                      // Move / Resize window: the compositor's job on Linux (Super + drag); the pointer moves
                // Rotate does nothing on Linux (uinput can't inject touch at a window); Gesture and
                // Shapes are read from the hand's travel (no trail overlay here).
                default: break;
                }
                // Everything here only reads the hand's travel, so the pointer moves along unless
                // "Keep the pointer still" is on (Scroll / Autoscroll held it above already).
                if (dragHoldsPointer(mode, s_.lockPointer)) { dx = dy = 0; return; }
            }
        }
    }
    // Normal pointer movement (nothing held, an unrelated mapped button with no drag,
    // or a drag that does not freeze the pointer).
    if (!inDrag) {
        if (glideWheel_) {                                    // moved away (or "Moving the mouse stops the glide")
            moveSinceNotch_ += iabs(dx) + iabs(dy);
            if (moveSinceNotch_ > (s_.stopMove ? kGlideNudgePx : kGlideLeaveCounts)) { moveSinceNotch_ = -1e12; stopGlide(); }
        }
    }
    if (s_.curve) {                                           // custom acceleration curve
        if (curveLastT_ < 0 || now - curveLastT_ > 80.0) {
            curveVel_ = 0.0;
            curveWinDx_ = curveWinDy_ = 0.0;
            curveWinT_ = now;
        } else {
            curveWinDx_ += dx;
            curveWinDy_ += dy;
            double dt = now - curveWinT_;
            if (dt >= 0.5 - 1e-6) {
                const double v = std::hypot(curveWinDx_, curveWinDy_) / dt;
                const double alpha = 1.0 - std::exp(-dt / 2.0);
                curveVel_ += alpha * (v - curveVel_);
                curveWinDx_ = curveWinDy_ = 0.0;
                curveWinT_ = now;
            }
        }
        curveLastT_ = now;
        double g = curveGain(curveVel_, s_.curveSens / 10.0, s_.curveAccel / 100.0, s_.curveCap / 10.0, s_.curveOffset);
        double fx = dx * g + curveRX_, fy = dy * g + curveRY_;
        dx = (int)fx; dy = (int)fy; curveRX_ = fx - dx; curveRY_ = fy - dy;
    }
    if (precToggle_) {
        double sx = dx * kPrecisionFactor + precRX_, sy = dy * kPrecisionFactor + precRY_;
        dx = (int)sx; dy = (int)sy; precRX_ = sx - dx; precRY_ = sy - dy;
    }
    // Shake reads the motion as it leaves smooly (after the curve and Precision), the
    // nearest Linux gets to pointer pixels: raw counts made a 3200 DPI mouse shake on
    // small aiming corrections and a Precision-slowed pointer shake 3x too easily.
    if (!inDrag && s_.shake && shake_.feed(dx, dy, now, s_.shakeSens))
        h_.shake(kShakeHoldMs);
}

// A held tilt streams events: the first fires, the rest autorepeat like a held key.
bool Core::tiltDue(int dir, double now, int action) {
    bool fresh = dir != tiltDir_ || now - tiltLast_ > kTiltGapMs;
    tiltLast_ = now;
    if (!fresh && (mediaToggle(action) || now < tiltNext_)) return false;
    tiltDir_ = dir;
    tiltNext_ = now + (fresh ? 2 * kTiltRepeatMs : kTiltRepeatMs);
    return true;
}

void Core::onWheel(bool horiz, int delta, double now, uint32_t devId) {
    if (!delta) return;
    moveSinceNotch_ = 0.0;
    const Config& c = s_;
    auto clearPageWheel = [&]() { pageWheelAcc_ = 0; pageWheelMod_ = 0; };
    if (capBtn_) { clearPageWheel(); if (!capWheeled_) { capWheeled_ = true; h_.captured(capCode_ | kCapScroll); } return; }   // Click and Scroll
    if (capture_ && horiz) { clearPageWheel(); h_.captured(delta > 0 ? 7 : 6); return; }
    const int mods = h_.mods();
    const bool ctrl = mods & 1, shift = mods & 2, alt = mods & 4;
    const int modAct = ctrl ? c.modCtrl : alt ? c.modAlt : 0;
    double notch = std::fabs((double)delta) / 120.0;
    if (notch > 4.0) notch = 4.0;

    // Click + Scroll: the active managed press, or a natively held left / right button
    // that has a scroll action of its own.
    const BtnMap* sm = nullptr;
    int sa = 0, sbtn = 0;
    uint32_t sdev = devId;
    if (pBtn_) { sm = pHasMap_ ? &pMap_ : nullptr; sbtn = pBtn_; sdev = pDev_; }
    else if (!(excl_ & 2)) {
        const DevState& dev = devState(devId);
        int pb = (dev.downMask & 2) ? 1 : (dev.downMask & 4) ? 2 : (downMask_ & 2) ? 1 : (downMask_ & 4) ? 2 : 0;
        if (pb) {
            sm = mapAt(pickMap(pb, mods, heldOther(pb)));
            sbtn = pb;
            if (!(dev.downMask & (1u << pb))) {
                for (const auto& d : devs_) if (d.downMask & (1u << pb)) { sdev = d.id; break; }
            }
        }
    }
    if (sm) sa = sm->scroll;
    if (!horiz && sa != 0) {
        pScrolled_ = true;
        pageWheelAcc_ = 0; pageWheelMod_ = 0;
        if (c.reverseCS) delta = -delta;
        const Curve cv = curveFor(c.smoothness, c.glide / 100.0);
        if (sa == 1) {                                        // horizontal: wheel up scrolls left
            double st = stepPx() * hMul();
            glideWheel_ = false; glideZoom_ = false; glideWhole_ = false; glideKeep_ = 0;
            queueScroll(axH, (delta > 0 ? -st : st) * notch, st * kMaxNotchStack, cv);
        } else if (sa == 2) {                                 // zoom: Ctrl + the same wheel
            zoomQ_ += delta; kick_ = true;
        } else if (sa == 3 || sa == 14) {                     // fast scroll / precise scroll
            int dir = delta > 0 ? 1 : -1; if (c.reverse) dir = -dir;
            double st = stepPx() * (sa == 3 ? (double)kSwiftMul : c.precise / 100.0);
            glideWheel_ = false; glideZoom_ = false; glideWhole_ = false; glideKeep_ = 0;
            queueScroll(axV, dir * st * notch, st * kMaxNotchStack, sa == 3 ? cv : curveFor(1, 1.0));
        } else {                                              // step actions: one per full notch
            if (sbtn != btnWheelBtn_ || sa != btnWheelAct_ || sdev != btnWheelDev_) {
                btnWheelAcc_ = 0; btnWheelBtn_ = sbtn; btnWheelAct_ = sa; btnWheelDev_ = sdev;
            }
            btnWheelAcc_ += delta;
            int n = btnWheelAcc_ / 120; btnWheelAcc_ -= n * 120;
            if (n) {
                switch (sa) {
                case 4: volQ_ += n; kick_ = true; break;      // up = louder
                // Capped: a free-spinning wheel queued dozens of steps that kept firing,
                // one a frame, long after the wheel stopped.
                case 5: tabQ_ = std::clamp(tabQ_ - n, -6, 6); kick_ = true; break;      // up = previous tab
                case 6: deskQ_ = std::clamp(deskQ_ - n, -3, 3); kick_ = true; break;    // up = desktop to the left
                case 7: brightQ_ += n; kick_ = true; break;   // up = brighter
                case 8:
                    if (appSwEnd_) {                          // finish an already-released gesture before starting a new one
                        while (appSwQ_) {
                            int o = appSwQ_ > 0 ? 1 : -1; appSwQ_ -= o;
                            if (!appSwAlt_) { Cmd k; k.kind = Cmd::KeyDown; k.a = KEY_LEFTALT; h_.run(std::move(k)); appSwAlt_ = true; }
                            Cmd k; k.kind = Cmd::Act; k.a = ACT_SHORTCUT; k.b = ((o > 0 ? 0 : 2) << 8) | 0x09;
                            h_.run(std::move(k));
                        }
                        if (appSwAlt_) { Cmd k; k.kind = Cmd::KeyUp; k.a = KEY_LEFTALT; h_.run(std::move(k)); appSwAlt_ = false; }
                        appSwEnd_ = false;
                    }
                    appSwQ_ -= n; appSwBtn_ = sbtn; appSwDev_ = sdev; kick_ = true;
                    break;                                    // down = next app (Alt+Tab held until release)
                case 9: undoQ_ += n; kick_ = true; break;     // up = undo, down = redo
                case 10:
                    customWheel_.push(*sm, n);
                    kick_ = true;
                    break;
                case 11: break;                               // Rotate (touch): no touch injection on Linux
                }
            }
        }
        return;
    }

    if (horiz && !(excl_ & 2)) {                              // tilt registered on the Buttons page
        int tb = delta > 0 ? 7 : 6;
        if (const BtnMap* m = mapAt(pickMap(tb, mods, 0))) {
            if (m->act[T_CLICK]) {
                clearPageWheel();
                if (tiltDue(tb == 7 ? 1 : -1, now, m->act[T_CLICK])) fire(m->act[T_CLICK], m->key[T_CLICK], m->txt[T_CLICK]);
                return;
            }
        }
    }
    if (horiz && c.tilt >= 1) {                               // tilt wheel not used for scrolling
        clearPageWheel();
        if (c.tilt == 1 || (excl_ & 3)) { wheelOut(true, delta); return; }
        int dir = delta > 0 ? 1 : -1; if (c.reverseH) dir = -dir;
        if (tiltDue(dir, now)) {
            int a = 0;
            switch (c.tilt) {
            case 2: a = dir > 0 ? 5 : 4;     break;           // right = Forward
            case 3: a = dir > 0 ? 102 : 103; break;           // right = next tab
            case 4: a = dir > 0 ? 23 : 22;   break;           // right = desktop to the right
            case 5: a = dir > 0 ? 14 : 15;   break;           // right = louder
            }
            fire(a, 0, {});
        }
        return;
    }

    if (excl_ & 1) { pageWheelAcc_ = 0; pageWheelMod_ = 0; wheelOut(horiz, delta); return; }   // the app opted out of smooth scrolling
    if (!c.scrollOn || c.smoothness == 0) {
        pageWheelAcc_ = 0; pageWheelMod_ = 0;
        // Smoothing off still honours the direction settings.
        bool flip = horiz ? c.reverseH != 0 : (c.reverse != 0 && !(ctrl || alt));
        wheelOut(horiz, flip ? -delta : delta);
        return;
    }
    // A modifier left on Native passes through UNSMOOTHED: Ctrl+wheel is zoom almost
    // everywhere, and a smoothed notch would be a dozen zoom steps.
    if (modAct == 0 && (ctrl || alt)) { pageWheelAcc_ = 0; pageWheelMod_ = 0; wheelOut(horiz, delta); return; }

    if (modAct == 4 && !horiz) {                              // Page by page
        const int pm = ctrl ? 1 : 4;
        if (pm != pageWheelMod_) { pageWheelAcc_ = 0; pageWheelMod_ = pm; }
        pageWheelAcc_ += delta;
        int n = pageWheelAcc_ / 120; pageWheelAcc_ -= n * 120;
        if (c.reverse) n = -n;
        if (n) { pageQ_ -= n; kick_ = true; }                 // wheel down (negative) = Page Down
        return;
    }
    pageWheelAcc_ = 0; pageWheelMod_ = 0;

    const bool shiftScroll = shift && c.shiftHoriz == 1 && !horiz && modAct == 0;
    const bool shiftForce  = shift && c.shiftHoriz == 2 && !horiz && modAct == 0;
    const bool toHoriz = horiz || modAct == 3 || shiftForce;
    const double hm = (toHoriz || shiftScroll) ? hMul() : 1.0;

    double& last  = toHoriz ? lastH_ : lastV_;
    WheelAccel& burst = toHoriz ? burstH_ : burstV_;
    double interval = last >= 0 ? now - last : 1e9;
    last = now;
    double boost = wheelBoost(burst, interval, notch, c.accelAmt / 10.0);

    int dir;
    if (horiz)                          { dir = delta > 0 ? 1 : -1; if (c.reverseH) dir = -dir; }
    else if (modAct == 3 || shiftForce) dir = delta > 0 ? -1 : 1;   // wheel down = right
    else if (modAct == 5)               dir = delta > 0 ? 1 : -1;   // zoom never follows natural scrolling
    else                                { dir = delta > 0 ? 1 : -1; if (c.reverse) dir = -dir; }

    double unit = stepPx() * boost * hm;
    if (modAct == 5) unit *= c.zoomSpeed / 100.0;
    // "Precision": a slow, deliberate turn. A hi-res wheel sends one detent as several events
    // a few ms apart, so only the first of them looks slow: the rest of that detent follows it.
    bool slow = slowNotch(c.slowPrecise, modAct, interval);
    {
        int& left = toHoriz ? slowLeftH_ : slowLeftV_;
        const int ad = delta > 0 ? delta : -delta;
        if (slow) left = 120 - ad;
        else if (left > 0 && interval < kSlowNotchMs) { slow = slowNotch(c.slowPrecise, modAct, 1e9); left -= ad; }
        else left = 0;
    }
    if (modAct == 1)      unit *= c.turbo / 10.0;
    else if (modAct == 2 || slow) unit *= c.precise / 100.0;
    const double cap = unit * kMaxNotchStack;

    {   // A notch against a running glide stops it, the way a finger on a trackpad does;
        // the rest of that notch (hi-res wheels send several events) is swallowed too.
        const int sd = delta > 0 ? 1 : -1;
        if (stopDir_ && (sd != stopDir_ || now - stopAt_ > 250.0 || stopAcc_ >= 120)) stopDir_ = 0;
        if (stopDir_) { stopAcc_ += delta > 0 ? delta : -delta; return; }
        if (c.stopRev) {
            const ScrollAxis& ax = toHoriz ? axH : axV;
            if (glideWheel_ && std::fabs(ax.rem) > unit * 0.25 && ((ax.rem > 0.0) != (dir > 0))) {
                stopGlide();
                stopDir_ = sd; stopAt_ = now; stopAcc_ = delta > 0 ? delta : -delta;
                return;
            }
        }
    }
    // Precise drops to the snappiest curve: fine placement wants no long tail.
    const Curve cv = (modAct == 2 || slow) ? curveFor(1, 1.0) : curveFor(c.smoothness, c.glide / 100.0);
    queueScroll(toHoriz ? axH : axV, dir * unit * notch, cap, cv);
    glideWheel_ = true; glideMods_ = mods;
    glideZoom_ = modAct == 5;
    glideWhole_ = (excl_ & 4) != 0;
    glideKeep_ = shiftScroll ? 2 : (modAct == 5 ? (mods & 5) : 0);
}

// ---- frame --------------------------------------------------------------------------
bool Core::tickNeedsMods() const {
    const bool guards = glideWheel_ && (axV.rem != 0.0 || axH.rem != 0.0 || accV_ != 0.0 || accH_ != 0.0);
    const bool zoomWait = !zoomCtrl_ && (zoomQ_ != 0 || (glideWheel_ && glideZoom_));
    return guards || zoomWait;
}

double Core::tick(double now, double dtMs, int mods) {
    const Config& c = s_;
    auto runAct = [&](int a) { Cmd k; k.kind = Cmd::Act; k.a = a; h_.run(std::move(k)); };
    const double relNext = flushReleases(now);

    // Hold: down long enough and nothing else claimed the press.
    if (pBtn_ && !pHoldFired_ && !pScrolled_ && !pDragged_ && pHoldAct_ && now - pDownAt_ >= pHoldMs_) {
        pHoldFired_ = true;
        int ha = pHoldAct_;
        if (isMouseBtnAction(ha)) {                           // press and hold until release
            heldBtn_ = ha == 1 ? 3 : ha;
            Cmd k; k.kind = Cmd::BtnDown; k.a = heldBtn_; h_.run(std::move(k));
        } else if (actIsModifier(ha)) {
            heldKey_ = modKey(ha);
            Cmd k; k.kind = Cmd::KeyDown; k.a = heldKey_; h_.run(std::move(k));
        } else if (ha == ACT_AUTOCLICK) { autoClickHeld_ = true; autoClickNext_ = 0; }
        else {
            fire(ha, pHoldCombo_, pHoldText_);
            if (pHoldRep_) holdRepNext_ = now + kHoldRepeatMs * 3;
        }
    }
    if (holdRepNext_ > 0) {                                   // "Repeat while held"
        if (!pBtn_ || pScrolled_ || pDragged_) holdRepNext_ = 0;
        else if (now >= holdRepNext_) { fire(pHoldAct_, pHoldCombo_, pHoldText_); holdRepNext_ = now + kHoldRepeatMs; }
    }
    if (pendAct_ && now >= pendDeadline_) {                   // deferred click whose window has closed
        flushPendingClick();
    }
    // Step queues: a few per frame, so a fast spin can't fire a burst of desktop switches.
    if (volQ_) { int n = std::min(iabs(volQ_), 10); for (int i = 0; i < n; i++) runAct(volQ_ > 0 ? 14 : 15); volQ_ = 0; }
    auto one = [](int& q) { int o = q > 0 ? 1 : -1; q -= o; return o; };
    if (pageQ_)   runAct(one(pageQ_) > 0 ? 48 : 47);
    if (tabQ_)    runAct(one(tabQ_) > 0 ? 102 : 103);
    if (deskQ_)   runAct(one(deskQ_) > 0 ? 23 : 22);
    if (undoQ_)   runAct(one(undoQ_) > 0 ? 34 : 35);
    if (brightQ_) runAct(one(brightQ_) > 0 ? ACT_BRIGHTUP : ACT_BRIGHTDN);
    if (!customWheel_.empty()) {
        auto a = customWheel_.pop();
        fire(a.action, a.combo, a.text);
    }
    if (appSwQ_) {                                            // Alt held, Tab per notch
        int o = one(appSwQ_);
        if (!appSwAlt_) { Cmd k; k.kind = Cmd::KeyDown; k.a = KEY_LEFTALT; h_.run(std::move(k)); appSwAlt_ = true; }
        Cmd k; k.kind = Cmd::Act; k.a = ACT_SHORTCUT; k.b = ((o > 0 ? 0 : 2) << 8) | 0x09;   // Tab / Shift+Tab
        h_.run(std::move(k));
    } else if (appSwEnd_) {
        if (appSwAlt_) { Cmd k; k.kind = Cmd::KeyUp; k.a = KEY_LEFTALT; h_.run(std::move(k)); appSwAlt_ = false; }
        appSwEnd_ = false; appSwBtn_ = 0; appSwDev_ = 0;
    }
    // Auto-click: left clicks at the chosen rate while held or latched.
    if (autoClickHeld_ || autoClickLatch_) {
        if (now >= autoClickNext_) {
            push(EV_KEY, BTN_LEFT, 1); flush();
            push(EV_KEY, BTN_LEFT, 0); flush();
            autoClickNext_ = now + 1000.0 / kAutoClickHz[clampIdx(c.autoClickHz, 4, 1)];
        }
    } else autoClickNext_ = 0;

    // Glide guards: a newly pressed modifier (or letting go of the Shift a Shift-scroll
    // needs) stops the glide, or its tail would turn into a zoom / sideways jump.
    if (glideWheel_ && (axV.rem != 0.0 || axH.rem != 0.0 || accV_ != 0.0 || accH_ != 0.0)) {
        if (mods == kModsAsk) mods = h_.mods();
        const int m = mods;
        if (m >= 0 && ((m & ~glideMods_) != 0 || (glideKeep_ && (m & glideKeep_) != glideKeep_))) {
            stopGlide();
        }
    }
    const bool wheelV = axV.glide, wheelH = axH.glide;
    double emitV = stepAxis(axV, dtMs), emitH = stepAxis(axH, dtMs);
    const bool scrollBusy = axV.rem != 0.0 || axH.rem != 0.0;
    const bool whole = glideWheel_ && glideWhole_;
    const bool zoomGlide = glideWheel_ && glideZoom_;
    if (autoOn_) {                                            // Autoscroll: speed from the offset past a dead zone
        auto speed = [&](int off) -> double {
            double a = std::fabs((double)off) - kAutoDeadPx;
            if (a <= 0.0) return 0.0;
            const double m = kAutoSpeedMul[clampIdx(c.autoSpeed, 3, 1)];
            double v = std::min(a * kAutoGain * m, kAutoMaxVel * m);
            return off > 0 ? v : -v;
        };
        emitV -= speed(autoY_) * dtMs;
        emitH += speed(autoX_) * dtMs;
    }
    if (zoomQ_ && zoomReady(now, mods)) {                     // Zoom drags, Button + Scroll zoom
        wheelOut(false, zoomQ_);
        zoomQ_ = 0;
        zoomCtrlUntil_ = now + kZoomHoldMs;
    }
    if (emitV != 0.0) {
        accV_ += emitV;
        int w = whole ? (int)(accV_ / 120.0) * 120 : wheelV ? frameUnits(accV_) : (int)accV_;
        if (w && zoomGlide) {
            // Smooth zoom (bound to Alt, the app needs Ctrl to read the wheel as zoom): hold
            // the glide back until Ctrl has been down a moment.
            if (zoomReady(now, mods)) zoomCtrlUntil_ = now + kZoomHoldMs;
            else w = 0;
        }
        accV_ -= w;
        if (w) wheelOut(false, w);
    }
    if (emitH != 0.0) {
        accH_ += emitH;
        int w = whole ? (int)(accH_ / 120.0) * 120 : wheelH ? frameUnits(accH_) : (int)accH_;
        accH_ -= w;
        wheelOut(true, w);
    }
    bool zoomTailWait = false;
    if (!scrollBusy && !autoOn_ && (accV_ != 0.0 || accH_ != 0.0)) {
        // The glide ended: pay out what rounding held back (whole-notch apps get the
        // nearest notch), so N notches always add up to exactly N steps. Half a notch counts even when float dust leaves it at 59.99999.
        int outV = 0, outH = 0;
        if (whole) {
            if (std::fabs(accV_) >= 60.0 - 1e-6) outV = accV_ > 0 ? 120 : -120;
            if (std::fabs(accH_) >= 60.0 - 1e-6) outH = accH_ > 0 ? 120 : -120;
        } else {
            outV = (int)std::lround(accV_);
            outH = (int)std::lround(accH_);
        }
        if (outV && zoomGlide && !zoomReady(now, mods)) {
            zoomTailWait = true;
        } else {
            if (outV && zoomGlide) zoomCtrlUntil_ = now + kZoomHoldMs;
            wheelOut(false, outV);
            wheelOut(true, outH);
            accV_ = accH_ = 0.0;
        }
    }
    flush();
    if (zoomCtrl_ && !zoomQ_ && !(zoomGlide && (scrollBusy || zoomTailWait)) && now >= zoomCtrlUntil_) zoomKey(false);
    if (!scrollBusy && !zoomTailWait && glideWheel_) {
        glideWheel_ = false; glideZoom_ = false; glideWhole_ = false; glideKeep_ = 0;
    }

    // How long until something needs this thread again.
    if (scrollBusy || zoomTailWait || autoMoving() || volQ_ || tabQ_ || deskQ_ || pageQ_ || undoQ_ || brightQ_ || !customWheel_.empty() || appSwQ_ || appSwEnd_ || zoomQ_)
        return 0.0;
    double wait = kIdle;
    if (zoomCtrl_) wait = std::min(wait, zoomCtrlUntil_ - now);
    if (autoClickHeld_ || autoClickLatch_) wait = std::min(wait, autoClickNext_ - now);
    if (pBtn_ && !pHoldFired_ && !pScrolled_ && !pDragged_ && pHoldAct_) wait = std::min(wait, pDownAt_ + pHoldMs_ - now);
    if (holdRepNext_ > 0) wait = std::min(wait, holdRepNext_ - now);
    if (pendAct_) wait = std::min(wait, pendDeadline_ - now);
    if (relAny_) wait = std::min(wait, relNext - now);
    if (wait <= 0.0) return 0.0;
    return wait;
}

}} // namespace smooly::lnx
