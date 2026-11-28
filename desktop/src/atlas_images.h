#pragma once

#include <QByteArray>
#include <QHash>
#include <QQuickImageProvider>

class AtlasImages final : public QQuickImageProvider
{
public:
    AtlasImages();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    const QByteArray atlas_;
    const QHash<QString, QRect> portraitRects_;
    QImage portraitSheet_;
};
