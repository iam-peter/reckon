#include "GraphView.h"

#include "PlotStyle.h"
#include "core/Calculator.h"
#include "core/Environment.h"

#include <QFontMetricsF>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

// Ticks are about this far apart, in pixels.
constexpr qreal XTickSpacing = 70;
constexpr qreal YTickSpacing = 50;
// The points an expression is sampled at to find its extent, and the
// markers along a curve of an expression.
constexpr int FitSamples = 200;
constexpr int CurveMarkers = 25;
// How near the pointer a point of data must be to have its values shown.
constexpr qreal HoverReach = 12;

// The step nearest `rough` that is 1, 2 or 5 times a power of ten.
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
    if (m_figure)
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

void GraphView::setFigure(Figure *figure)
{
    if (m_figure == figure)
        return;
    if (m_figure)
        disconnect(m_figure, nullptr, this, nullptr);
    m_figure = figure;
    if (m_figure)
        connect(m_figure, &Figure::changed, this, &GraphView::scheduleSync);
    emit figureChanged();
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

// A script changes the figure a command at a time; the graph follows
// once it is done.
void GraphView::scheduleSync()
{
    if (m_syncQueued)
        return;
    m_syncQueued = true;
    QMetaObject::invokeMethod(this, [this] {
        m_syncQueued = false;
        syncFigure();
    }, Qt::QueuedConnection);
}

void GraphView::syncFigure()
{
    const bool wasFitting = m_fitting;
    m_fitting = fitting();
    const bool xLog = m_figure && m_figure->xLog();
    const bool yLog = m_figure && m_figure->yLog();
    const bool scalesChanged = xLog != m_xLog || yLog != m_yLog;
    m_xLog = xLog;
    m_yLog = yLog;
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
    return m_figure && m_figure->fitted();
}

void GraphView::compile()
{
    m_compiled.clear();
    QStringList errors;
    auto parse = [this](Curve &curve) {
        if (curve.expression.isEmpty() || !m_calculator)
            return;
        try {
            curve.expr = parseExpression(curve.expression, m_calculator->environment().callPredicate());
        } catch (const CalcError &error) {
            curve.error = error.message;
        }
    };
    for (const QVariant &variant : std::as_const(m_curves)) {
        const QVariantMap map = variant.toMap();
        Curve curve;
        curve.expression = map.value(u"expression"_s).toString().trimmed();
        curve.color = map.value(u"color"_s).value<QColor>();
        curve.visible = map.value(u"visible"_s, true).toBool();
        parse(curve);
        errors.append(curve.error);
        m_compiled.append(curve);
    }
    if (m_figure) {
        const QList<Figure::Series> &series = m_figure->series();
        for (qsizetype i = 0; i < series.size(); ++i) {
            const Figure::Series &one = series[i];
            Curve curve;
            curve.data = one.isData;
            if (one.isData)
                curve.points = one.points;
            else
                curve.expression = one.expression.trimmed();
            curve.from = one.from;
            curve.to = one.to;
            curve.color = one.color.isEmpty() ? QColor() : QColor::fromString(one.color);
            if (!curve.color.isValid() && !m_seriesColors.isEmpty())
                curve.color = m_seriesColors[i % m_seriesColors.size()];
            if (!curve.color.isValid())
                curve.color = m_axisColor;
            curve.pen = PlotStyle::penStyle(one.lineStyle);
            // Points, as MATLAB has them, to pixels.
            curve.width = one.lineWidth * 4 / 3;
            curve.marker = one.marker.isEmpty() ? QChar() : one.marker[0];
            curve.markerSize = one.markerSize * 4 / 3;
            curve.markerEdge = one.markerEdge.isEmpty() ? QColor()
                               : one.markerEdge == u"none" ? QColor(Qt::transparent)
                                                           : QColor::fromString(one.markerEdge);
            curve.markerFace = one.markerFace == u"none" ? QColor() : QColor::fromString(one.markerFace);
            parse(curve);
            errors.append(curve.error);
            m_compiled.append(curve);
        }
    }
    if (m_errors != errors) {
        m_errors = errors;
        emit errorsChanged();
    }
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
    if (fitting()) {
        fit();
        return;
    }
    const qreal aspect = width() > 0 && height() > 0 ? height() / width() : 0.6;
    applyRange(-10, 10, -10 * aspect, 10 * aspect);
}

void GraphView::fit()
{
    QList<double> limits = m_figure ? m_figure->limits() : QList<double>(4, None);
    const bool tight = m_figure && m_figure->tight();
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
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible)
            continue;
        if (curve.data) {
            for (const QPointF &p : curve.points) {
                if (usable(m_xLog, p.x()) && usable(m_yLog, p.y()))
                    extend(p.x());
            }
        } else if (curve.expr) {
            const bool bounded = std::isfinite(curve.from) && std::isfinite(curve.to);
            extend(bounded ? curve.from : (m_xLog ? 0.1 : -5));
            extend(bounded ? curve.to : (m_xLog ? 10 : 5));
        }
    }
    const auto [x0, x1] = span(m_xLog, lo, hi, limits[0], limits[1], tight, width(), XTickSpacing);

    // Along y the data, and the expressions sampled across x, leaving out
    // the far reaches of asymptotes.
    lo = qInf();
    hi = -qInf();
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible)
            continue;
        if (curve.data) {
            for (const QPointF &p : curve.points) {
                if (usable(m_xLog, p.x()) && usable(m_yLog, p.y()))
                    extend(p.y());
            }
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
    if (m_figure && m_figure->equal() && !m_xLog && !m_yLog && width() > 0 && height() > 0) {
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
    const qreal x = tx(fromPixelX(center.x()));
    const qreal y = ty(fromPixelY(center.y()));
    const qreal xRange = (tx(m_xMax) - tx(m_xMin)) * factor;
    const qreal yRange = (ty(m_yMax) - ty(m_yMin)) * factor;
    if (xRange < 1e-9 || yRange < 1e-9 || xRange > (m_xLog ? 300 : 1e12) || yRange > (m_yLog ? 300 : 1e12))
        return;
    const qreal fx = width() > 0 ? center.x() / width() : 0.5;
    const qreal fy = height() > 0 ? 1 - center.y() / height() : 0.5;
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
    return height() - (ty(y) - ty(m_yMin)) / (ty(m_yMax) - ty(m_yMin)) * height();
}

qreal GraphView::fromPixelX(qreal px) const
{
    return width() > 0 ? fromTx(tx(m_xMin) + px / width() * (tx(m_xMax) - tx(m_xMin))) : m_xMin;
}

qreal GraphView::fromPixelY(qreal py) const
{
    return height() > 0 ? fromTy(ty(m_yMax) - py / height() * (ty(m_yMax) - ty(m_yMin))) : m_yMax;
}

Number GraphView::sample(const Curve &curve, qreal x) const
{
    if (!curve.expr || !m_calculator)
        return std::nan("");
    if ((std::isfinite(curve.from) && x < curve.from) || (std::isfinite(curve.to) && x > curve.to))
        return std::nan("");
    try {
        return m_calculator->environment().evaluateWith(curve.expr, u"x"_s, x);
    } catch (const CalcError &) {
        return std::nan("");
    }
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
    paintGrid(painter);
    paintCurves(painter);
    if (m_hovering)
        paintHover(painter);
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
    const Ticks xTicks = ticksFor(m_xLog, m_xMin, m_xMax, width(), XTickSpacing);
    const Ticks yTicks = ticksFor(m_yLog, m_yMin, m_yMax, height(), YTickSpacing);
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

    auto label = [](const Ticks &ticks, qreal value) {
        return ticks.decades ? decadeLabel(value) : tickLabel(value, ticks.step);
    };
    painter->setPen(m_textColor);
    const qreal labelY = xAxisVisible ? axisY + 4 : (m_yMax < 0 ? 4 : height() - metrics.height() - 4);
    for (qreal x : xTicks.major) {
        if (yAxisVisible && std::fabs(x) < xTicks.step / 1000)
            continue;
        const QString text = label(xTicks, x);
        const qreal px = toPixelX(x);
        // A label half outside the view is left out.
        if (px < metrics.horizontalAdvance(text) / 2 || px > width() - metrics.horizontalAdvance(text) / 2)
            continue;
        painter->drawText(QRectF(px - 40, labelY, 80, metrics.height()), Qt::AlignHCenter | Qt::AlignTop, text);
    }
    for (qreal y : yTicks.major) {
        if (xAxisVisible && std::fabs(y) < yTicks.step / 1000)
            continue;
        const QString text = label(yTicks, y);
        const qreal py = toPixelY(y);
        if (py < metrics.height() / 2 || py > height() - metrics.height() / 2)
            continue;
        const qreal w = metrics.horizontalAdvance(text) + 8;
        QRectF rect(axisX - w, py - metrics.height() / 2, w - 4, metrics.height());
        if (!yAxisVisible && m_xMin > 0)
            rect.moveLeft(4);
        else if (rect.left() < 0)
            rect.moveLeft(axisX + 4);
        painter->drawText(rect, Qt::AlignRight | Qt::AlignVCenter, text);
    }
    if (xAxisVisible && yAxisVisible)
        painter->drawText(QRectF(axisX - 44, axisY + 4, 40, metrics.height()), Qt::AlignRight | Qt::AlignTop, u"0"_s);
}

void GraphView::paintCurves(QPainter *painter)
{
    const qreal limit = height() * 10;
    const qreal reach = width() * 10;
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible || (!curve.data && !curve.expr))
            continue;
        QPainterPath path;
        QList<QPointF> markers;
        if (curve.data) {
            bool penDown = false;
            for (const QPointF &p : curve.points) {
                const qreal px = toPixelX(p.x());
                const qreal py = toPixelY(p.y());
                if (!std::isfinite(px) || !std::isfinite(py)) {
                    penDown = false;
                    continue;
                }
                const QPointF pixel(qBound(-reach, px, reach), qBound(-limit, py, limit));
                if (penDown)
                    path.lineTo(pixel);
                else
                    path.moveTo(pixel);
                penDown = true;
                if (!curve.marker.isNull())
                    markers.append(pixel);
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
                const Number y = sample(curve, x);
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
                    if (std::isfinite(py))
                        markers.append({toPixelX(x), py});
                }
            }
        }
        const QColor color = ink(curve.color);
        if (curve.pen != Qt::NoPen) {
            const bool dashed = curve.pen != Qt::SolidLine;
            painter->setPen(QPen(color, curve.width, curve.pen, dashed ? Qt::FlatCap : Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(path);
        }
        paintMarkers(painter, curve, markers);
    }
}

void GraphView::paintMarkers(QPainter *painter, const Curve &curve, const QList<QPointF> &pixels)
{
    if (curve.marker.isNull())
        return;
    const QColor edge = curve.markerEdge.isValid() ? curve.markerEdge : ink(curve.color);
    const QRectF bounds = boundingRect().adjusted(-curve.markerSize, -curve.markerSize, curve.markerSize,
                                                  curve.markerSize);
    for (const QPointF &pixel : pixels) {
        if (bounds.contains(pixel))
            PlotStyle::drawMarker(painter, pixel, curve.marker, curve.markerSize, edge, curve.markerFace);
    }
}

void GraphView::paintHover(QPainter *painter)
{
    const qreal x = m_hoverX;
    const qreal px = toPixelX(x);
    painter->setPen(QPen(m_axisColor, 1, Qt::DashLine));
    painter->drawLine(QPointF(px, 0), QPointF(px, height()));

    const QFontMetricsF metrics(m_font);
    QStringList lines{u"x = %1"_s.arg(QString::number(x, 'g', 6))};
    QList<QColor> colors{m_textColor};
    auto dot = [&](QPointF at, const QColor &color) {
        painter->setPen(QPen(m_backgroundColor, 2));
        painter->setBrush(color);
        painter->drawEllipse(at, 4, 4);
    };
    for (const Curve &curve : std::as_const(m_compiled)) {
        if (!curve.visible)
            continue;
        const QColor color = ink(curve.color);
        if (curve.data) {
            // The point of the series nearest the pointer, if near enough.
            qreal best = HoverReach * HoverReach;
            const QPointF *nearest = nullptr;
            for (const QPointF &p : curve.points) {
                const QPointF d = QPointF(toPixelX(p.x()), toPixelY(p.y())) - m_hoverPos;
                const qreal distance = d.x() * d.x() + d.y() * d.y();
                if (distance < best) {
                    best = distance;
                    nearest = &p;
                }
            }
            if (nearest) {
                dot(QPointF(toPixelX(nearest->x()), toPixelY(nearest->y())), color);
                lines.append(u"(%1, %2)"_s.arg(QString::number(nearest->x(), 'g', 6),
                                               QString::number(nearest->y(), 'g', 6)));
                colors.append(color);
            }
            continue;
        }
        if (!curve.expr)
            continue;
        const Number y = sample(curve, x);
        if (!std::isfinite(y))
            continue;
        const qreal py = toPixelY(y);
        if (py >= 0 && py <= height())
            dot(QPointF(px, py), color);
        lines.append(u"y = %1"_s.arg(QString::number(y, 'g', 6)));
        colors.append(color);
    }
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
    m_dragging = true;
    m_dragStart = event->position();
    m_dragTx = tx(m_xMin);
    m_dragTy = ty(m_yMin);
    event->accept();
}

void GraphView::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_dragging)
        return;
    const QPointF delta = event->position() - m_dragStart;
    const qreal xRange = tx(m_xMax) - tx(m_xMin);
    const qreal yRange = ty(m_yMax) - ty(m_yMin);
    const qreal dx = delta.x() / width() * xRange;
    const qreal dy = delta.y() / height() * yRange;
    setRange(fromTx(m_dragTx - dx), fromTx(m_dragTx - dx + xRange), fromTy(m_dragTy + dy),
             fromTy(m_dragTy + dy + yRange));
    m_hoverPos = event->position();
    m_hoverX = fromPixelX(m_hoverPos.x());
    emit hoverChanged();
}

void GraphView::mouseReleaseEvent(QMouseEvent *event)
{
    m_dragging = false;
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
    // A figure's own view fits its new size, until the user moves it.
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
