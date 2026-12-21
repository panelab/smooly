#include "iconprovider.h"
#include <QFile>
#include <QMutexLocker>
#include <QPainter>
#include <QSvgRenderer>

QImage IconProvider::requestImage(const QString& id, QSize* size, const QSize& requested) {
    QString name = id.section(QLatin1Char('?'), 0, 0);
    QString color = id.contains(QLatin1String("?c=")) ? id.section(QLatin1String("?c="), 1) : QStringLiteral("000000");
    if (!color.startsWith(QLatin1Char('#'))) color.prepend(QLatin1Char('#'));
    QSize out = requested.isValid() && !requested.isEmpty() ? requested : QSize(24, 24);
    if (size) *size = out;
    const QString key = id + QLatin1Char('@') + QString::number(out.width()) + QLatin1Char('x') + QString::number(out.height());
    {
        QMutexLocker lock(&mutex_);
        const auto it = drawn_.constFind(key);
        if (it != drawn_.cend()) return *it;
    }
    QFile f(QStringLiteral(":/qt/qml/Smooly/icons/") + name + QStringLiteral(".svg"));
    QImage img(out, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    if (f.open(QIODevice::ReadOnly)) {
        QByteArray svg = f.readAll();
        svg.replace("#000000", color.toLatin1());
        QSvgRenderer r(svg);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        r.render(&p, QRectF(0, 0, out.width(), out.height()));
    }
    QMutexLocker lock(&mutex_);
    if (drawn_.size() >= 256) drawn_.clear();   // a bound; the window uses far fewer
    drawn_.insert(key, img);
    return img;
}
