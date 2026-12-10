#include "Colormap.h"
#include "Math.h"

#include <QHash>
#include <QList>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

// Colors at even steps from 0 to 1, between them blended.
const QHash<QString, QList<QRgb>> &maps()
{
    static const QHash<QString, QList<QRgb>> maps{
        // viridis, by Stéfan van der Walt and Nathaniel Smith, CC0.
        {u"viridis"_s, {0x440154, 0x472d7b, 0x3b528b, 0x2c728e, 0x21918c, 0x28ae80, 0x5ec962, 0xaddc30, 0xfde725}},
        {u"gray"_s, {0x000000, 0xffffff}},
        {u"hot"_s, {0x0b0000, 0xff0000, 0xffff00, 0xffffff}},
        {u"cool"_s, {0x00ffff, 0xff00ff}},
        {u"jet"_s, {0x000080, 0x0000ff, 0x0080ff, 0x00ffff, 0x80ff80, 0xffff00, 0xff8000, 0xff0000, 0x800000}},
        {u"spring"_s, {0xff00ff, 0xffff00}},
        {u"summer"_s, {0x008066, 0xffff66}},
        {u"autumn"_s, {0xff0000, 0xffff00}},
        {u"winter"_s, {0x0000ff, 0x00ff80}},
    };
    return maps;
}

} // namespace

namespace Colormap {

QStringList names()
{
    return {u"viridis"_s, u"gray"_s, u"hot"_s, u"cool"_s, u"jet"_s,
            u"spring"_s, u"summer"_s, u"autumn"_s, u"winter"_s};
}

bool exists(const QString &name)
{
    return maps().contains(name);
}

QColor at(const QString &name, double t)
{
    const QList<QRgb> stops = maps().value(name, maps().value(u"viridis"_s));
    if (!num::isfinite(t))
        t = 0;
    t = std::clamp(t, 0.0, 1.0) * double(stops.size() - 1);
    const qsizetype i = std::min<qsizetype>(qsizetype(num::floor(t)), stops.size() - 2);
    const double f = t - double(i);
    const QColor a(stops[i]);
    const QColor b(stops[i + 1]);
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * f),
                            float(a.greenF() + (b.greenF() - a.greenF()) * f),
                            float(a.blueF() + (b.blueF() - a.blueF()) * f));
}

} // namespace Colormap
