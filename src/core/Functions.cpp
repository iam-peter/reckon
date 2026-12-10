#include "Functions.h"

#include "Environment.h"
#include "Linear.h"

#include <QHash>
#include <QRandomGenerator>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

using namespace Qt::StringLiterals;

namespace {

using Args = QList<Number>;

Number checked(Number result, const char *what)
{
    if (std::isnan(result))
        throw CalcError{u"%1 is not defined here"_s.arg(QLatin1StringView(what))};
    return result;
}

Number nth(const Args &args, int i, Number fallback)
{
    return i < args.size() ? args[i] : fallback;
}

Number integerArg(Number value, const char *what)
{
    if (!std::isfinite(value) || std::floor(value) != value)
        throw CalcError{u"%1 needs integers"_s.arg(QLatin1StringView(what))};
    return value;
}

Number sum(const Args &args)
{
    return std::accumulate(args.cbegin(), args.cend(), Number(0));
}

Number mean(const Args &args)
{
    return sum(args) / args.size();
}

Number variance(const Args &args)
{
    const Number m = mean(args);
    Number total = 0;
    for (Number x : args)
        total += (x - m) * (x - m);
    return total / args.size();
}

// MATLAB's var and std: n - 1 below, so a sample's estimate.
Number sampleVariance(const Args &args)
{
    if (args.size() < 2)
        return 0;
    return variance(args) * Number(args.size()) / Number(args.size() - 1);
}

// The dimension a statistic goes along: 1 down the columns, 2 along the
// rows; 0 when the arguments are values to take all together.
int reductionDimension(const QString &name, const QList<Value> &a)
{
    const bool minMax = name == u"min"_s || name == u"max"_s;
    auto dimension = [](const Value &v) {
        if (v.isArray() || (v.at(0) != 1 && v.at(0) != 2))
            return 0;
        return int(v.at(0));
    };
    if (a.isEmpty() || !a[0].isArray() || a[0].isEmpty())
        return 0;
    if (a.size() == 1)
        return a[0].isVector() ? 0 : 1;
    if (!minMax && a.size() == 2)
        return dimension(a[1]);
    if (minMax && a.size() == 3 && a[1].isEmpty())
        return dimension(a[2]);
    return 0;
}

// Each column of a (dim 1) or each row (dim 2) as a list.
QList<Args> slices(const Value &a, int dim)
{
    QList<Args> result;
    if (dim == 1) {
        for (qsizetype c = 0; c < a.cols(); ++c) {
            Args column;
            for (qsizetype r = 0; r < a.rows(); ++r)
                column.append(a.at(r, c));
            result.append(column);
        }
    } else {
        for (qsizetype r = 0; r < a.rows(); ++r) {
            Args row;
            for (qsizetype c = 0; c < a.cols(); ++c)
                row.append(a.at(r, c));
            result.append(row);
        }
    }
    return result;
}

// One number for each slice, as a row (dim 1) or a column (dim 2).
Value gathered(const Args &numbers, int dim)
{
    if (numbers.size() == 1)
        return numbers.first();
    return dim == 1 ? Value::vector(numbers) : Value::column(numbers);
}

// A list for each slice back into a matrix of slices.
Value assembled(const QList<Args> &parts, int dim, qsizetype length)
{
    QList<Number> elements;
    if (dim == 1) {
        for (const Args &part : parts)
            elements.append(part);
        return Value::matrix(length, parts.size(), std::move(elements));
    }
    for (qsizetype c = 0; c < length; ++c)
        for (const Args &part : parts)
            elements.append(part[c]);
    return Value::matrix(parts.size(), length, std::move(elements));
}

// v as one slice along its length, or A column by column.
int naturalDimension(const Value &a)
{
    return a.rows() == 1 ? 2 : 1;
}

using Function = std::function<Number(Number)>;

// f between a and b by adaptive Gauss-Kronrod: 7 Gauss points checked
// against 15 Kronrod points, the intervals that disagree most halved
// until they agree, as QUADPACK's QAG does.
Number integrate(const Function &f, Number a, Number b)
{
    static constexpr Number nodes[8] = {0.991455371120812639206854697526329, 0.949107912342758524526189684047851,
                                        0.864864423359769072789712788640926, 0.741531185599394439863864773280788,
                                        0.586087235467691130294144845693013, 0.405845151377397166906606412076961,
                                        0.207784955007898467600689403773245, 0.0};
    static constexpr Number kronrod[8] = {0.022935322010529224963732008058970, 0.063092092629978553290700663189204,
                                          0.104790010322250183839876322541518, 0.140653259715525918745189590510238,
                                          0.169004726639267902826583426598550, 0.190350578064785409913256402421014,
                                          0.204432940075298892414161999234649, 0.209482141084727828012999174891714};
    static constexpr Number gauss[4] = {0.129484966168869693270611432679082, 0.279705391489276667901467771423780,
                                        0.381830050505118944950369775488975, 0.417959183673469387755102040816327};
    struct Piece
    {
        Number from, to, value, error;
    };
    auto rule = [&f](Number from, Number to) {
        const Number middle = (from + to) / 2;
        const Number half = (to - from) / 2;
        const Number centre = f(middle);
        Number k = centre * kronrod[7];
        Number g = centre * gauss[3];
        for (int i = 0; i < 7; ++i) {
            const Number left = f(middle - half * nodes[i]);
            const Number right = f(middle + half * nodes[i]);
            if (!std::isfinite(left) || !std::isfinite(right))
                throw CalcError{u"integral met a value that is not finite between %1 and %2"_s.arg(from).arg(to)};
            k += kronrod[i] * (left + right);
            if (i % 2 == 1)
                g += gauss[i / 2] * (left + right);
        }
        if (!std::isfinite(centre))
            throw CalcError{u"integral met a value that is not finite at %1"_s.arg(middle)};
        return Piece{from, to, k * half, std::fabs((k - g) * half)};
    };
    if (a == b)
        return 0;
    if (!std::isfinite(a) || !std::isfinite(b))
        throw CalcError{u"integral needs finite limits"_s};
    QList<Piece> pieces{rule(a, b)};
    for (int round = 0; round < 2000; ++round) {
        Number total = 0;
        Number error = 0;
        qsizetype worst = 0;
        for (qsizetype i = 0; i < pieces.size(); ++i) {
            total += pieces[i].value;
            error += pieces[i].error;
            if (pieces[i].error > pieces[worst].error)
                worst = i;
        }
        if (error <= std::max(1e-10, 1e-10 * std::fabs(total)))
            return total;
        const Piece piece = pieces.takeAt(worst);
        const Number middle = (piece.from + piece.to) / 2;
        if (middle == piece.from || middle == piece.to)
            return total; // as fine as doubles go
        pieces.append(rule(piece.from, middle));
        pieces.append(rule(middle, piece.to));
    }
    Number total = 0;
    for (const Piece &piece : std::as_const(pieces))
        total += piece.value;
    return total;
}

// A zero of f between a and b, where f changes sign, by Brent's method.
Number brent(const Function &f, Number a, Number b, Number fa, Number fb)
{
    if (fa == 0)
        return a;
    if (fb == 0)
        return b;
    Number c = a, fc = fa, d = b - a, e = d;
    for (int i = 0; i < 200; ++i) {
        if ((fb > 0) == (fc > 0)) {
            c = a;
            fc = fa;
            d = e = b - a;
        }
        if (std::fabs(fc) < std::fabs(fb)) {
            a = b;
            b = c;
            c = a;
            fa = fb;
            fb = fc;
            fc = fa;
        }
        const Number tolerance = 2 * std::numeric_limits<Number>::epsilon() * std::fabs(b) + 1e-300;
        const Number m = (c - b) / 2;
        if (std::fabs(m) <= tolerance || fb == 0)
            return b;
        if (std::fabs(e) >= tolerance && std::fabs(fa) > std::fabs(fb)) {
            Number p, q, r;
            const Number s = fb / fa;
            if (a == c) {
                p = 2 * m * s;
                q = 1 - s;
            } else {
                q = fa / fc;
                r = fb / fc;
                p = s * (2 * m * q * (q - r) - (b - a) * (r - 1));
                q = (q - 1) * (r - 1) * (s - 1);
            }
            if (p > 0)
                q = -q;
            else
                p = -p;
            if (2 * p < std::min(3 * m * q - std::fabs(tolerance * q), std::fabs(e * q))) {
                e = d;
                d = p / q;
            } else {
                d = e = m;
            }
        } else {
            d = e = m;
        }
        a = b;
        fa = fb;
        b += std::fabs(d) > tolerance ? d : (m > 0 ? tolerance : -tolerance);
        fb = f(b);
        if (!std::isfinite(fb))
            throw CalcError{u"fzero met a value that is not finite at %1"_s.arg(b)};
    }
    return b;
}

Number findZero(const Function &f, const Value &start)
{
    if (start.isArray() && start.size() == 2) {
        const Number a = start.at(0);
        const Number b = start.at(1);
        const Number fa = f(a);
        const Number fb = f(b);
        if ((fa > 0) == (fb > 0) && fa != 0 && fb != 0)
            throw CalcError{u"fzero needs the function to change sign between %1 and %2"_s.arg(a).arg(b)};
        return brent(f, a, b, fa, fb);
    }
    const Number x = start.number();
    const Number fx = f(x);
    if (fx == 0)
        return x;
    // Further out on both sides until the sign changes, as MATLAB looks.
    Number step = x == 0 ? 0.02 : std::fabs(x) / 50;
    for (int i = 0; i < 120; ++i) {
        for (const Number other : {x - step, x + step}) {
            const Number fo = f(other);
            if (std::isfinite(fo) && ((fo > 0) != (fx > 0) || fo == 0))
                return other < x ? brent(f, other, x, fo, fx) : brent(f, x, other, fx, fo);
        }
        step *= std::sqrt(2.0);
    }
    throw CalcError{u"fzero found no change of sign near %1"_s.arg(x)};
}

Number gcd2(Number a, Number b)
{
    a = std::fabs(integerArg(a, "gcd"));
    b = std::fabs(integerArg(b, "gcd"));
    while (b != 0) {
        const Number t = std::fmod(a, b);
        a = b;
        b = t;
    }
    return a;
}

Number binomial(Number n, Number k)
{
    integerArg(n, "binomial");
    integerArg(k, "binomial");
    if (k < 0 || k > n)
        return 0;
    k = std::min(k, n - k);
    Number result = 1;
    for (Number i = 1; i <= k; ++i)
        result = result * (n - k + i) / i;
    return std::round(result);
}

QList<FunctionInfo> makeFunctions()
{
    QList<FunctionInfo> f;
    auto add = [&f](const QString &name, const QString &usage, const QString &description,
                    const QString &category, int minArgs, int maxArgs, auto call) {
        f.append({name, usage, description, category, minArgs, maxArgs, call});
    };
    auto unary = [&add](const QString &name, const QString &description, const QString &category,
                        Number (*fn)(Number)) {
        add(name, name + u"(x)"_s, description, category, 1, 1,
            [fn, name](const Args &a, const Environment &) {
                return checked(fn(a[0]), name.toUtf8().constData());
            });
    };

    const QString general = u"General"_s;
    unary(u"abs"_s, u"Absolute value"_s, general, [](Number x) { return std::fabs(x); });
    unary(u"sign"_s, u"-1, 0 or 1 by the sign of x"_s, general,
          [](Number x) { return Number(x > 0 ? 1 : x < 0 ? -1 : 0); });
    unary(u"ceil"_s, u"Smallest integer not less than x"_s, general, [](Number x) { return std::ceil(x); });
    unary(u"floor"_s, u"Largest integer not greater than x"_s, general, [](Number x) { return std::floor(x); });
    add(u"round"_s, u"round(x [, places])"_s, u"x rounded to the nearest integer, or to places decimals"_s, general,
        1, 2, [](const Args &a, const Environment &) {
            const Number scale = std::pow(10.0, nth(a, 1, 0));
            return std::round(a[0] * scale) / scale;
        });
    unary(u"trunc"_s, u"x with its fraction cut off"_s, general, [](Number x) { return std::trunc(x); });
    unary(u"int"_s, u"The integer part of x"_s, general, [](Number x) { return std::trunc(x); });
    unary(u"frac"_s, u"The fractional part of x"_s, general, [](Number x) { return x - std::trunc(x); });
    unary(u"sqrt"_s, u"Square root"_s, general, [](Number x) { return std::sqrt(x); });
    unary(u"cbrt"_s, u"Cube root"_s, general, [](Number x) { return std::cbrt(x); });
    unary(u"exp"_s, u"e to the power of x"_s, general, [](Number x) { return std::exp(x); });
    unary(u"ln"_s, u"Natural logarithm"_s, general, [](Number x) { return std::log(x); });
    add(u"log"_s, u"log(x) or log(base, x)"_s, u"Logarithm to base 10, or to the given base"_s, general, 1, 2,
        [](const Args &a, const Environment &) {
            if (a.size() == 1)
                return checked(std::log10(a[0]), "log");
            return checked(std::log(a[1]) / std::log(a[0]), "log");
        });
    unary(u"lg"_s, u"Logarithm to base 10"_s, general, [](Number x) { return std::log10(x); });
    unary(u"lb"_s, u"Logarithm to base 2"_s, general, [](Number x) { return std::log2(x); });
    unary(u"log2"_s, u"Logarithm to base 2"_s, general, [](Number x) { return std::log2(x); });
    add(u"hypot"_s, u"hypot(x, y)"_s, u"Length of the hypotenuse, sqrt(x² + y²)"_s, general, 2, 2,
        [](const Args &a, const Environment &) { return std::hypot(a[0], a[1]); });
    unary(u"gamma"_s, u"Gamma function"_s, general, [](Number x) { return std::tgamma(x); });
    unary(u"lngamma"_s, u"Natural logarithm of the gamma function"_s, general,
          [](Number x) { return std::lgamma(x); });
    add(u"random"_s, u"random()"_s, u"A random number from 0 up to 1"_s, general, 0, 0,
        [](const Args &, const Environment &) { return QRandomGenerator::global()->generateDouble(); });

    const QString trig = u"Trigonometry"_s;
    auto angleIn = [&add, &trig](const QString &name, const QString &description, Number (*fn)(Number)) {
        add(name, name + u"(x)"_s, description, trig, 1, 1, [fn, name](const Args &a, const Environment &env) {
            return checked(fn(env.toRadians(a[0])), name.toUtf8().constData());
        });
    };
    auto angleOut = [&add, &trig](const QString &name, const QString &description, Number (*fn)(Number)) {
        add(name, name + u"(x)"_s, description, trig, 1, 1, [fn, name](const Args &a, const Environment &env) {
            return env.fromRadians(checked(fn(a[0]), name.toUtf8().constData()));
        });
    };
    angleIn(u"sin"_s, u"Sine"_s, [](Number x) { return std::sin(x); });
    angleIn(u"cos"_s, u"Cosine"_s, [](Number x) { return std::cos(x); });
    angleIn(u"tan"_s, u"Tangent"_s, [](Number x) { return std::tan(x); });
    angleIn(u"cot"_s, u"Cotangent"_s, [](Number x) { return 1 / std::tan(x); });
    angleIn(u"sec"_s, u"Secant"_s, [](Number x) { return 1 / std::cos(x); });
    angleIn(u"csc"_s, u"Cosecant"_s, [](Number x) { return 1 / std::sin(x); });
    angleOut(u"asin"_s, u"Arc sine"_s, [](Number x) { return std::asin(x); });
    angleOut(u"acos"_s, u"Arc cosine"_s, [](Number x) { return std::acos(x); });
    angleOut(u"atan"_s, u"Arc tangent"_s, [](Number x) { return std::atan(x); });
    angleOut(u"acot"_s, u"Arc cotangent"_s, [](Number x) { return std::atan(1 / x); });
    add(u"atan2"_s, u"atan2(y, x)"_s, u"Angle of the point (x, y)"_s, trig, 2, 2,
        [](const Args &a, const Environment &env) { return env.fromRadians(std::atan2(a[0], a[1])); });
    add(u"degrees"_s, u"degrees(x)"_s, u"Radians to degrees"_s, trig, 1, 1,
        [](const Args &a, const Environment &) { return a[0] * 180 / std::numbers::pi; });
    add(u"radians"_s, u"radians(x)"_s, u"Degrees to radians"_s, trig, 1, 1,
        [](const Args &a, const Environment &) { return a[0] * std::numbers::pi / 180; });

    const QString hyperbolic = u"Hyperbolic"_s;
    unary(u"sinh"_s, u"Hyperbolic sine"_s, hyperbolic, [](Number x) { return std::sinh(x); });
    unary(u"cosh"_s, u"Hyperbolic cosine"_s, hyperbolic, [](Number x) { return std::cosh(x); });
    unary(u"tanh"_s, u"Hyperbolic tangent"_s, hyperbolic, [](Number x) { return std::tanh(x); });
    unary(u"asinh"_s, u"Inverse hyperbolic sine"_s, hyperbolic, [](Number x) { return std::asinh(x); });
    unary(u"acosh"_s, u"Inverse hyperbolic cosine"_s, hyperbolic, [](Number x) { return std::acosh(x); });
    unary(u"atanh"_s, u"Inverse hyperbolic tangent"_s, hyperbolic, [](Number x) { return std::atanh(x); });

    const QString statistics = u"Statistics"_s;
    auto nary = [&add, &f, &statistics](const QString &name, const QString &description,
                                        Number (*fn)(const Args &)) {
        add(name, name + u"(x, y, ...)"_s, description, statistics, 1, -1,
            [fn](const Args &a, const Environment &) { return fn(a); });
        f.last().alongColumns = true;
    };
    // [m, i] = max(v): the extreme and where it is first, along columns
    // as max(A) goes.
    auto extreme = [](bool largest) {
        return [largest](const QList<Value> &a, int, const Environment &) -> QList<Value> {
            if (!a[0].isArray() || a.size() == 2)
                throw CalcError{u"[m, i] = %1(v) takes one array"_s.arg(largest ? u"max"_s : u"min"_s)};
            int dim = reductionDimension(largest ? u"max"_s : u"min"_s, a);
            if (dim == 0)
                dim = naturalDimension(a[0]);
            Args values;
            Args places;
            for (const Args &slice : slices(a[0], dim)) {
                if (slice.isEmpty())
                    throw CalcError{u"An empty array has no extreme"_s};
                qsizetype at = 0;
                for (qsizetype i = 1; i < slice.size(); ++i) {
                    if (largest ? slice[i] > slice[at] : slice[i] < slice[at])
                        at = i;
                }
                values.append(slice[at]);
                places.append(Number(at + 1));
            }
            return {gathered(values, dim), gathered(places, dim)};
        };
    };
    nary(u"min"_s, u"The smallest value; of a matrix, of each column"_s,
         [](const Args &a) { return *std::min_element(a.cbegin(), a.cend()); });
    f.last().maxOutputs = 2;
    f.last().callMultiple = extreme(false);
    nary(u"max"_s, u"The largest value; of a matrix, of each column"_s,
         [](const Args &a) { return *std::max_element(a.cbegin(), a.cend()); });
    f.last().maxOutputs = 2;
    f.last().callMultiple = extreme(true);
    nary(u"sum"_s, u"The sum of the values"_s, sum);
    nary(u"product"_s, u"The product of the values"_s,
         [](const Args &a) { return std::accumulate(a.cbegin(), a.cend(), Number(1), std::multiplies<>()); });
    nary(u"prod"_s, u"The product of the values"_s,
         [](const Args &a) { return std::accumulate(a.cbegin(), a.cend(), Number(1), std::multiplies<>()); });
    nary(u"average"_s, u"The arithmetic mean"_s, mean);
    nary(u"mean"_s, u"The arithmetic mean"_s, mean);
    nary(u"geomean"_s, u"The geometric mean"_s, [](const Args &a) {
        Number logs = 0;
        for (Number x : a) {
            if (x <= 0)
                throw CalcError{u"geomean needs positive values"_s};
            logs += std::log(x);
        }
        return std::exp(logs / a.size());
    });
    nary(u"median"_s, u"The middle value"_s, [](const Args &a) {
        Args sorted = a;
        std::sort(sorted.begin(), sorted.end());
        const auto n = sorted.size();
        return n % 2 ? sorted[n / 2] : (sorted[n / 2 - 1] + sorted[n / 2]) / 2;
    });
    nary(u"variance"_s, u"The population variance"_s, variance);
    nary(u"stddev"_s, u"The population standard deviation"_s,
         [](const Args &a) { return std::sqrt(variance(a)); });
    nary(u"var"_s, u"The sample variance, divided by n - 1, as MATLAB's var"_s, sampleVariance);
    nary(u"std"_s, u"The sample standard deviation, as MATLAB's std"_s,
         [](const Args &a) { return std::sqrt(sampleVariance(a)); });
    nary(u"any"_s, u"1 if any value is not zero; of a matrix, for each column"_s, [](const Args &a) {
        return Number(std::any_of(a.cbegin(), a.cend(), [](Number x) { return x != 0; }));
    });
    nary(u"all"_s, u"1 if every value is not zero; of a matrix, for each column"_s, [](const Args &a) {
        return Number(std::all_of(a.cbegin(), a.cend(), [](Number x) { return x != 0; }));
    });

    const QString discrete = u"Integers"_s;
    add(u"binomial"_s, u"binomial(n, k)"_s, u"Ways to choose k of n, the binomial coefficient"_s, discrete, 2, 2,
        [](const Args &a, const Environment &) { return binomial(a[0], a[1]); });
    add(u"ncr"_s, u"ncr(n, k)"_s, u"Combinations of k out of n"_s, discrete, 2, 2,
        [](const Args &a, const Environment &) { return binomial(a[0], a[1]); });
    add(u"npr"_s, u"npr(n, k)"_s, u"Permutations of k out of n"_s, discrete, 2, 2,
        [](const Args &a, const Environment &) {
            integerArg(a[0], "npr");
            integerArg(a[1], "npr");
            if (a[1] < 0 || a[1] > a[0])
                return Number(0);
            Number result = 1;
            for (Number i = a[0] - a[1] + 1; i <= a[0]; ++i)
                result *= i;
            return result;
        });
    add(u"gcd"_s, u"gcd(x, y, ...)"_s, u"Greatest common divisor"_s, discrete, 2, -1,
        [](const Args &a, const Environment &) {
            Number result = a[0];
            for (qsizetype i = 1; i < a.size(); ++i)
                result = gcd2(result, a[i]);
            return result;
        });
    add(u"lcm"_s, u"lcm(x, y, ...)"_s, u"Least common multiple"_s, discrete, 2, -1,
        [](const Args &a, const Environment &) {
            Number result = std::fabs(integerArg(a[0], "lcm"));
            for (qsizetype i = 1; i < a.size(); ++i) {
                const Number g = gcd2(result, a[i]);
                result = g == 0 ? 0 : std::fabs(result * a[i]) / g;
            }
            return result;
        });
    add(u"mod"_s, u"mod(x, y)"_s, u"Remainder of x divided by y"_s, discrete, 2, 2,
        [](const Args &a, const Environment &) {
            if (a[1] == 0)
                throw CalcError{u"Division by zero"_s};
            return std::fmod(a[0], a[1]);
        });
    add(u"idiv"_s, u"idiv(x, y)"_s, u"x divided by y, rounded towards zero"_s, discrete, 2, 2,
        [](const Args &a, const Environment &) {
            if (a[1] == 0)
                throw CalcError{u"Division by zero"_s};
            return std::trunc(a[0] / a[1]);
        });
    add(u"mask"_s, u"mask(x, bits)"_s, u"The lowest bits of x"_s, discrete, 2, 2,
        [](const Args &a, const Environment &) {
            const qint64 bits = Environment::toInteger(a[1]);
            if (bits < 0 || bits > 62)
                throw CalcError{u"Bit count out of range"_s};
            return Number(Environment::toInteger(a[0]) & ((qint64(1) << bits) - 1));
        });
    // Functions of whole vectors.
    const QString vectors = u"Vectors"_s;
    auto whole = [&f, &vectors](const QString &name, const QString &usage, const QString &description, int minArgs,
                                int maxArgs, std::function<Value(const QList<Value> &)> call) {
        FunctionInfo info{name, usage, description, vectors, minArgs, maxArgs, {}};
        info.callValues = [call](const QList<Value> &a, const Environment &) { return call(a); };
        f.append(info);
    };
    // Functions of the elements in order want a vector, and give one in
    // the same direction.
    auto needVector = [](const Value &v, const char *what) {
        if (v.isArray() && !v.isVector())
            throw CalcError{u"%1 needs a vector, not a %2 matrix"_s.arg(QLatin1StringView(what), v.sizeText())};
    };
    auto like = [](const Value &v, QList<Number> elements) {
        return v.isArray() && v.cols() == 1 && v.rows() > 1 ? Value::column(std::move(elements))
                                                             : Value::vector(std::move(elements));
    };
    Q_UNUSED(needVector)
    // A vector along its length, a matrix column by column: each slice
    // through `fn`, which may shorten it.
    auto bySlices = [like](const Value &v, auto fn) -> Value {
        if (!v.isArray())
            return fn(Args{v.at(0)}).value(0, 0);
        if (v.isVector())
            return like(v, fn(v.elements()));
        QList<Args> parts;
        for (const Args &slice : slices(v, 1))
            parts.append(fn(slice));
        return assembled(parts, 1, parts.isEmpty() ? 0 : parts.first().size());
    };
    // The vector each element of v makes with what came before it.
    auto running = [bySlices](const Value &v, auto fn, const char *) {
        return bySlices(v, [fn](const Args &slice) {
            Args out;
            out.reserve(slice.size());
            for (qsizetype i = 0; i < slice.size(); ++i)
                out.append(i == 0 ? slice[0] : fn(out.last(), slice[i]));
            return out;
        });
    };
    whole(u"length"_s, u"length(v)"_s, u"The number of elements of a vector, the larger side of a matrix"_s, 1, 1,
          [](const QList<Value> &a) {
              return Value(a[0].isEmpty() ? 0 : Number(std::max(a[0].rows(), a[0].cols())));
          });
    whole(u"numel"_s, u"numel(A)"_s, u"The number of elements"_s, 1, 1,
          [](const QList<Value> &a) { return Value(Number(a[0].size())); });
    whole(u"linspace"_s, u"linspace(a, b [, n])"_s, u"n values from a to b evenly apart, 100 if n is not given"_s,
          2, 3, [](const QList<Value> &a) {
              const Number from = a[0].number();
              const Number to = a[1].number();
              const Number n = a.size() > 2 ? std::floor(a[2].number()) : 100;
              if (!(n >= 0) || n > Number(MaxVectorSize))
                  throw CalcError{u"linspace makes 0 to %1 values"_s.arg(MaxVectorSize)};
              QList<Number> out;
              for (qsizetype k = 0; k < qsizetype(n); ++k)
                  out.append(k + 1 == qsizetype(n) ? to : from + (to - from) * Number(k) / (n - 1));
              return Value::vector(std::move(out));
          });
    whole(u"cumsum"_s, u"cumsum(v)"_s, u"The running sum: each element added to those before it"_s, 1, 1,
          [running](const QList<Value> &a) { return running(a[0], std::plus<Number>(), "cumsum"); });
    whole(u"cumprod"_s, u"cumprod(v)"_s, u"The running product"_s, 1, 1,
          [running](const QList<Value> &a) { return running(a[0], std::multiplies<Number>(), "cumprod"); });
    whole(u"diff"_s, u"diff(v)"_s, u"The differences between neighboring elements; of a matrix, between rows"_s, 1,
          1, [like](const QList<Value> &a) {
              if (!a[0].isArray())
                  return Value::vector({});
              auto differences = [](const Args &slice) {
                  Args out;
                  for (qsizetype i = 1; i < slice.size(); ++i)
                      out.append(slice[i] - slice[i - 1]);
                  return out;
              };
              if (a[0].isVector())
                  return like(a[0], differences(a[0].elements()));
              QList<Args> parts;
              for (const Args &slice : slices(a[0], 1))
                  parts.append(differences(slice));
              return assembled(parts, 1, std::max<qsizetype>(0, a[0].rows() - 1));
          });
    // The order that sorts a slice, stable.
    auto sortOrder = [](const Args &slice) {
        QList<qsizetype> order(slice.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&slice](qsizetype x, qsizetype y) { return slice[x] < slice[y]; });
        return order;
    };
    whole(u"sort"_s, u"sort(v)"_s, u"The elements from the smallest up; of a matrix, each column"_s, 1, 1,
          [bySlices, sortOrder](const QList<Value> &a) {
              return bySlices(a[0], [sortOrder](const Args &slice) {
                  Args out;
                  for (qsizetype i : sortOrder(slice))
                      out.append(slice[i]);
                  return out;
              });
          });
    f.last().maxOutputs = 2;
    f.last().callMultiple = [bySlices, sortOrder](const QList<Value> &a, int, const Environment &) -> QList<Value> {
        const Value sorted = bySlices(a[0], [sortOrder](const Args &slice) {
            Args out;
            for (qsizetype i : sortOrder(slice))
                out.append(slice[i]);
            return out;
        });
        const Value places = bySlices(a[0], [sortOrder](const Args &slice) {
            Args out;
            for (qsizetype i : sortOrder(slice))
                out.append(Number(i + 1));
            return out;
        });
        return {sorted, places};
    };
    whole(u"flip"_s, u"flip(v)"_s, u"The elements in reverse order; of a matrix, the rows"_s, 1, 1,
          [bySlices](const QList<Value> &a) {
              return bySlices(a[0], [](const Args &slice) {
                  Args out = slice;
                  std::reverse(out.begin(), out.end());
                  return out;
              });
          });
    whole(u"find"_s, u"find(v)"_s, u"Where the elements that are not zero are, counted from 1"_s, 1, 1,
          [](const QList<Value> &a) {
              QList<Number> places;
              for (qsizetype i = 0; i < a[0].size(); ++i) {
                  if (a[0].at(i) != 0)
                      places.append(Number(i + 1));
              }
              return a[0].rows() == 1 ? Value::vector(places) : Value::column(places);
          });
    f.last().maxOutputs = 2;
    f.last().callMultiple = [](const QList<Value> &a, int, const Environment &) -> QList<Value> {
        QList<Number> rows;
        QList<Number> cols;
        for (qsizetype c = 0; c < a[0].cols(); ++c) {
            for (qsizetype r = 0; r < a[0].rows(); ++r) {
                if (a[0].at(r, c) != 0) {
                    rows.append(Number(r + 1));
                    cols.append(Number(c + 1));
                }
            }
        }
        if (a[0].rows() == 1)
            return {Value::vector(rows), Value::vector(cols)};
        return {Value::column(rows), Value::column(cols)};
    };
    whole(u"isequal"_s, u"isequal(A, B, ...)"_s, u"1 if the arrays have the same size and elements"_s, 2, -1,
          [](const QList<Value> &a) {
              for (qsizetype k = 1; k < a.size(); ++k) {
                  if (a[k].rows() != a[0].rows() || a[k].cols() != a[0].cols())
                      return Value(0);
                  for (qsizetype i = 0; i < a[0].size(); ++i) {
                      if (a[k].at(i) != a[0].at(i))
                          return Value(0);
                  }
              }
              return Value(1);
          });
    whole(u"dot"_s, u"dot(a, b)"_s, u"The dot product"_s, 2, 2, [](const QList<Value> &a) {
        checkSameSize(a[0], a[1], -1);
        const qsizetype n = std::max(a[0].size(), a[1].size());
        Number total = 0;
        for (qsizetype i = 0; i < n; ++i)
            total += a[0].at(i) * a[1].at(i);
        return Value(total);
    });
    whole(u"cross"_s, u"cross(a, b)"_s, u"The cross product of two vectors of three elements"_s, 2, 2,
          [like](const QList<Value> &a) {
              if (!a[0].isVector() || !a[1].isVector() || a[0].size() != 3 || a[1].size() != 3)
                  throw CalcError{u"cross needs two vectors of three elements"_s};
              const Value &u = a[0];
              const Value &v = a[1];
              return like(u, {u.at(1) * v.at(2) - u.at(2) * v.at(1), u.at(2) * v.at(0) - u.at(0) * v.at(2),
                              u.at(0) * v.at(1) - u.at(1) * v.at(0)});
          });
    whole(u"norm"_s, u"norm(A)"_s, u"The length of a vector; of a matrix, how far it stretches a vector at most"_s,
          1, 1, [](const QList<Value> &a) { return Value(Linear::norm(a[0])); });

    // Calculus and fitting.
    const QString calculus = u"Calculus"_s;
    auto withFunction = [&f, &calculus](const QString &name, const QString &usage, const QString &description,
                                        int minArgs, int maxArgs,
                                        std::function<Value(const Function &, const QList<Value> &)> call) {
        FunctionInfo info{name, usage, description, calculus, minArgs, maxArgs, {}};
        info.callWithFunction = [call](const Function &fn, const QList<Value> &a, const Environment &) {
            return call(fn, a);
        };
        f.append(info);
    };
    withFunction(u"integral"_s, u"integral(f, a, b)"_s,
                 u"The integral of f from a to b: integral(@(x) x^2, 0, 1) or integral(sin, 0, pi)"_s, 3, 3,
                 [](const Function &fn, const QList<Value> &a) {
                     const Number from = a[0].number();
                     const Number to = a[1].number();
                     return Value(from > to ? -integrate(fn, to, from) : integrate(fn, from, to));
                 });
    withFunction(u"fzero"_s, u"fzero(f, x0)"_s,
                 u"Where f is zero, near x0 or between the two values of [a, b]: fzero(@(x) cos(x) - x, 1)"_s, 2, 2,
                 [](const Function &fn, const QList<Value> &a) { return Value(findZero(fn, a[0])); });
    auto data = [&f, &calculus](const QString &name, const QString &usage, const QString &description, int minArgs,
                                int maxArgs, std::function<Value(const QList<Value> &)> call) {
        FunctionInfo info{name, usage, description, calculus, minArgs, maxArgs, {}};
        info.callValues = [call](const QList<Value> &a, const Environment &) { return call(a); };
        f.append(info);
    };
    auto vectorOf = [](const Value &v, const char *what) {
        if (v.isArray() && !v.isVector())
            throw CalcError{u"%1 needs vectors, not a %2 matrix"_s.arg(QLatin1StringView(what), v.sizeText())};
        return v.elements();
    };
    data(u"polyfit"_s, u"polyfit(x, y, n)"_s,
         u"The coefficients of the polynomial of degree n nearest the points, the highest power first"_s, 3, 3,
         [vectorOf](const QList<Value> &a) {
             const Args x = vectorOf(a[0], "polyfit");
             const Args y = vectorOf(a[1], "polyfit");
             const Number degree = a[2].number();
             if (x.size() != y.size())
                 throw CalcError{u"polyfit needs as many x as y, not %1 and %2"_s.arg(x.size()).arg(y.size())};
             if (!(degree >= 0) || std::floor(degree) != degree || degree > 100)
                 throw CalcError{u"polyfit needs a whole degree from 0"_s};
             const qsizetype n = qsizetype(degree) + 1;
             if (x.size() < n)
                 throw CalcError{u"polyfit needs at least %1 points for degree %2"_s.arg(n).arg(n - 1)};
             QList<Number> vandermonde(x.size() * n);
             for (qsizetype c = 0; c < n; ++c)
                 for (qsizetype r = 0; r < x.size(); ++r)
                     vandermonde[c * x.size() + r] = std::pow(x[r], Number(n - 1 - c));
             const Value coefficients = Linear::solve(Value::matrix(x.size(), n, vandermonde), Value::column(y));
             return Value::vector(coefficients.elements());
         });
    data(u"polyval"_s, u"polyval(p, x)"_s, u"The polynomial with coefficients p, the highest power first, at x"_s, 2,
         2, [vectorOf](const QList<Value> &a) {
             const Args p = vectorOf(a[0], "polyval");
             return elementwise(a[1], [&p](Number x) {
                 Number y = 0;
                 for (Number c : p)
                     y = y * x + c;
                 return y;
             });
         });
    data(u"roots"_s, u"roots(p)"_s, u"Where the polynomial with coefficients p, the highest power first, is zero"_s, 1,
         1, [vectorOf](const QList<Value> &a) {
             Args p = vectorOf(a[0], "roots");
             while (!p.isEmpty() && p.first() == 0)
                 p.removeFirst();
             qsizetype zeros = 0;
             while (!p.isEmpty() && p.last() == 0) {
                 p.removeLast();
                 ++zeros;
             }
             QList<Number> result;
             const qsizetype n = p.size() - 1;
             if (n > 0) {
                 // The eigenvalues of the companion matrix.
                 QList<Number> companion(n * n, 0);
                 for (qsizetype c = 0; c < n; ++c)
                     companion[c * n] = -p[c + 1] / p[0];
                 for (qsizetype r = 1; r < n; ++r)
                     companion[(r - 1) * n + r] = 1;
                 try {
                     result = Linear::eigenvalues(Value::matrix(n, n, companion));
                 } catch (const CalcError &) {
                     throw CalcError{u"The polynomial has complex roots, which reckon cannot show"_s};
                 }
             }
             for (qsizetype i = 0; i < zeros; ++i)
                 result.append(0);
             std::sort(result.begin(), result.end(), std::greater<>());
             return Value::column(result);
         });
    data(u"interp1"_s, u"interp1(x, y, xi)"_s,
         u"y at xi along the straight lines between the points (x, y); NaN outside them"_s, 3, 3,
         [vectorOf](const QList<Value> &a) {
             Args x = vectorOf(a[0], "interp1");
             Args y = vectorOf(a[1], "interp1");
             if (x.size() != y.size())
                 throw CalcError{u"interp1 needs as many x as y, not %1 and %2"_s.arg(x.size()).arg(y.size())};
             if (x.size() < 2)
                 throw CalcError{u"interp1 needs at least two points"_s};
             if (x.first() > x.last()) {
                 std::reverse(x.begin(), x.end());
                 std::reverse(y.begin(), y.end());
             }
             for (qsizetype i = 1; i < x.size(); ++i) {
                 if (!(x[i] > x[i - 1]))
                     throw CalcError{u"interp1 needs x that rise or fall, each different"_s};
             }
             return elementwise(a[2], [&x, &y](Number at) {
                 if (!(at >= x.first() && at <= x.last()))
                     return std::nan("");
                 const auto upper = std::lower_bound(x.cbegin(), x.cend(), at);
                 const qsizetype k = std::max<qsizetype>(1, upper - x.cbegin());
                 const Number t = (at - x[k - 1]) / (x[k] - x[k - 1]);
                 return y[k - 1] + t * (y[k] - y[k - 1]);
             });
         });
    data(u"trapz"_s, u"trapz(y) or trapz(x, y)"_s,
         u"The area under the points by the trapezoid rule, a step of 1 apart or at x"_s, 1, 2,
         [vectorOf](const QList<Value> &a) {
             const Args y = vectorOf(a.last(), "trapz");
             Args x;
             if (a.size() == 2) {
                 x = vectorOf(a[0], "trapz");
                 if (x.size() != y.size())
                     throw CalcError{u"trapz needs as many x as y, not %1 and %2"_s.arg(x.size()).arg(y.size())};
             } else {
                 for (qsizetype i = 0; i < y.size(); ++i)
                     x.append(Number(i));
             }
             Number total = 0;
             for (qsizetype i = 1; i < y.size(); ++i)
                 total += (x[i] - x[i - 1]) * (y[i] + y[i - 1]) / 2;
             return Value(total);
         });

    // Matrices.
    const QString linear = u"Linear algebra"_s;
    auto matrixFn = [&f, &linear](const QString &name, const QString &usage, const QString &description,
                                  int minArgs, int maxArgs, std::function<Value(const QList<Value> &)> call) {
        FunctionInfo info{name, usage, description, linear, minArgs, maxArgs, {}};
        info.callValues = [call](const QList<Value> &a, const Environment &) { return call(a); };
        f.append(info);
    };
    // A size given as a whole number from 0.
    auto extent = [](const Value &v, const char *what) {
        const Number n = v.number();
        if (!(n >= 0) || std::floor(n) != n || n > Number(MaxVectorSize))
            throw CalcError{u"%1 needs sizes that are whole numbers from 0"_s.arg(QLatin1StringView(what))};
        return qsizetype(n);
    };
    auto sized = [extent](const QList<Value> &a, const char *what, Number fill) {
        const qsizetype rows = extent(a[0], what);
        const qsizetype cols = a.size() > 1 ? extent(a[1], what) : rows;
        if (rows * cols > MaxVectorSize)
            throw CalcError{u"%1 would make too large an array"_s.arg(QLatin1StringView(what))};
        return Value::filled(rows, cols, fill);
    };
    matrixFn(u"zeros"_s, u"zeros(n [, m])"_s, u"An n×n matrix of zeros, or n×m"_s, 1, 2,
             [sized](const QList<Value> &a) { return sized(a, "zeros", 0); });
    matrixFn(u"ones"_s, u"ones(n [, m])"_s, u"An n×n matrix of ones, or n×m"_s, 1, 2,
             [sized](const QList<Value> &a) { return sized(a, "ones", 1); });
    matrixFn(u"eye"_s, u"eye(n)"_s, u"The n×n identity matrix"_s, 1, 1, [extent](const QList<Value> &a) {
        const qsizetype n = extent(a[0], "eye");
        if (n * n > MaxVectorSize)
            throw CalcError{u"eye would make too large an array"_s};
        return Linear::identity(n);
    });
    matrixFn(u"size"_s, u"size(A [, dim])"_s, u"The rows and columns of A, or how many along dim, 1 or 2"_s, 1, 2,
             [](const QList<Value> &a) {
                 if (a.size() == 1)
                     return Value::vector({Number(a[0].rows()), Number(a[0].cols())});
                 const Number dim = a[1].number();
                 if (dim != 1 && dim != 2)
                     throw CalcError{u"size counts along dimension 1 or 2"_s};
                 return Value(Number(dim == 1 ? a[0].rows() : a[0].cols()));
             });
    f.last().maxOutputs = 2;
    f.last().callMultiple = [](const QList<Value> &a, int, const Environment &) -> QList<Value> {
        return {Value(Number(a[0].rows())), Value(Number(a[0].cols()))};
    };
    matrixFn(u"reshape"_s, u"reshape(A, rows, cols)"_s, u"The elements of A, column by column, in a new shape"_s, 3,
             3, [extent](const QList<Value> &a) {
                 const qsizetype rows = extent(a[1], "reshape");
                 const qsizetype cols = extent(a[2], "reshape");
                 if (rows * cols != a[0].size()) {
                     throw CalcError{u"reshape cannot make %1 elements %2×%3"_s.arg(a[0].size()).arg(rows).arg(cols)};
                 }
                 return Value::matrix(rows, cols, a[0].elements());
             });
    matrixFn(u"diag"_s, u"diag(v) or diag(A)"_s, u"A matrix with v on its diagonal, or the diagonal of A"_s, 1, 1,
             [](const QList<Value> &a) {
                 const Value &v = a[0];
                 if (v.isVector() || !v.isArray()) {
                     const qsizetype n = v.size();
                     if (n * n > MaxVectorSize)
                         throw CalcError{u"diag would make too large an array"_s};
                     QList<Number> elements(n * n, 0);
                     for (qsizetype i = 0; i < n; ++i)
                         elements[i * n + i] = v.at(i);
                     return Value::matrix(n, n, std::move(elements));
                 }
                 QList<Number> elements;
                 for (qsizetype i = 0; i < std::min(v.rows(), v.cols()); ++i)
                     elements.append(v.at(i, i));
                 return Value::column(std::move(elements));
             });
    matrixFn(u"transpose"_s, u"transpose(A)"_s, u"A with rows and columns swapped, as A'"_s, 1, 1,
             [](const QList<Value> &a) { return Linear::transpose(a[0]); });
    matrixFn(u"inv"_s, u"inv(A)"_s, u"The inverse of a square matrix"_s, 1, 1,
             [](const QList<Value> &a) { return Linear::inverse(a[0]); });
    matrixFn(u"det"_s, u"det(A)"_s, u"The determinant of a square matrix"_s, 1, 1,
             [](const QList<Value> &a) { return Value(Linear::determinant(a[0])); });
    matrixFn(u"trace"_s, u"trace(A)"_s, u"The sum of the diagonal of a square matrix"_s, 1, 1,
             [](const QList<Value> &a) { return Value(Linear::trace(a[0])); });
    matrixFn(u"rank"_s, u"rank(A)"_s, u"How many rows of A are independent of each other"_s, 1, 1,
             [](const QList<Value> &a) { return Value(Number(Linear::rank(a[0]))); });
    matrixFn(u"rref"_s, u"rref(A)"_s, u"The reduced row echelon form of A"_s, 1, 1,
             [](const QList<Value> &a) { return Linear::rref(a[0]); });
    matrixFn(u"eig"_s, u"eig(A) or [V, D] = eig(A)"_s,
             u"The eigenvalues of a square matrix, from the smallest up, as a column; with V, the eigenvectors as its columns and the eigenvalues on the diagonal of D"_s,
             1, 1, [](const QList<Value> &a) {
                 const QList<Number> values = Linear::eigenvalues(a[0]);
                 return a[0].isArray() ? Value::column(values) : Value(values.first());
             });
    f.last().maxOutputs = 2;
    f.last().callMultiple = [](const QList<Value> &a, int, const Environment &) -> QList<Value> {
        const QList<Number> values = Linear::eigenvalues(a[0]);
        return {Linear::eigenvectors(a[0], values), Value::matrix(values.size(), values.size(), [&values] {
                    QList<Number> d(values.size() * values.size(), 0);
                    for (qsizetype i = 0; i < values.size(); ++i)
                        d[i * values.size() + i] = values[i];
                    return d;
                }())};
    };
    matrixFn(u"svd"_s, u"svd(A) or [U, S, V] = svd(A)"_s,
             u"The singular values of A from the largest down, as a column; or A as U S V'"_s, 1, 1,
             [](const QList<Value> &a) { return Value::column(Linear::singularValues(a[0])); });
    f.last().maxOutputs = 3;
    f.last().callMultiple = [](const QList<Value> &a, int, const Environment &) -> QList<Value> {
        const Linear::Svd d = Linear::svd(a[0]);
        return {d.u, d.s, d.v};
    };
    matrixFn(u"qr"_s, u"[Q, R] = qr(A)"_s, u"A as Q R, Q orthogonal and R upper triangular; alone, R"_s, 1, 1,
             [](const QList<Value> &a) { return Linear::qr(a[0]).second; });
    f.last().maxOutputs = 2;
    f.last().callMultiple = [](const QList<Value> &a, int, const Environment &) -> QList<Value> {
        const auto [q, r] = Linear::qr(a[0]);
        return {q, r};
    };
    matrixFn(u"lu"_s, u"[L, U, P] = lu(A)"_s,
             u"P A as L U, lower and upper triangular; [L, U] gives P' L as L, and lu(A) alone L + U - I"_s, 1, 1,
             [](const QList<Value> &a) {
                 const Linear::Lu d = Linear::lu(a[0]);
                 QList<Number> y(a[0].rows() * a[0].cols(), 0);
                 for (qsizetype c = 0; c < a[0].cols(); ++c)
                     for (qsizetype r = 0; r < a[0].rows(); ++r)
                         y[c * a[0].rows() + r] = c >= r ? (r < d.u.rows() ? d.u.at(r, c) : 0)
                                                         : (c < d.l.cols() ? d.l.at(r, c) : 0);
                 return Value::matrix(a[0].rows(), a[0].cols(), std::move(y));
             });
    f.last().maxOutputs = 3;
    f.last().callMultiple = [](const QList<Value> &a, int count, const Environment &) -> QList<Value> {
        const Linear::Lu d = Linear::lu(a[0]);
        if (count == 2)
            return {Linear::multiply(Linear::transpose(d.p), d.l), d.u};
        return {d.l, d.u, d.p};
    };
    matrixFn(u"null"_s, u"null(A)"_s, u"An orthonormal basis of the vectors A takes to zero, as columns"_s, 1, 1,
             [](const QList<Value> &a) { return Linear::nullSpace(a[0]); });
    matrixFn(u"pinv"_s, u"pinv(A)"_s, u"The pseudoinverse, which solves in the least squares sense"_s, 1, 1,
             [](const QList<Value> &a) { return Linear::pseudoInverse(a[0]); });
    matrixFn(u"cond"_s, u"cond(A)"_s, u"The condition number: how much A can magnify an error"_s, 1, 1,
             [](const QList<Value> &a) { return Value(Linear::condition(a[0])); });
    matrixFn(u"kron"_s, u"kron(A, B)"_s, u"The Kronecker product: each element of A times B"_s, 2, 2,
             [](const QList<Value> &a) { return Linear::kron(a[0], a[1]); });
    matrixFn(u"expm"_s, u"expm(A)"_s, u"e to the power of a square matrix"_s, 1, 1,
             [](const QList<Value> &a) { return Linear::exponential(a[0]); });
    return f;
}

} // namespace

std::optional<Value> reduceAlong(const FunctionInfo &function, const QList<Value> &arguments, const Environment &env)
{
    const int dim = reductionDimension(function.name, arguments);
    if (dim == 0)
        return std::nullopt;
    Args results;
    for (const Args &slice : slices(arguments[0], dim)) {
        if (slice.isEmpty())
            throw CalcError{u"%1 of an empty slice"_s.arg(function.name)};
        results.append(function.call(slice, env));
    }
    return gathered(results, dim);
}

QString FunctionInfo::arityDescription() const
{
    if (maxArgs < 0)
        return minArgs <= 1 ? u"at least one argument"_s : u"at least %1 arguments"_s.arg(minArgs);
    if (minArgs == maxArgs)
        return minArgs == 1 ? u"one argument"_s : u"%1 arguments"_s.arg(minArgs);
    return u"%1 to %2 arguments"_s.arg(minArgs).arg(maxArgs);
}

const QList<FunctionInfo> &builtinFunctions()
{
    static const QList<FunctionInfo> functions = makeFunctions();
    return functions;
}

const FunctionInfo *findBuiltinFunction(const QString &name)
{
    static const QHash<QString, const FunctionInfo *> index = [] {
        QHash<QString, const FunctionInfo *> map;
        for (const FunctionInfo &function : builtinFunctions())
            map.insert(function.name, &function);
        return map;
    }();
    return index.value(name, nullptr);
}
