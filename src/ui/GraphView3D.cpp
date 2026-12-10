// GraphView's 3D axes: MATLAB's box of three axes seen from an azimuth
// and an elevation, its grid on the back walls, and lines, markers and
// surfaces in it, drawn back to front.

#include "GraphView.h"

#include "PlotStyle.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Qt::StringLiterals;

namespace {

// Labels about this far apart along an axis, in pixels.
constexpr qreal TickSpacing = 45;
// How near the pointer a point must be to have its values shown.
constexpr qreal HoverReach = 12;

bool drawnIn3D(Axes::Kind kind)
{
    return kind == Axes::Kind::Line || kind == Axes::Kind::Scatter || kind == Axes::Kind::Surface
           || kind == Axes::Kind::Mesh;
}

// A patch, a stretch of line or a marker, at its distance from the viewer.
struct Piece
{
    double depth = 0;
    QPolygonF polygon;
    bool closed = false;
    QBrush brush = Qt::NoBrush;
    QPen pen = Qt::NoPen;
    QChar marker;
    qreal size = 0;
    QColor edge;
    QColor face;
};

QColor average(const QList<QColor> &colors)
{
    float r = 0, g = 0, b = 0, a = 0;
    for (const QColor &color : colors) {
        r += color.redF();
        g += color.greenF();
        b += color.blueF();
        a += color.alphaF();
    }
    const float n = float(colors.size());
    return QColor::fromRgbF(r / n, g / n, b / n, a / n);
}

} // namespace

void GraphView::Projection::toBox(const double data[3], double box[3]) const
{
    for (int a = 0; a < 3; ++a)
        box[a] = ((data[a] - low[a]) / span[a] - 0.5) * size[a];
}

QPointF GraphView::Projection::toPixel(const double box[3], double *depth) const
{
    double screen[3];
    for (int r = 0; r < 3; ++r)
        screen[r] = rows[r][0] * box[0] + rows[r][1] * box[1] + rows[r][2] * box[2];
    if (depth)
        *depth = screen[2];
    return center + QPointF(screen[0] * scale, -screen[1] * scale);
}

QPointF GraphView::Projection::dataToPixel(double x, double y, double z, double *depth) const
{
    const double data[3] = {x, y, z};
    double box[3];
    toBox(data, box);
    return toPixel(box, depth);
}

GraphView::Projection GraphView::projection() const
{
    Projection view;
    // MATLAB's viewmtx: across, up and towards the viewer.
    const double az = qDegreesToRadians(m_azimuth);
    const double el = qDegreesToRadians(m_elevation);
    const double rows[3][3] = {
        {std::cos(az), std::sin(az), 0},
        {-std::sin(el) * std::sin(az), std::sin(el) * std::cos(az), std::cos(el)},
        {std::cos(el) * std::sin(az), -std::cos(el) * std::cos(az), std::sin(el)},
    };
    std::copy(&rows[0][0], &rows[0][0] + 9, &view.rows[0][0]);
    const double low[3] = {m_xMin, m_yMin, m_zMin};
    const double high[3] = {m_xMax, m_yMax, m_zMax};
    double widest = 0;
    for (int a = 0; a < 3; ++a) {
        view.low[a] = low[a];
        view.span[a] = high[a] > low[a] ? high[a] - low[a] : 1;
        widest = std::max(widest, view.span[a]);
    }
    // A cube, or a unit as long along every axis.
    const bool equal = m_axes && m_axes->equal();
    for (int a = 0; a < 3; ++a)
        view.size[a] = equal ? view.span[a] / widest : 1;

    // The box's corners fill the item, leaving room for the labels.
    qreal minX = qInf(), maxX = -qInf(), minY = qInf(), maxY = -qInf();
    for (int k = 0; k < 8; ++k) {
        const double box[3] = {(k & 1 ? 0.5 : -0.5) * view.size[0], (k & 2 ? 0.5 : -0.5) * view.size[1],
                               (k & 4 ? 0.5 : -0.5) * view.size[2]};
        double screen[2];
        for (int r = 0; r < 2; ++r)
            screen[r] = rows[r][0] * box[0] + rows[r][1] * box[1] + rows[r][2] * box[2];
        minX = std::min(minX, screen[0]);
        maxX = std::max(maxX, screen[0]);
        minY = std::min(minY, screen[1]);
        maxY = std::max(maxY, screen[1]);
    }
    // The labels go below and to the sides, z's on the left.
    const QFontMetricsF metrics(m_font);
    const qreal h = metrics.height();
    const QRectF room = QRectF(QPointF(std::min(h * 3.4, width() * 0.25), std::min(h * 0.6, height() * 0.1)),
                               QPointF(width() - std::min(h * 2.2, width() * 0.15),
                                       height() - std::min(h * 2.6, height() * 0.25)));
    const qreal across = std::max<qreal>(room.width(), 10);
    const qreal up = std::max<qreal>(room.height(), 10);
    view.scale = std::min(across / std::max(maxX - minX, 1e-9), up / std::max(maxY - minY, 1e-9)) * m_zoom3D;
    view.center = room.center() - QPointF((minX + maxX) / 2 * view.scale, -(minY + maxY) / 2 * view.scale);
    return view;
}

// Each axis out to the ticks around the data, or to its limits.
void GraphView::fit3D()
{
    double low[3] = {qInf(), qInf(), qInf()};
    double high[3] = {-qInf(), -qInf(), -qInf()};
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible || !curve.data || !drawnIn3D(curve.kind))
            continue;
        for (qsizetype k = 0; k < curve.points.size(); ++k) {
            const double point[3] = {curve.points[k].x(), curve.points[k].y(), curve.zs.value(k, 0)};
            if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2]))
                continue;
            for (int a = 0; a < 3; ++a) {
                low[a] = std::min(low[a], point[a]);
                high[a] = std::max(high[a], point[a]);
            }
        }
    }
    const QList<double> limits = m_axes ? m_axes->limits() : QList<double>(4, None);
    const QList<double> zLimits = m_axes ? m_axes->zLimits() : QList<double>(2, None);
    const double fixed[3][2] = {{limits[0], limits[1]}, {limits[2], limits[3]}, {zLimits[0], zLimits[1]}};
    const bool tight = m_axes && m_axes->tight();
    double result[3][2];
    for (int a = 0; a < 3; ++a) {
        double lo = low[a] <= high[a] ? low[a] : 0;
        double hi = low[a] <= high[a] ? high[a] : 1;
        lo = std::isfinite(fixed[a][0]) ? fixed[a][0] : lo;
        hi = std::isfinite(fixed[a][1]) ? fixed[a][1] : hi;
        if (!(hi > lo)) {
            if (!std::isfinite(fixed[a][0]))
                lo = hi - 1;
            else
                hi = lo + 1;
        }
        if (!tight) {
            const qreal step = PlotStyle::niceStep((hi - lo) / 5);
            if (!std::isfinite(fixed[a][0]))
                lo = std::floor(lo / step + 1e-9) * step;
            if (!std::isfinite(fixed[a][1]))
                hi = std::ceil(hi / step - 1e-9) * step;
        }
        result[a][0] = lo;
        result[a][1] = hi;
    }
    m_zMin = result[2][0];
    m_zMax = result[2][1];
    applyRange(result[0][0], result[0][1], result[1][0], result[1][1]);
    emit rangeChanged();
    update();
}

void GraphView::paint3D(QPainter *painter)
{
    const Projection view = projection();
    paintAxes3D(painter, view);

    const double low[3] = {m_xMin, m_yMin, m_zMin};
    const double high[3] = {m_xMax, m_yMax, m_zMax};
    // Inside the box, give or take rounding.
    auto inside = [&](double x, double y, double z) {
        const double point[3] = {x, y, z};
        for (int a = 0; a < 3; ++a) {
            const double slack = (high[a] - low[a]) * 1e-9;
            if (!(point[a] >= low[a] - slack && point[a] <= high[a] + slack))
                return false;
        }
        return true;
    };

    std::vector<Piece> pieces;
    bool surfaces = false;
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible || !curve.data || !drawnIn3D(curve.kind))
            continue;
        const qsizetype n = curve.points.size();
        QList<QPointF> pixels(n);
        QList<double> depths(n);
        QList<bool> good(n);
        for (qsizetype k = 0; k < n; ++k) {
            const double z = curve.zs.value(k, 0);
            good[k] = inside(curve.points[k].x(), curve.points[k].y(), z);
            if (good[k])
                pixels[k] = view.dataToPixel(curve.points[k].x(), curve.points[k].y(), z, &depths[k]);
        }
        const QColor color = ink(curve.color);

        if (curve.kind == Axes::Kind::Surface || curve.kind == Axes::Kind::Mesh) {
            surfaces = true;
            const qsizetype columns = curve.columns;
            if (columns < 2)
                continue;
            const qsizetype rows = n / columns;
            for (qsizetype r = 0; r + 1 < rows; ++r) {
                for (qsizetype c = 0; c + 1 < columns; ++c) {
                    const qsizetype corners[4] = {r * columns + c, r * columns + c + 1, (r + 1) * columns + c + 1,
                                                  (r + 1) * columns + c};
                    if (!good[corners[0]] || !good[corners[1]] || !good[corners[2]] || !good[corners[3]])
                        continue;
                    Piece piece;
                    piece.closed = true;
                    QList<QColor> cornerColors;
                    for (qsizetype i : corners) {
                        piece.polygon.append(pixels[i]);
                        piece.depth += depths[i] / 4;
                        cornerColors.append(curve.vertexColors.value(i));
                    }
                    // flat: a patch takes its first corner's color, as in
                    // MATLAB; interp: here the blend of its corners.
                    QColor face;
                    if (curve.faceMode == u"flat")
                        face = cornerColors[0];
                    else if (curve.faceMode == u"interp")
                        face = average(cornerColors);
                    else if (curve.faceMode == u"background")
                        face = m_backgroundColor;
                    else if (curve.faceMode != u"none")
                        face = QColor::fromString(curve.faceMode);
                    if (face.isValid())
                        face.setAlphaF(face.alphaF() * float(curve.faceAlpha));
                    QColor edge;
                    if (curve.edgeMode.isEmpty())
                        edge = Qt::black;
                    else if (curve.edgeMode == u"flat")
                        edge = cornerColors[0];
                    else if (curve.edgeMode == u"interp")
                        edge = average(cornerColors);
                    else if (curve.edgeMode != u"none")
                        edge = QColor::fromString(curve.edgeMode);
                    if (face.isValid())
                        piece.brush = face;
                    if (edge.isValid()) {
                        piece.pen = QPen(edge, std::max<qreal>(curve.width, 0.7));
                    } else if (face.isValid() && face.alpha() == 255) {
                        // The patch's own color over the seams between patches.
                        piece.pen = QPen(face, 1);
                    }
                    pieces.push_back(piece);
                }
            }
            continue;
        }

        // Lines and markers; series without z lie in the x-y plane.
        if (curve.kind == Axes::Kind::Line && curve.pen != Qt::NoPen) {
            const bool dashed = curve.pen != Qt::SolidLine;
            const QPen pen(color, curve.width, curve.pen, dashed ? Qt::FlatCap : Qt::RoundCap, Qt::RoundJoin);
            for (qsizetype k = 1; k < n; ++k) {
                if (!good[k - 1] || !good[k])
                    continue;
                Piece piece;
                piece.polygon = {pixels[k - 1], pixels[k]};
                piece.depth = (depths[k - 1] + depths[k]) / 2;
                piece.pen = pen;
                pieces.push_back(piece);
            }
        }
        if (!curve.marker.isNull()) {
            for (qsizetype k = 0; k < n; ++k) {
                if (!good[k])
                    continue;
                const QColor own = k < curve.colors.size() ? curve.colors[k] : color;
                Piece piece;
                piece.depth = depths[k];
                piece.polygon = {pixels[k]};
                piece.marker = curve.marker;
                piece.size = k < curve.sizes.size() ? curve.sizes[k] : curve.markerSize;
                piece.edge = curve.markerEdge.isValid() ? curve.markerEdge : own;
                piece.face = curve.markerFill ? own : curve.markerFace;
                pieces.push_back(piece);
            }
        }
    }

    // Back to front, so what is nearer covers what is behind it. Lines
    // alone keep their order, which joins their dashes.
    if (surfaces) {
        std::stable_sort(pieces.begin(), pieces.end(),
                         [](const Piece &a, const Piece &b) { return a.depth < b.depth; });
    }
    for (const Piece &piece : pieces) {
        if (!piece.marker.isNull()) {
            PlotStyle::drawMarker(painter, piece.polygon.first(), piece.marker, piece.size, piece.edge, piece.face);
            continue;
        }
        painter->setPen(piece.pen);
        painter->setBrush(piece.brush);
        if (piece.closed)
            painter->drawPolygon(piece.polygon);
        else
            painter->drawPolyline(piece.polygon);
    }
}

// The grid on the three walls at the back, the three axes along the
// edges in front and below, and their ticks and labels.
void GraphView::paintAxes3D(QPainter *painter, const Projection &view)
{
    const QFontMetricsF metrics(m_font);
    // The far side of each axis, -1 for its low end or 1 for its high end.
    int back[3];
    for (int a = 0; a < 3; ++a)
        back[a] = view.rows[2][a] > 0 ? -1 : 1;
    auto corner = [&view](double sx, double sy, double sz) {
        const double box[3] = {sx * view.size[0] / 2, sy * view.size[1] / 2, sz * view.size[2] / 2};
        return view.toPixel(box);
    };
    // Where on an axis a value is, from -1 to 1.
    auto unit = [&view](int a, double value) { return ((value - view.low[a]) / view.span[a] - 0.5) * 2; };

    // The edges the axes are drawn along: x and y in front of the floor,
    // z up the corner furthest left.
    QPointF from[3];
    QPointF to[3];
    from[0] = corner(-1, -back[1], back[2]);
    to[0] = corner(1, -back[1], back[2]);
    from[1] = corner(-back[0], -1, back[2]);
    to[1] = corner(-back[0], 1, back[2]);
    int zx = -1;
    int zy = -1;
    qreal leftmost = qInf();
    for (int sx : {-1, 1}) {
        for (int sy : {-1, 1}) {
            const qreal x = corner(sx, sy, 0).x();
            if (x < leftmost - 0.5) {
                leftmost = x;
                zx = sx;
                zy = sy;
            }
        }
    }
    from[2] = corner(zx, zy, -1);
    to[2] = corner(zx, zy, 1);

    // The ticks: a script's for x and y, or round values about
    // TickSpacing apart along each edge.
    const double high[3] = {m_xMax, m_yMax, m_zMax};
    QList<double> ticks[3];
    qreal steps[3];
    QStringList labels[3];
    for (int a = 0; a < 3; ++a) {
        const qreal length = QLineF(from[a], to[a]).length();
        const QList<double> given = a < 2 && m_axes ? m_axes->ticks(a) : QList<double>();
        const QStringList givenLabels = a < 2 && m_axes ? m_axes->tickLabels(a) : QStringList();
        const double slack = view.span[a] * 1e-9;
        steps[a] = PlotStyle::niceStep(view.span[a] * TickSpacing / std::max<qreal>(length, 1));
        if (!given.isEmpty()) {
            for (qsizetype k = 0; k < given.size(); ++k) {
                if (given[k] >= view.low[a] - slack && given[k] <= high[a] + slack) {
                    ticks[a].append(given[k]);
                    if (!givenLabels.isEmpty())
                        labels[a].append(givenLabels.value(k % givenLabels.size()));
                }
            }
        } else {
            for (qreal k = std::ceil((view.low[a] - slack) / steps[a]); k * steps[a] <= high[a] + slack; ++k) {
                ticks[a].append(k * steps[a]);
                if (ticks[a].size() > 200)
                    break;
            }
            labels[a] = givenLabels.mid(0, ticks[a].size());
        }
    }

    // The walls at the back: their edges, and the grid across them.
    painter->setBrush(Qt::NoBrush);
    for (int a = 0; a < 3; ++a) {
        const int b = (a + 1) % 3;
        const int c = (a + 2) % 3;
        auto at = [&](double ua, double ub, double uc) {
            double s[3];
            s[a] = ua;
            s[b] = ub;
            s[c] = uc;
            return corner(s[0], s[1], s[2]);
        };
        if (m_showGrid) {
            painter->setPen(QPen(m_gridColor, 1));
            for (double t : std::as_const(ticks[b]))
                painter->drawLine(at(back[a], unit(b, t), -1), at(back[a], unit(b, t), 1));
            for (double t : std::as_const(ticks[c]))
                painter->drawLine(at(back[a], -1, unit(c, t)), at(back[a], 1, unit(c, t)));
        }
        painter->setPen(QPen(m_gridColor.darker(115), 1));
        painter->drawPolygon(QPolygonF{at(back[a], -1, -1), at(back[a], 1, -1), at(back[a], 1, 1), at(back[a], -1, 1)});
    }

    const QPointF middle = corner(0, 0, 0);
    const QString titles[3] = {m_axes ? m_axes->xLabel() : QString(), m_axes ? m_axes->yLabel() : QString(),
                               m_axes ? m_axes->zLabel() : QString()};
    for (int a = 0; a < 3; ++a) {
        painter->setPen(QPen(m_axisColor, 1.2));
        painter->drawLine(from[a], to[a]);
        const qreal length = QLineF(from[a], to[a]).length();
        // Seen end on, an axis has no room for labels.
        if (length < 30)
            continue;
        // Outwards from the box, square to the screen for z.
        QPointF out = (from[a] + to[a]) / 2 - middle;
        if (a == 2)
            out = QPointF(-1, 0);
        const qreal outLength = std::hypot(out.x(), out.y());
        out = outLength > 1e-9 ? out / outLength : QPointF(0, 1);
        painter->setPen(m_textColor);
        qreal widest = 0;
        for (qsizetype k = 0; k < ticks[a].size(); ++k) {
            const QString text = k < labels[a].size() ? labels[a][k] : PlotStyle::tickLabel(ticks[a][k], steps[a]);
            const qreal w = metrics.horizontalAdvance(text);
            widest = std::max(widest, w);
            const qreal t = (ticks[a][k] - view.low[a]) / view.span[a];
            const QPointF point = from[a] + (to[a] - from[a]) * t;
            const QPointF center = point + out * (metrics.height() * 0.5 + std::fabs(out.x()) * w / 2
                                                  + std::fabs(out.y()) * metrics.height() / 2);
            painter->drawText(QRectF(center.x() - w / 2 - 2, center.y() - metrics.height() / 2, w + 4,
                                     metrics.height()),
                              Qt::AlignCenter, text);
        }
        if (titles[a].isEmpty())
            continue;
        // The axis' own label beyond its ticks; z's read upwards.
        const QPointF center = (from[a] + to[a]) / 2
                               + out * (metrics.height() * 1.4 + std::fabs(out.x()) * widest
                                        + std::fabs(out.y()) * metrics.height());
        painter->save();
        painter->translate(center);
        if (a == 2)
            painter->rotate(-90);
        const qreal w = metrics.horizontalAdvance(titles[a]);
        painter->drawText(QRectF(-w / 2 - 2, -metrics.height() / 2, w + 4, metrics.height()), Qt::AlignCenter,
                          titles[a]);
        painter->restore();
    }
}

// The point nearest the pointer, with its x, y and z.
void GraphView::paintHover3D(QPainter *painter)
{
    const Projection view = projection();
    qreal best = HoverReach * HoverReach;
    QPointF bestPixel;
    double bestPoint[3] = {0, 0, 0};
    QColor bestColor;
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible || !curve.data || !drawnIn3D(curve.kind))
            continue;
        for (qsizetype k = 0; k < curve.points.size(); ++k) {
            const double z = curve.zs.value(k, 0);
            const QPointF pixel = view.dataToPixel(curve.points[k].x(), curve.points[k].y(), z);
            const QPointF d = pixel - m_hoverPos;
            const qreal distance = d.x() * d.x() + d.y() * d.y();
            if (std::isfinite(distance) && distance < best) {
                best = distance;
                bestPixel = pixel;
                bestPoint[0] = curve.points[k].x();
                bestPoint[1] = curve.points[k].y();
                bestPoint[2] = z;
                bestColor = curve.kind == Axes::Kind::Surface || curve.kind == Axes::Kind::Mesh
                                ? curve.vertexColors.value(k)
                                : ink(curve.color);
            }
        }
    }
    if (!bestColor.isValid())
        return;
    painter->setPen(QPen(m_backgroundColor, 2));
    painter->setBrush(bestColor);
    painter->drawEllipse(bestPixel, 4, 4);
    auto number = [](double v) { return QString::number(v, 'g', 6); };
    const QString text = u"(%1, %2, %3)"_s.arg(number(bestPoint[0]), number(bestPoint[1]), number(bestPoint[2]));
    const QFontMetricsF metrics(m_font);
    QRectF box(0, 0, metrics.horizontalAdvance(text) + 16, metrics.height() + 10);
    box.moveTopLeft(m_hoverPos + QPointF(14, 14));
    if (box.right() > width())
        box.moveRight(m_hoverPos.x() - 14);
    if (box.bottom() > height())
        box.moveBottom(m_hoverPos.y() - 14);
    QColor fill = m_backgroundColor;
    fill.setAlpha(230);
    painter->setPen(QPen(m_gridColor, 1));
    painter->setBrush(fill);
    painter->drawRoundedRect(box, 4, 4);
    painter->setPen(m_textColor);
    painter->drawText(box, Qt::AlignCenter, text);
}
