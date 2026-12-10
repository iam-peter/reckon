#include "ColorBar.h"

#include "PlotStyle.h"
#include "core/Colormap.h"

#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>

#include <cmath>

namespace {

constexpr qreal BarWidth = 14;
constexpr qreal Gap = 5;
// Labels about this far apart, in pixels.
constexpr qreal TickSpacing = 40;

} // namespace

ColorBar::ColorBar(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    connect(this, &ColorBar::changed, this, [this] {
        updateWidth();
        update();
    });
    connect(this, &QQuickItem::heightChanged, this, &ColorBar::updateWidth);
    updateWidth();
}

QList<qreal> ColorBar::ticks(qreal *step) const
{
    QList<qreal> values;
    const QFontMetricsF metrics(m_font);
    const qreal length = height() - metrics.height();
    *step = 1;
    if (!(m_maximum > m_minimum) || !(length > 0))
        return values;
    *step = PlotStyle::niceStep((m_maximum - m_minimum) / length * TickSpacing);
    const qreal slack = *step * 1e-9;
    for (qreal k = std::ceil((m_minimum - slack) / *step); k * *step <= m_maximum + slack && values.size() < 1000; ++k)
        values.append(k * *step);
    return values;
}

// Wide enough for the bar and its longest label.
void ColorBar::updateWidth()
{
    const QFontMetricsF metrics(m_font);
    qreal step = 1;
    qreal widest = 0;
    for (qreal value : ticks(&step))
        widest = std::max(widest, metrics.horizontalAdvance(PlotStyle::tickLabel(value, step)));
    setImplicitWidth(BarWidth + Gap + widest + 2);
}

void ColorBar::paint(QPainter *painter)
{
    const QFontMetricsF metrics(m_font);
    // Room above and below for the end labels' halves.
    const QRectF bar(1, metrics.height() / 2, BarWidth, height() - metrics.height());
    if (!(bar.height() > 0))
        return;
    QLinearGradient gradient(bar.bottomLeft(), bar.topLeft());
    for (int k = 0; k <= 32; ++k)
        gradient.setColorAt(k / 32.0, Colormap::at(m_colormap, k / 32.0));
    painter->setPen(QPen(m_borderColor, 1));
    painter->setBrush(gradient);
    painter->drawRect(bar);
    if (!(m_maximum > m_minimum))
        return;
    painter->setFont(m_font);
    qreal step = 1;
    for (qreal value : ticks(&step)) {
        const qreal y = bar.bottom() - (value - m_minimum) / (m_maximum - m_minimum) * bar.height();
        painter->setPen(QPen(m_borderColor, 1));
        painter->drawLine(QPointF(bar.right() - 3, y), QPointF(bar.right(), y));
        painter->setPen(m_textColor);
        painter->drawText(QRectF(bar.right() + Gap, y - metrics.height() / 2, width(), metrics.height()),
                          Qt::AlignLeft | Qt::AlignVCenter, PlotStyle::tickLabel(value, step));
    }
}
