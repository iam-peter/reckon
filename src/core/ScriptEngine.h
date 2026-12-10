#pragma once

#include "Figure.h"

#include <QJSEngine>
#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class Calculator;
class ScriptApi;

// Runs JavaScript against the calculator. Scripts see a `calc` object
// (see ScriptApi), `print`, whose output collects in `output`, and
// MATLAB's plotting functions, plot(), fplot(), title() and the rest,
// which draw into `figure`.
class ScriptEngine : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Comes from Calculator")
    Q_PROPERTY(QString output READ output NOTIFY outputChanged)
    // What the last run plotted; each run starts with an empty one.
    Q_PROPERTY(Figure *figure READ figure CONSTANT)

public:
    explicit ScriptEngine(Calculator *calculator);

    QString output() const { return m_output; }
    Figure *figure() const { return m_figure; }

    // Runs the code; false when it threw, with the error in the output.
    Q_INVOKABLE bool run(const QString &code, const QString &fileName = {});
    Q_INVOKABLE void clearOutput();

    void print(const QString &text);

signals:
    void outputChanged();

private:
    // The plotting functions, again before each run in case the last
    // one assigned over them.
    void definePlotting();

    Calculator *m_calculator;
    QJSEngine m_engine;
    ScriptApi *m_api;
    Figure *m_figure;
    QString m_output;
};

// The `calc` object of scripts.
class ScriptApi : public QObject
{
    Q_OBJECT
    // Numbers, or vectors as arrays.
    Q_PROPERTY(QJSValue ans READ ans)

public:
    ScriptApi(Calculator *calculator, ScriptEngine *engine, QJSEngine *js);

    QJSValue ans() const;

    // Evaluates an expression as the calculator would, without touching
    // the history; a calculator error becomes a JavaScript error.
    Q_INVOKABLE QJSValue eval(const QString &expression);
    // Like eval, but into the history, as if typed.
    Q_INVOKABLE bool run(const QString &expression);
    Q_INVOKABLE QJSValue get(const QString &name);
    Q_INVOKABLE void set(const QString &name, const QJSValue &value);
    Q_INVOKABLE bool has(const QString &name);
    // Makes `name(...)` in expressions call the JavaScript function, with
    // as many arguments as it declares; a function declaring none, such
    // as one with rest parameters, takes any number. `arity` overrides
    // that, -1 for any number.
    Q_INVOKABLE void define(const QString &name, const QJSValue &function, int arity = -2);
    Q_INVOKABLE void undefine(const QString &name);
    Q_INVOKABLE QString format(const QJSValue &value);
    Q_INVOKABLE QVariantList history();
    Q_INVOKABLE void plot(const QString &expression, const QString &color = {});
    Q_INVOKABLE void clearPlots();
    Q_INVOKABLE void print(const QString &text);

private:
    // Throws a JavaScript error, and says so, while the history updates.
    bool busy(const QString &what);

    Calculator *m_calculator;
    ScriptEngine *m_engine;
    QJSEngine *m_js;
};
