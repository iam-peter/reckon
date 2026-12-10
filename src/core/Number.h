#pragma once

#include <QString>

#include <boost/multiprecision/cpp_dec_float.hpp>

// Every value reckon computes with: a decimal float of 60 significant
// digits, so 0.1 + 0.2 is exactly 0.3, 2^64 and 25! are exact, and a
// result shows up to 50 digits that are all right. Plotting, scripts and
// the views take doubles from it (see num::toDouble in Math.h).
using Number = boost::multiprecision::number<boost::multiprecision::cpp_dec_float<60>, boost::multiprecision::et_off>;

// What went wrong where: thrown while lexing, parsing or evaluating and
// caught at the top of Calculator, which shows it on the expression.
struct CalcError
{
    QString message;
    // Offset into the expression, or -1 when it has no single place.
    int position = -1;
};
