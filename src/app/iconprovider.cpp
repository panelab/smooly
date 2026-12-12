#include "iconprovider.h"
#include <QFile>
#include <QPainter>
#include <QSvgRenderer>

QImage IconProvider::requestImage(const QString& id, QSize* size, const QSize& requested) {
    QString name = id.section(QLatin1Char('?'), 0, 0);
    QString color = id.contains(QLatin1String("?c=")) ? id.section(QLatin1String("?c="), 1) : QStringLiteral("000000");
    if (!color.startsWith(QLatin1Char('#'))) color.prepend(QLatin1Char('#'));
    QFile f(QStringLiteral(":/qt/qml/Smooly/icons/") + name + QStringLiteral(".svg"));
    QSize out = requested.isValid() && !requested.isEmpty() ? requested : QSize(24, 24);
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
    if (size) *size = out;
    return img;
}
