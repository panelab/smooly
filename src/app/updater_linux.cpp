// Linux in-app updates for the AppImage: the same signed appcast format Sparkle reads on
// macOS. Installed packages (AUR, Nix, distribution packages) are updated by their package
// manager, so this only runs when smooly was started from an AppImage it can replace.
#include "updater.h"
#include "sigcheck.h"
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
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QVersionNumber>
#include <QXmlStreamReader>
#include <thread>

namespace smooly::updater {
namespace {

const char* kFeed = "https://github.com/panelab/smooly/releases/latest/download/appcast-linux.xml";
const qint64 kDayMs = 24LL * 3600 * 1000;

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
bool s_auto = false, s_busy = false;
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

void say(QMessageBox::Icon icon, const QString& title, const QString& text) {
    auto* b = new QMessageBox(icon, title, text, QMessageBox::Ok);
    b->setAttribute(Qt::WA_DeleteOnClose);
    b->show(); b->raise(); b->activateWindow();
}

// Download next to the AppImage (so the swap is a rename on one filesystem), check length
// and signature off the GUI thread, swap, relaunch.
void install(const Item& it) {
    const QString target = appImage();
    const QString part = target + QStringLiteral(".update");
    auto* file = new QSaveFile(part);
    if (!file->open(QIODevice::WriteOnly)) {
        delete file;
        say(QMessageBox::Warning, QStringLiteral("smooly"),
            QStringLiteral("smooly can't write next to %1.\nDownload the new version from the releases page instead.").arg(target));
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/panelab/smooly/releases/latest")));
        return;
    }
    auto* prog = new QProgressDialog(QStringLiteral("Downloading smooly %1…").arg(it.version), QStringLiteral("Cancel"), 0, 100);
    prog->setWindowTitle(QStringLiteral("Updating smooly"));
    prog->setAttribute(Qt::WA_DeleteOnClose);
    prog->setMinimumDuration(0);
    prog->setValue(0);
    QNetworkReply* rep = net()->get(QNetworkRequest(QUrl(it.url)));
    QObject::connect(rep, &QNetworkReply::readyRead, rep, [rep, file] { file->write(rep->readAll()); });
    QObject::connect(rep, &QNetworkReply::downloadProgress, prog, [prog](qint64 got, qint64 total) {
        if (total > 0) prog->setValue(int(got * 100 / total));
    });
    QObject::connect(prog, &QProgressDialog::canceled, rep, &QNetworkReply::abort);
    QObject::connect(rep, &QNetworkReply::finished, qApp, [rep, file, prog = QPointer<QProgressDialog>(prog), it, target, part] {
        rep->deleteLater();
        if (rep->error() != QNetworkReply::NoError) {
            file->cancelWriting(); delete file;
            if (prog) prog->close();
            if (rep->error() != QNetworkReply::OperationCanceledError)
                say(QMessageBox::Warning, QStringLiteral("smooly"), QStringLiteral("The download failed: %1").arg(rep->errorString()));
            return;
        }
        file->write(rep->readAll());
        if (!file->commit()) { delete file; if (prog) prog->close(); say(QMessageBox::Warning, QStringLiteral("smooly"), QStringLiteral("Couldn't save the download.")); return; }
        delete file;
        if (prog) { prog->setLabelText(QStringLiteral("Checking the signature…")); prog->setCancelButton(nullptr); prog->setRange(0, 0); }
        std::thread([it, target, part, prog] {
            QFile f(part);
            bool ok = f.open(QIODevice::ReadOnly);
            QByteArray data = ok ? f.readAll() : QByteArray();
            f.close();
            ok = ok && (it.length <= 0 || data.size() == it.length)
                    && ed25519Verify(data, it.sig.toLatin1(), QByteArrayLiteral(SMOOLY_UPDATE_KEY));
            QMetaObject::invokeMethod(qApp, [ok, it, target, part, prog] {
                if (prog) prog->close();
                if (!ok) {
                    QFile::remove(part);
                    say(QMessageBox::Critical, QStringLiteral("smooly"),
                        QStringLiteral("The download of smooly %1 isn't signed by smooly's key, so it wasn't installed.").arg(it.version));
                    return;
                }
                QFile::setPermissions(part, QFileInfo(target).permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
                if (std::rename(QFile::encodeName(part).constData(), QFile::encodeName(target).constData()) != 0) {
                    QFile::remove(part);
                    say(QMessageBox::Warning, QStringLiteral("smooly"), QStringLiteral("Couldn't replace %1.").arg(target));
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
    auto* b = new QMessageBox(QMessageBox::Information, QStringLiteral("Software Update"),
                              QStringLiteral("<b>smooly %1 is available</b>").arg(it.version.toHtmlEscaped()));
    b->setInformativeText(QStringLiteral("You have %1. smooly installs the new version and opens it again.")
                              .arg(QCoreApplication::applicationVersion()));
    b->setAttribute(Qt::WA_DeleteOnClose);
    QPushButton* go = b->addButton(QStringLiteral("Install and Relaunch"), QMessageBox::AcceptRole);
    QPushButton* notes = it.notes.isEmpty() ? nullptr : b->addButton(QStringLiteral("Release Notes"), QMessageBox::HelpRole);
    QPushButton* skip = b->addButton(QStringLiteral("Skip This Version"), QMessageBox::RejectRole);
    b->addButton(QStringLiteral("Later"), QMessageBox::DestructiveRole);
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
            if (manual) say(QMessageBox::Warning, QStringLiteral("smooly"), QStringLiteral("Couldn't check for updates. Check your connection and try again."));
            return;
        }
        if (newer(it.version)) offer(it, manual);
        else if (manual) say(QMessageBox::Information, QStringLiteral("smooly"),
                             QStringLiteral("You're up to date: smooly %1 is the newest version.").arg(QCoreApplication::applicationVersion()));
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
    if (!appImage().isEmpty()) return QStringLiteral("smooly can't write to the folder its AppImage is in, so it can't update itself.");
    return QStringLiteral("Updates come through your package manager.");
}
void start(bool automatic) { s_auto = automatic && available(); schedule(); }
void setAutomatic(bool on) { s_auto = on && available(); schedule(); }
void checkNow() {
    if (!available()) { QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/panelab/smooly/releases/latest"))); return; }
    check(true);
}
} // namespace smooly::updater
