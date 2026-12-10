#pragma once

#include "Number.h"

#include <QString>

#include <cmath>
#include <limits>

// The functions of <cmath> for Number, and for double as std has them,
// so code written once works on either: num::sin(x), num::isfinite(x).
namespace num {

inline double toDouble(const Number &x)
{
    return x.convert_to<double>();
}

inline double toDouble(double x)
{
    return x;
}

// A decimal written out, "0.1" or "1.5e-300", exactly; nothing for
// text that is not one.
bool fromText(const QString &text, Number &value);
Number fromText(const char *text);

// All the digits there are, as short as that allows: "0.1", "1e+20".
// Reading it back gives the same number.
QString exactText(const Number &x);

// Plots need speed more than digits: while one of these lives, on this
// thread, the functions here work in doubles.
class Approximate
{
public:
    Approximate();
    ~Approximate();
    Approximate(const Approximate &) = delete;
    Approximate &operator=(const Approximate &) = delete;
};
bool isApproximating();

// A double as the decimal it was most likely written as: 0.1 from a
// script is a tenth, not the binary fraction nearest it.
Number fromDouble(double x);

// For messages: up to 15 significant digits, "0.333333333333333".
QString shortText(const Number &x);

// As QString::number has it: 'g' with `precision` significant digits,
// 'f' with that many decimals, 'e' with that many after the point.
QString toText(const Number &x, char format, int precision);

Number pi();
Number e();
Number nan();
Number infinity();

#define RECKON_UNARY(name)                                                                                             \
    Number name(const Number &x);                                                                                      \
    inline double name(double x)                                                                                       \
    {                                                                                                                  \
        return std::name(x);                                                                                           \
    }
RECKON_UNARY(sin)
RECKON_UNARY(cos)
RECKON_UNARY(tan)
RECKON_UNARY(asin)
RECKON_UNARY(acos)
RECKON_UNARY(atan)
RECKON_UNARY(sinh)
RECKON_UNARY(cosh)
RECKON_UNARY(tanh)
RECKON_UNARY(asinh)
RECKON_UNARY(acosh)
RECKON_UNARY(atanh)
RECKON_UNARY(exp)
RECKON_UNARY(log)
RECKON_UNARY(log10)
RECKON_UNARY(log2)
RECKON_UNARY(sqrt)
RECKON_UNARY(cbrt)
RECKON_UNARY(floor)
RECKON_UNARY(ceil)
RECKON_UNARY(trunc)
RECKON_UNARY(round)
RECKON_UNARY(fabs)
RECKON_UNARY(abs)
RECKON_UNARY(tgamma)
RECKON_UNARY(lgamma)
RECKON_UNARY(erf)
RECKON_UNARY(erfc)
#undef RECKON_UNARY

Number pow(const Number &x, const Number &y);
inline double pow(double x, double y)
{
    return std::pow(x, y);
}
Number atan2(const Number &y, const Number &x);
inline double atan2(double y, double x)
{
    return std::atan2(y, x);
}
Number fmod(const Number &x, const Number &y);
inline double fmod(double x, double y)
{
    return std::fmod(x, y);
}
Number hypot(const Number &x, const Number &y);
inline double hypot(double x, double y)
{
    return std::hypot(x, y);
}
Number ldexp(const Number &x, int exponent);
inline double ldexp(double x, int exponent)
{
    return std::ldexp(x, exponent);
}

bool isfinite(const Number &x);
bool isnan(const Number &x);
bool isinf(const Number &x);
inline bool isfinite(double x)
{
    return std::isfinite(x);
}
inline bool isnan(double x)
{
    return std::isnan(x);
}
inline bool isinf(double x)
{
    return std::isinf(x);
}

// Rounded to the nearest whole number, as std::lround.
long long lround(const Number &x);
inline long long lround(double x)
{
    return std::llround(x);
}

// The smallest relative difference that counts, like DBL_EPSILON.
Number epsilon();

} // namespace num
