#include "Axes.h"
#include "Math.h"

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

QString kindName(Axes::Kind kind)
{
    switch (kind) {
    case Axes::Kind::Line:
        return u"line"_s;
    case Axes::Kind::Stairs:
        return u"stairs"_s;
    case Axes::Kind::Stem:
        return u"stem"_s;
    case Axes::Kind::Bar:
        return u"bar"_s;
    case Axes::Kind::Area:
        return u"area"_s;
    case Axes::Kind::Scatter:
        return u"scatter"_s;
    case Axes::Kind::Contour:
        return u"contour"_s;
    case Axes::Kind::ContourFill:
        return u"contourf"_s;
    case Axes::Kind::Image:
        return u"image"_s;
    case Axes::Kind::Surface:
        return u"surface"_s;
    case Axes::Kind::Mesh:
        return u"mesh"_s;
    }
    return u"line"_s;
}

} // namespace

Axes::Axes(const QRectF &cell, QObject *parent)
    : QObject(parent)
    , m_cell(cell)
{
}

QVariantList Axes::entries() const
{
    QVariantList list;
    for (int i = 0; i < m_series.size(); ++i) {
        const Series &s = m_series[i];
        list.append(QVariantMap{
            {u"label"_s, labelOf(i)},
            {u"kind"_s, kindName(s.kind)},
            {u"expression"_s, s.expression},
            {u"isData"_s, s.isData},
            {u"color"_s, s.color},
            {u"lineStyle"_s, s.lineStyle},
            {u"lineWidth"_s, s.lineWidth},
            {u"marker"_s, s.marker},
            {u"markerSize"_s, s.markerSize},
            {u"markerEdge"_s, s.markerEdge},
            {u"markerFace"_s, s.markerFace},
            {u"edgeColor"_s, s.edgeColor},
            {u"faceAlpha"_s, s.faceAlpha},
            {u"inLegend"_s, s.inLegend && s.kind != Kind::Image},
        });
    }
    return list;
}

QString Axes::labelOf(int index) const
{
    const Series &s = m_series[index];
    if (!s.label.isEmpty())
        return s.label;
    if (!s.expression.isEmpty())
        return s.expression;
    return u"data%1"_s.arg(index + 1);
}

QVariantList Axes::limitList() const
{
    QVariantList list;
    for (double limit : m_limits)
        list.append(limit);
    return list;
}

bool Axes::fitted() const
{
    if (m_xLog || m_yLog || m_equal || m_tight || m_polar || threeD())
        return true;
    for (double limit : m_limits) {
        if (!num::isnan(limit))
            return true;
    }
    for (const Series &s : m_series) {
        if (s.fitted)
            return true;
    }
    return false;
}

void Axes::reset()
{
    m_series.clear();
    m_title.clear();
    m_xLabel.clear();
    m_yLabel.clear();
    m_zLabel.clear();
    m_azimuth = DefaultAzimuth;
    m_elevation = DefaultElevation;
    m_zLimits = {Auto, Auto};
    m_legend = false;
    m_grid = -1;
    m_xLog = false;
    m_yLog = false;
    m_limits = {Auto, Auto, Auto, Auto};
    m_equal = false;
    m_tight = false;
    m_polar = false;
    m_rLimit = Auto;
    m_yReverse = false;
    m_colorLimits = {Auto, Auto};
    m_xTicks.clear();
    m_yTicks.clear();
    m_xTickLabels.clear();
    m_yTickLabels.clear();
}

QString Axes::add(const QList<Series> &added, bool polar, bool xLog, bool yLog)
{
    if (m_hold && !m_series.isEmpty() && polar != m_polar) {
        return polar ? u"Polar plots cannot join Cartesian ones while hold is on"_s
                     : u"Cartesian plots cannot join polar ones while hold is on"_s;
    }
    if (!m_hold)
        reset();
    m_polar = polar;
    if (xLog)
        m_xLog = true;
    if (yLog)
        m_yLog = true;
    m_series.append(added);
    emit changed();
    return {};
}

void Axes::addCurve(const QString &expression, const QString &color)
{
    Series series;
    series.expression = expression;
    series.color = color;
    series.fitted = false;
    m_series.append(series);
    emit changed();
}

void Axes::setText(const QString &which, const QString &text)
{
    if (which == u"title")
        m_title = text;
    else if (which == u"xlabel")
        m_xLabel = text;
    else if (which == u"ylabel")
        m_yLabel = text;
    else if (which == u"zlabel")
        m_zLabel = text;
    emit changed();
}

void Axes::setLegend(bool shown)
{
    m_legend = shown;
    emit changed();
}

void Axes::setLabels(const QStringList &labels)
{
    // Images take no labels, as in MATLAB.
    qsizetype next = 0;
    for (Series &series : m_series) {
        if (series.kind == Kind::Image)
            continue;
        series.inLegend = next < labels.size();
        if (next < labels.size())
            series.label = labels[next];
        ++next;
    }
    m_legend = true;
    emit changed();
}

void Axes::setGrid(int grid)
{
    m_grid = grid;
    emit changed();
}

void Axes::setHold(bool hold)
{
    m_hold = hold;
    emit changed();
}

void Axes::setView(const QList<double> &limits, bool equal, bool tight)
{
    m_limits = limits;
    m_equal = equal;
    m_tight = tight;
    emit changed();
}

void Axes::setRLimit(double limit)
{
    m_rLimit = limit;
    emit changed();
}

void Axes::setColormap(const QString &name)
{
    if (m_colormap == name)
        return;
    m_colormap = name;
    emit changed();
}

std::pair<double, double> Axes::colorRange() const
{
    double low = m_colorLimits[0];
    double high = m_colorLimits[1];
    if (num::isnan(low) || num::isnan(high)) {
        double min = std::numeric_limits<double>::infinity();
        double max = -min;
        for (const Series &series : m_series) {
            for (double v : series.colorValues) {
                if (num::isfinite(v)) {
                    min = std::min(min, v);
                    max = std::max(max, v);
                }
            }
        }
        if (!(min <= max)) {
            min = 0;
            max = 1;
        } else if (min == max) {
            min -= 0.5;
            max += 0.5;
        }
        if (num::isnan(low))
            low = num::isnan(high) || min < high ? min : high - 1;
        if (num::isnan(high))
            high = max > low ? max : low + 1;
    }
    return {low, high};
}

void Axes::setYReverse(bool reverse)
{
    m_yReverse = reverse;
    emit changed();
}

void Axes::setColorLimits(const QList<double> &limits)
{
    m_colorLimits = limits;
    emit changed();
}

void Axes::setColorbar(bool shown)
{
    m_colorbar = shown;
    emit changed();
}

void Axes::setTicks(int axis, const QList<double> &ticks)
{
    (axis == 0 ? m_xTicks : m_yTicks) = ticks;
    emit changed();
}

void Axes::setTickLabels(int axis, const QStringList &labels)
{
    (axis == 0 ? m_xTickLabels : m_yTickLabels) = labels;
    emit changed();
}

bool Axes::threeD() const
{
    for (const Series &series : m_series) {
        if (!series.zs.isEmpty() || series.kind == Kind::Surface || series.kind == Kind::Mesh)
            return true;
    }
    return false;
}

void Axes::setViewAngles(double azimuth, double elevation)
{
    m_azimuth = azimuth;
    m_elevation = elevation;
    emit changed();
}

void Axes::setZLimits(const QList<double> &limits)
{
    m_zLimits = limits;
    emit changed();
}

void Axes::setShading(const QString &mode)
{
    for (Series &series : m_series) {
        if (series.kind != Kind::Surface)
            continue;
        series.faceColor = mode == u"interp" ? u"interp"_s : u"flat"_s;
        series.edgeColor = mode == u"faceted" ? QString() : u"none"_s;
    }
    emit changed();
}
