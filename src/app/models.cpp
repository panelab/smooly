#include "backend.h"
#include "i18n.h"
#include "keys.h"
#include "store.h"

static QString W(const std::wstring& s) { return QString::fromStdWString(s); }

// Pseudo-slots beyond the T_* action slots.
enum : int { SLOT_SCROLL = 100, SLOT_DRAG = 101 };

static QString slotTitle(int slot) {
    switch (slot) {
    case T_CLICK: return T("Click");
    case T_DBL:   return T("Double Click");
    case T_TRI:   return T("Triple Click");
    case T_HOLD:  return T("Press and Hold");
    case T_REL:   return T("Let Go after Holding");
    case T_GU:    return T("Flick up");
    case T_GD:    return T("Flick down");
    case T_GL:    return T("Flick left");
    case T_GR:    return T("Flick right");
    case T_GUL:   return T("Flick up-left");
    case T_GUR:   return T("Flick up-right");
    case T_GDL:   return T("Flick down-left");
    case T_GDR:   return T("Flick down-right");
    case T_SUP:   return T("Scroll up");
    case T_SDN:   return T("Scroll down");
    case SLOT_SCROLL: return T("Click and Scroll");
    case SLOT_DRAG:   return T("Click and Drag");
    }
    if (slot >= T_SH0 && slot < T_SH0 + kNumShapes) return T("Draw %1").arg(T(QString::fromWCharArray(kShapes[slot - T_SH0].name)));
    return QString();
}

static QString btnBaseName(int b) {
    static const char* n[10] = { "", I18N_NOOP("Left"), I18N_NOOP("Right"), I18N_NOOP("Middle"), I18N_NOOP("Back"), I18N_NOOP("Forward"),
                                 I18N_NOOP("Tilt left"), I18N_NOOP("Tilt right"), I18N_NOOP("Thumb"), I18N_NOOP("Wheel mode") };
    return (b >= 1 && b <= 9) ? T(n[b]) : T("Button %1").arg(b);
}
static QString defaultBtnName(const BtnMap& m, bool mac) {
    QString s;
    if (m.mods & 1) s += mac ? QStringLiteral("⌃ ") : QStringLiteral("Ctrl + ");
    if (m.mods & 4) s += mac ? QStringLiteral("⌥ ") : QStringLiteral("Alt + ");
    if (m.mods & 2) s += mac ? QStringLiteral("⇧ ") : QStringLiteral("Shift + ");
#ifdef __linux__
    if (m.mods & 8) s += QStringLiteral("Super + ");
#else
    if (m.mods & 8) s += mac ? QStringLiteral("⌘ ") : QStringLiteral("Win + ");
#endif
    s += btnBaseName(m.button);
    if (m.with) return T("%1 while %2 is held").arg(s, btnBaseName(m.with));
    return s;
}

// Which rows a button shows: Click always; any other trigger once it does something; the
// per-direction rows when Click and Drag / Click and Scroll need them.
static std::vector<int> visibleSlots(const BtnMap& m) {
    std::vector<int> v{ T_CLICK };
    for (int t : { T_DBL, T_TRI, T_HOLD }) if (m.act[t]) v.push_back(t);
    if (m.act[T_REL]) v.push_back(T_REL);
    if (m.scroll) {
        v.push_back(SLOT_SCROLL);
        if (m.scroll == 10) { v.push_back(T_SUP); v.push_back(T_SDN); }
    }
    if (m.drag) {
        v.push_back(SLOT_DRAG);
        if (m.drag == 7) {
            for (int t = T_GU; t <= T_GR; t++) v.push_back(t);
            for (int t = T_GUL; t <= T_GDR; t++) if (m.act[t]) v.push_back(t);
        }
        if (m.drag == 14) for (int t = T_SH0; t < T_SH0 + kNumShapes; t++) if (m.act[t]) v.push_back(t);
    }
    return v;
}

ButtonsModel::ButtonsModel(Backend* b) : b_(b) {
    rebuild();
    capClickTimer_.setSingleShot(true); capClickTimer_.setInterval(400);
    capHoldTimer_.setSingleShot(true);  capHoldTimer_.setInterval(500);
    connect(&capClickTimer_, &QTimer::timeout, this, [this] {
        if (capCode_) capCommit(capCode_, capClicks_ >= 3 ? T_TRI : capClicks_ == 2 ? T_DBL : T_CLICK);
    });
    connect(&capHoldTimer_, &QTimer::timeout, this, [this] { if (capCode_ && capDown_) capCommit(capCode_, T_HOLD); });
}

int ButtonsModel::buttonCount() const { std::lock_guard<std::mutex> lk(g_mutex); return (int)editMaps().size(); }

void ButtonsModel::rebuild() {
    std::vector<Row> rows;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        for (int i = 0; i < (int)editMaps().size(); i++) {
            rows.push_back({ 0, i, -1 });
            for (int s : visibleSlots(editMaps()[i])) rows.push_back({ 1, i, s });
            rows.push_back({ 2, i, -1 });
        }
    }
    applyRows(std::move(rows), 0);
}

// Replace the row list with the fewest view changes: keep the common head and tail and
// insert / remove only the middle, so an edit to one button never rebuilds the other
// buttons' delegates. `mapShift` is how far map indices after the change moved (-1 when a
// button was removed); tail rows match across that shift and get a MapRole update.
void ButtonsModel::applyRows(std::vector<Row> rows, int mapShift) {
    auto same = [](const Row& a, const Row& b, int shift) { return a.kind == b.kind && a.slot == b.slot && a.map + shift == b.map; };
    const int n0 = (int)rows_.size(), n1 = (int)rows.size();
    int head = 0;
    while (head < n0 && head < n1 && same(rows_[head], rows[head], 0)) head++;
    int tail = 0;
    while (tail < n0 - head && tail < n1 - head && same(rows_[n0 - 1 - tail], rows[n1 - 1 - tail], mapShift)) tail++;
    const int oldMid = n0 - head - tail, newMid = n1 - head - tail;
    if (oldMid > 0) {
        beginRemoveRows({}, head, head + oldMid - 1);
        rows_.erase(rows_.begin() + head, rows_.begin() + head + oldMid);
        endRemoveRows();
    }
    if (newMid > 0) {
        beginInsertRows({}, head, head + newMid - 1);
        rows_.insert(rows_.begin() + head, rows.begin() + head, rows.begin() + head + newMid);
        endInsertRows();
    }
    if (mapShift && tail > 0) {
        for (int i = n1 - tail; i < n1; i++) rows_[i] = rows[i];
        emit dataChanged(index(n1 - tail), index(n1 - 1), { MapRole });
    }
    // Neighbours of the change: their first/last flags may have flipped.
    if (head > 0) emit dataChanged(index(head - 1), index(head - 1), { FirstRole, LastRole });
    if (n1 - tail < n1) emit dataChanged(index(n1 - tail), index(n1 - tail), { FirstRole, LastRole });
    if (oldMid || newMid) emit structureChanged();
}

QHash<int, QByteArray> ButtonsModel::roleNames() const {
    return { { KindRole, "kind" }, { MapRole, "map" }, { SlotRole, "slot" }, { TitleRole, "title" },
             { ValueRole, "value" }, { ValueTextRole, "valueText" }, { ListRole, "list" },
             { DetailRole, "detail" }, { NeedsKeyRole, "needsKey" }, { NeedsTextRole, "needsText" },
             { TextRole, "text" }, { FirstRole, "first" }, { LastRole, "last" }, { RepeatRole, "repeat" } };
}

QVariant ButtonsModel::data(const QModelIndex& idx, int role) const {
    if (!idx.isValid() || idx.row() >= (int)rows_.size()) return {};
    const Row& r = rows_[idx.row()];
    switch (role) {
    case KindRole: return r.kind;
    case MapRole: return r.map;
    case SlotRole: return r.slot;
    case FirstRole: return idx.row() > 0 && rows_[idx.row() - 1].kind == 0;
    case LastRole: return idx.row() + 1 < (int)rows_.size() && rows_[idx.row() + 1].kind == 2;
    }
    std::lock_guard<std::mutex> lk(g_mutex);
    if (r.map < 0 || r.map >= (int)editMaps().size()) return {};
    const BtnMap& m = editMaps()[r.map];
    if (r.kind == 0) {
        if (role == TitleRole) return m.name.empty() ? defaultBtnName(m, b_->isMac()) : W(m.name);
        return {};
    }
    if (r.kind == 2) return {};
    int slot = r.slot;
    int value = slot == SLOT_SCROLL ? m.scroll : slot == SLOT_DRAG ? m.drag : m.act[slot];
    switch (role) {
    case TitleRole: return slotTitle(slot);
    case ValueRole: return value;
    // Press and Hold only: -1 not a Hold row · 0 fires once · 1 repeats (the button's option)
    // · 2 repeats by itself (volume, brightness, arrows... autorepeat like their keys).
    case RepeatRole:
        if (slot != T_HOLD || value <= 0) return -1;
        return mediaToggle(value) ? -1 : actRepeats(value) ? 2 : m.rep ? 1 : 0;
    case ListRole: return slot == SLOT_SCROLL ? 1 : slot == SLOT_DRAG ? 2 : 0;
    case NeedsKeyRole: return slot < T_NUM && value == ACT_SHORTCUT;
    case NeedsTextRole: return slot < T_NUM && actTakesText(value);
    case TextRole: return slot < T_NUM ? W(m.txt[slot]) : QString();
    case DetailRole:
        if (slot < T_NUM && value == ACT_SHORTCUT) return m.key[slot] ? keys::label(m.key[slot], b_->isMac()) : T("Press keys…");
        return QString();
    case ValueTextRole: {
        if (slot == SLOT_SCROLL) return b_->scrollLabel(value);
        if (slot == SLOT_DRAG) return b_->dragLabel(value);
        if (slot == T_CLICK && value == 0) return T("Default (%1)").arg(btnBaseName(m.button));
        return b_->actionLabel(value);
    }
    }
    return {};
}

void ButtonsModel::changedRow(int map, int slot) {
    for (int i = 0; i < (int)rows_.size(); i++)
        if (rows_[i].kind == 1 && rows_[i].map == map && rows_[i].slot == slot) {
            QModelIndex ix = index(i);
            emit dataChanged(ix, ix, { ValueRole, ValueTextRole, NeedsKeyRole, NeedsTextRole, TextRole, DetailRole, RepeatRole });
            return;
        }
}

QVariantList ButtonsModel::addableTriggers(int map) const {
    QVariantList out;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (map < 0 || map >= (int)editMaps().size()) return out;
    const BtnMap& m = editMaps()[map];
    auto add = [&](int s) { out << QVariantMap{ { "slot", s }, { "title", slotTitle(s) } }; };
    for (int t : { T_DBL, T_TRI, T_HOLD }) if (!m.act[t]) add(t);
    if (!m.scroll) add(SLOT_SCROLL);
    if (!m.drag) add(SLOT_DRAG);
    if (m.act[T_HOLD] && !m.act[T_REL]) add(T_REL);
    if (m.drag == 7) for (int t = T_GUL; t <= T_GDR; t++) if (!m.act[t]) add(t);
    if (m.drag == 14) for (int t = T_SH0; t < T_SH0 + kNumShapes; t++) if (!m.act[t]) add(t);
    return out;
}

void ButtonsModel::addTrigger(int map, int slot) {
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (map < 0 || map >= (int)editMaps().size()) return;
        BtnMap& m = editMaps()[map];
        // A new row starts with the action people most often want there.
        if (slot == SLOT_SCROLL) m.scroll = 1;
        else if (slot == SLOT_DRAG) m.drag = 15;   // Desktops & Task View: works with no further setup
        else if (slot >= 0 && slot < T_NUM && !m.act[slot]) m.act[slot] = slot == T_HOLD ? 2 : slot == T_DBL ? 25 : 6;
    }
    rebuild(); b_->buttonsTouched();
}
void ButtonsModel::removeTrigger(int map, int slot) {
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (map < 0 || map >= (int)editMaps().size()) return;
        BtnMap& m = editMaps()[map];
        if (slot == SLOT_SCROLL) m.scroll = 0;
        else if (slot == SLOT_DRAG) m.drag = 0;
        else if (slot >= 0 && slot < T_NUM) { m.act[slot] = 0; m.key[slot] = 0; m.txt[slot].clear(); }
    }
    rebuild(); b_->buttonsTouched();
}
void ButtonsModel::setValue(int map, int slot, int value) {
    bool structural = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (map < 0 || map >= (int)editMaps().size()) return;
        BtnMap& m = editMaps()[map];
        if (slot == SLOT_SCROLL) { structural = (m.scroll == 10) != (value == 10) || !value; m.scroll = clampIdx(value, kNumScrollActions, 0); }
        else if (slot == SLOT_DRAG) { structural = m.drag != value; m.drag = clampIdx(value, kNumDragActions, 0); }
        else if (slot >= 0 && slot < T_NUM) { m.act[slot] = clampIdx(value, kNumButtonActions, 0); }
    }
    if (structural) rebuild(); else changedRow(map, slot);
    b_->buttonsTouched();
}
void ButtonsModel::setKey(int map, int slot, int packed) {
    { std::lock_guard<std::mutex> lk(g_mutex); if (map < 0 || map >= (int)editMaps().size() || slot < 0 || slot >= T_NUM) return; editMaps()[map].key[slot] = packed; }
    changedRow(map, slot); b_->buttonsTouched();
}
void ButtonsModel::setText(int map, int slot, const QString& text) {
    { std::lock_guard<std::mutex> lk(g_mutex); if (map < 0 || map >= (int)editMaps().size() || slot < 0 || slot >= T_NUM) return; editMaps()[map].txt[slot] = text.left(500).toStdWString(); }
    changedRow(map, slot); b_->buttonsTouched();
}
void ButtonsModel::removeButton(int map) {
    { std::lock_guard<std::mutex> lk(g_mutex); if (map < 0 || map >= (int)editMaps().size()) return; editMaps().erase(editMaps().begin() + map); }
    std::vector<Row> rows;                       // the same rows minus this button's, later maps one lower
    for (const Row& r : rows_) if (r.map != map) rows.push_back({ r.kind, r.map > map ? r.map - 1 : r.map, r.slot });
    applyRows(std::move(rows), -1);
    b_->buttonsTouched();
}
void ButtonsModel::renameButton(int map, const QString& name) {
    { std::lock_guard<std::mutex> lk(g_mutex); if (map < 0 || map >= (int)editMaps().size()) return; editMaps()[map].name = name.trimmed().left(60).toStdWString(); }
    for (int i = 0; i < (int)rows_.size(); i++) if (rows_[i].kind == 0 && rows_[i].map == map) { emit dataChanged(index(i), index(i), { TitleRole }); break; }
    b_->buttonsTouched();
}
QString ButtonsModel::buttonName(int map) const {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (map < 0 || map >= (int)editMaps().size()) return QString();
    return W(editMaps()[map].name);
}
QVariantMap ButtonsModel::buttonOptions(int map) const {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (map < 0 || map >= (int)editMaps().size()) return {};
    const BtnMap& m = editMaps()[map];
    return { { "holdDly", m.holdDly }, { "dblSpd", m.dblSpd }, { "rep", m.rep }, { "toggle", mediaToggle(m.act[T_HOLD]) } };
}
void ButtonsModel::setButtonOption(int map, const QString& key, int v) {
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (map < 0 || map >= (int)editMaps().size()) return;
        BtnMap& m = editMaps()[map];
        if (key == "holdDly") m.holdDly = clampIdx(v, 5, 0);
        else if (key == "dblSpd") m.dblSpd = clampIdx(v, 5, 0);
        else if (key == "rep") m.rep = v ? 1 : 0;
    }
    if (key == "rep") changedRow(map, T_HOLD);
    b_->buttonsTouched();
}
void ButtonsModel::restoreDefaults() {
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        DefaultMaps(editMaps());
    }
    rebuild(); b_->buttonsTouched();
}

// Capture codes arrive as the gesture happens in the "+" field: the press, then (flagged)
// drag / wheel / release. See EngineEvents::captured.
void ButtonsModel::addCaptured(int code) {
    const int flags = code & (kCapUp | kCapScroll | kCapDrag);
    code &= 0xFFF;
    int btn = code & 15, mods = (code >> 4) & 15, with = (code >> 8) & 15;
    if (btn < 1 || btn > 9) return;
    // Messages are "kind|title\nexplanation" (kind ok / info / warn); the title may bold a part with <b>.
    const QString keysHint = b_->isMac() ? T("Hold ⌘, ⌥, ⌃ or ⇧ while you click it, or try another button")
                                         : b_->platform() == QLatin1String("Linux") ? T("Hold Ctrl, Shift, Alt or Super while you click it, or try another button")
                                         : T("Hold Ctrl, Shift, Alt or Win while you click it, or try another button");
    if (btn == 1 && !mods && !with) { if (!flags) emit message(QStringLiteral("warn|") + T("<b>Primary button</b> can't be used\n") + keysHint); return; }
    if (btn == 2 && !mods && !with) { if (!flags) emit message(QStringLiteral("warn|") + T("<b>Secondary button</b> can't be used\n") + keysHint); return; }
    if (btn == 6 || btn == 7) { capCommit(code, T_CLICK); return; }   // a tilt has no release or drag
    if (!flags) {                                       // a press
        if (capClickTimer_.isActive() && capCode_ == code) capClicks_++;
        else {
            if (capClickTimer_.isActive() && capCode_) capCommit(capCode_, capClicks_ >= 3 ? T_TRI : capClicks_ == 2 ? T_DBL : T_CLICK);
            capCode_ = code; capClicks_ = 1;
        }
        capClickTimer_.stop();
        capDown_ = true;
        capHoldTimer_.start();
        return;
    }
    if (code != capCode_) return;                       // the rest of a gesture already added
    if (flags & kCapDrag)   { capCommit(code, SLOT_DRAG); return; }
    if (flags & kCapScroll) { capCommit(code, SLOT_SCROLL); return; }
    if (flags & kCapUp) {
        capDown_ = false;
        capHoldTimer_.stop();
        if (capClicks_ >= 3) capCommit(code, T_TRI);
        else capClickTimer_.start();                     // wait for another click
    }
}

// The engine takes every press the "+" field can add before the window sees it (macOS event
// tap, Windows hook, Linux evdev grab). One that reaches the window anyway means smooly isn't
// receiving that mouse: say so, and still add the button so the choice isn't lost.
void ButtonsModel::addFromWindow(int qtButton, int qtMods, bool missed) {
    int btn = 0;
    switch (qtButton) {
    case Qt::LeftButton: btn = 1; break;
    case Qt::RightButton: btn = 2; break;
    case Qt::MiddleButton: btn = 3; break;
    case Qt::BackButton: btn = 4; break;
    case Qt::ForwardButton: btn = 5; break;
    default: return;
    }
    const bool mac = b_->isMac();
    // smooly's bits: 1 Ctrl, 2 Shift, 4 Alt / Option, 8 Win / Command. Qt on macOS reports
    // Command as Control and Control as Meta.
    int mods = 0;
    if (qtMods & (mac ? Qt::MetaModifier : Qt::ControlModifier)) mods |= 1;
    if (qtMods & Qt::ShiftModifier) mods |= 2;
    if (qtMods & Qt::AltModifier) mods |= 4;
    if (qtMods & (mac ? Qt::ControlModifier : Qt::MetaModifier)) mods |= 8;
    if (btn <= 2 && !mods) { addCaptured(btn); return; }   // a plain click is never added: say why
    const int code = btn | (mods << 4);
    capCommit(code, T_CLICK);
    if (!missed) return;
    const QString why = mac ? T("macOS isn't passing the mouse to smooly. In System Settings > Privacy & Security > Accessibility, remove smooly with the minus button and allow it again")
                      : b_->platform() == QLatin1String("Linux") ? T("smooly can't read this mouse. General says what it needs")
                      : T("Another program took the mouse first. Quit smooly from the tray and start it again");
    emit message(QStringLiteral("warn|") + T("smooly didn't receive that press\n") + why);
}

// Add the captured button (if new) and the trigger the gesture showed, with a useful
// starting action; say what happened.
void ButtonsModel::capCommit(int code, int slot) {
    capCode_ = 0; capClicks_ = 0; capDown_ = false;
    capClickTimer_.stop(); capHoldTimer_.stop();
    const int btn = code & 15, mods = (code >> 4) & 15, with = (code >> 8) & 15;
    QString name, msg;
    {   // Full: said outside the lock (a notice's QML reads App, which takes g_mutex again).
        bool full;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            bool known = false;
            for (const BtnMap& m : editMaps()) if (m.button == btn && m.mods == mods && m.with == with) known = true;
            full = !known && (int)editMaps().size() >= kMaxMaps;
        }
        if (full) { emit message(QStringLiteral("warn|") + T("<b>No room for more buttons</b>\nRemove one you don't use first")); return; }
    }
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        int mi = -1;
        for (size_t i = 0; i < editMaps().size(); i++) if (editMaps()[i].button == btn && editMaps()[i].mods == mods && editMaps()[i].with == with) mi = (int)i;
        const bool fresh = mi < 0;
        if (fresh) {
            if ((int)editMaps().size() >= kMaxMaps) return;                     // checked above; only this thread adds
            BtnMap nm; nm.button = btn; nm.mods = mods; nm.with = with;
            editMaps().push_back(nm); mi = (int)editMaps().size() - 1;
        }
        BtnMap& m = editMaps()[mi];
        name = (m.name.empty() ? defaultBtnName(m, b_->isMac()) : W(m.name)).toHtmlEscaped();
        const QString trig = slotTitle(slot);
        bool had = false;
        if (slot == SLOT_DRAG) { had = m.drag != 0; if (!had) m.drag = 15; }
        else if (slot == SLOT_SCROLL) { had = m.scroll != 0; if (!had) m.scroll = 2; }
        else if (slot != T_CLICK) {
            had = m.act[slot] != 0;
            if (!had) m.act[slot] = slot == T_HOLD ? 20 : slot == T_DBL ? 25 : 6;
        }
        if (slot == T_CLICK) msg = fresh ? QStringLiteral("ok|") + T("Added <b>%1</b>\nPick what its click does below, or double-click, hold or drag in the field for more").arg(name) : QStringLiteral("info|") + T("<b>%1</b> is already in the list\nDouble-click, hold, drag or scroll in the field to add more").arg(name);
        else if (had) msg = QStringLiteral("info|") + T("<b>%1</b> already has %2\nChange what it does in the list below").arg(name, trig);
        else msg = QStringLiteral("ok|") + T("Added <b>%1</b> to <b>%2</b>\nPick what it does in the list below").arg(trig, name);
    }
    rebuild(); b_->buttonsTouched();
    if (!msg.isEmpty()) emit message(msg);
}

// ---- Apps list -------------------------------------------------------------------------
QHash<int, QByteArray> AppsModel::roleNames() const {
    return { { PatternRole, "pattern" }, { ModeRole, "mode" }, { ModeTextRole, "modeText" }, { KindRole, "ruleKind" } };
}
std::wstring AppsModel::signature() const {
    std::lock_guard<std::mutex> lk(g_mutex);
    std::wstring s;
    for (size_t i = 0; i < g_cfg.exclude.size(); i++)
        s += g_cfg.exclude[i] + L'\x1f' + std::to_wstring(i < g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0) + L'\x1f'
           + std::to_wstring(i < g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0) + L'\x1e';
    for (auto& p : g_profiles) s += std::to_wstring(p.id) + L'\x1f' + p.name + L'\x1e';
    return s;
}
void AppsModel::reset() { shown_ = signature(); beginResetModel(); endResetModel(); }
void AppsModel::resetIfChanged() { if (signature() != shown_) reset(); }
int AppsModel::rowCount(const QModelIndex&) const { std::lock_guard<std::mutex> lk(g_mutex); return (int)g_cfg.exclude.size(); }

int AppsModel::choiceFor(int mode, int profId) const {     // under g_mutex
    if (mode == kExclUseProfile) {
        for (size_t k = 1; k < g_profiles.size(); k++) if (g_profiles[k].id == profId) return kNumExclModes + (int)k - 1;
        return -1;   // no profile picked yet (a new mouse rule) or it was deleted: every choice is a change
    }
    if (mode == kExclSmooth) return kNumExclModes + (int)g_profiles.size() - 1 + int(b_->supportsWholeNotches());
    if (mode == kExclWholeNotch) return kNumExclModes + (int)g_profiles.size() - 1;
    return clampIdx(mode, kNumExclModes, 0);
}

QStringList AppsModel::modeChoices() const {
    QStringList l;
    for (auto* s : kExclModes) l << T(QString::fromWCharArray(s));
    l[1] = T("Native (unsmoothed)");
    std::lock_guard<std::mutex> lk(g_mutex);
    for (size_t k = 1; k < g_profiles.size(); k++) l << T("Use profile: %1").arg(W(g_profiles[k].name));
    if (b_->supportsWholeNotches()) l << T(QString::fromWCharArray(kExclWholeName));
    l << T("Smooth scrolling");
    return l;
}

QVariant AppsModel::data(const QModelIndex& idx, int role) const {
    std::lock_guard<std::mutex> lk(g_mutex);
    int i = idx.row();
    if (!idx.isValid() || i >= (int)g_cfg.exclude.size()) return {};
    const std::wstring& e = g_cfg.exclude[i];
    int mode = i < (int)g_cfg.exclMode.size() ? g_cfg.exclMode[i] : 0;
    int pid = i < (int)g_cfg.exclProf.size() ? g_cfg.exclProf[i] : 0;
    switch (role) {
    case PatternRole: return isDeviceRule(e) ? W(e.substr(7)) : W(e);
    case KindRole: return isDeviceRule(e) ? QStringLiteral("mouse") : QStringLiteral("app");
    case ModeRole: return choiceFor(mode, pid);
    case ModeTextRole:
        if (mode == kExclUseProfile) {
            for (size_t k = 1; k < g_profiles.size(); k++)
                if (g_profiles[k].id == pid) return T("Use profile: %1").arg(W(g_profiles[k].name));
            return T("Use profile: %1").arg(T("Main"));      // the stored name is English
        }
        if (mode == kExclSmooth) return T("Smooth scrolling");
        if (mode == 1) return T("Native (unsmoothed)");
        if (mode == kExclWholeNotch) return T(QString::fromWCharArray(kExclWholeName));
        return T(QString::fromWCharArray(kExclModes[clampIdx(mode, kNumExclModes, 0)]));
    }
    return {};
}

void AppsModel::setMode(int row, int choice) {
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (row < 0 || row >= (int)g_cfg.exclude.size()) return;
        g_cfg.exclMode.resize(g_cfg.exclude.size(), 0); g_cfg.exclProf.resize(g_cfg.exclude.size(), 0);
        int nProf = (int)g_profiles.size() - 1;
        if (choice < kNumExclModes) { g_cfg.exclMode[row] = choice; g_cfg.exclProf[row] = 0; }
        else if (choice < kNumExclModes + nProf) { g_cfg.exclMode[row] = kExclUseProfile; g_cfg.exclProf[row] = g_profiles[choice - kNumExclModes + 1].id; }
        else {
            const bool whole = choice == kNumExclModes + nProf && b_->supportsWholeNotches();
            g_cfg.exclMode[row] = whole ? kExclWholeNotch : kExclSmooth;
            g_cfg.exclProf[row] = 0;
        }
        g_exclGen.fetch_add(1);
    }
    emit dataChanged(index(row), index(row), { ModeRole, ModeTextRole });
    b_->touched();
}
void AppsModel::remove(int row) {
    if (row < 0 || row >= rowCount()) return;
    beginRemoveRows({}, row, row);                 // views read data() here: never inside the lock
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_cfg.exclude.erase(g_cfg.exclude.begin() + row);
        if (row < (int)g_cfg.exclMode.size()) g_cfg.exclMode.erase(g_cfg.exclMode.begin() + row);
        if (row < (int)g_cfg.exclProf.size()) g_cfg.exclProf.erase(g_cfg.exclProf.begin() + row);
        g_exclGen.fetch_add(1);
    }
    endRemoveRows();
    b_->touched();
}
QString AppsModel::add(const QString& pattern, int mode) {
    std::wstring p = pattern.trimmed().left(250).toStdWString();
    if (p.empty()) return T("That one is already on the list.");
    int n;
    bool dup = false, full = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        for (auto& e : g_cfg.exclude) if (iequals(e, p)) dup = true;
        full = (int)g_cfg.exclude.size() >= kMaxExclusions;
        n = (int)g_cfg.exclude.size();
    }
    if (dup) return T("That one is already on the list.");
    if (full) return T("No room for more apps. Remove one you don't use first.");
    beginInsertRows({}, n, n);
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_cfg.exclMode.resize(g_cfg.exclude.size(), 0); g_cfg.exclProf.resize(g_cfg.exclude.size(), 0);
        g_cfg.exclude.push_back(p); g_cfg.exclMode.push_back(mode); g_cfg.exclProf.push_back(0);
        g_exclGen.fetch_add(1);
    }
    endInsertRows();
    b_->touched();
    return QString();
}
