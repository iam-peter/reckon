#include "ScriptEngine.h"

#include "Calculator.h"

#include <QDateTime>

#include <cmath>

using namespace Qt::StringLiterals;

namespace {

// A number, a vector as an array, any other array as an array of rows.
QJSValue toScript(QJSEngine *js, const Value &value)
{
    // Text as a string, a date as a Date, a cell as an array of its values.
    if (value.isText())
        return QJSValue(value.text());
    if (value.isDate())
        return js->toScriptValue(QDateTime::fromMSecsSinceEpoch(qint64(num::toDouble(value.seconds() * 1000))));
    if (value.isCell()) {
        QJSValue items = js->newArray(uint(value.size()));
        for (qsizetype i = 0; i < value.size(); ++i)
            items.setProperty(quint32(i), toScript(js, value.cellAt(i)));
        return items;
    }
    if (!value.isArray())
        return QJSValue(num::toDouble(value.at(0)));
    auto row = [&](qsizetype r) {
        QJSValue array = js->newArray(uint(value.cols()));
        for (qsizetype c = 0; c < value.cols(); ++c)
            array.setProperty(quint32(c), num::toDouble(value.at(r, c)));
        return array;
    };
    if (value.rows() == 1)
        return row(0);
    QJSValue rows = js->newArray(uint(value.rows()));
    for (qsizetype r = 0; r < value.rows(); ++r)
        rows.setProperty(quint32(r), row(r));
    return rows;
}

QVariant toVariant(const Value &value)
{
    if (value.isText())
        return value.text();
    if (value.isDate())
        return QDateTime::fromMSecsSinceEpoch(qint64(num::toDouble(value.seconds() * 1000)));
    if (value.isCell()) {
        QVariantList items;
        for (const Value &item : value.cells())
            items.append(toVariant(item));
        return items;
    }
    if (!value.isArray())
        return num::toDouble(value.at(0));
    QVariantList rows;
    for (qsizetype r = 0; r < value.rows(); ++r) {
        QVariantList row;
        for (qsizetype c = 0; c < value.cols(); ++c)
            row.append(num::toDouble(value.at(r, c)));
        rows.append(QVariant(row));
    }
    return value.rows() == 1 ? rows.value(0) : QVariant(rows);
}

// A number, an array of numbers as a vector, an array of such arrays,
// all as long, as a matrix of those rows.
Value fromScript(const QJSValue &value)
{
    auto numbers = [](const QJSValue &array) {
        const int length = array.property(u"length"_s).toInt();
        QList<Number> elements;
        elements.reserve(length);
        for (int i = 0; i < length; ++i) {
            const QJSValue element = array.property(quint32(i));
            if (!element.isNumber())
                throw CalcError{u"A vector holds numbers only"_s};
            elements.append(num::fromDouble(element.toNumber()));
        }
        return elements;
    };
    if (value.isString())
        return Value::text(value.toString());
    if (value.isDate())
        return Value::date(num::fromDouble(value.toNumber()) / 1000);
    if (value.isArray()) {
        const int length = value.property(u"length"_s).toInt();
        // Anything but numbers in it makes a cell.
        bool numeric = true;
        for (int i = 0; i < length && numeric; ++i) {
            const QJSValue element = value.property(quint32(i));
            numeric = element.isNumber() || element.isBool() || element.isArray();
            if (element.isArray()) {
                const int inner = element.property(u"length"_s).toInt();
                for (int k = 0; k < inner && numeric; ++k)
                    numeric = element.property(quint32(k)).isNumber() || element.property(quint32(k)).isBool();
            }
        }
        if (!numeric) {
            QList<Value> items;
            for (int i = 0; i < length; ++i)
                items.append(fromScript(value.property(quint32(i))));
            return Value::cell(items);
        }
        if (length == 0 || !value.property(0).isArray())
            return Value::vector(numbers(value));
        QList<QList<Number>> rows;
        for (int r = 0; r < length; ++r) {
            const QJSValue row = value.property(quint32(r));
            if (!row.isArray())
                throw CalcError{u"A matrix is an array of rows, each an array of numbers"_s};
            rows.append(numbers(row));
            if (rows.last().size() != rows.first().size())
                throw CalcError{u"The rows of a matrix need as many numbers"_s};
        }
        const qsizetype cols = rows.first().size();
        QList<Number> elements(length * cols, 0);
        for (qsizetype r = 0; r < length; ++r)
            for (qsizetype c = 0; c < cols; ++c)
                elements[c * length + r] = rows[r][c];
        return Value::matrix(length, cols, std::move(elements));
    }
    if (!value.isNumber() && !value.isBool())
        throw CalcError{u"Expected a number, text, a date or an array"_s};
    return num::fromDouble(value.toNumber());
}

const QString PlottingFile = u"reckon-plotting.js"_s;

// MATLAB's plotting functions over the figure. Typed arrays become plain
// ones and a command's complaint becomes an error at the script's line.
const QString Plotting = uR"js((function (g, f) {
    const data = a => a.map(v => ArrayBuffer.isView(v) ? Array.from(v) : v)
    const check = e => { if (e) throw new Error(e) }
    const text = v => Array.isArray(v) ? v.map(String).join("\n") : String(v ?? "")
    g.plot = (...a) => check(f.plot(data(a), ""))
    g.semilogx = (...a) => check(f.plot(data(a), "semilogx"))
    g.semilogy = (...a) => check(f.plot(data(a), "semilogy"))
    g.loglog = (...a) => check(f.plot(data(a), "loglog"))
    // A function fplot samples says what it threw, whatever it was, and
    // keeps its name for the legend.
    const guard = fn => {
        if (typeof fn !== "function")
            return fn
        const guarded = x => { try { return fn(x) } catch (e) { return {thrown: String(e)} } }
        guarded.label = fn.name || ""
        return guarded
    }
    g.fplot = (fn, ...a) => check(f.fplot([Array.isArray(fn) ? fn.map(guard) : guard(fn), ...a]))
    g.title = t => check(f.setText("title", text(t)))
    g.xlabel = t => check(f.setText("xlabel", text(t)))
    g.ylabel = t => check(f.setText("ylabel", text(t)))
    g.scatter = (...a) => check(f.scatter(data(a)))
    g.bar = (...a) => check(f.bar(data(a), false))
    g.barh = (...a) => check(f.bar(data(a), true))
    g.histogram = (...a) => {
        const r = f.histogram(data(a))
        check(r.error)
        return {Values: r.values, BinEdges: r.edges, NumBins: r.values.length}
    }
    g.stem = (...a) => check(f.stem(data(a)))
    g.stairs = (...a) => check(f.plot(data(a), "stairs"))
    g.area = (...a) => check(f.area(data(a)))
    g.polarplot = (...a) => check(f.plot(data(a), "polar"))
    g.subplot = (...a) => check(f.subplot(data(a)))
    g.sgtitle = t => check(f.setText("sgtitle", text(t)))
    g.rlim = v => check(f.setLimits(2, data([v])[0]))
    g.colormap = name => check(f.setColormap(String(name)))
    g.imagesc = (...a) => check(f.imagesc(data(a)))
    g.heatmap = (...a) => check(f.heatmap(data(a)))
    g.contour = (...a) => check(f.contour(data(a), false))
    g.contourf = (...a) => check(f.contour(data(a), true))
    // fcontour samples a function of x and y on a 71 by 71 grid.
    g.fcontour = (fn, ...a) => {
        if (typeof fn !== "function")
            throw new Error("fcontour needs a function of x and y, such as fcontour((x, y) => x * x - y * y)")
        let r = [-5, 5, -5, 5]
        if (Array.isArray(a[0]) || ArrayBuffer.isView(a[0])) {
            const v = Array.from(a.shift())
            r = v.length === 2 ? [v[0], v[1], v[0], v[1]] : v
            if (r.length !== 4 || !(r[0] < r[1]) || !(r[2] < r[3]))
                throw new Error("fcontour's interval is [xmin, xmax, ymin, ymax] or [min, max]")
        }
        let fill = false
        const rest = []
        for (let i = 0; i < a.length; ++i) {
            if (typeof a[i] === "string" && a[i].toLowerCase() === "fill" && i + 1 < a.length) {
                fill = a[i + 1] === true || String(a[i + 1]).toLowerCase() === "on"
                ++i
            } else {
                rest.push(a[i])
            }
        }
        const x = g.linspace(r[0], r[1], 71)
        const y = g.linspace(r[2], r[3], 71)
        const z = y.map(yv => x.map(xv => {
            const v = fn(xv, yv)
            return typeof v === "number" ? v : NaN
        }))
        check(f.contour(data([x, y, z, ...rest]), fill))
    }
    g.colorbar = (...a) => check(f.setColorbar(a))
    g.clim = g.caxis = (...a) => a.length === 0 ? f.colorLimits() : check(f.setColorLimits(data(a)[0]))
    g.xticks = (...a) => a.length === 0 ? f.ticks(0) : check(f.setTicks(0, data(a)[0]))
    g.yticks = (...a) => a.length === 0 ? f.ticks(1) : check(f.setTicks(1, data(a)[0]))
    g.xticklabels = v => check(f.setTickLabels(0, data([v])[0]))
    g.yticklabels = v => check(f.setTickLabels(1, data([v])[0]))
    // [X, Y] = meshgrid(x, y): x along each row, y down each column.
    g.meshgrid = (x, y = x) => {
        x = Array.from(x)
        y = Array.from(y)
        return [y.map(() => x.slice()), y.map(v => x.map(() => v))]
    }
    // MATLAB's sample of a few peaks and a valley, on an n by n grid from
    // -3 to 3, or at the points of X and Y.
    const peak = (x, y) => 3 * (1 - x) ** 2 * Math.exp(-x * x - (y + 1) ** 2)
        - 10 * (x / 5 - x ** 3 - y ** 5) * Math.exp(-x * x - y * y)
        - Math.exp(-((x + 1) ** 2) - y * y) / 3
    g.peaks = (n = 49, Y) => {
        if (Array.isArray(n))
            return n.map((row, i) => row.map((x, j) => peak(x, Y[i][j])))
        const v = g.linspace(-3, 3, n)
        return v.map(y => v.map(x => peak(x, y)))
    }
    g.plot3 = (...a) => check(f.plot3(data(a)))
    g.scatter3 = (...a) => check(f.scatter3(data(a)))
    g.surf = (...a) => check(f.surface(data(a), false))
    g.mesh = (...a) => check(f.surface(data(a), true))
    // fsurf and fmesh sample a function of x and y on a 35 by 35 grid.
    const sampled = (name, mesh) => (fn, ...a) => {
        if (typeof fn !== "function")
            throw new Error(name + " needs a function of x and y, such as " + name + "((x, y) => x * x - y * y)")
        let r = [-5, 5, -5, 5]
        if (Array.isArray(a[0]) || ArrayBuffer.isView(a[0])) {
            const v = Array.from(a.shift())
            r = v.length === 2 ? [v[0], v[1], v[0], v[1]] : v
            if (r.length !== 4 || !(r[0] < r[1]) || !(r[2] < r[3]))
                throw new Error(name + "'s interval is [xmin, xmax, ymin, ymax] or [min, max]")
        }
        const x = g.linspace(r[0], r[1], 35)
        const y = g.linspace(r[2], r[3], 35)
        const z = y.map(yv => x.map(xv => {
            const v = fn(xv, yv)
            return typeof v === "number" ? v : NaN
        }))
        check(f.surface(data([x, y, z, ...a]), mesh))
    }
    g.fsurf = sampled("fsurf", false)
    g.fmesh = sampled("fmesh", true)
    g.view = (...a) => a.length === 0 ? f.viewAngles() : check(f.setView(data(a)))
    g.zlabel = t => check(f.setText("zlabel", text(t)))
    g.zlim = v => check(f.setLimits(3, data([v])[0]))
    g.shading = mode => check(f.setShading(String(mode)))
    g.legend = (...a) => check(f.setLegend([].concat(...a)))
    g.grid = (...a) => check(f.setGrid(a))
    g.hold = (...a) => check(f.setHold(a))
    g.axis = (...a) => check(f.setAxis(data(a)))
    g.xlim = v => check(f.setLimits(0, data([v])[0]))
    g.ylim = v => check(f.setLimits(1, data([v])[0]))
    g.figure = () => f.clear()
    g.clf = () => f.clear()
    g.linspace = (a, b, n = 100) => {
        n = Math.floor(n)
        if (n < 1)
            return []
        if (n === 1)
            return [b]
        return Array.from({length: n}, (_, i) => i === n - 1 ? b : a + (b - a) * i / (n - 1))
    }
    g.logspace = (a, b, n = 50) => g.linspace(a, b, n).map(v => 10 ** v)
})(this, __figure))js"_s;

} // namespace

ScriptEngine::ScriptEngine(Calculator *calculator)
    : QObject(calculator)
    , m_calculator(calculator)
    , m_api(new ScriptApi(calculator, this, &m_engine))
    , m_figure(new Figure(this))
{
    m_engine.installExtensions(QJSEngine::ConsoleExtension);
    QJSValue api = m_engine.newQObject(m_api);
    QJSEngine::setObjectOwnership(m_api, QJSEngine::CppOwnership);
    m_engine.globalObject().setProperty(u"calc"_s, api);
    m_engine.evaluate(u"function print(...args) { calc.print(args.map(String).join(' ')) }"_s);
    QJSValue figure = m_engine.newQObject(m_figure);
    QJSEngine::setObjectOwnership(m_figure, QJSEngine::CppOwnership);
    m_engine.globalObject().setProperty(u"__figure"_s, figure);
    definePlotting();
}

void ScriptEngine::definePlotting()
{
    m_engine.evaluate(Plotting, PlottingFile);
}

bool ScriptEngine::run(const QString &code, const QString &fileName)
{
    m_figure->clear();
    definePlotting();
    const QJSValue result = m_engine.evaluate(code, fileName);
    m_calculator->refreshLists();
    if (result.isError()) {
        QString line = result.property(u"lineNumber"_s).toString();
        // An error the plotting functions threw belongs to the line that
        // called them: the first frame of the stack outside them.
        if (result.property(u"fileName"_s).toString().endsWith(PlottingFile)) {
            const QStringList frames = result.property(u"stack"_s).toString().split(u'\n');
            for (const QString &frame : frames) {
                if (frame.contains(PlottingFile))
                    continue;
                const qsizetype colon = frame.lastIndexOf(u':');
                if (colon >= 0)
                    line = frame.mid(colon + 1);
                break;
            }
        }
        print(u"Error on line %1: %2"_s.arg(line, result.toString()));
        return false;
    }
    if (!result.isUndefined())
        print(result.toString());
    return true;
}

void ScriptEngine::clearOutput()
{
    if (m_output.isEmpty())
        return;
    m_output.clear();
    emit outputChanged();
}

void ScriptEngine::print(const QString &text)
{
    m_output += text + u'\n';
    emit outputChanged();
}

ScriptApi::ScriptApi(Calculator *calculator, ScriptEngine *engine, QJSEngine *js)
    : QObject(engine)
    , m_calculator(calculator)
    , m_engine(engine)
    , m_js(js)
{
}

QJSValue ScriptApi::ans() const
{
    return toScript(m_js, m_calculator->environment().variable(u"ans"_s));
}

QJSValue ScriptApi::eval(const QString &expression)
{
    try {
        Environment &env = m_calculator->environment();
        const ExprPtr expr = parseExpression(expression, env.callPredicate());
        const QHash<QString, Value> before = env.variables();
        const Value value = expr->evaluate(env);
        // Assignments inside: the entries reading those names follow.
        if (env.variables() != before) {
            QSet<QString> changed;
            for (auto it = env.variables().cbegin(); it != env.variables().cend(); ++it) {
                if (!before.contains(it.key()) || before.value(it.key()) != it.value())
                    changed.insert(it.key());
            }
            m_calculator->namesChanged(changed);
        }
        return toScript(m_js, value);
    } catch (const CalcError &error) {
        m_js->throwError(error.message);
        return QJSValue(std::nan(""));
    }
}

bool ScriptApi::run(const QString &expression)
{
    if (busy(u"calc.run"_s))
        return false;
    return m_calculator->evaluate(expression);
}

// A script function the history calls while it updates may read but not
// change anything, or the update would chase its own tail.
bool ScriptApi::busy(const QString &what)
{
    if (!m_calculator->worksheet().isEvaluating())
        return false;
    m_js->throwError(u"%1 cannot change anything while the history updates"_s.arg(what));
    return true;
}

QJSValue ScriptApi::get(const QString &name)
{
    try {
        return toScript(m_js, m_calculator->environment().variable(name));
    } catch (const CalcError &error) {
        m_js->throwError(error.message);
        return QJSValue(std::nan(""));
    }
}

void ScriptApi::set(const QString &name, const QJSValue &value)
{
    if (busy(u"calc.set"_s))
        return;
    try {
        m_calculator->environment().assign(name, fromScript(value));
        m_calculator->namesChanged({name});
    } catch (const CalcError &error) {
        m_js->throwError(error.message);
    }
}

bool ScriptApi::has(const QString &name)
{
    return m_calculator->environment().hasVariable(name);
}

void ScriptApi::define(const QString &name, const QJSValue &function, int arity)
{
    if (!function.isCallable()) {
        m_js->throwError(u"calc.define needs a function"_s);
        return;
    }
    if (busy(u"calc.define"_s))
        return;
    if (name.isEmpty() || !name[0].isLetter() || m_calculator->environment().isBuiltinFunction(name)) {
        m_js->throwError(u"Cannot define %1"_s.arg(name));
        return;
    }
    if (const int owner = m_calculator->worksheet().ownerIndex(name); owner >= 0) {
        m_js->throwError(u"%1 is defined by %2"_s.arg(name, m_calculator->worksheet().entries()[owner].name()));
        return;
    }
    ScriptFunction script;
    if (arity >= -1) {
        script.arity = arity;
    } else {
        // length leaves rest parameters out, so (...args) => looks like a
        // function of none: those take any number.
        const int length = function.property(u"length"_s).toInt();
        script.arity = length == 0 ? -1 : length;
    }
    script.call = [function, name](const QList<Number> &arguments) mutable {
        QJSValueList values;
        for (const Number &argument : arguments)
            values.append(num::toDouble(argument));
        const QJSValue result = function.call(values);
        if (result.isError())
            throw CalcError{u"%1: %2"_s.arg(name, result.toString())};
        if (!result.isNumber())
            throw CalcError{u"%1 did not return a number"_s.arg(name)};
        return num::fromDouble(result.toNumber());
    };
    m_calculator->environment().defineScriptFunction(name, script);
    m_calculator->namesChanged({name});
}

void ScriptApi::undefine(const QString &name)
{
    if (busy(u"calc.undefine"_s))
        return;
    m_calculator->environment().removeScriptFunction(name);
    m_calculator->namesChanged({name});
}

QString ScriptApi::format(const QJSValue &value)
{
    try {
        return m_calculator->formatValue(fromScript(value));
    } catch (const CalcError &error) {
        m_js->throwError(error.message);
        return {};
    }
}

QVariantList ScriptApi::history()
{
    QVariantList list;
    for (const HistoryEntry &entry : m_calculator->history()->entries()) {
        list.append(QVariantMap{
            {u"name"_s, u'$' + QString::number(entry.id)},
            {u"expression"_s, entry.expression},
            {u"value"_s, toVariant(entry.value)},
            {u"result"_s, entry.result},
            {u"error"_s, entry.error},
        });
    }
    return list;
}

void ScriptApi::plot(const QString &expression, const QString &color)
{
    m_engine->figure()->addCurve(expression, color);
}

void ScriptApi::clearPlots()
{
    m_engine->figure()->clear();
}

void ScriptApi::print(const QString &text)
{
    m_engine->print(text);
}
