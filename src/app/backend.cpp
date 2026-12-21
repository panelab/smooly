#include "backend.h"
#ifdef SMOOLY_HAVE_UPDATER
#include "updater.h"
#endif
#include "i18n.h"
#include "keys.h"
#include "viewers.h"
#include "store.h"
#ifdef SMOOLY_CURSOR_CACHE
#include "cursorcache.h"
#endif
#include <QClipboard>
#include <QDesktopServices>
#include <QProcess>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>
#include <QGuiApplication>
#include <QPalette>
#include <QStyleHints>
#include <QMetaObject>
#include <QThreadPool>
#include <QPointer>
#include <QUrl>
#include <QDir>
#include <QDirIterator>
#include <QRegularExpression>
#if defined(__linux__) && !defined(__ANDROID__)
#include "cursors_linux.h"
#define SMOOLY_LINUX_CURSORS 1
#endif

static QString W(const std::wstring& s) { return QString::fromStdWString(s); }
static std::wstring WS(const QString& s) { return s.toStdWString(); }
template <size_t N> static QStringList list(const wchar_t* const (&a)[N]) {
    QStringList l; for (auto* s : a) l << T(QString::fromWCharArray(s)); return l;
}

// ---- the simple settings, by name ---------------------------------------------------
struct Field { const char* name; int Config::* m; int lo, hi; };
static const Field kFields[] = {
    { "enabled", &Config::enabled, 0, 1 },        { "scrollOn", &Config::scrollOn, 0, 1 },
    { "buttonsOn", &Config::buttonsOn, 0, 1 },
    { "smoothness", &Config::smoothness, 0, 5 },  { "speedPx", &Config::speedPx, 30, 600 },
    { "glide", &Config::glide, 40, 250 },         { "accelAmt", &Config::accelAmt, 0, 40 },
    { "accelRamp", &Config::accelRamp, 2, 12 },   { "turbo", &Config::turbo, 15, 80 },
    { "zoomSpeed", &Config::zoomSpeed, 10, 200 },
    { "precise", &Config::precise, 10, 80 },      { "reverse", &Config::reverse, 0, 1 },
    { "reverseH", &Config::reverseH, 0, 1 },      { "tpDir", &Config::tpDir, 0, 2 },
    { "tpSpeed", &Config::tpSpeed, 25, 300 },     { "tpMods", &Config::tpMods, 0, 1 },      { "tilt", &Config::tilt, 0, kNumTiltActions - 1 },
    { "horizontal", &Config::horizontal, 0, 1 },  { "shiftHoriz", &Config::shiftHoriz, 0, 2 },
    { "hspeed", &Config::hspeed, 0, 3 },          { "modCtrl", &Config::modCtrl, 0, kNumModActions - 1 },
    { "modAlt", &Config::modAlt, 0, kNumModActions - 1 },
    { "modCmd", &Config::modCmd, 0, kNumModActions - 1 }, { "slowPrecise", &Config::slowPrecise, 0, 1 }, { "gestures", &Config::gestures, 0, 1 },
    { "shake", &Config::shake, 0, 1 },            { "shakeSens", &Config::shakeSens, 0, 2 },
    { "shakeSize", &Config::shakeSize, 0, 2 },    { "startup", &Config::startup, 0, 1 },
    { "autoUpdate", &Config::autoUpdate, 0, 1 },  { "size", &Config::size, 0, 3 },
    { "cursorScale", &Config::cursorScale, kCursorScaleMin, kCursorScaleMax },
    { "shakeZoom", &Config::shakeZoom, kShakeZoomMin, kShakeZoomMax },
    { "shakeBlur", &Config::shakeBlur, 0, 1 },
    { "pointerSpeed", &Config::pointerSpeed, 0, 20 }, { "noAccel", &Config::noAccel, 0, 1 },
    { "holdDelay", &Config::holdDelay, 0, 3 },    { "dblSpeed", &Config::dblSpeed, 0, 3 },
    { "dragZone", &Config::dragZone, 0, 3 },      { "invertDrag", &Config::invertDrag, 0, 1 },
    { "reverseCS", &Config::reverseCS, 0, 1 },    { "autoSpeed", &Config::autoSpeed, 0, 2 },
    { "deskDist", &Config::deskDist, 0, 2 },      { "debounce", &Config::debounce, 0, 2 },
    { "autoClickHz", &Config::autoClickHz, 0, 3 },{ "trail", &Config::trail, 0, 1 },
    { "holdPulse", &Config::holdPulse, 0, 1 },    { "lockPointer", &Config::lockPointer, 0, 1 },    { "trackpadSwipe", &Config::trackpadSwipe, 0, 1 },
    { "altDrag", &Config::altDrag, 0, 2 },
    { "onlyListed", &Config::onlyListed, 0, 1 },  { "stopRev", &Config::stopRev, 0, 1 },
    { "stopMove", &Config::stopMove, 0, 1 },      { "curve", &Config::curve, 0, 1 },
    { "curveSens", &Config::curveSens, 2, 30 },   { "curveAccel", &Config::curveAccel, 0, 50 },
    { "curveCap", &Config::curveCap, 10, 60 },    { "curveOffset", &Config::curveOffset, 0, 10 },
    { "logi", &Config::logi, 0, 1 },              { "smartShift", &Config::smartShift, 0, 5 },
    { "lang", &Config::lang, 0, smooly::i18n::kNumLanguages - 1 },
};
static const Field* fieldByName(const QString& k) {
    for (auto& f : kFields) if (k == QLatin1String(f.name)) return &f;
    return nullptr;
}

// Global fields (copyGlobals) live in g_cfg; the rest in the profile the window edits.
static bool isGlobal(int Config::* m) { Config a, b; b.*m = a.*m + 1; copyGlobals(a, b); return a.*m == b.*m; }
static int& fieldRef(const Field& f) {   // under g_mutex
    return (isGlobal(f.m) ? g_cfg : editCfg()).*(f.m);
}

SettingsMap::SettingsMap(Backend* b) : QQmlPropertyMap(this, b), b_(b) {
    std::lock_guard<std::mutex> lk(g_mutex);
    for (auto& f : kFields) insert(QString::fromLatin1(f.name), fieldRef(f));
}

void SettingsMap::refresh() {
    std::vector<std::pair<QString, int>> now;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        for (auto& f : kFields) now.push_back({ QString::fromLatin1(f.name), fieldRef(f) });
    }
    for (auto& kv : now) if (value(kv.first).toInt() != kv.second) insert(kv.first, kv.second);   // only what changed
}

QVariant SettingsMap::updateValue(const QString& key, const QVariant& input) {
    const Field* f = fieldByName(key);
    if (!f) return value(key);
    int v = input.toInt();
    if (input.typeId() == QMetaType::Bool) v = input.toBool() ? 1 : 0;
    if (v < f->lo) v = f->lo; if (v > f->hi) v = f->hi;
    { std::lock_guard<std::mutex> lk(g_mutex); fieldRef(*f) = v; }
    auto* e = b_->engine();
    if (key == QLatin1String("enabled")) { if (e) e->setMaster(v != 0); emit b_->masterChanged(); }
    else if (key == QLatin1String("startup")) { if (e) e->setStartup(v != 0); }
#ifdef SMOOLY_HAVE_UPDATER
    else if (key == QLatin1String("autoUpdate")) smooly::updater::setAutomatic(v != 0);
#endif
    if (key == QLatin1String("onlyListed")) g_exclGen.fetch_add(1);
    if (key == QLatin1String("lang")) emit b_->languageChanged();
    b_->touched();
    return v;
}

// ---- Backend --------------------------------------------------------------------------
Backend::Backend(QObject* parent) : QObject(parent) {
    engine_ = smooly::createEngine();
    settings_ = new SettingsMap(this);
    buttons_ = new ButtonsModel(this);
    apps_ = new AppsModel(this);
    auto c = engine_->caps();
    caps_ = {
        { "pointerSpeed", c.pointerSpeed }, { "pointerCurve", c.pointerCurve }, { "cursorThemes", c.cursorThemes },
        { "shake", c.shake }, { "shakeBlur", c.shakeBlur }, { "logitech", c.logitech }, { "touchRotate", c.touchRotate },
        { "windowRules", c.windowRules }, { "deviceRules", c.deviceRules }, { "autoUpdate", c.autoUpdate },
        { "wholeNotch", c.wholeNotch }, { "appRuleHint", W(c.appRuleHint) },
        { "trackpadDir", c.trackpadDir }, { "trackpadSpeed", c.trackpadSpeed }, { "trackpadMods", c.trackpadMods },
        { "trackpadHint", W(c.trackpadHint) },
    };
#ifdef SMOOLY_LINUX_CURSORS
    // Linux: the app installs smooly's vector themes itself (cursors_linux.h).
    caps_["cursorThemes"] = smooly::cursors::themes().size() > 1;
#endif
#ifdef SMOOLY_HAVE_UPDATER
    // The in-app updater (updater.h) replaces the engine's own check on every platform.
    engine_->useExternalUpdater();
    caps_["autoUpdate"] = smooly::updater::available();
    caps_["updateNote"] = smooly::updater::unavailableReason();
    QTimer::singleShot(0, this, [] { int on; { std::lock_guard<std::mutex> lk(g_mutex); on = g_cfg.autoUpdate; } smooly::updater::start(on != 0); });
#endif
    // Edits coalesce: a slider drag writes g_cfg every step (the engine sees it live), but
    // the file is written once, 400 ms after the last change, off the GUI thread.
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &Backend::darkChanged);
#endif
    saveTimer_.setSingleShot(true);
    saveTimer_.setInterval(400);
    connect(&saveTimer_, &QTimer::timeout, this, &Backend::saveNow);
    connect(&healthTimer_, &QTimer::timeout, this, [this] {
        if (fixing_) return;
        if (!engineError_.isEmpty()) retryEngine();
        else if (isMac() && !engine_->problem().text.empty()) retryEngine();   // reports why, then retries every 2 s
    });
}

void Backend::setEngineError(const QString& e) {
    if (e == engineError_) return;
    engineError_ = e;
    if (!e.isEmpty()) qWarning("smooly: %s", qPrintable(e));   // stderr: journalctl --user -u smooly, Console.app
    else qWarning("smooly: the input engine is running again");
    emit engineErrorChanged();
    syncHealth();
}

void Backend::syncHealth() {
    const bool want = !engineError_.isEmpty() || isMac();
    const int ms = !engineError_.isEmpty() ? 2000 : 3000;
    if (!want) healthTimer_.stop();
    else if (!healthTimer_.isActive() || healthTimer_.interval() != ms) healthTimer_.start(ms);
}

// Keep raw platform details for troubleshooting. Translate on the GUI thread,
// including after a live language change, without translating commands or device names.
QString Backend::engineDetails() const {
    const auto h = engine_->inputHealth();
    const auto state = [](bool on) { return on ? T("Enabled") : T("Off"); };
    QStringList lines;
    lines << "smooly " + version() + " · " + platform() + " · " + state(h.running);
    lines << T("Mouse input") + " · " + state(h.mouse);
    lines << T("Keyboard modifiers") + " · " + state(h.keyboard);
    if (h.timeouts >= 0) lines << T("Input timeouts") + " · " + QString::number(h.timeouts);
    if (!h.conflicts.empty()) lines << T("Close other apps that control the mouse.") + " " + W(h.conflicts);
    if (!h.desktop.empty()) lines << W(h.desktop);
    if (!h.logitech.empty()) lines << "Logitech · " + W(h.logitech);
    for (const auto& d : engine_->mice())
        lines << W(d.name) + (platform() == "Linux" ? " · " + state(d.grabbed) : QString());
    return lines.join(QLatin1Char('\n'));
}

QVariantMap Backend::caps() const {
    auto result = caps_;
    if (result["appRuleHint"] == "window class") result["appRuleHint"] = T("Window class");
    if (platform() == "macOS") result["appRuleHint"] = T("Bundle ID") + " (com.apple.Safari)";
    if (!result["updateNote"].toString().isEmpty()) result["updateNote"] = T(result["updateNote"].toString());   // updater.h gives English
    if (!result["trackpadHint"].toString().isEmpty())
        result["trackpadHint"] = T("Open your system settings for touchpad options.");
    return result;
}

QVariantMap Backend::engineProblem() const {
    auto result = problem_;
    if (result.isEmpty()) return result;
    const auto command = result["command"].toString();
    QString message;
    if (platform() == "macOS") message = T("macOS isn't passing the mouse to smooly. In System Settings > Privacy & Security > Accessibility, remove smooly with the minus button and allow it again");
    else if (command.startsWith("programs.smooly")) message = T("Add %1 to your NixOS configuration and rebuild.").arg(command);
    else if (command.startsWith("sudo usermod")) message = T("The input group can read keyboards too. Log out and back in after joining.");
    else if (command.isEmpty()) message = T("Close other apps that control the mouse.");
    else message = T("Allow mouse access or run the copied command in a terminal.");
    result["text"] = message;
    return result;
}

QString Backend::engineError() const {
    if (engineError_.isEmpty()) return {};
    if (!problem_.isEmpty()) return engineProblem().value("text").toString();
    if (isMac()) return T("macOS isn't passing the mouse to smooly. In System Settings > Privacy & Security > Accessibility, remove smooly with the minus button and allow it again");
    if (engineError_.contains("mouse hook")) return T("Failed to install the mouse hook.");
    return T("smooly can't reach your mouse yet") + " · " +
           (engineError_.contains("/dev/uinput") ? "/dev/uinput" : "/dev/input");
}

void Backend::refreshProblem() {
    const smooly::EngineProblem p = engine_->problem();
    QVariantMap m;
    if (!p.text.empty())
        m = { { "text", W(p.text) }, { "command", W(p.command) }, { "canFix", !p.fixScript.empty() }, { "relogin", p.relogin } };
    problemScript_ = W(p.fixScript);
    if (m == problem_) return;
    const bool fresh = problem_.value("text") != m.value("text") && !m.isEmpty();
    problem_ = m;
    emit engineProblemChanged();
    if (fresh) emit notify(engineProblem().value("text").toString());   // the tray tells a session that has no window open
}

void Backend::copyText(const QString& text) {
    if (auto* cb = QGuiApplication::clipboard()) cb->setText(text);
}

void Backend::fixAccess() {
    if (fixing_ || problemScript_.isEmpty()) return;
    fixing_ = true; emit fixingAccessChanged();
    // pkexec asks for the password in the desktop's own polkit dialog and runs the script
    // (writes a udev rule, reloads udev) as root. The engine notices the new access itself.
    auto* p = new QProcess(this);
    auto done = [this, p](bool ok, const QString& why) {
        p->deleteLater();
        fixing_ = false; emit fixingAccessChanged();
        if (!ok) {
            qWarning("smooly: Allow access failed: %s", qPrintable(why));
            emit notify(T("Couldn't allow access (%1). Copy the command and run it in a terminal instead.").arg(why));
            return;
        }
        qWarning("smooly: access granted through pkexec");
        // udev applies the ACL a moment later; the engine picks the mice up on its own. If it
        // missed that (or couldn't start at all), start it again.
        QTimer::singleShot(1500, this, [this] {
            if (!engineError_.isEmpty() || !engine_->problem().text.empty()) retryEngine();
            else refreshProblem();
        });
    };
    connect(p, &QProcess::finished, this, [p, done](int code, QProcess::ExitStatus st) {
        if (st == QProcess::NormalExit && code == 0) done(true, {});
        else if (code == 126) done(false, QStringLiteral("the password prompt was closed"));
        else if (code == 127) done(false, QStringLiteral("no password prompt is available on this desktop"));
        else done(false, QString::fromLocal8Bit(p->readAllStandardError()).trimmed().left(200));
    });
    connect(p, &QProcess::errorOccurred, this, [done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) done(false, QStringLiteral("pkexec isn't installed"));
    });
    p->start(QStringLiteral("pkexec"), { QStringLiteral("/bin/sh"), QStringLiteral("-c"), problemScript_ });
}

Backend::~Backend() {
    ++*cursorGen_;
    if (saveTimer_.isActive()) { saveTimer_.stop(); saveNow(); }
    QThreadPool::globalInstance()->waitForDone();
    stopEngine();
}

static QString engineNotice(const QString& s) {
    if (s == "Precision mode on") return T("Precision") + " · " + T("Enabled");
    if (s == "Precision mode off") return T("Precision") + " · " + T("Off");
    if (s == "smooly is back on") return "smooly · " + T("Enabled");
    if (s.startsWith("Pointer speed ")) return T("Pointer speed") + " · " + s.section(' ', 2, 2) + "/20";
    if (s.startsWith("Sound output: ")) return T("Sound output") + " · " + s.mid(14);
    if (s.startsWith("The left button can only")) return T("Hold Ctrl, Shift, Alt or Win while you click it, or try another button");
    if (s.contains(": the thumb button can be mapped"))
        return s.section(": the thumb", 0, 0) + " · " + T("Add the thumb button in Buttons.");
    if (s.contains(" also change") || s.contains(" is running. If it also"))
        return T("Close other apps that control the mouse.") + " " + s.section(" also change", 0, 0).section(" is running.", 0, 0);
    static const char* const messages[] = {
        I18N_NOOP("Microphone muted"), I18N_NOOP("Microphone on"), I18N_NOOP("No microphone found"),
        I18N_NOOP("No other sound output to switch to"),
        I18N_NOOP("This screen doesn't let apps change its brightness"),
        I18N_NOOP("Rotate needs touch input, which this copy of Windows doesn't offer.")
    };
    for (auto key : messages) if (s == QLatin1String(key)) return T(key);
    return T(s);
}

bool Backend::startEngine() {
    smooly::EngineEvents ev;
    // Every callback may come from an engine thread: hop to the GUI thread first.
    auto post = [this](std::function<void()> fn) { QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection); };
    ev.notify = [this, post](const std::wstring& t) { QString s = W(t); post([this, s] { emit notify(engineNotice(s)); }); };
    ev.suggest = [this, post](const std::wstring& t, const std::wstring& pat, int mode) {
        Q_UNUSED(t);
        post([this, pat, mode] {
            suggestPattern_ = pat;
            suggestMode_ = mode;
            suggestText_ = T("Click to apply this rule") + " · " + W(pat) + " · " +
                           (mode == kExclWholeNotch ? T("Scroll in whole notches") : T("Ignore everything"));
            emit notify(suggestText_);
        });
    };
    ev.captured = [this, post](int code) { post([this, code] { buttons_->addCaptured(code); }); };
    ev.seen = [this, post] { post([this] { lastSeen_++; emit seen(); }); };
    ev.frontApp = [this, post](const std::wstring& a) {
        QString s = W(a), n = W(engine_->frontAppName());
        post([this, s, n] { if (s != frontApp_) { frontApp_ = s; frontAppName_ = n; emit frontAppChanged(); } });
    };
    ev.settingsChangedByEngine = [this, post] { post([this] { onEngineSettingsChanged(); }); };
    ev.profileChanged = [this, post] { post([this] { onEngineSettingsChanged(); }); };
    ev.showSettings = [this, post] { post([this] { emit showSettingsRequested(); }); };
    ev.devicesChanged = [this, post] { post([this] { emit devicesChanged(); }); };
    ev.problemChanged = [this, post] { post([this] { refreshProblem(); }); };

    std::wstring err;
    bool ok = engine_->start(ev, &err);
    setEngineError(ok ? QString() : W(err));
    refreshProblem();     // valid after a failed start too (Linux: why /dev/uinput was refused)
    syncHealth();
    // Retrying device permissions must not restart an in-flight theme download.
    if (!cursorsStarted_) {
        cursorsStarted_ = true;
#ifdef SMOOLY_CURSOR_CACHE
        // need() hashes the theme's vectors: check on a worker, act back here unless a
        // pick came first.
        const QString t = cursorTheme();
        const int gen = cursorGen_->load();
        QPointer<Backend> self(this);
        QThreadPool::globalInstance()->start([self, t, gen, genRef = cursorGen_] {
            const auto n = smooly::cursorcache::need(t);
            QMetaObject::invokeMethod(self, [self, t, gen, genRef, n] {
                if (!self || genRef->load() != gen) return;
                if (n == smooly::cursorcache::Need::Draw || n == smooly::cursorcache::Need::Download) self->prepareTheme(t, false);
                else self->applyCursors();
            }, Qt::QueuedConnection);
        });
#else
        applyCursors();
#endif
    }
    if (ok) {
        bool st = engine_->isStartupOn();
        { std::lock_guard<std::mutex> lk(g_mutex); g_cfg.startup = st ? 1 : 0; }
        settings_->refresh();
    }
    return ok;
}
void Backend::stopEngine() { if (engine_) engine_->stop(); }
bool Backend::retryEngine() { engine_->stop(); return startEngine(); }

void Backend::onEngineSettingsChanged() {
    const auto previousLanguage = settings_->value("lang");
    settings_->refresh();
    if (previousLanguage != settings_->value("lang")) emit languageChanged();
    buttons_->rebuild();
    apps_->resetIfChanged();   // the list is global: a profile swap alone leaves it as it is
    emit profilesChanged();
    emit cursorThemeChanged();
    emit masterChanged();
}

void Backend::touched(bool structural) {
    if (structural) apps_->reset();
    {   // an edit to a profile that isn't live is only in memory: the next save writes it
        std::lock_guard<std::mutex> lk(g_mutex);
        if (!editLive()) g_profiles[g_rules.edit].unsaved = true;
    }
    saveTimer_.start();
}

void Backend::buttonsTouched() {
    engine_->buttonsChanged();
    touched();
}

void Backend::saveNow() {
    PendingSave ps;
    { std::lock_guard<std::mutex> lk(g_mutex); ps = BuildSave(); }
    QThreadPool::globalInstance()->start([ps] { WriteSave(ps); });
    if (cursorWork_.isEmpty()) applyCursors();
    if (engine_) engine_->settingsChanged();
}

QString Backend::platform() const { return W(engine_->platformName()); }
QString Backend::version() const { return QStringLiteral(SMOOLY_VERSION); }
bool Backend::dark() const {
    const QByteArray force = qgetenv("SMOOLY_THEME");          // "dark" / "light": screenshots and tests
    if (force == "dark") return true;
    if (force == "light") return false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    auto cs = QGuiApplication::styleHints()->colorScheme();
    if (cs != Qt::ColorScheme::Unknown) return cs == Qt::ColorScheme::Dark;
#endif
    return QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
}
bool Backend::isMac() const {
#ifdef Q_OS_MACOS
    return true;
#else
    return false;
#endif
}

QStringList Backend::choices(const QString& key) const {
    if (key == "lang") {   // each language in its own words
        QStringList l; l << T("System");
        for (int i = 1; i < smooly::i18n::kNumLanguages; i++) l << QString::fromUtf8(smooly::i18n::kLanguages[i].name);
        return l;
    }
    static const wchar_t* const kSmooth[6] = { L"Off", L"Low", L"Medium", L"High", L"Very High", L"Buttery" };
    if (key == "smoothness") return list(kSmooth);
    if (key == "tilt") return list(kTiltActions);
    if (key == "shiftHoriz") return list(kShiftModes);
    if (key == "hspeed") return list(kHSpeedNames);
    if (key == "modCtrl" || key == "modAlt" || key == "modCmd") return list(kModActions);
    if (key == "tpDir") return list(kTpDirNames);
    if (key == "shakeSens") return list(kShakeSensNames);
    if (key == "shakeSize") return list(kShakeSizeNames);
    if (key == "size") return list(kSizeNames);
    if (key == "holdDelay") return list(kHoldDelayNames);
    if (key == "dblSpeed") {
        QStringList l = list(kDblClickNames);
        if (platform() != QLatin1String("Windows")) l[3] = T("System setting");
        return l;
    }
    if (key == "dragZone") return list(kDragZoneNames);
    if (key == "autoSpeed") return list(kAutoSpeedNames);
    if (key == "deskDist") return list(kDeskDistNames);
    if (key == "debounce") return list(kDebounceNames);
    if (key == "autoClickHz") return list(kAutoClickNames);
    if (key == "altDrag") return list(kAltDragNames);
    if (key == "smartShift") return list(kSmartShiftNames);
    if (key == "buttonActions") {
        // Index = action id. An action this platform can't do is an empty entry, which the
        // menu hides (the ids of everything after it stay put).
        QStringList l; for (int i = 0; i < kNumButtonActions; i++) l << actionLabel(i);
        for (int a : engine_->unavailableActions()) if (a >= 0 && a < l.size()) l[a] = QString();
        return l;
    }
    if (key == "scrollActions") {
        QStringList l; for (int i = 0; i < kNumScrollActions; i++) l << scrollLabel(i);
        for (int a : engine_->unavailableScrollActions()) if (a > 0 && a < l.size()) l[a] = QString();
        return l;
    }
    if (key == "dragActions") {
        QStringList l; for (int i = 0; i < kNumDragActions; i++) l << dragLabel(i);
        for (int a : engine_->unavailableDragActions()) if (a > 0 && a < l.size()) l[a] = QString();
        return l;
    }
    return {};
}

QString Backend::actionLabel(int a) const {
    struct L { int id; const char* name; };
    static const L mac[] = {
        { 10, I18N_NOOP("Hold Control") }, { 12, I18N_NOOP("Hold Option") }, { 13, I18N_NOOP("Hold Command") },
        { 20, I18N_NOOP("Mission Control") }, { 22, I18N_NOOP("Space to the left") }, { 23, I18N_NOOP("Space to the right") },
        { 30, I18N_NOOP("Full screen on / off") }, { 31, I18N_NOOP("Screenshot (selection)") }, { 32, I18N_NOOP("Lock screen") },
        { 41, I18N_NOOP("Emoji & Symbols") }, { 45, I18N_NOOP("Spotlight") }, { 66, I18N_NOOP("App Exposé (app windows)") }, { 67, I18N_NOOP("Look up & Quick Look") },
    };
    static const L linux_[] = {
        { 12, I18N_NOOP("Hold Alt") }, { 13, I18N_NOOP("Hold Super") }, { 20, I18N_NOOP("Overview") }, { 22, I18N_NOOP("Workspace left") },
        { 23, I18N_NOOP("Workspace right") }, { 32, I18N_NOOP("Lock screen") }, { 45, I18N_NOOP("App launcher") },
    };
    a = clampIdx(a, kNumButtonActions, 0);
    const QString p = platform();
    if (isMac()) { for (auto& e : mac) if (e.id == a) return T(e.name); }
    else if (p == QLatin1String("Linux")) { for (auto& e : linux_) if (e.id == a) return T(e.name); }
    return T(platformWords(QString::fromWCharArray(kButtonActions[a])));
}

// The few names the shared action lists borrow from Windows, in this platform's words.
QString Backend::platformWords(const QString& s) const {
    if (isMac()) {
        if (s == QLatin1String("Task View")) return QStringLiteral(I18N_NOOP("Mission Control"));
        if (s == QLatin1String("Switch desktop")) return QStringLiteral(I18N_NOOP("Switch Space"));
        if (s == QLatin1String("Desktops & Task View")) return QStringLiteral(I18N_NOOP("Spaces & Mission Control"));
        if (s == QLatin1String("Lock PC")) return QStringLiteral(I18N_NOOP("Lock screen"));
    } else if (platform() == QLatin1String("Linux")) {
        if (s == QLatin1String("Task View")) return QStringLiteral(I18N_NOOP("Overview"));
        if (s == QLatin1String("Switch desktop")) return QStringLiteral(I18N_NOOP("Switch workspace"));
        if (s == QLatin1String("Desktops & Task View")) return QStringLiteral(I18N_NOOP("Workspaces & Overview"));
        if (s == QLatin1String("Lock PC")) return QStringLiteral(I18N_NOOP("Lock screen"));
    }
    return s;
}
QString Backend::scrollLabel(int a) const { return T(platformWords(QString::fromWCharArray(kScrollActions[clampIdx(a, kNumScrollActions, 0)]))); }
QString Backend::dragLabel(int a) const { return T(platformWords(QString::fromWCharArray(kDragActions[clampIdx(a, kNumDragActions, 0)]))); }

QStringList Backend::cursorThemes() const {
#ifdef SMOOLY_LINUX_CURSORS
    QStringList l = smooly::cursors::themes();
#else
    QStringList l; for (auto& t : engine_->cursorThemes()) l << W(t);
#endif
#ifdef SMOOLY_CURSOR_CACHE
    // The engine lists the themes whose files exist; smooly's own are drawn or downloaded
    // when first picked, so they are offered before that too. Windows Default stays first.
    for (auto& t : smooly::cursorcache::available()) if (!l.contains(t)) l << t;
    if (l.size() > 2) std::sort(l.begin() + 1, l.end(), [](const QString& a, const QString& b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
#endif
    return l;
}

QStringList Backend::cursorThemeLabels(const QStringList& themes) const {
    QStringList labels = themes;
#ifdef SMOOLY_CURSOR_CACHE
    using namespace smooly::cursorcache;
    for (const Pack& pack : readPacks(bundledDir() + QStringLiteral("/packs.ini"))) {
        int i = themes.indexOf(pack.name);
        if (i >= 0 && need(pack.name) == Need::Download)
            labels[i] += QStringLiteral("  ↓ %1 MB").arg(pack.size / 1000000.0, 0, 'f', 1);
    }
#endif
    return labels;
}

#ifdef SMOOLY_CURSOR_CACHE
void Backend::prepareTheme(const QString& theme, bool select) {
    using namespace smooly::cursorcache;
    const int gen = ++*cursorGen_;
    const Need n = need(theme);
    setPendingTheme(theme);
    setCursorWork(n == Need::Download ? T("Downloading the %1 cursors…").arg(theme)
                                      : T("Drawing the %1 cursors…").arg(theme));
    auto genRef = cursorGen_;
    QPointer<Backend> self(this);
    QThreadPool::globalInstance()->start([self, genRef, gen, theme, select] {
        auto pct = std::make_shared<std::atomic<int>>(-1);
        QString err;
        const bool ok = prepare(theme, &err,
            [self, genRef, gen, theme, pct](qint64 done, qint64 total) {
                const int p = total > 0 ? int(done * 100 / total) : 0;
                if (p == pct->exchange(p)) return;                        // only when the number changes
                QMetaObject::invokeMethod(self, [self, genRef, gen, theme, p] {
                    if (self && genRef->load() == gen) self->setCursorWork(T("Downloading the %1 cursors… %2 %").arg(theme).arg(p));
                }, Qt::QueuedConnection);
            },
            [genRef, gen] { return genRef->load() != gen; });
        QMetaObject::invokeMethod(self, [self, genRef, gen, theme, select, ok, err] {
            if (!self || genRef->load() != gen) return;                  // a newer pick took over
            self->setCursorWork({});
            if (!ok) {
                self->setPendingTheme({});
                if (!err.isEmpty()) emit self->notify(err);
                emit self->cursorThemeChanged();                         // the picker goes back to the theme in use
                return;
            }
            if (select && self->cursorTheme() != theme) {
                { std::lock_guard<std::mutex> lk(g_mutex); g_cfg.theme = WS(theme); }
                emit self->cursorThemeChanged();
                self->touched();
            } else {
#ifdef SMOOLY_LINUX_CURSORS
                self->applyCursors();
#else
                self->engine_->reapplyCursors();
#endif
            }
            self->setPendingTheme({});
            self->themesRev_++;
            emit self->cursorThemesListChanged();
        }, Qt::QueuedConnection);
    });
}
#endif

// Where the user's own cursor packs go: the engine and cursors_linux.cpp both look there.
static QString userCursorDir() {
#ifdef SMOOLY_LINUX_CURSORS
    return smooly::cursors::userThemeDir();
#elif defined(_WIN32)
    return qEnvironmentVariable("APPDATA") + QStringLiteral("/smooly/cursors");
#else
    return {};
#endif
}

// Does `dir` hold cursors directly (or an svg theme)?
static bool holdsCursors(const QString& dir) {
    QDir d(dir);
    return QFileInfo::exists(dir + QStringLiteral("/svg/index.ini"))
        || !d.entryList({ QStringLiteral("*.cur"), QStringLiteral("*.ani"), QStringLiteral("*.CUR"), QStringLiteral("*.ANI") },
                        QDir::Files).isEmpty();
}

void Backend::addCursorPack() {
    const QString dest = userCursorDir();
    if (dest.isEmpty()) return;
    QString src = QFileDialog::getExistingDirectory(nullptr, T("Choose a cursor pack folder"), QDir::homePath());
    if (src.isEmpty()) return;
    // A pack with size folders (Regular / Large ...) is fine too: one level down counts.
    // Packs split by size ("1. Normal", "2. Large" ...) don't share smooly's folder names,
    // so take the normal-size folder (or the first with cursors) as the pack.
    QString name = QFileInfo(src).fileName().trimmed();
    if (!holdsCursors(src)) {
        QString pick;
        for (auto& e : QDir(src).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (!holdsCursors(e.absoluteFilePath())) continue;
            const QString n = e.fileName().toLower();
            if (pick.isEmpty() || n.contains(QStringLiteral("normal")) || n.contains(QStringLiteral("regular")))
                pick = e.absoluteFilePath();
            if (n.contains(QStringLiteral("normal")) || n.contains(QStringLiteral("regular"))) break;
        }
        if (pick.isEmpty()) { emit notify(T("That folder has no cursors (.cur or .ani files) in it.")); return; }
        src = pick;
    }
    name.remove(QRegularExpression(QStringLiteral("^[0-9]+\\.\\s*")));   // "1. Normal" -> "Normal"
    if (name.isEmpty()) name = T("My cursors");
    QString base = name;
    for (int i = 2; QFileInfo::exists(dest + u'/' + name); i++) name = base + QStringLiteral(" %1").arg(i);
    QThreadPool::globalInstance()->start([this, src, dest, name] {
        // Only what a theme needs, at most 64 MB.
        const QString to = dest + u'/' + name;
        qint64 total = 0;
        bool copied = true;
        QDirIterator it(src, { QStringLiteral("*.cur"), QStringLiteral("*.ani"), QStringLiteral("*.inf"), QStringLiteral("*.svg"),
                               QStringLiteral("*.ini"), QStringLiteral("*.CUR"), QStringLiteral("*.ANI"), QStringLiteral("*.INF") },
                        QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            total += it.fileInfo().size();
            if (total > (64 << 20)) { copied = false; break; }
            QString rel = QDir(src).relativeFilePath(it.filePath());
            QDir().mkpath(QFileInfo(to + u'/' + rel).absolutePath());
            copied &= QFile::copy(it.filePath(), to + u'/' + rel);
        }
        QMetaObject::invokeMethod(this, [this, copied, to, name] {
            if (!copied) {
                QDir(to).removeRecursively();
                emit notify(T("Couldn't add that cursor pack (it may be over 64 MB)."));
                return;
            }
            themesRev_++;
            emit cursorThemesListChanged();
            setCursorTheme(name);
        }, Qt::QueuedConnection);
    });
}

// Linux: the desktop owns the cursor, so the app (not the engine) builds the chosen theme
// and points the desktop at it, on a worker thread; only when theme or size changed.
void Backend::applyCursors() {
#ifdef SMOOLY_LINUX_CURSORS
    QString theme; int pct;
    { std::lock_guard<std::mutex> lk(g_mutex); theme = W(g_cfg.theme); pct = g_cfg.cursorScale; }
    QString key = theme + u'|' + QString::number(pct);
    if (key == cursorsApplied_) return;
    const bool first = cursorsApplied_.isEmpty();
    cursorsApplied_ = key;
    if (first && (theme.isEmpty() || theme == smooly::cursors::defaultName())) return;
    QThreadPool::globalInstance()->start([this, theme, pct, key] {
        QString err;
        const bool ok = smooly::cursors::apply(theme, pct, &err);
        QMetaObject::invokeMethod(this, [this, key, ok, err] {
            if (key != cursorsApplied_ || ok) return;
            cursorsApplied_.clear();
            if (!err.isEmpty()) emit notify(err);
        }, Qt::QueuedConnection);
    });
#endif
}
QString Backend::cursorTheme() const { std::lock_guard<std::mutex> lk(g_mutex); return W(g_cfg.theme); }
void Backend::setCursorTheme(const QString& t) {
    if (!pendingTheme_.isEmpty() && pendingTheme_ == t) return;
#ifdef SMOOLY_CURSOR_CACHE
    ++*cursorGen_;                                     // any pick cancels one still being prepared
    const auto n = smooly::cursorcache::need(t);
    if (n == smooly::cursorcache::Need::Draw || n == smooly::cursorcache::Need::Download) { prepareTheme(t, true); return; }
    setCursorWork({});
#endif
    if (cursorTheme() == t) { setPendingTheme({}); applyCursors(); return; }
    { std::lock_guard<std::mutex> lk(g_mutex); g_cfg.theme = WS(t); }
    emit cursorThemeChanged();
    setPendingTheme({});
    touched();
}

QVariantList Backend::mice() const {
    QVariantList l;
    for (auto& m : engine_->mice()) l << QVariantMap{ { "name", W(m.name) }, { "id", W(m.id) }, { "grabbed", m.grabbed } };
    return l;
}
QStringList Backend::runningApps() const { QStringList l; for (auto& a : engine_->runningApps()) l << W(a); return l; }
QString Backend::status() const {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto rules = g_rules;
    rules.uiFront = false; // show the profile that applies when focus returns to the app
    const int k = rules.wanted();
    const Config& c = k != g_activeProf && k >= 0 && k < int(g_profiles.size()) ? g_profiles[k].cfg : g_cfg;
    QStringList lines;
    lines << T("Detected app") + " · " + (rules.app.empty() ? QStringLiteral("—") : W(rules.app));
    if (!rules.pattern.empty()) lines << T("Rule") + " · " + W(rules.pattern);
    lines << T("Profile") + " · " + (k > 0 && k < int(g_profiles.size()) ? W(g_profiles[k].name) : T("Main"));
    QString reason;
    if (!engineError_.isEmpty() || !problem_.isEmpty()) reason = T("smooly can't reach your mouse yet");
    else if (!g_cfg.enabled) reason = T("smooly is paused");
    else if (rules.flags == 3) reason = rules.pattern.empty() ? T("Only act in apps on this list") : T("Ignore everything");
    else if (rules.flags & 1) reason = T("Native (unsmoothed)");
    else if (!c.scrollOn || !c.smoothness) reason = T("Smooth scrolling") + " · " + T("Off");
    else if (rules.flags & smooly::kViewerWheel) reason = T("Image viewer") + " · " + T("Native (unsmoothed)");
    else if (rules.flags & 4) reason = T("Scroll in whole notches");
    else reason = T("Smooth scrolling");
    lines << reason;
    if (rules.flags == 2) lines << T("Ignore buttons");
    return lines.join(QLatin1Char('\n'));
}

QString Backend::diagnostics() const {
    // Allowlist only. Never serialize the settings file, app identifiers or free text.
    QString report = "smooly " + version() + " / " + platform();
    const auto health = engine_->inputHealth();
    std::lock_guard<std::mutex> lk(g_mutex);
    auto rules = g_rules;
    rules.uiFront = false;
    const int k = rules.wanted();
    const Config& c = k != g_activeProf && k >= 0 && k < int(g_profiles.size()) ? g_profiles[k].cfg : g_cfg;
    auto add = [&](const char* key, int v) { report += "\n" + QString::fromLatin1(key) + "=" + QString::number(v); };
    add("running", health.running);
    add("mouseInput", health.mouse);
    add("keyboardInput", health.keyboard);
    if (health.timeouts >= 0) add("inputTimeouts", health.timeouts);
    add("engineError", !engineError_.isEmpty());
    add("accessProblem", !problem_.isEmpty());
    add("enabled", g_cfg.enabled);
    add("appDetected", !rules.app.empty());
    add("ruleMatched", !rules.pattern.empty());
    add("onlyListed", g_cfg.onlyListed);
    add("ruleFlags", rules.flags);
    add("customProfile", k > 0);
    add("scrollOn", c.scrollOn);
    add("smoothness", c.smoothness);
    add("speedPx", c.speedPx);
    add("glide", c.glide);
    add("reverse", c.reverse);
    add("zoomSpeed", c.zoomSpeed);
    add("slowPrecise", c.slowPrecise);
    add("accelAmt", c.accelAmt);
    add("modCtrl", c.modCtrl);
    add("modAlt", c.modAlt);
    add("modCmd", c.modCmd);
    return report;
}
QString Backend::keyLabel(int packed) const { return keys::label(packed, isMac()); }
int Backend::packKey(int k, int m, quint32 nv) const { return keys::packFromQt(k, m, nv); }
bool Backend::isModifierKey(int k) const { return keys::isModifierOnly(k); }

// ---- profiles -------------------------------------------------------------------------
QStringList Backend::profiles() const {
    std::lock_guard<std::mutex> lk(g_mutex);
    QStringList l; for (auto& p : g_profiles) l << (p.id == 0 ? T("Main") : W(p.name));   // the first can't be renamed
    return l;
}
int Backend::editProfile() const { std::lock_guard<std::mutex> lk(g_mutex); return g_rules.edit; }
int Backend::activeProfile() const { std::lock_guard<std::mutex> lk(g_mutex); return g_activeProf; }
void Backend::setEditProfile(int k) {
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (k < 0 || k >= (int)g_profiles.size() || k == g_rules.edit) return;
        g_rules.edit = k;
    }
    if (saveTimer_.isActive()) { saveTimer_.stop(); saveNow(); }   // finish edits to the old one first
    engine_->applyProfileRules();
    onEngineSettingsChanged();
    emit editProfileChanged();
}
void Backend::setWindowInFront(bool front) {
    { std::lock_guard<std::mutex> lk(g_mutex); if (g_rules.uiFront == front) return; g_rules.uiFront = front; }
    engine_->applyProfileRules();
}
bool Backend::createProfile(const QString& name) {
    if (saveTimer_.isActive()) { saveTimer_.stop(); saveNow(); }
    int k;
    k = CreateProfile(WS(name.trimmed().left(60)));   // locks for the change in memory, saves after
    if (k < 0) return false;
    emit profilesChanged();
    setEditProfile(k);
    return true;
}
void Backend::renameProfile(const QString& name) {
    int k; { std::lock_guard<std::mutex> lk(g_mutex); k = g_rules.edit; }   // only this thread changes it
    RenameProfile(k, WS(name.trimmed().left(60)));
    apps_->reset();                 // Apps rows show the name ("Use profile: Games")
    emit profilesChanged();
}
void Backend::deleteProfile() {
    int k; { std::lock_guard<std::mutex> lk(g_mutex); k = g_rules.edit; }
    DeleteProfile(k);
    engine_->applyProfileRules();
    onEngineSettingsChanged();
    emit editProfileChanged();
}
void Backend::pinProfile(int k) {
    { std::lock_guard<std::mutex> lk(g_mutex); g_rules.pin = (k >= 0 && k < (int)g_profiles.size()) ? k : -1; }
    engine_->applyProfileRules();
    onEngineSettingsChanged();
}
int Backend::pinnedProfile() const { std::lock_guard<std::mutex> lk(g_mutex); return g_rules.pin; }

// ---- misc -----------------------------------------------------------------------------
// The platform's file panel through QFileDialog (Widgets is already here for the tray), so
// the app ships no QML dialog module: that one pulled in seven more libraries for two buttons.
QUrl Backend::pickSettingsFile(bool saving) {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString filter = QStringLiteral("smooly settings (*.ini);;All files (*)");
    QString f = saving ? QFileDialog::getSaveFileName(nullptr, T("Back up settings"), dir + QStringLiteral("/smooly-settings.ini"), filter)
                       : QFileDialog::getOpenFileName(nullptr, T("Restore settings"), dir, filter);
    if (f.isEmpty()) return {};
    if (saving && QFileInfo(f).suffix().isEmpty()) f += QStringLiteral(".ini");
    return QUrl::fromLocalFile(f);
}
QString Backend::exportSettings(const QUrl& file) {
    if (saveTimer_.isActive()) saveTimer_.stop();
    bool ok;
    ok = ExportSettings(WS(file.toLocalFile()));   // snapshots under g_mutex, copies without it
    return ok ? QString() : T("Couldn't write the backup file.");
}
QString Backend::importSettings(const QUrl& file) {
    std::wstring err; bool ok;
    ok = ImportSettings(WS(file.toLocalFile()), &err);   // file I/O off g_mutex, swaps in memory under it
    if (!ok) {
        if (err == L"Couldn't read the backup file.") return T("Couldn't read the backup file.");
        if (err == L"Couldn't copy the backup file.") return T("Couldn't copy the backup file.");
        return T("That file isn't a smooly settings backup.");
    }
    engine_->reloadAll();
    onEngineSettingsChanged();
    emit editProfileChanged();
    return QString();
}
QString Backend::resetAllSettings() {
    std::wstring err; bool ok;
    ok = ResetSettings(&err);
    if (!ok) return T("Couldn't write the settings file.");
    engine_->reloadAll();
    onEngineSettingsChanged();
    emit editProfileChanged();
    applyCursors();                                     // back to the system's own cursors
    return QString();
}
void Backend::openUrl(const QString& url) { QDesktopServices::openUrl(QUrl(url)); }
void Backend::checkForUpdates() {
#ifdef SMOOLY_HAVE_UPDATER
    smooly::updater::checkNow();
#else
    engine_->checkForUpdates(false);
#endif
}
void Backend::setStartup(bool on) { settings_->setProperty("startup", on); engine_->setStartup(on); }
void Backend::previewPointerSpeed(int v) { engine_->previewPointerSpeed(v); }
void Backend::setCapturing(bool on) {
    if (on == capturing_) return;
    capturing_ = on;
    engine_->setCapture(on);
    emit capturingChanged();
}
void Backend::setCaptureRect(qreal x, qreal y, qreal w, qreal h) { engine_->setCaptureRect(x, y, w, h); }
void Backend::suggestionClicked(const QString& shown) {
    // Only a click on the suggestion itself applies it: any later message (a problem, an
    // update) replaces it on screen, and clicking that must not add a rule.
    if (suggestPattern_.empty() || shown != suggestText_) return;
    apps_->add(W(suggestPattern_), suggestMode_);
    suggestPattern_.clear();
}
