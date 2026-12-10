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

// What `if` and `while` take as true: numbers, none of them zero, or
// text that is not empty.
bool isTrue(const Value &value, int position)
{
    if (value.isText())
        return !value.text().isEmpty();
    if (!value.isNumeric())
        throw CalcError{u"A condition is a number, not %1"_s.arg(value.kindName()), position};
    if (value.isEmpty())
        return false;
    for (qsizetype i = 0; i < value.size(); ++i) {
        if (value.at(i) == 0 || num::isnan(value.at(i)))
            return false;
    }
    return true;
}

// A number or text as it goes into text: ["x = " 2] is "x = 2".
QString textOf(const Value &value, int position)
{
    if (value.isText())
        return value.text();
    if (value.isDate())
        return dateText(value.seconds());
    if (value.isNumeric() && !value.isArray()) {
        const QString number = num::shortText(value.scaled().at(0));
        return value.hasUnit() ? number + u' ' + value.unit() : number;
    }
    throw CalcError{u"%1 does not go into text"_s.arg(value.kindName().replace(0, 1, value.kindName().at(0).toUpper())),
                    position};
}

Dimension timeDimension()
{
    Dimension time;
    time.exponents[2] = 1;
    return time;
}

struct TextExpr : Expr
{
    QString text;
    Value evaluate(Environment &) const override { return Value::text(text); }
};

// {1, "a"; [1 2], {}}: values of any kind, in rows as a matrix has them.
struct CellExpr : Expr
{
    QList<QList<ExprPtr>> rows;
    Value evaluate(Environment &env) const override
    {
        QList<QList<Value>> values;
        for (const QList<ExprPtr> &row : rows) {
            if (row.isEmpty())
                continue;
            QList<Value> items;
            for (const ExprPtr &element : row)
                items.append(element->evaluate(env));
            if (!values.isEmpty() && items.size() != values.first().size())
                throw CalcError{u"Rows need as many places, not %1 and %2"_s.arg(values.first().size()).arg(items.size()),
                                position};
            values.append(items);
        }
        const qsizetype height = values.size();
        const qsizetype width = values.isEmpty() ? 0 : values.first().size();
        QList<Value> items;
        for (qsizetype c = 0; c < width; ++c)
            for (qsizetype r = 0; r < height; ++r)
                items.append(values[r][c]);
        return Value::cell(items, height, width);
    }
};

// k = 1 in a block: into the block's frame, not the history's variables.
struct LocalAssignExpr : Expr
{
    QString name;
    ExprPtr value;
    Value evaluate(Environment &env) const override
    {
        const Value result = value->evaluate(env);
        env.setLocal(name, result);
        return result;
    }
};

// break and continue, caught by the loop around them.
struct BlockSignal
{
    bool isBreak = true;
    int position = 0;
};

struct SignalExpr : Expr
{
    bool isBreak = true;
    Value evaluate(Environment &) const override { throw BlockSignal{isBreak, position}; }
};

// The statements of a block, one after the other: the last one's value.
Value runAll(const QList<ExprPtr> &statements, Environment &env, Value last)
{
    for (const ExprPtr &statement : statements)
        last = statement->evaluate(env);
    return last;
}

// A loop stops after this many rounds, for a condition that stays true.
constexpr int MaxRounds = 1'000'000;

struct IfExpr : Expr
{
    QList<std::pair<ExprPtr, QList<ExprPtr>>> branches;
    QList<ExprPtr> otherwise;
    Value evaluate(Environment &env) const override
    {
        for (const auto &[condition, body] : branches) {
            if (isTrue(condition->evaluate(env), condition->position))
                return runAll(body, env, Value::matrix(0, 0, {}));
        }
        return runAll(otherwise, env, Value::matrix(0, 0, {}));
    }
};

struct ForExpr : Expr
{
    QString name;
    ExprPtr range;
    QList<ExprPtr> body;
    Value evaluate(Environment &env) const override
    {
        const Value over = range->evaluate(env);
        // A row's elements, a matrix' columns, a cell's values.
        QList<Value> steps;
        if (over.isCell()) {
            steps = over.cells();
        } else if (over.isNumeric() && over.isArray()) {
            for (qsizetype c = 0; c < over.cols(); ++c) {
                QList<Number> column;
                for (qsizetype r = 0; r < over.rows(); ++r)
                    column.append(over.at(r, c));
                const Value step = column.size() == 1 ? Value(column.first()) : Value::column(column);
                steps.append(over.hasUnit() ? step.withDimension(over.dimension()) : step);
            }
        } else {
            steps.append(over);
        }
        Value last = Value::matrix(0, 0, {});
        for (const Value &step : std::as_const(steps)) {
            env.setLocal(name, step);
            try {
                last = runAll(body, env, last);
            } catch (const BlockSignal &signal) {
                if (signal.isBreak)
                    break;
            }
        }
        return last;
    }
};

struct WhileExpr : Expr
{
    ExprPtr condition;
    QList<ExprPtr> body;
    Value evaluate(Environment &env) const override
    {
        Value last = Value::matrix(0, 0, {});
        for (int round = 0; isTrue(condition->evaluate(env), condition->position); ++round) {
            if (round == MaxRounds)
                throw CalcError{u"The loop went round a million times: is its condition ever false?"_s, position};
            try {
                last = runAll(body, env, last);
            } catch (const BlockSignal &signal) {
                if (signal.isBreak)
                    break;
            }
        }
        return last;
    }
};

// A block as a statement: run in a frame of its own, it gives each name it
// assigns.
struct BlockRunExpr : Expr
{
    ExprPtr block;
    QStringList names;

    std::pair<Value, QList<Value>> run(Environment &env) const
    {
        env.pushFrame();
        struct Popper {
            Environment &env;
            ~Popper() { env.popFrame(); }
        } popper{env};
        Value last;
        try {
            last = block->evaluate(env);
        } catch (const BlockSignal &signal) {
            throw CalcError{signal.isBreak ? u"break is for inside a loop"_s : u"continue is for inside a loop"_s,
                            signal.position};
        }
        QList<Value> values;
        for (const QString &name : names) {
            const std::optional<Value> value = env.localValue(name);
            if (!value)
                throw CalcError{u"%1 is never assigned"_s.arg(name), position};
            values.append(*value);
        }
        return {last, values};
    }

    Value evaluate(Environment &env) const override { return run(env).first; }
};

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
    QStringList parameters;
    ExprPtr body;
    int position = 0;

    std::function<Number(Number)> bind(Environment &env, const QString &callee) const
    {
        if (body) {
            if (parameters.size() != 1)
                throw CalcError{u"%1 needs a function of one variable: @(x) …"_s.arg(callee), position};
            return [this, &env](Number x) {
                return env.evaluateWith(body, parameters.first(), x).number(body->position);
            };
        }
        if (!env.isFunction(name))
            throw CalcError{u"%1 is not a function"_s.arg(name), position};
        return [this, &env](Number x) { return env.call(name, {Value(x)}, position).number(position); };
    }

    FunctionInfo::ValueFunction bindValues(Environment &env, const QString &callee) const
    {
        if (body) {
            return [this, &env, callee](const QList<Value> &values) {
                if (values.size() != parameters.size())
                    throw CalcError{u"%1 needs a function of %2"_s.arg(callee, Environment::argumentCount(int(values.size()))),
                                    position};
                QHash<QString, Value> frame;
                for (qsizetype i = 0; i < values.size(); ++i)
                    frame.insert(parameters[i], values[i]);
                return env.evaluateWith(body, frame);
            };
        }
        if (!env.isFunction(name))
            throw CalcError{u"%1 is not a function"_s.arg(name), position};
        return [this, &env](const QList<Value> &values) { return env.call(name, values, position); };
    }
};

// What a function such as integral or ode45 gives, with its function
// argument bound.
QList<Value> callTaking(const FunctionInfo *builtin, const FunctionArgument &function, const QList<Value> &values,
                        int count, Environment &env, int position)
{
    const qsizetype given = values.size() + 1;
    if (given < builtin->minArgs || (builtin->maxArgs >= 0 && given > builtin->maxArgs))
        throw CalcError{u"%1 takes %2"_s.arg(builtin->name, builtin->arityDescription()), position};
    if (count > builtin->maxOutputs)
        throw CalcError{u"%1 gives at most %2 values"_s.arg(builtin->name).arg(builtin->maxOutputs), position};
    try {
        if (builtin->callWithValues)
            return builtin->callWithValues(function.bindValues(env, builtin->name), values, count, env);
        return {builtin->callWithFunction(function.bind(env, builtin->name), values, env)};
    } catch (CalcError &error) {
        if (error.position < 0)
            error.position = position;
        throw;
    }
}

struct CallExpr : Expr
{
    QString name;
    QList<ExprPtr> arguments;
    std::shared_ptr<const FunctionArgument> function; // first, for integral and the like
    Value evaluate(Environment &env) const override
    {
        if (function) {
            QList<Value> values;
            for (const ExprPtr &argument : arguments)
                values.append(argument->evaluate(env));
            return callTaking(findBuiltinFunction(name), *function, values, 1, env, position).first();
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
        QList<QList<Value>> values;
        bool text = false;
        bool cells = false;
        for (const QList<ExprPtr> &row : rows) {
            values.append(QList<Value>());
            for (const ExprPtr &element : row) {
                values.last().append(element->evaluate(env));
                text = text || values.last().last().isText();
                cells = cells || values.last().last().isCell();
            }
        }
        if (cells)
            return joinCells(values);
        if (text)
            return joinText(values);
        // The elements share a unit, [1 m, 20 cm].
        std::optional<Value> first;
        const Value result = join(values, first);
        return first ? withUnit(result, first->dimension()) : result;
    }

    // ["x = " 2] is "x = 2".
    Value joinText(const QList<QList<Value>> &values) const
    {
        QString text;
        bool row = false;
        for (qsizetype r = 0; r < values.size(); ++r) {
            if (values[r].isEmpty())
                continue;
            if (row)
                throw CalcError{u"Text joins in one row"_s, position};
            row = true;
            for (qsizetype c = 0; c < values[r].size(); ++c)
                text += textOf(values[r][c], rows[r][c]->position);
        }
        return Value::text(text);
    }

    // [c, {4}]: the cells' values in one row, and the others as values.
    Value joinCells(const QList<QList<Value>> &values) const
    {
        QList<Value> items;
        bool row = false;
        for (const QList<Value> &line : values) {
            if (line.isEmpty())
                continue;
            if (row)
                throw CalcError{u"Cells join in one row"_s, position};
            row = true;
            for (const Value &value : line) {
                if (value.isCell())
                    items.append(value.cells());
                else
                    items.append(value);
            }
        }
        return Value::cell(items);
    }

    Value join(const QList<QList<Value>> &values, std::optional<Value> &first) const
    {
        // Each row's columns, then the rows stacked.
        QList<Value> blocks;
        for (qsizetype r = 0; r < rows.size(); ++r) {
            const QList<ExprPtr> &row = rows[r];
            QList<Value> parts;
            qsizetype height = -1;
            qsizetype width = 0;
            for (qsizetype k = 0; k < row.size(); ++k) {
                const ExprPtr &element = row[k];
                Value value = values[r][k];
                if (value.isDate())
                    throw CalcError{u"Dates do not go into arrays"_s, element->position};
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
        if (value.isText() || value.isCell()) {
            // The places picked, as the numbers 1, 2, … in the same shape
            // would be.
            const qsizetype rows = value.isText() ? 1 : value.rows();
            const qsizetype cols = value.isText() ? value.text().size() : value.cols();
            QList<Number> places;
            for (qsizetype i = 1; i <= rows * cols; ++i)
                places.append(i);
            const Value picked = pick(env, Value::matrix(rows, cols, places));
            if (value.isText()) {
                QString text;
                for (qsizetype i = 0; i < picked.size(); ++i)
                    text += value.text().at(qsizetype(picked.at(i)) - 1);
                return Value::text(text);
            }
            QList<Value> items;
            for (qsizetype i = 0; i < picked.size(); ++i)
                items.append(value.cellAt(qsizetype(picked.at(i)) - 1));
            return Value::cell(items, picked.rows(), picked.cols());
        }
        if (value.isDate())
            throw CalcError{u"A date has no elements to pick"_s, position};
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
                if (!(at >= 1) || num::floor(at) != at) {
                    throw CalcError{u"An index is a whole number from 1, not %1"_s.arg(num::shortText(at)), arguments[k]->position};
                }
                if (at > Number(extent)) {
                    throw CalcError{u"Index %1 is past the end: %2 has %3"_s.arg(num::shortText(at)).arg(what).arg(extent),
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

// c{2}, c{1, 2}, c{end}: the value in one place of a cell.
struct CellPickExpr : Expr
{
    QString name;
    QList<ExprPtr> arguments;
    Value evaluate(Environment &env) const override
    {
        const Value cell = env.variable(name, position);
        if (!cell.isCell())
            throw CalcError{u"%1 is %2, not a cell: c{k} is for cells"_s.arg(name, cell.kindName()), position};
        if (arguments.size() > 2)
            throw CalcError{u"A cell takes one index or two, row and column"_s, position};
        const auto place = [&](int k, qsizetype extent) {
            const Value index = env.evaluateWith(arguments[k], u"end"_s, Number(extent));
            if (index.isArray() || !index.isNumeric())
                throw CalcError{u"c{…} picks one value: c{2}"_s, arguments[k]->position};
            const Number at = index.at(0);
            if (!(at >= 1) || num::floor(at) != at)
                throw CalcError{u"An index is a whole number from 1, not %1"_s.arg(num::shortText(at)),
                                arguments[k]->position};
            if (at > Number(extent))
                throw CalcError{u"Index %1 is past the end: %2 has %3"_s.arg(num::shortText(at), name).arg(extent),
                                arguments[k]->position};
            return qsizetype(at) - 1;
        };
        if (arguments.size() == 1)
            return cell.cellAt(place(0, cell.size()));
        const qsizetype r = place(0, cell.rows());
        const qsizetype c = place(1, cell.cols());
        return cell.cellAt(c * cell.rows() + r);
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
        if (target.isArray() || !target.hasUnit() || !(target.at(0) != 0) || !num::isfinite(target.at(0)))
            throw CalcError{u"After in comes a unit: 3 ft in cm"_s, unit->position};
        if (given.dimension() != target.dimension()) {
            throw CalcError{u"%1 cannot be shown in %2: the units differ, %3 and %4"_s.arg(
                                given.hasUnit() ? u"A value in %1"_s.arg(given.unit()) : u"A plain number"_s, text,
                                unitName(given), unitName(target)),
                            unit->position};
        }
        // °C and °F count from elsewhere.
        if (const Unit *scale = findUnit(text); scale && scale->offset != 0 && !env.hasVariable(text))
            return given.shownIn(text, scale->factor, scale->offset);
        return given.shownIn(text, target.at(0));
    }
};

// 20 °C: the temperature that many degrees past where the scale starts,
// 293.15 K, shown in °C. A variable of that name is multiplied instead.
struct ScaleQuantityExpr : Expr
{
    ExprPtr amount;
    QString name;
    ExprPtr product; // amount times the variable
    Value evaluate(Environment &env) const override
    {
        if (env.hasVariable(name))
            return product->evaluate(env);
        const Unit *scale = findUnit(name);
        const Value given = amount->evaluate(env);
        if (given.hasUnit())
            throw CalcError{u"Before %1 comes a plain number"_s.arg(name), position};
        const Value kelvin = elementwise(given, [scale](const Number &x) { return x * scale->factor + scale->offset; });
        return kelvin.withDimension(scale->dimension).shownIn(name, scale->factor, scale->offset);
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
    // In a block: from its frame or the entries before, never the entry
    // itself.
    bool local = false;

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
                if (!(at >= 1) || num::floor(at) != at)
                    throw CalcError{u"An index is a whole number from 1, not %1"_s.arg(num::shortText(at)), arguments[k]->position};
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
        if (local) {
            if (const std::optional<Value> before = env.localValue(name))
                base = *before;
        } else if (env.hasVariable(name) && !Environment::isConstant(name)) {
            base = env.variable(name, position);
        }
        const Value given = value->evaluate(env);
        if (!base.isNumeric() || !given.isNumeric())
            throw CalcError{u"v(k) = … takes numbers, not %1"_s.arg((base.isNumeric() ? given : base).kindName()),
                            position};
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
        if (call->function) {
            const QList<Value> outputs = callTaking(findBuiltinFunction(call->name), *call->function, values, count,
                                                    env, call->position);
            if (outputs.size() < count)
                throw CalcError{u"%1 gives one value, not %2"_s.arg(call->name).arg(count), call->position};
            return outputs;
        }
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
        if (!num::isfinite(first) || !num::isfinite(by) || !num::isfinite(last))
            throw CalcError{u"A range needs finite numbers"_s, position};
        if (by == 0 || (by > 0 && first > last) || (by < 0 && first < last))
            return Value::vector({});
        // Rounding must not lose the last element of 0:0.1:1.
        const Number steps = num::floor((last - first) / by + 1e-10);
        if (steps + 1 > Number(MaxVectorSize))
            throw CalcError{u"The range has more than %1 elements"_s.arg(MaxVectorSize), position};
        QList<Number> result;
        result.reserve(qsizetype(steps) + 1);
        for (qsizetype k = 0; k <= qsizetype(steps); ++k)
            result.append(first + Number(k) * by);
        if (num::fabs(result.last() - last) < num::fabs(by) * 1e-10)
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
        if (op == UnaryOp::Transpose && given.isCell()) {
            QList<Value> items;
            for (qsizetype r = 0; r < given.rows(); ++r)
                for (qsizetype c = 0; c < given.cols(); ++c)
                    items.append(given.cellAt(c * given.rows() + r));
            return Value::cell(items, given.cols(), given.rows());
        }
        if (op == UnaryOp::BitNot && given.isText())
            return Value(given.text().isEmpty() ? 1 : 0);
        if (!given.isNumeric())
            throw CalcError{u"%1 needs a number, not %2"_s.arg(symbol(), given.kindName()), position};
        if (given.hasUnit()) {
            if (op == UnaryOp::Factorial || op == UnaryOp::BitNot)
                throw CalcError{u"%1 needs a plain number, not %2"_s.arg(op == UnaryOp::Factorial ? u"!"_s : u"not"_s,
                                                                            unitName(given)),
                                position};
            return withUnit(compute(plain(given)), given.dimension());
        }
        return compute(given);
    }

    QString symbol() const
    {
        switch (op) {
        case UnaryOp::Negate:
            return u"-"_s;
        case UnaryOp::Plus:
            return u"+"_s;
        case UnaryOp::BitNot:
            return u"not"_s;
        case UnaryOp::Factorial:
            return u"!"_s;
        case UnaryOp::Transpose:
            break;
        }
        return u"'"_s;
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
            case UnaryOp::BitNot: {
                // ~5 is -6, as in C; ~ of a word past 2^63 stays unsigned.
                const Environment::Word w = Environment::toWord(x, position);
                return Environment::fromWord(~w.bits, w.negative || !(w.bits >> 63));
            }
            case UnaryOp::Transpose:
                return x;
            case UnaryOp::Factorial:
                if (x < 0 && num::floor(x) == x) {
                    if (strict)
                        throw CalcError{u"Factorial of a negative integer"_s, position};
                    return num::nan();
                }
                return num::tgamma(x + 1);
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
        if (!a.isNumeric() || !b.isNumeric())
            return other(a, b);
        if (!a.hasUnit() && !b.hasUnit())
            return compute(a, b);
        return withUnit(compute(plain(a), plain(b)), dimensionOf(a, b));
    }

    QString symbol() const
    {
        static const char *symbols[] = {"+", "-", "*", "/", "\\", "^", "mod", "div", "and", "or", "xor",
                                        "<<", ">>", "==", "!=", "<", ">", "<=", ">="};
        return QLatin1StringView(symbols[int(op)]);
    }

    static bool isComparison(BinaryOp op) { return op >= BinaryOp::Equal; }

    bool compared(int order) const
    {
        switch (op) {
        case BinaryOp::Equal:
            return order == 0;
        case BinaryOp::NotEqual:
            return order != 0;
        case BinaryOp::Less:
            return order < 0;
        case BinaryOp::Greater:
            return order > 0;
        case BinaryOp::LessEqual:
            return order <= 0;
        default:
            return order >= 0;
        }
    }

    // Text and dates: "a" + 1 is "a1", text compares by its letters, a
    // date less a date is a time, and a date and a time or a number of
    // days make another date.
    Value other(const Value &a, const Value &b) const
    {
        const auto fail = [&]() -> Value {
            throw CalcError{u"%1 %2 %3 makes no sense"_s.arg(a.kindName(), symbol(), b.kindName()), position};
        };
        if (a.isCell() || b.isCell())
            return fail();
        if (a.isText() || b.isText()) {
            if (op == BinaryOp::Add)
                return Value::text(textOf(a, left->position) + textOf(b, right->position));
            if (isComparison(op) && a.isText() && b.isText())
                return Value(compared(a.text().compare(b.text())) ? 1 : 0);
            return fail();
        }
        // Seconds of a time, a number of days, or nothing.
        const auto span = [](const Value &v) -> std::optional<Number> {
            if (v.isArray() || !v.isNumeric())
                return std::nullopt;
            if (!v.hasUnit())
                return v.at(0) * 86400;
            if (v.dimension() == timeDimension())
                return v.at(0);
            return std::nullopt;
        };
        if (a.isDate() && b.isDate()) {
            if (op == BinaryOp::Subtract)
                return Value(a.seconds() - b.seconds()).withDimension(timeDimension()).shownIn(u"d"_s, 86400);
            if (isComparison(op))
                return Value(compared(a.seconds() < b.seconds() ? -1 : a.seconds() > b.seconds() ? 1 : 0) ? 1 : 0);
            return fail();
        }
        if (a.isDate() && (op == BinaryOp::Add || op == BinaryOp::Subtract)) {
            if (const std::optional<Number> seconds = span(b))
                return Value::date(op == BinaryOp::Add ? a.seconds() + *seconds : a.seconds() - *seconds);
        }
        if (b.isDate() && op == BinaryOp::Add) {
            if (const std::optional<Number> seconds = span(a))
                return Value::date(b.seconds() + *seconds);
        }
        return fail();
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
                throw CalcError{u"%1 to the power %2 has no unit"_s.arg(unitName(a)).arg(num::shortText(b.at(0))), position};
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
            return num::pow(a, b);
        case BinaryOp::Modulo:
            if (b == 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return num::fmod(a, b);
        case BinaryOp::IntDivide:
            if (b == 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return num::trunc(a / b);
        case BinaryOp::And:
        case BinaryOp::Or:
        case BinaryOp::Xor: {
            // On 64-bit words, signed when either side is negative.
            const Environment::Word x = Environment::toWord(a, position);
            const Environment::Word y = Environment::toWord(b, position);
            const quint64 bits = op == BinaryOp::And  ? x.bits & y.bits
                                 : op == BinaryOp::Or ? x.bits | y.bits
                                                      : x.bits ^ y.bits;
            return Environment::fromWord(bits, x.negative || y.negative);
        }
        case BinaryOp::ShiftLeft:
        case BinaryOp::ShiftRight: {
            const qint64 n = Environment::toInteger(b, position);
            if (n < 0 || n > 63)
                throw CalcError{u"Shift count out of range"_s, position};
            const Environment::Word x = Environment::toWord(a, position);
            if (op == BinaryOp::ShiftLeft)
                return Environment::fromWord(x.bits << n, x.negative);
            // Negative numbers shift in ones, as C++ does.
            return x.negative ? Number(qint64(x.bits) >> n) : Number(x.bits >> n);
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
        if (looksLikeBlock()) {
            // for k = 1:3, s = s + k; end
            auto run = std::make_shared<BlockRunExpr>();
            run->position = peek().position;
            run->block = block();
            run->names = m_assigned;
            for (qsizetype i = 0; i < m_assigned.size(); ++i)
                result.targets.append({m_assigned[i], m_assignedAt[i]});
            result.block = true;
            result.value = run;
            result.expr = run;
            if (!run->names.isEmpty()) {
                result.outputNames = run->names;
                result.outputs = [run](Environment &env) { return run->run(env).second; };
            }
        } else if (looksLikeOutputs()) {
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
    // for, while or if at the start, and end at the end.
    bool looksLikeBlock() const
    {
        const Token &first = peek();
        if (first.type != Token::Identifier
            || (first.text != u"for"_s && first.text != u"while"_s && first.text != u"if"_s))
            return false;
        const Token &last = m_tokens[std::max(qsizetype(0), m_tokens.size() - 2)];
        return m_tokens.size() > 2 && last.type == Token::Identifier && last.text == u"end"_s;
    }

    bool isWord(const QString &word, int ahead = 0) const
    {
        return peek(ahead).type == Token::Identifier && peek(ahead).text == word;
    }

    void assigned(const Token &token)
    {
        if (isBlockWord(token.text))
            throw CalcError{u"%1 is a word of blocks, not a name"_s.arg(token.text), token.position};
        if (isResultName(token.text))
            throw CalcError{u"%1 cannot be assigned"_s.arg(token.text), token.position};
        if (!m_assigned.contains(token.text)) {
            m_assigned.append(token.text);
            m_assignedAt.append(token.position);
        }
    }

    // At for, while or if: the block, to its end.
    ExprPtr block()
    {
        const Token &word = take();
        if (word.text == u"for"_s) {
            auto node = std::make_shared<ForExpr>();
            node->position = word.position;
            const Token &name = take();
            if (name.type != Token::Identifier)
                throw CalcError{u"for needs a name: for k = 1:10"_s, name.position};
            assigned(name);
            node->name = name.text;
            expect(Token::Assign, u"="_s);
            node->range = expression();
            node->body = blockStatements();
            expectWord(u"end"_s);
            return node;
        }
        if (word.text == u"while"_s) {
            auto node = std::make_shared<WhileExpr>();
            node->position = word.position;
            node->condition = expression();
            node->body = blockStatements();
            expectWord(u"end"_s);
            return node;
        }
        auto node = std::make_shared<IfExpr>();
        node->position = word.position;
        ExprPtr condition = expression();
        node->branches.append({condition, blockStatements()});
        while (isWord(u"elseif"_s)) {
            take();
            condition = expression();
            node->branches.append({condition, blockStatements()});
        }
        if (isWord(u"else"_s)) {
            take();
            node->otherwise = blockStatements();
        }
        expectWord(u"end"_s);
        return node;
    }

    void expectWord(const QString &word)
    {
        if (!isWord(word))
            throw CalcError{peek().type == Token::End ? u"The block needs its %1"_s.arg(word)
                                                      : u"Expected %1"_s.arg(word),
                            peek().position};
        take();
    }

    // The statements of a block up to its end, else or elseif, apart by
    // commas or semicolons.
    QList<ExprPtr> blockStatements()
    {
        QList<ExprPtr> statements;
        while (true) {
            while (peek().type == Token::Comma || peek().type == Token::Semicolon)
                take();
            if (isWord(u"end"_s) || isWord(u"else"_s) || isWord(u"elseif"_s))
                return statements;
            if (peek().type == Token::End)
                throw CalcError{u"The block needs its end"_s, peek().position};
            statements.append(blockStatement());
            if (peek().type != Token::Comma && peek().type != Token::Semicolon && !isWord(u"end"_s)
                && !isWord(u"else"_s) && !isWord(u"elseif"_s))
                throw CalcError{u"Unexpected %1"_s.arg(describe(peek())), peek().position};
        }
    }

    ExprPtr blockStatement()
    {
        if (isWord(u"for"_s) || isWord(u"while"_s) || isWord(u"if"_s))
            return block();
        if (isWord(u"break"_s) || isWord(u"continue"_s)) {
            auto node = std::make_shared<SignalExpr>();
            node->position = peek().position;
            node->isBreak = take().text == u"break"_s;
            return node;
        }
        if (looksLikeIndexAssignment()) {
            // v(k) = k^2
            const Token &name = peek();
            assigned(name);
            auto node = std::make_shared<IndexAssignExpr>();
            node->position = name.position;
            node->local = true;
            node->name = take().text;
            auto picked = std::make_shared<IndexExpr>();
            index(picked);
            node->arguments = picked->arguments;
            expect(Token::Assign, u"="_s);
            node->value = expression();
            auto assign = std::make_shared<LocalAssignExpr>();
            assign->position = node->position;
            assign->name = node->name;
            assign->value = node;
            return assign;
        }
        if (peek().type == Token::Identifier && peek(1).type == Token::Assign) {
            const Token &name = take();
            assigned(name);
            take(); // =
            auto assign = std::make_shared<LocalAssignExpr>();
            assign->position = name.position;
            assign->name = name.text;
            assign->value = expression();
            return assign;
        }
        return expression();
    }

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
            else if ((peek().type == Token::Identifier && !isBlockWord(peek().text))
                     || peek().type == Token::LeftParen || peek().type == Token::LeftBracket
                     || peek().type == Token::String || peek().type == Token::LeftBrace) {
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
            return quantity();
        auto node = std::make_shared<UnaryExpr>();
        // -40 °C is 40 degrees below where the scale starts, not 233.15 K
        // below 0: the sign goes with the number.
        if (op == UnaryOp::Negate && peek(1).type == Token::Number)
            return quantity(take().position);
        node->position = take().position;
        node->op = op;
        node->operand = unary();
        return node;
    }

    // 2 m, 3 km^2: a number and the unit after it are one quantity, so
    // 6 m / 2 m is 3 and 100 km / 2 h is 50 km/h.
    ExprPtr quantity(int negateAt = -1)
    {
        auto negated = [negateAt](const ExprPtr &operand) -> ExprPtr {
            if (negateAt < 0)
                return operand;
            auto node = std::make_shared<UnaryExpr>();
            node->position = negateAt;
            node->op = UnaryOp::Negate;
            node->operand = operand;
            return node;
        };
        ExprPtr left = power();
        if (!unitAfterNumber())
            return negated(left);
        if (const Unit *unit = findUnit(peek().text); unit->offset != 0 && !(peek(1).type == Token::Operator && peek(1).text == u"^"_s)) {
            auto node = std::make_shared<ScaleQuantityExpr>();
            node->position = peek().position;
            node->amount = negated(left);
            node->name = peek().text;
            auto product = std::make_shared<BinaryExpr>();
            product->position = node->position;
            product->op = BinaryOp::Multiply;
            product->left = node->amount;
            product->right = power();
            node->product = product;
            return node;
        }
        auto node = std::make_shared<BinaryExpr>();
        node->position = peek().position;
        node->op = BinaryOp::Multiply;
        node->left = left;
        node->right = power();
        return negated(node);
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
            while (true) {
                if (peek().type != Token::Identifier)
                    throw CalcError{u"%1 needs a function: @(x) … or @(t, y) …"_s.arg(callee), peek().position};
                if (argument->parameters.contains(peek().text))
                    throw CalcError{u"Parameter %1 given twice"_s.arg(peek().text), peek().position};
                argument->parameters.append(take().text);
                if (peek().type != Token::Comma)
                    break;
                take();
            }
            expect(Token::RightParen, u")"_s);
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
        case Token::String: {
            auto node = std::make_shared<TextExpr>();
            node->position = token.position;
            node->text = take().text;
            return node;
        }
        case Token::LeftBrace:
            return cell();
        case Token::Identifier: {
            take();
            if (peek().type == Token::LeftBrace && !spaceBefore()) {
                // c{2}: the value in a cell's place.
                auto node = std::make_shared<CellPickExpr>();
                node->position = token.position;
                node->name = token.text;
                return cellIndex(node);
            }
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
            if (builtin && builtin->takesFunction() && (!m_isFunction || m_isFunction(token.text))) {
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

    // {1, "a"; 2, "b"}, as a matrix is written.
    ExprPtr cell()
    {
        auto node = std::make_shared<CellExpr>();
        node->position = take().position;
        m_rows.append(true);
        node->rows.append(QList<ExprPtr>());
        while (peek().type != Token::RightBrace) {
            if (peek().type == Token::Semicolon) {
                take();
                node->rows.append(QList<ExprPtr>());
                continue;
            }
            if (peek().type == Token::End)
                throw CalcError{u"Expected }"_s, peek().position};
            node->rows.last().append(expression());
            if (peek().type == Token::Comma) {
                take();
            } else if (peek().type != Token::RightBrace && peek().type != Token::Semicolon && !spaceBefore()) {
                if (peek().type == Token::End)
                    throw CalcError{u"Expected }"_s, peek().position};
                throw CalcError{u"Unexpected %1"_s.arg(describe(peek())), peek().position};
            }
        }
        take();
        m_rows.removeLast();
        return node;
    }

    // {k} or {r, c} after a name.
    ExprPtr cellIndex(std::shared_ptr<CellPickExpr> node)
    {
        take(); // {
        m_rows.append(false);
        while (true) {
            node->arguments.append(expression());
            if (peek().type != Token::Comma)
                break;
            take();
        }
        if (peek().type != Token::RightBrace)
            throw CalcError{u"Expected }"_s, peek().position};
        take();
        m_rows.removeLast();
        return node;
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
    // The names a block assigns, in order, and where.
    QStringList m_assigned;
    QList<int> m_assignedAt;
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
