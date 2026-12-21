// main.cpp: smooly's process. The engine runs all the time; the tray (menu bar on macOS)
// is the only UI until the settings window is asked for. The window's QML is built on
// first open and torn down a minute after it closes, so a smooly that sits in the tray
// holds no QML engine, no scene graph and no GPU context.
#include "backend.h"
#include "i18n.h"
#include "iconprovider.h"
#include "store.h"
#include <QAction>
#include <QAnimationDriver>
#include <QActionGroup>
#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QThread>
#include <cerrno>
#include <cstring>
#include <functional>
#include <memory>
#include <QProcess>
#if defined(__linux__) && defined(__GLIBC__)
#include <malloc.h>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#include <malloc/malloc.h>
#endif
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif
#include <cstdio>
#include <QFile>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QImage>
#include <QPainter>
#include <QTimer>
#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#endif
#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
namespace smooly { void migrateLegacyLinuxConfig(); }   // src/engine/linux: imports the old smooly-linux config.toml once
#endif

static QString instanceName() {
    QString user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME"));
    QString name = QStringLiteral("smooly-") + user;
    // A copy on a throwaway SMOOLY_HOME (tests, screenshots) is its own instance: it must
    // never hand off to, or replace, the copy running on the real settings.
    const QByteArray home = qgetenv("SMOOLY_HOME");
    if (!home.isEmpty()) name += QLatin1Char('-') + QString::number(qHash(home), 16);
    return name;
}

// ---- single instance --------------------------------------------------------------------
// The running copy greets every connection with "smooly-hello <version>". A second copy
// reads that: the same version gets its request ("show", "background", "toggle") and the
// second copy exits; a different version (a package upgrade left the old one running) is
// told to "quit", and the new copy takes over. Copies up to 0.6.8 never greet; on Linux
// one whose binary has been deleted from disk is an upgraded-away copy, and is stopped
// with SIGTERM (the kernel releases its mouse grabs and virtual devices as it exits).
static const QByteArray kHello = "smooly-hello ";
static const int kRestartCode = 75;   // app.exec() result: re-exec the updated binary

struct Running { std::unique_ptr<QLocalSocket> sock; QString version; qint64 pid = 0; };

static Running findRunning() {
    Running r;
    r.sock = std::make_unique<QLocalSocket>();
    r.sock->connectToServer(instanceName());
    if (!r.sock->waitForConnected(300)) { r.sock.reset(); return r; }
#ifdef Q_OS_LINUX
    ucred cr{}; socklen_t len = sizeof cr;
    if (getsockopt((int)r.sock->socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &cr, &len) == 0) r.pid = cr.pid;
#endif
    // A busy copy (loading its window) may take a moment to greet.
    QElapsedTimer t; t.start();
    while (!r.sock->canReadLine() && t.elapsed() < 1500 && r.sock->state() == QLocalSocket::ConnectedState)
        r.sock->waitForReadyRead(100);
    if (r.sock->canReadLine()) {
        const QByteArray line = r.sock->readLine().trimmed();
        if (line.startsWith(kHello)) r.version = QString::fromUtf8(line.mid(kHello.size()));
    }
    return r;
}

static bool processGone(qint64 pid) {
#ifdef Q_OS_LINUX
    return pid <= 0 || (::kill((pid_t)pid, 0) != 0 && errno == ESRCH);
#else
    Q_UNUSED(pid); return true;
#endif
}
static bool waitGone(qint64 pid, int ms) {
    QElapsedTimer t; t.start();
    while (!processGone(pid)) { if (t.elapsed() > ms) return false; QThread::msleep(20); }
    return true;
}

// Linux: whether a copy that doesn't greet runs a binary since replaced on disk.
static bool runsDeletedBinary(qint64 pid) {
#ifdef Q_OS_LINUX
    if (pid <= 0) return false;
    const QString exe = QFile::symLinkTarget(QStringLiteral("/proc/%1/exe").arg(pid));
    return exe.endsWith(QStringLiteral(" (deleted)"));
#else
    Q_UNUSED(pid); return false;
#endif
}

// Stop the running copy and wait until it's gone (its mouse grabs with it).
static bool stopRunning(Running& r) {
    if (!r.version.isEmpty()) {                          // speaks the protocol: ask it
        r.sock->write("quit\n");
        r.sock->waitForBytesWritten(300);
        if (r.sock->state() == QLocalSocket::ConnectedState) r.sock->waitForDisconnected(6000);
        if (waitGone(r.pid, 3000)) return true;
    }
#ifdef Q_OS_LINUX
    if (r.pid > 0 && r.pid != QCoreApplication::applicationPid()) {
        ::kill((pid_t)r.pid, SIGTERM);
        if (waitGone(r.pid, 3000)) return true;
        ::kill((pid_t)r.pid, SIGKILL);
        return waitGone(r.pid, 1000);
    }
#endif
    return r.version.isEmpty() ? false : r.sock->state() != QLocalSocket::ConnectedState;
}

static void sendTo(Running& r, const QString& cmd) {
    r.sock->write(cmd.toUtf8() + '\n');
    r.sock->waitForBytesWritten(300);
}

// ---- update watch (Linux) -----------------------------------------------------------------
// A package upgrade replaces smooly's files under a running background copy, which then
// keeps running the deleted old binary (and would load new QML plugins into old code the
// next time its window opens). It watches its own binary: once that's replaced and the
// upgrade has settled, it restarts itself in place (exec, so a systemd service keeps its
// PID) while the window is closed, or right after the window closes.
#ifdef Q_OS_LINUX
static QString ownBinary() {
    const QString ai = qEnvironmentVariable("APPIMAGE");
    if (!ai.isEmpty()) return ai;
    QString exe = QFile::symLinkTarget(QStringLiteral("/proc/self/exe"));
    if (exe.endsWith(QStringLiteral(" (deleted)"))) exe.chop(10);
    return exe;
}
// What to exec to start the new version the way the launcher does: the AppImage, else
// AppRun (its hooks set qt.conf and the library path), else the binary itself.
static QString relaunchProgram() {
    const QString ai = qEnvironmentVariable("APPIMAGE");
    if (!ai.isEmpty() && QFile::exists(ai)) return ai;
    const QString dir = qEnvironmentVariable("APPDIR");
    if (!dir.isEmpty() && QFile::exists(dir + QStringLiteral("/AppRun"))) return dir + QStringLiteral("/AppRun");
    return ownBinary();
}

class UpdateWatch : public QObject {
public:
    explicit UpdateWatch(std::function<void()> ready) : ready_(std::move(ready)) {
        path_ = ownBinary();
        struct stat st{};
        if (path_.isEmpty() || ::stat(QFile::encodeName(path_).constData(), &st) != 0) return;
        ino_ = st.st_ino; dev_ = st.st_dev; mtime_ = st.st_mtime;
        settle_.setSingleShot(true);
        settle_.setInterval(3000);                       // let the package manager finish
        connect(&settle_, &QTimer::timeout, this, [this] { check(); });
        auto poke = [this] { settle_.start(); };
        connect(&w_, &QFileSystemWatcher::fileChanged, this, poke);
        connect(&w_, &QFileSystemWatcher::directoryChanged, this, poke);   // replaced by rename
        w_.addPath(path_);
        w_.addPath(QFileInfo(path_).absolutePath());
    }
private:
    void check() {
        if (done_) return;
        struct stat st{};
        if (::stat(QFile::encodeName(path_).constData(), &st) != 0) { settle_.start(); return; }   // mid-replace
        if (st.st_ino == ino_ && st.st_dev == dev_ && st.st_mtime == mtime_) {
            if (!w_.files().contains(path_)) w_.addPath(path_);
            return;                                      // something else in the folder changed
        }
        if (!(st.st_mode & S_IXUSR)) { settle_.start(); return; }
        done_ = true;
        ready_();
    }
    QFileSystemWatcher w_;
    QTimer settle_;
    QString path_;
    ino_t ino_ = 0; dev_t dev_ = 0; time_t mtime_ = 0;
    bool done_ = false;
    std::function<void()> ready_;
};
#endif

// The window's font, set once before the first window is built (a tray-only session never
// pays for it). Each platform gets its own UI face: the system font on macOS, Segoe UI
// (Variable on Windows 11) on Windows, and the bundled Inter on Linux, where the default is
// often DejaVu Sans. SMOOLY_FONT=<family> overrides it.
static void applyUiFont() {
    static bool done = false;
    if (done) return;
    done = true;
    QFont f = QApplication::font();
    QString family = qEnvironmentVariable("SMOOLY_FONT");
#if defined(Q_OS_MACOS)
    if (family.isEmpty()) f = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
#elif defined(Q_OS_WIN)
    if (family.isEmpty())
        family = QFontDatabase::hasFamily(QStringLiteral("Segoe UI Variable Text")) ? QStringLiteral("Segoe UI Variable Text")
                                                                                    : QStringLiteral("Segoe UI");
#else
    if (family.isEmpty()) {
        QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Inter-Regular.ttf"));
        if (QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Inter-SemiBold.ttf")) >= 0) family = QStringLiteral("Inter");
    }
#endif
    if (!family.isEmpty()) f.setFamilies({family});
    f.setPixelSize(13);
    QApplication::setFont(f);
    // Text drawn by the platform's rasteriser (hinted, like every other app) rather than
    // Qt Quick's distance fields, which look soft at 11-13 px.
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
#ifdef Q_OS_MACOS
    // On macOS the window is drawn on the CPU. Any Metal render pass after a pause makes the
    // GPU driver set aside about 88 MB for the process and hold it for a second or more: a
    // bare CAMetalLayer window does it too, whatever its size. So each time the idle window
    // redrew (activated, hovered, scrolled) the footprint jumped from 85 to 177 MB. This
    // window is small and mostly still: the software renderer repaints only what changed
    // (2-7 ms a frame), needs no GPU context and holds 30 MB less while open.
    // QT_QUICK_BACKEND or QSG_RHI_BACKEND in the environment still picks the renderer.
    if (!qEnvironmentVariableIsSet("QT_QUICK_BACKEND") && !qEnvironmentVariableIsSet("QSG_RHI_BACKEND"))
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
#elif defined(Q_OS_LINUX)
    // Linux too: an OpenGL window loads the Mesa driver (and its LLVM) into the process for
    // good, so smooly sat at 213 MB with the window open and 204 MB after it was unloaded;
    // drawn on the CPU it is 71 MB open. The window is small and mostly still, and the
    // software renderer repaints only what changed. QT_QUICK_BACKEND / QSG_RHI_BACKEND
    // still pick the renderer.
    if (!qEnvironmentVariableIsSet("QT_QUICK_BACKEND") && !qEnvironmentVariableIsSet("QSG_RHI_BACKEND"))
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
#endif
}

#ifdef Q_OS_MACOS
// Animations at the display's rate under the software renderer.
//
// With no render thread, Qt Quick steps its animations from a 16 ms timer: 62 steps a second
// whatever the display does, so on a 120 Hz panel a fade or a pop drew every other frame
// (measured: 16.6 ms between frames, 64 a second). macOS already delivers the window's
// update requests on the display's vsync, so this driver steps the animations there
// instead: one step per frame the display shows, and each step is drawn in that same frame.
// While nothing animates it asks for nothing: no update requests, no timer.
//
// A window that is not on screen gets no update requests, and an animation must still end
// (a Behavior, a fade a Timer is waiting on), so while one runs a timer checks every 16 ms
// that a step happened and steps it itself if not.
class VsyncAnimationDriver final : public QAnimationDriver {
public:
    explicit VsyncAnimationDriver(QQuickWindow* w) : QAnimationDriver(w), win_(w) {
        w->installEventFilter(this);
        backstop_.setInterval(16);
        backstop_.setTimerType(Qt::PreciseTimer);
        connect(&backstop_, &QTimer::timeout, this, [this] { if (isRunning() && sinceStep_.elapsed() > 24) step(); });
    }
protected:
    void start() override {
        QAnimationDriver::start();
        sinceStep_.start();
        backstop_.start();
        win_->requestUpdate();
    }
    void stop() override {
        backstop_.stop();
        QAnimationDriver::stop();
    }
    bool eventFilter(QObject* o, QEvent* e) override {
        // Before the window handles the request, so what this step changes is drawn by it.
        if (o == win_ && e->type() == QEvent::UpdateRequest && isRunning()) {
            step();
            if (isRunning()) win_->requestUpdate();   // the next vsync
        }
        return false;
    }
private:
    void step() { sinceStep_.start(); advance(); }
    QQuickWindow* win_;
    QTimer backstop_;
    QElapsedTimer sinceStep_;
};
#endif

class App : public QObject {
public:
    App(Backend* b, bool background) : b_(b) {
        unload_.setSingleShot(true);
        unload_.setInterval(60 * 1000);
        connect(&unload_, &QTimer::timeout, this, [this] { unloadWindow(); });
        { int lang; { std::lock_guard<std::mutex> lk(g_mutex); lang = g_cfg.lang; } smooly::i18n::apply(lang); }
        buildTray();
        connect(b_, &Backend::languageChanged, this, [this] { applyLanguage(); }, Qt::QueuedConnection);
        connect(b_, &Backend::showSettingsRequested, this, [this] { showWindow(); });
        connect(b_, &Backend::notify, this, [this](const QString& t) {
            if (win_ && win_->isActive()) return;   // the window shows it as a notice (Main.qml)
            if (tray_ && QSystemTrayIcon::supportsMessages()) { lastTrayMsg_ = t; tray_->showMessage(QStringLiteral("smooly"), t, QSystemTrayIcon::NoIcon, 6000); }
        });
        connect(b_, &Backend::masterChanged, this, [this] { syncTray(); });
        connect(b_, &Backend::profilesChanged, this, [this] { rebuildProfileMenu(); });
        connect(b_, &Backend::frontAppChanged, this, [this] { syncTray(); });
        connect(b_, &Backend::engineErrorChanged, this, [this] { syncTray(); });
        connect(b_, &Backend::engineProblemChanged, this, [this] { syncTray(); });
        if (!background || !tray_ || !b_->trouble().isEmpty() || g_firstRun) showWindow();
#ifdef Q_OS_MACOS
        qApp->installEventFilter(this);
#endif
    }

#ifdef Q_OS_MACOS
    // On macOS closing a window destroys its native window. Shown again (within the minute
    // before it is unloaded), Qt Quick's software renderer has nothing new to draw, Qt finds
    // its last frame "up to date" and never puts it on the new window's layer: the window
    // sat empty, in its background colour, until something on it changed (measured: blank
    // for 4-20 s on every reopen, 0.6.16 and 0.6.17 alike; a hidden window reopens drawn).
    // So closing it (the red button, Command-W) hides it. A quit still closes it: Qt asks
    // every window to close while quitting, and a window that refused would cancel the quit
    // (and a logout). The Quit event reaches the application before any window is asked.
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() == QEvent::Quit && o == qApp) {
            quitting_ = true;
            QTimer::singleShot(0, this, [this] { quitting_ = false; });   // if the quit was cancelled
        } else if (e->type() == QEvent::Close && win_ && o == win_ && !quitting_) {
            e->ignore();
            win_->hide();
            return true;
        }
        return false;
    }
    bool quitting_ = false;
#endif
    QString lastTrayMsg_;
    QActionGroup* profGroup_ = nullptr;   // the tray's profile choices (owned by profMenu_)   // the tray message on screen, so a click on it is read as that one

    // A newer version was installed under us: restart into it now if the window is closed,
    // else say so and restart as soon as it closes.
    void updateReady() {
        restartPending_ = true;
        if (!win_ || !win_->isVisible()) { QCoreApplication::exit(kRestartCode); return; }
        lastTrayMsg_.clear();
        if (tray_ && QSystemTrayIcon::supportsMessages())
            tray_->showMessage(T("smooly was updated"),
                               T("Restart to finish updating: smooly restarts into the new version when you close this window."),
                               QSystemTrayIcon::NoIcon, 10000);
    }

    void command(const QString& c) {
        if (c == QLatin1String("quit")) { QCoreApplication::quit(); return; }
        if (c == QLatin1String("toggle")) b_->settings()->set(QStringLiteral("enabled"), b_->settings()->value("enabled").toBool() ? 0 : 1);
        else if (c != QLatin1String("background")) showWindow();
    }

    void showWindow() {
        unload_.stop();
        if (!qml_) {
            applyUiFont();
            qml_ = new QQmlApplicationEngine(this);
            qml_->addImageProvider(QStringLiteral("icon"), new IconProvider);
            qml_->rootContext()->setContextProperty(QStringLiteral("App"), b_);
            qml_->rootContext()->setContextProperty(QStringLiteral("S"), b_->settings());
            qml_->load(QUrl(QStringLiteral("qrc:/qt/qml/Smooly/qml/Main.qml")));
            if (qml_->rootObjects().isEmpty()) { qml_->deleteLater(); qml_ = nullptr; return; }   // the next open tries again
            win_ = qobject_cast<QQuickWindow*>(qml_->rootObjects().first());
            if (win_) {
#ifdef Q_OS_MACOS
                // The window owns the driver: it goes (and uninstalls itself) with the window.
                if (win_->rendererInterface()->graphicsApi() == QSGRendererInterface::Software && !qEnvironmentVariableIsSet("SMOOLY_NO_VSYNC_ANIM"))
                    (new VsyncAnimationDriver(win_))->install();
#endif
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
                // One band, the modern macOS way: the toolbar runs up under the traffic lights.
                win_->setFlags(win_->flags() | Qt::ExpandedClientAreaHint | Qt::NoTitleBarBackgroundHint);
                auto inset = [this] { if (win_) b_->setTitleBarInset(win_->safeAreaMargins().top()); };
                connect(win_, &QWindow::safeAreaMarginsChanged, this, inset);
                inset();
#endif
#ifdef Q_OS_WIN
                // Title bar follows the app's light / dark look (Windows 10 2004+ and 11).
                auto frame = [this] {
                    if (!win_) return;
                    BOOL on = b_->dark() ? TRUE : FALSE;
                    DwmSetWindowAttribute(reinterpret_cast<HWND>(win_->winId()), 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &on, sizeof on);
                };
                connect(b_, &Backend::darkChanged, win_, frame);
                frame();
#endif
                connect(win_, &QQuickWindow::visibleChanged, this, [this](bool v) {
                    if (!v) {
                        b_->setCapturing(false); b_->setWindowInFront(false);
                        if (restartPending_) { QCoreApplication::exit(kRestartCode); return; }
                        unload_.start();   // with or without a tray: opening again reloads it
                    }
                });
                connect(win_, &QQuickWindow::activeChanged, this, [this] { b_->setWindowInFront(win_ && win_->isActive()); });
            }
        }
        if (win_) { win_->show(); win_->raise(); win_->requestActivate(); }
    }

    void runShots(const QString& dir) {
        showWindow();
        if (!win_) { QCoreApplication::exit(2); return; }
        shot(dir, 0);
    }

private:
    void shot(const QString& dir, int page) {
        const int n = win_->property("pages").toList().size();   // 5 on macOS (no Pointer page), else 6
        if (page == n) {                       // one more: the shared pop-up menu, open
            win_->setProperty("page", 2);
            QMetaObject::invokeMethod(win_, "shotMenu");
            QTimer::singleShot(300, this, [this, dir, page] {
                win_->grabWindow().save(dir + QStringLiteral("/menu.png"));
                QMetaObject::invokeMethod(win_, "shotMenuClose");
                // Then a notice: shown (toast.png), and gone by itself with the pointer left
                // wherever it is (toast-gone.png must equal the page without it).
                QTimer::singleShot(500, this, [this, dir, page] {   // past the close fade
                    win_->grabWindow().save(dir + QStringLiteral("/toast-before.png"));
                    qobject_cast<ButtonsModel*>(b_->buttons())->addCaptured(1);   // "Primary button can't be used"
                    QTimer::singleShot(450, this, [this, dir, page] {
                        win_->grabWindow().save(dir + QStringLiteral("/toast.png"));
                        QTimer::singleShot(5400, this, [this, dir, page] {
                            win_->grabWindow().save(dir + QStringLiteral("/toast-gone.png"));
                            shot(dir, page + 1);
                        });
                    });
                });
            });
            return;
        }
        if (page == n + 1 && qEnvironmentVariableIsSet("SMOOLY_BENCH")) { bench(dir); return; }
        if (page > n) {
            qInfo("frames swapped while idle for 2 s: measuring...");
            auto* n = new int(0);
            auto c = connect(win_, &QQuickWindow::frameSwapped, this, [n] { ++*n; });
            QTimer::singleShot(2000, this, [this, n, c] {
                disconnect(c);
                qInfo("idle frames in 2 s: %d", *n);
                delete n;
                QCoreApplication::quit();
            });
            return;
        }
        auto* t = new QElapsedTimer; t->start();
        auto conn = std::make_shared<QMetaObject::Connection>();
        auto done = std::make_shared<bool>(false);
        // frameSwapped comes from the render thread: queued here, so two frames can be in
        // flight before the disconnect lands. Count only the first.
        *conn = connect(win_, &QQuickWindow::frameSwapped, this, [this, dir, page, t, conn, done] {
            if (*done) return;
            *done = true;
            disconnect(*conn);
            qInfo("page %d: first frame after %lld ms", page, (long long)t->elapsed());
            delete t;
            QTimer::singleShot(250, this, [this, dir, page] {   // let the window settle on its new height
                QImage img = win_->grabWindow();
                img.save(dir + QStringLiteral("/page-%1.png").arg(page));
                shot(dir, page + 1);
            });
        });
        win_->setProperty("page", page);
        win_->update();
    }

    // Worst realistic Buttons page: 20 buttons (the most smooly holds), each with Click and
    // Drag = Gesture (8 rows each). Times each edit from the model call to the next frame.
    void bench(const QString& dir) {
        auto* bm = qobject_cast<ButtonsModel*>(b_->buttons());
        win_->setProperty("page", 1);
        QVector<std::function<void()>> steps;
        for (int i = 0; i < 18; i++) steps << [bm, i] { bm->addCaptured(3 | (((i % 15) + 1) << 4) | ((i / 15) ? (4 << 8) : 0)); };
        for (int m = 0; m < 20; m++) steps << [bm, m] { bm->setValue(m, 101, 7); };          // structural: rows appear
        for (int m = 0; m < 20; m++) steps << [bm, m] { bm->setValue(m, 0, 2 + m % 5); };     // one row's value
        for (int m = 0; m < 20; m++) steps << [] {};                                            // nothing: the bare frame cost
        auto times = std::make_shared<QVector<qint64>>();
        auto sync = std::make_shared<QVector<qint64>>();
        auto idx = std::make_shared<int>(0);
        auto run = std::make_shared<std::function<void()>>();
        *run = [this, steps, times, sync, idx, run, dir] {
            if (*idx >= steps.size()) {
                auto rep = [&](const char* what, int a, int b) {
                    qint64 mx = 0, sum = 0, smx = 0, ssum = 0;
                    for (int i = a; i < b; i++) { mx = std::max(mx, (*times)[i]); sum += (*times)[i]; smx = std::max(smx, (*sync)[i]); ssum += (*sync)[i]; }
                    qInfo("%s: GUI work avg %.2f / max %.2f ms; to next frame avg %.2f / max %.2f ms (%d edits)", what,
                          double(ssum) / (b - a) / 1000.0, smx / 1000.0, double(sum) / (b - a) / 1000.0, mx / 1000.0, b - a);
                };
                rep("add a button (rebuild)", 0, 18);
                rep("set Click and Drag = Gesture (rebuild)", 18, 38);
                rep("change one action (one row)", 38, 58);
                rep("no change (baseline frame)", 58, 78);
                qInfo("rows in the table: %d", qobject_cast<ButtonsModel*>(b_->buttons())->rowCount());
                QTimer::singleShot(300, this, [this, dir] { win_->grabWindow().save(dir + "/bench-buttons.png"); QCoreApplication::quit(); });
                return;
            }
            auto t = std::make_shared<QElapsedTimer>(); t->start();
            auto done = std::make_shared<bool>(false);
            auto conn = std::make_shared<QMetaObject::Connection>();
            auto next = [this, t, done, conn, times, idx, run](bool framed) {
                if (*done) return; *done = true; disconnect(*conn);
                times->append(framed ? t->nsecsElapsed() / 1000 : 0);
                ++*idx;
                QTimer::singleShot(20, this, [run] { (*run)(); });
            };
            *conn = connect(win_, &QQuickWindow::frameSwapped, this, [next] { next(true); });
            // The software renderer draws nothing when nothing changed: no frame to wait for.
            QTimer::singleShot(250, this, [next] { next(false); });
            steps[*idx]();
            sync->append(t->nsecsElapsed() / 1000);              // GUI-thread work of the edit itself
            win_->update();
        };
        QTimer::singleShot(300, this, [run] { (*run)(); });
    }

    Backend* b_;
    QQmlApplicationEngine* qml_ = nullptr;
    QQuickWindow* win_ = nullptr;
    QSystemTrayIcon* tray_ = nullptr;
    QIcon trayIcon_;
    bool troubleShown_ = false;
    QMenu* menu_ = nullptr;
    QAction* buttonsOn_ = nullptr;
    QAction* scrollOn_ = nullptr;
    QMenu* profMenu_ = nullptr;
    QAction* enabled_ = nullptr;
    QAction* ignore_ = nullptr;
    QTimer unload_;
    bool restartPending_ = false;

public:
    // SMOOLY_MEM_TEST=1 (Linux): memory with the window open, after closing it, and after
    // it is unloaded (the tray-only state smooly spends its life in), printed, then quit.
    void runMemTest() {
        // resident = what the OS has in RAM for us; own = memory only this process holds
        // (Linux private dirty, Windows private bytes, macOS phys_footprint: Activity Monitor).
        auto mem = [](const char* label) {
            double resident = 0, own = 0;
#if defined(Q_OS_LINUX)
            QFile f(QStringLiteral("/proc/self/smaps_rollup"));
            if (f.open(QIODevice::ReadOnly))
                for (const QByteArray& l : f.readAll().split('\n')) {
                    const auto parts = l.simplified().split(' ');
                    if (parts.size() < 2) continue;
                    if (parts[0] == "Rss:") resident = parts[1].toDouble() / 1024;
                    if (parts[0] == "Private_Dirty:") own = parts[1].toDouble() / 1024;
                }
#elif defined(Q_OS_WIN)
            PROCESS_MEMORY_COUNTERS_EX pmc{};
            if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof pmc)) {
                resident = pmc.WorkingSetSize / 1048576.0; own = pmc.PrivateUsage / 1048576.0;
            }
#elif defined(Q_OS_MACOS)
            task_vm_info_data_t vi{}; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
            if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vi, &n) == KERN_SUCCESS) {
                resident = vi.resident_size / 1048576.0; own = vi.phys_footprint / 1048576.0;
            }
#endif
            std::printf("%-22s resident %6.1f MB  own %6.1f MB\n", label, resident, own);
            std::fflush(stdout);
        };
        showWindow();
        QTimer::singleShot(3000, this, [this, mem] {
            mem("window open");
            if (win_) win_->hide();
            QTimer::singleShot(1000, this, [this, mem] {
                mem("window hidden");
                unloadWindow();
                QTimer::singleShot(2000, this, [mem] { mem("window unloaded"); qApp->quit(); });
            });
        });
    }

private:
    void unloadWindow() {
        if (!qml_ || (win_ && win_->isVisible())) return;
        win_ = nullptr;
        delete qml_; qml_ = nullptr;
        // The allocator keeps freed memory for reuse; hand the window's back to the system.
#if defined(Q_OS_LINUX) && defined(__GLIBC__)
        malloc_trim(0);
#elif defined(Q_OS_MACOS)
        malloc_zone_pressure_relief(nullptr, 0);
#elif defined(Q_OS_WIN)
        HeapCompact(GetProcessHeap(), 0);
#endif
    }

    void buildTray() {
        if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
#ifdef Q_OS_MACOS
        QIcon icon(QStringLiteral(":/qt/qml/Smooly/icons/tray.svg"));
        icon.setIsMask(true);                     // a template image: follows the menu bar's colour
#else
        QIcon icon(QStringLiteral(":/qt/qml/Smooly/icons/smooly.svg"));   // readable on light and dark panels
#endif
        trayIcon_ = icon;
        tray_ = new QSystemTrayIcon(icon, this);
        buildMenu();
        connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
#ifndef Q_OS_MACOS
            if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) showWindow();
#else
            (void)r;
#endif
        });
        connect(tray_, &QSystemTrayIcon::messageClicked, this, [this] { b_->suggestionClicked(lastTrayMsg_); });
        tray_->show();
    }

    // The tray menu, in the current language: built again when the language changes.
    void buildMenu() {
        QMenu* old = menu_;
        menu_ = new QMenu();
        menu_->addAction(T("Open smooly…"), this, [this] { showWindow(); });
        menu_->addSeparator();
        enabled_ = menu_->addAction(T("Enabled"));
        enabled_->setCheckable(true);
        connect(enabled_, &QAction::triggered, this, [this](bool on) { b_->settings()->set(QStringLiteral("enabled"), on ? 1 : 0); });
        // Switch each half off on its own, as in the window (Buttons page / Scrolling page).
        buttonsOn_ = menu_->addAction(T("Buttons"));
        buttonsOn_->setCheckable(true);
        connect(buttonsOn_, &QAction::triggered, this, [this](bool on) { b_->settings()->set(QStringLiteral("buttonsOn"), on ? 1 : 0); });
        scrollOn_ = menu_->addAction(T("Smooth scrolling"));
        scrollOn_->setCheckable(true);
        connect(scrollOn_, &QAction::triggered, this, [this](bool on) { b_->settings()->set(QStringLiteral("scrollOn"), on ? 1 : 0); });
        connect(menu_, &QMenu::aboutToShow, this, [this] { syncTray(); });   // changed in the window meanwhile
        menu_->addSeparator();
        ignore_ = menu_->addAction(QString());
        connect(ignore_, &QAction::triggered, this, [this] { qobject_cast<AppsModel*>(b_->apps())->add(b_->frontApp()); });
        profMenu_ = menu_->addMenu(T("Profile"));
        menu_->addSeparator();
        if (b_->caps().value(QStringLiteral("autoUpdate")).toBool())
            menu_->addAction(T("Check for Updates…"), this, [this] { b_->checkForUpdates(); });
        menu_->addAction(T("Quit smooly"), qApp, &QCoreApplication::quit);
        tray_->setContextMenu(menu_);
        if (old) old->deleteLater();
        rebuildProfileMenu();
        syncTray();
    }

    // Config::lang changed: install the translation, then show the tray menu and the
    // window in it. The window is loaded again where it was (most of its text is bound once).
    void applyLanguage() {
        int lang; { std::lock_guard<std::mutex> lk(g_mutex); lang = g_cfg.lang; }
        smooly::i18n::apply(lang);
        if (tray_) buildMenu();
        if (!qml_) return;
        const bool shown = win_ && win_->isVisible();
        const QPoint at = win_ ? win_->position() : QPoint();
        const QSize size = win_ ? win_->size() : QSize();          // a resized window keeps its size
        const QVariant page = win_ ? win_->property("page") : QVariant();   // the tab the language was changed on
        if (win_) win_->hide();
        win_ = nullptr;
        unload_.stop();
        qml_->deleteLater(); qml_ = nullptr;
        if (!shown) return;
        showWindow();
        if (win_) {
            if (size.isValid()) win_->resize(size);
            win_->setPosition(at);
            if (page.isValid()) win_->setProperty("page", page);
        }
    }

    // The tray icon with an amber "!" badge: smooly runs but can't do its job.
    QIcon warningIcon() const {
        QIcon out;
        for (int px : { 16, 22, 24, 32, 48, 64 }) {
            QPixmap pm(px, px);
            pm.fill(Qt::transparent);
            QPainter g(&pm);
            g.setRenderHint(QPainter::Antialiasing);
            trayIcon_.paint(&g, QRect(0, 0, px, px));
            const qreal d = px * 0.56;
            QRectF dot(px - d, px - d, d, d);
            g.setPen(QPen(QColor(0, 0, 0, 90), px / 32.0 + 0.5));
            g.setBrush(QColor(0xf5, 0xa6, 0x23));
            g.drawEllipse(dot.adjusted(0.5, 0.5, -0.5, -0.5));
            QFont f = g.font(); f.setBold(true); f.setPixelSize(int(d * 0.8));
            g.setFont(f);
            g.setPen(QColor(0x1a, 0x12, 0x00));
            g.drawText(dot, Qt::AlignCenter, QStringLiteral("!"));
            g.end();
            out.addPixmap(pm);
        }
        return out;   // not a template image on macOS: the badge keeps its colour
    }

    void syncTray() {
        if (!tray_) return;
        bool on = b_->settings()->value("enabled").toBool();
        enabled_->setChecked(on);
        buttonsOn_->setChecked(b_->settings()->value("buttonsOn").toBool());
        scrollOn_->setChecked(b_->settings()->value("scrollOn").toBool());
        buttonsOn_->setEnabled(on); scrollOn_->setEnabled(on);   // both follow the master switch
        QString fa = b_->frontApp();
        ignore_->setVisible(!fa.isEmpty());
        // Runs on every focus change: on Linux each set is a D-Bus signal to the panel.
        const QString ignoreText = T("Ignore %1").arg(b_->frontAppName());
        if (ignore_->text() != ignoreText) ignore_->setText(ignoreText);
        QString tip = QStringLiteral("smooly");
        const bool trouble = !b_->trouble().isEmpty();
        if (trouble != troubleShown_) {
            troubleShown_ = trouble;
            tray_->setIcon(trouble ? warningIcon() : trayIcon_);
        }
        if (trouble) tip = T("smooly: can't reach your mouse. Open smooly to fix it.");
        else if (!on) tip = T("smooly (paused)");
        else if (b_->activeProfile() > 0) tip = T("smooly: %1 profile").arg(b_->profiles().value(b_->activeProfile()));
        if (tray_->toolTip() != tip) tray_->setToolTip(tip);
    }

    void rebuildProfileMenu() {
        if (!profMenu_) return;
        profMenu_->clear();
        QStringList ps = b_->profiles();
        profMenu_->menuAction()->setVisible(ps.size() > 1);
        // clear() deletes the actions, not their group: this runs on every profile swap
        // (each focus change between apps with their own profile), so reuse one group.
        delete profGroup_;
        auto* g = profGroup_ = new QActionGroup(profMenu_);
        int pin = b_->pinnedProfile();
        QAction* follow = profMenu_->addAction(T("Follow the Apps list"));
        follow->setCheckable(true); follow->setChecked(pin < 0); g->addAction(follow);
        connect(follow, &QAction::triggered, this, [this] { b_->pinProfile(-1); });
        profMenu_->addSeparator();
        for (int k = 0; k < ps.size(); k++) {
            QAction* a = profMenu_->addAction(ps[k]);
            a->setCheckable(true); a->setChecked(pin == k); g->addAction(a);
            connect(a, &QAction::triggered, this, [this, k] { b_->pinProfile(k); });
        }
        syncTray();
    }
};

int main(int argc, char* argv[]) {
    QApplication::setApplicationName(QStringLiteral("smooly"));
    QApplication::setOrganizationName(QStringLiteral("smooly"));
    QApplication::setApplicationVersion(QStringLiteral(SMOOLY_VERSION));
    // Tests of the upgrade takeover run two copies that claim different versions; only in a
    // throwaway SMOOLY_HOME, never against real settings.
    if (qEnvironmentVariableIsSet("SMOOLY_HOME") && qEnvironmentVariableIsSet("SMOOLY_TEST_VERSION"))
        QApplication::setApplicationVersion(qEnvironmentVariable("SMOOLY_TEST_VERSION"));
    QApplication::setQuitOnLastWindowClosed(false);
#ifdef Q_OS_LINUX
    // On a Wayland session, draw natively and keep XWayland only as the fallback. Qt picks
    // its platform from XDG_SESSION_TYPE, which a systemd user service or a compositor
    // started from a TTY often lacks, and then it goes to XWayland alone; if XWayland's
    // socket is gone the app aborts. A list makes Qt try the next platform when one fails.
    // QT_QPA_PLATFORM set by the user always wins.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") && !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "wayland;xcb");
    // The Wayland app_id: docks, taskbars and the window switcher find the icon through it.
    QGuiApplication::setDesktopFileName(QStringLiteral("com.smooly.Smooly"));
#endif
    QApplication app(argc, argv);
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/qt/qml/Smooly/icons/smooly.svg")));
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // A forced theme (SMOOLY_THEME) also sets the window's appearance, so the title bar
    // and traffic lights match the app instead of the system.
    const QByteArray theme = qgetenv("SMOOLY_THEME");
    if (theme == "dark" || theme == "light")
        QGuiApplication::styleHints()->setColorScheme(theme == "dark" ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
#endif

    QCommandLineParser p;
    p.addHelpOption(); p.addVersionOption();
    QCommandLineOption bg(QStringLiteral("background"), QStringLiteral("Start in the tray without opening the settings window."));
    QCommandLineOption startup(QStringLiteral("startup"), QStringLiteral("Same as --background (used by the login item)."));
    QCommandLineOption toggle(QStringLiteral("toggle"), QStringLiteral("Pause or resume the running smooly."));
    QCommandLineOption quitOpt(QStringLiteral("quit"), QStringLiteral("Quit the running smooly (and wait until it has)."));
    p.addOptions({ bg, startup, toggle, quitOpt });
    p.process(app);
    bool background = p.isSet(bg) || p.isSet(startup);
    QString cmd = p.isSet(toggle) ? QStringLiteral("toggle") : background ? QStringLiteral("background") : QStringLiteral("show");

    {
        Running run = findRunning();
        if (p.isSet(quitOpt)) {
            if (!run.sock) return 0;                     // nothing running: done
            if (stopRunning(run)) return 0;
            std::fprintf(stderr, "smooly: the running copy (pid %lld) didn't quit\n", (long long)run.pid);
            return 1;
        }
        if (run.sock) {
            const bool other = run.version.isEmpty() ? runsDeletedBinary(run.pid)
                                                     : run.version != QCoreApplication::applicationVersion();
            if (!other || cmd == QLatin1String("toggle")) { sendTo(run, cmd); return 0; }
            std::fprintf(stderr, "smooly: replacing the running %s (pid %lld) with %s\n",
                         run.version.isEmpty() ? "older copy" : qPrintable(run.version), (long long)run.pid, qPrintable(QCoreApplication::applicationVersion()));
            if (!stopRunning(run)) {                      // couldn't: at least show it, as before
                if (run.sock->state() == QLocalSocket::ConnectedState) sendTo(run, cmd);
                return 0;
            }
        }
    }

    QQuickStyle::setStyle(QStringLiteral("Basic"));      // every control is styled by smooly's own QML

#ifdef Q_OS_LINUX
    smooly::migrateLegacyLinuxConfig();
#endif
    LoadConfig();

    Backend backend;
    backend.startEngine();
    App ui(&backend, background);

    QLocalServer::removeServer(instanceName());
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);   // other users can't connect, or hold the name
    if (!server.listen(instanceName()))
        std::fprintf(stderr, "smooly: can't listen on %s (%s); a second start won't find this copy\n",
                     qPrintable(instanceName()), qPrintable(server.errorString()));
    QObject::connect(&server, &QLocalServer::newConnection, [&] {
        while (QLocalSocket* s = server.nextPendingConnection()) {
            s->write(kHello + QCoreApplication::applicationVersion().toUtf8() + '\n');   // lets a second copy compare versions
            s->flush();
            QObject::connect(s, &QLocalSocket::readyRead, s, [s, &ui] {
                while (s->canReadLine()) ui.command(QString::fromUtf8(s->readLine()).trimmed());
            });
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
        }
    });

    // SMOOLY_SHOT_DIR=<dir>: open every page in turn, save a screenshot of each and print how
    // long the page took to its first frame, then quit. Used for UI review and CI; runs with
    // SMOOLY_HOME pointing at a throwaway config.
    if (qEnvironmentVariableIsSet("SMOOLY_MEM_TEST")) QTimer::singleShot(300, &app, [&ui] { ui.runMemTest(); });
    const QString shotDir = qEnvironmentVariable("SMOOLY_SHOT_DIR");
    if (!shotDir.isEmpty()) {
        QDir().mkpath(shotDir);
        QTimer::singleShot(300, &app, [&ui, shotDir] { ui.runShots(shotDir); });
    }

#ifdef Q_OS_LINUX
    UpdateWatch updates([&ui] { ui.updateReady(); });
#endif

    int rc = app.exec();
    backend.stopEngine();
#ifdef Q_OS_LINUX
    if (rc == kRestartCode) {
        // Grabs released and the instance socket gone, so the new copy starts clean; exec
        // keeps this PID, so a systemd service sees the same process carry on.
        server.close();
        QLocalServer::removeServer(instanceName());
        const QByteArray prog = QFile::encodeName(relaunchProgram());
        std::fprintf(stderr, "smooly: updated on disk, restarting %s\n", prog.constData());
        std::fflush(stderr);
        char* argv[] = { const_cast<char*>(prog.constData()), const_cast<char*>("--background"), nullptr };
        ::execv(argv[0], argv);
        std::fprintf(stderr, "smooly: restart failed (%s); start smooly again to use the new version\n", std::strerror(errno));
        return 1;
    }
#endif
    return rc == kRestartCode ? 0 : rc;
}
