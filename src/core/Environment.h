#pragma once

#include "Expression.h"
#include "Value.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <utility>

enum class AngleUnit { Radians, Degrees };

// A function the user defined with `f(x) = ...`.
struct UserFunction
{
    QStringList parameters;
    ExprPtr body;
    QString source; // the body as typed
};

// A function a script defined, called with its arguments evaluated, for
// each element when they are vectors.
struct ScriptFunction
{
    int arity = -1; // -1: any number of arguments
    std::function<Number(const QList<Number> &)> call;
};

// The names the history binds: `$3`, `ans`, and the variables and
// functions its entries define, which take precedence over the
// environment's own. An entry being evaluated depends on every name its
// evaluation touches, and the scope hears of each through note().
class BindingScope
{
public:
    virtual ~BindingScope() = default;

    // A name the expression being evaluated depends on, whether it exists
    // or not, so the expression updates once it does.
    virtual void note(const QString &name) = 0;
    // True if the scope has `name`; then it decides what the name is.
    virtual bool owns(const QString &name) const = 0;
    virtual bool isVariable(const QString &name) const = 0;
    virtual bool isFunction(const QString &name) const = 0;
    // The value or the function of a name the scope owns. Throws when the
    // entry behind it has an error or the names depend on each other.
    virtual Value variable(const QString &name, int position) = 0;
    virtual const UserFunction &function(const QString &name, int position) = 0;
    // The entry that owns `name`, "$3", to say where to change it.
    virtual QString owner(const QString &name) const = 0;
    // While an entry is evaluated: assignments inside an expression would
    // change a binding behind the history's back.
    virtual bool isEvaluating() const = 0;
};

// The variables, the functions the user and scripts defined and the
// angle unit: everything an expression is evaluated against. Variables
// hold numbers or vectors. The
// constants pi and e, and `ans`, read like variables; pi and e cannot be
// assigned. Function parameters live in frames pushed for the duration of
// a call, so a parameter hides a variable of the same name.
class Environment
{
public:
    Environment();

    AngleUnit angleUnit = AngleUnit::Radians;

    // Throws for an unknown name.
    Value variable(const QString &name, int position = -1) const;
    bool hasVariable(const QString &name) const;
    static bool isConstant(const QString &name);
    // Throws for a constant or a function's name.
    void assign(const QString &name, const Value &value, int position = -1);
    void setVariable(const QString &name, const Value &value) { m_variables.insert(name, value); }
    void removeVariable(const QString &name) { m_variables.remove(name); }
    void clearVariables() { m_variables.clear(); }
    const QHash<QString, Value> &variables() const { return m_variables; }

    bool isFunction(const QString &name) const;
    bool isBuiltinFunction(const QString &name) const;
    void defineFunction(const QString &name, const UserFunction &function, int position = -1);
    void removeFunction(const QString &name) { m_userFunctions.remove(name); }
    void clearFunctions() { m_userFunctions.clear(); }
    const QHash<QString, UserFunction> &userFunctions() const { return m_userFunctions; }
    // A user's function by its name, the history's or one defined
    // otherwise; nothing for any other name.
    std::optional<UserFunction> userFunction(const QString &name) const
    {
        if (m_scope && m_scope->owns(name)) {
            if (!m_scope->isFunction(name))
                return std::nullopt;
            return m_scope->function(name, -1);
        }
        const auto it = m_userFunctions.constFind(name);
        return it == m_userFunctions.cend() ? std::nullopt : std::optional<UserFunction>(*it);
    }

    void defineScriptFunction(const QString &name, const ScriptFunction &function);
    void removeScriptFunction(const QString &name) { m_scriptFunctions.remove(name); }
    void clearScriptFunctions() { m_scriptFunctions.clear(); }
    const QHash<QString, ScriptFunction> &scriptFunctions() const { return m_scriptFunctions; }

    // A function given vectors works on each element in turn, a number
    // going with every element; one that takes any number of arguments,
    // such as sum or max, takes the elements as its arguments.
    Value call(const QString &name, const QList<Value> &arguments, int position = -1);
    // The first `count` values of a function that gives several, such as
    // eig's eigenvectors and eigenvalues: [V, D] = eig(A).
    QList<Value> callMultiple(const QString &name, const QList<Value> &arguments, int count, int position = -1);

    // For the parser: `name(` calls unless `name` is a variable, which a
    // parenthesis then multiplies.
    FunctionPredicate callPredicate() const;
    // "one argument", "2 arguments".
    static QString argumentCount(int count);

    // Evaluates `expr` with `name` bound to `value`, hiding any variable
    // of that name: the graph samples y = f(x) this way.
    Value evaluateWith(const ExprPtr &expr, const QString &name, const Value &value);
    // With several names at once: x and y for an implicit curve.
    Value evaluateWith(const ExprPtr &expr, const QHash<QString, Value> &values);

    // Angles go into the trigonometric functions in the current unit.
    Number toRadians(Number angle) const;
    Number fromRadians(Number radians) const;

    // Bitwise operators work on integers; anything else is an error.
    // A whole number from -2^63 up to 2^64 as a 64-bit word, two's
    // complement for the negative ones, and the number a word stands for.
    struct Word
    {
        quint64 bits = 0;
        bool negative = false;
    };
    static Word toWord(const Number &value, int position = -1);
    static Number fromWord(quint64 bits, bool asSigned);
    static qint64 toInteger(const Number &value, int position = -1);

    // The history's names, looked up before the environment's own.
    BindingScope *scope() const { return m_scope; }
    void setScope(BindingScope *scope) { m_scope = scope; }
    // The history evaluates an entry with the frames of a call that asked
    // for its value set aside, so parameters never leak into it.
    QList<QHash<QString, Value>> takeFrames() { return std::exchange(m_frames, {}); }
    // The frame of a block, for k = 1:3 … end, which its assignments
    // go into; set() assigns in the innermost frame.
    void pushFrame(QHash<QString, Value> frame = {}) { m_frames.append(std::move(frame)); }
    QHash<QString, Value> popFrame() { return m_frames.takeLast(); }
    void setLocal(const QString &name, const Value &value) { m_frames.last().insert(name, value); }
    // A name's value in the frames, or among the variables; not what the
    // history binds.
    std::optional<Value> localValue(const QString &name) const
    {
        for (auto frame = m_frames.crbegin(); frame != m_frames.crend(); ++frame) {
            if (const auto it = frame->constFind(name); it != frame->cend())
                return *it;
        }
        if (const auto it = m_variables.constFind(name); it != m_variables.cend() && !(m_scope && m_scope->owns(name)))
            return *it;
        return std::nullopt;
    }
    void restoreFrames(QList<QHash<QString, Value>> frames) { m_frames = std::move(frames); }

private:
    // `call` of the numbers in each place; `lenient` makes an error in
    // one place NaN there.
    Value callPlain(const QString &name, const QList<Value> &arguments, int position);
    template <typename F>
    Value eachElement(const QList<Value> &arguments, int position, bool lenient, F call);

    void note(const QString &name) const
    {
        if (m_scope)
            m_scope->note(name);
    }

    BindingScope *m_scope = nullptr;
    QHash<QString, Value> m_variables;
    QHash<QString, UserFunction> m_userFunctions;
    QHash<QString, ScriptFunction> m_scriptFunctions;
    QList<QHash<QString, Value>> m_frames;
};
