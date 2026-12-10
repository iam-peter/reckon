#pragma once

#include <QString>
#include <QStringList>

// What a curve of the Graph tab is, read from how it is written:
//   sin(x)               y as a function of x
//   y = sin(x)           the same
//   cos(t), sin(t)       x and y of a parameter t
//   r = 1 + cos(θ)       a radius at each angle θ (or theta, or t)
//   x^2 + y^2 = 4        the points where both sides are equal
//   y < sin(x)           the region where it holds, x^2 + y^2 <= 4 and
//                        y > 0 too, and -1 < x < 2
struct CurveShape
{
    enum Kind { Function, Parametric, Polar, Implicit, Region };

    Kind kind = Function;
    // What to evaluate: f(x); x(t) and y(t); r(θ); left minus right.
    QStringList parts;
    // The names a curve is drawn over, which are not the user's variables;
    // the first ones are what it is evaluated with, the r of a polar curve
    // and the y of y = f(x) only named.
    QStringList parameters;
    // A region's edges, after its condition in `parts`: left minus right
    // of each comparison, and whether it leaves the edge out, < or >.
    QList<bool> strict;

    // "function", "parametric", "polar" or "implicit".
    QString name() const;
};

CurveShape curveShape(const QString &text);
