#pragma once

#include "Value.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

class Environment;

// A node of a parsed expression. Evaluating it reads variables and calls
// functions through the environment and throws CalcError on anything it
// cannot do.
struct Expr
{
    virtual ~Expr() = default;
    virtual Value evaluate(Environment &env) const = 0;

    int position = 0;
};

using ExprPtr = std::shared_ptr<const Expr>;

// A name a statement assigns, `x` in `x = 2`.
struct AssignTarget
{
    QString name;
    int position = 0;
};

// One line of input: an expression, which may assign variables along the
// way, or the definition of a function `f(x, y) = body`.
struct Statement
{
    ExprPtr expr; // the expression, or the definition's body
    QString functionName; // set for a definition
    QStringList parameters;
    QString bodySource; // the definition's body as typed, kept to show and save it
    // `a = b = expr` at the start: a and b, and expr, which `expr` assigns
    // to them when evaluated. The history binds the names to `value`
    // instead, without assigning.
    QList<AssignTarget> targets;
    ExprPtr value;
    // v(2) = 5, A(:, 1) = [1; 2]: the one target with the elements the
    // indexes pick replaced. `value` reads the variable as it is, so the
    // history hands it the value from before.
    bool indexed = false;
    // [V, D] = eig(A): every output of the call, one for each name of
    // `outputNames`, where ~ takes none. `targets` has the others.
    std::function<QList<Value>(Environment &)> outputs;
    QStringList outputNames;
    // for, while, if … end: `outputs` runs it and gives each name it
    // assigns, which the history takes from the entries before it first.
    bool block = false;

    bool isDefinition() const { return !functionName.isEmpty(); }
    bool isMultiple() const { return bool(outputs); }
};

// Tells the parser whether `name(` is a call or a variable times a
// parenthesis (see Environment::callPredicate()). Without one, every
// `name(` is a call.
using FunctionPredicate = std::function<bool(const QString &name)>;

// Throws CalcError where the text makes no sense.
Statement parseStatement(const QString &text, const FunctionPredicate &isFunction = {});
ExprPtr parseExpression(const QString &text, const FunctionPredicate &isFunction = {});
