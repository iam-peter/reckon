#include "SeriesSwatch.h"

#include "PlotStyle.h"
#include "core/Colormap.h"

#include <QLinearGradient>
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
    if (m_kind == u"contour" || m_kind == u"contourf" || m_kind == u"image" || m_kind == u"surface"
        || m_kind == u"mesh") {
        // The colormap across; a contour's lines in it, unless they
        // have a color of their own.
        QLinearGradient gradient(QPointF(1, 0), QPointF(width() - 1, 0));
        for (int k = 0; k <= 8; ++k)
            gradient.setColorAt(k / 8.0, Colormap::at(m_colormap, k / 8.0));
        if (m_kind == u"contour" || m_kind == u"mesh") {
            const QBrush brush = m_color.isValid() && m_color.alpha() > 0 ? QBrush(color) : QBrush(gradient);
            painter->setPen(QPen(brush, 2, PlotStyle::penStyle(m_lineStyle), Qt::FlatCap));
            painter->drawLine(QPointF(1, middle - 3), QPointF(width() - 1, middle - 3));
            painter->drawLine(QPointF(1, middle + 3), QPointF(width() - 1, middle + 3));
        } else {
            painter->setPen(Qt::NoPen);
            painter->setBrush(gradient);
            const qreal side = height() - 3;
            painter->drawRect(QRectF((width() - side * 1.6) / 2, 1.5, side * 1.6, side));
        }
        return;
    }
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
