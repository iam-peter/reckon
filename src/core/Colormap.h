#pragma once

#include <QColor>
#include <QString>
#include <QStringList>

// The maps from values to colors that scatter's colors go through.
namespace Colormap {

// viridis, the default, gray, hot, cool, jet, spring, summer, autumn
// and winter.
QStringList names();
bool exists(const QString &name);
// The color at `t` from 0 to 1 of the map.
QColor at(const QString &name, double t);

} // namespace Colormap
