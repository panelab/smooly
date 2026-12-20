// Every translation in src/app/i18n has every string in strings.json, with the same %1
// placeholders, and never breaks the "kind|title\nexplanation" message shape.
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

#include <cstdio>

static int g_fail = 0;
static void fail(const QString& msg) { std::printf("FAIL %s\n", qPrintable(msg)); g_fail++; }

static QJsonDocument readJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { fail(path + ": can't read"); return {}; }
    QJsonParseError err;
    QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError) fail(path + ": " + err.errorString());
    return d;
}

static QStringList placeholders(const QString& s) {
    QStringList l;
    auto it = QRegularExpression(QStringLiteral("%\\d")).globalMatch(s);
    while (it.hasNext()) l << it.next().captured();
    l.sort();
    return l;
}

int main() {
    const QDir dir(QStringLiteral(SMOOLY_SOURCE_DIR "/src/app/i18n"));
    const QJsonArray strings = readJson(dir.filePath(QStringLiteral("strings.json"))).array();
    if (strings.size() < 100) fail(QStringLiteral("strings.json lists only %1 strings").arg(strings.size()));
    int langs = 0;
    for (const QString& name : dir.entryList({ QStringLiteral("*.json") }, QDir::Files)) {
        if (name == QLatin1String("strings.json")) continue;
        langs++;
        const QJsonObject tr = readJson(dir.filePath(name)).object();
        int missing = 0;
        for (const auto& v : strings) {
            const QString en = v.toString(), t = tr.value(en).toString();
            if (t.isEmpty()) { if (missing++ < 3) fail(name + ": missing " + en); continue; }
            if (placeholders(t) != placeholders(en)) fail(name + ": placeholders differ in " + en);
            if (en.contains(QLatin1Char('\n')) != t.contains(QLatin1Char('\n'))) fail(name + ": title / explanation split lost in " + en);
        }
        if (missing > 3) fail(QStringLiteral("%1: %2 strings missing in all").arg(name).arg(missing));
        if (tr.size() != strings.size()) fail(name + ": has strings strings.json doesn't (run tools/i18n.py)");
    }
    if (langs < 1) fail(QStringLiteral("no translations"));
    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("i18n: %d languages, %d strings: ok\n", langs, (int)strings.size());
    return 0;
}
