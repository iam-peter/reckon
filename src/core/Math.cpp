#include "Math.h"

#include <QLocale>

#include <boost/math/constants/constants.hpp>
#include <boost/math/special_functions/cbrt.hpp>
#include <boost/math/special_functions/erf.hpp>
#include <boost/math/special_functions/gamma.hpp>
#include <boost/math/special_functions/acosh.hpp>
#include <boost/math/special_functions/asinh.hpp>
#include <boost/math/special_functions/atanh.hpp>

#include <stdexcept>

namespace mp = boost::multiprecision;

namespace num {

bool fromText(const QString &text, Number &value)
{
    // Digits, a point and an exponent, nothing else: what Boost would
    // also read, such as "inf", is not a number reckon writes.
    for (const QChar c : text) {
        if (!(c.isDigit() || c == u'.' || c == u'e' || c == u'E' || c == u'+' || c == u'-'))
            return false;
    }
    try {
        value = Number(text.toStdString());
        return true;
    } catch (const std::runtime_error &) {
        return false;
    }
}

Number fromText(const char *text)
{
    return Number(text);
}

QString toText(const Number &x, char format, int precision)
{
    if (mp::isnan(x))
        return QStringLiteral("nan");
    if (mp::isinf(x))
        return x < 0 ? QStringLiteral("-inf") : QStringLiteral("inf");
    std::ios_base::fmtflags flags{};
    if (format == 'f')
        flags = std::ios_base::fixed;
    else if (format == 'e')
        flags = std::ios_base::scientific;
    return QString::fromStdString(x.str(precision, flags));
}

Number fromDouble(double x)
{
    if (!std::isfinite(x))
        return Number(x);
    Number n;
    fromText(QString::number(x, 'g', QLocale::FloatingPointShortest), n);
    return n;
}

QString shortText(const Number &x)
{
    QString s = toText(x, 'g', 15);
    // 1e+20 as 1e20.
    s.replace(QStringLiteral("e+"), QStringLiteral("e"));
    return s;
}

QString exactText(const Number &x)
{
    return toText(x, 'g', std::numeric_limits<Number>::digits10);
}

Number pi()
{
    static const Number value = boost::math::constants::pi<Number>();
    return value;
}

Number e()
{
    static const Number value = boost::math::constants::e<Number>();
    return value;
}

Number nan()
{
    return std::numeric_limits<Number>::quiet_NaN();
}

Number infinity()
{
    return std::numeric_limits<Number>::infinity();
}

Number epsilon()
{
    return std::numeric_limits<Number>::epsilon();
}

// A NaN in gives a NaN out, as <cmath> has it, where Boost would throw
// or complain about the domain.
namespace {
thread_local int approximating = 0;
}

Approximate::Approximate()
{
    ++approximating;
}

Approximate::~Approximate()
{
    --approximating;
}

bool isApproximating()
{
    return approximating > 0;
}

// 0 for what is smaller than the error of taking multiples of pi from x:
// sin(pi) is 0, not the 1e-80 the last digits of pi leave.
Number belowNoise(const Number &result, const Number &x)
{
    static const Number noise = std::numeric_limits<Number>::epsilon() * 100;
    return mp::abs(result) <= mp::abs(x) * noise ? Number(0) : result;
}

// The function of the digits there are, or, while approximating, of a
// double, which is ten times or more faster.
#define RECKON_FAST(name, body, fast)                                                                                  \
    Number name(const Number &x)                                                                                       \
    {                                                                                                                  \
        if (mp::isnan(x))                                                                                              \
            return x;                                                                                                  \
        if (approximating) {                                                                                           \
            const double d = x.convert_to<double>();                                                                   \
            return Number(fast);                                                                                       \
        }                                                                                                              \
        try {                                                                                                          \
            return body;                                                                                               \
        } catch (const std::exception &) {                                                                             \
            return nan();                                                                                              \
        }                                                                                                              \
    }
#define RECKON_GUARDED(name, body)                                                                                     \
    Number name(const Number &x)                                                                                       \
    {                                                                                                                  \
        if (mp::isnan(x))                                                                                              \
            return x;                                                                                                  \
        try {                                                                                                          \
            return body;                                                                                               \
        } catch (const std::exception &) {                                                                             \
            return nan();                                                                                              \
        }                                                                                                              \
    }

RECKON_FAST(sin, belowNoise(mp::sin(x), x), std::sin(d))
RECKON_FAST(cos, belowNoise(mp::cos(x), x), std::cos(d))
RECKON_FAST(tan, belowNoise(mp::tan(x), x), std::tan(d))
RECKON_FAST(asin, (x < -1 || x > 1) ? nan() : mp::asin(x), std::asin(d))
RECKON_FAST(acos, (x < -1 || x > 1) ? nan() : mp::acos(x), std::acos(d))
RECKON_FAST(atan, mp::atan(x), std::atan(d))
RECKON_FAST(sinh, mp::sinh(x), std::sinh(d))
RECKON_FAST(cosh, mp::cosh(x), std::cosh(d))
RECKON_FAST(tanh, mp::tanh(x), std::tanh(d))
RECKON_FAST(asinh, boost::math::asinh(x), std::asinh(d))
RECKON_FAST(acosh, x < 1 ? nan() : boost::math::acosh(x), std::acosh(d))
RECKON_FAST(atanh, (x < -1 || x > 1) ? nan()
                      : x == 1          ? infinity()
                      : x == -1         ? -infinity()
                                        : boost::math::atanh(x), std::atanh(d))
RECKON_FAST(exp, mp::exp(x), std::exp(d))
RECKON_FAST(log, x < 0 ? nan() : x == 0 ? -infinity() : mp::log(x), std::log(d))
RECKON_FAST(log10, x < 0 ? nan() : x == 0 ? -infinity() : mp::log10(x), std::log10(d))
RECKON_FAST(log2, x < 0 ? nan() : x == 0 ? -infinity() : mp::log2(x), std::log2(d))
RECKON_FAST(sqrt, x < 0 ? nan() : mp::sqrt(x), std::sqrt(d))
RECKON_FAST(cbrt, x < 0 ? -boost::math::cbrt(-x) : boost::math::cbrt(x), std::cbrt(d))
RECKON_GUARDED(floor, mp::floor(x))
RECKON_GUARDED(ceil, mp::ceil(x))
RECKON_GUARDED(trunc, mp::trunc(x))
RECKON_GUARDED(round, mp::round(x))
RECKON_GUARDED(fabs, mp::abs(x))
RECKON_GUARDED(abs, mp::abs(x))
// Gamma's poles, 0, -1, -2 and on, give NaN as in MATLAB's sense of an
// error; past what 60 digits hold, infinity.
RECKON_FAST(tgamma, (x <= 0 && x == mp::floor(x)) ? nan() : boost::math::tgamma(x), std::tgamma(d))
RECKON_FAST(lgamma, (x <= 0 && x == mp::floor(x)) ? infinity() : boost::math::lgamma(x), std::lgamma(d))
RECKON_FAST(erf, boost::math::erf(x), std::erf(d))
RECKON_FAST(erfc, boost::math::erfc(x), std::erfc(d))
#undef RECKON_GUARDED
#undef RECKON_FAST

Number pow(const Number &x, const Number &y)
{
    if (mp::isnan(x) || mp::isnan(y))
        return nan();
    // Whole powers are quick exactly, and quicker than a double that
    // has to be made a Number again.
    if (approximating && !(mp::abs(y) <= 64 && mp::floor(y) == y))
        return Number(std::pow(x.convert_to<double>(), y.convert_to<double>()));
    try {
        return mp::pow(x, y);
    } catch (const std::exception &) {
        return nan();
    }
}

Number atan2(const Number &y, const Number &x)
{
    if (mp::isnan(x) || mp::isnan(y))
        return nan();
    if (approximating)
        return Number(std::atan2(y.convert_to<double>(), x.convert_to<double>()));
    return mp::atan2(y, x);
}

Number fmod(const Number &x, const Number &y)
{
    if (mp::isnan(x) || mp::isnan(y) || y == 0 || mp::isinf(x))
        return nan();
    return mp::fmod(x, y);
}

Number hypot(const Number &x, const Number &y)
{
    return mp::sqrt(x * x + y * y);
}

Number ldexp(const Number &x, int exponent)
{
    return mp::ldexp(x, exponent);
}

bool isfinite(const Number &x)
{
    return mp::isfinite(x);
}

bool isnan(const Number &x)
{
    return mp::isnan(x);
}

bool isinf(const Number &x)
{
    return mp::isinf(x);
}

long long lround(const Number &x)
{
    return mp::round(x).convert_to<long long>();
}

} // namespace num
