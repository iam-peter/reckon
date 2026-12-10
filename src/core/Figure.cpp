#include "Figure.h"

#include <QColor>

#include <cmath>
#include <optional>

using namespace Qt::StringLiterals;

namespace {

// fplot's interval when none is given, and the number of points a
// JavaScript function is sampled at.
constexpr double DefaultFrom = -5;
constexpr double DefaultTo = 5;
constexpr int FunctionSamples = 501;

bool isNumber(const QVariant &value)
{
    switch (value.typeId()) {
    case QMetaType::Double:
    case QMetaType::Float:
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
        return true;
    default:
        return false;
    }
}

bool isList(const QVariant &value)
{
    return value.typeId() == QMetaType::QVariantList;
}

bool isText(const QVariant &value)
{
    return value.typeId() == QMetaType::QString;
}

// A number, an array of numbers, or an array of such arrays: the rows
// of a matrix, each a series.
bool isData(const QVariant &value)
{
    return isNumber(value) || isList(value);
}

bool isMatrix(const QVariant &value)
{
    if (!isList(value))
        return false;
    const QVariantList list = value.toList();
    return !list.isEmpty() && isList(list.first());
}

// Numbers, with null and undefined as NaN, which break the line there.
std::optional<QList<double>> vector(const QVariant &value)
{
    if (isNumber(value))
        return QList<double>{value.toDouble()};
    if (!isList(value))
        return std::nullopt;
    QList<double> numbers;
    const QVariantList list = value.toList();
    numbers.reserve(list.size());
    for (const QVariant &item : list) {
        if (isNumber(item))
            numbers.append(item.toDouble());
        else if (item.isNull() || !item.isValid())
            numbers.append(std::nan(""));
        else
            return std::nullopt;
    }
    return numbers;
}

std::optional<QList<QList<double>>> rows(const QVariant &value)
{
    if (!isMatrix(value)) {
        const auto row = vector(value);
        if (!row)
            return std::nullopt;
        return QList<QList<double>>{*row};
    }
    QList<QList<double>> result;
    for (const QVariant &item : value.toList()) {
        const auto row = vector(item);
        if (!row)
            return std::nullopt;
        result.append(*row);
    }
    return result;
}

// MATLAB's short and long color names, then anything QColor knows, or
// [r g b] from 0 to 1.
std::optional<QString> colorOf(const QVariant &value)
{
    if (isList(value)) {
        const auto rgb = vector(value);
        if (!rgb || rgb->size() != 3)
            return std::nullopt;
        for (double c : *rgb) {
            if (!(c >= 0 && c <= 1))
                return std::nullopt;
        }
        return QColor::fromRgbF(float((*rgb)[0]), float((*rgb)[1]), float((*rgb)[2])).name();
    }
    if (!isText(value))
        return std::nullopt;
    const QString name = value.toString().trimmed().toLower();
    static const QHash<QString, QString> matlab{
        {u"r"_s, u"#ff0000"_s}, {u"red"_s, u"#ff0000"_s},
        {u"g"_s, u"#00ff00"_s}, {u"green"_s, u"#00ff00"_s},
        {u"b"_s, u"#0000ff"_s}, {u"blue"_s, u"#0000ff"_s},
        {u"c"_s, u"#00ffff"_s}, {u"cyan"_s, u"#00ffff"_s},
        {u"m"_s, u"#ff00ff"_s}, {u"magenta"_s, u"#ff00ff"_s},
        {u"y"_s, u"#ffff00"_s}, {u"yellow"_s, u"#ffff00"_s},
        {u"k"_s, u"#000000"_s}, {u"black"_s, u"#000000"_s},
        {u"w"_s, u"#ffffff"_s}, {u"white"_s, u"#ffffff"_s},
    };
    if (const auto it = matlab.constFind(name); it != matlab.cend())
        return *it;
    const QColor color = QColor::fromString(name);
    if (!color.isValid())
        return std::nullopt;
    return color.name(color.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb);
}

std::optional<QString> markerOf(const QString &text)
{
    static const QHash<QString, QString> words{
        {u"none"_s, QString()}, {u"circle"_s, u"o"_s}, {u"square"_s, u"s"_s},
        {u"diamond"_s, u"d"_s}, {u"pentagram"_s, u"p"_s}, {u"hexagram"_s, u"h"_s},
        {u"plus"_s, u"+"_s}, {u"cross"_s, u"x"_s}, {u"point"_s, u"."_s},
    };
    const QString lower = text.trimmed().toLower();
    if (const auto it = words.constFind(lower); it != words.cend())
        return *it;
    if (lower.size() == 1 && u"o+*.xsd^v<>ph"_s.contains(lower))
        return lower;
    return std::nullopt;
}

struct LineSpec
{
    QString color;
    QString lineStyle;
    QString marker;
};

// "r--o" and the like: a color, a line style and a marker, each at most
// once and in any order. A marker without a line style draws no line.
std::optional<LineSpec> lineSpec(const QString &text)
{
    if (text.isEmpty())
        return std::nullopt;
    LineSpec spec;
    bool line = false;
    bool color = false;
    bool marker = false;
    for (qsizetype i = 0; i < text.size();) {
        const QStringView rest = QStringView(text).mid(i);
        if (rest.startsWith(u"--") || rest.startsWith(u"-.")) {
            if (line)
                return std::nullopt;
            spec.lineStyle = rest.left(2).toString();
            line = true;
            i += 2;
            continue;
        }
        const QChar c = text[i];
        if (c == u'-' || c == u':') {
            if (line)
                return std::nullopt;
            spec.lineStyle = c;
            line = true;
        } else if (u"rgbcmykw"_s.contains(c)) {
            if (color)
                return std::nullopt;
            spec.color = *colorOf(QString(c));
            color = true;
        } else if (u"o+*.xsd^v<>ph"_s.contains(c)) {
            if (marker)
                return std::nullopt;
            spec.marker = c;
            marker = true;
        } else {
            return std::nullopt;
        }
        ++i;
    }
    if (marker && !line)
        spec.lineStyle = u"none"_s;
    return spec;
}

void apply(Figure::Series &series, const LineSpec &spec)
{
    if (!spec.color.isEmpty())
        series.color = spec.color;
    if (!spec.lineStyle.isEmpty())
        series.lineStyle = spec.lineStyle;
    if (!spec.marker.isEmpty())
        series.marker = spec.marker;
}

// A name-value pair, as plot(..., "LineWidth", 2) has them.
QString apply(Figure::Series &series, const QString &name, const QVariant &value)
{
    const QString option = name.toLower();
    auto positive = [&](double *target) {
        if (!isNumber(value) || !(value.toDouble() > 0))
            return u"%1 needs a positive number"_s.arg(name);
        *target = value.toDouble();
        return QString();
    };
    if (option == u"color") {
        const auto color = colorOf(value);
        if (!color)
            return u"%1 is not a color"_s.arg(value.toString());
        series.color = *color;
    } else if (option == u"linestyle") {
        const QString style = value.toString();
        if (!QStringList{u"-"_s, u"--"_s, u":"_s, u"-."_s, u"none"_s}.contains(style))
            return u"%1 is not a line style: -, --, :, -. or none"_s.arg(style);
        series.lineStyle = style;
    } else if (option == u"linewidth") {
        return positive(&series.lineWidth);
    } else if (option == u"marker") {
        const auto marker = markerOf(value.toString());
        if (!isText(value) || !marker)
            return u"%1 is not a marker"_s.arg(value.toString());
        series.marker = *marker;
    } else if (option == u"markersize") {
        return positive(&series.markerSize);
    } else if (option == u"markeredgecolor" || option == u"markerfacecolor") {
        QString color = u"none"_s;
        if (!(isText(value) && value.toString().toLower() == u"none")) {
            const auto parsed = colorOf(value);
            if (!parsed)
                return u"%1 is not a color"_s.arg(value.toString());
            color = *parsed;
        }
        (option == u"markeredgecolor" ? series.markerEdge : series.markerFace) = color;
    } else if (option == u"displayname") {
        series.label = value.toString();
    } else {
        return u"%1 is not a line spec or an option"_s.arg(name);
    }
    return {};
}

// The rest of the arguments from `start`: name-value pairs for every
// series of the call.
QString applyOptions(QList<Figure::Series> &series, const QVariantList &args, qsizetype start)
{
    for (qsizetype i = start; i < args.size(); i += 2) {
        if (!isText(args[i]))
            return u"Expected an option name, such as \"LineWidth\", in place of %1"_s.arg(args[i].toString());
        if (i + 1 >= args.size()) {
            static const QStringList options{u"color"_s, u"linestyle"_s, u"linewidth"_s, u"marker"_s,
                                             u"markersize"_s, u"markeredgecolor"_s,
                                             u"markerfacecolor"_s, u"displayname"_s};
            const QString name = args[i].toString();
            if (options.contains(name.toLower()))
                return u"%1 needs a value"_s.arg(name);
            if (lineSpec(name))
                return u"The line spec %1 goes right after its data"_s.arg(name);
            return u"%1 is not a line spec or an option"_s.arg(name);
        }
        for (Figure::Series &one : series) {
            const QString error = apply(one, args[i].toString(), args[i + 1]);
            if (!error.isEmpty())
                return error;
        }
    }
    return {};
}

// x and y as plot takes them: vectors of the same length, a matrix of y
// rows sharing x, or matrices row by row. No x: 1, 2, 3 ...
QString pairUp(const QVariant *x, const QVariant &y, QList<QList<QPointF>> *lines)
{
    const auto ys = rows(y);
    if (!ys)
        return u"plot needs numbers or arrays of them"_s;
    QList<QList<double>> xs;
    if (x) {
        const auto parsed = rows(*x);
        if (!parsed)
            return u"plot needs numbers or arrays of them"_s;
        xs = *parsed;
        if (xs.size() != 1 && xs.size() != ys->size())
            return u"x has %1 rows and y %2"_s.arg(xs.size()).arg(ys->size());
    }
    for (qsizetype r = 0; r < ys->size(); ++r) {
        const QList<double> &row = (*ys)[r];
        QList<QPointF> points;
        points.reserve(row.size());
        if (!x) {
            for (qsizetype i = 0; i < row.size(); ++i)
                points.append({double(i + 1), row[i]});
        } else {
            const QList<double> &xrow = xs.size() == 1 ? xs[0] : xs[r];
            if (xrow.size() != row.size())
                return u"x has %1 values and y %2"_s.arg(xrow.size()).arg(row.size());
            for (qsizetype i = 0; i < row.size(); ++i)
                points.append({xrow[i], row[i]});
        }
        lines->append(points);
    }
    return {};
}

} // namespace

Figure::Figure(QObject *parent)
    : QObject(parent)
{
}

QVariantList Figure::entries() const
{
    QVariantList list;
    for (int i = 0; i < m_series.size(); ++i) {
        const Series &s = m_series[i];
        list.append(QVariantMap{
            {u"label"_s, labelOf(i)},
            {u"expression"_s, s.expression},
            {u"isData"_s, s.isData},
            {u"color"_s, s.color},
            {u"lineStyle"_s, s.lineStyle},
            {u"lineWidth"_s, s.lineWidth},
            {u"marker"_s, s.marker},
            {u"markerSize"_s, s.markerSize},
            {u"markerEdge"_s, s.markerEdge},
            {u"markerFace"_s, s.markerFace},
            {u"inLegend"_s, s.inLegend},
        });
    }
    return list;
}

QString Figure::labelOf(int index) const
{
    const Series &s = m_series[index];
    if (!s.label.isEmpty())
        return s.label;
    if (!s.expression.isEmpty())
        return s.expression;
    return u"data%1"_s.arg(index + 1);
}

QVariantList Figure::limitList() const
{
    QVariantList list;
    for (double limit : m_limits)
        list.append(limit);
    return list;
}

bool Figure::fitted() const
{
    if (m_xLog || m_yLog || m_equal || m_tight)
        return true;
    for (double limit : m_limits) {
        if (!std::isnan(limit))
            return true;
    }
    for (const Series &s : m_series) {
        if (s.fitted)
            return true;
    }
    return false;
}

void Figure::resetAxes()
{
    m_series.clear();
    m_title.clear();
    m_xLabel.clear();
    m_yLabel.clear();
    m_legend = false;
    m_grid = -1;
    m_xLog = false;
    m_yLog = false;
    m_limits = {Auto, Auto, Auto, Auto};
    m_equal = false;
    m_tight = false;
}

void Figure::replace()
{
    if (!m_hold)
        resetAxes();
}

void Figure::clear()
{
    resetAxes();
    m_hold = false;
    emit changed();
}

QString Figure::add(QList<Series> added, const QString &kind)
{
    replace();
    if (kind == u"semilogx" || kind == u"loglog")
        m_xLog = true;
    if (kind == u"semilogy" || kind == u"loglog")
        m_yLog = true;
    m_series.append(added);
    emit changed();
    return {};
}

QString Figure::plot(const QVariantList &args, const QString &kind)
{
    QList<Series> added;
    qsizetype i = 0;
    while (i < args.size() && isData(args[i])) {
        const QVariant first = args[i++];
        QList<QList<QPointF>> lines;
        QString error;
        if (i < args.size() && isData(args[i]))
            error = pairUp(&first, args[i++], &lines);
        else
            error = pairUp(nullptr, first, &lines);
        if (!error.isEmpty())
            return error;
        std::optional<LineSpec> spec;
        if (i < args.size() && isText(args[i])) {
            spec = lineSpec(args[i].toString());
            if (spec)
                ++i;
        }
        for (const QList<QPointF> &points : std::as_const(lines)) {
            Series series;
            series.points = points;
            series.isData = true;
            if (spec)
                apply(series, *spec);
            added.append(series);
        }
    }
    if (added.isEmpty())
        return u"plot needs data, such as plot(x, y)"_s;
    if (const QString error = applyOptions(added, args, i); !error.isEmpty())
        return error;
    return add(added, kind);
}

QString Figure::fplot(const QJSValue &args)
{
    const int length = args.property(u"length"_s).toInt();
    if (length == 0)
        return u"fplot needs a function, such as fplot(\"sin(x)\")"_s;
    QList<QJSValue> functions;
    const QJSValue first = args.property(0);
    if (first.isArray()) {
        const int n = first.property(u"length"_s).toInt();
        for (int k = 0; k < n; ++k)
            functions.append(first.property(k));
    } else {
        functions.append(first);
    }
    for (const QJSValue &function : std::as_const(functions)) {
        if (!function.isString() && !function.isCallable())
            return u"fplot needs an expression in x or a function"_s;
    }
    int i = 1;
    double from = Auto;
    double to = Auto;
    if (i < length && args.property(i).isArray()) {
        const auto interval = vector(args.property(i).toVariant());
        if (!interval || interval->size() != 2 || !((*interval)[0] < (*interval)[1]))
            return u"fplot's interval is [a, b] with a < b"_s;
        from = (*interval)[0];
        to = (*interval)[1];
        ++i;
    }
    std::optional<LineSpec> spec;
    if (i < length && args.property(i).isString()) {
        spec = lineSpec(args.property(i).toString());
        if (spec)
            ++i;
    }
    QVariantList options;
    for (int k = i; k < length; ++k)
        options.append(args.property(k).toVariant());

    QList<Series> added;
    for (QJSValue function : functions) {
        Series series;
        if (function.isString()) {
            series.expression = function.toString().trimmed();
            series.from = from;
            series.to = to;
        } else {
            // A JavaScript function can only be sampled here.
            const double a = std::isnan(from) ? DefaultFrom : from;
            const double b = std::isnan(to) ? DefaultTo : to;
            series.isData = true;
            // Its name, as the script gave it; data1 and so on for none.
            const QJSValue name = function.property(u"label"_s);
            series.label = (name.isString() ? name : function.property(u"name"_s)).toString();
            series.points.reserve(FunctionSamples);
            for (int k = 0; k < FunctionSamples; ++k) {
                const double x = a + (b - a) * k / (FunctionSamples - 1);
                const QJSValue y = function.call({x});
                if (y.isError())
                    return u"fplot: %1"_s.arg(y.toString());
                if (y.isObject() && y.hasProperty(u"thrown"_s))
                    return u"fplot: %1"_s.arg(y.property(u"thrown"_s).toString());
                series.points.append({x, y.isNumber() ? y.toNumber() : std::nan("")});
            }
        }
        if (spec)
            apply(series, *spec);
        added.append(series);
    }
    if (const QString error = applyOptions(added, options, 0); !error.isEmpty())
        return error;
    return add(added, {});
}

QString Figure::setText(const QString &which, const QString &text)
{
    if (which == u"title")
        m_title = text;
    else if (which == u"xlabel")
        m_xLabel = text;
    else if (which == u"ylabel")
        m_yLabel = text;
    else
        return u"There is no %1"_s.arg(which);
    emit changed();
    return {};
}

QString Figure::setLegend(const QVariantList &args)
{
    if (args.size() == 1 && args[0].typeId() == QMetaType::Bool) {
        m_legend = args[0].toBool();
        emit changed();
        return {};
    }
    if (args.size() == 1 && isText(args[0])) {
        const QString command = args[0].toString().toLower();
        if (command == u"off" || command == u"hide") {
            m_legend = false;
            emit changed();
            return {};
        }
        if (command == u"show" || command == u"on") {
            m_legend = true;
            emit changed();
            return {};
        }
        if (command == u"toggle") {
            m_legend = !m_legend;
            emit changed();
            return {};
        }
        if (command == u"boxon" || command == u"boxoff")
            return {};
    }
    // Labels, then options that only place the legend in MATLAB; here
    // it has its place above the graph.
    static const QStringList placing{u"location"_s, u"orientation"_s, u"numcolumns"_s, u"box"_s,
                                     u"fontsize"_s, u"textcolor"_s, u"autoupdate"_s};
    QStringList labels;
    for (qsizetype i = 0; i < args.size(); ++i) {
        if (isText(args[i]) && placing.contains(args[i].toString().toLower()) && i + 1 < args.size())
            break;
        if (!isText(args[i]) && !isNumber(args[i]))
            return u"legend takes labels, such as legend(\"sin\", \"cos\")"_s;
        labels.append(args[i].toString());
    }
    if (!labels.isEmpty()) {
        for (qsizetype i = 0; i < m_series.size(); ++i) {
            m_series[i].inLegend = i < labels.size();
            if (i < labels.size())
                m_series[i].label = labels[i];
        }
    }
    m_legend = true;
    emit changed();
    return {};
}

QString Figure::setGrid(const QVariantList &args)
{
    int grid = 1;
    if (args.size() > 1)
        return u"grid takes \"on\" or \"off\""_s;
    if (args.size() == 1) {
        if (args[0].typeId() == QMetaType::Bool) {
            grid = args[0].toBool() ? 1 : 0;
        } else {
            const QString value = args[0].toString().toLower();
            if (value == u"off")
                grid = 0;
            else if (value != u"on" && value != u"minor")
                return u"grid takes \"on\" or \"off\""_s;
        }
    }
    m_grid = grid;
    emit changed();
    return {};
}

QString Figure::setHold(const QVariantList &args)
{
    bool hold = !m_hold;
    if (args.size() > 1)
        return u"hold takes \"on\" or \"off\""_s;
    if (args.size() == 1) {
        if (args[0].typeId() == QMetaType::Bool) {
            hold = args[0].toBool();
        } else {
            const QString value = args[0].toString().toLower();
            if (value == u"on" || value == u"all")
                hold = true;
            else if (value == u"off")
                hold = false;
            else
                return u"hold takes \"on\" or \"off\""_s;
        }
    }
    m_hold = hold;
    emit changed();
    return {};
}

QString Figure::setAxis(const QVariantList &args)
{
    QList<double> limits = m_limits;
    bool equal = m_equal;
    bool tight = m_tight;
    for (const QVariant &arg : args) {
        if (isList(arg)) {
            const auto values = vector(arg);
            if (!values || values->size() != 4)
                return u"axis takes [xmin, xmax, ymin, ymax]"_s;
            const QList<double> &v = *values;
            for (int k = 0; k < 4; ++k)
                limits[k] = std::isinf(v[k]) ? Auto : v[k];
            if ((!std::isnan(limits[0]) && !std::isnan(limits[1]) && !(limits[0] < limits[1]))
                || (!std::isnan(limits[2]) && !std::isnan(limits[3]) && !(limits[2] < limits[3]))) {
                return u"axis needs xmin < xmax and ymin < ymax"_s;
            }
            continue;
        }
        const QString option = arg.toString().toLower();
        if (option == u"auto") {
            limits = {Auto, Auto, Auto, Auto};
            tight = false;
        } else if (option == u"tight") {
            limits = {Auto, Auto, Auto, Auto};
            tight = true;
        } else if (option == u"padded" || option == u"tickaligned") {
            tight = false;
        } else if (option == u"equal") {
            equal = true;
        } else if (option == u"image") {
            equal = true;
            tight = true;
            limits = {Auto, Auto, Auto, Auto};
        } else if (option == u"normal") {
            equal = false;
        } else {
            return u"axis takes [xmin, xmax, ymin, ymax], \"auto\", \"tight\", \"equal\", \"image\" "
                   "or \"normal\", not %1"_s.arg(arg.toString());
        }
    }
    m_limits = limits;
    m_equal = equal;
    m_tight = tight;
    emit changed();
    return {};
}

QString Figure::setLimits(int axis, const QVariant &value)
{
    const QString name = axis == 0 ? u"xlim"_s : u"ylim"_s;
    double low = Auto;
    double high = Auto;
    if (isText(value)) {
        if (value.toString().toLower() != u"auto")
            return u"%1 takes [min, max] or \"auto\""_s.arg(name);
    } else {
        const auto values = vector(value);
        if (!values || values->size() != 2)
            return u"%1 takes [min, max] or \"auto\""_s.arg(name);
        low = std::isinf((*values)[0]) ? Auto : (*values)[0];
        high = std::isinf((*values)[1]) ? Auto : (*values)[1];
        if (!std::isnan(low) && !std::isnan(high) && !(low < high))
            return u"%1 needs min < max"_s.arg(name);
    }
    m_limits[axis * 2] = low;
    m_limits[axis * 2 + 1] = high;
    emit changed();
    return {};
}

void Figure::addCurve(const QString &expression, const QString &color)
{
    Series series;
    series.expression = expression;
    series.color = color;
    series.fitted = false;
    m_series.append(series);
    emit changed();
}
