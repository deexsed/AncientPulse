#include "pixel_text.h"

#include "display_glyphs.h"
#include "lowercase_glyphs.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QImage>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QtMath>
#include <algorithm>

namespace {
char normalize(QChar letter)
{
    if (letter.isSpace()) return ' ';
    const auto code = letter.toUpper().unicode();
    if (code == 0x2212 || code == 0x2013 || code == 0x2014) return '-';
    if (code == 0xb7 || code == 0x2022) return '.';
    if (code == 0xd7) return 'X';
    if (code == 0x2019) return '\'';
    return code >= ' ' && code <= 'Z' ? char(code) : '?';
}

int glyphWidth(qsizetype characters)
{
    return qMax(0, int(characters) * DISPLAY_GLYPH_ADVANCE - 1);
}

int glyphCapacity(qreal physicalWidth, int cell)
{
    return (qFloor(physicalWidth / cell + 0.0001) + 1) / DISPLAY_GLYPH_ADVANCE;
}
}

PixelText::PixelText(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    if (window()) dpr_ = window()->effectiveDevicePixelRatio();
    updateMetrics();
}

void PixelText::setText(const QString &text)
{
    if (text_ == text) return;
    text_ = text;
    updateMetrics();
    emit textChanged();
}

void PixelText::setColor(const QColor &color)
{
    if (color_ == color) return;
    color_ = color;
    update();
    emit colorChanged();
}

void PixelText::setPixelSize(int size)
{
    size = qBound(1, size, 128);
    if (pixelSize_ == size) return;
    pixelSize_ = size;
    updateMetrics();
    emit pixelSizeChanged();
}

void PixelText::setLineSpacing(int spacing)
{
    spacing = qBound(0, spacing, 128);
    if (lineSpacing_ == spacing) return;
    lineSpacing_ = spacing;
    updateMetrics();
    emit lineSpacingChanged();
}

void PixelText::setPreserveCase(bool preserve)
{
    if (preserveCase_ == preserve) return;
    preserveCase_ = preserve;
    update();
    emit preserveCaseChanged();
}

void PixelText::copyText() const
{
    QGuiApplication::clipboard()->setText(text_);
}

void PixelText::setHorizontalAlignment(Qt::Alignment alignment)
{
    if (alignment_ == alignment) return;
    alignment_ = alignment;
    update();
    emit horizontalAlignmentChanged();
}

void PixelText::setOverflow(Overflow overflow)
{
    if (overflow_ == overflow) return;
    overflow_ = overflow;
    updateMetrics();
    emit overflowChanged();
}

void PixelText::itemChange(ItemChange change, const ItemChangeData &data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged) {
        dpr_ = data.realValue;
        updateMetrics();
    } else if (change == ItemSceneChange && data.window) {
        dpr_ = data.window->effectiveDevicePixelRatio();
        updateMetrics();
    }
}

void PixelText::geometryChange(const QRectF &geometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(geometry, oldGeometry);
    if (overflow_ == Wrap && geometry.width() != oldGeometry.width()) updateMetrics();
    else update();
}

int PixelText::cellSize() const
{
    return qMax(1, qRound(pixelSize_ * dpr_ / 10));
}

QStringList PixelText::lines(int columns) const
{
    if (columns < 1 || text_.isEmpty()) return {};
    if (overflow_ == Fit || text_.size() <= columns) return {text_};
    if (overflow_ == Elide) {
        const int dots = qMin(3, columns);
        return {text_.left(columns - dots).trimmed() + QString(dots, '.')};
    }

    QStringList rows;
    auto remaining = QStringView(text_).trimmed();
    while (remaining.size() > columns) {
        const auto space = remaining.left(columns + 1).lastIndexOf(u' ');
        const auto cut = space > 0 ? space : columns;
        rows.append(remaining.left(cut).toString());
        remaining = remaining.sliced(cut).trimmed();
    }
    if (!remaining.isEmpty()) rows.append(remaining.toString());
    return rows;
}

void PixelText::updateMetrics()
{
    const int cell = cellSize();
    setImplicitWidth(glyphWidth(text_.size()) * cell / dpr_);
    const int rowCount = overflow_ == Wrap ? int(lines(glyphCapacity(width() * dpr_, cell)).size()) : 1;
    const int height = rowCount * (DISPLAY_GLYPH_HEIGHT + 1) * cell +
        qMax(0, rowCount - 1) * qRound(lineSpacing_ * dpr_);
    setImplicitHeight(qMax(qreal(pixelSize_), height / dpr_));
    update();
}

QSGNode *PixelText::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    delete oldNode;
    if (text_.isEmpty() || width() <= 0 || height() <= 0) return nullptr;

    int cell = cellSize();
    if (overflow_ == Fit) {
        // Shrink the whole value in whole-pixel steps without dropping digits.
        cell = qMin(cell, qFloor(width() * dpr_ + 0.0001) / glyphWidth(text_.size()));
        cell = qMin(cell, qFloor(height() * dpr_ + 0.0001) / DISPLAY_GLYPH_HEIGHT);
    }
    if (cell < 1) return nullptr;

    const int glyphHeight = DISPLAY_GLYPH_HEIGHT * cell;
    const int stride = glyphHeight + cell + qRound(lineSpacing_ * dpr_);
    const int availableHeight = qFloor(height() * dpr_ + 0.0001);
    if (availableHeight < glyphHeight) return nullptr;
    const int maxRows = 1 + (availableHeight - glyphHeight) / stride;
    const auto rows = lines(glyphCapacity(width() * dpr_, cell)).mid(0, maxRows);
    if (rows.isEmpty()) return nullptr;
    qsizetype longest = 0;
    for (const auto &row : rows) longest = qMax(longest, row.size());
    QImage image(glyphWidth(longest) * cell, int(rows.size() - 1) * stride + glyphHeight,
        QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) return nullptr;
    image.fill(Qt::transparent);
    const auto ink = qPremultiply(color_.rgba());
    const auto alignedX = [this](qreal space) {
        if (alignment_.testFlag(Qt::AlignRight)) return space;
        if (alignment_.testFlag(Qt::AlignHCenter)) return space / 2;
        return qreal(0);
    };
    for (int line = 0; line < rows.size(); ++line) {
        const auto &characters = rows.at(line);
        int start = qRound(alignedX(image.width() - glyphWidth(characters.size()) * cell));
        for (const auto character : characters) {
            const auto code = character.unicode();
            const auto *glyph = preserveCase_ && code >= 'a' && code <= 'z'
                ? lowercaseGlyphs[code - 'a'] : display_glyph(normalize(character));
            for (int row = 0; row < DISPLAY_GLYPH_HEIGHT; ++row) {
                for (int col = 0; col < DISPLAY_GLYPH_WIDTH; ++col) {
                    if (!(glyph[row] & (16 >> col))) continue;
                    for (int y = row * cell; y < (row + 1) * cell; ++y) {
                        auto *pixels = reinterpret_cast<QRgb *>(image.scanLine(line * stride + y));
                        std::fill_n(pixels + start + col * cell, cell, ink);
                    }
                }
            }
            start += DISPLAY_GLYPH_ADVANCE * cell;
        }
    }

    const qreal drawnWidth = image.width() / dpr_;
    const qreal drawnHeight = image.height() / dpr_;
    const qreal left = alignedX(width() - drawnWidth);
    const QPointF origin = mapToScene(QPointF());
    const auto snap = [this](qreal pos, qreal offset) { return qRound((pos + offset) * dpr_) / dpr_ - offset; };
    auto *texture = window()->createTextureFromImage(image);
    if (!texture) return nullptr;
    auto *node = window()->createImageNode();
    node->setTexture(texture);
    node->setOwnsTexture(true);
    node->setFiltering(QSGTexture::Nearest);
    node->setRect(QRectF(snap(left, origin.x()), snap((height() - drawnHeight) / 2, origin.y()), drawnWidth, drawnHeight));
    return node;
}
