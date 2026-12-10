#pragma once

#include "Value.h"

#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <utility>

// Algebra on expressions written as text, "x^2 sin(x)": derivatives,
// simplification, expansion and solving equations. Numbers are exact
// fractions, so 1/3 stays 1/3; pi and e stay names. A user's function
// in the text is replaced by its body. Angles are in radians.
namespace Symbolic {

// A user's function's parameters and body, "f" → ({"x"}, "x^2"), or
// nothing for a name that is no such function.
using Resolver = std::function<std::optional<std::pair<QStringList, QString>>(const QString &name)>;

// The derivative `order` times by `variable`, simplified. An empty
// variable means the one name in the text, or x.
QString derivative(const QString &text, const QString &variable, int order = 1, const Resolver &resolve = {});
QString simplify(const QString &text, const Resolver &resolve = {});
// Products of sums multiplied out, small powers of sums too.
QString expand(const QString &text, const Resolver &resolve = {});
// Where the equation, "x^2 = 2" or an expression that is zero, holds:
// numbers, a vector of them, as many as there are, when nothing else is
// left; else the solution as text, or a cell of the solutions.
Value solve(const QString &equation, const QString &variable, const Resolver &resolve = {});

} // namespace Symbolic
