// cursorcache_test: themes smooly prepares on the user's PC (src/app/cursorcache.cpp).
// Packs are served from file:// URLs, so the download path runs without a network.
#include "cursorcache.h"
#include "cursorbuild.h"
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QtEndian>
#include <algorithm>
#include <cstdio>

using namespace smooly::cursorcache;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

static void put16(QByteArray& b, int v) { char c[2]; qToLittleEndian<quint16>(quint16(v), c); b.append(c, 2); }
static void put32(QByteArray& b, quint32 v) { char c[4]; qToLittleEndian<quint32>(v, c); b.append(c, 4); }

// The format tools/cursorpack.py writes: every .cur / .ani / .inf under the theme, by path.
static QByteArray packOf(const QList<QPair<QString, QByteArray>>& files) {
    QByteArray b("SMOOLYPACK1\n");
    for (auto& f : files) { QByteArray p = f.first.toUtf8(); put16(b, p.size()); b += p; put32(b, quint32(f.second.size())); b += f.second; }
    put16(b, 0);
    return b;
}
static QByteArray packDir(const QString& dir) {
    QList<QPair<QString, QByteArray>> files;
    QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString low = it.fileName().toLower();
        if (!low.endsWith(QLatin1String(".cur")) && !low.endsWith(QLatin1String(".ani")) && !low.endsWith(QLatin1String(".inf"))) continue;
        QFile f(it.filePath()); f.open(QIODevice::ReadOnly);
        files << qMakePair(QDir(dir).relativeFilePath(it.filePath()), f.readAll());
    }
    std::sort(files.begin(), files.end(), [](auto& a, auto& b) { return a.first < b.first; });
    return packOf(files);
}
static QString sha(const QByteArray& b) { return QString::fromLatin1(QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex()); }
static void write(const QString& path, const QByteArray& b) { QDir().mkpath(QFileInfo(path).absolutePath()); QFile f(path); f.open(QIODevice::WriteOnly); f.write(b); }

int main(int argc, char** argv) {
    QTemporaryDir home, bundled, server;
    qputenv("SMOOLY_HOME", home.path().toUtf8());                 // the cache goes under it
    qputenv("SMOOLY_CURSORS_DIR", bundled.path().toUtf8());
    QGuiApplication app(argc, argv);
    const QString repo = QStringLiteral(SMOOLY_SOURCE_DIR "/cursors");

    // packs.ini in the repository names every theme without vectors, and each pack's
    // size and checksum still match the files the repository has for it.
    {
        const QList<Pack> packs = readPacks(repo + QStringLiteral("/packs.ini"));
        QStringList noVectors;
        for (auto& n : QDir(repo).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            if (!QFile::exists(repo + u'/' + n + QStringLiteral("/svg/index.ini"))) noVectors << n;
        CHECK(!noVectors.isEmpty());
        CHECK(packs.size() == noVectors.size());
        for (auto& p : packs) {
            CHECK(noVectors.contains(p.name));
            CHECK(p.url.scheme() == QLatin1String("https"));
            const QByteArray b = packDir(repo + u'/' + p.name);
            if (b.size() != p.size || sha(b) != p.sha256)
                std::printf("  %s: packs.ini is out of date (run tools/cursorpack.py)\n", qPrintable(p.name));
            CHECK(b.size() == p.size && sha(b) == p.sha256);
        }
    }

    // A pack served from file://, as the app gets it from the release.
    const QByteArray good = packOf({ { QStringLiteral("Regular/Pointer.cur"), QByteArray("cur-bytes") },
                                     { QStringLiteral("Regular/Busy.ani"), QByteArray("ani-bytes") },
                                     { QStringLiteral("Large/Pointer.cur"), QByteArray("large") } });
    const QByteArray evil = packOf({ { QStringLiteral("../escape.cur"), QByteArray("x") } });
    write(server.path() + QStringLiteral("/Good.smpack"), good);
    write(server.path() + QStringLiteral("/Evil.smpack"), evil);
    write(server.path() + QStringLiteral("/Tampered.smpack"), good + "!");
    const QString base = QUrl::fromLocalFile(server.path()).toString() + u'/';
    write(bundled.path() + QStringLiteral("/packs.ini"),
          QStringLiteral("[packs]\nbase = %1\n\n[Good]\nfile = Good.smpack\nsize = %2\nsha256 = %3\n\n"
                         "[Evil]\nfile = Evil.smpack\nsize = %4\nsha256 = %5\n\n"
                         "[Tampered]\nfile = Tampered.smpack\nsize = %2\nsha256 = %3\n\n"
                         "[Missing]\nfile = Missing.smpack\nsize = %2\nsha256 = %3\n")
              .arg(base).arg(good.size()).arg(sha(good)).arg(evil.size()).arg(sha(evil)).toUtf8());
    // ...and one vector theme, copied from the repository.
    {
        const QString src = repo + QStringLiteral("/Onyx/svg");
        QDir().mkpath(bundled.path() + QStringLiteral("/Onyx/svg"));
        for (auto& f : QDir(src).entryList(QDir::Files)) CHECK(QFile::copy(src + u'/' + f, bundled.path() + QStringLiteral("/Onyx/svg/") + f));
    }

    const QStringList av = available();
    CHECK(av.contains(QStringLiteral("Onyx")) && av.contains(QStringLiteral("Good")) && av.size() == 5);
    CHECK(need(QStringLiteral("Onyx")) == Need::Draw);
    CHECK(need(QStringLiteral("Good")) == Need::Download);
    CHECK(need(QStringLiteral("Windows Default")) == Need::Unknown);
    CHECK(need(QStringLiteral("../Good")) == Need::Unknown);

    QString err;
    qint64 seen = -1;
    CHECK(prepare(QStringLiteral("Good"), &err, [&](qint64 d, qint64) { seen = d; }));
    CHECK(err.isEmpty());
    CHECK(need(QStringLiteral("Good")) == Need::Ready);
    const QString cache = cacheDir();
    CHECK(cache.startsWith(home.path()));
    QFile got(cache + QStringLiteral("/Good/Regular/Busy.ani"));
    CHECK(got.open(QIODevice::ReadOnly) && got.readAll() == "ani-bytes");
    CHECK(QFile::exists(cache + QStringLiteral("/Good/Large/Pointer.cur")));
    CHECK(seen == good.size());

    err.clear();
    CHECK(!prepare(QStringLiteral("Tampered"), &err));             // not what packs.ini describes
    CHECK(err.contains(QStringLiteral("didn't download correctly")));
    CHECK(!QFile::exists(cache + QStringLiteral("/Tampered")) && !QFile::exists(cache + QStringLiteral("/Tampered.building")));

    err.clear();
    CHECK(!prepare(QStringLiteral("Evil"), &err));                 // checksum right, path escapes
    CHECK(!err.isEmpty());
    CHECK(!QFile::exists(cache + QStringLiteral("/escape.cur")) && !QFile::exists(cache + QStringLiteral("/Evil")));

    err.clear();
    CHECK(!prepare(QStringLiteral("Missing"), &err));              // the server doesn't have it
    CHECK(err.contains(QStringLiteral("Couldn't download")));

    err.clear();
    CHECK(prepare(QStringLiteral("Onyx"), &err));                  // drawn from its vectors
    CHECK(need(QStringLiteral("Onyx")) == Need::Ready);
    CHECK(QFile::exists(cache + QStringLiteral("/Onyx/Regular/Pointer.cur")));
    CHECK(QFile::exists(cache + QStringLiteral("/Onyx/Extra-Large/Busy.ani")));
    CHECK(QFile::exists(cache + QStringLiteral("/Onyx/Large/install.inf")));

    // Vectors that change (a new version of smooly) make the drawn copy stale.
    {
        QFile f(bundled.path() + QStringLiteral("/Onyx/svg/pointer.svg"));
        f.open(QIODevice::Append); f.write("\n"); f.close();
        CHECK(need(QStringLiteral("Onyx")) == Need::Draw);
    }
    // A cancelled draw leaves the old copy as it was.
    {
        err = QStringLiteral("x");
        CHECK(!prepare(QStringLiteral("Onyx"), &err, {}, [] { return true; }));
        CHECK(err.isEmpty());
        CHECK(QFile::exists(cache + QStringLiteral("/Onyx/Regular/Pointer.cur")));
        CHECK(!QFile::exists(cache + QStringLiteral("/Onyx.building")));
    }

    std::printf(g_fail ? "cursorcache: %d failure(s)\n" : "cursorcache: all checks passed\n", g_fail);
    return g_fail ? 1 : 0;
}
