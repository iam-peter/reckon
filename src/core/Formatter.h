#pragma once

#include "Value.h"

#include <QString>

// How results are written out.
struct NumberFormat
{
    enum Mode { General, Fixed, Scientific, Engineering, Binary, Octal, Hexadecimal };

    Mode mode = General;
    // Digits after the point; -1 shows as many as the value needs, up to
    // 15 significant digits.
    int precision = -1;
    // Thousands separated with thin spaces.
    bool groupDigits = false;
    // The most significant digits automatic precision shows; an array's
    // elements show at most ElementDigits of them.
    int digits = 50;
    static constexpr int ElementDigits = 15;
};

QString formatNumber(Number value, const NumberFormat &format = {});
// A number as formatNumber() has it, a vector as [1, 2, 3]; past `limit`
// elements, unless it is 0, the middle ones give way to an ellipsis.
QString formatResult(const Value &value, const NumberFormat &format = {}, qsizetype limit = 0);
// An array of more than one row as its rows of formatted elements, to
// show as a grid; past `limit` rows or columns, unless it is 0, the
// middle ones give way to ⋮ or ⋯. Empty for anything else.
QList<QStringList> formatGrid(const Value &value, const NumberFormat &format = {}, qsizetype limit = 0);
