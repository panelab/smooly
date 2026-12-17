// cursorbuild.h: smooly's vector cursor themes as Windows .cur / .ani files, drawn on the
// user's PC instead of shipped.
//
// A theme is a folder of SVG masters (cursors/<Theme>/svg, made by tools/cursorgen). Its
// index.ini names each role's Windows file and, per size folder (Regular, Large,
// Extra-Large), the transform onto the canvas and the hotspot. From those this draws
// exactly what tools/cursorgen used to ship: every static cursor at 32 to 256 px, every
// animated one at 32 to 128 px per frame, PNG-compressed, plus each folder's install.inf.
// About 7 MB per theme come from 0.2 MB of vectors, in a second or two on a worker thread.
#pragma once
#include <QByteArray>
#include <QImage>
#include <QList>
#include <QString>
#include <functional>

namespace smooly::cursorbuild {

struct Entry {                         // one image of a .cur
    int size = 32;
    int hotX = 0, hotY = 0;
    QByteArray png;
};
QByteArray curFile(const QList<Entry>& entries);
QByteArray aniFile(const QList<QByteArray>& frames, int jiffies);   // frames: .cur files

struct Placement {                     // one size folder's transform onto the 32-unit canvas
    double tx = 0, ty = 0, scale = 1;  // translate(tx ty) scale(scale)
    double hotX = 0, hotY = 0;         // the hotspot it moves to, in units
};
struct Role {
    QString key;                       // pointer, busy, ...
    QString file;                      // Pointer.cur, Busy.ani, ...
    int frames = 1;
    int delayMs = 50;
    Placement place[3];                // Regular, Large, Extra-Large
};
struct Theme {
    QString name, blurb;
    QList<Role> roles;
};
extern const char* const kFolders[3];  // "Regular", "Large", "Extra-Large"

// Reads <themeDir>/svg/index.ini. False when it is missing or says nothing about Windows
// files (an index written before the generator added them).
bool readTheme(const QString& themeDir, Theme* out);

// One frame of a role drawn at px, ARGB32 (straight alpha).
QImage render(const QString& svgFile, const Placement& p, int px);

// Identifies what a build is made from: the vectors and this code's version. A folder
// built from the same stamp needn't be built again.
QString stampFor(const QString& themeDir);

// Draw the theme in themeDir into outDir (Regular / Large / Extra-Large folders and a
// .smooly-stamp), replacing what was there only once all of it is written. stale() may
// cancel it between files. False with *error set on failure; outDir is then unchanged.
bool build(const QString& themeDir, const QString& outDir, QString* error,
           const std::function<bool()>& stale = {});

// Is outDir a complete build of themeDir?
bool isBuilt(const QString& themeDir, const QString& outDir);

}  // namespace smooly::cursorbuild
