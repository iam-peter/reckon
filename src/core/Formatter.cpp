#include "Formatter.h"

#include <QLocale>
#include <QStringList>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

// Puts a thin space between every three digits before the point.
QString grouped(QString digits)
{
    const qsizetype point = digits.indexOf(u'.');
    qsizetype end = point < 0 ? digits.size() : point;
    qsizetype start = digits.startsWith(u'-') ? 1 : 0;
    for (qsizetype i = end - 3; i > start; i -= 3)
        digits.insert(i, u'\u2009');
    return digits;
}

QString stripTrailingZeros(QString s)
{
    if (!s.contains(u'.'))
        return s;
    while (s.endsWith(u'0'))
        s.chop(1);
    if (s.endsWith(u'.'))
        s.chop(1);
    return s;
}

// "1e+20" -> "1e20", "1e-05" -> "1e-5".
QString tidyExponent(QString s)
{
    const qsizetype e = s.indexOf(u'e');
    if (e < 0)
        return stripTrailingZeros(s);
    QString mantissa = s.left(e);
    QString exponent = s.mid(e + 1);
    const bool negative = exponent.startsWith(u'-');
    exponent.remove(u'+');
    exponent.remove(u'-');
    while (exponent.size() > 1 && exponent.startsWith(u'0'))
        exponent.remove(0, 1);
    return stripTrailingZeros(mantissa) + u'e' + (negative ? u"-"_s : QString()) + exponent;
}

// The power of ten of the leading digit: 2 for 345, -3 for 0.00345.
int decade(const Number &magnitude)
{
    // From the text, which rounding cannot get wrong the way log10 can.
    const QString e = num::toText(magnitude, 'e', 0);
    return e.mid(e.indexOf(u'e') + 1).toInt();
}

// Up to `digits` significant digits, as %g would, without its limit of
// 17: plain from 1e-5 up to where the digits run out, then exponents.
QString significant(const Number &value, int digits)
{
    const Number magnitude = num::fabs(value);
    // Rounding to the digits first may carry 9.99… up to 10.
    const QString rounded = num::toText(value, 'e', digits - 1);
    const int exponent = rounded.mid(rounded.indexOf(u'e') + 1).toInt();
    if (magnitude != 0 && (exponent < -5 || exponent >= digits))
        return tidyExponent(rounded);
    return stripTrailingZeros(num::toText(value, 'f', std::max(0, digits - 1 - exponent)));
}

QString general(const Number &value, int precision, int digits, bool group)
{
    QString s;
    if (precision < 0) {
        s = significant(value, digits);
    } else {
        // Fixed decimals, unless the number is too large or small for them.
        const Number magnitude = num::fabs(value);
        if (magnitude != 0 && (decade(magnitude) >= digits || magnitude < num::pow(10, -precision) / 2))
            s = tidyExponent(num::toText(value, 'e', precision));
        else
            s = num::toText(value, 'f', precision);
    }
    return group && !s.contains(u'e') ? grouped(s) : s;
}

QString fixed(const Number &value, int precision, int digits, bool group)
{
    QString s;
    if (precision >= 0) {
        s = num::toText(value, 'f', precision);
    } else {
        // As many decimals as the significant digits leave.
        const int places = value == 0 ? 0 : std::clamp(digits - 1 - decade(num::fabs(value)), 0, digits);
        s = stripTrailingZeros(num::toText(value, 'f', places));
    }
    return group ? grouped(s) : s;
}

QString scientific(const Number &value, int precision, int digits)
{
    return tidyExponent(num::toText(value, 'e', precision < 0 ? digits - 1 : precision));
}

QString engineering(const Number &value, int precision, int digits)
{
    if (value == 0)
        return precision < 0 ? u"0"_s : num::toText(Number(0), 'f', precision);
    const int places = precision < 0 ? digits - 1 : precision;
    // Rounded first, so 999.96 with one place goes to 1e3.
    const QString rounded = num::toText(value, 'e', places);
    Number mantissa;
    num::fromText(rounded.left(rounded.indexOf(u'e')), mantissa);
    int exponent = rounded.mid(rounded.indexOf(u'e') + 1).toInt();
    const int shift = ((exponent % 3) + 3) % 3;
    exponent -= shift;
    for (int i = 0; i < shift; ++i)
        mantissa *= 10;
    QString m = num::toText(mantissa, 'f', std::max(0, places - shift));
    if (precision < 0)
        m = stripTrailingZeros(m);
    return m + u'e' + QString::number(exponent);
}

QString based(const Number &value, int base, const QString &prefix, int precision, int digits)
{
    // Whole numbers of up to 64 bits, signed or not, and fractions.
    static const Number limit = num::fromText("18446744073709551616");
    if (!num::isfinite(value) || num::fabs(value) >= limit)
        return general(value, -1, digits, false);
    const bool negative = value < 0;
    const Number magnitude = num::fabs(value);
    const Number whole = num::floor(magnitude);
    QString s = QString::number(whole.convert_to<qulonglong>(), base);
    Number fraction = magnitude - whole;
    if (fraction > 0) {
        s += u'.';
        const int places = precision < 0 ? 12 : precision;
        for (int i = 0; i < places && (fraction > 0 || precision >= 0); ++i) {
            fraction *= base;
            const int digit = fraction.convert_to<int>();
            s += QString::number(digit, base);
            fraction -= digit;
        }
        if (precision < 0)
            s = stripTrailingZeros(s);
    }
    return (negative ? u"-"_s : QString()) + prefix + s;
}

} // namespace

QString formatNumber(Number value, const NumberFormat &format)
{
    if (num::isnan(value))
        return u"NaN"_s;
    if (num::isinf(value))
        return value < 0 ? u"-∞"_s : u"∞"_s;
    // -0 reads as 0.
    if (value == 0)
        value = 0;
    const int digits = std::clamp(format.digits, 1, 55);
    switch (format.mode) {
    case NumberFormat::General:
        return general(value, format.precision, digits, format.groupDigits);
    case NumberFormat::Fixed:
        return fixed(value, format.precision, digits, format.groupDigits);
    case NumberFormat::Scientific:
        return scientific(value, format.precision, digits);
    case NumberFormat::Engineering:
        return engineering(value, format.precision, digits);
    case NumberFormat::Binary:
        return based(value, 2, u"0b"_s, format.precision, digits);
    case NumberFormat::Octal:
        return based(value, 8, u"0o"_s, format.precision, digits);
    case NumberFormat::Hexadecimal:
        return based(value, 16, u"0x"_s, format.precision, digits);
    }
    return significant(value, digits);
}

namespace {

// The places to show out of n: all of them, or the first ones and the
// last, -1 standing for the gap.
QList<qsizetype> shownPlaces(qsizetype n, qsizetype limit, qsizetype tail)
{
    QList<qsizetype> places;
    const bool cut = limit > 0 && n > limit;
    const qsizetype head = cut ? std::max<qsizetype>(limit - tail, 1) : n;
    for (qsizetype i = 0; i < head; ++i)
        places.append(i);
    if (cut) {
        places.append(-1);
        for (qsizetype i = n - tail; i < n; ++i)
            places.append(i);
    }
    return places;
}

} // namespace

QString formatResult(const Value &value, const NumberFormat &format, qsizetype limit)
{
    switch (value.kind()) {
    case Value::Kind::Text:
        return quotedText(value.text());
    case Value::Kind::Date:
        return dateText(value.seconds());
    case Value::Kind::Cell: {
        NumberFormat element = format;
        element.digits = std::min(format.digits, NumberFormat::ElementDigits);
        QStringList rows;
        for (qsizetype r : shownPlaces(value.rows(), limit, 2)) {
            if (r < 0) {
                rows.append(u"…"_s);
                continue;
            }
            QStringList row;
            for (qsizetype c : shownPlaces(value.cols(), limit, 2))
                row.append(c < 0 ? u"…"_s : formatResult(value.cellAt(c * value.rows() + r), element, limit));
            rows.append(row.join(u", "_s));
        }
        return u'{' + rows.join(u"; "_s) + u'}';
    }
    case Value::Kind::Number:
        break;
    }
    if (value.hasUnit())
        return formatResult(value.scaled().withDimension({}), format, limit) + u' ' + value.unit();
    if (!value.isArray())
        return formatNumber(value.at(0), format);
    NumberFormat element = format;
    element.digits = std::min(format.digits, NumberFormat::ElementDigits);
    QStringList rows;
    for (qsizetype r : shownPlaces(value.rows(), limit, 2)) {
        if (r < 0) {
            rows.append(u"…"_s);
            continue;
        }
        QStringList row;
        for (qsizetype c : shownPlaces(value.cols(), limit, 2))
            row.append(c < 0 ? u"…"_s : formatNumber(value.at(r, c), element));
        rows.append(row.join(u", "_s));
    }
    return u'[' + rows.join(u"; "_s) + u']';
}

QList<QStringList> formatGrid(const Value &value, const NumberFormat &format, qsizetype limit)
{
    QList<QStringList> grid;
    // A quantity shows with its unit, as text.
    if (!value.isArray() || value.rows() < 2 || value.cols() < 1 || value.hasUnit())
        return grid;
    const QList<qsizetype> cols = shownPlaces(value.cols(), limit, 1);
    NumberFormat element = format;
    element.digits = std::min(format.digits, NumberFormat::ElementDigits);
    for (qsizetype r : shownPlaces(value.rows(), limit, 1)) {
        QStringList row;
        for (qsizetype c : cols)
            row.append(r < 0 ? (c < 0 ? u"⋱"_s : u"⋮"_s) : c < 0 ? u"⋯"_s : formatNumber(value.at(r, c), element));
        grid.append(row);
    }
    return grid;
}
