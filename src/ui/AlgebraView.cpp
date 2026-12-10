#include "AlgebraView.h"

#include "PlotStyle.h"
#include "core/Linear.h"

#include <QCursor>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

// Grid lines about this far apart in 2D, in pixels.
constexpr qreal GridSpacing = 70;
// How near the pointer an arrow's tip must be to take it.
constexpr qreal Reach = 12;
// The most lines of a matrix' grid drawn either way.
constexpr int MaxGridLines = 200;

// MATLAB's viewmtx, as GraphView's 3D axes have it: across, up, and
// towards the viewer.
struct Rows
{
    double r[3][3];
};

Rows viewRows(double azimuth, double elevation)
{
    const double az = qDegreesToRadians(azimuth);
    const double el = qDegreesToRadians(elevation);
    return {{{std::cos(az), std::sin(az), 0},
             {-std::sin(el) * std::sin(az), std::sin(el) * std::cos(az), std::cos(el)},
             {std::cos(el) * std::sin(az), -std::cos(el) * std::cos(az), std::sin(el)}}};
}

QString number(double value)
{
    return QString::number(std::fabs(value) < 1e-12 ? 0.0 : value, 'g', 12);
}

const QString Subscripts[3] = {u"₁"_s, u"₂"_s, u"₃"_s};

} // namespace

AlgebraView::AlgebraView(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    setAntialiasing(true);
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
    connect(this, &AlgebraView::styleChanged, this, &AlgebraView::scheduleRefresh);
}

void AlgebraView::setCalculator(Calculator *calculator)
{
    if (m_calculator == calculator)
        return;
    if (m_calculator)
        disconnect(m_calculator, nullptr, this, nullptr);
    m_calculator = calculator;
    if (m_calculator) {
        connect(m_calculator, &Calculator::evaluated, this, &AlgebraView::scheduleRefresh);
        connect(m_calculator, &Calculator::formatChanged, this, &AlgebraView::scheduleRefresh);
        // A new or loaded session resets the lists.
        connect(m_calculator->variables(), &QAbstractItemModel::modelReset, this, &AlgebraView::scheduleRefresh);
    }
    emit calculatorChanged();
    refresh();
}

void AlgebraView::setMode(const QString &mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    emit modeChanged();
    refresh();
    fit();
}

bool AlgebraView::threeD() const
{
    if (m_mode == u"3d"_s)
        return true;
    if (m_mode == u"2d"_s)
        return false;
    return std::any_of(m_objects.cbegin(), m_objects.cend(),
                       [](const Object &object) { return object.shown && object.size == 3; });
}

void AlgebraView::setShown(const QString &name, bool shown)
{
    if (shown)
        m_hidden.remove(name);
    else
        m_hidden.insert(name);
    refresh();
}

// Many changes at once, a session loading say, refresh once.
void AlgebraView::scheduleRefresh()
{
    if (m_refreshPending)
        return;
    m_refreshPending = true;
    QMetaObject::invokeMethod(this, &AlgebraView::refresh, Qt::QueuedConnection);
}

void AlgebraView::refresh()
{
    m_refreshPending = false;
    QList<Object> objects;
    if (m_calculator) {
        for (const auto &[name, value] : m_calculator->variableValues()) {
            Object object;
            object.name = name;
            object.value = value;
            if (value.isVector() && (value.size() == 2 || value.size() == 3)) {
                object.size = int(value.size());
            } else if (value.isSquare() && (value.rows() == 2 || value.rows() == 3)) {
                object.matrix = true;
                object.size = int(value.rows());
            } else {
                continue;
            }
            bool finite = true;
            for (qsizetype i = 0; i < value.size(); ++i)
                finite = finite && std::isfinite(value.at(i));
            if (!finite)
                continue;
            if (!m_colorIndex.contains(name))
                m_colorIndex.insert(name, int(m_colorIndex.size()));
            object.color = m_colors.isEmpty() ? QColor(0x1b, 0x7c, 0xed)
                                              : m_colors[m_colorIndex.value(name) % m_colors.size()];
            object.shown = !m_hidden.contains(name);
            object.plain = m_calculator->isPlainValue(name);
            objects.append(object);
        }
    }
    std::sort(objects.begin(), objects.end(), [](const Object &a, const Object &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });

    // Something new, unless it is being dragged into being, is brought
    // into view.
    QSet<QString> before;
    for (const Object &object : std::as_const(m_objects))
        before.insert(object.name);
    bool added = false;
    for (const Object &object : std::as_const(objects))
        added = added || !before.contains(object.name);
    const bool was3D = threeD();
    m_objects = objects;

    m_objectList.clear();
    const bool space = threeD();
    for (const Object &object : std::as_const(m_objects)) {
        QString info;
        if (!object.matrix) {
            info = u"length %1"_s.arg(m_calculator->formatValue(Linear::norm(object.value)));
        } else {
            info = u"det %1"_s.arg(m_calculator->formatValue(Linear::determinant(object.value)));
            try {
                QStringList values;
                for (Number lambda : Linear::eigenvalues(object.value))
                    values.append(m_calculator->formatValue(lambda));
                info += u" · λ %1"_s.arg(values.join(u", "_s));
            } catch (const CalcError &) {
                info += u" · complex eigenvalues"_s;
            }
        }
        m_objectList.append(QVariantMap{
            {u"name"_s, object.name},
            {u"text"_s, m_calculator->formatValue(object.value)},
            {u"kind"_s, object.matrix ? u"matrix"_s : u"vector"_s},
            {u"size"_s, object.size},
            {u"color"_s, object.color},
            {u"shown"_s, object.shown},
            {u"plain"_s, object.plain},
            {u"drawn"_s, object.size == 2 || space},
            {u"info"_s, info},
        });
    }
    emit objectsChanged();
    if (m_gesture != Gesture::Drag && (!m_fitted || added || was3D != space))
        fit();
    emit viewChanged();
    update();
}

QList<AlgebraView::Tip> AlgebraView::tips() const
{
    QList<Tip> result;
    const bool space = threeD();
    for (const Object &object : m_objects) {
        if (!object.shown || (object.size == 3 && !space))
            continue;
        const int columns = object.matrix ? object.size : 1;
        for (int c = 0; c < columns; ++c) {
            Tip tip;
            tip.name = object.name;
            tip.column = object.matrix ? c : -1;
            for (int r = 0; r < object.size; ++r)
                tip.point[r] = object.matrix ? object.value.at(r, c) : object.value.at(r);
            tip.color = object.color;
            // Only the plane's arrows move with the pointer.
            tip.plain = object.plain && !space;
            result.append(tip);
        }
    }
    return result;
}

std::optional<AlgebraView::Tip> AlgebraView::tipAt(QPointF pixel) const
{
    const QList<Tip> found = tips();
    std::optional<Tip> best;
    qreal nearest = Reach;
    // The last drawn lies on top: vectors after matrices.
    for (auto tip = found.crbegin(); tip != found.crend(); ++tip) {
        const qreal distance = QLineF(toPixel(tip->point[0], tip->point[1], tip->point[2]), pixel).length();
        if (distance < nearest) {
            nearest = distance;
            best = *tip;
        }
    }
    return best;
}

QPointF AlgebraView::toPixel(double x, double y, double z) const
{
    if (!threeD())
        return {width() / 2 + (x - m_center.x()) * m_scale, height() / 2 - (y - m_center.y()) * m_scale};
    const Rows rows = viewRows(m_azimuth, m_elevation);
    const double u[3] = {x, y, z};
    double screen[2] = {0, 0};
    for (int r = 0; r < 2; ++r)
        screen[r] = rows.r[r][0] * u[0] + rows.r[r][1] * u[1] + rows.r[r][2] * u[2];
    const double s = std::min(width(), height()) * 0.42 / m_extent * m_zoom3D;
    return {width() / 2 + screen[0] * s, height() / 2 - screen[1] * s};
}

QPointF AlgebraView::fromPixel(QPointF pixel) const
{
    return {m_center.x() + (pixel.x() - width() / 2) / m_scale, m_center.y() - (pixel.y() - height() / 2) / m_scale};
}

double AlgebraView::gridStep() const
{
    return threeD() ? PlotStyle::niceStep(m_extent / 4) : PlotStyle::niceStep(GridSpacing / m_scale);
}

void AlgebraView::fit()
{
    if (width() <= 0 || height() <= 0)
        return;
    m_fitted = true;
    const bool space = threeD();
    // What is shown, the origin and the unit square around it.
    double low[2] = {-1, -1};
    double high[2] = {1, 1};
    double extent = 1;
    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || (object.size == 3 && !space))
            continue;
        QList<QList<double>> points;
        const int columns = object.matrix ? object.size : 1;
        QList<double> sum(object.size, 0);
        for (int c = 0; c < columns; ++c) {
            QList<double> point;
            for (int r = 0; r < object.size; ++r) {
                point.append(object.matrix ? object.value.at(r, c) : object.value.at(r));
                sum[r] += point.last();
            }
            points.append(point);
        }
        if (object.matrix)
            points.append(sum);
        for (const QList<double> &point : std::as_const(points)) {
            for (int a = 0; a < point.size(); ++a) {
                extent = std::max(extent, std::fabs(point[a]));
                if (a < 2) {
                    low[a] = std::min(low[a], point[a]);
                    high[a] = std::max(high[a], point[a]);
                }
            }
        }
    }
    if (space) {
        const double step = PlotStyle::niceStep(extent / 4);
        m_extent = std::ceil(extent / step - 1e-9) * step;
        m_zoom3D = 1;
    } else {
        const double dx = (high[0] - low[0]) * 1.3;
        const double dy = (high[1] - low[1]) * 1.3;
        m_scale = std::min(width() / dx, height() / dy);
        m_center = QPointF((low[0] + high[0]) / 2, (low[1] + high[1]) / 2);
    }
    emit viewChanged();
    update();
}

void AlgebraView::resetView()
{
    m_azimuth = -37.5;
    m_elevation = 30;
    fit();
}

void AlgebraView::zoomAt(double factor, QPointF pixel)
{
    if (threeD()) {
        m_zoom3D = std::clamp(m_zoom3D * factor, 0.1, 20.0);
    } else {
        const QPointF anchor = fromPixel(pixel);
        m_scale = std::clamp(m_scale * factor, 1e-6, 1e9);
        // The point under the pointer stays there.
        m_center = anchor - QPointF((pixel.x() - width() / 2) / m_scale, -(pixel.y() - height() / 2) / m_scale);
    }
    emit viewChanged();
    update();
}

void AlgebraView::zoomIn()
{
    zoomAt(1.25, QPointF(width() / 2, height() / 2));
}

void AlgebraView::zoomOut()
{
    zoomAt(0.8, QPointF(width() / 2, height() / 2));
}

// The tip goes where the pointer is, to a tenth of a grid step.
void AlgebraView::drag(const Tip &tip, QPointF pixel)
{
    const auto object = std::find_if(m_objects.cbegin(), m_objects.cend(),
                                     [&tip](const Object &o) { return o.name == tip.name; });
    if (!m_calculator || object == m_objects.cend())
        return;
    const double snap = gridStep() / 10;
    const QPointF at = fromPixel(pixel);
    const double x = std::round(at.x() / snap) * snap;
    const double y = std::round(at.y() / snap) * snap;
    QString text;
    const Value &value = object->value;
    if (tip.column < 0) {
        text = value.rows() == 1 ? u"[%1, %2]"_s.arg(number(x), number(y)) : u"[%1; %2]"_s.arg(number(x), number(y));
    } else {
        double m[2][2] = {{value.at(0, 0), value.at(0, 1)}, {value.at(1, 0), value.at(1, 1)}};
        m[0][tip.column] = x;
        m[1][tip.column] = y;
        text = u"[%1, %2; %3, %4]"_s.arg(number(m[0][0]), number(m[0][1]), number(m[1][0]), number(m[1][1]));
    }
    if (std::fabs(x - m_dragged.point[0]) < snap / 2 && std::fabs(y - m_dragged.point[1]) < snap / 2)
        return;
    m_dragged.point[0] = x;
    m_dragged.point[1] = y;
    // A plain value of the environment's own changes without a new
    // result, so the view looks again itself.
    if (m_calculator->setVariable(tip.name, text).isEmpty())
        scheduleRefresh();
}

void AlgebraView::mousePressEvent(QMouseEvent *event)
{
    m_pressPos = event->position();
    m_pressCenter = m_center;
    m_pressAzimuth = m_azimuth;
    m_pressElevation = m_elevation;
    const std::optional<Tip> tip = tipAt(event->position());
    if (tip && tip->plain) {
        m_gesture = Gesture::Drag;
        m_dragged = *tip;
    } else {
        m_gesture = threeD() ? Gesture::Rotate : Gesture::Pan;
    }
    setKeepMouseGrab(true);
    event->accept();
}

void AlgebraView::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF delta = event->position() - m_pressPos;
    m_hoverPos = event->position();
    switch (m_gesture) {
    case Gesture::Pan:
        m_center = m_pressCenter - QPointF(delta.x() / m_scale, -delta.y() / m_scale);
        emit viewChanged();
        break;
    case Gesture::Rotate:
        m_azimuth = m_pressAzimuth - delta.x() * 0.4;
        m_elevation = std::clamp(m_pressElevation + delta.y() * 0.4, -90.0, 90.0);
        emit viewChanged();
        break;
    case Gesture::Drag:
        drag(m_dragged, event->position());
        break;
    case Gesture::None:
        break;
    }
    update();
    event->accept();
}

void AlgebraView::mouseReleaseEvent(QMouseEvent *event)
{
    m_gesture = Gesture::None;
    setKeepMouseGrab(false);
    event->accept();
}

void AlgebraView::mouseDoubleClickEvent(QMouseEvent *event)
{
    resetView();
    event->accept();
}

void AlgebraView::wheelEvent(QWheelEvent *event)
{
    const qreal steps = event->angleDelta().y() / 120.0;
    if (steps != 0)
        zoomAt(std::pow(1.15, steps), event->position());
    event->accept();
}

void AlgebraView::hoverMoveEvent(QHoverEvent *event)
{
    m_hovering = true;
    m_hoverPos = event->position();
    const std::optional<Tip> tip = tipAt(m_hoverPos);
    setCursor(QCursor(tip && tip->plain ? Qt::OpenHandCursor : Qt::ArrowCursor));
    update();
}

void AlgebraView::hoverLeaveEvent(QHoverEvent *)
{
    m_hovering = false;
    update();
}

void AlgebraView::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (!m_fitted)
        fit();
    update();
}

void AlgebraView::paint(QPainter *painter)
{
    painter->setRenderHint(QPainter::Antialiasing);
    painter->fillRect(QRectF(0, 0, width(), height()), m_backgroundColor);
    painter->setFont(m_font);
    if (threeD())
        paint3D(painter);
    else
        paint2D(painter);
    const bool any = std::any_of(m_objects.cbegin(), m_objects.cend(), [](const Object &o) { return o.shown; });
    if (!any) {
        painter->setPen(m_textColor);
        painter->drawText(QRectF(0, 0, width(), height()).adjusted(20, 20, -20, -20),
                          Qt::AlignCenter | Qt::TextWordWrap,
                          tr("Vectors and matrices show here: v = [2, 1], A = [0 -1; 1 0]"));
    }
    paintHover(painter);
}

void AlgebraView::paintArrow(QPainter *painter, QPointF from, QPointF to, const QColor &color, qreal width) const
{
    const QLineF line(from, to);
    painter->setBrush(color);
    if (line.length() < 2) {
        painter->setPen(Qt::NoPen);
        painter->drawEllipse(to, width + 1, width + 1);
        return;
    }
    const qreal head = std::min<qreal>(7 + 2 * width, line.length() * 0.6);
    const QPointF unit = (to - from) / line.length();
    const QPointF normal(-unit.y(), unit.x());
    const QPointF base = to - unit * head;
    painter->setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(from, base + unit * 1);
    painter->setPen(Qt::NoPen);
    painter->drawPolygon(QPolygonF{to, base + normal * head * 0.45, base - normal * head * 0.45});
}

// `text` beside `at`, on the side away from `away`.
void AlgebraView::paintLabel(QPainter *painter, QPointF at, QPointF away, const QString &text,
                             const QColor &color) const
{
    const QFontMetricsF metrics(m_font);
    QPointF direction = at - away;
    const qreal length = std::hypot(direction.x(), direction.y());
    direction = length > 1e-9 ? direction / length : QPointF(0.7, -0.7);
    const QSizeF size(metrics.horizontalAdvance(text) + 4, metrics.height());
    const QPointF center = at + QPointF(direction.x() * (size.width() / 2 + 6), direction.y() * (size.height() / 2 + 6));
    painter->setPen(color);
    painter->drawText(QRectF(center - QPointF(size.width() / 2, size.height() / 2), size), Qt::AlignCenter, text);
}

void AlgebraView::paint2D(QPainter *painter)
{
    const QFontMetricsF metrics(m_font);
    const double step = gridStep();
    const QPointF topLeft = fromPixel(QPointF(0, 0));
    const QPointF bottomRight = fromPixel(QPointF(width(), height()));
    const double xMin = topLeft.x();
    const double xMax = bottomRight.x();
    const double yMin = bottomRight.y();
    const double yMax = topLeft.y();
    const QPointF origin = toPixel(0, 0);

    if (m_showGrid) {
        painter->setPen(QPen(m_gridColor, 1));
        for (double k = std::ceil(xMin / step); k * step <= xMax; ++k)
            painter->drawLine(QPointF(toPixel(k * step, 0).x(), 0), QPointF(toPixel(k * step, 0).x(), height()));
        for (double k = std::ceil(yMin / step); k * step <= yMax; ++k)
            painter->drawLine(QPointF(0, toPixel(0, k * step).y()), QPointF(width(), toPixel(0, k * step).y()));
    }
    painter->setPen(QPen(m_axisColor, 1.3));
    painter->drawLine(QPointF(0, origin.y()), QPointF(width(), origin.y()));
    painter->drawLine(QPointF(origin.x(), 0), QPointF(origin.x(), height()));
    // The labels along the axes, kept in view when an axis is not.
    painter->setPen(m_textColor);
    const qreal labelY = std::clamp(origin.y() + 4, 2.0, height() - metrics.height() - 2);
    for (double k = std::ceil(xMin / step); k * step <= xMax; ++k) {
        if (k == 0)
            continue;
        const QString text = PlotStyle::tickLabel(k * step, step);
        const qreal x = toPixel(k * step, 0).x();
        const qreal w = metrics.horizontalAdvance(text);
        painter->drawText(QRectF(x - w / 2 - 2, labelY, w + 4, metrics.height()), Qt::AlignCenter, text);
    }
    for (double k = std::ceil(yMin / step); k * step <= yMax; ++k) {
        if (k == 0)
            continue;
        const QString text = PlotStyle::tickLabel(k * step, step);
        const qreal w = metrics.horizontalAdvance(text);
        const qreal x = std::clamp(origin.x() - w - 6, 2.0, width() - w - 4);
        const qreal y = toPixel(0, k * step).y();
        painter->drawText(QRectF(x, y - metrics.height() / 2, w + 2, metrics.height()), Qt::AlignRight | Qt::AlignVCenter,
                          text);
    }

    // Matrices first, under the vectors: the grid as the matrix carries
    // it, the unit square's image, the eigenvector lines and the columns.
    const QRectF bounds(0, 0, width(), height());
    const double diagonal = std::hypot(xMax - xMin, yMax - yMin);
    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || !object.matrix || object.size != 2)
            continue;
        const Value &m = object.value;
        const QPointF a(m.at(0, 0), m.at(1, 0));
        const QPointF b(m.at(0, 1), m.at(1, 1));
        const double det = a.x() * b.y() - a.y() * b.x();
        QColor faint = object.color;
        faint.setAlpha(80);
        painter->setPen(QPen(faint, 1));
        if (std::fabs(det) > 1e-12 * std::max(1.0, QPointF::dotProduct(a, a) + QPointF::dotProduct(b, b))) {
            // The view's corners in the matrix' own coordinates say which
            // of its grid lines cross the view.
            double uLow = qInf(), uHigh = -qInf(), wLow = qInf(), wHigh = -qInf();
            for (const QPointF corner : {QPointF(xMin, yMin), QPointF(xMin, yMax), QPointF(xMax, yMin), QPointF(xMax, yMax)}) {
                const double u = (corner.x() * b.y() - corner.y() * b.x()) / det;
                const double w = (a.x() * corner.y() - a.y() * corner.x()) / det;
                uLow = std::min(uLow, u);
                uHigh = std::max(uHigh, u);
                wLow = std::min(wLow, w);
                wHigh = std::max(wHigh, w);
            }
            if ((uHigh - uLow) / step < MaxGridLines && (wHigh - wLow) / step < MaxGridLines) {
                for (double k = std::ceil(uLow / step); k * step <= uHigh; ++k) {
                    const QPointF p = a * (k * step);
                    painter->drawLine(toPixel(p.x() + b.x() * wLow, p.y() + b.y() * wLow),
                                      toPixel(p.x() + b.x() * wHigh, p.y() + b.y() * wHigh));
                }
                for (double k = std::ceil(wLow / step); k * step <= wHigh; ++k) {
                    const QPointF p = b * (k * step);
                    painter->drawLine(toPixel(p.x() + a.x() * uLow, p.y() + a.y() * uLow),
                                      toPixel(p.x() + a.x() * uHigh, p.y() + a.y() * uHigh));
                }
            }
        } else {
            // Singular: everything lands on a line, or on the origin.
            const QPointF along = std::hypot(a.x(), a.y()) > std::hypot(b.x(), b.y()) ? a : b;
            const double length = std::hypot(along.x(), along.y());
            if (length > 0) {
                const QPointF unit = along / length * diagonal;
                painter->setPen(QPen(faint, 2));
                painter->drawLine(toPixel(-unit.x(), -unit.y()), toPixel(unit.x(), unit.y()));
            }
        }
        QColor fill = object.color;
        fill.setAlpha(40);
        QColor edge = object.color;
        edge.setAlpha(170);
        painter->setPen(QPen(edge, 1));
        painter->setBrush(fill);
        painter->drawPolygon(QPolygonF{origin, toPixel(a.x(), a.y()), toPixel(a.x() + b.x(), a.y() + b.y()),
                                       toPixel(b.x(), b.y())});

        // Lines of vectors the matrix only stretches.
        const double p = m.at(0, 0), q = m.at(0, 1), r = m.at(1, 0), s = m.at(1, 1);
        const double half = (p + s) / 2;
        const double discriminant = (p - s) * (p - s) / 4 + q * r;
        if (discriminant >= 0) {
            QList<std::pair<double, QPointF>> eigen;
            const double root = std::sqrt(discriminant);
            for (double lambda : {half - root, half + root}) {
                QPointF v;
                if (std::fabs(q) > 1e-12)
                    v = QPointF(q, lambda - p);
                else if (std::fabs(r) > 1e-12)
                    v = QPointF(lambda - s, r);
                else if (std::fabs(p - s) > 1e-12)
                    v = std::fabs(lambda - p) < std::fabs(lambda - s) ? QPointF(1, 0) : QPointF(0, 1);
                else
                    continue; // a multiple of the identity stretches everything
                const double length = std::hypot(v.x(), v.y());
                if (length > 0 && (eigen.isEmpty() || std::fabs(eigen.first().first - lambda) > 1e-12))
                    eigen.append({lambda, v / length});
            }
            QColor dashed = object.color.darker(120);
            dashed.setAlpha(200);
            for (const auto &[lambda, unit] : std::as_const(eigen)) {
                QPen pen(dashed, 1.4, Qt::DashLine);
                painter->setPen(pen);
                painter->drawLine(toPixel(-unit.x() * diagonal * 2, -unit.y() * diagonal * 2),
                                  toPixel(unit.x() * diagonal * 2, unit.y() * diagonal * 2));
                // The label along the line, near the middle of the view.
                const double t = QPointF::dotProduct(m_center, unit) + 0.3 * std::min(width(), height()) / m_scale;
                const QPointF at = toPixel(unit.x() * t, unit.y() * t);
                if (bounds.contains(at))
                    paintLabel(painter, at, at + QPointF(unit.y(), unit.x()), u"λ = %1"_s.arg(number(lambda)), dashed);
            }
        }
        for (int c = 0; c < 2; ++c) {
            const QPointF column = c == 0 ? a : b;
            const QPointF tip = toPixel(column.x(), column.y());
            paintArrow(painter, origin, tip, object.color, 2.2);
            paintLabel(painter, tip, origin, object.name + u'e' + Subscripts[c], object.color);
        }
    }
    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || object.matrix || object.size != 2)
            continue;
        const QPointF tip = toPixel(object.value.at(0), object.value.at(1));
        paintArrow(painter, origin, tip, object.color, 2.6);
        paintLabel(painter, tip, origin, object.name, object.color);
    }
    // Handles on what may be dragged.
    for (const Tip &tip : tips()) {
        if (!tip.plain)
            continue;
        painter->setPen(QPen(tip.color, 1.5));
        painter->setBrush(m_backgroundColor);
        painter->drawEllipse(toPixel(tip.point[0], tip.point[1]), 3.5, 3.5);
    }
}

void AlgebraView::paint3D(QPainter *painter)
{
    const QFontMetricsF metrics(m_font);
    const double extent = m_extent;
    const double step = gridStep();
    const int count = int(std::round(extent / step));
    const QPointF origin = toPixel(0, 0, 0);

    if (m_showGrid) {
        painter->setPen(QPen(m_gridColor, 1));
        for (int k = -count; k <= count; ++k) {
            painter->drawLine(toPixel(k * step, -extent, 0), toPixel(k * step, extent, 0));
            painter->drawLine(toPixel(-extent, k * step, 0), toPixel(extent, k * step, 0));
        }
    }
    const QString names[3] = {u"x"_s, u"y"_s, u"z"_s};
    for (int a = 0; a < 3; ++a) {
        double low[3] = {0, 0, 0};
        double high[3] = {0, 0, 0};
        low[a] = -extent;
        high[a] = extent;
        painter->setPen(QPen(m_axisColor, 1.3));
        const QPointF end = toPixel(high[0], high[1], high[2]);
        painter->drawLine(toPixel(low[0], low[1], low[2]), end);
        paintLabel(painter, end, origin, names[a], m_axisColor);
        // Ticks on the positive half, every other one labelled when
        // there are many.
        const int every = count > 3 ? 2 : 1;
        for (int k = 1; k < count; ++k) {
            double at[3] = {0, 0, 0};
            at[a] = k * step;
            const QPointF point = toPixel(at[0], at[1], at[2]);
            painter->setPen(QPen(m_axisColor, 1));
            painter->drawEllipse(point, 1.2, 1.2);
            if (k % every != 0)
                continue;
            const QString text = PlotStyle::tickLabel(k * step, step);
            painter->setPen(m_textColor);
            painter->drawText(QRectF(point.x() + 3, point.y(), metrics.horizontalAdvance(text) + 4, metrics.height()),
                              text);
        }
    }

    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || !object.matrix)
            continue;
        const int n = object.size;
        double columns[3][3] = {};
        for (int c = 0; c < n; ++c)
            for (int r = 0; r < n; ++r)
                columns[c][r] = object.value.at(r, c);
        // The image of the unit square or cube: its corners are sums of
        // columns, and its edges join corners one column apart.
        auto corner = [&](int subset) {
            double p[3] = {0, 0, 0};
            for (int c = 0; c < n; ++c) {
                if (subset & (1 << c))
                    for (int r = 0; r < 3; ++r)
                        p[r] += columns[c][r];
            }
            return toPixel(p[0], p[1], p[2]);
        };
        QColor edge = object.color;
        edge.setAlpha(150);
        painter->setPen(QPen(edge, 1));
        for (int subset = 0; subset < (1 << n); ++subset) {
            for (int c = 0; c < n; ++c) {
                if (!(subset & (1 << c)))
                    painter->drawLine(corner(subset), corner(subset | (1 << c)));
            }
        }
        if (n == 2) {
            QColor fill = object.color;
            fill.setAlpha(40);
            painter->setPen(Qt::NoPen);
            painter->setBrush(fill);
            painter->drawPolygon(QPolygonF{corner(0), corner(1), corner(3), corner(2)});
        }
        for (int c = 0; c < n; ++c) {
            const QPointF tip = toPixel(columns[c][0], columns[c][1], columns[c][2]);
            paintArrow(painter, origin, tip, object.color, 2.2);
            paintLabel(painter, tip, origin, object.name + u'e' + Subscripts[c], object.color);
        }
    }
    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || object.matrix)
            continue;
        const QPointF tip = toPixel(object.value.at(0), object.value.at(1), object.size == 3 ? object.value.at(2) : 0);
        paintArrow(painter, origin, tip, object.color, 2.6);
        paintLabel(painter, tip, origin, object.name, object.color);
    }
}

// The arrow under the pointer, with its value.
void AlgebraView::paintHover(QPainter *painter)
{
    if (!m_hovering || m_gesture == Gesture::Pan || m_gesture == Gesture::Rotate)
        return;
    const std::optional<Tip> tip = m_gesture == Gesture::Drag ? std::optional<Tip>(m_dragged) : tipAt(m_hoverPos);
    if (!tip || !m_calculator)
        return;
    const auto object = std::find_if(m_objects.cbegin(), m_objects.cend(),
                                     [tip](const Object &o) { return o.name == tip->name; });
    if (object == m_objects.cend())
        return;
    // A vector as it is, row or column, and a matrix' column as a column.
    QList<Number> point;
    for (int r = 0; r < object->size; ++r)
        point.append(tip->point[r]);
    const bool row = tip->column < 0 && object->value.rows() == 1;
    const QString name = tip->column < 0 ? tip->name : tip->name + u'e' + Subscripts[tip->column];
    const QString text = u"%1 = %2"_s.arg(
        name, m_calculator->formatValue(row ? Value::vector(point) : Value::column(point)));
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
