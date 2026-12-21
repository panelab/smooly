// Windows in-app updates through WinSparkle: Sparkle's appcast format and EdDSA signatures.
// Only a copy installed by smooly's installer updates itself (the update is that installer,
// run with /SILENT). The portable zip, Scoop and winget copies are updated by their owner.
#include "updater.h"
#include "i18n.h"
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <winsparkle.h>

namespace smooly::updater {
namespace {
bool s_started = false;
bool installed() {   // Inno Setup leaves its uninstaller next to the exe
    return QFileInfo::exists(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("unins000.exe")));
}
}

bool available() { return installed(); }
QString unavailableReason() {
    return installed() ? QString() : QStringLiteral(I18N_NOOP("This copy updates through Scoop, winget or a new download."));
}
void start(bool automatic) {
    if (s_started || !installed()) return;
    s_started = true;
    win_sparkle_set_appcast_url("https://github.com/panelab/smooly/releases/latest/download/appcast-windows.xml");
    win_sparkle_set_eddsa_public_key(SMOOLY_UPDATE_KEY);
    const std::wstring ver = QCoreApplication::applicationVersion().toStdWString();
    win_sparkle_set_app_details(L"broisnees", L"smooly", ver.c_str());
    win_sparkle_set_app_build_version(ver.c_str());
    win_sparkle_set_registry_path("Software\\smooly\\Updates");
    win_sparkle_set_update_check_interval(24 * 3600);
    win_sparkle_set_automatic_check_for_updates(automatic ? 1 : 0);
    // The installer replaces smooly.exe: WinSparkle asks us to quit first (from its thread).
    win_sparkle_set_can_shutdown_callback([]() -> int { return 1; });
    win_sparkle_set_shutdown_request_callback([] {
        QMetaObject::invokeMethod(QCoreApplication::instance(), &QCoreApplication::quit, Qt::QueuedConnection);
    });
    win_sparkle_init();
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, [] { win_sparkle_cleanup(); });
}
void setAutomatic(bool on) { if (s_started) win_sparkle_set_automatic_check_for_updates(on ? 1 : 0); }
void checkNow() {
    if (!installed()) { QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/panelab/smooly/releases/latest"))); return; }
    if (!s_started) start(true);
    win_sparkle_check_update_with_ui();
}
}
