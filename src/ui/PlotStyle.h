#pragma once

#include <QColor>
#include <QPointF>
#include <QString>

class QPainter;

// How plotted series look, shared by the graph and its legend: MATLAB's
// line styles and markers.
namespace PlotStyle {

// "-", "--", ":" or "-."; anything else draws no line.
Qt::PenStyle penStyle(const QString &lineStyle);

// One of o + * . x s d ^ v < > p h, `size` across, in pixels. An invalid
// `face` leaves it hollow.
void drawMarker(QPainter *painter, QPointF center, QChar marker, qreal size, const QColor &edge,
                const QColor &face);

// `color`, or `fallback` where it would vanish against `background`,
// such as black on a dark graph.
QColor visible(const QColor &color, const QColor &background, const QColor &fallback);

} // namespace PlotStyle
