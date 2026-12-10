#include "Contours.h"
#include "Math.h"

#include <QHash>

#include <cmath>

namespace Contours {

namespace {

// The triangles of the grid, as indices into z, two per cell; none
// where a corner is NaN.
template<typename F>
void eachTriangle(const Grid &grid, F f)
{
    const qsizetype columns = grid.x.size();
    const qsizetype rows = grid.y.size();
    auto good = [&grid](qsizetype i) { return num::isfinite(grid.z[i]); };
    for (qsizetype r = 0; r + 1 < rows; ++r) {
        for (qsizetype c = 0; c + 1 < columns; ++c) {
            const qsizetype a = r * columns + c;
            const qsizetype b = a + 1;
            const qsizetype d = a + columns;
            const qsizetype e = d + 1;
            if (good(a) && good(b) && good(e))
                f(a, b, e);
            if (good(a) && good(e) && good(d))
                f(a, e, d);
        }
    }
}

QPointF at(const Grid &grid, qsizetype i)
{
    const qsizetype columns = grid.x.size();
    return {grid.x[i % columns], grid.y[i / columns]};
}

// An edge of the grid by its two ends, whichever way round.
quint64 edgeKey(qsizetype a, qsizetype b)
{
    if (a > b)
        std::swap(a, b);
    return (quint64(a) << 32) | quint64(b);
}

} // namespace

QList<QPolygonF> lines(const Grid &grid, double level)
{
    // Each triangle the level crosses gives a segment between two of its
    // edges; segments sharing an edge join.
    struct Segment
    {
        quint64 from;
        quint64 to;
    };
    QList<Segment> segments;
    QHash<quint64, QPointF> crossings;
    QHash<quint64, QList<qsizetype>> byEdge;
    auto above = [&](qsizetype i) { return grid.z[i] >= level; };
    auto cross = [&](qsizetype a, qsizetype b) {
        const quint64 key = edgeKey(a, b);
        if (!crossings.contains(key)) {
            const double t = (level - grid.z[a]) / (grid.z[b] - grid.z[a]);
            const QPointF pa = at(grid, a);
            crossings.insert(key, pa + (at(grid, b) - pa) * t);
        }
        return key;
    };
    eachTriangle(grid, [&](qsizetype a, qsizetype b, qsizetype c) {
        QList<quint64> keys;
        for (auto [p, q] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) {
            if (above(p) != above(q))
                keys.append(cross(p, q));
        }
        if (keys.size() != 2)
            return;
        const qsizetype index = segments.size();
        segments.append({keys[0], keys[1]});
        byEdge[keys[0]].append(index);
        byEdge[keys[1]].append(index);
    });

    QList<bool> used(segments.size(), false);
    QList<QPolygonF> result;
    // From an edge, along unused segments, as far as they go.
    auto walk = [&](quint64 start) {
        QPolygonF line{crossings.value(start)};
        quint64 edge = start;
        for (;;) {
            qsizetype next = -1;
            for (qsizetype s : byEdge.value(edge)) {
                if (!used[s]) {
                    next = s;
                    break;
                }
            }
            if (next < 0)
                break;
            used[next] = true;
            edge = segments[next].from == edge ? segments[next].to : segments[next].from;
            line.append(crossings.value(edge));
        }
        if (line.size() > 1)
            result.append(line);
    };
    // Open lines start at the grid's border or a hole, where an edge has
    // one segment; what is left are closed lines.
    for (auto it = byEdge.cbegin(); it != byEdge.cend(); ++it) {
        if (it->size() == 1 && !used[it->first()])
            walk(it.key());
    }
    for (qsizetype s = 0; s < segments.size(); ++s) {
        if (!used[s])
            walk(segments[s].from);
    }
    return result;
}

QList<QPolygonF> band(const Grid &grid, double low, double high)
{
    struct Corner
    {
        QPointF point;
        double value;
    };
    // Keeps the part of a polygon on one side of a value, as Sutherland
    // and Hodgman clip.
    auto clip = [](const QList<Corner> &polygon, auto inside, double bound) {
        QList<Corner> out;
        for (qsizetype k = 0; k < polygon.size(); ++k) {
            const Corner &p = polygon[k];
            const Corner &q = polygon[(k + 1) % polygon.size()];
            const bool pin = inside(p.value);
            const bool qin = inside(q.value);
            if (pin)
                out.append(p);
            if (pin != qin) {
                const double t = (bound - p.value) / (q.value - p.value);
                out.append({p.point + (q.point - p.point) * t, bound});
            }
        }
        return out;
    };
    QList<QPolygonF> result;
    eachTriangle(grid, [&](qsizetype a, qsizetype b, qsizetype c) {
        const double za = grid.z[a];
        const double zb = grid.z[b];
        const double zc = grid.z[c];
        const double min = std::min({za, zb, zc});
        const double max = std::max({za, zb, zc});
        if (max < low || min >= high)
            return;
        QList<Corner> polygon{{at(grid, a), za}, {at(grid, b), zb}, {at(grid, c), zc}};
        if (min < low)
            polygon = clip(polygon, [low](double v) { return v >= low; }, low);
        if (max >= high && polygon.size() >= 3)
            polygon = clip(polygon, [high](double v) { return v < high; }, high);
        if (polygon.size() < 3)
            return;
        QPolygonF shape;
        for (const Corner &corner : std::as_const(polygon))
            shape.append(corner.point);
        result.append(shape);
    });
    return result;
}

QList<double> levels(double min, double max, int count)
{
    QList<double> result;
    if (!(min < max) || !num::isfinite(min) || !num::isfinite(max))
        return result;
    if (count > 0) {
        for (int k = 1; k <= count; ++k)
            result.append(min + (max - min) * k / (count + 1));
        return result;
    }
    const double rough = (max - min) / 8;
    const double power = num::pow(10.0, num::floor(num::log10(rough)));
    const double normalized = rough / power;
    const double step = (normalized < 1.5 ? 1 : normalized < 3.5 ? 2 : normalized < 7.5 ? 5 : 10) * power;
    for (double v = num::floor(min / step) * step; v <= max; v += step) {
        // Snapped, so 0.30000000000000004 is 0.3.
        const double level = num::round(v / step) * step;
        if (level > min && level < max)
            result.append(level);
    }
    return result;
}

} // namespace Contours
