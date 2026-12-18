// cursors_test: smooly's vector cursor themes on Linux (src/app/cursors_linux.cpp).
// Builds a bundled theme under a throwaway SMOOLY_HOME (which also keeps the test away
// from the session: no gsettings, no hyprctl) and reads the XCursor files back.
#include "check.h"
#include "cursors_linux.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QBuffer>
#include <QImage>
#include <QPainter>
#include <QPolygonF>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtEndian>

using namespace smooly::cursors;

struct Entry { quint32 size, w, h, hx, hy, delay; };

// A Windows .cur with one PNG frame per size (hotspot scaled from 3,2 at 32 px), and an
// .ani of such frames, written here so the test needs no generated files (CI has none).
static void put16(QByteArray& b, int v) { char c[2]; qToLittleEndian<quint16>(quint16(v), c); b.append(c, 2); }
static void put32(QByteArray& b, quint32 v) { char c[4]; qToLittleEndian<quint32>(v, c); b.append(c, 4); }
static QByteArray makeCur(const QList<int>& sizes, int shade = 0) {
    QList<QByteArray> pngs;
    for (int s : sizes) {
        QImage img(s, s, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter g(&img);
        g.setRenderHint(QPainter::Antialiasing);
        const qreal k = s / 32.0;
        QPolygonF arrow({ { 3 * k, 2 * k }, { 3 * k, 26 * k }, { 9 * k, 20 * k }, { 19 * k, 20 * k } });
        g.setPen(QPen(Qt::white, 1.5 * k));
        g.setBrush(QColor(shade, shade, shade));
        g.drawPolygon(arrow);
        g.end();
        QBuffer buf; buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        pngs << buf.data();
    }
    QByteArray b;
    put16(b, 0); put16(b, 2); put16(b, int(sizes.size()));
    quint32 off = 6 + 16 * quint32(sizes.size());
    for (int i = 0; i < sizes.size(); i++) {
        const int s = sizes[i];
        b.append(char(s >= 256 ? 0 : s)); b.append(char(s >= 256 ? 0 : s)); b.append(char(0)); b.append(char(0));
        put16(b, 3 * s / 32); put16(b, 2 * s / 32);
        put32(b, quint32(pngs[i].size())); put32(b, off);
        off += quint32(pngs[i].size());
    }
    for (auto& p : pngs) b += p;
    return b;
}
static QByteArray makeAni(int frames, const QList<int>& sizes, int jiffies) {
    QByteArray fram("fram");
    for (int f = 0; f < frames; f++) {
        QByteArray cur = makeCur(sizes, f * 10);
        fram += "icon"; put32(fram, quint32(cur.size())); fram += cur;
        if (cur.size() & 1) fram.append(char(0));
    }
    QByteArray body("ACON");
    body += "anih"; put32(body, 36);
    for (quint32 v : { 36u, quint32(frames), quint32(frames), 0u, 0u, 0u, 0u, quint32(jiffies), 1u }) put32(body, v);
    body += "LIST"; put32(body, quint32(fram.size())); body += fram;
    QByteArray b("RIFF"); put32(b, quint32(body.size())); b += body;
    return b;
}
static bool writeBytes(const QString& path, const QByteArray& data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

// Parse an XCursor file: every image chunk's size, dimensions, hotspot and delay.
static QList<Entry> readXcursor(const QString& path) {
    QList<Entry> out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return out;
    QByteArray d = f.readAll();
    auto u32 = [&d](int at) { return qFromLittleEndian<quint32>(d.constData() + at); };
    if (d.size() < 16 || !d.startsWith("Xcur")) return out;
    quint32 n = u32(12);
    for (quint32 i = 0; i < n; i++) {
        quint32 pos = u32(16 + 12 * i + 8);
        if (pos + 36 > quint32(d.size())) return {};
        Entry e{ u32(pos + 8), u32(pos + 16), u32(pos + 20), u32(pos + 24), u32(pos + 28), u32(pos + 32) };
        if (pos + 36 + 4 * e.w * e.h > quint32(d.size())) return {};
        out << e;
    }
    return out;
}

int main(int argc, char** argv) {
    QTemporaryDir home;
    qputenv("SMOOLY_HOME", home.path().toUtf8());
    QCoreApplication app(argc, argv);

    // An XCursor file round-trips.
    {
        XFrame a; a.image = QImage(24, 24, QImage::Format_ARGB32_Premultiplied); a.image.fill(Qt::red);
        a.nominal = 24; a.hotX = 3; a.hotY = 2;
        XFrame b = a; b.image = QImage(48, 48, QImage::Format_ARGB32_Premultiplied); b.image.fill(Qt::blue);
        b.nominal = 48; b.hotX = 6; b.hotY = 4; b.delayMs = 50;
        QString p = home.filePath("t.xc");
        QFile f(p); f.open(QIODevice::WriteOnly); f.write(xcursorFile({ a, b })); f.close();
        auto e = readXcursor(p);
        CHECK_EQ(e.size(), 2);
        if (e.size() == 2) {
            CHECK_EQ(e[0].size, 24u); CHECK_EQ(e[0].w, 24u); CHECK_EQ(e[0].hx, 3u); CHECK_EQ(e[0].hy, 2u);
            CHECK_EQ(e[1].size, 48u); CHECK_EQ(e[1].h, 48u); CHECK_EQ(e[1].delay, 50u);
        }
    }

    CHECK(xcursorNames("pointer").contains("left_ptr"));
    CHECK(xcursorNames("link").contains("pointer"));
    CHECK(xcursorNames("pin").isEmpty());
    CHECK_EQ(nominalSize(100), 24);
    CHECK_EQ(nominalSize(200), 48);
    CHECK_EQ(nominalSize(10), 12);

    QStringList ts = themes();
    CHECK(ts.size() >= 11);                       // System default + the ten bundled themes
    CHECK(ts.value(0) == defaultName());
    CHECK(ts.contains("Onyx"));

    // Build Onyx and read it back.
    QElapsedTimer t; t.start();
    QString err;
    CHECK(apply("Onyx", 100, &err));
    qint64 firstMs = t.elapsed();
    const QString dir = home.filePath("share/icons/smooly-Onyx");
    CHECK(QFileInfo::exists(dir + "/index.theme"));
    auto arrow = readXcursor(dir + "/cursors/default");
    CHECK_EQ(arrow.size(), 16);                   // 12 .. 192 px
    for (auto& e : arrow) {
        CHECK(e.w == e.size && e.h == e.size);
        CHECK(e.hx < e.w / 3 && e.hy < e.h / 3);  // the tip is top-left
    }
    auto busy = readXcursor(dir + "/cursors/wait");
    CHECK_EQ(busy.size(), 18 * 14);               // 18 frames at 14 sizes
    if (!busy.isEmpty()) CHECK_EQ(busy[0].delay, 50u);
    CHECK(QFileInfo(dir + "/cursors/left_ptr").isSymLink());
    CHECK(QFileInfo(dir + "/cursors/grabbing").exists());
    QFile meta(dir + "/cursors_scalable/default/metadata.json");
    CHECK(meta.open(QIODevice::ReadOnly));
    QJsonArray m = QJsonDocument::fromJson(meta.readAll()).array();
    CHECK_EQ(m.size(), 1);
    CHECK(m.at(0).toObject().value("nominal_size").toInt() == 32);

    // A second apply finds the build up to date (stamp) and does no rendering.
    t.restart();
    CHECK(apply("Onyx", 150, &err));
    qint64 againMs = t.elapsed();
    std::printf("build Onyx: first %lld ms, up to date %lld ms\n", (long long)firstMs, (long long)againMs);
    CHECK(againMs < 200);

    // Switching theme replaces the build; System default removes it.
    CHECK(apply("Neon", 100, &err));
    CHECK(QFileInfo::exists(home.filePath("share/icons/smooly-Neon/cursors/default")));
    CHECK(!QFileInfo::exists(dir));
    CHECK(apply(defaultName(), 100, &err));
    CHECK(!QFileInfo::exists(home.filePath("share/icons/smooly-Neon")));
    // A Windows pack someone adds: files named like the macOS megapack, no install.inf.
    {
        const QString pack = home.filePath("share/smooly/cursors/My Pack");
        QDir().mkpath(pack);
        const QList<int> stat { 32, 40, 48, 56, 64, 72, 80, 96, 128, 160, 192, 256 };
        const QByteArray cur = makeCur(stat);
        for (const char* n : { "Normal.cur", "Closehand.cur", "Vertical Resize.cur", "Text.cur" })
            CHECK(writeBytes(pack + "/" + n, cur));
        CHECK(writeBytes(pack + "/Working.ani", makeAni(18, { 32, 40, 48, 56, 64, 80, 96, 128 }, 3)));
        CHECK(themes().contains("My Pack"));
        CHECK(apply("My Pack", 100, &err));
        const QString d = home.filePath("share/icons/smooly-My-Pack/cursors/");
        auto a = readXcursor(d + "default");
        CHECK_EQ(a.size(), 12);                     // every frame of the .cur
        if (!a.isEmpty()) { CHECK_EQ(a[0].size, 32u); CHECK(a[0].hx > 0 && a[0].hx < 8); }
        auto w = readXcursor(d + "progress");
        CHECK_EQ(w.size(), 18 * 8);                 // 18 frames x 8 sizes
        if (!w.isEmpty()) CHECK_EQ(w[0].delay, 50u);
        CHECK(QFileInfo::exists(d + "grabbing"));
        CHECK(QFileInfo::exists(d + "ns-resize"));
        CHECK(QFileInfo::exists(d + "xterm"));
        CHECK(!QFileInfo::exists(d + "help"));      // not in the pack: inherited
    }
    // A bundled raster pack with a clickgen install.inf and palette-free PNG frames.
    if (QFileInfo::exists(SMOOLY_SOURCE_DIR "/cursors/macOS Light/Regular/install.inf")) {
        CHECK(apply("macOS Light", 100, &err));
        CHECK(readXcursor(home.filePath("share/icons/smooly-macOS-Light/cursors/default")).size() > 0);
        CHECK(readXcursor(home.filePath("share/icons/smooly-macOS-Light/cursors/wait")).size() > 0);
    }

    CHECK(!apply("No Such Theme", 100, &err));
    CHECK(!err.isEmpty());
    return finish("cursors");
}
