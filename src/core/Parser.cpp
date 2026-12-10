#include "Environment.h"
#include "Expression.h"
#include "Functions.h"
#include "Lexer.h"
#include "Linear.h"

#include <algorithm>
#include <cmath>
#include <optional>

using namespace Qt::StringLiterals;

namespace {

// "m/s", or for a plain number that.
QString unitName(const Value &v)
{
    return v.hasUnit() ? v.dimension().text() : u"a plain number"_s;
}

// 3 m + 2 s makes no sense, nor 3 m + 2.
void needSameUnit(const Value &a, const Value &b, int position)
{
    if (a.dimension() != b.dimension())
        throw CalcError{u"The units differ: %1 and %2"_s.arg(unitName(a), unitName(b)), position};
}

Value plain(const Value &v)
{
    return v.hasUnit() ? v.withDimension({}) : v;
}

Value withUnit(const Value &v, const Dimension &dimension)
{
    return dimension.isNone() ? v : v.withDimension(dimension);
}

struct NumberExpr : Expr
{
    Number value;
    Value evaluate(Environment &) const override { return value; }
};

struct VariableExpr : Expr
{
    QString name;
    Value evaluate(Environment &env) const override { return env.variable(name, position); }
};

// integral(f, 0, 1) and integral(@(x) x^2, 0, 1): the function a
// function such as integral takes first, by its name or written there.
struct FunctionArgument
{
    QString name; // a function's name, unless there is a body
    QString parameter;
    ExprPtr body;
    int position = 0;

    std::function<Number(Number)> bind(Environment &env) const
    {
        if (body) {
            return [this, &env](Number x) { return env.evaluateWith(body, parameter, x).number(body->position); };
        }
        if (!env.isFunction(name))
            throw CalcError{u"%1 is not a function"_s.arg(name), position};
        return [this, &env](Number x) { return env.call(name, {Value(x)}, position).number(position); };
    }
};

struct CallExpr : Expr
{
    QString name;
    QList<ExprPtr> arguments;
    std::shared_ptr<const FunctionArgument> function; // first, for integral and the like
    Value evaluate(Environment &env) const override
    {
        if (function) {
            const FunctionInfo *builtin = findBuiltinFunction(name);
            QList<Value> values;
            for (const ExprPtr &argument : arguments)
                values.append(argument->evaluate(env));
            const qsizetype count = values.size() + 1;
            if (count < builtin->minArgs || (builtin->maxArgs >= 0 && count > builtin->maxArgs))
                throw CalcError{u"%1 takes %2"_s.arg(name, builtin->arityDescription()), position};
            try {
                return builtin->callWithFunction(function->bind(env), values, env);
            } catch (CalcError &error) {
                if (error.position < 0)
                    error.position = position;
                throw;
            }
        }
        QList<Value> values;
        values.reserve(arguments.size());
        for (const ExprPtr &argument : arguments)
            values.append(argument->evaluate(env));
        return env.call(name, values, position);
    }
};

struct AssignExpr : Expr
{
    QString name;
    ExprPtr value;
    Value evaluate(Environment &env) const override
    {
        Value result = value->evaluate(env);
        env.assign(name, result, position);
        return result;
    }
};

// [a, b; c, d]: rows apart by semicolons, elements by commas or
// spaces. Arrays among the elements are joined on, side by side in a
// row and one under the other between rows; empty ones drop out.
struct MatrixExpr : Expr
{
    QList<QList<ExprPtr>> rows;
    Value evaluate(Environment &env) const override
    {
        // The elements share a unit, [1 m, 20 cm].
        std::optional<Value> first;
        const Value result = join(env, first);
        return first ? withUnit(result, first->dimension()) : result;
    }

    Value join(Environment &env, std::optional<Value> &first) const
    {
        // Each row's columns, then the rows stacked.
        QList<Value> blocks;
        for (const QList<ExprPtr> &row : rows) {
            QList<Value> parts;
            qsizetype height = -1;
            qsizetype width = 0;
            for (const ExprPtr &element : row) {
                Value value = element->evaluate(env);
                if (value.isEmpty())
                    continue;
                if (first)
                    needSameUnit(*first, value, element->position);
                else
                    first = value;
                value = plain(value);
                if (height >= 0 && value.rows() != height) {
                    throw CalcError{u"Elements of one row need as many rows, not %1 and %2"_s.arg(height).arg(
                                        value.rows()),
                                    element->position};
                }
                height = value.rows();
                width += value.cols();
                parts.append(value);
            }
            if (parts.isEmpty())
                continue;
            if (height * width > MaxVectorSize)
                throw CalcError{u"The array is too large"_s, position};
            QList<Number> elements;
            elements.reserve(height * width);
            for (const Value &part : std::as_const(parts)) {
                for (qsizetype i = 0; i < part.size(); ++i)
                    elements.append(part.at(i));
            }
            blocks.append(Value::matrix(height, width, std::move(elements)));
        }
        if (blocks.isEmpty())
            return Value::matrix(rows.size() == 1 && !rows.first().isEmpty() ? 1 : 0, 0, {});
        const qsizetype width = blocks.first().cols();
        qsizetype height = 0;
        for (const Value &block : std::as_const(blocks)) {
            if (block.cols() != width) {
                throw CalcError{u"Rows need as many columns, not %1 and %2"_s.arg(width).arg(block.cols()),
                                position};
            }
            height += block.rows();
        }
        if (blocks.size() == 1)
            return blocks.first();
        QList<Number> elements;
        elements.reserve(height * width);
        for (qsizetype c = 0; c < width; ++c) {
            for (const Value &block : std::as_const(blocks)) {
                for (qsizetype r = 0; r < block.rows(); ++r)
                    elements.append(block.at(r, c));
            }
        }
        return Value::matrix(height, width, std::move(elements));
    }
};

// v(2), A(1, 2), A(:, 1), v(end), v(v > 0): elements of an array, a
// variable's or a bracket's. On a number, x(2) is what it always was in
// reckon, x times 2.
struct IndexExpr : Expr
{
    QString name; // the variable, unless `target` is given
    ExprPtr target;
    QList<ExprPtr> arguments; // null for a lone :

    Value subject(Environment &env) const { return target ? target->evaluate(env) : env.variable(name, position); }
    // x(2) of a number, multiplication: only one argument, not a :.
    bool canMultiply() const { return !target && arguments.size() == 1 && arguments.first(); }

    Value evaluate(Environment &env) const override
    {
        const Value value = subject(env);
        if (!value.isArray()) {
            if (!canMultiply())
                throw CalcError{u"%1 is a number, which has no elements to pick"_s.arg(name), position};
            const Value factor = arguments.first()->evaluate(env);
            return withUnit(
                elementwise(plain(value), plain(factor), [](Number a, Number b) { return a * b; }, position),
                value.dimension() * factor.dimension());
        }
        return withUnit(pick(env, value), value.dimension());
    }

    Value pick(Environment &env, const Value &value) const
    {
        const QString what = target ? u"The array"_s : name;
        if (arguments.isEmpty() || arguments.size() > 2)
            throw CalcError{u"An array takes one index or two, row and column"_s, position};
        // Each argument with `end` as its last place.
        auto places = [&](int k, qsizetype extent, bool &single, Value *shape) {
            QList<qsizetype> result;
            if (!arguments[k]) {
                for (qsizetype i = 0; i < extent; ++i)
                    result.append(i);
                return result;
            }
            const Value index = env.evaluateWith(arguments[k], u"end"_s, Number(extent));
            single = single && !index.isArray();
            if (shape)
                *shape = index;
            if (index.isLogical()) {
                if (index.size() > extent) {
                    throw CalcError{u"The mask has %1 elements, more than the %2 it picks from"_s.arg(index.size())
                                        .arg(extent),
                                    arguments[k]->position};
                }
                for (qsizetype i = 0; i < index.size(); ++i) {
                    if (index.at(i) != 0)
                        result.append(i);
                }
                return result;
            }
            for (qsizetype i = 0; i < index.size(); ++i) {
                const Number at = index.at(i);
                if (!(at >= 1) || std::floor(at) != at) {
                    throw CalcError{u"An index is a whole number from 1, not %1"_s.arg(at), arguments[k]->position};
                }
                if (at > Number(extent)) {
                    throw CalcError{u"Index %1 is past the end: %2 has %3"_s.arg(at).arg(what).arg(extent),
                                    arguments[k]->position};
                }
                result.append(qsizetype(at) - 1);
            }
            return result;
        };
        bool single = true;
        if (arguments.size() == 1) {
            Value shape;
            const QList<qsizetype> at = places(0, value.size(), single, &shape);
            QList<Number> elements;
            elements.reserve(at.size());
            for (qsizetype i : at)
                elements.append(value.at(i));
            if (single && elements.size() == 1)
                return elements.first();
            // A(:) is a column; a vector keeps its direction, a matrix
            // takes the shape of the index.
            if (!arguments.first() || (!value.isVector() && (shape.isLogical() || !shape.isArray())))
                return Value::column(std::move(elements));
            if (value.isVector())
                return value.rows() == 1 ? Value::vector(std::move(elements)) : Value::column(std::move(elements));
            return Value::matrix(shape.rows(), shape.cols(), std::move(elements));
        }
        const QList<qsizetype> rows = places(0, value.rows(), single, nullptr);
        const QList<qsizetype> cols = places(1, value.cols(), single, nullptr);
        QList<Number> elements;
        elements.reserve(rows.size() * cols.size());
        for (qsizetype c : cols)
            for (qsizetype r : rows)
                elements.append(value.at(r, c));
        if (single && elements.size() == 1)
            return elements.first();
        return Value::matrix(rows.size(), cols.size(), std::move(elements));
    }
};

// 3 ft in cm, 90 km/h -> m/s: the value shown in the unit after in,
// which must be the same kind of quantity.
struct ConvertExpr : Expr
{
    ExprPtr value;
    ExprPtr unit;
    QString text; // the unit as typed
    Value evaluate(Environment &env) const override
    {
        const Value given = value->evaluate(env);
        const Value target = unit->evaluate(env);
        if (target.isArray() || !target.hasUnit() || !(target.at(0) != 0) || !std::isfinite(target.at(0)))
            throw CalcError{u"After in comes a unit: 3 ft in cm"_s, unit->position};
        if (given.dimension() != target.dimension()) {
            throw CalcError{u"%1 cannot be shown in %2: the units differ, %3 and %4"_s.arg(
                                given.hasUnit() ? u"A value in %1"_s.arg(given.unit()) : u"A plain number"_s, text,
                                unitName(given), unitName(target)),
                            unit->position};
        }
        return given.shownIn(text, target.at(0));
    }
};

// v(2) = 5, A(2, :) = [1 2 3], v(end + 1) = 4, A(:, 1) = []: the
// variable with the elements the indexes pick replaced, as MATLAB
// assigns them. Indexes past the end make it larger, with zeros in
// between; an empty value takes elements, or whole rows or columns, out.
// A variable that is not there yet starts empty: w(3) = 1 is [0, 0, 1].
struct IndexAssignExpr : Expr
{
    QString name;
    QList<ExprPtr> arguments; // null for a lone :
    ExprPtr value;

    // The places an index picks, from 0; `needed` grows to cover the
    // largest.
    QList<qsizetype> places(Environment &env, int k, qsizetype extent, qsizetype &needed) const
    {
        QList<qsizetype> result;
        if (!arguments[k]) {
            for (qsizetype i = 0; i < extent; ++i)
                result.append(i);
            needed = std::max(needed, extent);
            return result;
        }
        const Value index = env.evaluateWith(arguments[k], u"end"_s, Number(extent));
        if (index.isLogical()) {
            for (qsizetype i = 0; i < index.size(); ++i) {
                if (index.at(i) != 0)
                    result.append(i);
            }
        } else {
            for (qsizetype i = 0; i < index.size(); ++i) {
                const Number at = index.at(i);
                if (!(at >= 1) || std::floor(at) != at)
                    throw CalcError{u"An index is a whole number from 1, not %1"_s.arg(at), arguments[k]->position};
                if (at > Number(MaxVectorSize))
                    throw CalcError{u"The array would be too large"_s, arguments[k]->position};
                result.append(qsizetype(at) - 1);
            }
        }
        for (qsizetype i : std::as_const(result))
            needed = std::max(needed, i + 1);
        return result;
    }

    Value evaluate(Environment &env) const override
    {
        if (arguments.isEmpty() || arguments.size() > 2)
            throw CalcError{u"An array takes one index or two, row and column"_s, position};
        Value base = Value::matrix(0, 0, {});
        if (env.hasVariable(name) && !Environment::isConstant(name))
            base = env.variable(name, position);
        const Value given = value->evaluate(env);
        // An empty array takes any unit; otherwise they agree.
        if (!base.isEmpty() && !given.isEmpty())
            needSameUnit(base, given, value->position);
        const Dimension dimension = base.isEmpty() ? given.dimension() : base.dimension();
        Value result = assign(env, plain(base), plain(given));
        if (result.isArray() && result.size() == 1)
            result = result.at(0);
        return withUnit(result, dimension);
    }

    Value assign(Environment &env, const Value &base, const Value &given) const
    {
        const qsizetype rows = base.rows();
        const qsizetype cols = base.cols();
        const bool remove = given.isEmpty();
        auto check = [&](qsizetype count) {
            if (!given.isArray() || given.size() == count)
                return;
            throw CalcError{u"%1 elements cannot go into %2 places"_s.arg(given.size()).arg(count), value->position};
        };
        if (arguments.size() == 1) {
            qsizetype needed = 0;
            const QList<qsizetype> at = places(env, 0, base.size(), needed);
            if (remove) {
                QList<bool> gone(base.size(), false);
                for (qsizetype i : at) {
                    if (i >= base.size())
                        throw CalcError{u"Index %1 is past the end: %2 has %3"_s.arg(i + 1).arg(name).arg(base.size()),
                                        position};
                    gone[i] = true;
                }
                QList<Number> kept;
                for (qsizetype i = 0; i < base.size(); ++i) {
                    if (!gone[i])
                        kept.append(base.at(i));
                }
                if (!arguments.first())
                    return Value::matrix(0, 0, {});
                return base.cols() == 1 && base.rows() > 1 ? Value::column(std::move(kept))
                                                           : Value::vector(std::move(kept));
            }
            check(at.size());
            QList<Number> elements = base.elements();
            if (!base.isArray())
                elements = {base.at(0)};
            qsizetype newRows = rows;
            qsizetype newCols = cols;
            if (needed > base.size()) {
                // A vector grows along itself, an empty array into a row.
                if (base.size() == 0 || rows == 1) {
                    newRows = 1;
                    newCols = needed;
                } else if (cols == 1) {
                    newRows = needed;
                } else {
                    throw CalcError{u"%1(%2) is past the end of a %3 matrix: give a row and a column to make it larger"_s
                                        .arg(name)
                                        .arg(needed)
                                        .arg(base.sizeText()),
                                    position};
                }
                elements.resize(needed, 0);
            }
            for (qsizetype k = 0; k < at.size(); ++k)
                elements[at[k]] = given.isArray() ? given.at(k) : given.at(0);
            return Value::matrix(newRows, newCols, std::move(elements));
        }
        qsizetype neededRows = 0;
        qsizetype neededCols = 0;
        const QList<qsizetype> rowPlaces = places(env, 0, rows, neededRows);
        const QList<qsizetype> colPlaces = places(env, 1, cols, neededCols);
        if (remove) {
            // Whole rows or whole columns.
            auto all = [](const QList<qsizetype> &list, qsizetype extent) {
                QList<bool> seen(extent, false);
                for (qsizetype i : list) {
                    if (i < extent)
                        seen[i] = true;
                }
                return std::all_of(seen.cbegin(), seen.cend(), [](bool b) { return b; });
            };
            const bool rowsGo = all(colPlaces, cols);
            const bool colsGo = all(rowPlaces, rows);
            if (!rowsGo && !colsGo)
                throw CalcError{u"Only whole rows or columns can be taken out: A(2, :) = []"_s, position};
            const QList<qsizetype> &list = rowsGo ? rowPlaces : colPlaces;
            const qsizetype extent = rowsGo ? rows : cols;
            QList<bool> gone(extent, false);
            for (qsizetype i : list) {
                if (i >= extent)
                    throw CalcError{u"Index %1 is past the end: %2 has %3"_s.arg(i + 1).arg(name).arg(extent), position};
                gone[i] = true;
            }
            QList<Number> kept;
            qsizetype keptRows = 0;
            qsizetype keptCols = 0;
            for (qsizetype c = 0; c < cols; ++c) {
                if (!rowsGo && gone[c])
                    continue;
                ++keptCols;
                keptRows = 0;
                for (qsizetype r = 0; r < rows; ++r) {
                    if (rowsGo && gone[r])
                        continue;
                    ++keptRows;
                    kept.append(base.at(r, c));
                }
            }
            if (rowsGo)
                keptRows = rows - std::count(gone.cbegin(), gone.cend(), true);
            return Value::matrix(keptRows, keptCols, std::move(kept));
        }
        check(rowPlaces.size() * colPlaces.size());
        const qsizetype newRows = std::max(rows, neededRows);
        const qsizetype newCols = std::max(cols, neededCols);
        if (newRows * newCols > MaxVectorSize)
            throw CalcError{u"The array would be too large"_s, position};
        QList<Number> elements(newRows * newCols, 0);
        for (qsizetype c = 0; c < cols; ++c)
            for (qsizetype r = 0; r < rows; ++r)
                elements[c * newRows + r] = base.at(r, c);
        qsizetype k = 0;
        for (qsizetype c : colPlaces) {
            for (qsizetype r : rowPlaces) {
                elements[c * newRows + r] = given.isArray() ? given.at(k) : given.at(0);
                ++k;
            }
        }
        return Value::matrix(newRows, newCols, std::move(elements));
    }
};

// [V, D] = eig(A): the outputs of one call.
struct OutputsExpr : Expr
{
    std::shared_ptr<const CallExpr> call;
    int count = 1;
    QList<Value> all(Environment &env) const
    {
        QList<Value> values;
        for (const ExprPtr &argument : call->arguments)
            values.append(argument->evaluate(env));
        return env.callMultiple(call->name, values, count, call->position);
    }
    Value evaluate(Environment &env) const override { return all(env).first(); }
};

struct MultiAssignExpr : Expr
{
    std::shared_ptr<const OutputsExpr> outputs;
    QStringList names;
    Value evaluate(Environment &env) const override
    {
        const QList<Value> values = outputs->all(env);
        for (qsizetype i = 0; i < names.size(); ++i) {
            if (names[i] != u"~"_s)
                env.assign(names[i], values[i], position);
        }
        return values.first();
    }
};

// x(3)^2 and x(3)! mean x·3² and x·3! when x is a number, as they did
// before arrays could be indexed; with an array they apply to x(3).
struct IndexOrProductExpr : Expr
{
    std::shared_ptr<const IndexExpr> index;
    ExprPtr indexed; // what applies to x(3)
    ExprPtr product; // what multiplies x
    Value evaluate(Environment &env) const override
    {
        const Value subject = index->subject(env);
        if (subject.isArray())
            return indexed->evaluate(env);
        const Value factor = product->evaluate(env);
        return withUnit(elementwise(plain(subject), plain(factor), [](Number a, Number b) { return a * b; }, position),
                        subject.dimension() * factor.dimension());
    }
};

// from:to and from:step:to, MATLAB's colon: from, from + step and so on
// as far as to, which a step that does not fit leaves out.
struct RangeExpr : Expr
{
    ExprPtr from;
    ExprPtr step; // null for 1
    ExprPtr to;
    Value evaluate(Environment &env) const override
    {
        const Value start = from->evaluate(env);
        const Value end = to->evaluate(env);
        needSameUnit(start, end, to->position);
        Value stride = 1;
        if (step) {
            stride = step->evaluate(env);
            needSameUnit(start, stride, step->position);
        } else if (start.hasUnit()) {
            throw CalcError{u"A range of %1 needs a step in %1: 0 m:0.5 m:2 m"_s.arg(unitName(start)), position};
        }
        return withUnit(numbers(start.number(from->position), stride.number(position), end.number(to->position)),
                        start.dimension());
    }

    Value numbers(Number first, Number by, Number last) const
    {
        if (!std::isfinite(first) || !std::isfinite(by) || !std::isfinite(last))
            throw CalcError{u"A range needs finite numbers"_s, position};
        if (by == 0 || (by > 0 && first > last) || (by < 0 && first < last))
            return Value::vector({});
        // Rounding must not lose the last element of 0:0.1:1.
        const Number steps = std::floor((last - first) / by + 1e-10);
        if (steps + 1 > Number(MaxVectorSize))
            throw CalcError{u"The range has more than %1 elements"_s.arg(MaxVectorSize), position};
        QList<Number> result;
        result.reserve(qsizetype(steps) + 1);
        for (qsizetype k = 0; k <= qsizetype(steps); ++k)
            result.append(first + Number(k) * by);
        if (std::fabs(result.last() - last) < std::fabs(by) * 1e-10)
            result.last() = last;
        return Value::vector(std::move(result));
    }
};

enum class UnaryOp { Negate, Plus, BitNot, Factorial, Transpose };

struct UnaryExpr : Expr
{
    UnaryOp op;
    ExprPtr operand;
    Value evaluate(Environment &env) const override
    {
        const Value given = operand->evaluate(env);
        if (given.hasUnit()) {
            if (op == UnaryOp::Factorial || op == UnaryOp::BitNot)
                throw CalcError{u"%1 needs a plain number, not %2"_s.arg(op == UnaryOp::Factorial ? u"!"_s : u"not"_s,
                                                                            unitName(given)),
                                position};
            return withUnit(compute(plain(given)), given.dimension());
        }
        return compute(given);
    }

    Value compute(const Value &value) const
    {
        if (op == UnaryOp::Transpose)
            return Linear::transpose(value);
        // not of a mask flips it.
        if (op == UnaryOp::BitNot && value.isLogical())
            return elementwise(value, [](Number x) { return x != 0 ? 0.0 : 1.0; }).logical();
        const bool strict = !value.isArray();
        return elementwise(value, [this, strict](Number x) -> Number {
            switch (op) {
            case UnaryOp::Negate:
                return -x;
            case UnaryOp::Plus:
                return x;
            case UnaryOp::BitNot:
                return Number(~Environment::toInteger(x, position));
            case UnaryOp::Transpose:
                return x;
            case UnaryOp::Factorial:
                if (x < 0 && std::floor(x) == x) {
                    if (strict)
                        throw CalcError{u"Factorial of a negative integer"_s, position};
                    return std::nan("");
                }
                return std::tgamma(x + 1);
            }
            return x;
        });
    }
};

enum class BinaryOp {
    Add, Subtract, Multiply, Divide, LeftDivide, Power, Modulo, IntDivide,
    And, Or, Xor, ShiftLeft, ShiftRight,
    Equal, NotEqual, Less, Greater, LessEqual, GreaterEqual,
};

struct BinaryExpr : Expr
{
    BinaryOp op;
    // .*, ./ and .^, which take two vectors where * / ^ do not.
    bool elementWise = false;
    ExprPtr left;
    ExprPtr right;

    Value evaluate(Environment &env) const override
    {
        const Value a = left->evaluate(env);
        const Value b = right->evaluate(env);
        if (!a.hasUnit() && !b.hasUnit())
            return compute(a, b);
        return withUnit(compute(plain(a), plain(b)), dimensionOf(a, b));
    }

    // What the units of a and b make: m times m is m², m plus m is m, and
    // m plus s is an error.
    Dimension dimensionOf(const Value &a, const Value &b) const
    {
        switch (op) {
        case BinaryOp::Add:
        case BinaryOp::Subtract:
        case BinaryOp::Modulo:
            needSameUnit(a, b, position);
            return a.dimension();
        case BinaryOp::Equal:
        case BinaryOp::NotEqual:
        case BinaryOp::Less:
        case BinaryOp::Greater:
        case BinaryOp::LessEqual:
        case BinaryOp::GreaterEqual:
            needSameUnit(a, b, position);
            return {};
        case BinaryOp::Multiply:
            return a.dimension() * b.dimension();
        case BinaryOp::Divide:
        case BinaryOp::IntDivide:
            return a.dimension() / b.dimension();
        case BinaryOp::LeftDivide:
            return b.dimension() / a.dimension();
        case BinaryOp::Power: {
            if (b.hasUnit())
                throw CalcError{u"An exponent is a plain number, not %1"_s.arg(unitName(b)), position};
            if (b.isArray())
                throw CalcError{u"%1 to the powers of an array has no one unit"_s.arg(unitName(a)), position};
            const std::optional<Dimension> d = a.dimension().power(b.at(0));
            if (!d)
                throw CalcError{u"%1 to the power %2 has no unit"_s.arg(unitName(a)).arg(b.at(0)), position};
            return *d;
        }
        default:
            throw CalcError{u"Bitwise operations need plain numbers, not %1"_s.arg(unitName(a.hasUnit() ? a : b)),
                            position};
        }
    }

    Value compute(const Value &a, const Value &b) const
    {
        // MATLAB's matrix algebra: * \ / ^ of arrays, which .* ./ .^ do
        // element by element.
        if (!elementWise && (a.isArray() || b.isArray())) {
            if (op == BinaryOp::Multiply && a.isArray() && b.isArray())
                return Linear::multiply(a, b, position);
            if (op == BinaryOp::LeftDivide && a.isArray())
                return Linear::solve(a, b, position);
            if (op == BinaryOp::Divide && a.isArray() && b.isArray()) {
                if (!b.isSquare()) {
                    throw CalcError{a.isVector() && b.isVector() ? u"Use ./ to divide vectors element by element"_s
                                                                 : u"Use ./ to divide element by element"_s,
                                    position};
                }
                return Linear::divideRight(a, b, position);
            }
            if (op == BinaryOp::Power) {
                if (a.isArray() && b.isArray()) {
                    throw CalcError{a.isVector() && b.isVector() ? u"Use .^ to raise vectors element by element"_s
                                                                 : u"Use .^ to raise element by element"_s,
                                    position};
                }
                // A square matrix to a power; a vector, which has none,
                // element by element.
                if (a.isSquare() && !b.isArray())
                    return Linear::power(a, b.at(0), position);
            }
        }
        const bool logical = a.isLogical() || b.isLogical();
        if (logical && (op == BinaryOp::And || op == BinaryOp::Or || op == BinaryOp::Xor)) {
            return elementwise(a, b, [this](Number x, Number y) -> Number {
                       const bool p = x != 0;
                       const bool q = y != 0;
                       return op == BinaryOp::And ? p && q : op == BinaryOp::Or ? p || q : p != q;
                   }, position).logical();
        }
        // A number divided by zero is an error; in a vector it is what
        // IEEE says, Inf or NaN, so 1 ./ x plots where it can.
        const bool strict = !a.isArray() && !b.isArray();
        const Value result =
            elementwise(a, b, [this, strict](Number x, Number y) { return apply(x, y, strict); }, position);
        // Comparisons make masks, which pick elements: v(v > 0).
        return op >= BinaryOp::Equal ? result.logical() : result;
    }

    Number apply(Number a, Number b, bool strict) const
    {
        switch (op) {
        case BinaryOp::Add:
            return a + b;
        case BinaryOp::Subtract:
            return a - b;
        case BinaryOp::Multiply:
            return a * b;
        case BinaryOp::Divide:
            if (b == 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return a / b;
        case BinaryOp::LeftDivide:
            if (a == 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return b / a;
        case BinaryOp::Power:
            if (a == 0 && b < 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return std::pow(a, b);
        case BinaryOp::Modulo:
            if (b == 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return std::fmod(a, b);
        case BinaryOp::IntDivide:
            if (b == 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return std::trunc(a / b);
        case BinaryOp::And:
            return Number(Environment::toInteger(a, position) & Environment::toInteger(b, position));
        case BinaryOp::Or:
            return Number(Environment::toInteger(a, position) | Environment::toInteger(b, position));
        case BinaryOp::Xor:
            return Number(Environment::toInteger(a, position) ^ Environment::toInteger(b, position));
        case BinaryOp::ShiftLeft: {
            const qint64 n = Environment::toInteger(b, position);
            if (n < 0 || n > 62)
                throw CalcError{u"Shift count out of range"_s, position};
            return Number(Environment::toInteger(a, position) << n);
        }
        case BinaryOp::ShiftRight: {
            const qint64 n = Environment::toInteger(b, position);
            if (n < 0 || n > 62)
                throw CalcError{u"Shift count out of range"_s, position};
            return Number(Environment::toInteger(a, position) >> n);
        }
        case BinaryOp::Equal:
            return a == b ? 1 : 0;
        case BinaryOp::NotEqual:
            return a != b ? 1 : 0;
        case BinaryOp::Less:
            return a < b ? 1 : 0;
        case BinaryOp::Greater:
            return a > b ? 1 : 0;
        case BinaryOp::LessEqual:
            return a <= b ? 1 : 0;
        case BinaryOp::GreaterEqual:
            return a >= b ? 1 : 0;
        }
        return 0;
    }
};

// Recursive descent over the tokens, lowest precedence first:
// assignment, or, xor, and, equality, comparison, ranges a:b and
// a:step:b, shifts, + -, * / \ .* ./ mod div and implicit
// multiplication, unary - + ~ not, ^ and .^ (right-associative, binding
// tighter than unary minus on its left but allowing one on its right),
// then postfix ! and ' (transpose), indexing, and the primaries, arrays
// in brackets among them.
//
// In brackets, as in MATLAB, a space separates elements where it could:
// [1 2], [a b] and [1 -2] have two elements, [1 - 2] and [2a] one.
// Semicolons start a new row: [1 2; 3 4].
class Parser
{
public:
    Parser(const QString &text, const FunctionPredicate &isFunction)
        : m_text(text), m_tokens(tokenize(text)), m_isFunction(isFunction)
    {
    }

    Statement statement()
    {
        Statement result;
        if (looksLikeOutputs()) {
            // [a, ~, c] = f(x)
            take(); // [
            while (peek().type != Token::RightBracket) {
                if (peek().type == Token::Comma) {
                    take();
                    continue;
                }
                const Token &target = take();
                if (target.type == Token::Identifier) {
                    if (result.outputNames.contains(target.text))
                        throw CalcError{u"%1 is given twice"_s.arg(target.text), target.position};
                    result.targets.append({target.text, target.position});
                }
                result.outputNames.append(target.type == Token::Identifier ? target.text : u"~"_s);
            }
            take(); // ]
            take(); // =
            const ExprPtr value = expression();
            auto call = std::dynamic_pointer_cast<const CallExpr>(value);
            if (!call)
                throw CalcError{u"Only a function gives several values: [V, D] = eig(A)"_s, value->position};
            auto outputs = std::make_shared<OutputsExpr>();
            outputs->position = call->position;
            outputs->call = call;
            outputs->count = int(result.outputNames.size());
            result.value = outputs;
            result.outputs = [outputs](Environment &env) { return outputs->all(env); };
            auto assign = std::make_shared<MultiAssignExpr>();
            assign->position = result.targets.isEmpty() ? 0 : result.targets.first().position;
            assign->outputs = outputs;
            assign->names = result.outputNames;
            result.expr = assign;
        } else if (looksLikeIndexAssignment()
                   && !(looksLikeDefinition() && (!m_isFunction || m_isFunction(peek().text)))) {
            // v(2) = 5
            if (isResultName(peek().text))
                throw CalcError{u"%1 cannot be assigned"_s.arg(peek().text), peek().position};
            auto node = std::make_shared<IndexAssignExpr>();
            node->position = peek().position;
            node->name = take().text;
            auto picked = std::make_shared<IndexExpr>();
            index(picked);
            node->arguments = picked->arguments;
            expect(Token::Assign, u"="_s);
            node->value = expression();
            result.targets.append({node->name, node->position});
            result.indexed = true;
            result.value = node;
            auto assign = std::make_shared<AssignExpr>();
            assign->position = node->position;
            assign->name = node->name;
            assign->value = node;
            result.expr = assign;
        } else if (looksLikeDefinition()) {
            if (isResultName(peek().text))
                throw CalcError{u"%1 cannot be defined"_s.arg(peek().text), peek().position};
            result.functionName = take().text;
            take(); // (
            while (true) {
                const Token &parameter = take();
                if (parameter.type != Token::Identifier)
                    throw CalcError{u"Parameter name expected"_s, parameter.position};
                if (isResultName(parameter.text))
                    throw CalcError{u"%1 cannot be a parameter"_s.arg(parameter.text), parameter.position};
                if (result.parameters.contains(parameter.text))
                    throw CalcError{u"Parameter %1 given twice"_s.arg(parameter.text), parameter.position};
                result.parameters.append(parameter.text);
                if (peek().type == Token::Comma) {
                    take();
                    continue;
                }
                break;
            }
            expect(Token::RightParen, u")"_s);
            expect(Token::Assign, u"="_s);
            const int bodyStart = peek().position;
            result.expr = expression();
            result.bodySource = m_text.mid(bodyStart).trimmed();
        } else {
            while (peek().type == Token::Identifier && peek(1).type == Token::Assign) {
                result.targets.append({peek().text, peek().position});
                take();
                take();
            }
            result.value = expression();
            // The assignments the targets stand for, innermost first.
            result.expr = result.value;
            for (auto target = result.targets.crbegin(); target != result.targets.crend(); ++target) {
                auto node = std::make_shared<AssignExpr>();
                node->position = target->position;
                node->name = target->name;
                node->value = result.expr;
                result.expr = node;
            }
        }
        if (peek().type != Token::End)
            throw CalcError{u"Unexpected %1"_s.arg(describe(peek())), peek().position};
        return result;
    }

    ExprPtr expressionOnly()
    {
        ExprPtr result = expression();
        if (peek().type != Token::End)
            throw CalcError{u"Unexpected %1"_s.arg(describe(peek())), peek().position};
        return result;
    }

private:
    const Token &peek(int ahead = 0) const
    {
        return m_tokens[qMin(m_index + ahead, m_tokens.size() - 1)];
    }
    const Token &take() { return m_tokens[qMin(m_index++, m_tokens.size() - 1)]; }

    void expect(Token::Type type, const QString &what)
    {
        if (peek().type != type)
            throw CalcError{u"Expected %1"_s.arg(what), peek().position};
        take();
    }

    static QString describe(const Token &token)
    {
        if (token.type == Token::End)
            return u"end of expression"_s;
        return u"'%1'"_s.arg(token.text);
    }

    bool isOperator(const QString &text) const
    {
        return peek().type == Token::Operator && peek().text == text;
    }

    // [a, b] = or [a ~ c] =
    bool looksLikeOutputs() const
    {
        if (peek().type != Token::LeftBracket)
            return false;
        int i = 1;
        int count = 0;
        while (true) {
            const Token &token = peek(i);
            if (token.type == Token::Identifier || (token.type == Token::Operator && token.text == u"~"_s)) {
                ++count;
                ++i;
                if (peek(i).type == Token::Comma)
                    ++i;
                continue;
            }
            break;
        }
        return count > 0 && peek(i).type == Token::RightBracket && peek(i + 1).type == Token::Assign;
    }

    // name ( ... ) =
    bool looksLikeIndexAssignment() const
    {
        if (peek().type != Token::Identifier || peek(1).type != Token::LeftParen)
            return false;
        int depth = 0;
        for (int i = 1;; ++i) {
            const Token::Type type = peek(i).type;
            if (type == Token::End)
                return false;
            if (type == Token::LeftParen || type == Token::LeftBracket)
                ++depth;
            else if (type == Token::RightParen || type == Token::RightBracket)
                --depth;
            if (depth == 0)
                return peek(i + 1).type == Token::Assign;
        }
    }

    // name ( name, name ) =
    bool looksLikeDefinition() const
    {
        if (peek().type != Token::Identifier || peek(1).type != Token::LeftParen)
            return false;
        int i = 2;
        while (true) {
            if (peek(i).type != Token::Identifier)
                return false;
            ++i;
            if (peek(i).type == Token::Comma) {
                ++i;
                continue;
            }
            break;
        }
        return peek(i).type == Token::RightParen && peek(i + 1).type == Token::Assign;
    }

    ExprPtr expression() { return assignment(); }

    ExprPtr assignment()
    {
        if (peek().type == Token::Identifier && peek(1).type == Token::Assign) {
            auto node = std::make_shared<AssignExpr>();
            node->position = peek().position;
            node->name = take().text;
            take();
            node->value = assignment();
            return node;
        }
        return conversion();
    }

    // 3 ft in m, 3 ft -> m: the lowest after assignment.
    ExprPtr conversion()
    {
        ExprPtr value = orExpr();
        if (!isOperator(u"in"_s) && !isOperator(u"->"_s))
            return value;
        auto node = std::make_shared<ConvertExpr>();
        node->position = take().position;
        node->value = value;
        const int start = peek().position;
        node->unit = orExpr();
        node->text = m_text.mid(start, peek().position - start).trimmed();
        return node;
    }

    template <typename Next>
    ExprPtr binaryChain(Next next, std::initializer_list<std::pair<const char *, BinaryOp>> ops)
    {
        ExprPtr left = (this->*next)();
        while (true) {
            bool matched = false;
            for (const auto &[text, op] : ops) {
                if (isOperator(QLatin1StringView(text))) {
                    auto node = std::make_shared<BinaryExpr>();
                    node->position = take().position;
                    node->op = op;
                    node->left = left;
                    node->right = (this->*next)();
                    left = node;
                    matched = true;
                    break;
                }
            }
            if (!matched)
                return left;
        }
    }

    ExprPtr orExpr() { return binaryChain(&Parser::xorExpr, {{"or", BinaryOp::Or}, {"|", BinaryOp::Or}}); }
    ExprPtr xorExpr() { return binaryChain(&Parser::andExpr, {{"xor", BinaryOp::Xor}}); }
    ExprPtr andExpr() { return binaryChain(&Parser::equality, {{"and", BinaryOp::And}, {"&", BinaryOp::And}}); }
    ExprPtr equality()
    {
        return binaryChain(&Parser::comparison, {{"==", BinaryOp::Equal}, {"!=", BinaryOp::NotEqual}});
    }
    ExprPtr comparison()
    {
        return binaryChain(&Parser::range, {{"<=", BinaryOp::LessEqual}, {">=", BinaryOp::GreaterEqual},
                                            {"<", BinaryOp::Less}, {">", BinaryOp::Greater}});
    }
    ExprPtr shift()
    {
        return binaryChain(&Parser::additive, {{"<<", BinaryOp::ShiftLeft}, {"shl", BinaryOp::ShiftLeft},
                                               {">>", BinaryOp::ShiftRight}, {"shr", BinaryOp::ShiftRight}});
    }
    ExprPtr range()
    {
        ExprPtr from = shift();
        if (peek().type != Token::Colon)
            return from;
        auto node = std::make_shared<RangeExpr>();
        node->position = take().position;
        node->from = from;
        node->to = shift();
        if (peek().type == Token::Colon) {
            take();
            node->step = node->to;
            node->to = shift();
        }
        return node;
    }

    ExprPtr additive()
    {
        ExprPtr left = multiplicative();
        while (isOperator(u"+"_s) || isOperator(u"-"_s)) {
            // [1 -2]: a sign that starts the next element.
            if (inRow() && spaceBefore() && !spaceAfter())
                return left;
            auto node = std::make_shared<BinaryExpr>();
            node->op = peek().text == u"+"_s ? BinaryOp::Add : BinaryOp::Subtract;
            node->position = take().position;
            node->left = left;
            node->right = multiplicative();
            left = node;
        }
        return left;
    }

    ExprPtr multiplicative()
    {
        ExprPtr left = unary();
        while (true) {
            BinaryOp op;
            const bool elementWise = isOperator(u".*"_s) || isOperator(u"./"_s);
            if (isOperator(u"*"_s) || isOperator(u".*"_s))
                op = BinaryOp::Multiply;
            else if (isOperator(u"/"_s) || isOperator(u"./"_s))
                op = BinaryOp::Divide;
            else if (isOperator(u"\\"_s))
                op = BinaryOp::LeftDivide;
            else if (isOperator(u"%"_s) || isOperator(u"mod"_s))
                op = BinaryOp::Modulo;
            else if (isOperator(u"div"_s))
                op = BinaryOp::IntDivide;
            else if (peek().type == Token::Identifier || peek().type == Token::LeftParen
                     || peek().type == Token::LeftBracket) {
                // [a b]: the next element; but [1 m, 20 cm] has two.
                if (inRow() && spaceBefore() && !unitAfterNumber())
                    return left;
                // 2x, 2(3), (1)(2), 2[1 2]: multiplication without a sign.
                auto node = std::make_shared<BinaryExpr>();
                node->position = peek().position;
                node->op = BinaryOp::Multiply;
                node->left = left;
                node->right = unary();
                left = node;
                continue;
            } else {
                return left;
            }
            auto node = std::make_shared<BinaryExpr>();
            node->position = take().position;
            node->op = op;
            node->elementWise = elementWise;
            node->left = left;
            node->right = unary();
            left = node;
        }
    }

    ExprPtr unary()
    {
        UnaryOp op;
        if (isOperator(u"-"_s))
            op = UnaryOp::Negate;
        else if (isOperator(u"+"_s))
            op = UnaryOp::Plus;
        else if (isOperator(u"~"_s) || isOperator(u"not"_s))
            op = UnaryOp::BitNot;
        else
            return power();
        auto node = std::make_shared<UnaryExpr>();
        node->position = take().position;
        node->op = op;
        node->operand = unary();
        return node;
    }

    ExprPtr power()
    {
        ExprPtr base = postfix();
        if (!isOperator(u"^"_s) && !isOperator(u".^"_s))
            return base;
        auto node = std::make_shared<BinaryExpr>();
        node->elementWise = isOperator(u".^"_s);
        node->position = take().position;
        node->op = BinaryOp::Power;
        node->left = base;
        node->right = unary();
        if (const auto index = ambiguous(base)) {
            // x(3)^2 of a number: x·3².
            auto product = std::make_shared<BinaryExpr>(*node);
            product->left = index->arguments.first();
            return choice(index, node, product);
        }
        return node;
    }

    ExprPtr postfix()
    {
        ExprPtr operand = primary();
        while (isOperator(u"!"_s) || isOperator(u"'"_s) || isOperator(u".'"_s)) {
            auto node = std::make_shared<UnaryExpr>();
            node->op = isOperator(u"!"_s) ? UnaryOp::Factorial : UnaryOp::Transpose;
            node->position = take().position;
            node->operand = operand;
            if (const auto index = ambiguous(operand)) {
                // x(3)! of a number: x·3!.
                auto product = std::make_shared<UnaryExpr>(*node);
                product->operand = index->arguments.first();
                operand = choice(index, node, product);
                continue;
            }
            operand = node;
        }
        return operand;
    }

    // x(3) that may yet turn out to be x times 3.
    static std::shared_ptr<const IndexExpr> ambiguous(const ExprPtr &expr)
    {
        auto index = std::dynamic_pointer_cast<const IndexExpr>(expr);
        return index && index->canMultiply() ? index : nullptr;
    }

    static ExprPtr choice(const std::shared_ptr<const IndexExpr> &index, ExprPtr indexed, ExprPtr product)
    {
        auto node = std::make_shared<IndexOrProductExpr>();
        node->position = index->position;
        node->index = index;
        node->indexed = std::move(indexed);
        node->product = std::move(product);
        return node;
    }

    // f, @f or @(x) x^2: what integral and the like take first.
    std::shared_ptr<const FunctionArgument> functionArgument(const QString &callee)
    {
        auto argument = std::make_shared<FunctionArgument>();
        argument->position = peek().position;
        const bool handle = isOperator(u"@"_s);
        if (handle && peek(1).type == Token::LeftParen) {
            take(); // @
            take(); // (
            if (peek().type != Token::Identifier || peek(1).type != Token::RightParen)
                throw CalcError{u"%1 needs a function of one variable: @(x) …"_s.arg(callee), peek().position};
            argument->parameter = take().text;
            take(); // )
            argument->body = expression();
            return argument;
        }
        if (handle)
            take();
        if (peek().type == Token::Identifier && (peek(1).type == Token::Comma || peek(1).type == Token::RightParen)) {
            argument->name = take().text;
            return argument;
        }
        throw CalcError{u"%1 needs a function first: %1(f, …) or %1(@(x) x^2, …)"_s.arg(callee), peek().position};
    }

    // ( index, index ) after a name or a bracket, a lone : for all.
    ExprPtr index(std::shared_ptr<IndexExpr> node)
    {
        take(); // (
        m_rows.append(false);
        while (true) {
            if (peek().type == Token::Colon && (peek(1).type == Token::Comma || peek(1).type == Token::RightParen)) {
                take();
                node->arguments.append(nullptr);
            } else {
                node->arguments.append(expression());
            }
            if (peek().type != Token::Comma)
                break;
            take();
        }
        expect(Token::RightParen, u")"_s);
        m_rows.removeLast();
        return node;
    }

    ExprPtr primary()
    {
        const Token &token = peek();
        switch (token.type) {
        case Token::Number: {
            auto node = std::make_shared<NumberExpr>();
            node->position = token.position;
            node->value = take().value;
            return node;
        }
        case Token::Identifier: {
            take();
            const bool call = peek().type == Token::LeftParen && (!m_isFunction || m_isFunction(token.text));
            if (!call && peek().type == Token::LeftParen && !spaceBefore()) {
                auto node = std::make_shared<IndexExpr>();
                node->position = token.position;
                node->name = token.text;
                return index(node);
            }
            if (!call) {
                auto node = std::make_shared<VariableExpr>();
                node->position = token.position;
                node->name = token.text;
                return node;
            }
            auto node = std::make_shared<CallExpr>();
            node->position = token.position;
            node->name = token.text;
            take(); // (
            m_rows.append(false);
            const FunctionInfo *builtin = findBuiltinFunction(token.text);
            if (builtin && builtin->callWithFunction && (!m_isFunction || m_isFunction(token.text))) {
                node->function = functionArgument(token.text);
                if (peek().type == Token::Comma)
                    take();
            }
            if (peek().type != Token::RightParen) {
                while (true) {
                    node->arguments.append(expression());
                    if (peek().type == Token::Comma) {
                        take();
                        continue;
                    }
                    break;
                }
            }
            expect(Token::RightParen, u")"_s);
            m_rows.removeLast();
            return node;
        }
        case Token::LeftParen: {
            take();
            m_rows.append(false);
            ExprPtr inner = expression();
            expect(Token::RightParen, u")"_s);
            m_rows.removeLast();
            return inner;
        }
        case Token::LeftBracket: {
            ExprPtr array = matrix();
            if (peek().type == Token::LeftParen && !spaceBefore()) {
                // [10 20 30](2): a bracket indexed, as a variable is.
                auto node = std::make_shared<IndexExpr>();
                node->position = array->position;
                node->target = array;
                return index(node);
            }
            return array;
        }
        case Token::Operator:
            if (token.text == u"@"_s)
                throw CalcError{u"@(x) … is only for what takes a function, such as integral"_s, token.position};
            throw CalcError{u"Unexpected %1"_s.arg(describe(token)), token.position};
        case Token::End:
            throw CalcError{u"Expression is incomplete"_s, token.position};
        default:
            throw CalcError{u"Unexpected %1"_s.arg(describe(token)), token.position};
        }
    }

    // [1, 2 3; 4 5 6]: elements after commas or spaces, rows after
    // semicolons.
    ExprPtr matrix()
    {
        auto node = std::make_shared<MatrixExpr>();
        node->position = take().position;
        m_rows.append(true);
        node->rows.append(QList<ExprPtr>());
        while (peek().type != Token::RightBracket) {
            if (peek().type == Token::Semicolon) {
                take();
                node->rows.append(QList<ExprPtr>());
                continue;
            }
            node->rows.last().append(expression());
            if (peek().type == Token::Comma) {
                take();
                if (peek().type == Token::RightBracket || peek().type == Token::Semicolon)
                    throw CalcError{u"Element expected"_s, peek().position};
            } else if (peek().type != Token::RightBracket && peek().type != Token::Semicolon && !spaceBefore()) {
                if (peek().type == Token::End)
                    throw CalcError{u"Expected ]"_s, peek().position};
                throw CalcError{u"Unexpected %1"_s.arg(describe(peek())), peek().position};
            }
        }
        take();
        m_rows.removeLast();
        return node;
    }

    // 20 cm: a number, then the name of a unit that no variable hides.
    bool unitAfterNumber() const
    {
        return m_index > 0 && m_tokens[m_index - 1].type == Token::Number && peek().type == Token::Identifier
            && peek(1).type != Token::LeftParen && findUnit(peek().text)
            && (!m_isFunction || m_isFunction(peek().text));
    }

    // Directly inside brackets, where spaces separate elements.
    bool inRow() const { return !m_rows.isEmpty() && m_rows.last(); }
    bool spaceBefore() const
    {
        if (m_index == 0 || m_index >= m_tokens.size())
            return false;
        const Token &previous = m_tokens[m_index - 1];
        return peek().position > previous.position + previous.length;
    }
    bool spaceAfter() const { return peek(1).position > peek().position + peek().length; }

    QString m_text;
    QList<Token> m_tokens;
    FunctionPredicate m_isFunction;
    int m_index = 0;
    // For each bracket or parenthesis open: true for a bracket.
    QList<bool> m_rows;
};

} // namespace

Statement parseStatement(const QString &text, const FunctionPredicate &isFunction)
{
    return Parser(text, isFunction).statement();
}

ExprPtr parseExpression(const QString &text, const FunctionPredicate &isFunction)
{
    return Parser(text, isFunction).expressionOnly();
}
