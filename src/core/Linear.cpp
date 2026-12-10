#include "Linear.h"

#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace Qt::StringLiterals;

namespace {

constexpr Number Epsilon = std::numeric_limits<Number>::epsilon();

// Row by row, which elimination walks along.
struct Dense
{
    qsizetype rows = 0;
    qsizetype cols = 0;
    std::vector<Number> data;

    Dense(qsizetype r, qsizetype c) : rows(r), cols(c), data(size_t(r * c), 0) {}
    explicit Dense(const Value &v) : Dense(v.rows(), v.cols())
    {
        for (qsizetype r = 0; r < rows; ++r)
            for (qsizetype c = 0; c < cols; ++c)
                (*this)(r, c) = v.at(r, c);
    }
    Number &operator()(qsizetype r, qsizetype c) { return data[size_t(r * cols + c)]; }
    Number operator()(qsizetype r, qsizetype c) const { return data[size_t(r * cols + c)]; }

    Value value() const
    {
        QList<Number> elements;
        elements.reserve(rows * cols);
        for (qsizetype c = 0; c < cols; ++c)
            for (qsizetype r = 0; r < rows; ++r)
                elements.append((*this)(r, c));
        return Value::matrix(rows, cols, std::move(elements));
    }

    Number largest() const
    {
        Number m = 0;
        for (Number x : data)
            m = std::max(m, std::fabs(x));
        return m;
    }
};

void needSquare(const Value &a, const char *what, int position)
{
    if (a.rows() != a.cols()) {
        throw CalcError{u"%1 needs a square matrix, not %2"_s.arg(QLatin1StringView(what), a.sizeText()),
                        position};
    }
}

// What counts as zero next to the matrix' largest element.
Number tolerance(const Dense &m)
{
    return Number(std::max(m.rows, m.cols)) * Epsilon * m.largest();
}

// LU with partial pivoting in place; the row swaps in `order`. False when
// a pivot is zero, the matrix singular.
bool decompose(Dense &m, std::vector<qsizetype> &order, int &sign)
{
    const qsizetype n = m.rows;
    const Number tiny = tolerance(m);
    order.resize(size_t(n));
    for (qsizetype i = 0; i < n; ++i)
        order[size_t(i)] = i;
    sign = 1;
    bool regular = true;
    for (qsizetype k = 0; k < n; ++k) {
        qsizetype pivot = k;
        for (qsizetype r = k + 1; r < n; ++r) {
            if (std::fabs(m(r, k)) > std::fabs(m(pivot, k)))
                pivot = r;
        }
        if (std::fabs(m(pivot, k)) <= tiny) {
            regular = false;
            m(pivot, k) = 0;
            continue;
        }
        if (pivot != k) {
            for (qsizetype c = 0; c < n; ++c)
                std::swap(m(k, c), m(pivot, c));
            std::swap(order[size_t(k)], order[size_t(pivot)]);
            sign = -sign;
        }
        for (qsizetype r = k + 1; r < n; ++r) {
            const Number f = m(r, k) / m(k, k);
            m(r, k) = f;
            for (qsizetype c = k + 1; c < n; ++c)
                m(r, c) -= f * m(k, c);
        }
    }
    return regular;
}

// Least squares by Householder QR: a has more rows than columns.
Dense leastSquares(Dense a, Dense b, int position)
{
    const qsizetype m = a.rows;
    const qsizetype n = a.cols;
    const Number tiny = tolerance(a);
    for (qsizetype k = 0; k < n; ++k) {
        Number norm = 0;
        for (qsizetype r = k; r < m; ++r)
            norm += a(r, k) * a(r, k);
        norm = std::sqrt(norm);
        if (norm <= tiny)
            throw CalcError{u"The columns of the matrix depend on each other"_s, position};
        const Number alpha = a(k, k) > 0 ? -norm : norm;
        std::vector<Number> v(size_t(m - k));
        for (qsizetype r = k; r < m; ++r)
            v[size_t(r - k)] = a(r, k);
        v[0] -= alpha;
        Number vv = 0;
        for (Number x : v)
            vv += x * x;
        auto reflect = [&](Dense &d) {
            for (qsizetype c = 0; c < d.cols; ++c) {
                Number dot = 0;
                for (qsizetype r = k; r < m; ++r)
                    dot += v[size_t(r - k)] * d(r, c);
                const Number f = 2 * dot / vv;
                for (qsizetype r = k; r < m; ++r)
                    d(r, c) -= f * v[size_t(r - k)];
            }
        };
        reflect(a);
        reflect(b);
    }
    Dense x(n, b.cols);
    for (qsizetype c = 0; c < b.cols; ++c) {
        for (qsizetype r = n - 1; r >= 0; --r) {
            Number s = b(r, c);
            for (qsizetype j = r + 1; j < n; ++j)
                s -= a(r, j) * x(j, c);
            x(r, c) = s / a(r, r);
        }
    }
    return x;
}

// Jacobi rotations: the eigenvalues of a symmetric matrix.
QList<Number> symmetricEigenvalues(Dense a)
{
    const qsizetype n = a.rows;
    for (int sweep = 0; sweep < 100; ++sweep) {
        Number off = 0;
        for (qsizetype p = 0; p < n; ++p)
            for (qsizetype q = p + 1; q < n; ++q)
                off += a(p, q) * a(p, q);
        if (off <= Epsilon * Epsilon * std::max<Number>(a.largest() * a.largest(), 1e-300))
            break;
        for (qsizetype p = 0; p < n; ++p) {
            for (qsizetype q = p + 1; q < n; ++q) {
                if (a(p, q) == 0)
                    continue;
                const Number theta = (a(q, q) - a(p, p)) / (2 * a(p, q));
                const Number t = (theta >= 0 ? 1 : -1) / (std::fabs(theta) + std::sqrt(theta * theta + 1));
                const Number c = 1 / std::sqrt(t * t + 1);
                const Number s = t * c;
                for (qsizetype k = 0; k < n; ++k) {
                    const Number kp = a(k, p);
                    const Number kq = a(k, q);
                    a(k, p) = c * kp - s * kq;
                    a(k, q) = s * kp + c * kq;
                }
                for (qsizetype k = 0; k < n; ++k) {
                    const Number pk = a(p, k);
                    const Number qk = a(q, k);
                    a(p, k) = c * pk - s * qk;
                    a(q, k) = s * pk + c * qk;
                }
            }
        }
    }
    QList<Number> values;
    for (qsizetype i = 0; i < n; ++i)
        values.append(a(i, i));
    std::sort(values.begin(), values.end());
    return values;
}

// The roots of x² - trace x + det for a 2×2 block; false when complex.
bool blockEigenvalues(Number a, Number b, Number c, Number d, Number &first, Number &second)
{
    const Number half = (a + d) / 2;
    const Number discriminant = (a - d) * (a - d) / 4 + b * c;
    if (discriminant < 0)
        return false;
    const Number root = std::sqrt(discriminant);
    first = half - root;
    second = half + root;
    return true;
}

// Hessenberg form, then QR steps with Wilkinson shifts, splitting off an
// eigenvalue, or a 2×2 block, whenever the subdiagonal lets go.
QList<Number> generalEigenvalues(Dense h, int position)
{
    const qsizetype n = h.rows;
    // Householder reflections to Hessenberg form.
    for (qsizetype k = 0; k + 2 < n; ++k) {
        Number norm = 0;
        for (qsizetype r = k + 1; r < n; ++r)
            norm += h(r, k) * h(r, k);
        norm = std::sqrt(norm);
        if (norm == 0)
            continue;
        const Number alpha = h(k + 1, k) > 0 ? -norm : norm;
        std::vector<Number> v(size_t(n - k - 1));
        for (qsizetype r = k + 1; r < n; ++r)
            v[size_t(r - k - 1)] = h(r, k);
        v[0] -= alpha;
        Number vv = 0;
        for (Number x : v)
            vv += x * x;
        if (vv == 0)
            continue;
        for (qsizetype c = 0; c < n; ++c) {
            Number dot = 0;
            for (qsizetype r = k + 1; r < n; ++r)
                dot += v[size_t(r - k - 1)] * h(r, c);
            for (qsizetype r = k + 1; r < n; ++r)
                h(r, c) -= 2 * dot / vv * v[size_t(r - k - 1)];
        }
        for (qsizetype r = 0; r < n; ++r) {
            Number dot = 0;
            for (qsizetype c = k + 1; c < n; ++c)
                dot += h(r, c) * v[size_t(c - k - 1)];
            for (qsizetype c = k + 1; c < n; ++c)
                h(r, c) -= 2 * dot / vv * v[size_t(c - k - 1)];
        }
    }

    const CalcError complex{u"The matrix has complex eigenvalues, which reckon cannot show"_s, position};
    QList<Number> values;
    qsizetype m = n;
    int stuck = 0;
    auto small = [&h](qsizetype r) {
        return std::fabs(h(r, r - 1)) <= Epsilon * (std::fabs(h(r, r)) + std::fabs(h(r - 1, r - 1)));
    };
    while (m > 0) {
        if (m == 1) {
            values.append(h(0, 0));
            break;
        }
        if (small(m - 1)) {
            values.append(h(m - 1, m - 1));
            --m;
            stuck = 0;
            continue;
        }
        if (m == 2 || small(m - 2)) {
            Number first = 0;
            Number second = 0;
            if (!blockEigenvalues(h(m - 2, m - 2), h(m - 2, m - 1), h(m - 1, m - 2), h(m - 1, m - 1), first,
                                  second)) {
                throw complex;
            }
            values.append(first);
            values.append(second);
            m -= 2;
            stuck = 0;
            continue;
        }
        if (++stuck > 60)
            throw CalcError{u"The eigenvalues did not converge"_s, position};
        // The eigenvalue of the trailing block nearest its corner, now
        // and then something else to shake a cycle loose.
        Number shift = h(m - 1, m - 1);
        Number first = 0;
        Number second = 0;
        if (blockEigenvalues(h(m - 2, m - 2), h(m - 2, m - 1), h(m - 1, m - 2), h(m - 1, m - 1), first, second))
            shift = std::fabs(first - h(m - 1, m - 1)) < std::fabs(second - h(m - 1, m - 1)) ? first : second;
        if (stuck % 11 == 10)
            shift += std::fabs(h(m - 1, m - 2)) + std::fabs(h(m - 2, m - 3));
        for (qsizetype k = 0; k < m; ++k)
            h(k, k) -= shift;
        std::vector<std::pair<Number, Number>> rotations;
        for (qsizetype k = 0; k + 1 < m; ++k) {
            const Number x = h(k, k);
            const Number y = h(k + 1, k);
            const Number r = std::hypot(x, y);
            const Number c = r == 0 ? 1 : x / r;
            const Number s = r == 0 ? 0 : y / r;
            rotations.emplace_back(c, s);
            for (qsizetype j = k; j < m; ++j) {
                const Number a = h(k, j);
                const Number b = h(k + 1, j);
                h(k, j) = c * a + s * b;
                h(k + 1, j) = -s * a + c * b;
            }
        }
        for (qsizetype k = 0; k + 1 < m; ++k) {
            const auto [c, s] = rotations[size_t(k)];
            for (qsizetype i = 0; i <= std::min(k + 2, m - 1); ++i) {
                const Number a = h(i, k);
                const Number b = h(i, k + 1);
                h(i, k) = c * a + s * b;
                h(i, k + 1) = -s * a + c * b;
            }
        }
        for (qsizetype k = 0; k < m; ++k)
            h(k, k) += shift;
    }
    std::sort(values.begin(), values.end());
    return values;
}

} // namespace

namespace Linear {

Value multiply(const Value &a, const Value &b, int position)
{
    if (a.cols() != b.rows()) {
        throw CalcError{u"The sizes do not fit, %1 times %2: use .* to multiply element by element"_s.arg(
                            a.sizeText(), b.sizeText()),
                        position};
    }
    const qsizetype n = a.rows();
    const qsizetype m = b.cols();
    const qsizetype inner = a.cols();
    QList<Number> elements(n * m, 0);
    for (qsizetype c = 0; c < m; ++c) {
        for (qsizetype k = 0; k < inner; ++k) {
            const Number f = b.at(k, c);
            if (f == 0)
                continue;
            for (qsizetype r = 0; r < n; ++r)
                elements[c * n + r] += a.at(r, k) * f;
        }
    }
    if (n == 1 && m == 1)
        return elements[0];
    return Value::matrix(n, m, std::move(elements));
}

Value transpose(const Value &a)
{
    if (!a.isArray())
        return a;
    QList<Number> elements;
    elements.reserve(a.size());
    for (qsizetype r = 0; r < a.rows(); ++r)
        for (qsizetype c = 0; c < a.cols(); ++c)
            elements.append(a.at(r, c));
    return Value::matrix(a.cols(), a.rows(), std::move(elements));
}

Value identity(qsizetype n)
{
    Value result = Value::filled(n, n, 0);
    QList<Number> elements = result.elements();
    for (qsizetype i = 0; i < n; ++i)
        elements[i * n + i] = 1;
    return Value::matrix(n, n, std::move(elements));
}

Value solve(const Value &a, const Value &b, int position)
{
    if (a.rows() != b.rows()) {
        throw CalcError{u"The sizes do not fit, %1 \\ %2: both need as many rows"_s.arg(a.sizeText(), b.sizeText()),
                        position};
    }
    if (a.rows() < a.cols())
        throw CalcError{u"More unknowns than equations: %1 has fewer rows than columns"_s.arg(a.sizeText()), position};
    Dense rhs(b);
    Value result;
    if (a.rows() > a.cols()) {
        result = leastSquares(Dense(a), rhs, position).value();
    } else {
        Dense lu(a);
        std::vector<qsizetype> order;
        int sign = 1;
        if (!decompose(lu, order, sign))
            throw CalcError{u"The matrix is singular"_s, position};
        const qsizetype n = lu.rows;
        Dense x(n, rhs.cols);
        for (qsizetype c = 0; c < rhs.cols; ++c) {
            std::vector<Number> y(static_cast<size_t>(n));
            for (qsizetype r = 0; r < n; ++r) {
                Number s = rhs(order[size_t(r)], c);
                for (qsizetype j = 0; j < r; ++j)
                    s -= lu(r, j) * y[size_t(j)];
                y[size_t(r)] = s;
            }
            for (qsizetype r = n - 1; r >= 0; --r) {
                Number s = y[size_t(r)];
                for (qsizetype j = r + 1; j < n; ++j)
                    s -= lu(r, j) * x(j, c);
                x(r, c) = s / lu(r, r);
            }
        }
        result = x.value();
    }
    return result.size() == 1 && !b.isArray() && !a.isArray() ? Value(result.at(0)) : result;
}

Value divideRight(const Value &a, const Value &b, int position)
{
    return transpose(solve(transpose(b), transpose(a), position));
}

Value inverse(const Value &a, int position)
{
    needSquare(a, "inv", position);
    return solve(a, identity(a.rows()), position);
}

Number determinant(const Value &a, int position)
{
    needSquare(a, "det", position);
    if (a.isEmpty())
        return 1;
    Dense lu(a);
    std::vector<qsizetype> order;
    int sign = 1;
    if (!decompose(lu, order, sign))
        return 0;
    Number result = sign;
    for (qsizetype i = 0; i < lu.rows; ++i)
        result *= lu(i, i);
    return result;
}

Value power(const Value &a, Number n, int position)
{
    needSquare(a, "A matrix power", position);
    if (std::floor(n) != n || std::fabs(n) > 1e9)
        throw CalcError{u"A matrix power needs a whole exponent: use .^ for element by element"_s, position};
    Value base = n < 0 ? inverse(a, position) : a;
    qint64 k = qint64(std::fabs(n));
    Value result = identity(a.rows());
    while (k > 0) {
        if (k & 1)
            result = multiply(result, base, position);
        k >>= 1;
        if (k > 0)
            base = multiply(base, base, position);
    }
    // 1×1 products come back as numbers.
    return result.isArray() ? result : Value::matrix(1, 1, {result.at(0)});
}

Value rref(const Value &a)
{
    Dense m(a);
    const Number tiny = tolerance(m);
    qsizetype row = 0;
    for (qsizetype c = 0; c < m.cols && row < m.rows; ++c) {
        qsizetype pivot = row;
        for (qsizetype r = row + 1; r < m.rows; ++r) {
            if (std::fabs(m(r, c)) > std::fabs(m(pivot, c)))
                pivot = r;
        }
        if (std::fabs(m(pivot, c)) <= tiny) {
            for (qsizetype r = row; r < m.rows; ++r)
                m(r, c) = 0;
            continue;
        }
        for (qsizetype j = 0; j < m.cols; ++j)
            std::swap(m(row, j), m(pivot, j));
        const Number p = m(row, c);
        for (qsizetype j = 0; j < m.cols; ++j)
            m(row, j) /= p;
        for (qsizetype r = 0; r < m.rows; ++r) {
            if (r == row || m(r, c) == 0)
                continue;
            const Number f = m(r, c);
            for (qsizetype j = 0; j < m.cols; ++j)
                m(r, j) -= f * m(row, j);
        }
        ++row;
    }
    return a.isArray() ? m.value() : Value(m(0, 0));
}

qsizetype rank(const Value &a)
{
    const Value reduced = rref(a);
    qsizetype count = 0;
    for (qsizetype r = 0; r < reduced.rows(); ++r) {
        for (qsizetype c = 0; c < reduced.cols(); ++c) {
            if (reduced.at(r, c) != 0) {
                ++count;
                break;
            }
        }
    }
    return count;
}

Number trace(const Value &a, int position)
{
    needSquare(a, "trace", position);
    Number sum = 0;
    for (qsizetype i = 0; i < a.rows(); ++i)
        sum += a.at(i, i);
    return sum;
}

QList<Number> eigenvalues(const Value &a, int position)
{
    needSquare(a, "eig", position);
    const Dense m(a);
    bool symmetric = true;
    for (qsizetype r = 0; r < m.rows && symmetric; ++r) {
        for (qsizetype c = r + 1; c < m.cols; ++c) {
            if (std::fabs(m(r, c) - m(c, r)) > tolerance(m)) {
                symmetric = false;
                break;
            }
        }
    }
    for (Number x : m.data) {
        if (!std::isfinite(x))
            throw CalcError{u"eig needs finite numbers"_s, position};
    }
    return symmetric ? symmetricEigenvalues(m) : generalEigenvalues(m, position);
}

Number norm(const Value &a)
{
    if (a.isVector() || !a.isArray()) {
        Number sum = 0;
        for (qsizetype i = 0; i < a.size(); ++i)
            sum += a.at(i) * a.at(i);
        return std::sqrt(sum);
    }
    const Value gram = multiply(transpose(a), a);
    const QList<Number> values = symmetricEigenvalues(Dense(gram));
    return values.isEmpty() ? 0 : std::sqrt(std::max<Number>(values.last(), 0));
}

} // namespace Linear
