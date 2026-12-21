#include "cursorcache.h"
#include "cursorbuild.h"
#include "i18n.h"
#include "store.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QTimer>
#include <QtEndian>

namespace smooly::cursorcache {

namespace {

const QByteArray kMagic("SMOOLYPACK1\n");
const qint64 kMaxPack = 64ll << 20;              // no pack is near this; a bad server can't fill the disk

QString stampPath(const QString& dir) { return dir + QStringLiteral("/.smooly-pack"); }

bool safeRel(const QString& rel) {
    if (rel.isEmpty() || rel.startsWith(u'/') || rel.contains(u'\\') || rel.contains(u':')) return false;
    for (const QString& part : rel.split(u'/'))
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String("..")) return false;
    const QString low = rel.toLower();
    return low.endsWith(QLatin1String(".cur")) || low.endsWith(QLatin1String(".ani")) || low.endsWith(QLatin1String(".inf"));
}

const Pack* findPack(const QList<Pack>& packs, const QString& name) {
    for (auto& p : packs) if (p.name == name) return &p;
    return nullptr;
}

}  // namespace

QString bundledDir() {
    const QString o = qEnvironmentVariable("SMOOLY_CURSORS_DIR");
    if (!o.isEmpty()) return o;
#ifdef SMOOLY_DOWNLOAD_PACKS
    const QString local = QCoreApplication::applicationDirPath() + QStringLiteral("/../share/smooly/cursors");
    if (QFileInfo::exists(local + QStringLiteral("/packs.ini"))) return local;
    return QStringLiteral(SMOOLY_DATADIR "/smooly/cursors");
#else
    return QCoreApplication::applicationDirPath() + QStringLiteral("/cursors");
#endif
}
QString cacheDir() { return QDir::fromNativeSeparators(QString::fromStdWString(cursorCacheDir())); }

QList<Pack> readPacks(const QString& iniPath) {
    QList<Pack> out;
    QFile f(iniPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return out;
    QString base;
    Pack* cur = nullptr;
    bool inHead = false;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(u';') || line.startsWith(u'#')) continue;
        if (line.startsWith(u'[') && line.endsWith(u']')) {
            const QString sec = line.mid(1, line.size() - 2).trimmed();
            inHead = sec == QLatin1String("packs");
            if (inHead) { cur = nullptr; continue; }
            out.append(Pack{ sec });
            cur = &out.last();
            continue;
        }
        const int eq = line.indexOf(u'=');
        if (eq < 0) continue;
        const QString k = line.left(eq).trimmed(), v = line.mid(eq + 1).trimmed();
        if (inHead) { if (k == QLatin1String("base")) base = v; continue; }
        if (!cur) continue;
        if (k == QLatin1String("file")) cur->file = v;
        else if (k == QLatin1String("size")) cur->size = v.toLongLong();
        else if (k == QLatin1String("sha256")) cur->sha256 = v.toLower();
    }
    QList<Pack> ok;
    for (Pack& p : out) {
        if (p.file.isEmpty() || p.file.contains(u'/') || p.file.contains(u'\\') || p.size <= 0 || p.size > kMaxPack
            || p.sha256.size() != 64 || p.name.contains(u'/') || p.name.contains(u'\\') || p.name.startsWith(u'.'))
            continue;
        p.url = QUrl(base + p.file);
        if (p.url.isValid()) ok << p;
    }
    return ok;
}

QStringList vectorThemes(const QString& bundled) {
    QStringList out;
    for (const QString& n : QDir(bundled).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
        if (QFileInfo::exists(bundled + u'/' + n + QStringLiteral("/svg/index.ini"))) out << n;
    return out;
}

QStringList available() {
    const QString b = bundledDir();
    QStringList out = vectorThemes(b);
    for (auto& p : readPacks(b + QStringLiteral("/packs.ini"))) if (!out.contains(p.name)) out << p.name;
    return out;
}

Need need(const QString& theme) {
    const QString b = bundledDir(), dest = cacheDir() + u'/' + theme;
    if (theme.isEmpty() || theme.contains(u'/') || theme.contains(u'\\') || theme.startsWith(u'.')) return Need::Unknown;
#ifndef SMOOLY_DOWNLOAD_PACKS
    if (QFileInfo::exists(b + u'/' + theme + QStringLiteral("/svg/index.ini")))
        return cursorbuild::isBuilt(b + u'/' + theme, dest) ? Need::Ready : Need::Draw;
#endif
    const QList<Pack> packs = readPacks(b + QStringLiteral("/packs.ini"));
    if (const Pack* p = findPack(packs, theme)) {
        QFile s(stampPath(dest));
        return s.open(QIODevice::ReadOnly) && QString::fromLatin1(s.readAll()).trimmed() == p->sha256 ? Need::Ready : Need::Download;
    }
    return Need::Unknown;   // bundled files or the user's own pack: nothing to prepare
}

bool unpack(const QByteArray& data, const Pack& p, const QString& outDir, QString* error) {
    auto fail = [error, &p](const QString& why) {
        if (error) *error = T("The %1 cursors didn't download correctly (%2). Try again.").arg(p.name, why);
        return false;
    };
    if (data.size() != p.size) return fail(QStringLiteral("wrong size"));
    if (QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex()) != p.sha256)
        return fail(QStringLiteral("checksum mismatch"));
    if (!data.startsWith(kMagic)) return fail(QStringLiteral("not a cursor pack"));
    const QString tmp = outDir + QStringLiteral(".building");
    QDir(tmp).removeRecursively();
    if (!QDir().mkpath(tmp)) return fail(QStringLiteral("can't write to %1").arg(QDir::toNativeSeparators(tmp)));
    qint64 pos = kMagic.size();
    int files = 0;
    for (;;) {
        if (pos + 2 > data.size()) { QDir(tmp).removeRecursively(); return fail(QStringLiteral("truncated")); }
        const int n = qFromLittleEndian<quint16>(data.constData() + pos); pos += 2;
        if (n == 0) break;
        if (pos + n + 4 > data.size()) { QDir(tmp).removeRecursively(); return fail(QStringLiteral("truncated")); }
        const QString rel = QString::fromUtf8(data.constData() + pos, n); pos += n;
        const qint64 sz = qFromLittleEndian<quint32>(data.constData() + pos); pos += 4;
        if (!safeRel(rel) || pos + sz > data.size()) { QDir(tmp).removeRecursively(); return fail(QStringLiteral("bad entry")); }
        const QString path = tmp + u'/' + rel;
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(data.constData() + pos, sz) != sz || !f.commit()) {
            QDir(tmp).removeRecursively();
            return fail(QStringLiteral("can't write to %1").arg(QDir::toNativeSeparators(tmp)));
        }
        pos += sz; files++;
    }
    if (pos != data.size() || files == 0) { QDir(tmp).removeRecursively(); return fail(QStringLiteral("bad pack")); }
    QSaveFile s(stampPath(tmp));
    if (!s.open(QIODevice::WriteOnly) || s.write(p.sha256.toLatin1()) < 0 || !s.commit()) { QDir(tmp).removeRecursively(); return fail(QStringLiteral("can't write")); }
    QDir(outDir).removeRecursively();
    if (!QDir().rename(tmp, outDir)) { QDir(tmp).removeRecursively(); return fail(QStringLiteral("can't write to %1").arg(QDir::toNativeSeparators(outDir))); }
    return true;
}

bool prepare(const QString& theme, QString* error, const std::function<void(qint64, qint64)>& progress,
             const std::function<bool()>& stale) {
    // One at a time: a pick and the start-up check may prepare the same theme, and both
    // would write its .building folder. A cancelled one notices within a file and yields.
    static QMutex busy;
    QMutexLocker lock(&busy);
    if (stale && stale()) { if (error) error->clear(); return false; }
    const QString b = bundledDir(), dest = cacheDir() + u'/' + theme;
    switch (need(theme)) {
    case Need::Ready:
    case Need::Unknown:
        return true;
    case Need::Draw:
        return cursorbuild::build(b + u'/' + theme, dest, error, stale);
    case Need::Download:
        break;
    }
    const QList<Pack> packs = readPacks(b + QStringLiteral("/packs.ini"));
    const Pack* p = findPack(packs, theme);
    if (!p) return true;

    // A private manager and event loop: this runs on a worker thread.
    QNetworkAccessManager net;
    net.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);   // GitHub hands assets out by redirect
    QNetworkRequest req(p->url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("smooly"));
    req.setTransferTimeout(30000);                                          // no data for 30 s: give up
    QNetworkReply* rep = net.get(req);
    QByteArray data;
    bool tooBig = false, cancelled = false;
    QEventLoop loop;
    QObject::connect(rep, &QNetworkReply::readyRead, &loop, [&] {
        data += rep->readAll();
        if (data.size() > p->size) { tooBig = true; rep->abort(); }
    });
    QObject::connect(rep, &QNetworkReply::downloadProgress, &loop, [&](qint64 got, qint64) {
        if (progress && got < p->size) progress(got, p->size);
    });
    QTimer poll;                                                             // a newer request cancels this one
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] { if (stale && stale()) { cancelled = true; rep->abort(); } });
    poll.start(100);
    QObject::connect(rep, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    if (!rep->isFinished()) loop.exec();
    if (rep->isOpen()) data += rep->readAll();
    const auto err = rep->error();
    const QString errText = rep->errorString();
    rep->deleteLater();
    if (cancelled) { if (error) error->clear(); return false; }
    if (tooBig) { if (error) *error = T("The %1 cursors didn't download correctly (%2). Try again.").arg(theme, QStringLiteral("too large")); return false; }
    if (err != QNetworkReply::NoError) {
        if (error) *error = T("Couldn't download the %1 cursors. Check the internet connection and pick it again. (%2)").arg(theme, errText);
        return false;
    }
    if (!unpack(data, *p, dest, error)) return false;
    // Local and cached replies can finish before downloadProgress is connected.
    if (progress) progress(p->size, p->size);
    return true;
}

}  // namespace smooly::cursorcache
