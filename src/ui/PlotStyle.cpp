#include "PlotStyle.h"

#include <QPainter>
#include <QPolygonF>

#include <cmath>
#include <numbers>

using namespace Qt::StringLiterals;

namespace PlotStyle {

Qt::PenStyle penStyle(const QString &lineStyle)
{
    if (lineStyle == u"-")
        return Qt::SolidLine;
    if (lineStyle == u"--")
        return Qt::DashLine;
    if (lineStyle == u":")
        return Qt::DotLine;
    if (lineStyle == u"-.")
        return Qt::DashDotLine;
    return Qt::NoPen;
}

namespace {

// A star of `points` tips around `center`, the inner corners at `inner`
// of the radius.
QPolygonF star(QPointF center, qreal radius, int points, qreal inner)
{
    QPolygonF polygon;
    for (int i = 0; i < points * 2; ++i) {
        const qreal r = i % 2 == 0 ? radius : radius * inner;
        const qreal angle = -std::numbers::pi / 2 + i * std::numbers::pi / points;
        polygon.append(center + QPointF(std::cos(angle) * r, std::sin(angle) * r));
    }
    return polygon;
}

QPolygonF triangle(QPointF center, qreal radius, qreal angle)
{
    QPolygonF polygon;
    for (int i = 0; i < 3; ++i) {
        const qreal a = angle + i * 2 * std::numbers::pi / 3;
        polygon.append(center + QPointF(std::cos(a) * radius, std::sin(a) * radius));
    }
    return polygon;
}

} // namespace

void drawMarker(QPainter *painter, QPointF c, QChar marker, qreal size, const QColor &edge, const QColor &face)
{
    const qreal r = size / 2;
    painter->setPen(QPen(edge, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(face.isValid() ? QBrush(face) : QBrush(Qt::NoBrush));
    switch (marker.unicode()) {
    case 'o':
        painter->drawEllipse(c, r, r);
        break;
    case '.':
        painter->setPen(Qt::NoPen);
        painter->setBrush(edge);
        painter->drawEllipse(c, qMax<qreal>(1.5, r / 3), qMax<qreal>(1.5, r / 3));
        break;
    case '+':
        painter->drawLine(c - QPointF(r, 0), c + QPointF(r, 0));
        painter->drawLine(c - QPointF(0, r), c + QPointF(0, r));
        break;
    case 'x': {
        const qreal d = r * 0.75;
        painter->drawLine(c + QPointF(-d, -d), c + QPointF(d, d));
        painter->drawLine(c + QPointF(-d, d), c + QPointF(d, -d));
        break;
    }
    case '*': {
        const qreal d = r * 0.7;
        painter->drawLine(c - QPointF(r, 0), c + QPointF(r, 0));
        painter->drawLine(c - QPointF(0, r), c + QPointF(0, r));
        painter->drawLine(c + QPointF(-d, -d), c + QPointF(d, d));
        painter->drawLine(c + QPointF(-d, d), c + QPointF(d, -d));
        break;
    }
    case 's': {
        const qreal d = r * 0.85;
        painter->drawRect(QRectF(c - QPointF(d, d), c + QPointF(d, d)));
        break;
    }
    case 'd':
        painter->drawPolygon(QPolygonF{c + QPointF(0, -r), c + QPointF(r * 0.8, 0), c + QPointF(0, r),
                                       c + QPointF(-r * 0.8, 0)});
        break;
    case '^':
        painter->drawPolygon(triangle(c, r, -std::numbers::pi / 2));
        break;
    case 'v':
        painter->drawPolygon(triangle(c, r, std::numbers::pi / 2));
        break;
    case '>':
        painter->drawPolygon(triangle(c, r, 0));
        break;
    case '<':
        painter->drawPolygon(triangle(c, r, std::numbers::pi));
        break;
    case 'p':
        painter->drawPolygon(star(c, r * 1.1, 5, 0.4));
        break;
    case 'h':
        painter->drawPolygon(star(c, r * 1.1, 6, 0.5));
        break;
    default:
        break;
    }
}

QColor visible(const QColor &color, const QColor &background, const QColor &fallback)
{
    if (!color.isValid())
        return fallback;
    return std::fabs(color.lightnessF() - background.lightnessF()) < 0.12 && color.hslSaturationF() < 0.25
               ? fallback
               : color;
}

qreal niceStep(qreal rough)
{
    if (!(rough > 0) || !std::isfinite(rough))
        return 1;
    const qreal power = std::pow(10.0, std::floor(std::log10(rough)));
    const qreal normalized = rough / power;
    if (normalized < 1.5)
        return power;
    if (normalized < 3.5)
        return 2 * power;
    if (normalized < 7.5)
        return 5 * power;
    return 10 * power;
}

QString tickLabel(qreal value, qreal step)
{
    if (std::fabs(value) < step / 1000)
        return u"0"_s;
    QString label = QString::number(value, 'g', 6);
    label.replace(u"e+"_s, u"e"_s);
    return label;
}

} // namespace PlotStyle
