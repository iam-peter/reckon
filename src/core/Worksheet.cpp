#include "Worksheet.h"

#include "Functions.h"
#include "Lexer.h"

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

// Entries reading entries further down the history nest their
// evaluation; this many deep is far beyond any real history and still
// well within a 1 MB stack.
constexpr int MaxNesting = 128;

// What an update compares to tell whether an entry's result changed.
QString resultKey(const Worksheet::Entry &entry)
{
    if (!entry.error.isEmpty())
        return u'!' + entry.error;
    if (!entry.definition.isEmpty())
        return entry.definition;
    return entry.value.source();
}

} // namespace

Worksheet::Worksheet(Environment *env)
    : m_env(env)
{
    m_env->setScope(this);
}

Worksheet::~Worksheet()
{
    if (m_env->scope() == this)
        m_env->setScope(nullptr);
}

void Worksheet::analyze(Entry &entry, int index) const
{
    analyzeSource(entry, [this, index](const QString &name) {
        const int before = definerBefore(name, index);
        if (before >= 0)
            return !m_entries[before].definesFunction;
        return m_env->variables().contains(name);
    });
}

int Worksheet::definerBefore(const QString &name, int index) const
{
    for (int k = std::min(index, size()) - 1; k >= 0; --k) {
        if (m_entries[k].names.contains(name))
            return k;
    }
    return -1;
}

void Worksheet::analyzeSource(Entry &entry, const std::function<bool(const QString &)> &isVariableBefore)
{
    entry.names.clear();
    entry.definesFunction = false;
    entry.indexed = false;
    QList<Token> tokens;
    try {
        tokens = tokenize(entry.source);
    } catch (const CalcError &) {
        return;
    }
    auto type = [&tokens](int i) { return tokens[qMin(i, int(tokens.size()) - 1)].type; };
    // for, while, if … end: the names assigned in it, k = and v(k) =, in
    // order.
    const int count = int(tokens.size());
    if (count > 2 && type(0) == Token::Identifier
        && (tokens[0].text == u"for"_s || tokens[0].text == u"while"_s || tokens[0].text == u"if"_s)
        && tokens[count - 2].type == Token::Identifier && tokens[count - 2].text == u"end"_s) {
        int depth = 0;
        bool start = true;
        for (int i = 0; type(i) != Token::End; ++i) {
            const Token::Type t = type(i);
            const bool here = start && depth == 0;
            start = false;
            if (t == Token::LeftParen || t == Token::LeftBracket || t == Token::LeftBrace)
                ++depth;
            else if (t == Token::RightParen || t == Token::RightBracket || t == Token::RightBrace)
                depth = std::max(0, depth - 1);
            if (depth == 0 && (t == Token::Comma || t == Token::Semicolon))
                start = true;
            if (t == Token::Identifier && (tokens[i].text == u"for"_s || tokens[i].text == u"else"_s))
                start = true;
            if (!here || t != Token::Identifier || isBlockWord(tokens[i].text))
                continue;
            bool assigns = type(i + 1) == Token::Assign;
            if (type(i + 1) == Token::LeftParen) {
                int inner = 0;
                for (int k = i + 1; type(k) != Token::End; ++k) {
                    if (type(k) == Token::LeftParen || type(k) == Token::LeftBracket)
                        ++inner;
                    else if (type(k) == Token::RightParen || type(k) == Token::RightBracket)
                        --inner;
                    if (inner == 0) {
                        assigns = type(k + 1) == Token::Assign;
                        break;
                    }
                }
            }
            if (assigns && !entry.names.contains(tokens[i].text))
                entry.names.append(tokens[i].text);
        }
        return;
    }
    // [a, ~, b] =
    if (type(0) == Token::LeftBracket) {
        QStringList names;
        int i = 1;
        while (type(i) == Token::Identifier || (type(i) == Token::Operator && tokens[i].text == u"~"_s)) {
            if (type(i) == Token::Identifier)
                names.append(tokens[i].text);
            ++i;
            if (type(i) == Token::Comma)
                ++i;
        }
        if (i > 1 && type(i) == Token::RightBracket && type(i + 1) == Token::Assign) {
            entry.names = names;
            return;
        }
    }
    // f(a, b) = defines f; v(2) = and v(k) = for a variable v assign to it.
    if (type(0) == Token::Identifier && type(1) == Token::LeftParen) {
        int i = 2;
        while (type(i) == Token::Identifier) {
            ++i;
            if (type(i) != Token::Comma)
                break;
            ++i;
        }
        if (i > 2 && type(i) == Token::RightParen && type(i + 1) == Token::Assign
            && !(isVariableBefore && isVariableBefore(tokens[0].text))) {
            entry.names = {tokens[0].text};
            entry.definesFunction = true;
            return;
        }
        int depth = 0;
        for (int k = 1; type(k) != Token::End; ++k) {
            if (type(k) == Token::LeftParen || type(k) == Token::LeftBracket)
                ++depth;
            else if (type(k) == Token::RightParen || type(k) == Token::RightBracket)
                --depth;
            if (depth == 0) {
                if (type(k + 1) == Token::Assign) {
                    entry.names = {tokens[0].text};
                    entry.indexed = true;
                }
                return;
            }
        }
    }
    // a = b = ...
    for (int i = 0; type(i) == Token::Identifier && type(i + 1) == Token::Assign; i += 2)
        entry.names.append(tokens[i].text);
}

bool Worksheet::canBind(const QString &name)
{
    return !isResultName(name) && name != u"ans"_s && !Environment::isConstant(name)
        && !findBuiltinFunction(name);
}

void Worksheet::reindex()
{
    m_indexOfId.clear();
    for (int i = 0; i < size(); ++i)
        m_indexOfId.insert(m_entries[i].id, i);
}

QHash<QString, int> Worksheet::ownerIds() const
{
    QHash<QString, int> ids;
    for (auto it = m_owners.cbegin(); it != m_owners.cend(); ++it)
        ids.insert(it.key(), m_entries[it.value()].id);
    return ids;
}

QSet<QString> Worksheet::rebind(const QHash<QString, int> &before)
{
    reindex();
    m_owners.clear();
    for (int i = 0; i < size(); ++i) {
        for (const QString &name : std::as_const(m_entries[i].names)) {
            if (canBind(name))
                m_owners.insert(name, i); // later entries win
        }
    }
    const QHash<QString, int> after = ownerIds();
    QSet<QString> changed;
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        if (after.value(it.key(), -1) != it.value())
            changed.insert(it.key());
    }
    for (auto it = after.cbegin(); it != after.cend(); ++it) {
        if (before.value(it.key(), -1) != it.value())
            changed.insert(it.key());
    }
    return changed;
}

QSet<QString> Worksheet::outputs(const Entry &entry) const
{
    QSet<QString> names(entry.names.cbegin(), entry.names.cend());
    names.insert(entry.name());
    return names;
}

QString Worksheet::label(int index) const
{
    const Entry &entry = m_entries[index];
    for (const QString &name : entry.names) {
        if (m_owners.value(name, -1) == index)
            return name;
    }
    return entry.name();
}

int Worksheet::append(const QString &source)
{
    const QHash<QString, int> before = ownerIds();
    Entry entry;
    entry.id = m_nextId++;
    entry.source = source;
    analyze(entry, size());
    m_entries.push_back(entry);
    const int index = size() - 1;
    update(rebind(before), {index}, index);
    return index;
}

void Worksheet::edit(int index, const QString &source)
{
    if (index < 0 || index >= size())
        return;
    const QHash<QString, int> before = ownerIds();
    Entry &entry = m_entries[index];
    QSet<QString> changed(entry.names.cbegin(), entry.names.cend());
    entry.source = source;
    analyze(entry, index);
    changed.unite(rebind(before));
    update(changed, {index}, index);
}

void Worksheet::remove(int index)
{
    if (index < 0 || index >= size())
        return;
    const QHash<QString, int> before = ownerIds();
    QSet<QString> changed = outputs(m_entries[index]);
    m_entries.erase(m_entries.begin() + index);
    changed.unite(rebind(before));
    update(changed, {});
}

void Worksheet::clear()
{
    m_entries.clear();
    m_owners.clear();
    m_indexOfId.clear();
    m_nextId = 1;
}

void Worksheet::load(const QList<std::pair<int, QString>> &entries)
{
    clear();
    for (const auto &[id, source] : entries) {
        Entry entry;
        entry.id = id > 0 && !m_indexOfId.contains(id) ? id : m_nextId;
        entry.source = source;
        analyze(entry, size());
        m_entries.push_back(entry);
        m_indexOfId.insert(entry.id, size() - 1);
        m_nextId = qMax(m_nextId, entry.id + 1);
    }
    rebind({});
    for (int i = 0; i < size(); ++i) {
        if (m_entries[i].state == Entry::State::Dirty)
            evaluate(i);
    }
}

void Worksheet::namesChanged(const QSet<QString> &names)
{
    update(names, {});
}

void Worksheet::update(QSet<QString> changed, QSet<int> dirty, int fresh)
{
    for (int index : std::as_const(dirty))
        changed.unite(outputs(m_entries[index]));
    // Whatever read a changed name changes too, and so on.
    for (bool grew = true; grew;) {
        grew = false;
        for (int i = 0; i < size(); ++i) {
            if (!dirty.contains(i) && m_entries[i].dependencies.intersects(changed)) {
                dirty.insert(i);
                changed.unite(outputs(m_entries[i]));
                grew = true;
            }
        }
    }
    QHash<int, QString> before;
    for (int index : std::as_const(dirty)) {
        m_entries[index].state = Entry::State::Dirty;
        before.insert(index, resultKey(m_entries[index]));
    }
    // In order, so an entry usually finds what it reads evaluated already.
    for (int i = 0; i < size(); ++i) {
        if (m_entries[i].state == Entry::State::Dirty)
            evaluate(i);
    }
    for (int index : std::as_const(dirty)) {
        if (index != fresh && resultKey(m_entries[index]) != before.value(index))
            ++m_entries[index].revision;
    }
}

void Worksheet::checkTargets(const Statement &statement, int index) const
{
    Q_UNUSED(index)
    for (const AssignTarget &target : statement.targets) {
        // Bound here, or by a later entry that replaced this one.
        if (m_owners.contains(target.name))
            continue;
        if (Environment::isConstant(target.name))
            throw CalcError{u"%1 is a constant"_s.arg(target.name), target.position};
        if (findBuiltinFunction(target.name))
            throw CalcError{u"%1 is a function"_s.arg(target.name), target.position};
        throw CalcError{u"%1 cannot be assigned"_s.arg(target.name), target.position};
    }
}

void Worksheet::evaluate(int index)
{
    Entry &entry = m_entries[index];
    entry.state = Entry::State::Evaluating;
    entry.dependencies.clear();
    entry.loopMessage.clear();
    m_stack.append(index);
    // A call that asked for this entry's value keeps its parameters to
    // itself.
    QList<QHash<QString, Value>> frames = m_env->takeFrames();
    try {
        // What the entry defines is settled: v(k) = assigns to v or
        // defines v as the analysis found.
        const FunctionPredicate base = m_env->callPredicate();
        const QString defined = entry.names.value(0);
        const bool indexed = entry.indexed;
        const bool definition = entry.definesFunction;
        const FunctionPredicate predicate = [base, defined, indexed, definition](const QString &name) {
            if (name == defined && (indexed || definition))
                return definition;
            return base(name);
        };
        const Statement statement = parseStatement(entry.source, predicate);
        entry.values.clear();
        if (statement.indexed) {
            // The variable as the entries before this one left it: v(2) = 5
            // after v = [1, 2, 3] changes that v.
            const QString &name = statement.targets.first().name;
            Value previous = Value::matrix(0, 0, {});
            const int before = definerBefore(name, index);
            if (before >= 0) {
                note(m_entries[before].name());
                ensureEvaluated(before, statement.targets.first().position);
                if (m_entries[before].definesFunction)
                    throw CalcError{u"%1 is a function"_s.arg(name), statement.targets.first().position};
                if (!m_entries[before].error.isEmpty())
                    throw CalcError{u"%1 has an error"_s.arg(name), statement.targets.first().position};
                previous = valueOf(before, name);
            } else if (m_env->variables().contains(name)) {
                previous = m_env->variables().value(name);
            }
            m_env->restoreFrames({{{name, previous}}});
        }
        if (statement.block) {
            // The names it assigns start as the entries before it left
            // them: s = 0, then for k = 1:3, s = s + k; end.
            QHash<QString, Value> frame;
            for (const AssignTarget &target : statement.targets) {
                const int before = definerBefore(target.name, index);
                if (before >= 0) {
                    note(m_entries[before].name());
                    ensureEvaluated(before, target.position);
                    if (m_entries[before].definesFunction)
                        throw CalcError{u"%1 is a function"_s.arg(target.name), target.position};
                    if (!m_entries[before].error.isEmpty())
                        throw CalcError{u"%1 has an error"_s.arg(target.name), target.position};
                    frame.insert(target.name, valueOf(before, target.name));
                } else if (m_env->variables().contains(target.name)) {
                    frame.insert(target.name, m_env->variables().value(target.name));
                }
            }
            m_env->restoreFrames({frame});
        }
        if (statement.isDefinition()) {
            const QString &name = statement.functionName;
            if (!m_owners.contains(name)) {
                if (Environment::isConstant(name))
                    throw CalcError{u"%1 is a constant"_s.arg(name), 0};
                throw CalcError{u"%1 is a built-in function"_s.arg(name), 0};
            }
            entry.function = {statement.parameters, statement.expr, statement.bodySource};
            entry.definition = u"%1(%2) = %3"_s.arg(name, statement.parameters.join(u", "_s), statement.bodySource);
            entry.value = 0;
        } else {
            checkTargets(statement, index);
            Value value;
            if (statement.isMultiple()) {
                const QList<Value> outputs = statement.outputs(*m_env);
                for (qsizetype i = 0; i < statement.outputNames.size(); ++i) {
                    if (statement.outputNames[i] != u"~"_s)
                        entry.values.insert(statement.outputNames[i], outputs.value(i));
                }
                value = outputs.first();
            } else {
                value = statement.value->evaluate(*m_env);
            }
            // A vector may have NaN and Inf among its elements, as 1 ./ x
            // has at 0.
            if (!value.isArray() && num::isnan(value.at(0)))
                throw CalcError{u"Not a number"_s};
            if (!value.isArray() && num::isinf(value.at(0)))
                throw CalcError{u"Result is too large"_s};
            entry.value = value;
            entry.definition.clear();
            entry.function = {};
        }
        entry.error.clear();
        entry.errorPosition = -1;
    } catch (const CalcError &error) {
        entry.error = error.message;
        entry.errorPosition = error.position;
        entry.definition.clear();
        entry.function = {};
        entry.values.clear();
    }
    m_env->restoreFrames(std::move(frames));
    m_stack.removeLast();
    // In a loop, every entry in it says so rather than that the next one
    // has an error.
    if (!entry.loopMessage.isEmpty())
        entry.error = entry.loopMessage;
    entry.state = Entry::State::Clean;
}

void Worksheet::ensureEvaluated(int index, int position)
{
    const Entry &entry = m_entries[index];
    if (entry.state == Entry::State::Clean)
        return;
    if (entry.state == Entry::State::Dirty) {
        if (m_stack.size() >= MaxNesting)
            throw CalcError{u"Entries depend on each other too deeply"_s, position};
        evaluate(index);
        return;
    }
    // Being evaluated already, further up: the names depend on each other.
    const int from = int(m_stack.indexOf(index));
    QStringList path;
    for (int k = from; k < m_stack.size(); ++k)
        path.append(label(m_stack[k]));
    const QString message = path.size() == 1
        ? u"%1 depends on itself"_s.arg(path.first())
        : u"Binding loop: %1"_s.arg((path + QStringList{path.first()}).join(u" → "_s));
    for (int k = from; k < m_stack.size(); ++k)
        m_entries[m_stack[k]].loopMessage = message;
    throw CalcError{message, position};
}

// `ans`: the nearest result above the entry asking, skipping function
// definitions and errors, or above the end of the history when no entry
// asks. Variable assignments are results.
Value Worksheet::answer(int position)
{
    const int start = m_stack.isEmpty() ? size() - 1 : m_stack.last() - 1;
    for (int k = start; k >= 0; --k) {
        note(m_entries[k].name());
        if (m_entries[k].definesFunction)
            continue;
        ensureEvaluated(k, position);
        if (m_entries[k].error.isEmpty())
            return m_entries[k].value;
    }
    return m_env->variables().value(u"ans"_s, Value(0));
}

void Worksheet::note(const QString &name)
{
    if (!m_stack.isEmpty())
        m_entries[m_stack.last()].dependencies.insert(name);
}

bool Worksheet::owns(const QString &name) const
{
    if (name == u"ans"_s)
        return !m_entries.empty();
    return isResultName(name) || m_owners.contains(name);
}

bool Worksheet::isVariable(const QString &name) const
{
    if (name == u"ans"_s || isResultName(name))
        return true;
    const int index = m_owners.value(name, -1);
    return index >= 0 && !m_entries[index].definesFunction;
}

bool Worksheet::isFunction(const QString &name) const
{
    const int index = m_owners.value(name, -1);
    return index >= 0 && m_entries[index].definesFunction;
}

Value Worksheet::variable(const QString &name, int position)
{
    if (name == u"ans"_s)
        return answer(position);
    int index = -1;
    if (isResultName(name)) {
        index = indexOfId(name.mid(1).toInt());
        if (index < 0)
            throw CalcError{u"There is no %1"_s.arg(name), position};
        if (m_entries[index].definesFunction)
            throw CalcError{u"%1 defines a function"_s.arg(name), position};
    } else {
        index = m_owners.value(name, -1);
        if (index < 0)
            throw CalcError{u"Unknown variable %1"_s.arg(name), position};
    }
    ensureEvaluated(index, position);
    const Entry &entry = m_entries[index];
    if (!entry.error.isEmpty())
        throw CalcError{u"%1 has an error"_s.arg(name), position};
    return isResultName(name) ? entry.value : valueOf(index, name);
}

Value Worksheet::valueOf(int index, const QString &name) const
{
    const Entry &entry = m_entries[index];
    return entry.values.value(name, entry.value);
}

const UserFunction &Worksheet::function(const QString &name, int position)
{
    const int index = m_owners.value(name, -1);
    if (index < 0)
        throw CalcError{u"Unknown function %1"_s.arg(name), position};
    ensureEvaluated(index, position);
    const Entry &entry = m_entries[index];
    if (!entry.error.isEmpty())
        throw CalcError{u"%1 has an error"_s.arg(name), position};
    return entry.function;
}

QString Worksheet::owner(const QString &name) const
{
    if (name == u"ans"_s)
        return u"the history"_s;
    if (isResultName(name))
        return name;
    const int index = m_owners.value(name, -1);
    return index >= 0 ? m_entries[index].name() : QString();
}

namespace {

// The leading `name =` pairs of a source: for each, the name and where it
// starts and where what follows its `=` starts.
struct Assignment
{
    QString name;
    int start = 0;
    int end = 0;
};

QList<Assignment> leadingAssignments(const QString &source)
{
    QList<Token> tokens;
    try {
        tokens = tokenize(source);
    } catch (const CalcError &) {
        return {};
    }
    QList<Assignment> list;
    for (int i = 0; i + 2 < tokens.size() && tokens[i].type == Token::Identifier
                    && tokens[i + 1].type == Token::Assign;
         i += 2) {
        list.append({tokens[i].text, tokens[i].position, tokens[i + 2].position});
    }
    return list;
}

} // namespace

namespace {

// The identifier tokens of a source that refer to something.
QList<Token> referenceTokens(const QString &source)
{
    QList<Token> tokens;
    try {
        tokens = tokenize(source);
    } catch (const CalcError &) {
        return {};
    }
    auto type = [&tokens](qsizetype i) { return tokens[qMin(i, tokens.size() - 1)].type; };
    qsizetype i = 0;
    QStringList parameters;
    // f(a, b) = body: the body, without a and b.
    if (type(0) == Token::Identifier && type(1) == Token::LeftParen) {
        qsizetype k = 2;
        QStringList names;
        while (type(k) == Token::Identifier) {
            names.append(tokens[k].text);
            ++k;
            if (type(k) != Token::Comma)
                break;
            ++k;
        }
        if (k > 2 && type(k) == Token::RightParen && type(k + 1) == Token::Assign) {
            i = k + 2;
            parameters = names;
        }
    }
    // a = b = expr: the expression.
    if (i == 0) {
        while (type(i) == Token::Identifier && type(i + 1) == Token::Assign)
            i += 2;
    }
    QList<Token> references;
    for (; i < tokens.size(); ++i) {
        if (tokens[i].type == Token::Identifier && !parameters.contains(tokens[i].text))
            references.append(tokens[i]);
    }
    return references;
}

bool isWordChar(QChar c)
{
    return c.isLetterOrNumber() || c == u'_' || c == u'.' || c == u'$';
}

// Whether a number between `before` and `after`, the nearest characters
// that are not spaces, would run into them: 2x, x y, x(2) and (1)x are a
// multiplication only while the name stays a name.
bool runsInto(QChar before, QChar after)
{
    return isWordChar(before) || before == u')' || isWordChar(after) || after == u'(';
}

} // namespace

QSet<QString> Worksheet::referencedNames(const QString &source)
{
    QSet<QString> names;
    for (const Token &token : referenceTokens(source))
        names.insert(token.text);
    return names;
}

QString Worksheet::replaceReferences(const QString &source, const QString &name, const QString &text)
{
    QString result = source;
    const QList<Token> tokens = referenceTokens(source);
    for (auto token = tokens.crbegin(); token != tokens.crend(); ++token) {
        if (token->text != name)
            continue;
        const int start = token->position;
        const int end = start + token->length;
        int previous = start - 1;
        while (previous >= 0 && result[previous].isSpace())
            --previous;
        int next = end;
        while (next < result.size() && result[next].isSpace())
            ++next;
        // 2x would become 25 and x y two numbers in a row: those get (5),
        // and so does a negative number, which ^ and ! would take apart.
        // An array in brackets is whole as it is: [1, 2](2) picks from it
        // and 2[1, 2] multiplies it.
        const bool parenthesize = !text.startsWith(u'[') && (text.startsWith(u'-')
            || runsInto(previous >= 0 ? result[previous] : QChar(u' '),
                        next < result.size() ? result[next] : QChar(u' ')));
        result.replace(start, end - start, parenthesize ? u'(' + text + u')' : text);
    }
    return result;
}

QString Worksheet::renameVariable(const QString &source, const QString &from, const QString &to)
{
    QList<std::pair<int, int>> spans; // position, length
    for (const Assignment &assignment : leadingAssignments(source)) {
        if (assignment.name == from)
            spans.append({assignment.start, int(from.size())});
    }
    for (const Token &token : referenceTokens(source)) {
        if (token.text == from)
            spans.append({token.position, token.length});
    }
    std::sort(spans.begin(), spans.end());
    QString result = source;
    for (auto span = spans.crbegin(); span != spans.crend(); ++span)
        result.replace(span->first, span->second, to);
    return result;
}

QStringList Worksheet::parametersOf(const QString &source)
{
    Entry entry;
    entry.source = source;
    analyzeSource(entry, {});
    if (!entry.definesFunction)
        return {};
    try {
        return parseStatement(source).parameters;
    } catch (const CalcError &) {
        return {};
    }
}

QString Worksheet::valueSource(int index) const
{
    const QString &source = m_entries[index].source;
    const QList<Assignment> assignments = leadingAssignments(source);
    return assignments.isEmpty() ? source : source.mid(assignments.last().end).trimmed();
}

QString Worksheet::sourceWithout(int index, const QString &name) const
{
    const QString &source = m_entries[index].source;
    for (const Assignment &assignment : leadingAssignments(source)) {
        if (assignment.name == name)
            return (source.left(assignment.start) + source.mid(assignment.end)).trimmed();
    }
    return source;
}

QList<int> Worksheet::definersOf(const QString &name) const
{
    QList<int> list;
    for (int i = 0; i < size(); ++i) {
        if (m_entries[i].names.contains(name))
            list.append(i);
    }
    return list;
}

QStringList Worksheet::variableNames() const
{
    QStringList names;
    for (auto it = m_owners.cbegin(); it != m_owners.cend(); ++it) {
        if (!m_entries[it.value()].definesFunction)
            names.append(it.key());
    }
    return names;
}

QStringList Worksheet::functionNames() const
{
    QStringList names;
    for (auto it = m_owners.cbegin(); it != m_owners.cend(); ++it) {
        if (m_entries[it.value()].definesFunction)
            names.append(it.key());
    }
    return names;
}
