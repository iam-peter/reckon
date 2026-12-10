#pragma once

#include <QList>
#include <QPolygonF>

// Contours of values on a grid, as MATLAB's contour and contourf draw
// them. Each cell of the grid is split into two triangles, over which
// the values are taken to change linearly: a level crosses a triangle in
// one straight segment, and the segments join into lines; the part of a
// triangle between two levels is one convex patch.
namespace Contours {

// Values z at x across and y up, row by row: z[r * x.size() + c] is at
// (x[c], y[r]). NaN leaves a hole.
struct Grid
{
    QList<double> x;
    QList<double> y;
    QList<double> z;
};

// The lines where the values equal `level`, joined end to end; a closed
// line ends where it starts.
QList<QPolygonF> lines(const Grid &grid, double level);

// Where the values are from `low` up to `high`, either of which may be
// infinite, as patches that together cover it.
QList<QPolygonF> band(const Grid &grid, double low, double high);

// `count` levels evenly between min and max, leaving out both, or for
// count 0 levels at round values, about eight of them.
QList<double> levels(double min, double max, int count = 0);

} // namespace Contours
