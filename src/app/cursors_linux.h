// cursors_linux.h: smooly's vector cursor themes on Linux desktops.
//
// A theme is a folder of SVG masters (cursors/<Theme>/svg, made by tools/cursorgen). To
// use one, smooly renders it into a regular XCursor theme in ~/.local/share/icons, with
// every size from 20 to 128 px drawn straight from the vectors, plus the SVGs themselves
// as KDE's scalable cursors (Plasma 6.2+ draws those at any size). Then it switches the
// desktop to it the desktop's own way: gsettings (GNOME, Cinnamon, MATE, Budgie), Plasma,
// hyprctl (Hyprland) or swaymsg (Sway). "System default" puts back what was there before.
#pragma once
#include <QByteArray>
#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>

namespace smooly::cursors {

QString defaultName();                 // "System default"
QStringList themes();                  // defaultName() first, then every theme found
QString userThemeDir();                // where the user's own packs go (~/.local/share/smooly/cursors)

// The XCursor size smooly asks the desktop for at a pointer size in percent (24 px = 100 %).
int nominalSize(int scalePct);

// Install `theme` (or restore the previous cursors for defaultName()) at `scalePct`.
// Blocking: renders a few hundred images the first time and runs the desktop's tools, so
// call it off the GUI thread. Calls are serialised; a call superseded by a newer one
// returns early. False with *error set when nothing could be applied.
bool apply(const QString& theme, int scalePct, QString* error);

// ---- exposed for tests
struct XFrame {
    QImage image;                      // ARGB32_Premultiplied, square
    int nominal = 24;                  // the size it is listed under
    int hotX = 0, hotY = 0;
    int delayMs = 0;                   // animated cursors: how long this frame shows
};
QByteArray xcursorFile(const QList<XFrame>& frames);

// Every XCursor name a role answers to (first = the file, the rest = links to it).
QStringList xcursorNames(const QString& role);

}  // namespace smooly::cursors
