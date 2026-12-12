#pragma once
#include <QString>

// In-app updates, one interface on every platform. All three read a signed appcast from the
// latest GitHub release and only install a download whose EdDSA signature matches the key
// built into the app (SMOOLY_UPDATE_KEY):
//   macOS    Sparkle            appcast.xml          (updater_mac.mm)
//   Windows  WinSparkle         appcast-windows.xml  (updater_win.cpp; installed copies only)
//   Linux    smooly's own       appcast-linux.xml    (updater_linux.cpp; AppImage only:
//            distribution packages, Nix and the AUR update through their package manager)
namespace smooly::updater {
bool available();                // this copy can update itself
QString unavailableReason();     // why not, for the About page ("" when available)
void start(bool automatic);      // once, after the app is up
void setAutomatic(bool on);      // the "Check for updates" setting
void checkNow();                 // About page / tray: check and show the result
}
