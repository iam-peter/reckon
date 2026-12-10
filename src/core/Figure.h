#pragma once

#include <QJSValue>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <limits>

// What a script plotted, the way MATLAB keeps a figure: series, each a
// curve of an expression in x or a line through data, with its style,
// and the axes around them: title, labels, legend, grid, log scales,
// limits and whether the next plot replaces or adds (hold). Scripts
// change it with plot(), fplot(), title() and the rest, the Script tab's
// graph shows it. Changes that would fail leave it as it was.
class Figure : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Comes from ScriptEngine")
    Q_PROPERTY(int count READ count NOTIFY changed)
    // The series without their data, as maps of label, expression, isData,
    // color (empty for the next of the palette), lineStyle, lineWidth,
    // marker, markerSize, markerEdge, markerFace and inLegend.
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString xLabel READ xLabel NOTIFY changed)
    Q_PROPERTY(QString yLabel READ yLabel NOTIFY changed)
    Q_PROPERTY(bool legend READ legend NOTIFY changed)
    // 1 on, 0 off, -1 when the script left it to the application.
    Q_PROPERTY(int grid READ grid NOTIFY changed)
    Q_PROPERTY(bool hold READ hold NOTIFY changed)
    Q_PROPERTY(bool xLog READ xLog NOTIFY changed)
    Q_PROPERTY(bool yLog READ yLog NOTIFY changed)
    // xmin, xmax, ymin, ymax; NaN where the view fits the data.
    Q_PROPERTY(QVariantList limits READ limitList NOTIFY changed)
    Q_PROPERTY(bool equal READ equal NOTIFY changed)
    Q_PROPERTY(bool tight READ tight NOTIFY changed)
    // Whether the view fits the data, rather than the standard view of
    // calc.plot's curves.
    Q_PROPERTY(bool fitted READ fitted NOTIFY changed)

public:
    static constexpr double Auto = std::numeric_limits<double>::quiet_NaN();

    struct Series
    {
        // A curve y = f(x) sampled as it is drawn, or data drawn as given.
        QString expression;
        QList<QPointF> points;
        bool isData = false;
        // fplot's interval; NaN for none.
        double from = Auto;
        double to = Auto;
        QString color;
        // "-", "--", ":", "-." or "none"
        QString lineStyle = QStringLiteral("-");
        // In points, as MATLAB has them.
        double lineWidth = 1.5;
        // One of o + * . x s d ^ v < > p h, or empty.
        QString marker;
        double markerSize = 6;
        // Empty: the line's color; "none" for no fill.
        QString markerEdge;
        QString markerFace = QStringLiteral("none");
        QString label;
        bool inLegend = true;
        // calc.plot's curves keep the standard view.
        bool fitted = true;
    };

    explicit Figure(QObject *parent = nullptr);

    const QList<Series> &series() const { return m_series; }
    int count() const { return int(m_series.size()); }
    QVariantList entries() const;
    QString title() const { return m_title; }
    QString xLabel() const { return m_xLabel; }
    QString yLabel() const { return m_yLabel; }
    bool legend() const { return m_legend; }
    int grid() const { return m_grid; }
    bool hold() const { return m_hold; }
    bool xLog() const { return m_xLog; }
    bool yLog() const { return m_yLog; }
    const QList<double> &limits() const { return m_limits; }
    QVariantList limitList() const;
    bool equal() const { return m_equal; }
    bool tight() const { return m_tight; }
    bool fitted() const;
    // The label a series shows in the legend.
    QString labelOf(int index) const;

    // The commands behind the script functions. Each returns what is
    // wrong with its arguments, or nothing.
    // plot(y), plot(x, y), plot(x, y, spec, x2, y2, ...), then name-value
    // pairs; `kind` is "", "semilogx", "semilogy" or "loglog".
    Q_INVOKABLE QString plot(const QVariantList &args, const QString &kind = {});
    // fplot(f, [a b], spec, name-value pairs...): f an expression in x or
    // a JavaScript function, or a list of them.
    Q_INVOKABLE QString fplot(const QJSValue &args);
    // "title", "xlabel" or "ylabel".
    Q_INVOKABLE QString setText(const QString &which, const QString &text);
    Q_INVOKABLE QString setLegend(const QVariantList &args);
    Q_INVOKABLE QString setGrid(const QVariantList &args);
    Q_INVOKABLE QString setHold(const QVariantList &args);
    Q_INVOKABLE QString setAxis(const QVariantList &args);
    // xlim (axis 0) or ylim (axis 1): [min max] or "auto".
    Q_INVOKABLE QString setLimits(int axis, const QVariant &value);
    // Empty, with hold off: what figure() and clf() do, and each run.
    Q_INVOKABLE void clear();

    // calc.plot: one more curve, whatever hold says.
    void addCurve(const QString &expression, const QString &color);

signals:
    void changed();

private:
    // Before a plot: everything goes unless hold is on.
    void replace();
    void resetAxes();
    QString add(QList<Series> added, const QString &kind);

    QList<Series> m_series;
    QString m_title;
    QString m_xLabel;
    QString m_yLabel;
    bool m_legend = false;
    int m_grid = -1;
    bool m_hold = false;
    bool m_xLog = false;
    bool m_yLog = false;
    QList<double> m_limits{Auto, Auto, Auto, Auto};
    bool m_equal = false;
    bool m_tight = false;
};
