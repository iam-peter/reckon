#pragma once

#include "Number.h"

#include <QList>
#include <QString>

#include <utility>

// What an expression comes to: a number, or a vector, a row of numbers
// such as 1:5 or [1, 2, 3]. Arithmetic on vectors goes element by
// element (see elementwise()), as MATLAB's .* does.
class Value
{
public:
    Value(Number number = 0) : m_number(number) {}

    static Value vector(QList<Number> elements)
    {
        Value value;
        value.m_vector = true;
        value.m_elements = std::move(elements);
        return value;
    }

    bool isVector() const { return m_vector; }
    // A number counts as one element.
    qsizetype size() const { return m_vector ? m_elements.size() : 1; }
    Number at(qsizetype i) const { return m_vector ? m_elements[i] : m_number; }
    QList<Number> elements() const { return m_vector ? m_elements : QList<Number>{m_number}; }
    // The number; a vector is an error at `position`.
    Number number(int position = -1) const;
    // The value written so that reading it back gives it again: 0.1 to 17
    // digits, a vector in brackets.
    QString source() const;

    bool operator==(const Value &other) const = default;

private:
    Number m_number = 0;
    QList<Number> m_elements;
    bool m_vector = false;
};

// The vectors a range or a function makes stop at this many elements.
constexpr qsizetype MaxVectorSize = 10'000'000;

// Throws unless two vectors are as long as each other.
void checkSameSize(const Value &a, const Value &b, int position);

// f of each element; f of the number for a number.
template <typename F>
Value elementwise(const Value &a, F f)
{
    if (!a.isVector())
        return f(a.at(0));
    QList<Number> result;
    result.reserve(a.size());
    for (qsizetype i = 0; i < a.size(); ++i)
        result.append(f(a.at(i)));
    return Value::vector(std::move(result));
}

// f of the elements in the same place; a number goes with every element
// of a vector.
template <typename F>
Value elementwise(const Value &a, const Value &b, F f, int position = -1)
{
    if (!a.isVector() && !b.isVector())
        return f(a.at(0), b.at(0));
    checkSameSize(a, b, position);
    const qsizetype n = a.isVector() ? a.size() : b.size();
    QList<Number> result;
    result.reserve(n);
    for (qsizetype i = 0; i < n; ++i)
        result.append(f(a.at(i), b.at(i)));
    return Value::vector(std::move(result));
}
