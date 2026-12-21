// iconprovider.h: "image://icon/<name>?c=<hex colour>" -> the bundled stroke icon painted in
// that colour at the requested size (device pixels). One cached texture per name + colour +
// size is shared by every Image that shows it; no vector shapes in the scene graph.
#pragma once
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>

class IconProvider : public QQuickImageProvider {
public:
    IconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override;

private:
    // Each icon is parsed and painted once per name + colour + size while the window is
    // loaded: a page shown again, or a light / dark switch back, reuses it.
    QMutex mutex_;
    QHash<QString, QImage> drawn_;
};
