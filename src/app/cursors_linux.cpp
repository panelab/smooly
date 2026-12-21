// cursors_linux.cpp: see cursors_linux.h.
#include "cursors_linux.h"
#include "i18n.h"
#include "store.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QPainter>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QtEndian>
#include <algorithm>
#include <atomic>
#include <functional>
#include <iterator>
#include <cmath>
#include <mutex>

#ifndef SMOOLY_DATADIR
#define SMOOLY_DATADIR ""
#endif
#ifndef SMOOLY_SOURCE_DIR
#define SMOOLY_SOURCE_DIR ""
#endif

namespace smooly::cursors {
namespace {

// XCursor sizes written for each theme. The desktop asks for nominal size x screen scale
// and takes the nearest, so these cover the pointer-size slider at 1x and HiDPI screens.
const int kStaticSizes[] = { 12, 16, 20, 24, 28, 32, 36, 40, 48, 56, 64, 72, 80, 96, 128, 192 };
const int kAnimSizes[]   = { 12, 16, 20, 24, 28, 32, 36, 40, 48, 56, 64, 72, 80, 96 };
const char* kStampVersion = "smooly-cursors 2";
const char* kPrefix = "smooly-";

// Role -> XCursor names (CSS names, X11 core names and the hashes old toolkits ask for).
// Names not listed here (grab, copy, zoom-in, ...) come from the theme we inherit from.
struct Alias { const char* role; const char* names; };
const Alias kAliases[] = {
    { "pointer", "default left_ptr arrow top_left_arrow left_arrow" },
    { "help", "help question_arrow whats_this left_ptr_help 5c6cd98b3f3ebcb1f9c7f1c204630408 "
              "d9ce0ab605698f320427677b458ad60b" },
    { "work", "progress left_ptr_watch half-busy 3ecb610c1bf2410f44200f48c40d3599 "
              "00000000000000020006000e7e9ffc3f 08e8e1c95fe2fc01f976f1e063a24ccd" },
    { "busy", "wait watch 0426c94ea35c87780ff01dc239897213" },
    { "cross", "crosshair cross tcross cross_reverse diamond_cross cell plus" },
    { "text", "text xterm ibeam vertical-text" },
    { "handwriting", "pencil draft" },
    { "unavailable", "not-allowed no-drop forbidden circle crossed_circle dnd-no-drop "
                     "03b6e0fcb3499374a867c041f52298f0" },
    { "vert", "ns-resize n-resize s-resize size_ver sb_v_double_arrow v_double_arrow double_arrow "
              "top_side bottom_side row-resize split_v 00008160000006810000408080010102 "
              "2870a09082c103050810ffdffffe0204" },
    { "horz", "ew-resize e-resize w-resize size_hor sb_h_double_arrow h_double_arrow left_side "
              "right_side col-resize split_h 028006030e0e7ebffc7f7070c0600140 "
              "14fef782d02440884392942c11205230" },
    { "dgn1", "nwse-resize nw-resize se-resize size_fdiag bd_double_arrow top_left_corner "
              "bottom_right_corner c7088f0f3e6c8088236ef8e1e3e70000" },
    { "dgn2", "nesw-resize ne-resize sw-resize size_bdiag fd_double_arrow top_right_corner "
              "bottom_left_corner fcf1c3c7cd4491d801f1e1c78f100000" },
    { "move", "move all-scroll fleur size_all 4498f0e0c1937ffe01fd06f973665830 "
              "9081237383d90e509aa00f00170e968f" },
    { "alternate", "up-arrow sb_up_arrow" },
    { "link", "pointer hand hand1 hand2 pointing_hand 9d800788f1b08800ae810202380a0822 "
              "e29285e634086352946a0e7090d73106" },
    { "pan", "grab openhand 5aca4d189052212118709018842178c0" },
    { "grabbing", "grabbing closedhand dnd-move 208530c400c041818281048008011002 "
                  "fcf21c00b30f7e3f83fe0dfd12e71cff" },
};

struct RoleInfo { QString key; double hotX = 0, hotY = 0; int frames = 1; int delayMs = 50; };

bool testMode() { return !qEnvironmentVariableIsEmpty("SMOOLY_HOME"); }

QString dataHome() {
    if (testMode()) return QDir(qEnvironmentVariable("SMOOLY_HOME")).filePath(QStringLiteral("share"));
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
}
QString iconsDir() { return QDir(dataHome()).filePath(QStringLiteral("icons")); }
QString statePath() { return QString::fromStdWString(::cfgDir()) + QStringLiteral("/cursor-restore.ini"); }

// Where themes live: installed next to the binary (also the AppImage), the configured
// install prefix, the user's own folder, and the source tree for development builds.
QStringList themeRoots() {
    QStringList r;
    const QString app = QCoreApplication::applicationDirPath();
    if (!app.isEmpty()) r << QDir(app).filePath(QStringLiteral("../share/smooly/cursors"));
    if (*SMOOLY_DATADIR) r << QStringLiteral(SMOOLY_DATADIR "/smooly/cursors");
    r << QDir(dataHome()).filePath(QStringLiteral("smooly/cursors"));
#ifdef SMOOLY_DOWNLOAD_PACKS
    r << QString::fromStdWString(cursorCacheDir());
#else
    if (*SMOOLY_SOURCE_DIR) r << QStringLiteral(SMOOLY_SOURCE_DIR "/cursors");
#endif
    QStringList out;
    for (auto& p : r) {
        QString c = QDir::cleanPath(p);
        if (!out.contains(c) && QFileInfo(c).isDir()) out << c;
    }
    return out;
}

bool hasCursorFiles(const QString& dir) {
    return !QDir(dir).entryList({ QStringLiteral("*.cur"), QStringLiteral("*.ani"), QStringLiteral("*.CUR"),
                                  QStringLiteral("*.ANI") }, QDir::Files).isEmpty();
}
// The folder of a Windows pack that holds the files: the pack itself, or its Regular /
// Normal size folder (else the first one that has cursors).
QString packContent(const QString& dir) {
    if (hasCursorFiles(dir)) return dir;
    QString first;
    for (auto& e : QDir(dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (!hasCursorFiles(e.absoluteFilePath())) continue;
        QString n = e.fileName().toLower();
        if (n.contains(QLatin1String("regular")) || n.contains(QLatin1String("normal"))) return e.absoluteFilePath();
        if (first.isEmpty()) first = e.absoluteFilePath();
    }
    return first;
}
bool isSvgTheme(const QString& d) { return QFileInfo::exists(d + QStringLiteral("/svg/index.ini")); }
bool isTheme(const QString& d) { return isSvgTheme(d) || !packContent(d).isEmpty(); }

QString findTheme(const QString& name) {
    for (auto& root : themeRoots()) {
        QString d = QDir(root).filePath(name);
        if (isTheme(d)) return d;
    }
    return {};
}

// index.ini: [role] sections with hotspot = x,y / frames = n / delay = ms.
QList<RoleInfo> readIndex(const QString& themeDir) {
    QList<RoleInfo> out;
    QFile f(themeDir + QStringLiteral("/svg/index.ini"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return out;
    RoleInfo* cur = nullptr;
    while (!f.atEnd()) {
        QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(u';') || line.startsWith(u'#')) continue;
        if (line.startsWith(u'[') && line.endsWith(u']')) {
            QString sec = line.mid(1, line.size() - 2).trimmed();
            if (sec == QLatin1String("theme")) { cur = nullptr; continue; }
            out.append(RoleInfo{ sec });
            cur = &out.last();
            continue;
        }
        if (!cur) continue;
        int eq = line.indexOf(u'=');
        if (eq < 0) continue;
        QString k = line.left(eq).trimmed(), v = line.mid(eq + 1).trimmed();
        if (k == QLatin1String("hotspot")) {
            auto xy = v.split(u',');
            if (xy.size() == 2) { cur->hotX = xy[0].toDouble(); cur->hotY = xy[1].toDouble(); }
        } else if (k == QLatin1String("frames")) {
            cur->frames = qBound(1, v.toInt(), 120);
        } else if (k == QLatin1String("delay")) {
            cur->delayMs = qBound(10, v.toInt(), 2000);
        }
    }
    return out;
}

QString svgPath(const QString& themeDir, const RoleInfo& r, int frame) {
    QString n = r.frames > 1 ? QStringLiteral("%1-%2").arg(r.key).arg(frame, 2, 10, QLatin1Char('0')) : r.key;
    return themeDir + QStringLiteral("/svg/") + n + QStringLiteral(".svg");
}

// The art is drawn on a 32-unit grid: a size-N cursor is that grid drawn N px wide.
QImage renderSvg(QSvgRenderer& svg, int px) {
    const int side = px <= 64 ? px * 2 : px;
    QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    svg.render(&p, QRectF(0, 0, side, side));
    p.end();
    return side == px ? img : img.scaled(px, px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

int hot(double units, int px) { return qBound(0, int(std::floor(units * px / 32.0)), px - 1); }

QString run(const QString& prog, const QStringList& args, bool* ok = nullptr) {
    QString exe = QStandardPaths::findExecutable(prog);
    if (exe.isEmpty()) { if (ok) *ok = false; return {}; }
    QProcess p;
    p.start(exe, args);
    bool done = p.waitForFinished(4000);
    if (!done) p.kill();
    if (ok) *ok = done && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}
bool has(const QString& prog) { return !QStandardPaths::findExecutable(prog).isEmpty(); }
QString unquote(QString s) {
    s = s.trimmed();
    if (s.size() >= 2 && (s.startsWith(u'\'') || s.startsWith(u'"'))) s = s.mid(1, s.size() - 2);
    return s;
}

QStringList desktops() {
    return qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower().split(u':', Qt::SkipEmptyParts);
}
bool isKde() { return desktops().contains(QStringLiteral("kde")); }
bool isHyprland() { return !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"); }
bool isSway() { return !qEnvironmentVariableIsEmpty("SWAYSOCK"); }
QString kwrite() { return has(QStringLiteral("kwriteconfig6")) ? QStringLiteral("kwriteconfig6") : QStringLiteral("kwriteconfig5"); }
QString kread() { return has(QStringLiteral("kreadconfig6")) ? QStringLiteral("kreadconfig6") : QStringLiteral("kreadconfig5"); }

// gsettings schemas that hold a cursor theme and size, per desktop family.
struct GKey { const char* schema; const char* theme; const char* size; };
const GKey kGKeys[] = {
    { "org.gnome.desktop.interface", "cursor-theme", "cursor-size" },
    { "org.cinnamon.desktop.interface", "cursor-theme", "cursor-size" },
    { "org.mate.peripherals-mouse", "cursor-theme", "cursor-size" },
};
bool hasSchema(const char* schema) {
    static QStringList schemas;
    static std::once_flag once;
    std::call_once(once, [] { schemas = run(QStringLiteral("gsettings"), { QStringLiteral("list-schemas") }).split(u'\n'); });
    return schemas.contains(QLatin1String(schema));
}

// ---- what to put back for "System default"
// Recorded once, the first time a smooly theme replaces the desktop's own.
struct Restore {
    QStringList lines;   // key=value
    QString get(const QString& k) const {
        for (auto& l : lines) if (l.startsWith(k + u'=')) return l.mid(k.size() + 1);
        return {};
    }
    bool contains(const QString& k) const {
        for (auto& l : lines) if (l.startsWith(k + u'=')) return true;
        return false;
    }
    void set(const QString& k, const QString& v) {
        for (auto& l : lines) if (l.startsWith(k + u'=')) { l = k + u'=' + v; return; }
        lines << k + u'=' + v;
    }
};
Restore loadRestore() {
    Restore r;
    QFile f(statePath());
    if (f.open(QIODevice::ReadOnly | QIODevice::Text))
        for (auto& l : QString::fromUtf8(f.readAll()).split(u'\n')) if (l.contains(u'=')) r.lines << l;
    return r;
}
void saveRestore(const Restore& r) {
    QSaveFile f(statePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) { f.write(r.lines.join(u'\n').toUtf8() + '\n'); f.commit(); }
}
bool ours(const QString& theme) { return theme.startsWith(QLatin1String(kPrefix)); }

// The desktop's current cursor theme, wherever we can read it.
QString currentTheme(Restore& r) {
    for (auto& g : kGKeys) {
        QString k = QStringLiteral("gsettings:") + QLatin1String(g.schema);
        if (r.contains(k + QStringLiteral(".theme"))) return r.get(k + QStringLiteral(".theme"));
        if (hasSchema(g.schema)) {
            QString t = unquote(run(QStringLiteral("gsettings"), { QStringLiteral("get"), QLatin1String(g.schema), QLatin1String(g.theme) }));
            if (!t.isEmpty() && !ours(t)) return t;
        }
    }
    if (isKde()) {
        QString t = run(kread(), { QStringLiteral("--file"), QStringLiteral("kcminputrc"), QStringLiteral("--group"),
                                   QStringLiteral("Mouse"), QStringLiteral("--key"), QStringLiteral("cursorTheme") });
        if (!t.isEmpty() && !ours(t)) return t;
        return QStringLiteral("breeze_cursors");
    }
    QString env = qEnvironmentVariable("XCURSOR_THEME");
    if (!env.isEmpty() && !ours(env)) return env;
    return QStringLiteral("Adwaita");
}

// Remember everything we are about to change, unless it is already remembered.
void rememberDesktop(Restore& r) {
    for (auto& g : kGKeys) {
        if (!hasSchema(g.schema)) continue;
        QString k = QStringLiteral("gsettings:") + QLatin1String(g.schema);
        if (r.contains(k + QStringLiteral(".theme"))) continue;
        QString t = unquote(run(QStringLiteral("gsettings"), { QStringLiteral("get"), QLatin1String(g.schema), QLatin1String(g.theme) }));
        QString s = run(QStringLiteral("gsettings"), { QStringLiteral("get"), QLatin1String(g.schema), QLatin1String(g.size) });
        if (ours(t)) continue;
        r.set(k + QStringLiteral(".theme"), t);
        r.set(k + QStringLiteral(".size"), s);
    }
    if (isKde() && !r.contains(QStringLiteral("kde.theme"))) {
        auto rd = [](const char* key) {
            return run(kread(), { QStringLiteral("--file"), QStringLiteral("kcminputrc"), QStringLiteral("--group"),
                                  QStringLiteral("Mouse"), QStringLiteral("--key"), QLatin1String(key) });
        };
        QString t = rd("cursorTheme");
        if (!ours(t)) { r.set(QStringLiteral("kde.theme"), t); r.set(QStringLiteral("kde.size"), rd("cursorSize")); }
    }
    if (!r.contains(QStringLiteral("env.theme"))) {
        QString t = qEnvironmentVariable("XCURSOR_THEME");
        r.set(QStringLiteral("env.theme"), ours(t) ? QString() : t);
        r.set(QStringLiteral("env.size"), qEnvironmentVariable("XCURSOR_SIZE"));
    }
}

// Point the running desktop at `theme` at `size` (or, with restore, at what was there).
bool switchDesktop(const QString& theme, int size, QString* error) {
    if (testMode()) return true;   // tests build themes, they never touch the session
    bool any = false, ok = false;
    const QString sz = QString::number(size);
    for (auto& g : kGKeys) {
        if (!hasSchema(g.schema)) continue;
        run(QStringLiteral("gsettings"), { QStringLiteral("set"), QLatin1String(g.schema), QLatin1String(g.theme), theme }, &ok);
        any |= ok;
        run(QStringLiteral("gsettings"), { QStringLiteral("set"), QLatin1String(g.schema), QLatin1String(g.size), sz });
    }
    if (isKde()) {
        run(kwrite(), { QStringLiteral("--file"), QStringLiteral("kcminputrc"), QStringLiteral("--group"), QStringLiteral("Mouse"),
                        QStringLiteral("--key"), QStringLiteral("cursorSize"), sz });
        if (has(QStringLiteral("plasma-apply-cursortheme"))) {
            run(QStringLiteral("plasma-apply-cursortheme"), { theme }, &ok);
        } else {
            run(kwrite(), { QStringLiteral("--file"), QStringLiteral("kcminputrc"), QStringLiteral("--group"), QStringLiteral("Mouse"),
                            QStringLiteral("--key"), QStringLiteral("cursorTheme"), theme }, &ok);
        }
        any |= ok;
    }
    if (isHyprland()) {
        run(QStringLiteral("hyprctl"), { QStringLiteral("setcursor"), theme, sz }, &ok);
        any |= ok;
    }
    if (isSway()) {
        run(QStringLiteral("swaymsg"), { QStringLiteral("seat"), QStringLiteral("*"), QStringLiteral("xcursor_theme"), theme, sz }, &ok);
        any |= ok;
    }
    if (!any && error)
        *error = QStringLiteral("smooly couldn't find a way to change this desktop's cursor. "
                                "Pick \"%1\" in your desktop's cursor settings.").arg(theme);
    return any;
}

// ---- building the XCursor theme
void writeFile(const QString& path, const QByteArray& data) {
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly)) { f.write(data); f.commit(); }
}

// A stamp of everything the built theme depends on, so a rebuild only happens when the
// source art (or this builder) changed.
QString stampFor(const QString& themeDir) {
    qint64 newest = 0;
    QDirIterator it(themeDir, QDir::Files, QDirIterator::Subdirectories);
    int n = 0;
    while (it.hasNext()) { it.next(); n++; newest = qMax(newest, it.fileInfo().lastModified().toMSecsSinceEpoch()); }
    return QStringLiteral("%1\n%2\n%3 files, newest %4\n").arg(QLatin1String(kStampVersion), themeDir).arg(n).arg(newest);
}

// ---- Windows cursor packs (.cur / .ani), converted for people who bring their own
// Registry value (install.inf) -> role.
const std::pair<const char*, const char*> kRegRoles[] = {
    { "arrow", "pointer" }, { "help", "help" }, { "appstarting", "work" }, { "wait", "busy" },
    { "crosshair", "cross" }, { "ibeam", "text" }, { "nwpen", "handwriting" }, { "no", "unavailable" },
    { "sizens", "vert" }, { "sizewe", "horz" }, { "sizenwse", "dgn1" }, { "sizenesw", "dgn2" },
    { "sizeall", "move" }, { "uparrow", "alternate" }, { "hand", "link" }, { "pan", "pan" },
    { "grabbing", "grabbing" },
};
// File-name words -> role, for packs whose install.inf says nothing useful.
const std::pair<const char*, const char*> kNameRoles[] = {
    { "pointer", "pointer" }, { "normal", "pointer" }, { "arrow", "pointer" }, { "help", "help" },
    { "work", "work" }, { "working", "work" }, { "appstarting", "work" }, { "busy", "busy" }, { "wait", "busy" },
    { "precision", "cross" }, { "cross", "cross" }, { "text", "text" }, { "beam", "text" },
    { "handwriting", "handwriting" }, { "pen", "handwriting" }, { "unavailable", "unavailable" },
    { "vertical", "vert" }, { "vert", "vert" }, { "horizontal", "horz" }, { "horz", "horz" },
    { "diagonal resize 1", "dgn1" }, { "dgn1", "dgn1" }, { "diagonal resize 2", "dgn2" }, { "dgn2", "dgn2" },
    { "move", "move" }, { "alternate", "alternate" }, { "link", "link" }, { "hand", "link" },
    { "pan", "pan" }, { "closehand", "grabbing" }, { "grabbing", "grabbing" },
};

QString readText(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QByteArray b = f.readAll();
    if (b.startsWith("\xff\xfe")) return QString::fromUtf16(reinterpret_cast<const char16_t*>(b.constData() + 2), (b.size() - 2) / 2);
    return QString::fromUtf8(b);
}

// role -> file for a pack folder: its install.inf first, then the file names.
QMap<QString, QString> packFiles(const QString& content) {
    QMap<QString, QString> out;
    QDir d(content);
    QStringList files = d.entryList({ QStringLiteral("*.cur"), QStringLiteral("*.ani"), QStringLiteral("*.CUR"),
                                      QStringLiteral("*.ANI") }, QDir::Files);
    auto exists = [&](const QString& f) -> QString {
        for (auto& x : files) if (x.compare(f, Qt::CaseInsensitive) == 0) return d.filePath(x);
        return {};
    };
    QString infName;
    for (auto& e : d.entryList(QDir::Files)) if (e.compare(QLatin1String("install.inf"), Qt::CaseInsensitive) == 0) infName = e;
    if (!infName.isEmpty()) {
        QMap<QString, QString> strings;
        QString sec;
        const QStringList lines = readText(d.filePath(infName)).split(u'\n');
        for (QString l : lines) {
            l = l.trimmed();
            if (l.startsWith(u'[')) { sec = l.toLower(); continue; }
            int eq = l.indexOf(u'=');
            if (sec == QLatin1String("[strings]") && eq > 0)
                strings[l.left(eq).trimmed().toLower()] = l.mid(eq + 1).trimmed().remove(u'"');
        }
        for (QString l : lines) {
            l = l.trimmed();
            if (!l.contains(QLatin1String("Control Panel\\Cursors\""), Qt::CaseInsensitive)) continue;
            QStringList f = l.split(u',');
            if (f.size() < 5) continue;
            QString reg = f[2].trimmed().remove(u'"').toLower();
            QString val = f.mid(4).join(u',').trimmed().remove(u'"');
            QString last = val.section(u'\\', -1);
            if (last.startsWith(u'%') && last.endsWith(u'%')) last = strings.value(last.mid(1, last.size() - 2).toLower());
            for (auto& [r, role] : kRegRoles)
                if (reg == QLatin1String(r)) {
                    QString path = exists(last);
                    if (!path.isEmpty()) out[QLatin1String(role)] = path;
                }
        }
    }
    for (auto& [word, role] : kNameRoles) {
        if (out.contains(QLatin1String(role))) continue;
        for (auto& f : files) {
            QString base = QFileInfo(f).completeBaseName().toLower();
            if (base == QLatin1String(word) || (qstrlen(word) > 4 && base.contains(QLatin1String(word)))) {
                out[QLatin1String(role)] = d.filePath(f);
                break;
            }
        }
    }
    return out;
}

// One frame of a .cur / .ico blob: PNG, or a classic DIB (32-bit alpha, or 1-24 bit with
// a palette and an AND mask).
QImage decodeDib(const QByteArray& b) {
    if (b.size() < 40) return {};
    auto u16 = [&b](int o) { return qFromLittleEndian<quint16>(b.constData() + o); };
    auto u32 = [&b](int o) { return qFromLittleEndian<quint32>(b.constData() + o); };
    int hdr = int(u32(0)), w = int(u32(4)), h = int(qint32(u32(8))) / 2, bpp = u16(14);
    quint32 used = u32(32);
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024) return {};
    int ncol = bpp <= 8 ? (used ? int(used) : 1 << bpp) : 0;
    int pal = hdr, px = hdr + 4 * ncol;
    int stride = ((w * bpp + 31) / 32) * 4, mstride = ((w + 31) / 32) * 4;
    int mask = px + stride * h;
    if (mask + mstride * h > b.size() && bpp != 32) return {};
    if (px + stride * h > b.size()) return {};
    QImage img(w, h, QImage::Format_ARGB32);
    bool anyAlpha = false;
    for (int y = 0; y < h; y++) {
        const uchar* row = reinterpret_cast<const uchar*>(b.constData()) + px + stride * (h - 1 - y);
        QRgb* out = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < w; x++) {
            QRgb c = 0;
            if (bpp == 32) { c = qRgba(row[4 * x + 2], row[4 * x + 1], row[4 * x], row[4 * x + 3]); anyAlpha |= row[4 * x + 3] != 0; }
            else if (bpp == 24) c = qRgb(row[3 * x + 2], row[3 * x + 1], row[3 * x]);
            else {
                int idx = bpp == 8 ? row[x] : bpp == 4 ? (row[x / 2] >> (x % 2 ? 0 : 4)) & 15 : (row[x / 8] >> (7 - x % 8)) & 1;
                if (idx < ncol) { const uchar* q = reinterpret_cast<const uchar*>(b.constData()) + pal + 4 * idx; c = qRgb(q[2], q[1], q[0]); }
            }
            out[x] = c;
        }
    }
    if (!(bpp == 32 && anyAlpha) && mask + mstride * h <= b.size()) {   // the AND mask: 1 = transparent
        for (int y = 0; y < h; y++) {
            const uchar* row = reinterpret_cast<const uchar*>(b.constData()) + mask + mstride * (h - 1 - y);
            QRgb* out = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < w; x++) {
                bool clear = (row[x / 8] >> (7 - x % 8)) & 1;
                out[x] = clear ? 0 : (out[x] | 0xff000000u);
            }
        }
    }
    return img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

struct CurImage { QImage image; int hotX = 0, hotY = 0; };
QList<CurImage> decodeCur(const QByteArray& b) {
    QList<CurImage> out;
    if (b.size() < 6) return out;
    auto u16 = [&b](int o) { return qFromLittleEndian<quint16>(b.constData() + o); };
    auto u32 = [&b](int o) { return qFromLittleEndian<quint32>(b.constData() + o); };
    int type = u16(2), n = u16(4);
    for (int i = 0; i < n && 6 + 16 * (i + 1) <= b.size(); i++) {
        int e = 6 + 16 * i;
        quint32 len = u32(e + 8), off = u32(e + 12);
        if (off + len > quint32(b.size())) continue;
        QByteArray data = b.mid(int(off), int(len));
        CurImage ci;
        ci.image = data.startsWith("\x89PNG") ? QImage::fromData(data, "PNG").convertToFormat(QImage::Format_ARGB32_Premultiplied)
                                               : decodeDib(data);
        if (ci.image.isNull()) continue;
        if (type == 2) { ci.hotX = u16(e + 4); ci.hotY = u16(e + 6); }
        out << ci;
    }
    return out;
}

// An .ani: its frames (each a .cur), shown in `seq` order for `rate` jiffies (1/60 s).
struct Ani { QList<QList<CurImage>> frames; QList<int> seq, delayMs; };
Ani decodeAni(const QByteArray& b) {
    Ani a;
    if (b.size() < 12 || !b.startsWith("RIFF") || b.mid(8, 4) != "ACON") return a;
    auto u32 = [&b](int o) { return qFromLittleEndian<quint32>(b.constData() + o); };
    int defRate = 6;
    QList<int> rates;
    std::function<void(int, int)> walk = [&](int pos, int end) {
        while (pos + 8 <= end) {
            QByteArray id = b.mid(pos, 4);
            int len = int(u32(pos + 4)), body = pos + 8;
            if (body + len > end || len < 0) return;
            if (id == "anih" && len >= 36) defRate = qMax(1, int(u32(body + 28)));
            else if (id == "rate") for (int i = 0; i + 4 <= len; i += 4) rates << int(u32(body + i));
            else if (id == "seq ") for (int i = 0; i + 4 <= len; i += 4) a.seq << int(u32(body + i));
            else if (id == "LIST") walk(body + 4, body + len);
            else if (id == "icon") a.frames << decodeCur(b.mid(body, len));
            pos = body + len + (len & 1);
        }
    };
    walk(12, b.size());
    if (a.seq.isEmpty()) for (int i = 0; i < a.frames.size(); i++) a.seq << i;
    for (int i = 0; i < a.seq.size(); i++) a.delayMs << qMax(10, (i < rates.size() ? rates[i] : defRate) * 1000 / 60);
    return a;
}

// A Windows pack as XCursor files (no scalable SVGs: the art is bitmaps).
bool buildPack(const QString& content, const QString& tmp) {
    const auto files = packFiles(content);
    if (files.isEmpty()) return false;
    for (auto it = files.begin(); it != files.end(); ++it) {
        QStringList names = xcursorNames(it.key());
        if (names.isEmpty()) continue;
        QFile f(it.value());
        if (!f.open(QIODevice::ReadOnly)) continue;
        QByteArray data = f.readAll();
        QList<XFrame> frames;
        if (data.startsWith("RIFF")) {
            Ani a = decodeAni(data);
            for (int s = 0; s < a.seq.size(); s++) {
                int fi = a.seq[s];
                if (fi < 0 || fi >= a.frames.size()) continue;
                for (auto& ci : a.frames[fi])
                    frames << XFrame{ ci.image, ci.image.width(), ci.hotX, ci.hotY, a.delayMs[s] };
            }
        } else {
            for (auto& ci : decodeCur(data)) frames << XFrame{ ci.image, ci.image.width(), ci.hotX, ci.hotY, 0 };
        }
        if (frames.isEmpty()) continue;
        std::stable_sort(frames.begin(), frames.end(), [](const XFrame& x, const XFrame& y) { return x.nominal < y.nominal; });
        writeFile(tmp + QStringLiteral("/cursors/") + names[0], xcursorFile(frames));
        for (int i = 1; i < names.size(); i++) QFile::link(names[0], tmp + QStringLiteral("/cursors/") + names[i]);
    }
    return true;
}

bool build(const QString& themeDir, const QString& id, const QString& inherits, const std::function<bool()>& stale) {
    const QString dest = QDir(iconsDir()).filePath(id);
    const QString stamp = stampFor(themeDir);
    QFile sf(dest + QStringLiteral("/.smooly-stamp"));
    if (sf.open(QIODevice::ReadOnly) && QString::fromUtf8(sf.readAll()) == stamp) return true;   // already built
    sf.close();

    const QList<RoleInfo> roles = readIndex(themeDir);
    const QString tmp = dest + QStringLiteral(".building");
    QDir(tmp).removeRecursively();
    QDir().mkpath(tmp + QStringLiteral("/cursors"));
    if (roles.isEmpty()) {                                    // a Windows .cur / .ani pack
        QString content = packContent(themeDir);
        if (content.isEmpty() || !buildPack(content, tmp)) { QDir(tmp).removeRecursively(); return false; }
    } else {
        QDir().mkpath(tmp + QStringLiteral("/cursors_scalable"));
    }

    for (const RoleInfo& r : roles) {
        if (stale()) { QDir(tmp).removeRecursively(); return false; }
        QStringList names = xcursorNames(r.key);
        if (names.isEmpty()) continue;   // pin, person: Windows-only roles
        QList<XFrame> frames;
        QString json = QStringLiteral("[\n");
        const int* sizes = r.frames > 1 ? kAnimSizes : kStaticSizes;
        const int nSizes = r.frames > 1 ? int(std::size(kAnimSizes)) : int(std::size(kStaticSizes));
        const QString scal = tmp + QStringLiteral("/cursors_scalable/") + names[0];
        QDir().mkpath(scal);
        QList<QImage> perFrame;
        for (int f = 0; f < r.frames; f++) {
            QString src = svgPath(themeDir, r, f);
            QSvgRenderer svg(src);
            if (!svg.isValid()) { QDir(tmp).removeRecursively(); return false; }
            QString file = QFileInfo(src).fileName();
            QFile::copy(src, scal + u'/' + file);
            json += QStringLiteral("  {\"filename\": \"%1\", \"hotspot_x\": %2, \"hotspot_y\": %3, \"nominal_size\": 32%4}%5\n")
                        .arg(file).arg(r.hotX).arg(r.hotY)
                        .arg(r.frames > 1 ? QStringLiteral(", \"delay\": %1").arg(r.delayMs) : QString())
                        .arg(f + 1 < r.frames ? QStringLiteral(",") : QString());
            for (int i = 0; i < nSizes; i++) {
                XFrame x;
                x.image = renderSvg(svg, sizes[i]);
                x.nominal = sizes[i];
                x.hotX = hot(r.hotX, sizes[i]);
                x.hotY = hot(r.hotY, sizes[i]);
                x.delayMs = r.frames > 1 ? r.delayMs : 0;
                frames << x;
            }
        }
        json += QStringLiteral("]\n");
        writeFile(scal + QStringLiteral("/metadata.json"), json.toUtf8());
        // XCursor wants every frame of one size together, sizes in order.
        std::stable_sort(frames.begin(), frames.end(), [](const XFrame& a, const XFrame& b) { return a.nominal < b.nominal; });
        writeFile(tmp + QStringLiteral("/cursors/") + names[0], xcursorFile(frames));
        for (int i = 1; i < names.size(); i++) {
            QFile::link(names[0], tmp + QStringLiteral("/cursors/") + names[i]);
            QFile::link(names[0], tmp + QStringLiteral("/cursors_scalable/") + names[i]);
        }
    }
    QString display = QString(id).mid(int(qstrlen(kPrefix)));
    writeFile(tmp + QStringLiteral("/index.theme"),
              QStringLiteral("[Icon Theme]\nName=smooly %1\nComment=smooly's %1 cursors, drawn from vectors\nInherits=%2\n")
                  .arg(display, inherits).toUtf8());
    writeFile(tmp + QStringLiteral("/cursor.theme"),
              QStringLiteral("[Icon Theme]\nInherits=%1\n").arg(id).toUtf8());
    writeFile(tmp + QStringLiteral("/.smooly-stamp"), stamp.toUtf8());

    QDir(dest).removeRecursively();
    if (!QDir().rename(tmp, dest)) { QDir(tmp).removeRecursively(); return false; }
    return true;
}

// Old X11 programs only look in ~/.icons: give them a link to the built theme.
void linkLegacy(const QString& id) {
    if (testMode()) return;
    QString legacy = QDir::homePath() + QStringLiteral("/.icons");
    QDir().mkpath(legacy);
    QString link = legacy + u'/' + id;
    QFileInfo li(link);
    if (li.exists() && !li.isSymLink()) return;
    QFile::remove(link);
    QFile::link(QDir(iconsDir()).filePath(id), link);
}

// Remove every built smooly theme except `keep`.
void prune(const QString& keep) {
    for (const QString& base : { iconsDir(), QDir::homePath() + QStringLiteral("/.icons") }) {
        if (testMode() && base != iconsDir()) continue;
        QDir d(base);
        for (auto& e : d.entryInfoList({ QString::fromLatin1(kPrefix) + u'*' }, QDir::Dirs | QDir::System | QDir::NoDotAndDotDot)) {
            if (e.fileName() == keep || e.fileName() == QLatin1String("smooly-shake")) continue;
            if (e.isSymLink()) QFile::remove(e.absoluteFilePath());
            else QDir(e.absoluteFilePath()).removeRecursively();
        }
    }
}

QString idFor(const QString& name) {
    QString id = QString::fromLatin1(kPrefix);
    for (QChar c : name) id += (c.isLetterOrNumber() || c == u'-' || c == u'_') ? c : u'-';
    return id;
}

std::mutex g_applyMx;
std::atomic<int> g_gen{0};

}  // namespace

QString defaultName() { return QStringLiteral("System default"); }

QString userThemeDir() { return QDir(dataHome()).filePath(QStringLiteral("smooly/cursors")); }

int nominalSize(int scalePct) { return qBound(12, int(std::lround(24.0 * scalePct / 100.0)), 96); }

QStringList themes() {
    QStringList out{ defaultName() };
    for (auto& root : themeRoots()) {
        for (auto& e : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (e.fileName().endsWith(QStringLiteral(".building"))) continue;
            if (!isTheme(e.absoluteFilePath())) continue;
            if (!out.contains(e.fileName())) out << e.fileName();
        }
    }
    return out;
}

QStringList xcursorNames(const QString& role) {
    for (auto& a : kAliases)
        if (role == QLatin1String(a.role)) return QString::fromLatin1(a.names).split(u' ', Qt::SkipEmptyParts);
    return {};
}

QByteArray xcursorFile(const QList<XFrame>& frames) {
    // Header, table of contents, then one image chunk per frame.
    const quint32 kImage = 0xfffd0002;
    QByteArray out;
    auto u32 = [&out](quint32 v) { char b[4]; qToLittleEndian(v, b); out.append(b, 4); };
    out.append("Xcur", 4);
    u32(16); u32(0x10000); u32(quint32(frames.size()));
    quint32 pos = 16 + 12 * quint32(frames.size());
    for (auto& f : frames) {
        u32(kImage); u32(quint32(f.nominal)); u32(pos);
        pos += 36 + 4 * quint32(f.image.width()) * quint32(f.image.height());
    }
    for (auto& f : frames) {
        QImage img = f.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        u32(36); u32(kImage); u32(quint32(f.nominal)); u32(1);
        u32(quint32(img.width())); u32(quint32(img.height()));
        u32(quint32(f.hotX)); u32(quint32(f.hotY)); u32(quint32(f.delayMs));
        for (int y = 0; y < img.height(); y++) {
            const quint32* line = reinterpret_cast<const quint32*>(img.constScanLine(y));
            for (int x = 0; x < img.width(); x++) u32(line[x]);   // 0xAARRGGBB, premultiplied
        }
    }
    return out;
}

bool apply(const QString& theme, int scalePct, QString* error) {
    const int me = ++g_gen;
    std::lock_guard<std::mutex> lk(g_applyMx);
    auto stale = [me] { return g_gen.load() != me; };
    if (stale()) return true;   // a newer choice is on its way
    QDir().mkpath(iconsDir());
    const int size = nominalSize(scalePct);
    Restore r = loadRestore();

    if (theme.isEmpty() || theme == defaultName()) {
        if (!testMode() && !r.lines.isEmpty()) {   // empty: smooly never changed the desktop
            for (auto& g : kGKeys) {
                QString k = QStringLiteral("gsettings:") + QLatin1String(g.schema);
                if (!r.contains(k + QStringLiteral(".theme"))) continue;
                auto reset = [&](const char* key, const QString& v) {
                    if (v.isEmpty()) run(QStringLiteral("gsettings"), { QStringLiteral("reset"), QLatin1String(g.schema), QLatin1String(key) });
                    else run(QStringLiteral("gsettings"), { QStringLiteral("set"), QLatin1String(g.schema), QLatin1String(key), v });
                };
                reset(g.theme, r.get(k + QStringLiteral(".theme")));
                reset(g.size, r.get(k + QStringLiteral(".size")));
            }
            if (r.contains(QStringLiteral("kde.theme"))) {
                QString t = r.get(QStringLiteral("kde.theme"));
                if (t.isEmpty()) t = QStringLiteral("breeze_cursors");
                QString s = r.get(QStringLiteral("kde.size"));
                run(kwrite(), { QStringLiteral("--file"), QStringLiteral("kcminputrc"), QStringLiteral("--group"), QStringLiteral("Mouse"),
                                QStringLiteral("--key"), QStringLiteral("cursorSize"), s.isEmpty() ? QStringLiteral("24") : s });
                if (has(QStringLiteral("plasma-apply-cursortheme"))) run(QStringLiteral("plasma-apply-cursortheme"), { t });
            }
            QString envT = r.get(QStringLiteral("env.theme"));
            QString envS = r.get(QStringLiteral("env.size"));
            if (envT.isEmpty()) envT = QStringLiteral("default");
            if (envS.isEmpty()) envS = QStringLiteral("24");
            if (isHyprland()) run(QStringLiteral("hyprctl"), { QStringLiteral("setcursor"), envT, envS });
            if (isSway()) run(QStringLiteral("swaymsg"), { QStringLiteral("seat"), QStringLiteral("*"), QStringLiteral("xcursor_theme"), envT, envS });
        }
        prune(QString());
        QFile::remove(statePath());
        return true;
    }

    const QString dir = findTheme(theme);
    if (dir.isEmpty()) { if (error) *error = T("The cursor theme \"%1\" is missing.").arg(theme); return false; }
    const QString id = idFor(theme);
    if (!testMode()) rememberDesktop(r);
    QString inherits = testMode() ? QStringLiteral("Adwaita") : currentTheme(r);
    saveRestore(r);
    if (!build(dir, id, inherits, stale)) {
        if (stale()) return true;
        if (error) *error = QStringLiteral("smooly couldn't build the \"%1\" cursors.").arg(theme);
        return false;
    }
    if (stale()) return true;
    linkLegacy(id);
    bool ok = switchDesktop(id, size, error);
    prune(id);
    return ok;
}

}  // namespace smooly::cursors
