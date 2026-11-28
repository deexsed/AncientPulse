#include "atlas_images.h"

#include "icon_atlas.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {
QByteArray resource(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QHash<QString, QRect> portraitRects()
{
    QHash<QString, QRect> rects;
    const auto manifest = QJsonDocument::fromJson(resource(":/assets/hero-portraits.json")).object();
    for (auto it = manifest.begin(); it != manifest.end(); ++it) {
        const auto values = it.value().toArray();
        if (values.size() == 4) {
            rects.insert(it.key(), QRect(values.at(0).toInt(), values.at(1).toInt(),
                values.at(2).toInt(), values.at(3).toInt()));
        }
    }
    return rects;
}
}

AtlasImages::AtlasImages() : QQuickImageProvider(Image),
    atlas_(resource(":/assets/dota_icons.bin")), portraitRects_(portraitRects()),
    portraitSheet_(":/assets/hero-portraits.jpg") {}

QImage AtlasImages::requestImage(const QString &id, QSize *size, const QSize &)
{
    icon_t icon{};
    const auto keyText = id.startsWith("portrait/") ? id.sliced(9) : id;
    const auto crop = id.startsWith("portrait/") ? portraitRects_.value(keyText) : QRect();
    if (crop.isValid() && portraitSheet_.rect().contains(crop)) {
        if (size) *size = crop.size();
        return portraitSheet_.copy(crop);
    }
    const auto key = keyText.toLatin1();
    const bool found = icon_atlas_find(reinterpret_cast<const uint8_t *>(atlas_.constData()),
        size_t(atlas_.size()), icon_id(key.constData()), &icon);
    if (size) *size = found ? QSize(icon.width, icon.height) : QSize();
    if (!found) {
        QImage blank(1, 1, QImage::Format_ARGB32_Premultiplied);
        blank.fill(Qt::transparent);
        return blank;
    }
    QImage image(icon.width, icon.height, QImage::Format_RGB32);
    QRgb palette[16];
    for (int i = 0; i < 16; ++i) {
        const int color = (icon.palette[i * 2] << 8) | icon.palette[i * 2 + 1];
        palette[i] = qRgb(((color >> 11) & 31) * 255 / 31, ((color >> 5) & 63) * 255 / 63,
            (color & 31) * 255 / 31);
    }
    for (int y = 0; y < icon.height; ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < icon.width; ++x) {
            const int index = y * icon.width + x;
            const int packed = icon.pixels[index / 2];
            line[x] = palette[index % 2 ? packed & 15 : packed >> 4];
        }
    }
    return image;
}
