// cursorcache.h: the cursor themes smooly makes ready on the user's PC (Windows).
//
// smooly ships its vector themes as vectors (cursors/<Theme>/svg) and draws their .cur /
// .ani files the first time one is picked (cursorbuild.h). The few themes that exist only
// as finished files are listed in cursors/packs.ini and downloaded when first picked,
// checked against the size and SHA-256 written there. Both end up in cursorCacheDir()
// (store.h), where the engine finds them like any other theme.
#pragma once
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <functional>

namespace smooly::cursorcache {

struct Pack {
    QString name;          // the theme ("macOS Light")
    QString file;          // macOS-Light.smpack
    qint64 size = 0;
    QString sha256;        // lowercase hex
    QUrl url;
};

// The bundled cursors folder (next to the app; SMOOLY_CURSORS_DIR overrides it for tests)
// and the cache the prepared themes go to.
QString bundledDir();
QString cacheDir();

QList<Pack> readPacks(const QString& iniPath);   // cursors/packs.ini
QStringList vectorThemes(const QString& bundled); // themes with svg/index.ini

// Every theme that can be offered: vector themes and downloadable ones, by name.
QStringList available();

enum class Need { Ready, Draw, Download, Unknown };
Need need(const QString& theme);

// Unpack a downloaded pack into outDir, replacing it only once all of it is written.
// Refuses a pack that isn't exactly what `p` describes, or with a path leaving outDir.
bool unpack(const QByteArray& data, const Pack& p, const QString& outDir, QString* error);

// Make `theme` ready in the cache: draw it, or download, check and unpack it. Blocking,
// for a worker thread. progress(done, total) may be called during a download; stale()
// may cancel. False with *error set (empty when cancelled).
bool prepare(const QString& theme, QString* error,
             const std::function<void(qint64, qint64)>& progress = {},
             const std::function<bool()>& stale = {});

}  // namespace smooly::cursorcache
