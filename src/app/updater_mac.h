#pragma once
// macOS in-app updates through Sparkle (built in when SMOOLY_HAVE_SPARKLE is defined).
// The feed and the signing key are in Info.plist; see src/app/CMakeLists.txt.
namespace smooly::updater {
void start(bool automatic);      // once, after the app is up
void setAutomatic(bool on);      // the "Check for updates" setting
void checkNow();                 // the About page / tray button: shows Sparkle's window
}
