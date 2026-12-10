#pragma once

#include "Math.h"
#include "Number.h"
#include "Units.h"

#include <QList>
#include <QString>

#include <memory>
#include <optional>
#include <utility>

// What an expression comes to: a number, or an array, a matrix of rows
// and columns such as [1 2; 3 4]. A vector is an array of one row, such
// as 1:5, or of one column. Arithmetic on arrays goes element by element
// (see elementwise()), but for * / \ and ^ of two arrays, which are
// MATLAB's matrix algebra.
//
// Elements are stored column by column, as MATLAB stores them, so the
// k-th element of A(k) and A(:) is at(k).
//
// Besides numbers a value is text, "abc"; a cell of values of any kind,
// {1, "a", [1 2]}; or a date, a moment in seconds since 1970 UTC.
class Value
{
public:
    enum class Kind : quint8 { Number, Text, Cell, Date };

    Value(Number number = 0) : m_number(std::move(number)) {}
    // Plain C++ numbers, which would otherwise need two conversions.
    Value(int number) : m_number(number) {}
    Value(long long number) : m_number(number) {}
    Value(double number) : m_number(number) {}

    // A row of numbers.
    static Value vector(QList<Number> elements)
    {
        const qsizetype n = elements.size();
        return matrix(1, n, std::move(elements));
    }
    // A column of numbers.
    static Value column(QList<Number> elements)
    {
        const qsizetype n = elements.size();
        return matrix(n, 1, std::move(elements));
    }
    // `elements` column by column.
    static Value matrix(qsizetype rows, qsizetype cols, QList<Number> elements)
    {
        Value value;
        value.m_array = true;
        value.m_rows = rows;
        value.m_cols = cols;
        value.m_elements = std::move(elements);
        return value;
    }
    // rows × cols of `fill`.
    static Value filled(qsizetype rows, qsizetype cols, Number fill)
    {
        return matrix(rows, cols, QList<Number>(rows * cols, fill));
    }

    static Value text(QString text)
    {
        Value value;
        value.m_kind = Kind::Text;
        value.m_text = std::move(text);
        return value;
    }
    // `items` column by column, as a matrix has its elements.
    static Value cell(QList<Value> items, qsizetype rows = 1, qsizetype cols = -1)
    {
        Value value;
        value.m_kind = Kind::Cell;
        value.m_rows = rows;
        value.m_cols = cols < 0 ? items.size() : cols;
        value.m_cells = std::make_shared<const QList<Value>>(std::move(items));
        return value;
    }
    static Value date(Number seconds)
    {
        Value value(std::move(seconds));
        value.m_kind = Kind::Date;
        return value;
    }

    Kind kind() const { return m_kind; }
    bool isNumeric() const { return m_kind == Kind::Number; }
    bool isText() const { return m_kind == Kind::Text; }
    bool isCell() const { return m_kind == Kind::Cell; }
    bool isDate() const { return m_kind == Kind::Date; }
    const QString &text() const { return m_text; }
    // A cell's values, column by column.
    QList<Value> cells() const { return m_cells ? *m_cells : QList<Value>(); }
    qsizetype cellCount() const { return m_cells ? m_cells->size() : 0; }
    Value cellAt(qsizetype i) const { return m_cells->at(i); }
    // A date's seconds since 1970 UTC.
    Number seconds() const { return m_number; }
    // "text", "a cell", "a date", or "a number" for the rest.
    QString kindName() const;

    bool isArray() const { return m_array; }
    // An array of one row or one column, empty ones included.
    bool isVector() const { return m_array && (m_rows == 1 || m_cols == 1); }
    bool isEmpty() const { return m_array && m_elements.isEmpty(); }
    bool isSquare() const { return m_array && m_rows == m_cols; }
    // A number is 1 × 1.
    qsizetype rows() const { return m_array || isCell() ? m_rows : 1; }
    qsizetype cols() const { return m_array || isCell() ? m_cols : 1; }
    // How many elements: a number counts as one.
    qsizetype size() const { return m_array ? m_elements.size() : isCell() ? cellCount() : 1; }
    Number at(qsizetype i) const { return m_array ? m_elements[i] : m_number; }
    Number at(qsizetype row, qsizetype col) const { return m_array ? m_elements[col * m_rows + row] : m_number; }
    // Column by column.
    QList<Number> elements() const { return m_array ? m_elements : QList<Number>{m_number}; }
    // A comparison's array of 1s and 0s, which picks elements when it
    // indexes: v(v > 0). Arithmetic on it gives plain numbers again.
    bool isLogical() const { return m_logical; }
    Value logical() const
    {
        Value value = *this;
        value.m_logical = m_array;
        return value;
    }
    // A quantity's SI dimension, none for a plain number: 3 ft is 0.9144
    // with that of a meter. Its elements are in SI units.
    const Dimension &dimension() const { return m_dimension; }
    bool hasUnit() const { return !m_dimension.isNone(); }
    Value withDimension(const Dimension &dimension) const
    {
        Value value = *this;
        value.m_dimension = dimension;
        value.m_unit.clear();
        value.m_unitScale = 1;
        value.m_unitOffset = 0;
        return value;
    }
    // 3 ft in cm: shown as a number of `unit`, which is `scale` in SI,
    // counted from `offset`: 300 K in °C is 26.85.
    Value shownIn(const QString &unit, Number scale, Number offset = 0) const
    {
        Value value = *this;
        value.m_unit = unit;
        value.m_unitScale = std::move(scale);
        value.m_unitOffset = std::move(offset);
        return value;
    }
    // The unit it is shown in, "cm" or the SI one, "m"; empty for none.
    QString unit() const { return m_unit.isEmpty() ? m_dimension.text() : m_unit; }
    Number unitScale() const { return m_unitScale; }
    Number unitOffset() const { return m_unitOffset; }
    // The numbers as shown in its unit, without the unit.
    Value scaled() const;

    // The same elements in the shape of `other`.
    Value shapedLike(const Value &other) const
    {
        return other.isArray() ? matrix(other.rows(), other.cols(), elements()) : Value(at(0));
    }

    // The number; an array is an error at `position`.
    Number number(int position = -1) const;
    // The value written so that reading it back gives it again: 0.1 to 17
    // digits, an array in brackets, its rows apart by semicolons, and a
    // unit in parentheses with it, (9.81 m/s^2).
    QString source() const;
    // "2×3".
    QString sizeText() const;

    bool operator==(const Value &other) const;

private:
    Kind m_kind = Kind::Number;
    QString m_text;
    std::shared_ptr<const QList<Value>> m_cells;
    Number m_number = 0;
    QList<Number> m_elements;
    qsizetype m_rows = 1;
    qsizetype m_cols = 1;
    bool m_array = false;
    bool m_logical = false;
    Dimension m_dimension;
    QString m_unit;
    Number m_unitScale = 1;
    Number m_unitOffset = 0;
};

// "abc" as typed, its quotes doubled: "say ""hi""".
QString quotedText(const QString &text);
// A date as 2026-12-10 14:30:05 in local time, without the time at
// midnight, and with the fraction of a second when there is one.
QString dateText(const Number &seconds);
// Reads 2026-12-10, 2026-12-10 14:30, 2026-12-10T14:30:05Z and the like;
// nothing when the text is no date.
std::optional<Number> dateFromText(const QString &text);

// The arrays a range or a function makes stop at this many elements.
constexpr qsizetype MaxVectorSize = 10'000'000;

// Throws unless two arrays have the same shape; a number goes with any.
void checkSameSize(const Value &a, const Value &b, int position);

// f of each element; f of the number for a number.
template <typename F>
Value elementwise(const Value &a, F f)
{
    if (!a.isArray())
        return f(a.at(0));
    QList<Number> result;
    result.reserve(a.size());
    for (qsizetype i = 0; i < a.size(); ++i)
        result.append(f(a.at(i)));
    return Value::matrix(a.rows(), a.cols(), std::move(result));
}

// f of the elements in the same place; a number goes with every element
// of an array.
template <typename F>
Value elementwise(const Value &a, const Value &b, F f, int position = -1)
{
    if (!a.isArray() && !b.isArray())
        return f(a.at(0), b.at(0));
    checkSameSize(a, b, position);
    const Value &shape = a.isArray() ? a : b;
    const qsizetype n = shape.size();
    QList<Number> result;
    result.reserve(n);
    for (qsizetype i = 0; i < n; ++i)
        result.append(f(a.at(a.isArray() ? i : 0), b.at(b.isArray() ? i : 0)));
    return Value::matrix(shape.rows(), shape.cols(), std::move(result));
}
