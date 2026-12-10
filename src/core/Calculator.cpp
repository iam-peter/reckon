#include "Calculator.h"

#include "Constants.h"
#include "Functions.h"
#include "Lexer.h"
#include "ScriptEngine.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include <cmath>
#include <numbers>

using namespace Qt::StringLiterals;

Calculator::Calculator(QObject *parent)
    : QObject(parent)
    , m_sheet(&m_env)
    , m_history(new HistoryModel(this))
    , m_variables(new NameListModel(this))
    , m_userFunctions(new NameListModel(this))
    , m_functions(new NameListModel(this))
    , m_constants(new NameListModel(this))
    , m_units(new NameListModel(this))
    , m_script(new ScriptEngine(this))
    , m_rates(new CurrencyRates(this))
{
    NumberFormat shortFormat;
    shortFormat.digits = NumberFormat::ElementDigits;
    QList<NamedEntry> constantEntries;
    for (const ConstantInfo &constant : ::constants()) {
        const QString value = formatNumber(constant.value, shortFormat);
        constantEntries.append({constant.name, value + (constant.unit.isEmpty() ? QString() : u' ' + constant.unit),
                                QString(), constant.category, true, formatNumber(constant.value)});
    }
    m_constants->setEntries(constantEntries);
    m_units->setEntries(unitEntries());
    refreshLists();
    // New rates, or none: entries with currencies in them follow.
    connect(m_rates, &CurrencyRates::ratesChanged, this, [this] {
        m_units->setEntries(unitEntries());
        m_sheet.namesChanged({u"#currency"_s});
        syncHistory();
        refreshVariables();
        emit currencyRatesChanged();
        finish({});
    });
    connect(m_rates, &CurrencyRates::statusChanged, this, &Calculator::currencyRatesChanged);
}

bool Calculator::currencyRates() const
{
    return m_rates->isEnabled();
}

void Calculator::setCurrencyRates(bool enabled)
{
    if (enabled == m_rates->isEnabled())
        return;
    m_rates->setEnabled(enabled);
    emit currencyRatesChanged();
}

QString Calculator::currencyStatus() const
{
    return m_rates->status();
}

Calculator::AngleUnit Calculator::angleUnit() const
{
    return m_env.angleUnit == ::AngleUnit::Degrees ? Degrees : Radians;
}

void Calculator::setAngleUnit(AngleUnit unit)
{
    if (angleUnit() == unit)
        return;
    m_env.angleUnit = unit == Degrees ? ::AngleUnit::Degrees : ::AngleUnit::Radians;
    // Entries with angles in them follow the unit.
    m_sheet.namesChanged({u"#angle"_s});
    syncHistory();
    refreshVariables();
    emit angleUnitChanged();
    finish({});
}

void Calculator::setResultFormat(ResultFormat format)
{
    if (resultFormat() == format)
        return;
    m_format.mode = NumberFormat::Mode(format);
    emit formatChanged();
    m_history->reformat([this](const Value &value) { return formatValue(value); },
                        [this](const Value &value) { return formatGrid(value, m_format, ShownRows); });
    refreshVariables();
}

void Calculator::setPrecision(int precision)
{
    precision = qBound(-1, precision, 50);
    if (m_format.precision == precision)
        return;
    m_format.precision = precision;
    emit formatChanged();
    m_history->reformat([this](const Value &value) { return formatValue(value); },
                        [this](const Value &value) { return formatGrid(value, m_format, ShownRows); });
    refreshVariables();
}

void Calculator::setGroupDigits(bool group)
{
    if (m_format.groupDigits == group)
        return;
    m_format.groupDigits = group;
    emit formatChanged();
    m_history->reformat([this](const Value &value) { return formatValue(value); },
                        [this](const Value &value) { return formatGrid(value, m_format, ShownRows); });
    refreshVariables();
}

QString Calculator::ans() const
{
    return formatValue(m_env.variable(u"ans"_s));
}

FunctionPredicate Calculator::functionPredicate() const
{
    return m_env.callPredicate();
}

bool Calculator::evaluate(const QString &text)
{
    // v = 0:10; v(v > 6): an entry for each statement, as far as the
    // first that fails.
    const QStringList statements = splitStatements(text);
    // Not from a script function the history is evaluating right now.
    if (statements.isEmpty() || m_sheet.isEvaluating())
        return false;
    int index = -1;
    for (const QString &statement : statements) {
        index = m_sheet.append(statement);
        if (!m_sheet.entries()[index].error.isEmpty())
            break;
    }
    syncHistory();
    refreshVariables();
    refreshUserFunctions();
    finish(m_sheet.entries()[index].error);
    return m_error.isEmpty();
}

void Calculator::finish(const QString &error)
{
    m_error = error;
    emit evaluated(error.isEmpty());
}

bool Calculator::edit(int row, const QString &text)
{
    if (row < 0 || row >= m_sheet.size() || m_sheet.isEvaluating())
        return false;
    const QString expression = text.trimmed();
    if (expression.isEmpty()) {
        removeEntry(row);
        return true;
    }
    m_sheet.edit(row, expression);
    syncHistory();
    refreshVariables();
    refreshUserFunctions();
    finish(m_sheet.entries()[row].error);
    return m_error.isEmpty();
}

void Calculator::removeEntry(int row)
{
    if (row < 0 || row >= m_sheet.size() || m_sheet.isEvaluating())
        return;
    m_sheet.remove(row);
    syncHistory();
    refreshVariables();
    refreshUserFunctions();
    finish({});
}

void Calculator::namesChanged(const QSet<QString> &names)
{
    m_sheet.namesChanged(names);
    syncHistory();
    refreshLists();
    finish({});
}

HistoryEntry Calculator::historyEntry(int index) const
{
    const Worksheet::Entry &sheet = m_sheet.entries()[index];
    HistoryEntry entry;
    entry.id = sheet.id;
    entry.expression = sheet.source;
    entry.error = sheet.error;
    entry.errorPosition = sheet.errorPosition;
    entry.revision = sheet.revision;
    if (sheet.error.isEmpty()) {
        entry.definition = !sheet.definition.isEmpty();
        entry.value = sheet.value;
        entry.result = entry.definition ? sheet.definition : formatValue(sheet.value);
        if (!entry.definition)
            entry.grid = formatGrid(sheet.value, m_format, ShownRows);
        // [V, D] = eig(A): every output, in the order written.
        if (sheet.values.size() > 1) {
            for (const QString &name : sheet.names) {
                const auto it = sheet.values.constFind(name);
                if (it != sheet.values.cend())
                    entry.outputs.append({name, *it, formatValue(*it), formatGrid(*it, m_format, ShownRows)});
            }
        }
    }
    QStringList replaced;
    for (const QString &name : sheet.names) {
        const int owner = m_sheet.ownerIndex(name);
        if (owner >= 0 && owner != index)
            replaced.append(u"%1 is redefined in %2"_s.arg(name, m_sheet.entries()[owner].name()));
    }
    entry.replaced = replaced.join(u", "_s);
    return entry;
}

void Calculator::syncHistory()
{
    QList<HistoryEntry> entries;
    entries.reserve(m_sheet.size());
    for (int i = 0; i < m_sheet.size(); ++i)
        entries.append(historyEntry(i));
    m_history->sync(entries);
}

QString Calculator::preview(const QString &expression) const
{
    const std::optional<Value> value = previewValue(expression);
    return value ? formatValue(*value) : QString();
}

QVariantMap Calculator::bitField(const QString &expression) const
{
    const std::optional<Value> value = expression.trimmed().isEmpty() ? std::optional(m_env.variable(u"ans"_s))
                                                                      : previewValue(expression);
    if (!value || value->isArray() || value->hasUnit())
        return {};
    const Number v = value->at(0);
    // -2^63 up to, not including, 2^64.
    Environment::Word word;
    try {
        word = Environment::toWord(v);
    } catch (const CalcError &) {
        return {};
    }
    return {{u"bits"_s, QString::number(word.bits, 2).rightJustified(64, u'0')}, {u"negative"_s, word.negative}};
}

QString Calculator::bitsText(const QString &bits, bool negative) const
{
    bool ok = false;
    const quint64 word = bits.toULongLong(&ok, 2);
    if (!ok)
        return {};
    const bool signedValue = negative && (word >> 63);
    const Number value = Environment::fromWord(word, signedValue);
    const bool based = m_format.mode == NumberFormat::Binary || m_format.mode == NumberFormat::Octal
                       || m_format.mode == NumberFormat::Hexadecimal;
    // Every 64-bit word is exact, in any base.
    if (based)
        return formatNumber(value, m_format);
    return signedValue ? QString::number(qint64(word)) : QString::number(word);
}

std::optional<Value> Calculator::previewValue(const QString &expression) const
{
    const QStringList statements = splitStatements(expression);
    if (statements.isEmpty())
        return {};
    try {
        // On a copy, so assignments inside the expression change nothing
        // yet; the ones at the start would bind, which needs no assigning.
        // What the statements before the last assign, the last one sees.
        Environment scratch = m_env;
        QHash<QString, Value> earlier;
        const FunctionPredicate base = functionPredicate();
        Value value;
        for (const QString &text : statements) {
            const Statement statement = parseStatement(text, [&earlier, &base](const QString &name) {
                return !earlier.contains(name) && base(name);
            });
            if (statement.isDefinition())
                return {};
            for (const AssignTarget &target : statement.targets) {
                if (isResultName(target.name) || target.name == u"ans"_s || Environment::isConstant(target.name)
                    || findBuiltinFunction(target.name)) {
                    return {};
                }
            }
            scratch.restoreFrames(earlier.isEmpty() ? QList<QHash<QString, Value>>() : QList{earlier});
            if (statement.isMultiple()) {
                const QList<Value> outputs = statement.outputs(scratch);
                for (qsizetype i = 0; i < statement.outputNames.size(); ++i) {
                    if (statement.outputNames[i] != u"~"_s)
                        earlier.insert(statement.outputNames[i], outputs.value(i));
                }
                value = outputs.first();
            } else {
                value = statement.value->evaluate(scratch);
                for (const AssignTarget &target : statement.targets)
                    earlier.insert(target.name, value);
            }
        }
        if (!value.isArray() && !num::isfinite(value.at(0)))
            return {};
        return value;
    } catch (const CalcError &) {
        return {};
    }
}

QString Calculator::formatValue(const Value &value) const
{
    return formatResult(value, m_format, ShownElements);
}

// One entry a unit, under its shortest name, its other names to search
// by in the description: "ft", "foot, feet · 0.3048 m".
QList<NamedEntry> Calculator::unitEntries()
{
    NumberFormat shortFormat;
    shortFormat.digits = NumberFormat::ElementDigits;
    QList<NamedEntry> entries;
    const QList<Unit> &all = ::units();
    for (qsizetype i = 0; i < all.size();) {
        qsizetype end = i + 1;
        while (end < all.size() && all[end].description == all[i].description && all[end].factor == all[i].factor)
            ++end;
        const Unit &unit = all[i];
        QStringList others;
        for (qsizetype k = i + 1; k < end; ++k)
            others.append(all[k].name);
        QString value;
        if (unit.category == CurrencyCategory && unit.name != u"EUR"_s) {
            value = hasCurrencyRates() && unit.factor != 0 ? formatNumber(unit.factor, shortFormat) + u" EUR"_s
                                                           : QString();
        } else if (unit.offset != 0) {
            value = unit.factor == 1 ? u"x + %1 K"_s.arg(formatNumber(unit.offset, shortFormat))
                                     : u"%1 x + %2 K"_s.arg(formatNumber(unit.factor, shortFormat),
                                                            formatNumber(unit.offset, shortFormat));
        } else if (unit.dimension.isNone()) {
            value = formatNumber(unit.factor, shortFormat);
        } else {
            value = formatNumber(unit.factor, shortFormat) + u' ' + unit.dimension.text();
        }
        QString description = unit.description;
        if (!others.isEmpty())
            description += u" · "_s + others.join(u", "_s);
        entries.append({unit.name, value, description, unit.category, true, u' ' + unit.name});
        i = end;
    }
    return entries;
}

QString Calculator::formatShort(const Value &value) const
{
    NumberFormat format = m_format;
    format.digits = std::min(format.digits, NumberFormat::ElementDigits);
    return formatResult(value, format, ShownElements);
}

QString Calculator::formatValue(double value) const
{
    // A double has no more than 17 digits worth showing.
    NumberFormat format = m_format;
    format.digits = std::min(format.digits, NumberFormat::ElementDigits);
    return formatNumber(Number(value), format);
}

QVariantList Calculator::completions(const QString &prefix) const
{
    QVariantList list;
    auto add = [&list](const QString &text, const QString &insert, const QString &detail) {
        list.append(QVariantMap{{u"text"_s, text}, {u"insert"_s, insert}, {u"detail"_s, detail}});
    };
    auto matches = [&prefix](const QString &name) {
        return name.startsWith(prefix, Qt::CaseInsensitive);
    };
    for (const FunctionInfo &function : builtinFunctions()) {
        if (matches(function.name))
            add(function.usage, function.name + u'(', function.description);
    }
    const auto &userFunctions = m_env.userFunctions();
    for (auto it = userFunctions.cbegin(); it != userFunctions.cend(); ++it) {
        if (matches(it.key()) && !m_sheet.owns(it.key()))
            add(u"%1(%2)"_s.arg(it.key(), it->parameters.join(u", "_s)), it.key() + u'(', it->source);
    }
    const auto &scriptFunctions = m_env.scriptFunctions();
    for (auto it = scriptFunctions.cbegin(); it != scriptFunctions.cend(); ++it) {
        if (matches(it.key()))
            add(it.key() + u"(…)"_s, it.key() + u'(', u"Defined by a script"_s);
    }
    const auto &variables = m_env.variables();
    for (auto it = variables.cbegin(); it != variables.cend(); ++it) {
        if (it.key() == u"ans"_s && matches(it.key()))
            add(it.key(), it.key(), formatShort(m_env.variable(it.key())));
        else if (matches(it.key()) && !m_sheet.owns(it.key()))
            add(it.key(), it.key(), formatShort(it.value()));
    }
    for (const QString &name : m_sheet.variableNames()) {
        const Worksheet::Entry &entry = m_sheet.entries()[m_sheet.ownerIndex(name)];
        if (matches(name))
            add(name, name, entry.error.isEmpty() ? formatShort(m_sheet.valueOf(m_sheet.ownerIndex(name), name)) : entry.error);
    }
    for (const QString &name : m_sheet.functionNames()) {
        const Worksheet::Entry &entry = m_sheet.entries()[m_sheet.ownerIndex(name)];
        if (matches(name) && entry.error.isEmpty())
            add(u"%1(%2)"_s.arg(name, entry.function.parameters.join(u", "_s)), name + u'(',
                entry.function.source);
    }
    if (matches(u"pi"_s))
        add(u"pi"_s, u"pi"_s, formatShort(num::pi()));
    if (matches(u"e"_s))
        add(u"e"_s, u"e"_s, formatShort(num::e()));
    // Units by any of their names, unless a variable hides them.
    for (const Unit &unit : ::units()) {
        if (matches(unit.name) && !m_env.hasVariable(unit.name) && !m_sheet.owns(unit.name))
            add(unit.name, unit.name, u"Unit: %1"_s.arg(unit.description));
    }
    std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(u"text"_s).toString().compare(b.toMap().value(u"text"_s).toString(),
                                                              Qt::CaseInsensitive) < 0;
    });
    // Enough to choose from; typing on narrows the rest down.
    if (list.size() > MaxCompletions)
        list.resize(MaxCompletions);
    return list;
}

// A variable an entry defines goes from every entry assigning it, which
// keep their expressions: "x = a * 2" becomes "a * 2", so the entry and
// its $n stay. A function an entry defines goes with its definitions.
void Calculator::unbindVariable(const QString &name)
{
    for (int index : m_sheet.definersOf(name)) {
        if (!m_sheet.entries()[index].definesFunction)
            m_sheet.edit(index, m_sheet.sourceWithout(index, name));
    }
}

void Calculator::unbindFunction(const QString &name)
{
    const QList<int> definers = m_sheet.definersOf(name);
    for (auto index = definers.crbegin(); index != definers.crend(); ++index) {
        if (m_sheet.entries()[*index].definesFunction)
            m_sheet.remove(*index);
    }
}

// A value written into an expression: exact, as short as that allows.
QString Calculator::numberText(const Value &value)
{
    auto text = [](const Number &x) { return num::exactText(x); };
    if (!value.isArray())
        return text(value.at(0));
    QStringList rows;
    for (qsizetype r = 0; r < value.rows(); ++r) {
        QStringList row;
        for (qsizetype c = 0; c < value.cols(); ++c)
            row.append(text(value.at(r, c)));
        rows.append(row.join(u", "_s));
    }
    return u'[' + rows.join(u"; "_s) + u']';
}

QList<std::pair<QString, Value>> Calculator::variableValues() const
{
    QList<std::pair<QString, Value>> values;
    const auto &variables = m_env.variables();
    for (auto it = variables.cbegin(); it != variables.cend(); ++it) {
        if (it.key() != u"ans"_s && !m_sheet.owns(it.key()))
            values.append({it.key(), it.value()});
    }
    for (const QString &name : m_sheet.variableNames()) {
        const Worksheet::Entry &entry = m_sheet.entries()[m_sheet.ownerIndex(name)];
        if (entry.error.isEmpty())
            values.append({name, m_sheet.valueOf(m_sheet.ownerIndex(name), name)});
    }
    return values;
}

QVariantList Calculator::sliders(const QStringList &expressions) const
{
    // The curves' own variables are no sliders.
    QSet<QString> seen = {u"x"_s, u"y"_s, u"t"_s, u"theta"_s, u"θ"_s, u"ans"_s};
    QStringList names;
    std::function<void(const QString &, int)> scan = [&](const QString &text, int depth) {
        for (const Token &token : tokenize(text, true)) {
            if (token.type != Token::Identifier || seen.contains(token.text))
                continue;
            seen.insert(token.text);
            if (const std::optional<UserFunction> function = m_env.userFunction(token.text)) {
                if (depth < 8)
                    scan(function->source, depth + 1);
                continue;
            }
            names.append(token.text);
        }
    };
    for (const QString &expression : expressions)
        scan(expression, 0);
    static const QRegularExpression number(uR"(^[-+]?(\d+\.?\d*|\.\d+)([eE][-+]?\d+)?$)"_s);
    QVariantList result;
    std::sort(names.begin(), names.end());
    for (const QString &name : std::as_const(names)) {
        const int owner = m_sheet.ownerIndex(name);
        Value value;
        if (owner >= 0) {
            if (m_sheet.isFunction(name) || !number.match(m_sheet.valueSource(owner).trimmed()).hasMatch())
                continue;
            const std::optional<Value> current = currentValue(name);
            if (!current)
                continue;
            value = *current;
        } else if (m_env.variables().contains(name)) {
            value = m_env.variables().value(name);
        } else {
            continue;
        }
        if (!value.isNumeric() || value.isArray() || value.hasUnit() || !num::isfinite(value.at(0)))
            continue;
        result.append(QVariantMap{{u"name"_s, name}, {u"value"_s, num::toDouble(value.at(0))}});
    }
    return result;
}

bool Calculator::isPlainValue(const QString &name) const
{
    const int owner = m_sheet.ownerIndex(name);
    if (owner < 0)
        return m_env.variables().contains(name) && name != u"ans"_s;
    if (m_sheet.isFunction(name))
        return false;
    static const QRegularExpression plain(uR"(^\[[-+0-9.eE,;\s]*\]$)"_s);
    return plain.match(m_sheet.valueSource(owner)).hasMatch();
}

std::optional<Value> Calculator::currentValue(const QString &name) const
{
    const int owner = m_sheet.ownerIndex(name);
    if (owner >= 0) {
        const Worksheet::Entry &entry = m_sheet.entries()[owner];
        if (entry.definesFunction || !entry.error.isEmpty())
            return std::nullopt;
        return m_sheet.valueOf(owner, name);
    }
    const auto it = m_env.variables().constFind(name);
    if (it == m_env.variables().cend())
        return std::nullopt;
    return *it;
}

// Whatever referred to the variable gets the value it had last, written
// out, so it keeps its result: entries, functions and, through
// variableRemoved, the curves. One without a value, having an error,
// leaves the references to report it.
void Calculator::forgetVariable(const QString &name)
{
    const std::optional<Value> value = currentValue(name);
    if (m_sheet.ownerIndex(name) >= 0 && !m_sheet.isFunction(name))
        unbindVariable(name);
    m_env.removeVariable(name);
    if (!value)
        return;
    const QString text = numberText(*value);
    for (int i = 0; i < m_sheet.size(); ++i) {
        const QString &source = m_sheet.entries()[i].source;
        const QString replaced = Worksheet::replaceReferences(source, name, text);
        if (replaced != source)
            m_sheet.edit(i, replaced);
    }
    const auto functions = m_env.userFunctions();
    for (auto it = functions.cbegin(); it != functions.cend(); ++it) {
        if (it->parameters.contains(name))
            continue;
        const QString body = Worksheet::replaceReferences(it->source, name, text);
        if (body == it->source)
            continue;
        try {
            m_env.defineFunction(it.key(), {it->parameters, parseExpression(body, functionPredicate()), body});
        } catch (const CalcError &) {
        }
    }
    emit variableRemoved(name, text);
}

void Calculator::removeVariable(const QString &name)
{
    if (name == u"ans"_s || isResultName(name) || m_sheet.isEvaluating())
        return;
    forgetVariable(name);
    namesChanged({name});
}

void Calculator::clearVariables()
{
    if (m_sheet.isEvaluating())
        return;
    QStringList names = m_env.variables().keys();
    names.removeAll(u"ans"_s);
    names += m_sheet.variableNames();
    names.removeDuplicates();
    for (const QString &name : std::as_const(names))
        forgetVariable(name);
    m_env.clearVariables();
    m_env.setVariable(u"ans"_s, 0);
    namesChanged(QSet<QString>(names.cbegin(), names.cend()));
}

// "name = expression": the name and the expression, or an error.
static QString splitAssignment(const QString &text, const FunctionPredicate &isFunction, QString *name,
                               QString *expression)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return u"Expected a name, = and its value"_s;
    Statement statement;
    try {
        statement = parseStatement(trimmed, isFunction);
    } catch (const CalcError &error) {
        return error.message;
    }
    if (statement.isDefinition() || statement.targets.size() != 1)
        return u"Expected a name, = and its value"_s;
    *name = statement.targets.first().name;
    *expression = trimmed.mid(trimmed.indexOf(u'=') + 1).trimmed();
    return {};
}

QString Calculator::checkVariable(const QString &text, const QString &current) const
{
    QString name;
    QString expression;
    if (const QString error = splitAssignment(text, functionPredicate(), &name, &expression); !error.isEmpty())
        return error;
    if (name == u"ans"_s || isResultName(name) || Environment::isConstant(name) || findBuiltinFunction(name))
        return u"%1 cannot be a variable"_s.arg(name);
    if (name != current) {
        if (m_env.isFunction(name))
            return u"%1 is a function"_s.arg(name);
        if (m_env.hasVariable(name))
            return u"%1 is a variable already"_s.arg(name);
    }
    const QSet<QString> uses = Worksheet::referencedNames(expression);
    if (!current.isEmpty() && name != current) {
        // A rename: the old name is gone once it is done.
        if (uses.contains(current))
            return u"%1 is the name being changed"_s.arg(current);
        if (name == u"x"_s) {
            for (const QString &curve : m_curves) {
                if (Worksheet::referencedNames(curve).contains(current))
                    return u"x is what the curves are plotted over"_s;
            }
        }
        // A parameter of the new name would take the references over.
        for (const Worksheet::Entry &entry : m_sheet.entries()) {
            if (Worksheet::parametersOf(entry.source).contains(name)
                && Worksheet::referencedNames(entry.source).contains(current)) {
                return u"%1 is a parameter of %2"_s.arg(name, entry.names.value(0));
            }
        }
        const auto &functions = m_env.userFunctions();
        for (auto it = functions.cbegin(); it != functions.cend(); ++it) {
            if (it->parameters.contains(name) && Worksheet::referencedNames(it->source).contains(current))
                return u"%1 is a parameter of %2"_s.arg(name, it.key());
        }
    } else if (!current.isEmpty() && m_sheet.ownerIndex(current) >= 0 && uses.contains(current)) {
        return u"%1 depends on itself"_s.arg(current);
    }
    try {
        Environment scratch = m_env;
        const Value value = parseExpression(expression, functionPredicate())->evaluate(scratch);
        if (!value.isArray() && num::isnan(value.at(0)))
            return u"Not a number"_s;
        if (!value.isArray() && num::isinf(value.at(0)))
            return u"Result is too large"_s;
    } catch (const CalcError &error) {
        return error.message;
    }
    return {};
}

QString Calculator::addVariable(const QString &text)
{
    if (m_sheet.isEvaluating())
        return u"The history is updating"_s;
    if (const QString error = checkVariable(text); !error.isEmpty())
        return error;
    QString name;
    QString expression;
    splitAssignment(text, functionPredicate(), &name, &expression);
    // A binding like any other, in the history.
    evaluate(u"%1 = %2"_s.arg(name, expression));
    return {};
}

QString Calculator::changeVariable(const QString &current, const QString &text)
{
    if (m_sheet.isEvaluating())
        return u"The history is updating"_s;
    if (!m_env.hasVariable(current) || current == u"ans"_s)
        return u"%1 is not a variable"_s.arg(current);
    if (const QString error = checkVariable(text, current); !error.isEmpty())
        return error;
    QString name;
    QString expression;
    splitAssignment(text, functionPredicate(), &name, &expression);
    if (name != current)
        renameVariable(current, name);
    if (expression == (m_sheet.ownerIndex(name) >= 0 ? m_sheet.valueSource(m_sheet.ownerIndex(name)) : QString())) {
        finish({});
        return {};
    }
    return setVariable(name, expression);
}

// Every entry assigning or using the variable, the functions using it
// and, through variableRenamed, the curves call it by its new name.
void Calculator::renameVariable(const QString &from, const QString &to)
{
    for (int i = 0; i < m_sheet.size(); ++i) {
        const QString &source = m_sheet.entries()[i].source;
        if (m_sheet.entries()[i].definesFunction && Worksheet::parametersOf(source).contains(from))
            continue;
        const QString renamed = Worksheet::renameVariable(source, from, to);
        if (renamed != source)
            m_sheet.edit(i, renamed);
    }
    if (m_env.variables().contains(from)) {
        const Value value = m_env.variables().value(from);
        m_env.removeVariable(from);
        m_env.setVariable(to, value);
    }
    const auto functions = m_env.userFunctions();
    for (auto it = functions.cbegin(); it != functions.cend(); ++it) {
        if (it->parameters.contains(from))
            continue;
        const QString body = Worksheet::renameVariable(it->source, from, to);
        if (body == it->source)
            continue;
        try {
            m_env.defineFunction(it.key(), {it->parameters, parseExpression(body, functionPredicate()), body});
        } catch (const CalcError &) {
        }
    }
    emit variableRenamed(from, to);
    namesChanged({from, to});
}

void Calculator::setCurveExpressions(const QStringList &expressions)
{
    if (m_curves == expressions)
        return;
    m_curves = expressions;
    refreshVariables();
}

QHash<QString, int> Calculator::referenceCounts() const
{
    QHash<QString, int> counts;
    auto count = [&counts](const QString &source) {
        for (const QString &name : Worksheet::referencedNames(source))
            ++counts[name];
    };
    for (const Worksheet::Entry &entry : m_sheet.entries())
        count(entry.source);
    const auto &functions = m_env.userFunctions();
    for (auto it = functions.cbegin(); it != functions.cend(); ++it) {
        QSet<QString> names = Worksheet::referencedNames(it->source);
        for (const QString &parameter : it->parameters)
            names.remove(parameter);
        for (const QString &name : std::as_const(names))
            ++counts[name];
    }
    // In a curve, x (or t, or x and y) is what it is plotted over, not the
    // user's variable.
    for (const QString &curve : m_curves) {
        QSet<QString> names = Worksheet::referencedNames(curve);
        for (const QString &parameter : curveShape(curve).parameters)
            names.remove(parameter);
        for (const QString &name : std::as_const(names))
            ++counts[name];
    }
    return counts;
}

void Calculator::removeUserFunction(const QString &name)
{
    if (m_sheet.isEvaluating())
        return;
    if (m_sheet.isFunction(name))
        unbindFunction(name);
    m_env.removeFunction(name);
    namesChanged({name});
}

void Calculator::clearUserFunctions()
{
    if (m_sheet.isEvaluating())
        return;
    QStringList names = m_env.userFunctions().keys();
    for (const QString &name : m_sheet.functionNames()) {
        unbindFunction(name);
        names.append(name);
    }
    m_env.clearFunctions();
    namesChanged(QSet<QString>(names.cbegin(), names.cend()));
}

QString Calculator::setVariable(const QString &name, const QString &text)
{
    const QString expression = text.trimmed();
    if (m_sheet.isEvaluating())
        return u"The history is updating"_s;
    if (expression.isEmpty())
        return u"Expected a value"_s;
    if (name == u"ans"_s || isResultName(name) || Environment::isConstant(name) || findBuiltinFunction(name))
        return u"%1 cannot be changed"_s.arg(name);
    if (m_sheet.isFunction(name) || (m_sheet.ownerIndex(name) < 0 && m_env.isFunction(name)))
        return u"%1 is a function"_s.arg(name);

    // What the expression gives now, on a copy: an error changes nothing,
    // not even for a moment.
    Value value;
    try {
        Environment scratch = m_env;
        value = parseExpression(expression, functionPredicate())->evaluate(scratch);
    } catch (const CalcError &error) {
        return error.message;
    }
    if (!value.isArray() && num::isnan(value.at(0)))
        return u"Not a number"_s;
    if (!value.isArray() && num::isinf(value.at(0)))
        return u"Result is too large"_s;

    const int owner = m_sheet.ownerIndex(name);
    if (owner >= 0) {
        // Bound: the entry defining it changes, and what depends on it
        // follows. One assigning more names lets go of this one, which a
        // new entry defines.
        // What only shows once bound, a loop, takes the change back.
        const QString before = m_sheet.entries()[owner].source;
        const QString assignment = u"%1 = %2"_s.arg(name, expression);
        QString error;
        if (m_sheet.entries()[owner].names.size() == 1) {
            m_sheet.edit(owner, assignment);
            error = m_sheet.entries()[owner].error;
            if (!error.isEmpty())
                m_sheet.edit(owner, before);
        } else {
            m_sheet.edit(owner, m_sheet.sourceWithout(owner, name));
            const int added = m_sheet.append(assignment);
            error = m_sheet.entries()[added].error;
            if (!error.isEmpty()) {
                m_sheet.remove(added);
                m_sheet.edit(owner, before);
            }
        }
        syncHistory();
        refreshLists();
        if (!error.isEmpty())
            return error;
        finish({});
        return {};
    }

    // The environment's own takes the value the expression has now.
    m_env.setVariable(name, value);
    namesChanged({name});
    return {};
}

// The entries go; what they defined stays, as plain values and functions
// with nothing left to bind them.
void Calculator::clearHistory()
{
    if (m_sheet.isEvaluating())
        return;
    const Value answer = m_env.variable(u"ans"_s);
    for (const QString &name : m_sheet.variableNames()) {
        const Worksheet::Entry &entry = m_sheet.entries()[m_sheet.ownerIndex(name)];
        if (entry.error.isEmpty())
            m_env.setVariable(name, m_sheet.valueOf(m_sheet.ownerIndex(name), name));
    }
    QList<std::pair<QString, UserFunction>> functions;
    for (const QString &name : m_sheet.functionNames()) {
        const Worksheet::Entry &entry = m_sheet.entries()[m_sheet.ownerIndex(name)];
        if (entry.error.isEmpty())
            functions.append({name, entry.function});
    }
    m_sheet.clear();
    m_env.setVariable(u"ans"_s, answer);
    for (const auto &[name, function] : std::as_const(functions)) {
        m_env.removeVariable(name);
        try {
            m_env.defineFunction(name, function);
        } catch (const CalcError &) {
        }
    }
    syncHistory();
    refreshLists();
    finish({});
}

void Calculator::refreshLists()
{
    refreshVariables();
    refreshUserFunctions();
    refreshFunctions();
}

void Calculator::refreshVariables()
{
    QList<NamedEntry> entries;
    const auto &variables = m_env.variables();
    QStringList names = variables.keys();
    names.removeAll(u"ans"_s);
    for (const QString &name : m_sheet.variableNames()) {
        if (!names.contains(name))
            names.append(name);
    }
    std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    const QHash<QString, int> references = referenceCounts();
    entries.append({u"ans"_s, formatShort(m_env.variable(u"ans"_s)), u"The last result"_s, QString(), true, u"ans"_s});
    entries.append({u"pi"_s, formatShort(num::pi()), u"Archimedes' constant"_s, QString(), true, u"pi"_s});
    entries.append({u"e"_s, formatShort(num::e()), u"Euler's number"_s, QString(), true, u"e"_s});
    for (const QString &name : std::as_const(names)) {
        const int owner = m_sheet.ownerIndex(name);
        const int used = references.value(name);
        const QString usedBy = used == 0 ? QString()
            : used == 1                  ? u"Used in one place"_s
                                         : u"Used in %1 places"_s.arg(used);
        if (owner < 0) {
            entries.append({name, formatShort(variables.value(name)), usedBy, QString(), false, name,
                            numberText(variables.value(name)), used});
            continue;
        }
        // Bound by an entry: editing it changes that entry.
        const Worksheet::Entry &entry = m_sheet.entries()[owner];
        const QString definedBy = u"Defined by %1"_s.arg(entry.name());
        entries.append({name, entry.error.isEmpty() ? formatShort(m_sheet.valueOf(owner, name)) : entry.error,
                        usedBy.isEmpty() ? definedBy : u"%1, %2"_s.arg(definedBy, usedBy.toLower()), QString(),
                        false, name, m_sheet.valueSource(owner), used});
    }
    m_variables->setEntries(entries);
}

void Calculator::refreshUserFunctions()
{
    QList<NamedEntry> entries;
    const auto &functions = m_env.userFunctions();
    QStringList names = functions.keys();
    for (const QString &name : m_sheet.functionNames()) {
        if (!names.contains(name) && m_sheet.entries()[m_sheet.ownerIndex(name)].error.isEmpty())
            names.append(name);
    }
    std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    for (const QString &name : std::as_const(names)) {
        const int owner = m_sheet.ownerIndex(name);
        if (owner >= 0 && !m_sheet.isFunction(name))
            continue; // a variable now, which hides the function
        const UserFunction &function = owner >= 0 ? m_sheet.entries()[owner].function : functions[name];
        entries.append({name, u"%1(%2)"_s.arg(name, function.parameters.join(u", "_s)),
                        owner >= 0 ? u"%1, defined by %2"_s.arg(function.source, m_sheet.entries()[owner].name())
                                   : function.source,
                        QString(), false, name + u'('});
    }
    m_userFunctions->setEntries(entries);
}

void Calculator::refreshFunctions()
{
    QList<NamedEntry> entries;
    for (const FunctionInfo &function : builtinFunctions())
        entries.append({function.name, function.usage, function.description, function.category, true,
                        function.name + u'('});
    const auto &scriptFunctions = m_env.scriptFunctions();
    QStringList names = scriptFunctions.keys();
    names.sort(Qt::CaseInsensitive);
    for (const QString &name : std::as_const(names)) {
        const int arity = scriptFunctions[name].arity;
        QStringList parameters;
        for (int i = 0; i < arity; ++i)
            parameters.append(u"x%1"_s.arg(i + 1));
        entries.append({name, u"%1(%2)"_s.arg(name, arity < 0 ? u"..."_s : parameters.join(u", "_s)),
                        u"Defined by a script"_s, u"Script"_s, false, name + u'('});
    }
    m_functions->setEntries(entries);
}

void Calculator::setSessionFile(const QString &file)
{
    if (m_sessionFile == file)
        return;
    m_sessionFile = file;
    emit sessionFileChanged();
}

void Calculator::newSession()
{
    if (m_sheet.isEvaluating())
        return;
    m_sheet.clear();
    m_env.clearVariables();
    m_env.setVariable(u"ans"_s, 0);
    m_env.clearFunctions();
    syncHistory();
    setSessionFile({});
    refreshVariables();
    refreshUserFunctions();
    finish({});
}

// Version 2: the history is what defines its variables and functions and
// is evaluated again on loading; "variables" and "functions" hold only
// the ones no entry defines, which scripts set or a cleared history left.
// Results are saved for other programs to read.
namespace {

// A vector as an array of its numbers, any other array as an array of
// its rows.
// A number a double holds exactly as a JSON number, as sessions always
// had them; any other as its digits in a string.
QJsonValue numberJson(const Number &x)
{
    const double d = num::toDouble(x);
    if (num::isfinite(x) && Number(d) == x)
        return d;
    return num::exactText(x);
}

Number numberFromJson(const QJsonValue &json)
{
    Number x;
    if (json.isString() && num::fromText(json.toString(), x))
        return x;
    return num::fromDouble(json.toDouble());
}

QJsonValue toJson(const Value &value)
{
    // Text, dates and cells as objects that say what they are.
    if (value.isText())
        return QJsonObject{{u"text"_s, value.text()}};
    if (value.isDate())
        return QJsonObject{{u"date"_s, num::exactText(value.seconds())}, {u"shown"_s, dateText(value.seconds())}};
    if (value.isCell()) {
        QJsonArray items;
        for (const Value &item : value.cells())
            items.append(toJson(item));
        return QJsonObject{{u"cell"_s, items}, {u"rows"_s, value.rows()}};
    }
    if (!value.isArray())
        return numberJson(value.at(0));
    QJsonArray rows;
    for (qsizetype r = 0; r < value.rows(); ++r) {
        QJsonArray row;
        for (qsizetype c = 0; c < value.cols(); ++c)
            row.append(numberJson(value.at(r, c)));
        if (value.rows() == 1)
            return row;
        rows.append(row);
    }
    return rows;
}

Value fromJson(const QJsonValue &json)
{
    if (json.isObject()) {
        const QJsonObject object = json.toObject();
        if (object.contains(u"text"_s))
            return Value::text(object.value(u"text"_s).toString());
        if (object.contains(u"date"_s))
            return Value::date(numberFromJson(object.value(u"date"_s)));
        QList<Value> items;
        for (const QJsonValue &item : object.value(u"cell"_s).toArray())
            items.append(fromJson(item));
        const qsizetype rows = std::max(1, object.value(u"rows"_s).toInt(1));
        return items.size() % rows == 0 ? Value::cell(items, rows, items.size() / rows) : Value::cell(items);
    }
    if (!json.isArray())
        return numberFromJson(json);
    const QJsonArray array = json.toArray();
    if (array.isEmpty() || !array.first().isArray()) {
        QList<Number> elements;
        for (const QJsonValue &element : array)
            elements.append(numberFromJson(element));
        return Value::vector(elements);
    }
    const qsizetype cols = array.first().toArray().size();
    QList<Number> elements(array.size() * cols, 0);
    for (qsizetype r = 0; r < array.size(); ++r) {
        const QJsonArray row = array[r].toArray();
        for (qsizetype c = 0; c < cols; ++c)
            elements[c * array.size() + r] = numberFromJson(row.at(c));
    }
    return Value::matrix(array.size(), cols, elements);
}

} // namespace

QString Calculator::sessionJson() const
{
    QJsonObject variables;
    const auto &vars = m_env.variables();
    for (auto it = vars.cbegin(); it != vars.cend(); ++it) {
        if (it.key() == u"ans"_s || !m_sheet.owns(it.key()))
            variables.insert(it.key(), toJson(it.value()));
    }

    QJsonArray functions;
    const auto &funcs = m_env.userFunctions();
    for (auto it = funcs.cbegin(); it != funcs.cend(); ++it) {
        if (m_sheet.owns(it.key()))
            continue;
        functions.append(QJsonObject{
            {u"name"_s, it.key()},
            {u"parameters"_s, QJsonArray::fromStringList(it->parameters)},
            {u"body"_s, it->source},
        });
    }

    QJsonArray history;
    for (const HistoryEntry &entry : m_history->entries()) {
        QJsonObject object{{u"id"_s, entry.id}, {u"expression"_s, entry.expression}};
        if (!entry.error.isEmpty()) {
            object.insert(u"error"_s, entry.error);
            object.insert(u"errorPosition"_s, entry.errorPosition);
        } else if (entry.definition) {
            object.insert(u"definition"_s, entry.result);
        } else {
            object.insert(u"value"_s, toJson(entry.value));
        }
        history.append(object);
    }

    const QJsonObject session{
        {u"version"_s, 2},
        {u"variables"_s, variables},
        {u"functions"_s, functions},
        {u"history"_s, history},
    };
    return QString::fromUtf8(QJsonDocument(session).toJson());
}

bool Calculator::loadSessionJson(const QString &json)
{
    if (m_sheet.isEvaluating())
        return false;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (!document.isObject())
        return false;
    const QJsonObject session = document.object();

    m_sheet.clear();
    m_env.clearVariables();
    m_env.setVariable(u"ans"_s, 0);
    m_env.clearFunctions();
    const QJsonObject variables = session.value(u"variables"_s).toObject();
    for (auto it = variables.begin(); it != variables.end(); ++it)
        m_env.setVariable(it.key(), fromJson(it.value()));

    const QJsonArray functions = session.value(u"functions"_s).toArray();
    for (const QJsonValue &value : functions) {
        const QJsonObject object = value.toObject();
        const QString name = object.value(u"name"_s).toString();
        QStringList parameters;
        for (const QJsonValue &parameter : object.value(u"parameters"_s).toArray())
            parameters.append(parameter.toString());
        const QString body = object.value(u"body"_s).toString();
        try {
            m_env.defineFunction(name, {parameters, parseExpression(body, functionPredicate()), body});
        } catch (const CalcError &) {
            // A function that no longer parses is left out.
        }
    }

    QList<std::pair<int, QString>> entries;
    for (const QJsonValue &value : session.value(u"history"_s).toArray()) {
        const QJsonObject object = value.toObject();
        entries.append({object.value(u"id"_s).toInt(0), object.value(u"expression"_s).toString()});
    }
    m_sheet.load(entries);
    // Version 1 saved the variables and functions the history defined as
    // well; the entries define them now.
    for (const QString &name : m_sheet.variableNames() + m_sheet.functionNames()) {
        m_env.removeVariable(name);
        m_env.removeFunction(name);
    }
    syncHistory();
    refreshVariables();
    refreshUserFunctions();
    finish({});
    return true;
}

bool Calculator::saveSession(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    file.write(sessionJson().toUtf8());
    if (!file.commit())
        return false;
    setSessionFile(path);
    return true;
}

bool Calculator::loadSession(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    if (!loadSessionJson(QString::fromUtf8(file.readAll())))
        return false;
    setSessionFile(path);
    return true;
}

QString Calculator::stateFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + u"/session.json"_s;
}

bool Calculator::saveState() const
{
    const QString path = stateFile();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    file.write(sessionJson().toUtf8());
    return file.commit();
}

bool Calculator::restoreState()
{
    QFile file(stateFile());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    return loadSessionJson(QString::fromUtf8(file.readAll()));
}
