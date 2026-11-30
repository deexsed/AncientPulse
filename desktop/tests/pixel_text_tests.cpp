#include "display_glyphs.h"
#include "lowercase_glyphs.h"
#include "pixel_text.h"

#include <QClipboard>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QRawFont>
#include <memory>

namespace {
bool check(const QImage &image, QPoint origin, QByteArray glyphs, int cell, int lineSpacing = 0)
{
    if (image.isNull()) return false;
    QImage expected(image.size(), QImage::Format_RGB32);
    expected.fill(Qt::black);
    const auto lines = glyphs.split('\n');
    for (int line = 0; line < lines.size(); ++line) {
        for (int i = 0; i < lines.at(line).size(); ++i) {
            const auto character = lines.at(line).at(i);
            const auto *mask = character >= 'a' && character <= 'z'
                ? lowercaseGlyphs[character - 'a'] : display_glyph(character);
            for (int row = 0; row < DISPLAY_GLYPH_HEIGHT; ++row) {
                for (int col = 0; col < DISPLAY_GLYPH_WIDTH; ++col) {
                    if (!(mask[row] & (16 >> col))) continue;
                    const auto pixel = origin + QPoint((i * DISPLAY_GLYPH_ADVANCE + col) * cell,
                        (line * (DISPLAY_GLYPH_HEIGHT + 1) + row) * cell + line * lineSpacing);
                    for (int x = 0; x < cell; ++x) {
                        for (int y = 0; y < cell; ++y) expected.setPixel(pixel + QPoint(x, y), qRgb(255, 255, 255));
                    }
                }
            }
        }
    }
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixelColor(x, y).rgb() != expected.pixel(x, y)) {
                qWarning("Unexpected pixel at (%d, %d), origin (%d, %d), cell %d: %08x != %08x",
                    x, y, origin.x(), origin.y(), cell, image.pixelColor(x, y).rgb(), expected.pixel(x, y));
                return false;
            }
        }
    }
    return true;
}

bool checkEditableFont(const QString &path)
{
    const int fontId = QFontDatabase::addApplicationFont(path);
    const auto families = QFontDatabase::applicationFontFamilies(fontId);
    if (families.isEmpty()) return false;

    QFont controls(families.first());
    controls.setPixelSize(15);
    controls.setHintingPreference(QFont::PreferFullHinting);
    controls.setStyleStrategy(QFont::NoAntialias);
    QGuiApplication::setFont(controls);

    const QRawFont raw(path, 20);
    const auto glyphs = raw.glyphIndexesForString(QStringLiteral("AaZz?\\_-"));
    if (glyphs.size() != 8 || glyphs.contains(0) || glyphs[0] == glyphs[1] || glyphs[2] == glyphs[3]) return false;

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"qml(
        import QtQuick
        import QtQuick.Controls.Basic

        ApplicationWindow {
            TextField { objectName: "network"; text: "My-WiFi_2" }
            TextField { objectName: "password"; text: "aB_2"; echoMode: TextInput.Password }
            ComboBox { objectName: "filter"; model: ["All", "Wins", "Losses"] }
            Dialog { objectName: "dialog"; standardButtons: Dialog.Ok | Dialog.Cancel }
        }
    )qml", QUrl());
    const std::unique_ptr<QObject> root(component.createWithInitialProperties({{"font", controls}}));
    if (!root) {
        qWarning() << component.errors();
        return false;
    }
    for (const auto *name : {"network", "password", "filter", "dialog"}) {
        const auto *control = root->findChild<QObject *>(QString::fromLatin1(name));
        if (!control || control->property("font").value<QFont>().family() != families.first()) return false;
    }
    auto *network = root->findChild<QObject *>("network");
    const int end = int(network->property("text").toString().size());
    if (!QMetaObject::invokeMethod(network, "insert", Q_ARG(int, end), Q_ARG(QString, QStringLiteral("aB")))) return false;
    return network->property("text").toString() == "My-WiFi_2aB" &&
        root->findChild<QObject *>("password")->property("text").toString() == "aB_2";
}
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (argc != 3) return 1;
    const qreal scale = QString::fromLocal8Bit(argv[1]).toDouble();
    QQuickWindow window;
    window.setColor(Qt::black);
    window.resize(160, 55);
    PixelText item(window.contentItem());
    item.setPosition(QPointF(3.4, 2.3));
    item.setHeight(30);
    item.setWidth(110);
    item.setPixelSize(19);
    item.setText(QStringLiteral("0:8, —s"));
    window.show();
    QGuiApplication::processEvents();
    if (!qFuzzyCompare(window.effectiveDevicePixelRatio(), scale)) return 2;

    const auto position = [&item, scale](int cell, qreal offset) {
        return QPoint(qRound((item.x() + offset) * scale),
            qRound((item.y() + (item.height() - DISPLAY_GLYPH_HEIGHT * cell / scale) / 2) * scale));
    };
    const int cell = qRound(19 * scale / 10);
    if (!check(window.grabWindow(), position(cell, 0), "0:8, -S", cell)) return 3;

    item.setWidth(48 / scale);
    item.setHorizontalAlignment(Qt::AlignRight);
    const qreal rightOffset = item.width() - (7 * DISPLAY_GLYPH_ADVANCE - 1) / scale;
    if (!check(window.grabWindow(), position(1, rightOffset), "0:8, -S", 1)) return 4;

    item.setWidth(30 / scale);
    if (!check(window.grabWindow(), {}, {}, 1)) return 5;

    item.setHorizontalAlignment(Qt::AlignLeft);
    item.setPixelSize(7);
    item.setText(QStringLiteral("Town Portal"));
    item.setOverflow(PixelText::Wrap);
    const int labelCell = qRound(7 * scale / 10);
    item.setWidth(42 * labelCell / scale);
    item.setHeight(item.implicitHeight());
    const QPoint wrapOrigin(qRound(item.x() * scale), qRound(item.y() * scale + labelCell / 2.0));
    if (!check(window.grabWindow(), wrapOrigin, "TOWN\nPORTAL", labelCell)) return 6;

    item.setLineSpacing(7);
    const int spacing = qRound(7 * scale);
    if (!qFuzzyCompare(item.implicitHeight() * scale, qreal(2 * (DISPLAY_GLYPH_HEIGHT + 1) * labelCell + spacing))) return 9;
    item.setHeight(item.implicitHeight());
    if (!check(window.grabWindow(), wrapOrigin, "TOWN\nPORTAL", labelCell, spacing)) return 10;
    item.setHeight(((2 * DISPLAY_GLYPH_HEIGHT + 1) * labelCell + spacing - 1) / scale);
    if (!check(window.grabWindow(), position(labelCell, 0), "TOWN", labelCell)) return 11;
    item.setLineSpacing(0);
    item.setHeight(item.implicitHeight());

    item.setText(QStringLiteral("Blink Dagger"));
    item.setWidth(48 * labelCell / scale);
    item.setOverflow(PixelText::Elide);
    if (!check(window.grabWindow(), position(labelCell, 0), "BLINK...", labelCell)) return 7;

    const auto launchOption = QStringLiteral("-gamestateintegration");
    item.setOverflow(PixelText::Fit);
    item.setPreserveCase(true);
    item.setPixelSize(16);
    item.setText(launchOption);
    window.resize(320, 55);
    item.setWidth(300);
    item.setHeight(30);
    const int commandCell = qRound(16 * scale / 10);
    if (!check(window.grabWindow(), position(commandCell, 0), launchOption.toLatin1(), commandCell)) return 12;
    item.copyText();
    if (QGuiApplication::clipboard()->text() != launchOption) return 13;

    if (!checkEditableFont(QString::fromLocal8Bit(argv[2]))) return 8;
    return 0;
}
