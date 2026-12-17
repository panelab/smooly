// cursorbuild_test: the Windows .cur / .ani files the app draws from a theme's vectors
// (src/app/cursorbuild.cpp) against the ones tools/cursorgen draws with resvg and the
// repository keeps. Same files, same sizes, same hotspots, the same install.inf, and
// images that differ only by antialiasing.
// Those files are generated, not kept in git: where cursorgen hasn't run (Linux CI, nix,
// a fresh checkout) each build is checked on its own against index.ini instead. Windows
// CI runs cursorgen first and sets SMOOLY_CURSOR_REFS=required, so there the comparison
// can't be skipped.
#include "cursorbuild.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QTemporaryDir>
#include <QtEndian>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <algorithm>

using namespace smooly::cursorbuild;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

struct Img { int size, hx, hy; QImage image; };

static quint32 u32(const QByteArray& b, int o) { return qFromLittleEndian<quint32>(b.constData() + o); }
static quint16 u16(const QByteArray& b, int o) { return qFromLittleEndian<quint16>(b.constData() + o); }

static QList<Img> readCur(const QByteArray& b) {
    QList<Img> out;
    if (b.size() < 6 || u16(b, 2) != 2) return out;
    const int n = u16(b, 4);
    for (int i = 0; i < n; i++) {
        const int e = 6 + 16 * i;
        if (e + 16 > b.size()) return {};
        const int sz = quint8(b[e]) ? quint8(b[e]) : 256;
        const quint32 len = u32(b, e + 8), off = u32(b, e + 12);
        if (off + len > quint32(b.size())) return {};
        out << Img{ sz, u16(b, e + 4), u16(b, e + 6), QImage::fromData(b.mid(off, len), "PNG").convertToFormat(QImage::Format_ARGB32) };
    }
    return out;
}

// An .ani's frames, each a .cur.
static QList<QByteArray> readAni(const QByteArray& b) {
    QList<QByteArray> out;
    int i = b.indexOf("fram");
    if (i < 0) return out;
    for (int p = i + 4; p + 8 <= b.size();) {
        const QByteArray id = b.mid(p, 4);
        const quint32 n = u32(b, p + 4);
        if (id != "icon") break;
        out << b.mid(p + 8, n);
        p += 8 + n + (n & 1);
    }
    return out;
}

struct Diff { double sum = 0; long n = 0; int max = 0; long over16 = 0; double worstCov = 0, worstMove = 0, worstCol = 0; QString where; };
static QString g_at;

static void compare(const QImage& a, const QImage& b, Diff& d) {
    for (int y = 0; y < a.height(); y++) {
        const QRgb* pa = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const QRgb* pb = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); x++) {
            // premultiply so a colour under zero alpha doesn't count
            auto pm = [](QRgb c, int ch) { return ch * qAlpha(c) / 255; };
            const int da = std::abs(qAlpha(pa[x]) - qAlpha(pb[x]));
            const int dr = std::abs(pm(pa[x], qRed(pa[x])) - pm(pb[x], qRed(pb[x])));
            const int dg = std::abs(pm(pa[x], qGreen(pa[x])) - pm(pb[x], qGreen(pb[x])));
            const int db = std::abs(pm(pa[x], qBlue(pa[x])) - pm(pb[x], qBlue(pb[x])));
            const int m = std::max({ da, dr, dg, db });
            d.sum += m; d.n++; d.max = std::max(d.max, m);
            if (m > 16) d.over16++;
        }
    }
    // What antialiasing can't explain: art that moved, grew or changed colour. Coverage (the
    // sum of alpha), its centre and the mean colour under it must agree closely.
    double ca = 0, cb = 0, xa = 0, ya = 0, xb = 0, yb = 0, ra = 0, rb = 0, ga = 0, gb = 0, ba = 0, bb = 0;
    for (int y = 0; y < a.height(); y++) {
        const QRgb* pa = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const QRgb* pb = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); x++) {
            const double wa = qAlpha(pa[x]) / 255.0, wb = qAlpha(pb[x]) / 255.0;
            ca += wa; cb += wb; xa += wa * x; ya += wa * y; xb += wb * x; yb += wb * y;
            ra += wa * qRed(pa[x]); ga += wa * qGreen(pa[x]); ba += wa * qBlue(pa[x]);
            rb += wb * qRed(pb[x]); gb += wb * qGreen(pb[x]); bb += wb * qBlue(pb[x]);
        }
    }
    if (ca < 1 && cb < 1) return;
    const double cov = std::abs(ca - cb) / std::max(ca, cb);
    const double moved = std::hypot(xa / ca - xb / cb, ya / ca - yb / cb) / a.width();
    const double col = std::max({ std::abs(ra / ca - rb / cb), std::abs(ga / ca - gb / cb), std::abs(ba / ca - bb / cb) });
    if (cov > d.worstCov || col > d.worstCol) d.where = g_at + QStringLiteral(" cov %1% col %2").arg(cov * 100, 0, 'f', 2).arg(col, 0, 'f', 1);
    d.worstCov = std::max(d.worstCov, cov); d.worstMove = std::max(d.worstMove, moved); d.worstCol = std::max(d.worstCol, col);
}

// Without reference files: every role's file in every folder, each a well-formed .cur or
// .ani with the right frame count, the sizes and hotspots index.ini and cursorgen give,
// art on every image, and an install.inf.
static const int kStatic[] = { 32, 40, 48, 56, 64, 72, 80, 96, 128, 160, 192, 256 };
static const int kAnim[] = { 32, 40, 48, 56, 64, 80, 96, 128 };
static int hotPx(double units, int px) { return std::min(px - 1, int(units * px / 32.0)); }

static int selfCheck(const QString& src, const QString& dst) {
    Theme th;
    CHECK(readTheme(src, &th));
    CHECK(!th.roles.isEmpty());
    int files = 0;
    for (int fi = 0; fi < 3; fi++) {
        const QString got = dst + u'/' + QLatin1String(kFolders[fi]);
        QStringList want{ QStringLiteral("install.inf") };
        for (const Role& r : th.roles) want << r.file;
        want.sort();
        want.removeDuplicates();
        CHECK(QDir(got).entryList(QDir::Files, QDir::Name) == want);
        QFile inf(got + QStringLiteral("/install.inf"));
        CHECK(inf.open(QIODevice::ReadOnly) && inf.readAll().contains("[DefaultInstall]"));
        for (const Role& r : th.roles) {
            QFile f(got + u'/' + r.file);
            if (!f.open(QIODevice::ReadOnly)) { CHECK(false); continue; }
            const QByteArray b = f.readAll();
            files++;
            const bool anim = r.file.endsWith(QLatin1String(".ani"));
            const QList<QByteArray> frames = anim ? readAni(b) : QList<QByteArray>{ b };
            CHECK(frames.size() == r.frames);
            if (anim) CHECK(b.startsWith("RIFF") && b.mid(8, 4) == "ACON" && u32(b, 4) == quint32(b.size() - 8));
            const int* sizes = anim ? kAnim : kStatic;
            const int n = anim ? int(std::size(kAnim)) : int(std::size(kStatic));
            const Placement& p = r.place[fi];
            for (const QByteArray& fr : frames) {
                const QList<Img> imgs = readCur(fr);
                CHECK(imgs.size() == n);
                for (int j = 0; j < std::min(n, int(imgs.size())); j++) {
                    const Img& im = imgs[j];
                    const bool ok = im.size == sizes[j] && im.image.size() == QSize(sizes[j], sizes[j])
                                 && im.hx == hotPx(p.hotX, sizes[j]) && im.hy == hotPx(p.hotY, sizes[j]);
                    if (!ok) std::printf("  %s/%s %dpx: %d@%d,%d\n", kFolders[fi], qPrintable(r.file), sizes[j], im.size, im.hx, im.hy);
                    CHECK(ok);
                    long ink = 0;
                    for (int y = 0; y < im.image.height(); y++) {
                        const QRgb* px = reinterpret_cast<const QRgb*>(im.image.constScanLine(y));
                        for (int x = 0; x < im.image.width(); x++) ink += qAlpha(px[x]) > 0;
                    }
                    CHECK(ink > 0);
                }
            }
        }
    }
    return files;
}

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    const bool refsRequired = qgetenv("SMOOLY_CURSOR_REFS") == "required";
    int compared = 0, selfChecked = 0;
    const QString root = QStringLiteral(SMOOLY_SOURCE_DIR "/cursors");
    QTemporaryDir out;
    CHECK(out.isValid());

    // The writers: a .cur directory and an .ani's RIFF layout read back.
    {
        QImage px(32, 32, QImage::Format_ARGB32); px.fill(qRgba(10, 20, 30, 255));
        QByteArray cur = curFile({ Entry{ 32, 3, 4, QByteArray("png-a") }, Entry{ 256, 30, 40, QByteArray("png-bb") } });
        CHECK(u16(cur, 4) == 2);
        CHECK(quint8(cur[6]) == 32 && quint8(cur[22]) == 0);        // 256 is written as 0
        CHECK(u16(cur, 6 + 4) == 3 && u16(cur, 6 + 6) == 4);
        CHECK(cur.mid(u32(cur, 6 + 12), 5) == "png-a");
        QByteArray ani = aniFile({ cur, cur }, 3);
        CHECK(ani.startsWith("RIFF") && u32(ani, 4) == quint32(ani.size() - 8));
        CHECK(readAni(ani).size() == 2 && readAni(ani)[1] == cur);
    }

    int themes = 0;
    Diff all;
    QElapsedTimer t;
    for (const QString& name : QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString src = root + u'/' + name;
        if (!QFile::exists(src + QStringLiteral("/svg/index.ini"))) continue;
        themes++;
        const QString dst = out.path() + u'/' + name;
        QString err;
        t.start();
        const bool ok = build(src, dst, &err);
        const qint64 ms = t.elapsed();
        CHECK(ok);
        if (!ok) { std::printf("  %s: %s\n", qPrintable(name), qPrintable(err)); continue; }
        CHECK(isBuilt(src, dst));
        bool haveRefs = false;
        for (auto* folder : kFolders)
            if (!QDir(src + u'/' + QLatin1String(folder)).entryList(QDir::Files).isEmpty()) haveRefs = true;
        if (!haveRefs) {
            CHECK(!refsRequired);
            const int files = selfCheck(src, dst);
            selfChecked++;
            std::printf("%-15s %3d files in %5lld ms; no reference files (cursorgen not run), checked against index.ini\n",
                        qPrintable(name), files, (long long)ms);
            continue;
        }
        compared++;
        Diff d;
        int files = 0;
        for (auto* folder : kFolders) {
            const QString ref = src + u'/' + QLatin1String(folder), got = dst + u'/' + QLatin1String(folder);
            const QStringList want = QDir(ref).entryList(QDir::Files, QDir::Name);
            CHECK(QDir(got).entryList(QDir::Files, QDir::Name) == want);
            for (const QString& f : want) {
                QFile a(ref + u'/' + f), b(got + u'/' + f);
                if (!a.open(QIODevice::ReadOnly) || !b.open(QIODevice::ReadOnly)) { CHECK(false); continue; }
                const QByteArray ra = a.readAll(), rb = b.readAll();
                files++;
                if (f.endsWith(QLatin1String(".inf"))) {
                    if (ra != rb) std::printf("  %s/%s/%s differs\n", qPrintable(name), folder, qPrintable(f));
                    CHECK(ra == rb);
                    continue;
                }
                const bool anim = f.endsWith(QLatin1String(".ani"));
                if (anim) CHECK(ra.mid(8, 4 + 8 + 36) == rb.mid(8, 4 + 8 + 36));   // ACON + anih: frames, rate
                const QList<QByteArray> fa = anim ? readAni(ra) : QList<QByteArray>{ ra };
                const QList<QByteArray> fb = anim ? readAni(rb) : QList<QByteArray>{ rb };
                CHECK(fa.size() == fb.size() && !fa.isEmpty());
                for (int k = 0; k < std::min(fa.size(), fb.size()); k++) {
                    const QList<Img> ia = readCur(fa[k]), ib = readCur(fb[k]);
                    CHECK(ia.size() == ib.size() && !ia.isEmpty());
                    for (int j = 0; j < std::min(ia.size(), ib.size()); j++) {
                        const bool same = ia[j].size == ib[j].size && ia[j].hx == ib[j].hx && ia[j].hy == ib[j].hy
                                       && ia[j].image.size() == ib[j].image.size();
                        if (!same) std::printf("  %s/%s/%s frame %d image %d: %d@%d,%d vs %d@%d,%d\n", qPrintable(name), folder,
                                               qPrintable(f), k, j, ia[j].size, ia[j].hx, ia[j].hy, ib[j].size, ib[j].hx, ib[j].hy);
                        CHECK(same);
                        g_at = QStringLiteral("%1/%2 #%3 %4px").arg(QLatin1String(folder), f).arg(k).arg(ia[j].size);
                        if (same) compare(ia[j].image, ib[j].image, d);
                    }
                }
            }
        }
        std::printf("%-15s %3d files in %5lld ms; mean diff %.2f/255, %.2f%% edge pixels over 16; worst image: coverage %.2f%%, centre moved %.3f%% of its width, colour %.1f/255\n",
                    qPrintable(name), files, (long long)ms, d.sum / std::max(1L, d.n), 100.0 * d.over16 / std::max(1L, d.n),
                    100.0 * d.worstCov, 100.0 * d.worstMove, d.worstCol);
        std::printf("    worst: %s\n", qPrintable(d.where));
        all.sum += d.sum; all.n += d.n; all.max = std::max(all.max, d.max); all.over16 += d.over16;
        all.worstCov = std::max(all.worstCov, d.worstCov); all.worstMove = std::max(all.worstMove, d.worstMove); all.worstCol = std::max(all.worstCol, d.worstCol);
        // resvg and Qt antialias shape edges differently: a white rim against a dark body can
        // differ a lot in a one-pixel band. Averaged over 3x3 that disappears; art that moved,
        // grew or changed colour does not.
        // Measured on every image of every theme: the worst are thin crosses and I-beams at
        // 32-48 px, where a one-pixel line is all edge (coverage within 4.4 %, centre within
        // 0.6 % of the width, colour within 10 levels). Art that moved by a pixel, a role
        // drawn at the wrong scale or the wrong colour is far outside these.
        CHECK(d.sum / std::max(1L, d.n) < 3.0);
        CHECK(d.worstCov < 0.05);
        CHECK(d.worstMove < 0.008);
        CHECK(d.worstCol < 12.0);
    }
    CHECK(themes >= 10);
    std::printf("%d themes compared with cursorgen's files, %d checked on their own\n", compared, selfChecked);
    std::printf("%d themes: mean diff %.2f/255, %.2f%% edge pixels over 16; worst image: coverage %.2f%%, centre moved %.3f%%, colour %.1f/255\n", themes,
                all.sum / std::max(1L, all.n), 100.0 * all.over16 / std::max(1L, all.n), 100.0 * all.worstCov, 100.0 * all.worstMove, all.worstCol);

    // An index from before the generator wrote Windows placements is refused, not guessed.
    {
        QTemporaryDir old;
        QDir().mkpath(old.path() + QStringLiteral("/svg"));
        QFile f(old.path() + QStringLiteral("/svg/index.ini"));
        f.open(QIODevice::WriteOnly);
        f.write("[theme]\nname = Old\n\n[pointer]\nhotspot = 3,2\nframes = 1\n");
        f.close();
        QString err;
        CHECK(!build(old.path(), old.path() + QStringLiteral("/out"), &err));
        CHECK(!err.isEmpty());
        CHECK(!QFile::exists(old.path() + QStringLiteral("/out")));
    }

    std::printf(g_fail ? "cursorbuild: %d failure(s)\n" : "cursorbuild: all checks passed\n", g_fail);
    return g_fail ? 1 : 0;
}
