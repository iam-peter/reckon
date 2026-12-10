#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

// A series' look in the legend: a stretch of its line with its marker.
class SeriesSwatch : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)
    Q_PROPERTY(QString lineStyle MEMBER m_lineStyle NOTIFY changed)
    // In points, like the figure's.
    Q_PROPERTY(qreal lineWidth MEMBER m_lineWidth NOTIFY changed)
    Q_PROPERTY(QString marker MEMBER m_marker NOTIFY changed)
    Q_PROPERTY(qreal markerSize MEMBER m_markerSize NOTIFY changed)
    // Empty for the line's color, "none" for none.
    Q_PROPERTY(QString markerEdge MEMBER m_markerEdge NOTIFY changed)
    Q_PROPERTY(QString markerFace MEMBER m_markerFace NOTIFY changed)
    // What the graph is drawn on, and the color for one that would vanish there.
    Q_PROPERTY(QColor background MEMBER m_background NOTIFY changed)
    Q_PROPERTY(QColor fallback MEMBER m_fallback NOTIFY changed)

public:
    explicit SeriesSwatch(QQuickItem *parent = nullptr);

    void paint(QPainter *painter) override;

signals:
    void changed();

private:
    QColor m_color = Qt::black;
    QString m_lineStyle = QStringLiteral("-");
    qreal m_lineWidth = 1.5;
    QString m_marker;
    qreal m_markerSize = 6;
    QString m_markerEdge;
    QString m_markerFace = QStringLiteral("none");
    QColor m_background = Qt::white;
    QColor m_fallback = Qt::black;
};
