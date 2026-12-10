#pragma once

#include "Axes.h"

#include <QJSValue>
#include <QList>
#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

// What a script plotted, the way MATLAB keeps a figure: axes in a grid,
// one by default, more with subplot(), each with its series; a title over
// them all; the colormap scattered markers take their colors from.
// Scripts change it with plot(), bar(), title() and the rest, which act
// on the current axes, and the Script tab's graph shows it. A command
// that would fail leaves everything as it was.
class Figure : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Comes from ScriptEngine")
    Q_PROPERTY(QList<Axes *> axes READ axes NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    // sgtitle's, over all the axes.
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString colormap READ colormap NOTIFY changed)

public:
    explicit Figure(QObject *parent = nullptr);

    QList<Axes *> axes() const { return m_axes; }
    int count() const { return int(m_axes.size()); }
    QString title() const { return m_title; }
    QString colormap() const { return m_colormap; }
    // The axes commands act on, made when there are none: gca.
    Axes *current();

    // The commands behind the script functions. Each returns what is
    // wrong with its arguments, or nothing.
    // plot(y), plot(x, y), plot(x, y, spec, x2, y2, ...), then name-value
    // pairs; `kind` is "", "semilogx", "semilogy", "loglog", "stairs" or
    // "polar", which take the same.
    Q_INVOKABLE QString plot(const QVariantList &args, const QString &kind = {});
    // fplot(f, [a b], spec, name-value pairs...): f an expression in x or
    // a JavaScript function, or a list of them.
    Q_INVOKABLE QString fplot(const QJSValue &args);
    // scatter(x, y, size, color, marker, "filled", name-value pairs...)
    Q_INVOKABLE QString scatter(const QVariantList &args);
    // bar(y), bar(x, y, width, "grouped" or "stacked", color, ...); rows
    // of y are groups, its columns series. `horizontal` for barh.
    Q_INVOKABLE QString bar(const QVariantList &args, bool horizontal = false);
    // histogram(data, bins or edges, name-value pairs...): a map with
    // error, values and edges.
    Q_INVOKABLE QVariantMap histogram(const QVariantList &args);
    // stem(y), stem(x, y, spec, "filled", ...)
    Q_INVOKABLE QString stem(const QVariantList &args);
    // area(y), area(x, y): rows of y are points, columns stacked series.
    Q_INVOKABLE QString area(const QVariantList &args);
    // subplot(rows, columns, index or indices)
    Q_INVOKABLE QString subplot(const QVariantList &args);
    // plot3(x, y, z, spec, ...) and scatter3(x, y, z, sz, c, ...): lines
    // and markers in three dimensions.
    Q_INVOKABLE QString plot3(const QVariantList &args);
    Q_INVOKABLE QString scatter3(const QVariantList &args);
    // surf(Z), surf(X, Y, Z, C, ...) and mesh: a surface over a grid.
    Q_INVOKABLE QString surface(const QVariantList &args, bool mesh = false);
    // view(az, el), view(2), view(3); viewAngles() the view's.
    Q_INVOKABLE QString setView(const QVariantList &args);
    Q_INVOKABLE QVariantList viewAngles();
    Q_INVOKABLE QString setShading(const QString &mode);
    // imagesc(C), imagesc(x, y, C, clims): the values as an image, with
    // the colormap spanning them.
    Q_INVOKABLE QString imagesc(const QVariantList &args);
    // heatmap(C), heatmap(xvalues, yvalues, C, ...): an image of labelled
    // cells, each showing its value, with a colorbar.
    Q_INVOKABLE QString heatmap(const QVariantList &args);
    // contour(Z), contour(X, Y, Z, levels, spec, ...); contourf filled.
    Q_INVOKABLE QString contour(const QVariantList &args, bool filled = false);
    Q_INVOKABLE QString setColorbar(const QVariantList &args);
    // clim([low, high]) or "auto"; colorLimits() the range in use.
    Q_INVOKABLE QString setColorLimits(const QVariant &value);
    Q_INVOKABLE QVariantList colorLimits();
    // xticks and yticks (axis 0 and 1): values, or "auto"; their labels.
    Q_INVOKABLE QString setTicks(int axis, const QVariant &value);
    Q_INVOKABLE QString setTickLabels(int axis, const QVariant &value);
    Q_INVOKABLE QVariantList ticks(int axis);
    // "title", "xlabel", "ylabel" or "sgtitle".
    Q_INVOKABLE QString setText(const QString &which, const QString &text);
    Q_INVOKABLE QString setLegend(const QVariantList &args);
    Q_INVOKABLE QString setGrid(const QVariantList &args);
    Q_INVOKABLE QString setHold(const QVariantList &args);
    Q_INVOKABLE QString setAxis(const QVariantList &args);
    // xlim (axis 0), ylim (axis 1) or rlim (axis 2): [min max] or "auto".
    Q_INVOKABLE QString setLimits(int axis, const QVariant &value);
    Q_INVOKABLE QString setColormap(const QString &name);
    // No axes, no title, the default colormap: what figure() and clf() do,
    // and each run.
    Q_INVOKABLE void clear();

    // calc.plot: one more curve on the current axes, whatever hold says.
    void addCurve(const QString &expression, const QString &color);

signals:
    void changed();

private:
    // scatter, and scatter3 with the markers' z.
    QString scatterWith(const QVariantList &args, const QList<double> *zs);

    QList<Axes *> m_axes;
    Axes *m_current = nullptr;
    QString m_title;
    QString m_colormap = QStringLiteral("viridis");
};
