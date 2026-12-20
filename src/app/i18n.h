#pragma once
// The interface language. Each translation is src/app/i18n/<code>.json, a map from the
// English text to its translation, built into the app's resources. qsTr() in QML and T()
// in C++ both look the English up there; anything missing stays English.
// tools/i18n.py lists every string the app can show (src/app/i18n/strings.json).
#include <QCoreApplication>
#include <QString>

namespace smooly::i18n {

struct Language { const char* code; const char* name; };   // name in its own language
// Index = Config::lang (stored in config.ini): append only. 0 follows the system.
inline constexpr Language kLanguages[] = {
    { "", "System" },
    { "en", "English" },
    { "zh_CN", "简体中文" },
    { "zh_TW", "繁體中文" },
    { "ja", "日本語" },
    { "ko", "한국어" },
    { "es", "Español" },
    { "nl", "Nederlands" },
    { "de", "Deutsch" },
    { "fr", "Français" },
    { "pt_BR", "Português (Brasil)" },
    { "it", "Italiano" },
    { "ru", "Русский" },
};
inline constexpr int kNumLanguages = int(sizeof kLanguages / sizeof kLanguages[0]);

// Installs the translation for Config::lang `index` (0 = the system's language), replacing
// the one installed before. Returns the code in use ("en" when nothing matched).
QString apply(int index);

// The system's UI language as one of kLanguages' codes, or "en".
QString systemCode();

}  // namespace smooly::i18n

// Marks English that is translated later, where it is shown (tools/i18n.py lists it).
#define I18N_NOOP(s) s

// Translates C++ text the way qsTr() does in QML: the English string is the key.
inline QString T(const char* english) { return QCoreApplication::translate("smooly", english); }
inline QString T(const QString& english) { return QCoreApplication::translate("smooly", english.toUtf8().constData()); }
