#include "i18n.h"

#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QTranslator>

namespace smooly::i18n {
namespace {

// Looks every string up by its English text, whatever the context qsTr() gives it.
class JsonTranslator : public QTranslator {
public:
    bool load(const QString& code) {
        QFile f(QStringLiteral(":/i18n/%1.json").arg(code));
        if (!f.open(QIODevice::ReadOnly)) return false;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        map_.clear();
        map_.reserve(o.size());
        for (auto it = o.begin(); it != o.end(); ++it) {
            const QString t = it.value().toString();
            if (!t.isEmpty()) map_.insert(it.key(), t);
        }
        return !map_.isEmpty();
    }
    QString translate(const char*, const char* source, const char* hint = nullptr, int = -1) const override {
        const auto key = QString::fromUtf8(source);
        if (hint && *hint) {
            auto it = map_.constFind(QString::fromUtf8(hint) + "::" + key);
            if (it != map_.cend()) return it.value();
        }
        return map_.value(key);
    }
    bool isEmpty() const override { return map_.isEmpty(); }

private:
    QHash<QString, QString> map_;
};

JsonTranslator* g_installed = nullptr;

}  // namespace

QString systemCode() {
    for (QString l : QLocale::system().uiLanguages()) {
        l.replace(QLatin1Char('-'), QLatin1Char('_'));
        // Traditional Chinese: an explicit Hant script, or Taiwan, Hong Kong or Macau.
        if (l.startsWith(QLatin1String("zh"))) {
            const bool hant = l.contains(QLatin1String("Hant")) || l.endsWith(QLatin1String("_TW"))
                           || l.endsWith(QLatin1String("_HK")) || l.endsWith(QLatin1String("_MO"));
            return hant ? QStringLiteral("zh_TW") : QStringLiteral("zh_CN");
        }
        const QString lang = l.section(QLatin1Char('_'), 0, 0);
        if (lang == QLatin1String("pt")) return QStringLiteral("pt_BR");
        for (const auto& k : kLanguages)
            if (*k.code && lang == QLatin1String(k.code)) return lang;
    }
    return QStringLiteral("en");
}

QString apply(int index) {
    if (index < 0 || index >= kNumLanguages) index = 0;
    const QString code = index == 0 ? systemCode() : QString::fromLatin1(kLanguages[index].code);
    if (g_installed) {
        QCoreApplication::removeTranslator(g_installed);
        delete g_installed;
        g_installed = nullptr;
    }
    if (code != QLatin1String("en")) {
        auto* t = new JsonTranslator;
        if (t->load(code)) { QCoreApplication::installTranslator(t); g_installed = t; }
        else delete t;
    }
    return g_installed ? code : QStringLiteral("en");
}

}  // namespace smooly::i18n
