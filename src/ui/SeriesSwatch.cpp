#include "SeriesSwatch.h"

#include "PlotStyle.h"

#include <QPainter>

SeriesSwatch::SeriesSwatch(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    setImplicitSize(28, 14);
    connect(this, &SeriesSwatch::changed, this, [this] { update(); });
}

void SeriesSwatch::paint(QPainter *painter)
{
    const QColor color = PlotStyle::visible(m_color, m_background, m_fallback);
    const qreal middle = height() / 2;
    if (m_kind == u"bar" || m_kind == u"area") {
        QColor face = color;
        face.setAlphaF(float(m_faceAlpha));
        const QColor edge = m_edgeColor.isEmpty() ? color.darker(140)
                            : m_edgeColor == u"none" ? QColor(Qt::transparent)
                                                     : QColor::fromString(m_edgeColor);
        painter->setPen(edge.alpha() == 0 ? QPen(Qt::NoPen) : QPen(edge, 1));
        painter->setBrush(face);
        const qreal side = height() - 3;
        painter->drawRect(QRectF((width() - side * 1.6) / 2, 1.5, side * 1.6, side));
        return;
    }
    const Qt::PenStyle style = PlotStyle::penStyle(m_lineStyle);
    if (style != Qt::NoPen && m_kind != u"scatter") {
        painter->setPen(QPen(color, qMin<qreal>(m_lineWidth * 4 / 3, height() / 2), style, Qt::FlatCap));
        painter->drawLine(QPointF(1, middle), QPointF(width() - 1, middle));
    }
    if (!m_marker.isEmpty()) {
        const QColor edge = m_markerEdge.isEmpty() ? color
                            : m_markerEdge == u"none" ? QColor(Qt::transparent)
                                                      : QColor::fromString(m_markerEdge);
        const QColor face = m_markerFace == u"none"   ? QColor()
                            : m_markerFace == u"fill" ? color
                                                      : QColor::fromString(m_markerFace);
        PlotStyle::drawMarker(painter, QPointF(width() / 2, middle), m_marker[0],
                              qMin<qreal>(m_markerSize * 4 / 3, height() - 2), edge, face);
    }
}
