#pragma once

#include "Value.h"

#include <QList>
#include <QString>

#include <functional>
#include <optional>

class Environment;

// A built-in function: its name and usage for the function list and the
// completer, how many arguments it takes, and the function itself.
struct FunctionInfo
{
    QString name;
    QString usage; // "sin(x)", "min(x, y, ...)"
    QString description;
    QString category;
    int minArgs = 1;
    int maxArgs = 1; // -1: any number
    std::function<Number(const QList<Number> &, const Environment &)> call;
    // For functions of whole vectors, such as cumsum, in place of call.
    std::function<Value(const QList<Value> &, const Environment &)> callValues;
    // integral(f, 0, 1): a function first, by its name or as @(x) x^2,
    // then the other arguments. minArgs and maxArgs count the function.
    std::function<Value(const std::function<Number(Number)> &, const QList<Value> &, const Environment &)>
        callWithFunction;
    // Statistics such as sum and max: a matrix column by column, as
    // MATLAB has them, or along a dimension, sum(A, 2), max(A, [], 2).
    bool alongColumns = false;
    // For [a, b] = f(...): the first `count` outputs, up to maxOutputs.
    int maxOutputs = 1;
    std::function<QList<Value>(const QList<Value> &, int count, const Environment &)> callMultiple;

    // "one argument", "1 or 2 arguments", "at least one argument".
    QString arityDescription() const;
};

const QList<FunctionInfo> &builtinFunctions();

// What a statistic makes of a matrix, column by column, or along the
// dimension given; nothing where its arguments are values to take all
// together, as sum(v) and max(v, 10).
std::optional<Value> reduceAlong(const FunctionInfo &function, const QList<Value> &arguments,
                                 const Environment &env);
const FunctionInfo *findBuiltinFunction(const QString &name);
