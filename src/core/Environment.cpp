#include "Environment.h"

#include "Functions.h"
#include "Lexer.h"
#include "Units.h"

#include <QHash>

#include <QtMath>

#include <algorithm>
#include <cmath>
#include <optional>
#include <numbers>

using namespace Qt::StringLiterals;

namespace {

constexpr int MaxCallDepth = 200;

} // namespace

Environment::Environment()
{
    m_variables.insert(u"ans"_s, 0);
}

bool Environment::isConstant(const QString &name)
{
    return name == u"pi"_s || name == u"e"_s;
}

Value Environment::variable(const QString &name, int position) const
{
    for (auto frame = m_frames.crbegin(); frame != m_frames.crend(); ++frame) {
        const auto it = frame->constFind(name);
        if (it != frame->cend())
            return *it;
    }
    note(name);
    if (m_scope && m_scope->owns(name)) {
        if (!m_scope->isVariable(name))
            throw CalcError{u"%1 is a function"_s.arg(name), position};
        return m_scope->variable(name, position);
    }
    const auto it = m_variables.constFind(name);
    if (it != m_variables.cend())
        return *it;
    if (name == u"pi"_s)
        return num::pi();
    if (name == u"e"_s)
        return num::e();
    // now and today, which take nothing.
    if (const FunctionInfo *function = findBuiltinFunction(name); function && function->maxArgs == 0)
        return function->callValues({}, *this);
    // Units come last, so a variable m hides the meter.
    if (const Unit *unit = findUnit(name)) {
        if (unit->category == CurrencyCategory)
            note(u"#currency"_s);
        checkUnitUsable(*unit);
        return Value(unit->factor).withDimension(unit->dimension);
    }
    throw CalcError{u"Unknown variable %1"_s.arg(name), position};
}

bool Environment::hasVariable(const QString &name) const
{
    for (const auto &frame : m_frames) {
        if (frame.contains(name))
            return true;
    }
    note(name);
    if (m_scope && m_scope->owns(name))
        return m_scope->isVariable(name);
    return m_variables.contains(name) || isConstant(name);
}

void Environment::assign(const QString &name, const Value &value, int position)
{
    if (isResultName(name))
        throw CalcError{u"%1 cannot be assigned"_s.arg(name), position};
    if (m_scope && m_scope->isEvaluating())
        throw CalcError{u"%1 can only be assigned at the start"_s.arg(name), position};
    if (m_scope && m_scope->owns(name))
        throw CalcError{u"%1 is defined by %2"_s.arg(name, m_scope->owner(name)), position};
    if (isConstant(name))
        throw CalcError{u"%1 is a constant"_s.arg(name), position};
    if (isFunction(name))
        throw CalcError{u"%1 is a function"_s.arg(name), position};
    m_variables.insert(name, value);
}

bool Environment::isFunction(const QString &name) const
{
    note(name);
    if (m_scope && m_scope->owns(name))
        return m_scope->isFunction(name);
    return m_userFunctions.contains(name) || m_scriptFunctions.contains(name) || isBuiltinFunction(name);
}

bool Environment::isBuiltinFunction(const QString &name) const
{
    return findBuiltinFunction(name) != nullptr;
}

void Environment::defineFunction(const QString &name, const UserFunction &function, int position)
{
    if (isBuiltinFunction(name))
        throw CalcError{u"%1 is a built-in function"_s.arg(name), position};
    if (isConstant(name) || m_variables.contains(name))
        throw CalcError{u"%1 is a variable"_s.arg(name), position};
    m_scriptFunctions.remove(name);
    m_userFunctions.insert(name, function);
}

void Environment::defineScriptFunction(const QString &name, const ScriptFunction &function)
{
    m_userFunctions.remove(name);
    m_scriptFunctions.insert(name, function);
}

namespace {

// What a built-in function does with units: most want plain numbers;
// some keep the unit of what they are given, sum and max say, or
// change it, as sqrt does.
enum class UnitRule { Plain, Same, Ignore, SquareRoot, CubeRoot, Square, Product, Inverse, PowerOfRows, PowerOfCount };

UnitRule unitRule(const QString &name)
{
    static const QHash<QString, UnitRule> rules = [] {
        QHash<QString, UnitRule> map;
        for (const char *same : {"abs", "min", "max", "sum", "mean", "average", "median", "round", "floor", "ceil",
                                 "trunc", "sort", "flip", "cumsum", "diff", "norm", "linspace", "stddev", "std",
                                 "hypot", "reshape", "transpose", "diag", "mod", "gcd", "lcm", "int", "frac",
                                 "geomean", "trace", "eig"})
            map.insert(QString::fromLatin1(same), UnitRule::Same);
        for (const char *ignore : {"length", "numel", "size", "sign", "find", "any", "all", "isequal", "atan2",
                                   "idiv", "rank", "cond"})
            map.insert(QString::fromLatin1(ignore), UnitRule::Ignore);
        map.insert(u"sqrt"_s, UnitRule::SquareRoot);
        map.insert(u"cbrt"_s, UnitRule::CubeRoot);
        map.insert(u"var"_s, UnitRule::Square);
        map.insert(u"variance"_s, UnitRule::Square);
        map.insert(u"dot"_s, UnitRule::Product);
        map.insert(u"cross"_s, UnitRule::Product);
        map.insert(u"kron"_s, UnitRule::Product);
        // trapz(y) keeps the unit of y, trapz(x, y) multiplies the two.
        map.insert(u"trapz"_s, UnitRule::Product);
        map.insert(u"inv"_s, UnitRule::Inverse);
        map.insert(u"pinv"_s, UnitRule::Inverse);
        map.insert(u"det"_s, UnitRule::PowerOfRows);
        map.insert(u"prod"_s, UnitRule::PowerOfCount);
        map.insert(u"product"_s, UnitRule::PowerOfCount);
        return map;
    }();
    return rules.value(name, UnitRule::Plain);
}

} // namespace

Value Environment::call(const QString &name, const QList<Value> &arguments, int position)
{
    const bool units = std::any_of(arguments.cbegin(), arguments.cend(), [](const Value &v) { return v.hasUnit(); });
    if (!units || (m_scope && m_scope->owns(name)) || m_userFunctions.contains(name))
        return callPlain(name, arguments, position);
    // Built-in and script functions see plain numbers; the unit goes
    // around them.
    QList<Value> plain;
    Dimension dimension;
    for (const Value &argument : arguments) {
        if (argument.hasUnit()) {
            if (!dimension.isNone() && argument.dimension() != dimension && unitRule(name) != UnitRule::Product)
                throw CalcError{u"%1 needs values in one unit, not %2 and %3"_s.arg(name, dimension.text(),
                                                                                    argument.dimension().text()),
                                position};
            dimension = dimension.isNone() ? argument.dimension() : dimension;
        }
        plain.append(argument.hasUnit() ? argument.withDimension({}) : argument);
    }
    std::optional<Dimension> result;
    switch (m_scriptFunctions.contains(name) ? UnitRule::Plain : unitRule(name)) {
    case UnitRule::Plain:
        throw CalcError{u"%1 needs plain numbers, not %2"_s.arg(name, dimension.text()), position};
    case UnitRule::Same:
        result = dimension;
        break;
    case UnitRule::Ignore:
        result = Dimension();
        break;
    case UnitRule::SquareRoot:
        result = dimension.power(0.5);
        break;
    case UnitRule::CubeRoot:
        result = dimension.power(1.0 / 3);
        break;
    case UnitRule::Square:
        result = dimension.power(2);
        break;
    case UnitRule::Product:
        result = arguments.value(0).dimension() * arguments.value(1).dimension();
        break;
    case UnitRule::Inverse:
        result = dimension.power(-1);
        break;
    case UnitRule::PowerOfRows:
        result = dimension.power(Number(arguments.value(0).rows()));
        break;
    case UnitRule::PowerOfCount: {
        // A vector's elements together, a matrix' column by column.
        const Value &first = arguments.value(0);
        const qsizetype count = first.rows() == 1 || first.cols() == 1 ? first.size() : first.rows();
        if (arguments.size() > 1)
            throw CalcError{u"%1 along a dimension needs plain numbers"_s.arg(name), position};
        result = dimension.power(Number(count));
        break;
    }
    }
    if (!result)
        throw CalcError{u"%1 of %2 has no unit"_s.arg(name, dimension.text()), position};
    const Value value = callPlain(name, plain, position);
    return result->isNone() ? value : value.withDimension(*result);
}

Value Environment::callPlain(const QString &name, const QList<Value> &arguments, int position)
{
    note(name);
    const UserFunction *user = nullptr;
    if (m_scope && m_scope->owns(name)) {
        if (!m_scope->isFunction(name))
            throw CalcError{u"%1 is a variable"_s.arg(name), position};
        user = &m_scope->function(name, position);
    } else if (const auto it = m_userFunctions.constFind(name); it != m_userFunctions.cend()) {
        user = &*it;
    }
    if (user) {
        // A copy: the history may evaluate the entry that defines the
        // function again while the body runs, replacing it.
        const UserFunction function = *user;
        if (arguments.size() != function.parameters.size())
            throw CalcError{u"%1 takes %2"_s.arg(name, argumentCount(int(function.parameters.size()))), position};
        if (m_frames.size() >= MaxCallDepth)
            throw CalcError{u"%1 calls itself too deeply"_s.arg(name), position};
        QHash<QString, Value> frame;
        for (int i = 0; i < arguments.size(); ++i)
            frame.insert(function.parameters[i], arguments[i]);
        m_frames.append(frame);
        // Pop the frame while unwinding rather than in a catch block that
        // rethrows: MSVC keeps every active catch block on the stack, and
        // MaxCallDepth nested rethrows overflow the 1 MB Windows stack.
        struct FramePopper {
            QList<QHash<QString, Value>> &frames;
            ~FramePopper() { frames.removeLast(); }
        } popper{m_frames};
        return function.body->evaluate(*this);
    }
    const FunctionInfo *builtin = m_scriptFunctions.contains(name) ? nullptr : findBuiltinFunction(name);
    if (!builtin || !builtin->anyKind) {
        for (const Value &argument : arguments) {
            if (argument.isNumeric())
                continue;
            if (builtin) {
                try {
                    if (const std::optional<Value> value = callOnKinds(name, arguments, *this))
                        return *value;
                } catch (CalcError &error) {
                    if (error.position < 0)
                        error.position = position;
                    throw;
                }
            }
            throw CalcError{u"%1 needs numbers, not %2"_s.arg(name, argument.kindName()), position};
        }
    }
    if (const auto it = m_scriptFunctions.constFind(name); it != m_scriptFunctions.cend()) {
        if (it->arity >= 0 && arguments.size() != it->arity)
            throw CalcError{u"%1 takes %2"_s.arg(name, argumentCount(it->arity)), position};
        try {
            return eachElement(arguments, position, false,
                               [&it](const QList<Number> &numbers) { return it->call(numbers); });
        } catch (CalcError &error) {
            if (error.position < 0)
                error.position = position;
            throw;
        }
    }
    if (builtin) {
        if (builtin->alongColumns) {
            try {
                if (const std::optional<Value> reduced = reduceAlong(*builtin, arguments, *this))
                    return *reduced;
            } catch (CalcError &error) {
                if (error.position < 0)
                    error.position = position;
                throw;
            }
        }
        // sum(v), max(v, 10): the elements are the arguments.
        QList<Value> spread;
        bool vectors = false;
        if (builtin->maxArgs < 0 && !builtin->callValues) {
            for (const Value &argument : arguments) {
                vectors = vectors || argument.isArray();
                for (qsizetype i = 0; i < argument.size(); ++i)
                    spread.append(argument.at(i));
            }
            if (vectors && spread.size() < builtin->minArgs) {
                if (spread.isEmpty() && (name == u"sum"_s || name == u"product"_s || name == u"prod"_s))
                    return name == u"sum"_s ? 0 : 1;
                throw CalcError{u"%1 needs %2"_s.arg(name, builtin->minArgs == 1
                                                               ? u"a value"_s
                                                               : u"%1 values"_s.arg(builtin->minArgs)),
                                position};
            }
        }
        const QList<Value> &given = vectors ? spread : arguments;
        if (given.size() < builtin->minArgs || (builtin->maxArgs >= 0 && given.size() > builtin->maxArgs))
            throw CalcError{u"%1 takes %2"_s.arg(name, builtin->arityDescription()), position};
        try {
            if (builtin->callValues)
                return builtin->callValues(given, *this);
            return eachElement(given, position, true,
                               [&](const QList<Number> &numbers) { return builtin->call(numbers, *this); });
        } catch (CalcError &error) {
            if (error.position < 0)
                error.position = position;
            throw;
        }
    }
    throw CalcError{u"Unknown function %1"_s.arg(name), position};
}

QList<Value> Environment::callMultiple(const QString &name, const QList<Value> &arguments, int count, int position)
{
    if (count <= 1)
        return {call(name, arguments, position)};
    note(name);
    for (const Value &argument : arguments) {
        if (argument.hasUnit() && name != u"size"_s)
            throw CalcError{u"[…] = %1 needs plain numbers, not %2"_s.arg(name, argument.unit()), position};
    }
    const FunctionInfo *builtin = findBuiltinFunction(name);
    if (builtin && !builtin->anyKind) {
        for (const Value &argument : arguments) {
            if (!argument.isNumeric())
                throw CalcError{u"%1 needs numbers, not %2"_s.arg(name, argument.kindName()), position};
        }
    }
    const bool own = (m_scope && m_scope->owns(name)) || m_userFunctions.contains(name)
        || m_scriptFunctions.contains(name);
    if (own || !builtin || !builtin->callMultiple) {
        if (!own && !builtin)
            throw CalcError{u"Unknown function %1"_s.arg(name), position};
        throw CalcError{u"%1 gives one value, not %2"_s.arg(name).arg(count), position};
    }
    if (count > builtin->maxOutputs)
        throw CalcError{u"%1 gives at most %2 values"_s.arg(name).arg(builtin->maxOutputs), position};
    if (arguments.size() < builtin->minArgs || (builtin->maxArgs >= 0 && arguments.size() > builtin->maxArgs))
        throw CalcError{u"%1 takes %2"_s.arg(name, builtin->arityDescription()), position};
    try {
        QList<Value> values = builtin->callMultiple(arguments, count, *this);
        values.resize(count);
        return values;
    } catch (CalcError &error) {
        if (error.position < 0)
            error.position = position;
        throw;
    }
}

template <typename F>
Value Environment::eachElement(const QList<Value> &arguments, int position, bool lenient, F call)
{
    qsizetype size = -1;
    const Value *sized = nullptr;
    for (const Value &argument : arguments) {
        if (!argument.isArray())
            continue;
        if (sized)
            checkSameSize(*sized, argument, position);
        sized = &argument;
        size = argument.size();
    }
    QList<Number> numbers(arguments.size());
    if (size < 0) {
        for (qsizetype k = 0; k < arguments.size(); ++k)
            numbers[k] = arguments[k].at(0);
        return call(numbers);
    }
    QList<Number> result;
    result.reserve(size);
    for (qsizetype i = 0; i < size; ++i) {
        for (qsizetype k = 0; k < arguments.size(); ++k)
            numbers[k] = arguments[k].at(i);
        // sqrt(-1:1): an element a built-in function is not defined
        // for is NaN, as it would be in a plot.
        if (lenient) {
            try {
                result.append(call(numbers));
            } catch (const CalcError &) {
                result.append(num::nan());
            }
        } else {
            result.append(call(numbers));
        }
    }
    return Value::matrix(sized->rows(), sized->cols(), std::move(result));
}

FunctionPredicate Environment::callPredicate() const
{
    return [this](const QString &name) { return !hasVariable(name) || isFunction(name); };
}

QString Environment::argumentCount(int count)
{
    return count == 1 ? u"one argument"_s : u"%1 arguments"_s.arg(count);
}

Value Environment::evaluateWith(const ExprPtr &expr, const QString &name, const Value &value)
{
    return evaluateWith(expr, QHash<QString, Value>{{name, value}});
}

Value Environment::evaluateWith(const ExprPtr &expr, const QHash<QString, Value> &values)
{
    m_frames.append(values);
    try {
        Value result = expr->evaluate(*this);
        m_frames.removeLast();
        return result;
    } catch (...) {
        m_frames.removeLast();
        throw;
    }
}

Number Environment::toRadians(Number angle) const
{
    note(u"#angle"_s);
    return angleUnit == AngleUnit::Degrees ? angle * num::pi() / 180 : angle;
}

Number Environment::fromRadians(Number radians) const
{
    note(u"#angle"_s);
    return angleUnit == AngleUnit::Degrees ? radians * 180 / num::pi() : radians;
}

Environment::Word Environment::toWord(const Number &value, int position)
{
    static const Number lowest = -num::fromText("9223372036854775808");
    static const Number limit = num::fromText("18446744073709551616");
    if (!num::isfinite(value) || num::floor(value) != value)
        throw CalcError{u"Bitwise operations need integers"_s, position};
    if (value < lowest || value >= limit)
        throw CalcError{u"Bitwise operations need integers from -2^63 up to 2^64"_s, position};
    if (value < 0)
        return {quint64(value.convert_to<qint64>()), true};
    return {value.convert_to<quint64>(), false};
}

Number Environment::fromWord(quint64 bits, bool asSigned)
{
    return asSigned ? Number(qint64(bits)) : Number(bits);
}

qint64 Environment::toInteger(const Number &value, int position)
{
    const Word word = toWord(value, position);
    if (!word.negative && (word.bits >> 63))
        throw CalcError{u"Integer too large"_s, position};
    return qint64(word.bits);
}
