#pragma once

#include "CurrencyRates.h"
#include "Environment.h"
#include "CurveShape.h"
#include "Units.h"
#include "Formatter.h"
#include "Models.h"
#include "ScriptEngine.h"
#include "Worksheet.h"

#include <QObject>
#include <QUrl>

#include <optional>
#include <QtQml/qqmlregistration.h>


// The calculator QML talks to: evaluates what is typed into the history,
// keeps the variables and functions, formats results, and saves and
// loads sessions. The history is live (see Worksheet): `$3` is entry 3's
// result, and editing an entry updates every entry that depends on it.
class Calculator : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(HistoryModel *history READ history CONSTANT)
    Q_PROPERTY(NameListModel *variables READ variables CONSTANT)
    Q_PROPERTY(NameListModel *userFunctions READ userFunctions CONSTANT)
    Q_PROPERTY(NameListModel *functions READ functions CONSTANT)
    Q_PROPERTY(NameListModel *constants READ constants CONSTANT)
    Q_PROPERTY(NameListModel *units READ units CONSTANT)
    Q_PROPERTY(ScriptEngine *script READ script CONSTANT)
    Q_PROPERTY(AngleUnit angleUnit READ angleUnit WRITE setAngleUnit NOTIFY angleUnitChanged)
    Q_PROPERTY(ResultFormat resultFormat READ resultFormat WRITE setResultFormat NOTIFY formatChanged)
    Q_PROPERTY(int precision READ precision WRITE setPrecision NOTIFY formatChanged)
    Q_PROPERTY(bool groupDigits READ groupDigits WRITE setGroupDigits NOTIFY formatChanged)
    // The last result, formatted.
    Q_PROPERTY(QString ans READ ans NOTIFY evaluated)
    // What went wrong with the entry just evaluated or edited, for the
    // status bar; empty when it worked or after any other change.
    Q_PROPERTY(QString error READ error NOTIFY evaluated)
    // The file the session was loaded from or saved to; empty for a new one.
    Q_PROPERTY(QString sessionFile READ sessionFile NOTIFY sessionFileChanged)
    // Whether currencies go by the ECB's daily rates, which takes reckon
    // online once a day; off, a currency is an error saying so.
    Q_PROPERTY(bool currencyRates READ currencyRates WRITE setCurrencyRates NOTIFY currencyRatesChanged)
    Q_PROPERTY(QString currencyStatus READ currencyStatus NOTIFY currencyRatesChanged)

public:
    enum AngleUnit { Radians, Degrees };
    Q_ENUM(AngleUnit)
    enum ResultFormat { General, Fixed, Scientific, Engineering, Binary, Octal, Hexadecimal };
    Q_ENUM(ResultFormat)

    explicit Calculator(QObject *parent = nullptr);

    HistoryModel *history() const { return m_history; }
    NameListModel *variables() const { return m_variables; }
    NameListModel *userFunctions() const { return m_userFunctions; }
    NameListModel *functions() const { return m_functions; }
    NameListModel *constants() const { return m_constants; }
    NameListModel *units() const { return m_units; }
    ScriptEngine *script() const { return m_script; }
    bool currencyRates() const;
    void setCurrencyRates(bool enabled);
    QString currencyStatus() const;
    CurrencyRates *rates() const { return m_rates; }

    AngleUnit angleUnit() const;
    void setAngleUnit(AngleUnit unit);
    ResultFormat resultFormat() const { return ResultFormat(m_format.mode); }
    void setResultFormat(ResultFormat format);
    int precision() const { return m_format.precision; }
    void setPrecision(int precision);
    bool groupDigits() const { return m_format.groupDigits; }
    void setGroupDigits(bool group);
    QString ans() const;
    QString sessionFile() const { return m_sessionFile; }
    QString error() const { return m_error; }

    // Evaluates into the history and `ans`. False on an error, which is in
    // the history too.
    Q_INVOKABLE bool evaluate(const QString &expression);
    // Replaces entry `row` of the history with `expression` and updates
    // whatever depends on it. False when it has an error then. Empty text
    // removes the entry.
    Q_INVOKABLE bool edit(int row, const QString &expression);
    Q_INVOKABLE void removeEntry(int row);
    // The result the expression would give, formatted, without changing
    // anything: empty on an error or for a definition.
    Q_INVOKABLE QString preview(const QString &expression) const;
    std::optional<Value> previewValue(const QString &expression) const;
    // The 64 bits of what the expression gives, or of ans when it is
    // empty, in two's complement: a map with "bits", 64 characters of 0
    // and 1 with the highest first, and "negative". Empty when the value
    // is not a whole number that 64 bits hold.
    Q_INVOKABLE QVariantMap bitField(const QString &expression) const;
    // The whole number the bits are, as text to type: negative when the
    // highest bit is set and `negative` says the bits are signed; in the
    // base the results are shown in, if that is binary, octal or hex.
    Q_INVOKABLE QString bitsText(const QString &bits, bool negative) const;
    Q_INVOKABLE QString formatValue(double value) const;
    // A vector shows ShownElements of its elements at most.
    QString formatValue(const Value &value) const;
    // At most NumberFormat::ElementDigits digits, for lists and labels
    // that have no room for 50.
    QString formatShort(const Value &value) const;
    static QList<NamedEntry> unitEntries();
    static constexpr qsizetype ShownElements = 30;
    static constexpr qsizetype MaxCompletions = 50;
    // A matrix shows ShownRows of its rows and columns at most.
    static constexpr qsizetype ShownRows = 12;
    // Names starting with `prefix`, as maps with text (the name, functions
    // with their parenthesis), insert (what to put in) and detail.
    Q_INVOKABLE QVariantList completions(const QString &prefix) const;
    Q_INVOKABLE bool isFunction(const QString &name) const { return m_env.isFunction(name); }
    Q_INVOKABLE bool isVariable(const QString &name) const { return m_env.hasVariable(name); }
    // A unit such as m or ft, unless a variable or function has its name.
    Q_INVOKABLE bool isUnit(const QString &name) const
    {
        return findUnit(name) && !m_env.hasVariable(name) && !m_env.isFunction(name);
    }

    // Gives a variable a new expression. One an entry defines changes that
    // entry, and whatever depends on it follows; the environment's own
    // takes the value the expression has now. The error, empty when it
    // worked, in which case nothing changed.
    Q_INVOKABLE QString setVariable(const QString &name, const QString &expression);
    // What is wrong with "name = expression" as a new variable, or as the
    // new form of `current`, which may get another name; empty when
    // nothing is. Changes nothing.
    Q_INVOKABLE QString checkVariable(const QString &assignment, const QString &current = {}) const;
    // Adds `name = expression` to the history, which binds it. The error,
    // empty when it worked, in which case nothing changed.
    Q_INVOKABLE QString addVariable(const QString &assignment);
    // Gives `current` the "name = expression", renaming it everywhere it
    // is used when the name differs. The error, empty when it worked.
    Q_INVOKABLE QString changeVariable(const QString &current, const QString &assignment);
    // Removes a variable; whatever refers to it gets its last value.
    Q_INVOKABLE void removeVariable(const QString &name);
    Q_INVOKABLE void clearVariables();
    Q_INVOKABLE void removeUserFunction(const QString &name);
    Q_INVOKABLE void clearUserFunctions();
    Q_INVOKABLE void clearHistory();
    // The Graph tab's curves, counted among the references to variables.
    Q_INVOKABLE void setCurveExpressions(const QStringList &expressions);
    // The variables the expressions read, directly or in the functions
    // they call, that are a plain number as typed, a = 2: what a slider
    // can set. {name, value} each, by name.
    Q_INVOKABLE QVariantList sliders(const QStringList &expressions) const;
    // A curve with `name` written as `text`; x, or whatever the curve is
    // plotted over, stays.
    Q_INVOKABLE QString replaceInCurve(const QString &expression, const QString &name, const QString &text) const
    {
        return curveShape(expression).parameters.contains(name)
                   ? expression
                   : Worksheet::replaceReferences(expression, name, text);
    }
    Q_INVOKABLE QString renameInCurve(const QString &expression, const QString &from, const QString &to) const
    {
        return curveShape(expression).parameters.contains(from) ? expression
                                                               : Worksheet::renameVariable(expression, from, to);
    }

    // Sessions: the history, variables and functions as JSON.
    Q_INVOKABLE void newSession();
    Q_INVOKABLE bool saveSession(const QUrl &file);
    Q_INVOKABLE bool loadSession(const QUrl &file);
    // The session carried over between runs, in the application data folder.
    Q_INVOKABLE bool saveState() const;
    Q_INVOKABLE bool restoreState();
    QString sessionJson() const;
    bool loadSessionJson(const QString &json);
    static QString stateFile();

    // Every variable with its value, the history's and the environment's
    // own, ans and those with errors aside.
    QList<std::pair<QString, Value>> variableValues() const;
    // Whether the variable is plain numbers in brackets, [1, 2], which the
    // Algebra tab may move rather than a value something else computes.
    bool isPlainValue(const QString &name) const;

    Environment &environment() { return m_env; }
    const Worksheet &worksheet() const { return m_sheet; }
    // The lists follow the environment; after a script defined functions.
    void refreshLists();
    // A script changed these names: the entries reading them update.
    void namesChanged(const QSet<QString> &names);

signals:
    void evaluated(bool ok);
    void angleUnitChanged();
    void currencyRatesChanged();
    void formatChanged();
    void sessionFileChanged();
    // A variable went; what referred to it should say `value` instead.
    void variableRemoved(const QString &name, const QString &value);
    void variableRenamed(const QString &from, const QString &to);

private:
    void refreshVariables();
    void refreshUserFunctions();
    void refreshFunctions();
    void setSessionFile(const QString &file);
    void unbindVariable(const QString &name);
    void forgetVariable(const QString &name);
    void renameVariable(const QString &from, const QString &to);
    std::optional<Value> currentValue(const QString &name) const;
    static QString numberText(const Value &value);
    // How many entries, functions and curves refer to each name.
    QHash<QString, int> referenceCounts() const;
    void unbindFunction(const QString &name);
    // Records the error, if any, and says the calculator changed.
    void finish(const QString &error);
    // The history model follows the worksheet.
    void syncHistory();
    HistoryEntry historyEntry(int index) const;
    FunctionPredicate functionPredicate() const;

    Environment m_env;
    Worksheet m_sheet;
    NumberFormat m_format;
    HistoryModel *m_history;
    NameListModel *m_variables;
    NameListModel *m_userFunctions;
    NameListModel *m_functions;
    NameListModel *m_constants;
    NameListModel *m_units;
    ScriptEngine *m_script;
    CurrencyRates *m_rates;
    QString m_sessionFile;
    QString m_error;
    QStringList m_curves;
};
