#pragma once

#include <QColor>
#include <QPointF>
#include <QString>

class QPainter;

// How plotted series look, shared by the graph, its legend and its
// colorbar: MATLAB's line styles and markers, and ticks.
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

// The step nearest `rough` that is 1, 2 or 5 times a power of ten.
qreal niceStep(qreal rough);

// A tick's value, 0 for what is within a thousandth of a step of it.
QString tickLabel(qreal value, qreal step);

} // namespace PlotStyle
