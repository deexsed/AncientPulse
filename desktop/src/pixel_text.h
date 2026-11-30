#pragma once

#include <QColor>
#include <QQuickItem>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

class PixelText : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    Q_PROPERTY(int pixelSize READ pixelSize WRITE setPixelSize NOTIFY pixelSizeChanged)
    Q_PROPERTY(int lineSpacing READ lineSpacing WRITE setLineSpacing NOTIFY lineSpacingChanged)
    Q_PROPERTY(bool preserveCase READ preserveCase WRITE setPreserveCase NOTIFY preserveCaseChanged)
    Q_PROPERTY(Overflow overflow READ overflow WRITE setOverflow NOTIFY overflowChanged)
    Q_PROPERTY(Qt::Alignment horizontalAlignment READ horizontalAlignment WRITE setHorizontalAlignment NOTIFY horizontalAlignmentChanged)

public:
    enum Overflow { Fit, Wrap, Elide };
    Q_ENUM(Overflow)

    explicit PixelText(QQuickItem *parent = nullptr);
    QString text() const { return text_; }
    QColor color() const { return color_; }
    int pixelSize() const { return pixelSize_; }
    int lineSpacing() const { return lineSpacing_; }
    bool preserveCase() const { return preserveCase_; }
    Overflow overflow() const { return overflow_; }
    Qt::Alignment horizontalAlignment() const { return alignment_; }

    void setText(const QString &text);
    void setColor(const QColor &color);
    void setPixelSize(int size);
    void setLineSpacing(int spacing);
    void setPreserveCase(bool preserve);
    void setOverflow(Overflow overflow);
    void setHorizontalAlignment(Qt::Alignment alignment);
    Q_INVOKABLE void copyText() const;

signals:
    void textChanged();
    void colorChanged();
    void pixelSizeChanged();
    void lineSpacingChanged();
    void preserveCaseChanged();
    void overflowChanged();
    void horizontalAlignmentChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &data) override;
    void geometryChange(const QRectF &geometry, const QRectF &oldGeometry) override;
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *) override;

private:
    void updateMetrics();
    int cellSize() const;
    QStringList lines(int columns) const;

    QString text_;
    QColor color_ = Qt::white;
    Qt::Alignment alignment_ = Qt::AlignLeft;
    qreal dpr_ = 1;
    int pixelSize_ = 16;
    int lineSpacing_ = 0;
    bool preserveCase_ = false;
    Overflow overflow_ = Fit;
};
