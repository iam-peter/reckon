#pragma once

#include <QColor>
#include <QFont>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

// MATLAB's colorbar: the colormap from bottom to top, labelled with the
// values it spans.
class ColorBar : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString colormap MEMBER m_colormap NOTIFY changed)
    Q_PROPERTY(qreal minimum MEMBER m_minimum NOTIFY changed)
    Q_PROPERTY(qreal maximum MEMBER m_maximum NOTIFY changed)
    Q_PROPERTY(QColor textColor MEMBER m_textColor NOTIFY changed)
    Q_PROPERTY(QColor borderColor MEMBER m_borderColor NOTIFY changed)
    Q_PROPERTY(QFont font MEMBER m_font NOTIFY changed)

public:
    explicit ColorBar(QQuickItem *parent = nullptr);

    void paint(QPainter *painter) override;

signals:
    void changed();

private:
    // The values labelled, for the bar's height.
    QList<qreal> ticks(qreal *step) const;
    void updateWidth();

    QString m_colormap = QStringLiteral("viridis");
    qreal m_minimum = 0;
    qreal m_maximum = 1;
    QColor m_textColor = Qt::black;
    QColor m_borderColor = Qt::gray;
    QFont m_font;
};
