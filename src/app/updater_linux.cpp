// Linux in-app updates for the AppImage: the same signed appcast format Sparkle reads on
// macOS. Installed packages (AUR, Nix, distribution packages) are updated by their package
// manager, so this only runs when smooly was started from an AppImage it can replace.
#include "updater.h"
#include "sigcheck.h"
#include "i18n.h"
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QVersionNumber>
#include <QXmlStreamReader>
#include <memory>
#include <thread>

namespace smooly::updater {
namespace {

const char* kFeed = "https://github.com/panelab/smooly/releases/latest/download/appcast-linux.xml";
const qint64 kDayMs = 24LL * 3600 * 1000;
const qint64 kMaxDownload = 512LL << 20;   // far above any AppImage; a bad server can't fill the disk

struct Item { QString version, url, sig, notes; qint64 length = 0; };

QNetworkAccessManager* net() {
    static QNetworkAccessManager* n = [] {
        auto* m = new QNetworkAccessManager(qApp);
        m->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);   // GitHub hands assets out by redirect
        return m;
    }();
    return n;
}
QString appImage() { return qEnvironmentVariable("APPIMAGE"); }
QSettings& state() {   // last check and skipped version, next to config.ini
    static QSettings s(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/smooly/update.ini"),
                       QSettings::IniFormat);
    return s;
}
bool s_auto = false, s_busy = false, s_installing = false;
QPointer<QMessageBox> s_offer;               // one offer on screen at a time
QTimer* s_timer = nullptr;

// The newest item of a Sparkle appcast (smooly's have one).
bool parse(const QByteArray& xml, Item& it) {
    QXmlStreamReader r(xml);
    bool inItem = false;
    const QString sp = QStringLiteral("http://www.andymatuschak.org/xml-namespaces/sparkle");
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            if (r.name() == QLatin1String("item")) inItem = true;
            else if (inItem && r.namespaceUri() == sp && r.name() == QLatin1String("version")) it.version = r.readElementText().trimmed();
            else if (inItem && r.namespaceUri() == sp && r.name() == QLatin1String("fullReleaseNotesLink")) it.notes = r.readElementText().trimmed();
            else if (inItem && r.name() == QLatin1String("enclosure")) {
                const auto a = r.attributes();
                it.url = a.value(QLatin1String("url")).toString();
                it.length = a.value(QLatin1String("length")).toLongLong();
                it.sig = a.value(sp, QLatin1String("edSignature")).toString();
                if (it.version.isEmpty()) it.version = a.value(sp, QLatin1String("version")).toString();
            }
        } else if (r.isEndElement() && r.name() == QLatin1String("item")) break;
    }
    return !it.version.isEmpty() && !it.url.isEmpty() && !it.sig.isEmpty();
}

bool newer(const QString& v) {
    return QVersionNumber::fromString(v) > QVersionNumber::fromString(QCoreApplication::applicationVersion());
}

// The version the downloaded AppImage itself reports. The appcast's version isn't signed,
// so a feed could offer an older signed build as a new one; the signed build can't lie.
// Every AppImage the updater could be offered answers --version ("smooly 0.6.22").
QString versionOf(const QString& file) {
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("SMOOLY_TEST_VERSION"));   // the platform stays this copy's: the AppImage has no offscreen plugin
    p.setProcessEnvironment(env);
    p.setProcessChannelMode(QProcess::SeparateChannels);
    p.start(file, { QStringLiteral("--version") });
    if (!p.waitForFinished(30000)) { p.kill(); p.waitForFinished(1000); return {}; }
    for (const QString& line : QString::fromUtf8(p.readAllStandardOutput()).split(QLatin1Char('\n')))
        if (line.trimmed().startsWith(QLatin1String("smooly "))) return line.trimmed().section(QLatin1Char(' '), 1, 1);
    return {};
}

void say(QMessageBox::Icon icon, const QString& title, const QString& text) {
    auto* b = new QMessageBox(icon, title, text, QMessageBox::Ok);
    b->setAttribute(Qt::WA_DeleteOnClose);
    b->show(); b->raise(); b->activateWindow();
}

// Download next to the AppImage (so the swap is a rename on one filesystem), check length
// and signature off the GUI thread, swap, relaunch.
void install(const Item& it) {
    if (s_installing) return;                // an offer from another check is already installing
    if (it.length > kMaxDownload) {
        say(QMessageBox::Critical, QStringLiteral("smooly"), T("The download of smooly %1 is larger than smooly can be, so it wasn't installed.").arg(it.version));
        return;
    }
    const QString target = appImage();
    const QString part = target + QStringLiteral(".update");
    auto* file = new QSaveFile(part);
    if (!file->open(QIODevice::WriteOnly)) {
        delete file;
        say(QMessageBox::Warning, QStringLiteral("smooly"),
            T("smooly can't write next to %1.\nDownload the new version from the releases page instead.").arg(target));
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/panelab/smooly/releases/latest")));
        return;
    }
    s_installing = true;
    auto* prog = new QProgressDialog(T("Downloading smooly %1").arg(it.version), T("Cancel"), 0, 100);
    prog->setWindowTitle(T("Updating smooly"));
    prog->setAttribute(Qt::WA_DeleteOnClose);
    prog->setMinimumDuration(0);
    prog->setValue(0);
    QNetworkReply* rep = net()->get(QNetworkRequest(QUrl(it.url)));
    // At most the length the feed gave (or kMaxDownload): more is not the update.
    const qint64 limit = it.length > 0 ? it.length : kMaxDownload;
    auto tooBig = std::make_shared<bool>(false);
    QObject::connect(rep, &QNetworkReply::readyRead, rep, [rep, file, limit, tooBig] {
        if (*tooBig) return;
        const QByteArray chunk = rep->readAll();
        if (file->pos() + chunk.size() > limit) { *tooBig = true; rep->abort(); return; }
        file->write(chunk);
    });
    QObject::connect(rep, &QNetworkReply::downloadProgress, prog, [prog](qint64 got, qint64 total) {
        if (total > 0) prog->setValue(int(got * 100 / total));
    });
    QObject::connect(prog, &QProgressDialog::canceled, rep, &QNetworkReply::abort);
    QObject::connect(rep, &QNetworkReply::finished, qApp, [rep, file, prog = QPointer<QProgressDialog>(prog), it, target, part, limit, tooBig] {
        rep->deleteLater();
        if (rep->error() != QNetworkReply::NoError || *tooBig) {
            file->cancelWriting(); delete file;
            if (prog) prog->close();
            s_installing = false;
            if (*tooBig)
                say(QMessageBox::Critical, QStringLiteral("smooly"), T("The download of smooly %1 is larger than smooly can be, so it wasn't installed.").arg(it.version));
            else if (rep->error() != QNetworkReply::OperationCanceledError)
                say(QMessageBox::Warning, QStringLiteral("smooly"), T("The download failed: %1").arg(rep->errorString()));
            return;
        }
        const QByteArray rest = rep->readAll();
        if (file->pos() + rest.size() > limit) {
            file->cancelWriting(); delete file;
            if (prog) prog->close();
            s_installing = false;
            say(QMessageBox::Critical, QStringLiteral("smooly"), T("The download of smooly %1 is larger than smooly can be, so it wasn't installed.").arg(it.version));
            return;
        }
        file->write(rest);
        if (!file->commit()) { delete file; if (prog) prog->close(); s_installing = false; say(QMessageBox::Warning, QStringLiteral("smooly"), T("Couldn't save the download.")); return; }
        delete file;
        if (prog) { prog->setLabelText(T("Checking the signature")); prog->setCancelButton(nullptr); prog->setRange(0, 0); }
        std::thread([it, target, part, prog] {
            bool ok = (it.length <= 0 || QFileInfo(part).size() == it.length)
                   && ed25519VerifyFile(part, it.sig.toLatin1(), QByteArrayLiteral(SMOOLY_UPDATE_KEY));
            QString got;
            if (ok) {
                QFile::setPermissions(part, QFileInfo(target).permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
                got = versionOf(part);   // signed: as trusted as the copy running now
            }
            QMetaObject::invokeMethod(qApp, [ok, got, it, target, part, prog] {
                if (prog) prog->close();
                s_installing = false;
                if (!ok) {
                    QFile::remove(part);
                    say(QMessageBox::Critical, QStringLiteral("smooly"),
                        T("The download of smooly %1 isn't signed by smooly's key, so it wasn't installed.").arg(it.version));
                    return;
                }
                if (!newer(got)) {   // older, the same, or no version at all: never go back
                    QFile::remove(part);
                    say(QMessageBox::Critical, QStringLiteral("smooly"),
                        T("The download isn't newer than smooly %1, so it wasn't installed.").arg(QCoreApplication::applicationVersion()));
                    return;
                }
                if (std::rename(QFile::encodeName(part).constData(), QFile::encodeName(target).constData()) != 0) {
                    QFile::remove(part);
                    say(QMessageBox::Warning, QStringLiteral("smooly"), T("Couldn't replace %1.").arg(target));
                    return;
                }
                QProcess::startDetached(target, {});   // the new copy takes over (single instance)
                QCoreApplication::quit();
            }, Qt::QueuedConnection);
        }).detach();
    });
}

void offer(const Item& it, bool manual) {
    if (!manual && state().value(QStringLiteral("skip")).toString() == it.version) return;
    if (s_installing) return;
    if (s_offer) { s_offer->raise(); s_offer->activateWindow(); return; }   // a manual check while the automatic offer is open
    auto* b = new QMessageBox(QMessageBox::Information, T("Software Update"),
                              T("<b>smooly %1 is available</b>").arg(it.version.toHtmlEscaped()));
    s_offer = b;
    b->setInformativeText(T("You have %1. smooly installs the new version and opens it again.")
                              .arg(QCoreApplication::applicationVersion()));
    b->setAttribute(Qt::WA_DeleteOnClose);
    QPushButton* go = b->addButton(T("Install and Relaunch"), QMessageBox::AcceptRole);
    QPushButton* notes = it.notes.isEmpty() ? nullptr : b->addButton(T("Release Notes"), QMessageBox::HelpRole);
    QPushButton* skip = b->addButton(T("Skip This Version"), QMessageBox::RejectRole);
    b->addButton(T("Later"), QMessageBox::DestructiveRole);
    b->setDefaultButton(go);
    QObject::connect(b, &QMessageBox::buttonClicked, qApp, [it, go, notes, skip](QAbstractButton* c) {
        if (c == go) install(it);
        else if (notes && c == notes) QDesktopServices::openUrl(QUrl(it.notes));
        else if (c == skip) state().setValue(QStringLiteral("skip"), it.version);
    });
    b->show(); b->raise(); b->activateWindow();
}

void check(bool manual) {
    if (s_busy) return;
    s_busy = true;
    const QString feed = qEnvironmentVariable("SMOOLY_UPDATE_FEED", QString::fromLatin1(kFeed));   // tests point elsewhere; the key still decides
    QNetworkRequest req{QUrl(feed)};
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("smooly/") + QCoreApplication::applicationVersion());
    QNetworkReply* rep = net()->get(req);
    QObject::connect(rep, &QNetworkReply::finished, qApp, [rep, manual] {
        rep->deleteLater();
        s_busy = false;
        state().setValue(QStringLiteral("lastCheck"), QDateTime::currentMSecsSinceEpoch());
        Item it;
        if (rep->error() != QNetworkReply::NoError || !parse(rep->readAll(), it)) {
            if (manual) say(QMessageBox::Warning, QStringLiteral("smooly"), T("Couldn't check for updates. Check your connection and try again."));
            return;
        }
        if (newer(it.version)) offer(it, manual);
        else if (manual) say(QMessageBox::Information, QStringLiteral("smooly"),
                             T("You're up to date: smooly %1 is the newest version.").arg(QCoreApplication::applicationVersion()));
    });
}

void schedule() {
    if (!s_timer) {
        s_timer = new QTimer(qApp);
        s_timer->setSingleShot(true);
        QObject::connect(s_timer, &QTimer::timeout, qApp, [] { if (s_auto) { check(false); schedule(); } });
    }
    if (!s_auto) { s_timer->stop(); return; }
    const qint64 last = state().value(QStringLiteral("lastCheck"), 0).toLongLong();
    const qint64 due = std::max<qint64>(30 * 1000, last + kDayMs - QDateTime::currentMSecsSinceEpoch());   // at least 30 s after launch
    s_timer->start(int(std::min<qint64>(due, kDayMs)));
}
} // namespace

bool available() {
    const QString a = appImage();
    return !a.isEmpty() && QFileInfo(QFileInfo(a).absolutePath()).isWritable();
}
QString unavailableReason() {
    if (available()) return {};
    // English here; the About page translates it when shown (Backend::caps).
    if (!appImage().isEmpty()) return QStringLiteral(I18N_NOOP("smooly can't write to the folder its AppImage is in, so it can't update itself."));
    return QStringLiteral(I18N_NOOP("Updates come through your package manager."));
}
void start(bool automatic) { s_auto = automatic && available(); schedule(); }
void setAutomatic(bool on) { s_auto = on && available(); schedule(); }
void checkNow() {
    if (!available()) { QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/panelab/smooly/releases/latest"))); return; }
    check(true);
}
} // namespace smooly::updater
