#include "GraphView.h"

#include "PlotStyle.h"
#include "core/Calculator.h"
#include "core/Colormap.h"
#include "core/Contours.h"
#include "core/Environment.h"

#include <QFontMetricsF>
#include <QHoverEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QBitmap>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QSaveFile>
#include <QUrl>
#include <QtMath>
#include <QWheelEvent>

#include <functional>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

using namespace Qt::StringLiterals;

namespace {

using PlotStyle::niceStep;
using PlotStyle::tickLabel;

// Ticks are about this far apart, in pixels.
constexpr qreal XTickSpacing = 70;
constexpr qreal YTickSpacing = 50;
// The points an expression is sampled at to find its extent, and the
// markers along a curve of an expression.
constexpr int FitSamples = 200;
constexpr int CurveMarkers = 25;
// How near the pointer a point of data must be to have its values shown.
constexpr qreal HoverReach = 12;

// Powers of ten as numbers while short, 1e5 and 1e-4 beyond.
QString decadeLabel(qreal value)
{
    const int exponent = int(std::lround(std::log10(value)));
    if (exponent < -3 || exponent > 4)
        return u"1e%1"_s.arg(exponent);
    return QString::number(std::pow(10.0, exponent), 'g', 6);
}

struct Ticks
{
    QList<qreal> major;
    // Finer grid lines without labels: 2 to 9 times each power of ten.
    QList<qreal> minor;
    qreal step = 1;
    bool decades = false;
    // A script's own labels, one per major tick.
    QStringList labels;
};

// Every `step` units, or on a log axis spanning a decade or more, every
// few powers of ten.
Ticks ticksFor(bool log, qreal min, qreal max, qreal pixels, qreal spacing)
{
    Ticks ticks;
    if (!(pixels > 0) || !(max > min))
        return ticks;
    if (log) {
        const qreal t0 = std::log10(min);
        const qreal t1 = std::log10(max);
        if (t1 - t0 >= 1) {
            ticks.decades = true;
            ticks.step = std::max<qreal>(1, std::ceil((t1 - t0) / pixels * spacing));
            for (qreal k = std::ceil(t0 / ticks.step) * ticks.step; k <= t1 + 1e-9; k += ticks.step)
                ticks.major.append(std::pow(10.0, k));
            if (ticks.step == 1 && pixels / (t1 - t0) >= 80) {
                for (qreal k = std::floor(t0); k <= t1; ++k) {
                    for (int m = 2; m <= 9; ++m) {
                        const qreal value = m * std::pow(10.0, k);
                        if (value >= min && value <= max)
                            ticks.minor.append(value);
                    }
                }
            }
            return ticks;
        }
    }
    ticks.step = niceStep((max - min) / pixels * spacing);
    const qint64 first = qint64(std::ceil(min / ticks.step));
    for (qint64 i = first; i * ticks.step <= max && i - first < 10000; ++i)
        ticks.major.append(i * ticks.step);
    return ticks;
}

// The ticks a script set, those in view with their labels, or else the
// view's own.
Ticks ticksIn(const Axes *axes, int axis, bool log, qreal min, qreal max, qreal pixels, qreal spacing)
{
    if (!axes || axes->ticks(axis).isEmpty()) {
        Ticks ticks = ticksFor(log, min, max, pixels, spacing);
        // Labels alone go to the view's ticks in turn, as in MATLAB.
        if (axes)
            ticks.labels = axes->tickLabels(axis).mid(0, ticks.major.size());
        return ticks;
    }
    Ticks ticks;
    const QList<double> &given = axes->ticks(axis);
    const QStringList &labels = axes->tickLabels(axis);
    const qreal slack = (max - min) * 1e-9;
    for (qsizetype k = 0; k < given.size(); ++k) {
        if (given[k] >= min - slack && given[k] <= max + slack) {
            ticks.major.append(given[k]);
            if (!labels.isEmpty())
                ticks.labels.append(labels.value(k % labels.size()));
        }
    }
    ticks.step = given.size() > 1 ? given[1] - given[0] : 1;
    for (qsizetype k = 2; k < given.size(); ++k)
        ticks.step = std::min<qreal>(ticks.step, given[k] - given[k - 1]);
    return ticks;
}

// An axis' range around [lo, hi], in the axis' own units: given limits
// stay, the rest go out to the next tick unless tight. Logarithmic axes
// work in decades.
std::pair<qreal, qreal> span(bool log, qreal lo, qreal hi, qreal fixedLo, qreal fixedHi, bool tight, qreal pixels,
                             qreal spacing)
{
    auto t = [log](qreal v) { return log ? std::log10(v) : v; };
    auto u = [log](qreal v) { return log ? std::pow(10.0, v) : v; };
    if (!(lo <= hi)) {
        lo = log ? 1 : 0;
        hi = log ? 10 : 1;
    }
    qreal a = t(std::isnan(fixedLo) ? lo : fixedLo);
    qreal b = t(std::isnan(fixedHi) ? hi : fixedHi);
    if (!(b > a)) {
        if (std::isnan(fixedLo) && std::isnan(fixedHi)) {
            a -= 1;
            b += 1;
        } else if (std::isnan(fixedLo)) {
            a = b - 1;
        } else {
            b = a + 1;
        }
    }
    if (!tight) {
        if (log && b - a >= 1) {
            if (std::isnan(fixedLo))
                a = std::floor(a + 1e-9);
            if (std::isnan(fixedHi))
                b = std::ceil(b - 1e-9);
        } else {
            const qreal low = u(a);
            const qreal high = u(b);
            const qreal step = niceStep((high - low) / (pixels > 0 ? pixels : 5 * spacing) * spacing);
            const qreal paddedLow = std::floor(low / step + 1e-9) * step;
            const qreal paddedHigh = std::ceil(high / step - 1e-9) * step;
            if (std::isnan(fixedLo) && (!log || paddedLow > 0))
                a = t(paddedLow);
            if (std::isnan(fixedHi))
                b = t(paddedHigh);
        }
    }
    return {u(a), u(b)};
}

} // namespace

GraphView::GraphView(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton);
    setAcceptHoverEvents(true);
    setAntialiasing(true);
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
    connect(this, &GraphView::styleChanged, this, [this] { update(); });
}

void GraphView::setCalculator(Calculator *calculator)
{
    if (m_calculator == calculator)
        return;
    if (m_calculator)
        disconnect(m_calculator, nullptr, this, nullptr);
    m_calculator = calculator;
    if (m_calculator) {
        connect(m_calculator, &Calculator::evaluated, this, &GraphView::refresh);
        connect(m_calculator, &Calculator::angleUnitChanged, this, &GraphView::refresh);
    }
    emit calculatorChanged();
    compile();
    if (m_axes)
        scheduleSync();
}

void GraphView::setCurves(const QVariantList &curves)
{
    if (m_curves == curves)
        return;
    m_curves = curves;
    emit curvesChanged();
    compile();
}

void GraphView::setAxes(Axes *axes)
{
    if (m_axes == axes)
        return;
    if (m_axes)
        disconnect(m_axes, nullptr, this, nullptr);
    m_axes = axes;
    if (m_axes)
        connect(m_axes, &Axes::changed, this, &GraphView::scheduleSync);
    emit axesChanged();
    scheduleSync();
}

void GraphView::setSeriesColors(const QList<QColor> &colors)
{
    if (m_seriesColors == colors)
        return;
    m_seriesColors = colors;
    emit seriesColorsChanged();
    compile();
}

// A script changes the axes a command at a time; the graph follows
// once it is done.
void GraphView::scheduleSync()
{
    if (m_syncQueued)
        return;
    m_syncQueued = true;
    QMetaObject::invokeMethod(this, [this] {
        m_syncQueued = false;
        syncAxes();
    }, Qt::QueuedConnection);
}

void GraphView::syncAxes()
{
    const bool wasFitting = m_fitting;
    m_fitting = fitting();
    const bool xLog = m_axes && m_axes->xLog() && !m_axes->polar();
    const bool yLog = m_axes && m_axes->yLog() && !m_axes->polar();
    const bool polar = m_axes && m_axes->polar();
    const bool threeD = m_axes && m_axes->threeD() && !polar;
    const bool yReverse = m_axes && m_axes->yReverse() && !polar && !threeD;
    const bool scalesChanged = xLog != m_xLog || yLog != m_yLog || polar != m_polar || yReverse != m_yReverse
                               || threeD != m_threeD;
    m_yReverse = yReverse;
    m_threeD = threeD;
    if (m_axes) {
        m_azimuth = m_axes->azimuth();
        m_elevation = m_axes->elevation();
    }
    m_zoom3D = 1;
    m_xLog = xLog;
    m_yLog = yLog;
    m_polar = polar;
    compile();
    if (m_fitting) {
        m_userView = false;
        fit();
    } else if (wasFitting) {
        resetView();
    }
    if (scalesChanged)
        emit rangeChanged();
}

bool GraphView::fitting() const
{
    return m_axes && m_axes->fitted();
}

void GraphView::sampleParameter(Curve &curve, const CurveShape &shape, const QVariantMap &map)
{
    curve.data = true;
    if (!m_calculator)
        return;
    Environment &env = m_calculator->environment();
    try {
        QList<ExprPtr> parts;
        for (const QString &part : shape.parts)
            parts.append(parseExpression(part, env.callPredicate()));
        // The ends, as expressions: 2pi, or 4 pi for two turns.
        auto bound = [&](const QString &key, Number fallback) {
            const QString text = map.value(key).toString().trimmed();
            if (text.isEmpty())
                return fallback;
            const Number value = env.evaluateWith(parseExpression(text, env.callPredicate()), {}).number();
            if (!num::isfinite(value))
                throw CalcError{u"The range of %1 needs finite ends"_s.arg(shape.parameters.first()), 0};
            return value;
        };
        const Number from = bound(u"from"_s, 0);
        const Number to = bound(u"to"_s, env.fromRadians(2 * num::pi()));
        if (!(to > from))
            throw CalcError{u"%1 needs to go from less to more"_s.arg(shape.parameters.first()), 0};
        curve.parts = parts;
        curve.partTexts = shape.parts;
        curve.parameters = shape.parameters;
        curve.parameterFrom = num::toDouble(from);
        curve.parameterTo = num::toDouble(to);
        constexpr int Samples = 2000;
        curve.points.reserve(Samples + 1);
        // Points on a screen need no 50 digits.
        num::Approximate fast;
        for (int i = 0; i <= Samples; ++i) {
            const Number t = from + (to - from) * i / Samples;
            QHash<QString, Value> frame;
            for (const QString &name : shape.parameters) {
                if (name != u"r"_s)
                    frame.insert(name, t);
            }
            auto at = [&](const ExprPtr &expr) -> qreal {
                try {
                    return num::toDouble(env.evaluateWith(expr, frame).number());
                } catch (const CalcError &) {
                    return std::nan("");
                }
            };
            if (shape.kind == CurveShape::Parametric) {
                curve.points.append({at(parts[0]), at(parts[1])});
            } else {
                const qreal r = at(parts[0]);
                const qreal angle = num::toDouble(env.toRadians(t));
                curve.points.append({r * std::cos(angle), r * std::sin(angle)});
            }
        }
        // Nothing at all to draw is most likely a mistake to show.
        if (std::none_of(curve.points.cbegin(), curve.points.cend(),
                         [](QPointF p) { return std::isfinite(p.x()) && std::isfinite(p.y()); })) {
            for (const ExprPtr &part : parts) {
                QHash<QString, Value> frame;
                for (const QString &name : shape.parameters)
                    frame.insert(name, from);
                env.evaluateWith(part, frame).number();
            }
        }
    } catch (const CalcError &error) {
        curve.error = error.message;
        curve.points.clear();
    }
}

const QImage &GraphView::regionImage(const Curve &curve) const
{
    const QRectF view(QPointF(m_xMin, m_yMin), QPointF(m_xMax, m_yMax));
    const QSize size{int(width()), int(height())};
    if (curve.regionView == view && curve.regionSize == size && !curve.regionImage.isNull())
        return curve.regionImage;
    curve.regionView = view;
    curve.regionSize = size;
    curve.regionImage = QImage(size.expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
    curve.regionImage.fill(Qt::transparent);
    curve.regionClip = QRegion();
    if (!curve.region || !m_calculator || size.isEmpty())
        return curve.regionImage;
    Environment &env = m_calculator->environment();
    num::Approximate fast;
    // Whether the condition holds at a pixel's center.
    QHash<quint64, bool> known;
    auto holds = [&](int px, int py) {
        const quint64 key = (quint64(quint32(px)) << 32) | quint32(py);
        if (const auto it = known.constFind(key); it != known.cend())
            return *it;
        bool result = false;
        try {
            const Value v = env.evaluateWith(curve.region, {{u"x"_s, Value(fromPixelX(px + 0.5))},
                                                            {u"y"_s, Value(fromPixelY(py + 0.5))}});
            result = v.isNumeric() && !v.isArray() && v.at(0) != 0;
        } catch (const CalcError &) {
        }
        known.insert(key, result);
        return result;
    };
    QColor shade = ink(curve.color);
    shade.setAlphaF(0.22f);
    QPainter painter(&curve.regionImage);
    painter.setPen(Qt::NoPen);
    painter.setBrush(shade);
    // Blocks of 8 pixels whose corners agree are taken whole; the others
    // are halved down to single pixels.
    std::function<void(int, int, int)> fill = [&](int x0, int y0, int side) {
        const int x1 = x0 + side;
        const int y1 = y0 + side;
        const bool a = holds(x0, y0);
        if (side == 1) {
            if (a)
                painter.drawRect(x0, y0, 1, 1);
            return;
        }
        const bool same = holds(x1, y0) == a && holds(x0, y1) == a && holds(x1, y1) == a
                          && holds(x0 + side / 2, y0 + side / 2) == a;
        if (same) {
            if (a)
                painter.drawRect(x0, y0, side, side);
            return;
        }
        const int half = side / 2;
        fill(x0, y0, half);
        fill(x0 + half, y0, half);
        fill(x0, y0 + half, half);
        fill(x0 + half, y0 + half, half);
    };
    for (int y = 0; y < size.height(); y += 8)
        for (int x = 0; x < size.width(); x += 8)
            fill(x, y, 8);
    painter.end();
    QImage wider(curve.regionImage.size(), QImage::Format_ARGB32_Premultiplied);
    wider.fill(Qt::transparent);
    QPainter spread(&wider);
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx)
            spread.drawImage(QPoint(dx, dy), curve.regionImage);
    spread.end();
    curve.regionClip = QRegion(QBitmap::fromImage(wider.createAlphaMask()));
    return curve.regionImage;
}

const QList<QPolygonF> &GraphView::implicitLines(const Curve &curve) const
{
    const QRectF view(QPointF(m_xMin, m_yMin), QPointF(m_xMax, m_yMax));
    const QSize size{int(width()), int(height())};
    if (curve.implicitView == view && curve.implicitSize == size)
        return curve.implicitLines;
    curve.implicitView = view;
    curve.implicitSize = size;
    curve.implicitLines.clear();
    if (!curve.implicit || !m_calculator || size.isEmpty())
        return curve.implicitLines;
    Environment &env = m_calculator->environment();
    num::Approximate fast;
    auto f = [&](qreal x, qreal y) -> qreal {
        try {
            return num::toDouble(env.evaluateWith(curve.implicit, {{u"x"_s, Value(x)}, {u"y"_s, Value(y)}}).number());
        } catch (const CalcError &) {
            return std::nan("");
        }
    };
    // Cells of 8 pixels, a little past the edges; those where f changes
    // sign, or may, are halved down to a pixel. Points are on a lattice
    // of pixels, (i, j), so that neighbouring cells share their values.
    constexpr int Coarse = 8;
    constexpr int Levels = 3; // 8, 4, 2, 1
    constexpr int Fine = 1 << Levels;
    static_assert(Coarse == Fine);
    const int columns = size.width() / Coarse + 3;
    const int rows = size.height() / Coarse + 3;
    const qreal dx = (m_xMax - m_xMin) / (columns - 3) / Fine;
    const qreal dy = (m_yMax - m_yMin) / (rows - 3) / Fine;
    auto xAt = [&](qreal i) { return m_xMin + (i - Fine) * dx; };
    auto yAt = [&](qreal j) { return m_yMin + (j - Fine) * dy; };
    QHash<quint64, qreal> cache;
    auto value = [&](int i, int j) {
        const quint64 key = (quint64(i) << 32) | quint64(j);
        const auto it = cache.constFind(key);
        if (it != cache.cend())
            return *it;
        const qreal v = f(xAt(i), yAt(j));
        cache.insert(key, v);
        return v;
    };
    // The pieces of line, each from one lattice edge to another; an edge
    // is (i, j) and whether it goes along x or along y.
    struct Piece
    {
        quint64 from, to;
        QPointF a, b;
    };
    QList<Piece> pieces;
    auto edgeKey = [](int i, int j, bool alongY) {
        return (quint64(i) << 33) | (quint64(j) << 1) | quint64(alongY);
    };
    auto leaf = [&](int i, int j) {
        // Corners counterclockwise from (i, j), and the edges after each.
        const int ci[4] = {i, i + 1, i + 1, i};
        const int cj[4] = {j, j, j + 1, j + 1};
        qreal v[4];
        for (int k = 0; k < 4; ++k) {
            v[k] = value(ci[k], cj[k]);
            if (!std::isfinite(v[k]))
                return;
        }
        const quint64 keys[4] = {edgeKey(i, j, false), edgeKey(i + 1, j, true), edgeKey(i, j + 1, false),
                                 edgeKey(i, j, true)};
        QPointF at[4];
        bool crossed[4];
        for (int k = 0; k < 4; ++k) {
            const int n = (k + 1) % 4;
            crossed[k] = (v[k] >= 0) != (v[n] >= 0);
            if (crossed[k]) {
                const qreal t = v[k] / (v[k] - v[n]);
                at[k] = QPointF(xAt(ci[k] + t * (ci[n] - ci[k])), yAt(cj[k] + t * (cj[n] - cj[k])));
            }
        }
        const qreal largest = std::max({std::fabs(v[0]), std::fabs(v[1]), std::fabs(v[2]), std::fabs(v[3])});
        auto add = [&](int from, int to) {
            // Not where f only jumps across, at a pole: there it is not
            // near 0 between the two.
            const QPointF middle = (at[from] + at[to]) / 2;
            const qreal there = f(middle.x(), middle.y());
            if (std::isfinite(there) && std::fabs(there) <= largest / 2)
                pieces.append({keys[from], keys[to], at[from], at[to]});
        };
        QList<int> edges;
        for (int k = 0; k < 4; ++k) {
            if (crossed[k])
                edges.append(k);
        }
        if (edges.size() == 2) {
            add(edges[0], edges[1]);
        } else if (edges.size() == 4) {
            // A saddle: the middle says which corners it joins.
            const bool middle = f(xAt(i + 0.5), yAt(j + 0.5)) >= 0;
            if (middle == (v[0] >= 0)) {
                add(0, 1);
                add(2, 3);
            } else {
                add(3, 0);
                add(1, 2);
            }
        }
    };
    std::function<void(int, int, int)> refine = [&](int i, int j, int span) {
        const qreal v[4] = {value(i, j), value(i + span, j), value(i + span, j + span), value(i, j + span)};
        bool finite = false, missing = false, positive = false, negative = false;
        qreal low = qInf(), high = -qInf(), nearest = qInf();
        for (qreal x : v) {
            if (!std::isfinite(x)) {
                missing = true;
                continue;
            }
            finite = true;
            (x >= 0 ? positive : negative) = true;
            low = std::min(low, x);
            high = std::max(high, x);
            nearest = std::min(nearest, std::fabs(x));
        }
        if (!finite)
            return;
        // A curve may turn inside a large cell without a change of sign at
        // its corners where f comes as near 0 as it changes across.
        const bool near = span >= Fine / 2 && nearest <= high - low;
        if (!(positive && negative) && !missing && !near)
            return;
        if (span == 1) {
            leaf(i, j);
            return;
        }
        const int half = span / 2;
        refine(i, j, half);
        refine(i + half, j, half);
        refine(i, j + half, half);
        refine(i + half, j + half, half);
    };
    for (int r = 0; r < rows - 1; ++r) {
        for (int c = 0; c < columns - 1; ++c)
            refine(c * Fine, r * Fine, Fine);
    }
    // The pieces joined into lines where they share an edge.
    QMultiHash<quint64, qsizetype> byEdge;
    for (qsizetype k = 0; k < pieces.size(); ++k) {
        byEdge.insert(pieces[k].from, k);
        byEdge.insert(pieces[k].to, k);
    }
    QList<bool> used(pieces.size(), false);
    auto next = [&](quint64 edge, qsizetype except) -> qsizetype {
        for (auto it = byEdge.constFind(edge); it != byEdge.cend() && it.key() == edge; ++it) {
            if (*it != except && !used[*it])
                return *it;
        }
        return -1;
    };
    auto trace = [&](qsizetype first, bool forward) {
        QPolygonF line;
        quint64 edge = forward ? pieces[first].to : pieces[first].from;
        line << (forward ? pieces[first].a : pieces[first].b) << (forward ? pieces[first].b : pieces[first].a);
        used[first] = true;
        for (qsizetype k = next(edge, first); k >= 0; k = next(edge, k)) {
            used[k] = true;
            const bool same = pieces[k].from == edge;
            line << (same ? pieces[k].b : pieces[k].a);
            edge = same ? pieces[k].to : pieces[k].from;
        }
        return line;
    };
    // Open lines from their ends first, then the closed ones.
    for (qsizetype k = 0; k < pieces.size(); ++k) {
        if (used[k])
            continue;
        if (byEdge.count(pieces[k].from) == 1)
            curve.implicitLines.append(trace(k, true));
        else if (byEdge.count(pieces[k].to) == 1)
            curve.implicitLines.append(trace(k, false));
    }
    for (qsizetype k = 0; k < pieces.size(); ++k) {
        if (!used[k])
            curve.implicitLines.append(trace(k, true));
    }
    return curve.implicitLines;
}

void GraphView::compile()
{
    m_compiled.clear();
    m_pointsValid = false;
    QStringList errors;
    QStringList shapes;
    auto parse = [this](Curve &curve) {
        if (curve.expression.isEmpty() || !m_calculator)
            return;
        try {
            curve.expr = parseExpression(curve.expression, m_calculator->environment().callPredicate());
        } catch (const CalcError &error) {
            curve.error = error.message;
        }
    };
    auto colorOf = [](const QString &name) { return name.isEmpty() ? QColor() : QColor::fromString(name); };
    for (const QVariant &variant : std::as_const(m_curves)) {
        const QVariantMap map = variant.toMap();
        Curve curve;
        const QString text = map.value(u"expression"_s).toString().trimmed();
        const CurveShape shape = curveShape(text);
        shapes.append(shape.name());
        curve.shape = shape.kind;
        curve.text = text;
        curve.color = map.value(u"color"_s).value<QColor>();
        curve.visible = map.value(u"visible"_s, true).toBool();
        if (shape.kind == CurveShape::Function) {
            curve.expression = shape.parts.first();
            parse(curve);
        } else if (shape.kind == CurveShape::Implicit) {
            curve.expression = shape.parts.first();
            parse(curve);
            curve.implicit = std::exchange(curve.expr, nullptr);
        } else if (shape.kind == CurveShape::Region) {
            curve.expression = shape.parts.first();
            parse(curve);
            curve.region = std::exchange(curve.expr, nullptr);
            for (qsizetype k = 1; k < shape.parts.size(); ++k) {
                Curve edge;
                edge.expression = shape.parts[k];
                parse(edge);
                edge.implicit = std::exchange(edge.expr, nullptr);
                edge.color = curve.color;
                edge.width = 1.5;
                edge.pen = shape.strict.value(k - 1) ? Qt::DashLine : Qt::SolidLine;
                if (curve.error.isEmpty())
                    curve.error = edge.error;
                curve.edges.push_back(edge);
            }
        } else {
            sampleParameter(curve, shape, map);
        }
        errors.append(curve.error);
        m_compiled.append(curve);
    }
    if (m_axes) {
        const QList<Axes::Series> &series = m_axes->series();
        // Values become colors across the range the axes give them, as
        // MATLAB's clim does.
        const auto [low, high] = m_axes->colorRange();
        const QString colormap = m_axes->colormap();
        auto colorOfValue = [&](double v) {
            return std::isfinite(v) ? Colormap::at(colormap, high > low ? (v - low) / (high - low) : 0.5)
                                    : QColor(Qt::transparent);
        };
        for (qsizetype i = 0; i < series.size(); ++i) {
            const Axes::Series &one = series[i];
            Curve curve;
            curve.kind = one.kind;
            curve.data = one.isData;
            if (one.isData)
                curve.points = one.points;
            else
                curve.expression = one.expression.trimmed();
            curve.from = one.from;
            curve.to = one.to;
            curve.color = colorOf(one.color);
            if (!curve.color.isValid() && !m_seriesColors.isEmpty())
                curve.color = m_seriesColors[i % m_seriesColors.size()];
            if (!curve.color.isValid())
                curve.color = m_axisColor;
            curve.pen = PlotStyle::penStyle(one.lineStyle);
            // Points, as MATLAB has them, to pixels.
            curve.width = one.lineWidth * 4 / 3;
            curve.marker = one.marker.isEmpty() ? QChar() : one.marker[0];
            curve.markerSize = one.markerSize * 4 / 3;
            curve.markerEdge = one.markerEdge == u"none" ? QColor(Qt::transparent) : colorOf(one.markerEdge);
            curve.markerFill = one.markerFace == u"fill";
            curve.markerFace = one.markerFace == u"none" || curve.markerFill ? QColor() : colorOf(one.markerFace);
            curve.bars = one.bars;
            curve.lower = one.lower;
            curve.baseline = one.baseline;
            curve.edgeColor = one.edgeColor == u"none" ? QColor(Qt::transparent) : colorOf(one.edgeColor);
            curve.faceAlpha = one.faceAlpha;
            for (double size : one.sizes)
                curve.sizes.append(size * 4 / 3);
            if (one.kind == Axes::Kind::Scatter) {
                for (double v : one.colorValues)
                    curve.colors.append(colorOfValue(v));
            }
            curve.extent = one.extent;
            if (one.kind == Axes::Kind::Image && one.columns > 0) {
                curve.values = one.colorValues;
                curve.cellText = one.cellText;
                const qsizetype rows = one.colorValues.size() / one.columns;
                curve.image = QImage(int(one.columns), int(rows), QImage::Format_ARGB32_Premultiplied);
                for (qsizetype r = 0; r < rows; ++r) {
                    for (qsizetype c = 0; c < one.columns; ++c) {
                        QColor color = colorOfValue(one.colorValues[r * one.columns + c]);
                        color.setAlphaF(color.alphaF() * float(one.faceAlpha));
                        curve.image.setPixelColor(int(c), int(r), color);
                    }
                }
            }
            curve.zs = one.zs;
            curve.columns = one.columns;
            curve.faceMode = one.faceColor;
            curve.edgeMode = one.edgeColor;
            if (one.kind == Axes::Kind::Surface || one.kind == Axes::Kind::Mesh) {
                for (double v : one.colorValues)
                    curve.vertexColors.append(colorOfValue(v));
            }
            curve.lines = one.lines;
            curve.fills = one.fills;
            curve.showText = one.showText;
            curve.levelColors = one.color.isEmpty();
            for (const Axes::Shapes &level : one.lines)
                curve.lineColors.append(colorOfValue(level.value));
            for (const Axes::Shapes &band : one.fills)
                curve.fillColors.append(colorOfValue(band.value));
            parse(curve);
            errors.append(curve.error);
            m_compiled.append(curve);
        }
    }
    if (m_errors != errors || m_shapes != shapes) {
        m_errors = errors;
        m_shapes = shapes;
        emit errorsChanged();
    }
    ++m_revision;
    emit revisionChanged();
    update();
}

void GraphView::refresh()
{
    compile();
}

void GraphView::setRange(qreal xMin, qreal xMax, qreal yMin, qreal yMax)
{
    if (applyRange(xMin, xMax, yMin, yMax))
        m_userView = true;
}

bool GraphView::applyRange(qreal xMin, qreal xMax, qreal yMin, qreal yMax)
{
    if (!(xMax > xMin) || !(yMax > yMin) || !std::isfinite(xMin + xMax + yMin + yMax))
        return false;
    if ((m_xLog && !(xMin > 0)) || (m_yLog && !(yMin > 0)))
        return false;
    if (m_xMin == xMin && m_xMax == xMax && m_yMin == yMin && m_yMax == yMax)
        return true;
    m_xMin = xMin;
    m_xMax = xMax;
    m_yMin = yMin;
    m_yMax = yMax;
    emit rangeChanged();
    update();
    return true;
}

void GraphView::resetView()
{
    m_userView = false;
    if (m_threeD && m_axes) {
        m_azimuth = m_axes->azimuth();
        m_elevation = m_axes->elevation();
        m_zoom3D = 1;
        emit rangeChanged();
    }
    if (fitting()) {
        fit();
        return;
    }
    const qreal aspect = width() > 0 && height() > 0 ? height() / width() : 0.6;
    applyRange(-10, 10, -10 * aspect, 10 * aspect);
}

qreal GraphView::polarRadiusPixels() const
{
    const QFontMetricsF metrics(m_font);
    const qreal room = std::min(width(), height()) / 2;
    // Room for the angles' labels around it, however small it gets.
    const qreal margin = metrics.height() * 1.4;
    return std::max(room - margin, room * 0.25);
}

// The radius that fits the view, as the zoom has it.
qreal GraphView::polarRadius() const
{
    return width() > 0 ? polarRadiusPixels() * (m_xMax - m_xMin) / width() : 1;
}

void GraphView::fitPolar()
{
    qreal radius = m_axes ? m_axes->rLimit() : None;
    if (!(radius > 0)) {
        radius = 0;
        for (const Curve &curve : std::as_const(m_compiled)) {
            if (!curve.visible)
                continue;
            for (const QPointF &p : curve.points) {
                const qreal r = std::hypot(p.x(), p.y());
                if (std::isfinite(r))
                    radius = std::max(radius, r);
            }
        }
        if (!(radius > 0))
            radius = 1;
        // Out to the next ring.
        const qreal step = niceStep(radius / 4);
        radius = std::ceil(radius / step - 1e-9) * step;
    }
    const qreal pixels = polarRadiusPixels();
    const qreal unit = pixels > 0 ? radius / pixels : 1;
    const qreal w = width() > 0 ? width() : 2 * pixels;
    const qreal h = height() > 0 ? height() : 2 * pixels;
    applyRange(-w / 2 * unit, w / 2 * unit, -h / 2 * unit, h / 2 * unit);
}

void GraphView::fit()
{
    if (m_polar) {
        fitPolar();
        return;
    }
    if (m_threeD) {
        fit3D();
        return;
    }
    QList<double> limits = m_axes ? m_axes->limits() : QList<double>(4, None);
    const bool tight = m_axes && m_axes->tight();
    auto usable = [](bool log, qreal v) { return std::isfinite(v) && (!log || v > 0); };
    for (int k = 0; k < 4; ++k) {
        if (!usable(k < 2 ? m_xLog : m_yLog, limits[k]))
            limits[k] = None;
    }

    // Along x the data, and where the expressions are drawn: their
    // interval, or -5 to 5 as fplot has it.
    qreal lo = qInf();
    qreal hi = -qInf();
    auto extend = [&lo, &hi](qreal v) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    };
    auto usablePoint = [&](QPointF p) { return usable(m_xLog, p.x()) && usable(m_yLog, p.y()); };
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible)
            continue;
        if (curve.data) {
            for (const QPointF &p : curve.points) {
                if (usablePoint(p))
                    extend(p.x());
            }
            for (const QRectF &bar : curve.bars) {
                for (qreal x : {bar.left(), bar.right()}) {
                    if (usable(m_xLog, x))
                        extend(x);
                }
            }
            if (!curve.extent.isNull()) {
                for (qreal x : {curve.extent.left(), curve.extent.right()}) {
                    if (usable(m_xLog, x))
                        extend(x);
                }
            }
        } else if (curve.expr) {
            const bool bounded = std::isfinite(curve.from) && std::isfinite(curve.to);
            extend(bounded ? curve.from : (m_xLog ? 0.1 : -5));
            extend(bounded ? curve.to : (m_xLog ? 10 : 5));
        }
    }
    const auto [x0, x1] = span(m_xLog, lo, hi, limits[0], limits[1], tight, width(), XTickSpacing);

    // Along y the data, with what bars, areas and stems stand on, and the
    // expressions sampled across x, leaving out the far reaches of
    // asymptotes.
    lo = qInf();
    hi = -qInf();
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible)
            continue;
        if (curve.data) {
            for (const QPointF &p : curve.points) {
                if (usablePoint(p))
                    extend(p.y());
            }
            for (const QRectF &bar : curve.bars) {
                for (qreal y : {bar.top(), bar.bottom()}) {
                    if (usable(m_yLog, y))
                        extend(y);
                }
            }
            for (qreal y : curve.lower) {
                if (usable(m_yLog, y))
                    extend(y);
            }
            if (!curve.extent.isNull()) {
                for (qreal y : {curve.extent.top(), curve.extent.bottom()}) {
                    if (usable(m_yLog, y))
                        extend(y);
                }
            }
            if (curve.kind == Axes::Kind::Stem && usable(m_yLog, curve.baseline))
                extend(curve.baseline);
            continue;
        }
        if (!curve.expr)
            continue;
        QList<qreal> values;
        const qreal t0 = m_xLog ? std::log10(x0) : x0;
        const qreal t1 = m_xLog ? std::log10(x1) : x1;
        for (int i = 0; i <= FitSamples; ++i) {
            const qreal t = t0 + (t1 - t0) * i / FitSamples;
            const qreal y = sample(curve, m_xLog ? std::pow(10.0, t) : t);
            if (usable(m_yLog, y))
                values.append(y);
        }
        if (values.isEmpty())
            continue;
        std::sort(values.begin(), values.end());
        qreal low = values.first();
        qreal high = values.last();
        const qsizetype cut = values.size() / 50;
        const qreal inner = values[values.size() - 1 - cut] - values[cut];
        if (cut > 0 && high - low > 20 * inner) {
            low = values[cut];
            high = values[values.size() - 1 - cut];
        }
        extend(low);
        extend(high);
    }
    auto [y0, y1] = span(m_yLog, lo, hi, limits[2], limits[3], tight, height(), YTickSpacing);

    // axis equal: a unit as long across as up, by widening one way.
    qreal xa = x0;
    qreal xb = x1;
    if (m_axes && m_axes->equal() && !m_xLog && !m_yLog && width() > 0 && height() > 0) {
        const qreal ux = (xb - xa) / width();
        const qreal uy = (y1 - y0) / height();
        if (ux > uy) {
            const qreal middle = (y0 + y1) / 2;
            y0 = middle - ux * height() / 2;
            y1 = middle + ux * height() / 2;
        } else {
            const qreal middle = (xa + xb) / 2;
            xa = middle - uy * width() / 2;
            xb = middle + uy * width() / 2;
        }
    }
    applyRange(xa, xb, y0, y1);
}

void GraphView::zoomIn()
{
    zoomAt(0.8, QPointF(width() / 2, height() / 2));
}

void GraphView::zoomOut()
{
    zoomAt(1.25, QPointF(width() / 2, height() / 2));
}

void GraphView::zoomAt(qreal factor, QPointF center)
{
    // 3D axes grow and shrink about their middle.
    if (m_threeD) {
        m_zoom3D = std::clamp(m_zoom3D / factor, 0.2, 20.0);
        m_userView = true;
        update();
        return;
    }
    // Polar axes keep their middle in the middle.
    if (m_polar)
        center = QPointF(toPixelX(0), toPixelY(0));
    const qreal x = tx(fromPixelX(center.x()));
    const qreal y = ty(fromPixelY(center.y()));
    const qreal xRange = (tx(m_xMax) - tx(m_xMin)) * factor;
    const qreal yRange = (ty(m_yMax) - ty(m_yMin)) * factor;
    if (xRange < 1e-9 || yRange < 1e-9 || xRange > (m_xLog ? 300 : 1e12) || yRange > (m_yLog ? 300 : 1e12))
        return;
    const qreal fx = width() > 0 ? center.x() / width() : 0.5;
    const qreal fy = height() > 0 ? (m_yReverse ? center.y() / height() : 1 - center.y() / height()) : 0.5;
    setRange(fromTx(x - xRange * fx), fromTx(x + xRange * (1 - fx)), fromTy(y - yRange * fy),
             fromTy(y + yRange * (1 - fy)));
}

qreal GraphView::tx(qreal x) const
{
    return m_xLog ? (x > 0 ? std::log10(x) : None) : x;
}

qreal GraphView::ty(qreal y) const
{
    return m_yLog ? (y > 0 ? std::log10(y) : None) : y;
}

qreal GraphView::fromTx(qreal t) const
{
    return m_xLog ? std::pow(10.0, t) : t;
}

qreal GraphView::fromTy(qreal t) const
{
    return m_yLog ? std::pow(10.0, t) : t;
}

qreal GraphView::toPixelX(qreal x) const
{
    return (tx(x) - tx(m_xMin)) / (tx(m_xMax) - tx(m_xMin)) * width();
}

qreal GraphView::toPixelY(qreal y) const
{
    const qreal down = (ty(y) - ty(m_yMin)) / (ty(m_yMax) - ty(m_yMin)) * height();
    return m_yReverse ? down : height() - down;
}

qreal GraphView::fromPixelX(qreal px) const
{
    return width() > 0 ? fromTx(tx(m_xMin) + px / width() * (tx(m_xMax) - tx(m_xMin))) : m_xMin;
}

qreal GraphView::fromPixelY(qreal py) const
{
    if (!(height() > 0))
        return m_yMax;
    const qreal range = ty(m_yMax) - ty(m_yMin);
    return m_yReverse ? fromTy(ty(m_yMin) + py / height() * range) : fromTy(ty(m_yMax) - py / height() * range);
}

const QList<GraphView::SpecialPoint> &GraphView::specialPoints() const
{
    const QRectF view(QPointF(m_xMin, m_yMin), QPointF(m_xMax, m_yMax));
    const QSize size{int(width()), int(height())};
    if (m_pointsValid && m_pointsView == view && m_pointsSize == size)
        return m_points;
    m_pointsValid = true;
    m_pointsView = view;
    m_pointsSize = size;
    m_points.clear();
    if (!m_calculator || size.width() < 4 || m_threeD)
        return m_points;
    // Each y = f(x) curve at every other pixel.
    const int n = std::max(16, size.width() / 2);
    QList<qreal> xs(n + 1);
    for (int i = 0; i <= n; ++i)
        xs[i] = m_xMin + (m_xMax - m_xMin) * i / n;
    QList<const Curve *> functions;
    QList<QList<qreal>> ys;
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible || curve.shape != CurveShape::Function || !curve.expr || curve.data
            || curve.kind != Axes::Kind::Line || !curve.error.isEmpty())
            continue;
        QList<qreal> values(n + 1);
        for (int i = 0; i <= n; ++i)
            values[i] = sample(curve, xs[i]);
        functions.append(&curve);
        ys.append(values);
    }
    const qreal tolerance = (m_yMax - m_yMin) * 1e-6;
    // Where g changes sign between a and b, by bisection; nothing at a pole.
    auto crossing = [&](const std::function<qreal(qreal)> &g, qreal a, qreal b) -> std::optional<qreal> {
        qreal ga = g(a);
        for (int round = 0; round < 60; ++round) {
            const qreal m = (a + b) / 2;
            const qreal gm = g(m);
            if (!std::isfinite(gm))
                return std::nullopt;
            if ((gm < 0) == (ga < 0)) {
                a = m;
                ga = gm;
            } else {
                b = m;
            }
        }
        const qreal at = (a + b) / 2;
        return std::abs(g(at)) <= tolerance ? std::optional<qreal>(at) : std::nullopt;
    };
    auto add = [&](const QString &kind, qreal x, qreal y, const QColor &color) {
        if (m_points.size() < 200 && std::isfinite(x) && std::isfinite(y))
            m_points.append({kind, QPointF(x, y), color});
    };
    for (qsizetype c = 0; c < functions.size(); ++c) {
        const Curve &curve = *functions[c];
        const QList<qreal> &y = ys[c];
        const auto f = [&](qreal x) { return sample(curve, x); };
        for (int i = 0; i < n; ++i) {
            if (!std::isfinite(y[i]) || !std::isfinite(y[i + 1]))
                continue;
            if (y[i] == 0)
                add(u"zero"_s, xs[i], 0, curve.color);
            else if (y[i + 1] != 0 && (y[i] < 0) != (y[i + 1] < 0))
                if (const auto x = crossing(f, xs[i], xs[i + 1]))
                    add(u"zero"_s, *x, 0, curve.color);
            if (i == 0 || !std::isfinite(y[i - 1]))
                continue;
            const bool peak = y[i] > y[i - 1] && y[i] >= y[i + 1];
            const bool dip = y[i] < y[i - 1] && y[i] <= y[i + 1];
            if (!peak && !dip)
                continue;
            // Golden section between the neighbours.
            qreal a = xs[i - 1];
            qreal b = xs[i + 1];
            const qreal ratio = (std::sqrt(5.0) - 1) / 2;
            const qreal sign = peak ? -1 : 1;
            for (int round = 0; round < 60; ++round) {
                const qreal p = b - ratio * (b - a);
                const qreal q = a + ratio * (b - a);
                if (sign * f(p) < sign * f(q))
                    b = q;
                else
                    a = p;
            }
            const qreal at = (a + b) / 2;
            add(peak ? u"maximum"_s : u"minimum"_s, at, f(at), curve.color);
        }
        // Where it meets the curves after it.
        for (qsizetype d = c + 1; d < functions.size(); ++d) {
            const Curve &other = *functions[d];
            const QList<qreal> &z = ys[d];
            const auto g = [&](qreal x) { return sample(curve, x) - sample(other, x); };
            for (int i = 0; i < n; ++i) {
                const qreal d0 = y[i] - z[i];
                const qreal d1 = y[i + 1] - z[i + 1];
                if (!std::isfinite(d0) || !std::isfinite(d1))
                    continue;
                if (d0 == 0) {
                    add(u"intersection"_s, xs[i], y[i], m_axisColor);
                } else if (d1 != 0 && (d0 < 0) != (d1 < 0)) {
                    if (const auto x = crossing(g, xs[i], xs[i + 1]))
                        add(u"intersection"_s, *x, f(*x), m_axisColor);
                }
            }
        }
    }
    return m_points;
}

QVariantList GraphView::points() const
{
    QVariantList result;
    for (const SpecialPoint &point : specialPoints())
        result.append(QVariantMap{{u"kind"_s, point.kind}, {u"x"_s, point.at.x()}, {u"y"_s, point.at.y()}});
    return result;
}

void GraphView::paintPoints(QPainter *painter)
{
    for (const SpecialPoint &point : specialPoints()) {
        const QPointF at = toPixel(point.at);
        painter->setPen(QPen(ink(point.color), 2));
        painter->setBrush(m_backgroundColor);
        painter->drawEllipse(at, 4.5, 4.5);
    }
}

qreal GraphView::sample(const Curve &curve, const Number &x, bool exact) const
{
    if (!curve.expr || !m_calculator)
        return std::nan("");
    if ((std::isfinite(curve.from) && x < curve.from) || (std::isfinite(curve.to) && x > curve.to))
        return std::nan("");
    try {
        std::optional<num::Approximate> fast;
        if (!exact)
            fast.emplace();
        return num::toDouble(m_calculator->environment().evaluateWith(curve.expr, u"x"_s, Value(x)).number());
    } catch (const CalcError &) {
        return std::nan("");
    }
}

QList<qreal> GraphView::partsAt(const Curve &curve, const Number &t, bool exact) const
{
    QList<qreal> values;
    if (!m_calculator || curve.parts.isEmpty())
        return values;
    Environment &env = m_calculator->environment();
    std::optional<num::Approximate> fast;
    if (!exact)
        fast.emplace();
    QHash<QString, Value> frame;
    for (const QString &name : curve.parameters) {
        if (name != u"r"_s)
            frame.insert(name, Value(t));
    }
    for (const ExprPtr &part : curve.parts) {
        try {
            values.append(num::toDouble(env.evaluateWith(part, frame).number()));
        } catch (const CalcError &) {
            values.append(std::nan(""));
        }
    }
    return values;
}

QList<qreal> GraphView::implicitAt(const Curve &curve, qreal x) const
{
    QList<qreal> ys;
    if (!m_calculator || !curve.implicit)
        return ys;
    Environment &env = m_calculator->environment();
    num::Approximate fast;
    auto f = [&](qreal y) -> qreal {
        try {
            return num::toDouble(env.evaluateWith(curve.implicit, {{u"x"_s, Value(x)}, {u"y"_s, Value(y)}}).number());
        } catch (const CalcError &) {
            return std::nan("");
        }
    };
    // Where the lines drawn cross x, each narrowed down by halving
    // between a pixel below and one above.
    const qreal pixel = (m_yMax - m_yMin) / std::max(1.0, height());
    for (const QPolygonF &line : implicitLines(curve)) {
        for (qsizetype k = 1; k < line.size(); ++k) {
            const QPointF p = line[k - 1];
            const QPointF q = line[k];
            if (p.x() == q.x() || (p.x() - x) * (q.x() - x) > 0)
                continue;
            const qreal guess = p.y() + (q.y() - p.y()) * (x - p.x()) / (q.x() - p.x());
            qreal a = guess - 2 * pixel, b = guess + 2 * pixel;
            qreal fa = f(a);
            const qreal fb = f(b);
            if (!std::isfinite(fa) || !std::isfinite(fb) || (fa > 0) == (fb > 0))
                continue;
            for (int i = 0; i < 60 && b - a > 0; ++i) {
                const qreal m = (a + b) / 2;
                const qreal fm = f(m);
                if (!std::isfinite(fm))
                    break;
                if ((fm > 0) == (fa > 0)) {
                    a = m;
                    fa = fm;
                } else {
                    b = m;
                }
            }
            const qreal root = (a + b) / 2;
            // Once: two pieces meet at a point on x.
            if (std::none_of(ys.cbegin(), ys.cend(), [&](qreal y) { return std::fabs(y - root) < pixel / 4; }))
                ys.append(root);
        }
    }
    std::sort(ys.begin(), ys.end());
    return ys;
}

GraphView::TableData GraphView::tableData(const QString &start, const QString &step, int count) const
{
    TableData data;
    if (!m_calculator)
        return data;
    Environment &env = m_calculator->environment();
    Number from = 0;
    Number by = 1;
    try {
        auto number = [&](const QString &text, Number fallback) {
            return text.trimmed().isEmpty()
                       ? fallback
                       : env.evaluateWith(parseExpression(text, env.callPredicate()), {}).number();
        };
        from = number(start, 0);
        by = number(step, 1);
        if (!num::isfinite(from) || !num::isfinite(by) || by == 0)
            throw CalcError{u"The table needs a finite start and a step other than 0"_s, 0};
    } catch (const CalcError &error) {
        data.error = error.message;
        return data;
    }
    // The Graph tab's own curves, which come first, of every shape: the
    // parameter is x, t or θ, whichever they are drawn over.
    QStringList names;
    for (qsizetype i = 0; i < m_curves.size() && i < m_compiled.size(); ++i) {
        const Curve &curve = m_compiled[i];
        if (!curve.visible || !curve.error.isEmpty())
            continue;
        const QString expression = curve.expression;
        switch (curve.shape) {
        case CurveShape::Function:
            if (!curve.expr)
                continue;
            names.append(u"x"_s);
            data.titles.append(expression.contains(u'=') ? expression : u"y = "_s + expression);
            data.curves.append(int(i));
            break;
        case CurveShape::Implicit:
            if (!curve.implicit)
                continue;
            names.append(u"x"_s);
            data.titles.append(curve.text);
            data.curves.append(int(i));
            break;
        case CurveShape::Parametric:
            if (curve.parts.size() < 2)
                continue;
            names.append(curve.parameters.value(0));
            data.titles.append(u"x = "_s + curve.partTexts.value(0));
            data.titles.append(u"y = "_s + curve.partTexts.value(1));
            data.curves.append({int(i), int(i)});
            break;
        case CurveShape::Polar:
            if (curve.parts.isEmpty())
                continue;
            names.append(curve.parameters.value(0));
            data.titles.append(u"r = "_s + curve.partTexts.value(0));
            data.curves.append(int(i));
            break;
        case CurveShape::Region:
            continue;
        }
    }
    names.removeDuplicates();
    data.parameter = names.isEmpty() ? u"x"_s : names.join(u", "_s);
    // Exactly, but for implicit curves, rounded to doubles at the end.
    for (int k = 0; k < count; ++k) {
        const Number exactKey = from + k * by;
        const qreal key = num::toDouble(exactKey);
        data.keys.append(key);
        QList<QList<qreal>> row;
        for (qsizetype c = 0; c < data.curves.size(); ++c) {
            const Curve &curve = m_compiled[data.curves[c]];
            switch (curve.shape) {
            case CurveShape::Function:
                row.append(QList<qreal>{sample(curve, exactKey, true)});
                break;
            case CurveShape::Implicit:
                row.append(implicitAt(curve, key));
                break;
            case CurveShape::Parametric: {
                const QList<qreal> xy = partsAt(curve, exactKey, true);
                row.append(QList<qreal>{xy.value(0, std::nan(""))});
                row.append(QList<qreal>{xy.value(1, std::nan(""))});
                ++c;
                break;
            }
            case CurveShape::Polar:
                row.append(QList<qreal>{partsAt(curve, exactKey, true).value(0, std::nan(""))});
                break;
            case CurveShape::Region:
                break;
            }
        }
        data.cells.append(row);
    }
    return data;
}

QVariantMap GraphView::table(const QString &start, const QString &step, int count) const
{
    const TableData data = tableData(start, step, count);
    QVariantMap result;
    result.insert(u"error"_s, data.error);
    if (!data.error.isEmpty())
        return result;
    // Six digits, which fit a column.
    auto text = [](const QList<qreal> &values) {
        QStringList parts;
        for (qreal v : values)
            parts.append(std::isfinite(v) ? QString::number(v, 'g', 6) : u"—"_s);
        return parts.isEmpty() ? u"—"_s : parts.join(u", "_s);
    };
    QVariantList rows;
    for (qsizetype k = 0; k < data.keys.size(); ++k) {
        QStringList row{text({data.keys[k]})};
        for (const QList<qreal> &cell : data.cells[k])
            row.append(text(cell));
        rows.append(row);
    }
    QVariantList columns;
    for (int curve : data.curves)
        columns.append(curve);
    result.insert(u"parameter"_s, data.parameter);
    result.insert(u"titles"_s, data.titles);
    result.insert(u"columns"_s, columns);
    result.insert(u"rows"_s, rows);
    return result;
}

QString GraphView::tableText(const QString &start, const QString &step, int count, const QString &separator) const
{
    const TableData data = tableData(start, step, count);
    if (!data.error.isEmpty())
        return {};
    // Quoted where a title holds the separator or a quote, as CSV has it.
    auto field = [&separator](QString text) {
        if (text.contains(separator) || text.contains(u'"') || text.contains(u'\n')) {
            text.replace(u'"', u"\"\""_s);
            text = u'"' + text + u'"';
        }
        return text;
    };
    auto number = [](qreal v) {
        return std::isfinite(v) ? QString::number(v, 'g', QLocale::FloatingPointShortest) : QString();
    };
    QStringList lines;
    QStringList header{field(data.parameter)};
    for (const QString &title : data.titles)
        header.append(field(title));
    lines.append(header.join(separator));
    for (qsizetype k = 0; k < data.keys.size(); ++k) {
        QStringList row{number(data.keys[k])};
        for (const QList<qreal> &cell : data.cells[k]) {
            QStringList values;
            for (qreal v : cell)
                values.append(number(v));
            // The ys of an implicit curve in one field.
            row.append(values.size() > 1 ? field(values.join(u' ')) : values.value(0));
        }
        lines.append(row.join(separator));
    }
    return lines.join(u'\n') + u'\n';
}

QString GraphView::saveTable(const QUrl &file, const QString &start, const QString &step, int count) const
{
    const QString text = tableText(start, step, count, u","_s);
    if (text.isEmpty())
        return tr("The table has no values to save");
    QSaveFile out(file.isLocalFile() ? file.toLocalFile() : file.toString());
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return out.errorString();
    }
    out.write(text.toUtf8());
    if (!out.commit())
        return out.errorString();
    return {};
}

QVariantList GraphView::valuesAt(qreal x) const
{
    QVariantList values;
    for (const Curve &curve : m_compiled)
        values.append(curve.visible && !curve.data ? sample(curve, x) : std::nan(""));
    return values;
}

QColor GraphView::ink(const QColor &color) const
{
    return PlotStyle::visible(color, m_backgroundColor, m_axisColor);
}

void GraphView::paint(QPainter *painter)
{
    painter->fillRect(boundingRect(), m_backgroundColor);
    if (width() < 2 || height() < 2)
        return;
    painter->setFont(m_font);
    if (m_threeD) {
        paint3D(painter);
        if (m_hovering)
            paintHover3D(painter);
        return;
    }
    // Bars and areas would hide the labels under them.
    const bool patches = std::any_of(m_compiled.cbegin(), m_compiled.cend(), [](const Curve &curve) {
        return curve.visible
               && (curve.kind == Axes::Kind::Bar || curve.kind == Axes::Kind::Area
                   || curve.kind == Axes::Kind::Image || curve.kind == Axes::Kind::ContourFill);
    });
    if (m_polar) {
        paintPolarGrid(painter);
    } else {
        paintGrid(painter);
        if (!patches)
            paintTickLabels(painter);
    }
    paintCurves(painter);
    if (m_showPoints && !m_polar)
        paintPoints(painter);
    if (!m_polar && patches)
        paintTickLabels(painter, true);
    if (m_hovering)
        paintHover(painter);
}

// Rings at even radii, spokes every 30 degrees, labelled outside.
void GraphView::paintPolarGrid(QPainter *painter)
{
    const QPointF middle(toPixelX(0), toPixelY(0));
    const qreal radius = polarRadius();
    const qreal pixels = polarRadiusPixels();
    if (!(radius > 0) || !(pixels > 0))
        return;
    const qreal step = niceStep(radius / 4);
    const qreal perUnit = pixels / radius;
    const QFontMetricsF metrics(m_font);
    painter->setBrush(Qt::NoBrush);
    if (m_showGrid) {
        painter->setPen(QPen(m_gridColor, 1));
        for (qreal r = step; r < radius - step * 1e-6; r += step)
            painter->drawEllipse(middle, r * perUnit, r * perUnit);
        for (int degrees = 0; degrees < 360; degrees += 30) {
            const qreal a = qDegreesToRadians(qreal(degrees));
            painter->drawLine(middle, middle + QPointF(std::cos(a), -std::sin(a)) * pixels);
        }
    }
    painter->setPen(QPen(m_axisColor, 1.5));
    painter->drawEllipse(middle, pixels, pixels);
    painter->setPen(m_textColor);
    // Fewer labels around small axes, so they keep apart.
    const qreal labelWidth = metrics.horizontalAdvance(u"330°"_s) + 6;
    const int angleStep = 2 * std::numbers::pi * pixels / 12 >= labelWidth ? 30 : 2 * std::numbers::pi * pixels / 4 >= labelWidth ? 90 : 360;
    for (int degrees = 0; degrees < 360; degrees += angleStep) {
        const qreal a = qDegreesToRadians(qreal(degrees));
        const QPointF at = middle + QPointF(std::cos(a), -std::sin(a)) * (pixels + metrics.height() * 0.8);
        painter->drawText(QRectF(at.x() - 30, at.y() - metrics.height() / 2, 60, metrics.height()), Qt::AlignCenter,
                          u"%1°"_s.arg(degrees));
    }
    // The radii along the spoke at 80 degrees, as MATLAB has them.
    const qreal a = qDegreesToRadians(80.0);
    const qreal every = step * std::max(1.0, std::ceil(metrics.height() * 1.2 / (step * perUnit)));
    for (qreal r = every; r <= radius + step * 1e-6; r += every) {
        const QPointF at = middle + QPointF(std::cos(a), -std::sin(a)) * (r * perUnit);
        painter->drawText(QRectF(at.x() + 3, at.y() - metrics.height(), 80, metrics.height()),
                          Qt::AlignLeft | Qt::AlignBottom, tickLabel(r, step));
    }
}

// From the scale alone, units per pixel, and not from how many ticks the
// width holds: resizing keeps the scale, so it shows more or fewer ticks
// at the same spacing, and only zooming changes the spacing.
qreal GraphView::xStep() const
{
    return width() > 0 ? ticksFor(m_xLog, m_xMin, m_xMax, width(), XTickSpacing).step : 1;
}

qreal GraphView::yStep() const
{
    return height() > 0 ? ticksFor(m_yLog, m_yMin, m_yMax, height(), YTickSpacing).step : 1;
}

void GraphView::paintGrid(QPainter *painter)
{
    const Ticks xTicks = ticksIn(m_axes, 0, m_xLog, m_xMin, m_xMax, width(), XTickSpacing);
    const Ticks yTicks = ticksIn(m_axes, 1, m_yLog, m_yMin, m_yMax, height(), YTickSpacing);
    const QFontMetricsF metrics(m_font);
    // Log axes have no zero to cross at.
    const bool xAxisVisible = !m_yLog && m_yMin <= 0 && m_yMax >= 0;
    const bool yAxisVisible = !m_xLog && m_xMin <= 0 && m_xMax >= 0;
    // Labels sit next to the axes, or along the edge when the axis is off-screen.
    const qreal axisY = xAxisVisible ? toPixelY(0) : (m_yMax < 0 ? 0 : height());
    const qreal axisX = yAxisVisible ? toPixelX(0) : (m_xMin > 0 ? 0 : width());

    if (m_showGrid) {
        QColor minor = m_gridColor;
        minor.setAlphaF(minor.alphaF() * 0.5f);
        auto lines = [&](const QList<qreal> &xs, const QList<qreal> &ys) {
            for (qreal x : xs) {
                const qreal px = std::round(toPixelX(x)) + 0.5;
                painter->drawLine(QPointF(px, 0), QPointF(px, height()));
            }
            for (qreal y : ys) {
                const qreal py = std::round(toPixelY(y)) + 0.5;
                painter->drawLine(QPointF(0, py), QPointF(width(), py));
            }
        };
        painter->setPen(QPen(minor, 1));
        lines(xTicks.minor, yTicks.minor);
        painter->setPen(QPen(m_gridColor, 1));
        lines(xTicks.major, yTicks.major);
    }

    painter->setPen(QPen(m_axisColor, 1.5));
    if (xAxisVisible)
        painter->drawLine(QPointF(0, axisY), QPointF(width(), axisY));
    if (yAxisVisible)
        painter->drawLine(QPointF(axisX, 0), QPointF(axisX, height()));
}

void GraphView::paintTickLabels(QPainter *painter, bool backed)
{
    const Ticks xTicks = ticksIn(m_axes, 0, m_xLog, m_xMin, m_xMax, width(), XTickSpacing);
    const Ticks yTicks = ticksIn(m_axes, 1, m_yLog, m_yMin, m_yMax, height(), YTickSpacing);
    const QFontMetricsF metrics(m_font);
    const bool xAxisVisible = !m_yLog && m_yMin <= 0 && m_yMax >= 0;
    const bool yAxisVisible = !m_xLog && m_xMin <= 0 && m_xMax >= 0;
    const qreal axisY = xAxisVisible ? toPixelY(0) : (m_yMax < 0 ? 0 : height());
    const qreal axisX = yAxisVisible ? toPixelX(0) : (m_xMin > 0 ? 0 : width());
    // One 0 where the axes cross, unless a script labels the ticks.
    const bool corner = xAxisVisible && yAxisVisible && xTicks.labels.isEmpty() && yTicks.labels.isEmpty();
    auto label = [](const Ticks &ticks, qsizetype k) {
        if (k < ticks.labels.size())
            return ticks.labels[k];
        return ticks.decades ? decadeLabel(ticks.major[k]) : tickLabel(ticks.major[k], ticks.step);
    };
    // Over bars, images and the like, on a patch of the background.
    QColor backing = m_backgroundColor;
    backing.setAlphaF(0.75f);
    auto draw = [&](const QRectF &rect, int flags, const QString &text) {
        if (backed) {
            const QRectF used = metrics.boundingRect(rect, flags, text).adjusted(-2, 0, 2, 0);
            painter->fillRect(used, backing);
        }
        painter->drawText(rect, flags, text);
    };
    painter->setPen(m_textColor);
    const qreal labelY = xAxisVisible ? axisY + 4 : (m_yMax < 0 ? 4 : height() - metrics.height() - 4);
    for (qsizetype k = 0; k < xTicks.major.size(); ++k) {
        const qreal x = xTicks.major[k];
        if (corner && std::fabs(x) < xTicks.step / 1000)
            continue;
        const QString text = label(xTicks, k);
        const qreal px = toPixelX(x);
        // A label half outside the view is left out.
        if (px < metrics.horizontalAdvance(text) / 2 || px > width() - metrics.horizontalAdvance(text) / 2)
            continue;
        draw(QRectF(px - 60, labelY, 120, metrics.height()), Qt::AlignHCenter | Qt::AlignTop, text);
    }
    for (qsizetype k = 0; k < yTicks.major.size(); ++k) {
        const qreal y = yTicks.major[k];
        if (corner && std::fabs(y) < yTicks.step / 1000)
            continue;
        const QString text = label(yTicks, k);
        const qreal py = toPixelY(y);
        if (py < metrics.height() / 2 || py > height() - metrics.height() / 2)
            continue;
        const qreal w = metrics.horizontalAdvance(text) + 8;
        QRectF rect(axisX - w, py - metrics.height() / 2, w - 4, metrics.height());
        if (!yAxisVisible && m_xMin > 0)
            rect.moveLeft(4);
        else if (rect.left() < 0)
            rect.moveLeft(axisX + 4);
        draw(rect, Qt::AlignRight | Qt::AlignVCenter, text);
    }
    if (corner)
        draw(QRectF(axisX - 44, axisY + 4, 40, metrics.height()), Qt::AlignRight | Qt::AlignTop, u"0"_s);
}

QPointF GraphView::toPixel(QPointF point) const
{
    return {toPixelX(point.x()), toPixelY(point.y())};
}

void GraphView::paintCurves(QPainter *painter)
{
    const qreal limit = height() * 10;
    const qreal reach = width() * 10;
    auto bounded = [&](QPointF pixel) {
        return QPointF(qBound(-reach, pixel.x(), reach), qBound(-limit, pixel.y(), limit));
    };
    auto finite = [](QPointF pixel) { return std::isfinite(pixel.x()) && std::isfinite(pixel.y()); };
    auto paintImplicit = [&](const Curve &curve) {
        QPainterPath path;
        for (const QPolygonF &line : implicitLines(curve)) {
            path.moveTo(toPixel(line.first()));
            for (qsizetype k = 1; k < line.size(); ++k)
                path.lineTo(toPixel(line[k]));
        }
        painter->setPen(QPen(ink(curve.color), curve.width, curve.pen, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(path);
    };
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (curve.visible && curve.region) {
            painter->drawImage(QPointF(0, 0), regionImage(curve));
            painter->save();
            painter->setClipRegion(curve.regionClip, Qt::IntersectClip);
            for (const Curve &edge : curve.edges) {
                if (edge.implicit)
                    paintImplicit(edge);
            }
            painter->restore();
            continue;
        }
        if (curve.visible && curve.implicit) {
            paintImplicit(curve);
            continue;
        }
        if (!curve.visible || (!curve.data && !curve.expr))
            continue;
        const QColor color = ink(curve.color);
        QColor face = color;
        face.setAlphaF(float(curve.faceAlpha));
        const QColor edge = curve.edgeColor.isValid() ? curve.edgeColor : color.darker(140);
        QPainterPath path;
        QList<QPointF> markers;
        QList<qsizetype> indices;

        if (curve.kind == Axes::Kind::Image) {
            paintImage(painter, curve);
            continue;
        }
        if (curve.kind == Axes::Kind::Contour || curve.kind == Axes::Kind::ContourFill) {
            paintContours(painter, curve);
            continue;
        }

        if (curve.kind == Axes::Kind::Bar) {
            // A bar from a log axis' missing zero starts at its edge.
            auto edgeX = [&](qreal x) {
                const qreal px = toPixelX(x);
                return std::isfinite(px) ? qBound(-reach, px, reach) : -1.0;
            };
            auto edgeY = [&](qreal y) {
                const qreal py = toPixelY(y);
                return std::isfinite(py) ? qBound(-limit, py, limit) : height() + 1;
            };
            painter->setPen(edge.alpha() == 0 ? QPen(Qt::NoPen) : QPen(edge, 1));
            painter->setBrush(face);
            for (const QRectF &bar : curve.bars) {
                const QRectF pixels = QRectF(QPointF(edgeX(bar.left()), edgeY(bar.top())),
                                             QPointF(edgeX(bar.right()), edgeY(bar.bottom())))
                                          .normalized();
                painter->drawRect(pixels);
            }
            continue;
        }

        if (curve.kind == Axes::Kind::Area) {
            // Each run of points without a gap is one patch between its
            // top and bottom edges.
            auto patch = [&](qsizetype from, qsizetype to) {
                if (to - from < 1)
                    return;
                QPolygonF polygon;
                for (qsizetype k = from; k <= to; ++k)
                    polygon.append(bounded(toPixel(curve.points[k])));
                for (qsizetype k = to; k >= from; --k) {
                    const qreal py = toPixelY(curve.lower[k]);
                    polygon.append(bounded(QPointF(toPixelX(curve.points[k].x()),
                                                   std::isfinite(py) ? py : height() + 1)));
                }
                painter->setPen(edge.alpha() == 0 ? QPen(Qt::NoPen) : QPen(edge, 1));
                painter->setBrush(face);
                painter->drawPolygon(polygon);
            };
            qsizetype start = -1;
            for (qsizetype k = 0; k <= curve.points.size(); ++k) {
                const bool good = k < curve.points.size() && finite(toPixel(curve.points[k]))
                                  && k < curve.lower.size();
                if (good && start < 0)
                    start = k;
                if (!good && start >= 0) {
                    patch(start, k - 1);
                    start = -1;
                }
            }
            continue;
        }

        if (curve.data) {
            bool penDown = false;
            QPointF last;
            for (qsizetype k = 0; k < curve.points.size(); ++k) {
                const QPointF pixel = toPixel(curve.points[k]);
                if (!finite(pixel)) {
                    penDown = false;
                    continue;
                }
                const QPointF at = bounded(pixel);
                // A parametric curve's leap across the view, as tan has,
                // is not drawn.
                if (curve.shape != CurveShape::Function && penDown
                    && QLineF(last, at).length() > 2 * (width() + height()))
                    penDown = false;
                if (curve.kind == Axes::Kind::Stem) {
                    const qreal base = toPixelY(curve.baseline);
                    path.moveTo(at.x(), std::isfinite(base) ? qBound(-limit, base, limit) : height() + 1);
                    path.lineTo(at);
                } else if (!penDown) {
                    path.moveTo(at);
                } else if (curve.kind == Axes::Kind::Stairs) {
                    // Level until the next x, then up or down to it.
                    path.lineTo(at.x(), last.y());
                    path.lineTo(at);
                } else {
                    path.lineTo(at);
                }
                penDown = true;
                last = at;
                if (!curve.marker.isNull()) {
                    markers.append(at);
                    indices.append(k);
                }
            }
            if (curve.kind == Axes::Kind::Stem) {
                // The line the stems stand on, across the view.
                const qreal base = toPixelY(curve.baseline);
                if (std::isfinite(base) && base >= 0 && base <= height()) {
                    painter->setPen(QPen(m_axisColor, 1));
                    painter->drawLine(QPointF(0, base), QPointF(width(), base));
                }
            }
        } else {
            // Across the view, or the part of it the curve's interval covers.
            qreal t0 = tx(m_xMin);
            qreal t1 = tx(m_xMax);
            if (std::isfinite(curve.from) && std::isfinite(tx(curve.from)))
                t0 = std::max(t0, tx(curve.from));
            if (std::isfinite(curve.to) && std::isfinite(tx(curve.to)))
                t1 = std::min(t1, tx(curve.to));
            if (!(t1 > t0))
                continue;
            const int samples = qMax(2, int((toPixelX(fromTx(t1)) - toPixelX(fromTx(t0))) * 2));
            bool penDown = false;
            qreal lastPy = 0;
            for (int i = 0; i <= samples; ++i) {
                const qreal x = fromTx(t0 + (t1 - t0) * i / samples);
                const qreal y = sample(curve, x);
                qreal py = toPixelY(y);
                if (!std::isfinite(py)) {
                    penDown = false;
                    continue;
                }
                const qreal px = toPixelX(x);
                // A jump from far above to far below the view is an asymptote,
                // not a line to draw across it.
                const bool jump = penDown && ((lastPy < -height() && py > 2 * height())
                                              || (lastPy > 2 * height() && py < -height()));
                py = qBound(-limit, py, limit);
                if (!penDown || jump) {
                    path.moveTo(px, py);
                    penDown = true;
                } else {
                    path.lineTo(px, py);
                }
                lastPy = py;
            }
            if (!curve.marker.isNull()) {
                for (int i = 0; i < CurveMarkers; ++i) {
                    const qreal x = fromTx(t0 + (t1 - t0) * i / (CurveMarkers - 1));
                    const qreal py = toPixelY(sample(curve, x));
                    if (std::isfinite(py)) {
                        markers.append({toPixelX(x), py});
                        indices.append(-1);
                    }
                }
            }
        }
        if (curve.pen != Qt::NoPen && curve.kind != Axes::Kind::Scatter) {
            const bool dashed = curve.pen != Qt::SolidLine;
            painter->setPen(QPen(color, curve.width, curve.pen, dashed ? Qt::FlatCap : Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(path);
        }
        paintMarkers(painter, curve, markers, indices);
    }
}

// Cell by cell, without smoothing, each cell its value's color.
void GraphView::paintImage(QPainter *painter, const Curve &curve)
{
    if (curve.image.isNull())
        return;
    const QPointF from = toPixel(curve.extent.topLeft());
    const QPointF to = toPixel(curve.extent.bottomRight());
    if (!std::isfinite(from.x()) || !std::isfinite(from.y()) || !std::isfinite(to.x()) || !std::isfinite(to.y()))
        return;
    const qreal cellWidth = (to.x() - from.x()) / curve.image.width();
    const qreal cellHeight = (to.y() - from.y()) / curve.image.height();
    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
    // The first row at the extent's top, which is down the view unless y
    // runs downwards.
    painter->translate(from);
    painter->scale(cellWidth, cellHeight);
    painter->drawImage(QPointF(0, 0), curve.image);
    painter->restore();
    if (!curve.cellText)
        return;
    // Each cell's value, where it fits, in black or white by the cell.
    const QFontMetricsF metrics(m_font);
    for (int r = 0; r < curve.image.height(); ++r) {
        for (int c = 0; c < curve.image.width(); ++c) {
            const double value = curve.values.value(qsizetype(r) * curve.image.width() + c, std::nan(""));
            if (!std::isfinite(value))
                continue;
            const QRectF cell = QRectF(from + QPointF(c * cellWidth, r * cellHeight), QSizeF(cellWidth, cellHeight))
                                    .normalized();
            if (!cell.intersects(boundingRect()))
                continue;
            const QString text = QString::number(value, 'g', 4);
            if (metrics.horizontalAdvance(text) + 4 > cell.width() || metrics.height() > cell.height())
                continue;
            const QColor color = curve.image.pixelColor(c, r);
            painter->setPen(color.alpha() > 0 && color.lightnessF() < 0.5f ? Qt::white : Qt::black);
            painter->drawText(cell, Qt::AlignCenter, text);
        }
    }
}

// Bands first, then the lines over them, with the levels along them
// for ShowText.
void GraphView::paintContours(QPainter *painter, const Curve &curve)
{
    auto pathOf = [this](const QList<QPolygonF> &shapes, bool closed) {
        QPainterPath path;
        for (const QPolygonF &shape : shapes) {
            QPolygonF pixels;
            pixels.reserve(shape.size());
            for (const QPointF &p : shape)
                pixels.append(toPixel(p));
            path.addPolygon(pixels);
            if (closed)
                path.closeSubpath();
        }
        return path;
    };
    for (qsizetype k = 0; k < curve.fills.size(); ++k) {
        QColor color = curve.fillColors.value(k);
        color.setAlphaF(color.alphaF() * float(curve.faceAlpha));
        QPainterPath path = pathOf(curve.fills[k].shapes, true);
        path.setFillRule(Qt::WindingFill);
        // An edge of the face's own color hides the seams between patches,
        // where they would let the background through.
        painter->setPen(curve.faceAlpha < 1 ? QPen(Qt::NoPen) : QPen(color, 1));
        painter->setBrush(color);
        painter->drawPath(path);
    }
    if (curve.pen == Qt::NoPen)
        return;
    painter->setBrush(Qt::NoBrush);
    const bool dashed = curve.pen != Qt::SolidLine;
    const QFontMetricsF metrics(m_font);
    for (qsizetype k = 0; k < curve.lines.size(); ++k) {
        const QColor color = ink(curve.levelColors ? curve.lineColors.value(k) : curve.color);
        painter->setPen(QPen(color, curve.width, curve.pen, dashed ? Qt::FlatCap : Qt::RoundCap, Qt::RoundJoin));
        painter->drawPath(pathOf(curve.lines[k].shapes, false));
        if (!curve.showText)
            continue;
        const QString text = QString::number(curve.lines[k].value, 'g', 4);
        const qreal textWidth = metrics.horizontalAdvance(text);
        for (const QPolygonF &shape : curve.lines[k].shapes) {
            // Halfway along a line long enough to carry its level.
            qreal length = 0;
            QList<QPointF> pixels;
            for (const QPointF &p : shape) {
                const QPointF pixel = toPixel(p);
                if (!pixels.isEmpty())
                    length += QLineF(pixels.last(), pixel).length();
                pixels.append(pixel);
            }
            if (length < textWidth * 4)
                continue;
            qreal walked = 0;
            QPointF middle = pixels.first();
            for (qsizetype i = 1; i < pixels.size(); ++i) {
                const qreal step = QLineF(pixels[i - 1], pixels[i]).length();
                if (walked + step >= length / 2) {
                    middle = pixels[i - 1] + (pixels[i] - pixels[i - 1]) * ((length / 2 - walked) / step);
                    break;
                }
                walked += step;
            }
            if (!boundingRect().contains(middle))
                continue;
            const QRectF box(middle.x() - textWidth / 2 - 2, middle.y() - metrics.height() / 2, textWidth + 4,
                             metrics.height());
            painter->fillRect(box, m_backgroundColor);
            painter->setPen(m_textColor);
            painter->drawText(box, Qt::AlignCenter, text);
            painter->setPen(QPen(color, curve.width, curve.pen, dashed ? Qt::FlatCap : Qt::RoundCap, Qt::RoundJoin));
        }
    }
}

void GraphView::paintMarkers(QPainter *painter, const Curve &curve, const QList<QPointF> &pixels,
                             const QList<qsizetype> &indices)
{
    if (curve.marker.isNull())
        return;
    const QColor color = ink(curve.color);
    for (qsizetype k = 0; k < pixels.size(); ++k) {
        const qsizetype index = indices.value(k, -1);
        const qreal size = index >= 0 && index < curve.sizes.size() ? curve.sizes[index] : curve.markerSize;
        const QColor own = index >= 0 && index < curve.colors.size() ? curve.colors[index] : color;
        const QColor edge = curve.markerEdge.isValid() ? curve.markerEdge : own;
        const QColor face = curve.markerFill ? own : curve.markerFace;
        const QRectF bounds = boundingRect().adjusted(-size, -size, size, size);
        if (bounds.contains(pixels[k]))
            PlotStyle::drawMarker(painter, pixels[k], curve.marker, size, edge, face);
    }
}

void GraphView::paintHover(QPainter *painter)
{
    const qreal x = m_hoverX;
    const qreal px = toPixelX(x);
    if (!m_polar) {
        painter->setPen(QPen(m_axisColor, 1, Qt::DashLine));
        painter->drawLine(QPointF(px, 0), QPointF(px, height()));
    }

    const QFontMetricsF metrics(m_font);
    QStringList lines;
    QList<QColor> colors;
    if (!m_polar) {
        lines.append(u"x = %1"_s.arg(QString::number(x, 'g', 6)));
        colors.append(m_textColor);
    }
    auto dot = [&](QPointF at, const QColor &color) {
        painter->setPen(QPen(m_backgroundColor, 2));
        painter->setBrush(color);
        painter->drawEllipse(at, 4, 4);
    };
    auto number = [](qreal v) { return QString::number(v, 'g', 6); };
    // A marked point under the pointer says what it is.
    if (m_showPoints && !m_polar) {
        for (const SpecialPoint &point : specialPoints()) {
            const QPointF d = toPixel(point.at) - m_hoverPos;
            if (d.x() * d.x() + d.y() * d.y() > HoverReach * HoverReach)
                continue;
            static const QHash<QString, QString> names = {
                {u"zero"_s, tr("Zero")}, {u"maximum"_s, tr("Maximum")}, {u"minimum"_s, tr("Minimum")},
                {u"intersection"_s, tr("Intersection")}};
            lines.append(u"%1 (%2, %3)"_s.arg(names.value(point.kind), number(point.at.x()), number(point.at.y())));
            colors.append(ink(point.color));
        }
    }
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible)
            continue;
        const QColor color = ink(curve.color);
        if (curve.kind == Axes::Kind::Image) {
            // The cell under the pointer.
            const qsizetype columns = curve.image.width();
            const qsizetype rows = curve.image.height();
            const QPointF at(fromPixelX(m_hoverPos.x()), fromPixelY(m_hoverPos.y()));
            if (columns > 0 && rows > 0 && curve.extent.contains(at)) {
                const qsizetype c = std::min(columns - 1, qsizetype((at.x() - curve.extent.left())
                                                                    / curve.extent.width() * columns));
                const qsizetype r = std::min(rows - 1, qsizetype((at.y() - curve.extent.top())
                                                                 / curve.extent.height() * rows));
                const double value = curve.values.value(r * columns + c, std::nan(""));
                const qreal cx = curve.extent.left() + (c + 0.5) * curve.extent.width() / columns;
                const qreal cy = curve.extent.top() + (r + 0.5) * curve.extent.height() / rows;
                lines.append(u"(%1, %2): %3"_s.arg(number(cx), number(cy), number(value)));
                colors.append(m_textColor);
            }
            continue;
        }
        if (curve.kind == Axes::Kind::Bar) {
            // The bar under the pointer.
            for (qsizetype k = 0; k < curve.bars.size(); ++k) {
                const QRectF &bar = curve.bars[k];
                const QRectF pixels = QRectF(toPixel(bar.topLeft()), toPixel(bar.bottomRight())).normalized();
                if (pixels.contains(m_hoverPos)) {
                    // Which point the bar belongs to: its middle along the bars.
                    const QPointF *point = nullptr;
                    for (const QPointF &p : curve.points) {
                        if (bar.contains(p) || std::fabs(p.x() - bar.center().x()) < 1e-9
                            || std::fabs(p.y() - bar.center().y()) < 1e-9) {
                            point = &p;
                            break;
                        }
                    }
                    if (point) {
                        lines.append(u"(%1, %2)"_s.arg(number(point->x()), number(point->y())));
                        colors.append(color);
                    }
                    break;
                }
            }
            continue;
        }
        if (curve.data) {
            // The point of the series nearest the pointer, if near enough.
            qreal best = HoverReach * HoverReach;
            const QPointF *nearest = nullptr;
            qsizetype nearestIndex = -1;
            for (qsizetype i = 0; i < curve.points.size(); ++i) {
                const QPointF &p = curve.points[i];
                const QPointF d = toPixel(p) - m_hoverPos;
                const qreal distance = d.x() * d.x() + d.y() * d.y();
                if (distance < best) {
                    best = distance;
                    nearest = &p;
                    nearestIndex = i;
                }
            }
            if (nearest) {
                dot(toPixel(*nearest), color);
                const bool drawnOver = (curve.shape == CurveShape::Parametric || curve.shape == CurveShape::Polar)
                                       && !curve.parts.isEmpty() && curve.points.size() > 1;
                if (drawnOver) {
                    // Where along it: the t of x(t) and y(t), the θ of r(θ).
                    const qreal t = curve.parameterFrom
                                    + (curve.parameterTo - curve.parameterFrom) * nearestIndex
                                          / (curve.points.size() - 1);
                    const bool degrees = m_calculator && m_calculator->angleUnit() == Calculator::Degrees;
                    const QString name = curve.parameters.value(0);
                    const QString at = name == u"theta"_s ? u"θ"_s : name;
                    if (curve.shape == CurveShape::Polar) {
                        lines.append(u"%1 = %2%3, r = %4"_s.arg(at, number(t), degrees ? u"°"_s : QString(),
                                                                 number(partsAt(curve, t).value(0))));
                    } else {
                        lines.append(u"%1 = %2: (%3, %4)"_s.arg(at, number(t), number(nearest->x()),
                                                                number(nearest->y())));
                    }
                } else if (m_polar) {
                    qreal angle = qRadiansToDegrees(std::atan2(nearest->y(), nearest->x()));
                    if (angle < 0)
                        angle += 360;
                    lines.append(u"θ = %1°, r = %2"_s.arg(number(angle), number(std::hypot(nearest->x(), nearest->y()))));
                } else {
                    lines.append(u"(%1, %2)"_s.arg(number(nearest->x()), number(nearest->y())));
                }
                colors.append(color);
            }
            continue;
        }
        if (curve.implicit) {
            // The point of its lines nearest the pointer.
            qreal best = HoverReach * HoverReach;
            std::optional<QPointF> nearest;
            for (const QPolygonF &line : implicitLines(curve)) {
                for (const QPointF &p : line) {
                    const QPointF d = toPixel(p) - m_hoverPos;
                    const qreal distance = d.x() * d.x() + d.y() * d.y();
                    if (distance < best) {
                        best = distance;
                        nearest = p;
                    }
                }
            }
            if (nearest) {
                dot(toPixel(*nearest), color);
                lines.append(u"(%1, %2)"_s.arg(number(nearest->x()), number(nearest->y())));
                colors.append(color);
            }
            continue;
        }
        if (!curve.expr)
            continue;
        const qreal y = sample(curve, x);
        if (!std::isfinite(y))
            continue;
        const qreal py = toPixelY(y);
        if (py >= 0 && py <= height())
            dot(QPointF(px, py), color);
        lines.append(u"y = %1"_s.arg(number(y)));
        colors.append(color);
    }
    if (lines.isEmpty())
        return;
    qreal w = 0;
    for (const QString &line : lines)
        w = qMax(w, metrics.horizontalAdvance(line));
    const qreal lineHeight = metrics.height();
    QRectF box(0, 0, w + 16, lineHeight * lines.size() + 10);
    box.moveTopLeft(QPointF(m_hoverPos.x() + 14, m_hoverPos.y() + 14));
    if (box.right() > width())
        box.moveRight(m_hoverPos.x() - 14);
    if (box.bottom() > height())
        box.moveBottom(m_hoverPos.y() - 14);
    QColor fill = m_backgroundColor;
    fill.setAlpha(230);
    painter->setPen(QPen(m_gridColor, 1));
    painter->setBrush(fill);
    painter->drawRoundedRect(box, 4, 4);
    for (int i = 0; i < lines.size(); ++i) {
        painter->setPen(colors[i]);
        painter->drawText(QRectF(box.left() + 8, box.top() + 5 + i * lineHeight, w, lineHeight),
                          Qt::AlignLeft | Qt::AlignVCenter, lines[i]);
    }
}

void GraphView::mousePressEvent(QMouseEvent *event)
{
    // Dragging turns 3D axes, as MATLAB's rotate3d does.
    m_rotating = m_threeD;
    m_dragAzimuth = m_azimuth;
    m_dragElevation = m_elevation;
    m_dragging = !m_polar && !m_threeD;
    m_dragStart = event->position();
    m_dragTx = tx(m_xMin);
    m_dragTy = ty(m_yMin);
    event->accept();
}

void GraphView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_rotating) {
        const QPointF delta = event->position() - m_dragStart;
        // What is in front follows the pointer.
        m_azimuth = m_dragAzimuth - delta.x() * 0.4;
        m_elevation = std::clamp(m_dragElevation + delta.y() * 0.4, -90.0, 90.0);
        m_userView = true;
        emit rangeChanged();
        update();
        return;
    }
    if (!m_dragging)
        return;
    const QPointF delta = event->position() - m_dragStart;
    const qreal xRange = tx(m_xMax) - tx(m_xMin);
    const qreal yRange = ty(m_yMax) - ty(m_yMin);
    const qreal dx = delta.x() / width() * xRange;
    const qreal dy = (m_yReverse ? -1 : 1) * delta.y() / height() * yRange;
    setRange(fromTx(m_dragTx - dx), fromTx(m_dragTx - dx + xRange), fromTy(m_dragTy + dy),
             fromTy(m_dragTy + dy + yRange));
    m_hoverPos = event->position();
    m_hoverX = fromPixelX(m_hoverPos.x());
    emit hoverChanged();
}

void GraphView::mouseReleaseEvent(QMouseEvent *event)
{
    m_dragging = false;
    m_rotating = false;
    event->accept();
}

void GraphView::mouseDoubleClickEvent(QMouseEvent *event)
{
    resetView();
    event->accept();
}

void GraphView::wheelEvent(QWheelEvent *event)
{
    const qreal steps = event->angleDelta().y() / 120.0;
    if (steps == 0)
        return;
    zoomAt(std::pow(0.85, steps), event->position());
    m_hoverX = fromPixelX(event->position().x());
    emit hoverChanged();
    event->accept();
}

void GraphView::hoverMoveEvent(QHoverEvent *event)
{
    m_hovering = true;
    m_hoverPos = event->position();
    m_hoverX = fromPixelX(m_hoverPos.x());
    emit hoverChanged();
    update();
}

void GraphView::hoverLeaveEvent(QHoverEvent *)
{
    m_hovering = false;
    emit hoverChanged();
    update();
}

void GraphView::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() == oldGeometry.size())
        return;
    // The axes' own view fits its new size, until the user moves it.
    if (m_fitting && !m_userView) {
        fit();
        return;
    }
    // Keep the scale, show more or less of the plane.
    if (oldGeometry.width() > 0 && oldGeometry.height() > 0) {
        const qreal xScale = (tx(m_xMax) - tx(m_xMin)) / oldGeometry.width();
        const qreal yScale = (ty(m_yMax) - ty(m_yMin)) / oldGeometry.height();
        const qreal xCenter = (tx(m_xMin) + tx(m_xMax)) / 2;
        const qreal yCenter = (ty(m_yMin) + ty(m_yMax)) / 2;
        applyRange(fromTx(xCenter - xScale * newGeometry.width() / 2),
                   fromTx(xCenter + xScale * newGeometry.width() / 2),
                   fromTy(yCenter - yScale * newGeometry.height() / 2),
                   fromTy(yCenter + yScale * newGeometry.height() / 2));
    }
}
