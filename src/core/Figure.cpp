#include "Figure.h"
#include "Math.h"

#include "Colormap.h"
#include "Contours.h"

#include <QColor>
#include <QRectF>

#include <algorithm>
#include <functional>
#include <numbers>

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

void apply(Axes::Series &series, const LineSpec &spec)
{
    if (!spec.color.isEmpty())
        series.color = spec.color;
    if (!spec.lineStyle.isEmpty())
        series.lineStyle = spec.lineStyle;
    if (!spec.marker.isEmpty())
        series.marker = spec.marker;
}

// A name-value pair, as plot(..., "LineWidth", 2) has them.
QString apply(Axes::Series &series, const QString &name, const QVariant &value)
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
    } else if (option == u"facecolor") {
        const auto color = colorOf(value);
        if (!color)
            return u"%1 is not a color"_s.arg(value.toString());
        series.color = *color;
    } else if (option == u"edgecolor") {
        if (isText(value) && value.toString().toLower() == u"none") {
            series.edgeColor = u"none"_s;
        } else {
            const auto color = colorOf(value);
            if (!color)
                return u"%1 is not a color"_s.arg(value.toString());
            series.edgeColor = *color;
        }
    } else if (option == u"facealpha") {
        if (!isNumber(value) || !(value.toDouble() >= 0 && value.toDouble() <= 1))
            return u"%1 needs a number from 0 to 1"_s.arg(name);
        series.faceAlpha = value.toDouble();
    } else {
        return u"%1 is not a line spec or an option"_s.arg(name);
    }
    return {};
}

// The rest of the arguments from `start`: name-value pairs for every
// series of the call.
QString applyOptions(QList<Axes::Series> &series, const QVariantList &args, qsizetype start)
{
    for (qsizetype i = start; i < args.size(); i += 2) {
        if (!isText(args[i]))
            return u"Expected an option name, such as \"LineWidth\", in place of %1"_s.arg(args[i].toString());
        if (i + 1 >= args.size()) {
            static const QStringList options{u"color"_s, u"linestyle"_s, u"linewidth"_s, u"marker"_s,
                                             u"markersize"_s, u"markeredgecolor"_s,
                                             u"markerfacecolor"_s, u"displayname"_s, u"facecolor"_s,
                                             u"edgecolor"_s, u"facealpha"_s};
            const QString name = args[i].toString();
            if (options.contains(name.toLower()))
                return u"%1 needs a value"_s.arg(name);
            if (lineSpec(name))
                return u"The line spec %1 goes right after its data"_s.arg(name);
            return u"%1 is not a line spec or an option"_s.arg(name);
        }
        for (Axes::Series &one : series) {
            const QString error = apply(one, args[i].toString(), args[i + 1]);
            if (!error.isEmpty())
                return error;
        }
    }
    return {};
}

// x and y as plot takes them: vectors of the same length, a matrix of y
// rows sharing x, or matrices row by row. No x: 1, 2, 3 ...
// Where x goes when only y is given: 1, 2, 3 ...
double counting(qsizetype i, qsizetype)
{
    return double(i + 1);
}

QString pairUp(const QVariant *x, const QVariant &y, QList<QList<QPointF>> *lines,
               const std::function<double(qsizetype, qsizetype)> &defaultX = counting)
{
    const auto ys = rows(y);
    if (!ys)
        return u"Expected numbers or arrays of them"_s;
    QList<QList<double>> xs;
    if (x) {
        const auto parsed = rows(*x);
        if (!parsed)
            return u"Expected numbers or arrays of them"_s;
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
                points.append({defaultX(i, row.size()), row[i]});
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

// The name-value pairs from `start` that a command handles itself, by
// lower-case name, and the rest for every series.
QString splitOptions(const QVariantList &args, qsizetype start, const QStringList &own, QVariantMap *taken,
                     QVariantList *rest)
{
    for (qsizetype i = start; i < args.size(); i += 2) {
        if (isText(args[i]) && own.contains(args[i].toString().toLower())) {
            if (i + 1 >= args.size())
                return u"%1 needs a value"_s.arg(args[i].toString());
            taken->insert(args[i].toString().toLower(), args[i + 1]);
            continue;
        }
        rest->append(args[i]);
        if (i + 1 < args.size())
            rest->append(args[i + 1]);
    }
    return {};
}

// The step nearest `rough` that is 1, 2 or 5 times a power of ten.
double niceWidth(double rough)
{
    if (!(rough > 0) || !num::isfinite(rough))
        return 1;
    const double power = num::pow(10.0, num::floor(num::log10(rough)));
    const double normalized = rough / power;
    if (normalized < 1.5)
        return power;
    if (normalized < 3.5)
        return 2 * power;
    if (normalized < 7.5)
        return 5 * power;
    return 10 * power;
}

bool isWholeNumber(const QVariant &value)
{
    return isNumber(value) && num::isfinite(value.toDouble()) && value.toDouble() == num::floor(value.toDouble());
}

} // namespace

Figure::Figure(QObject *parent)
    : QObject(parent)
{
}

Axes *Figure::current()
{
    if (!m_current) {
        m_current = new Axes(QRectF(0, 0, 1, 1), this);
        m_current->setColormap(m_colormap);
        m_axes.append(m_current);
        emit changed();
    }
    return m_current;
}

void Figure::clear()
{
    const QList<Axes *> axes = m_axes;
    m_axes.clear();
    m_current = nullptr;
    m_title.clear();
    m_colormap = u"viridis"_s;
    emit changed();
    // The graphs showing them go first.
    for (Axes *one : axes)
        one->deleteLater();
}

void Figure::addCurve(const QString &expression, const QString &color)
{
    current()->addCurve(expression, color);
}

QString Figure::plot(const QVariantList &args, const QString &kind)
{
    const bool polar = kind == u"polar";
    // polarplot(rho) goes once around.
    const auto defaultX = polar ? std::function<double(qsizetype, qsizetype)>([](qsizetype i, qsizetype n) {
        return n > 1 ? 2 * std::numbers::pi * double(i) / double(n - 1) : 0.0;
    })
                                : std::function<double(qsizetype, qsizetype)>(counting);
    QList<Axes::Series> added;
    qsizetype i = 0;
    while (i < args.size() && isData(args[i])) {
        const QVariant first = args[i++];
        QList<QList<QPointF>> lines;
        QString error;
        if (i < args.size() && isData(args[i]))
            error = pairUp(&first, args[i++], &lines, defaultX);
        else
            error = pairUp(nullptr, first, &lines, defaultX);
        if (!error.isEmpty())
            return error;
        std::optional<LineSpec> spec;
        if (i < args.size() && isText(args[i])) {
            spec = lineSpec(args[i].toString());
            if (spec)
                ++i;
        }
        for (QList<QPointF> points : std::as_const(lines)) {
            Axes::Series series;
            if (polar) {
                // Angle and radius, kept as where they land.
                for (QPointF &p : points)
                    p = QPointF(p.y() * num::cos(p.x()), p.y() * num::sin(p.x()));
            }
            series.points = points;
            series.isData = true;
            if (kind == u"stairs")
                series.kind = Axes::Kind::Stairs;
            if (spec)
                apply(series, *spec);
            added.append(series);
        }
    }
    if (added.isEmpty())
        return u"%1 needs data, such as %1(x, y)"_s.arg(kind.isEmpty() ? u"plot"_s : kind == u"polar" ? u"polarplot"_s : kind);
    if (const QString error = applyOptions(added, args, i); !error.isEmpty())
        return error;
    return current()->add(added, polar, kind == u"semilogx" || kind == u"loglog",
                          kind == u"semilogy" || kind == u"loglog");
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
    double from = Axes::Auto;
    double to = Axes::Auto;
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

    QList<Axes::Series> added;
    for (QJSValue function : functions) {
        Axes::Series series;
        if (function.isString()) {
            series.expression = function.toString().trimmed();
            series.from = from;
            series.to = to;
        } else {
            // A JavaScript function can only be sampled here.
            const double a = num::isnan(from) ? DefaultFrom : from;
            const double b = num::isnan(to) ? DefaultTo : to;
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
    return current()->add(added, false);
}

QString Figure::scatter(const QVariantList &args)
{
    return scatterWith(args, nullptr);
}

QString Figure::scatter3(const QVariantList &args)
{
    if (args.size() < 3 || !isData(args[0]) || !isData(args[1]) || !isData(args[2]))
        return u"scatter3 needs x, y and z, such as scatter3(x, y, z)"_s;
    const auto z = vector(args[2]);
    if (!z)
        return u"Expected numbers or arrays of them"_s;
    QVariantList rest = args;
    rest.removeAt(2);
    return scatterWith(rest, &*z);
}

QString Figure::scatterWith(const QVariantList &args, const QList<double> *zs)
{
    if (args.size() < 2 || !isData(args[0]) || !isData(args[1]))
        return u"scatter needs x and y, such as scatter(x, y)"_s;
    const auto x = vector(args[0]);
    const auto y = vector(args[1]);
    if (!x || !y)
        return u"Expected numbers or arrays of them"_s;
    if (x->size() != y->size())
        return u"x has %1 values and y %2"_s.arg(x->size()).arg(y->size());
    const qsizetype n = x->size();
    if (zs && zs->size() != n)
        return u"x has %1 values and z %2"_s.arg(n).arg(zs->size());
    Axes::Series series;
    series.kind = Axes::Kind::Scatter;
    if (zs)
        series.zs = *zs;
    series.isData = true;
    series.lineStyle = u"none"_s;
    series.marker = u"o"_s;
    for (qsizetype k = 0; k < n; ++k)
        series.points.append({(*x)[k], (*y)[k]});

    qsizetype i = 2;
    // Sizes: areas in square points, as MATLAB has them; [] for the default.
    if (i < args.size() && isData(args[i])) {
        const auto sizes = vector(args[i]);
        if (!sizes || (sizes->size() != 1 && sizes->size() != n && !sizes->isEmpty()))
            return u"scatter's sizes are one number or one per point"_s;
        for (double size : *sizes) {
            if (!(size > 0))
                return u"scatter's sizes are areas above 0"_s;
        }
        if (sizes->size() == 1) {
            series.markerSize = num::sqrt(sizes->first());
        } else {
            for (double size : *sizes)
                series.sizes.append(num::sqrt(size));
        }
        ++i;
    }
    // Colors: one, or a value per point for the colormap.
    if (i < args.size()) {
        const QVariant &c = args[i];
        if (isList(c)) {
            // Three numbers from 0 to 1 are a color, as in MATLAB.
            const auto values = vector(c);
            const auto rgb = colorOf(c);
            if (rgb) {
                series.color = *rgb;
            } else if (values && values->size() == n) {
                series.colorValues = *values;
            } else if (!(values && values->isEmpty())) {
                return u"scatter's colors are one color or a value per point"_s;
            }
            ++i;
        } else if (isText(c) && c.toString().toLower() != u"filled" && !markerOf(c.toString())
                   && colorOf(c)) {
            series.color = *colorOf(c);
            ++i;
        }
    }
    bool filled = false;
    while (i < args.size() && isText(args[i])) {
        const QString text = args[i].toString();
        if (text.toLower() == u"filled") {
            filled = true;
        } else if (const auto spec = lineSpec(text); spec && spec->marker.size() + spec->color.size() > 0
                                                          && (spec->lineStyle.isEmpty() || spec->lineStyle == u"none")) {
            if (!spec->marker.isEmpty())
                series.marker = spec->marker;
            if (!spec->color.isEmpty())
                series.color = spec->color;
        } else {
            break;
        }
        ++i;
    }
    QList<Axes::Series> added{series};
    if (const QString error = applyOptions(added, args, i); !error.isEmpty())
        return error;
    if (filled && added[0].markerFace == u"none")
        added[0].markerFace = u"fill"_s;
    return current()->add(added, false);
}

QString Figure::bar(const QVariantList &args, bool horizontal)
{
    const QString name = horizontal ? u"barh"_s : u"bar"_s;
    if (args.isEmpty() || !isData(args[0]))
        return u"%1 needs data, such as %1(y)"_s.arg(name);
    qsizetype i = 1;
    const QVariant *xArg = nullptr;
    QVariant yArg = args[0];
    if (i < args.size() && isList(args[i])) {
        xArg = &args[0];
        yArg = args[i++];
    }
    double width = 0.8;
    if (i < args.size() && isNumber(args[i]))
        width = args[i++].toDouble();
    bool stacked = false;
    QString color;
    while (i < args.size() && isText(args[i])) {
        const QString text = args[i].toString().toLower();
        if (text == u"grouped") {
            stacked = false;
        } else if (text == u"stacked") {
            stacked = true;
        } else if (const auto spec = lineSpec(args[i].toString());
                   spec && !spec->color.isEmpty() && spec->marker.isEmpty() && spec->lineStyle.isEmpty()) {
            color = spec->color;
        } else {
            break;
        }
        ++i;
    }
    QVariantMap own;
    QVariantList rest;
    if (const QString error = splitOptions(args, i, {u"barwidth"_s, u"basevalue"_s}, &own, &rest); !error.isEmpty())
        return error;
    if (own.contains(u"barwidth"_s))
        width = own.value(u"barwidth"_s).toDouble();
    if (!(width > 0 && width <= 1))
        return u"The bars' width is above 0 and at most 1"_s;
    const double base = own.value(u"basevalue"_s, 0.0).toDouble();

    // Rows of y are groups, at one x each; columns series. A vector is one series.
    QList<QList<double>> groups;
    if (isMatrix(yArg)) {
        const auto parsed = rows(yArg);
        if (!parsed)
            return u"Expected numbers or arrays of them"_s;
        groups = *parsed;
    } else {
        const auto values = vector(yArg);
        if (!values)
            return u"Expected numbers or arrays of them"_s;
        for (double v : *values)
            groups.append(QList<double>{v});
    }
    if (groups.isEmpty())
        return u"%1 needs data, such as %1(y)"_s.arg(name);
    const qsizetype seriesCount = groups.first().size();
    for (const QList<double> &group : std::as_const(groups)) {
        if (group.size() != seriesCount)
            return u"Every row of y needs as many values"_s;
    }
    QList<double> xs;
    if (xArg) {
        const auto parsed = vector(*xArg);
        if (!parsed)
            return u"Expected numbers or arrays of them"_s;
        xs = *parsed;
        if (xs.size() != groups.size())
            return u"x has %1 values and y %2 rows"_s.arg(xs.size()).arg(groups.size());
    } else {
        for (qsizetype g = 0; g < groups.size(); ++g)
            xs.append(double(g + 1));
    }
    QList<double> sorted = xs;
    std::sort(sorted.begin(), sorted.end());
    double spacing = 1;
    for (qsizetype k = 1; k < sorted.size(); ++k) {
        const double gap = sorted[k] - sorted[k - 1];
        if (!(gap > 0))
            return u"The bars' x values must differ"_s;
        spacing = k == 1 ? gap : std::min(spacing, gap);
    }

    const double groupWidth = width * spacing;
    const double slot = stacked ? groupWidth : groupWidth / double(seriesCount);
    QList<double> above(groups.size(), base);
    QList<double> below(groups.size(), base);
    QList<Axes::Series> added;
    for (qsizetype s = 0; s < seriesCount; ++s) {
        Axes::Series series;
        series.kind = Axes::Kind::Bar;
        series.isData = true;
        series.color = color;
        const double offset = stacked ? 0 : -groupWidth / 2 + slot * (double(s) + 0.5);
        for (qsizetype g = 0; g < groups.size(); ++g) {
            const double value = groups[g][s];
            const double at = xs[g] + offset;
            double from = base;
            double to = value;
            if (stacked && num::isfinite(value)) {
                double &stack = value >= 0 ? above[g] : below[g];
                from = stack;
                to = stack + value - base;
                stack = to;
            }
            series.points.append(horizontal ? QPointF(to, at) : QPointF(at, to));
            if (!num::isfinite(value))
                continue;
            const QRectF bar = horizontal ? QRectF(QPointF(from, at - slot / 2), QPointF(to, at + slot / 2))
                                          : QRectF(QPointF(at - slot / 2, from), QPointF(at + slot / 2, to));
            series.bars.append(bar.normalized());
        }
        added.append(series);
    }
    if (const QString error = applyOptions(added, rest, 0); !error.isEmpty())
        return error;
    return current()->add(added, false);
}

QVariantMap Figure::histogram(const QVariantList &args)
{
    auto failure = [](const QString &error) { return QVariantMap{{u"error"_s, error}}; };
    if (args.isEmpty() || !isData(args[0]))
        return failure(u"histogram needs data, such as histogram(values)"_s);
    const auto raw = vector(args[0]);
    if (!raw)
        return failure(u"Expected numbers or arrays of them"_s);
    QList<double> values;
    for (double v : *raw) {
        if (num::isfinite(v))
            values.append(v);
    }
    qsizetype i = 1;
    QVariantMap own;
    if (i < args.size() && isNumber(args[i]))
        own.insert(u"numbins"_s, args[i++]);
    else if (i < args.size() && isList(args[i]))
        own.insert(u"binedges"_s, args[i++]);
    QVariantList rest;
    if (const QString error = splitOptions(args, i,
                                           {u"numbins"_s, u"binedges"_s, u"binwidth"_s, u"binlimits"_s,
                                            u"normalization"_s},
                                           &own, &rest);
        !error.isEmpty()) {
        return failure(error);
    }

    QList<double> edges;
    if (own.contains(u"binedges"_s)) {
        const auto given = vector(own.value(u"binedges"_s));
        if (!given || given->size() < 2)
            return failure(u"The bin edges are at least two numbers"_s);
        for (qsizetype k = 1; k < given->size(); ++k) {
            if (!((*given)[k] > (*given)[k - 1]))
                return failure(u"The bin edges must rise"_s);
        }
        edges = *given;
    } else {
        double lo = 0;
        double hi = 0;
        if (own.contains(u"binlimits"_s)) {
            const auto limits = vector(own.value(u"binlimits"_s));
            if (!limits || limits->size() != 2 || !((*limits)[0] < (*limits)[1]))
                return failure(u"BinLimits is [min, max] with min < max"_s);
            lo = (*limits)[0];
            hi = (*limits)[1];
        } else if (!values.isEmpty()) {
            const auto [min, max] = std::minmax_element(values.cbegin(), values.cend());
            lo = *min;
            hi = *max;
        }
        if (own.contains(u"numbins"_s)) {
            const QVariant count = own.value(u"numbins"_s);
            if (!isWholeNumber(count) || count.toDouble() < 1 || count.toDouble() > 10000)
                return failure(u"The number of bins is a whole number from 1 to 10000"_s);
            const int bins = count.toInt();
            if (lo == hi) {
                lo -= 0.5;
                hi += 0.5;
            }
            for (int k = 0; k <= bins; ++k)
                edges.append(k == bins ? hi : lo + (hi - lo) * k / bins);
        } else {
            double binWidth = 0;
            if (own.contains(u"binwidth"_s)) {
                binWidth = own.value(u"binwidth"_s).toDouble();
                if (!(binWidth > 0))
                    return failure(u"BinWidth needs a positive number"_s);
            } else if (lo == hi) {
                binWidth = 1;
            } else if (std::all_of(values.cbegin(), values.cend(), [](double v) { return v == num::floor(v); })
                       && hi - lo <= 50) {
                // Whole numbers, not many: a bin for each, centered on
                // it, as MATLAB has them.
                for (double edge = lo - 0.5; edge <= hi + 0.5 + 1e-9; edge += 1)
                    edges.append(edge);
            } else {
                // Scott's rule, rounded to 1, 2 or 5 times a power of ten.
                double mean = 0;
                for (double v : std::as_const(values))
                    mean += v;
                mean /= double(values.size());
                double variance = 0;
                for (double v : std::as_const(values))
                    variance += (v - mean) * (v - mean);
                const double sigma = values.size() > 1 ? num::sqrt(variance / double(values.size() - 1)) : 0;
                binWidth = sigma > 0 ? 3.5 * sigma * num::pow(double(values.size()), -1.0 / 3) : (hi - lo) / 10;
                binWidth = niceWidth(binWidth);
            }
            if (edges.isEmpty()) {
                if (lo == hi) {
                    lo -= binWidth / 2;
                    hi += binWidth / 2;
                }
                const double start = num::floor(lo / binWidth) * binWidth;
                const double count = std::max(1.0, num::ceil((hi - start) / binWidth - 1e-9));
                if (count > 10000)
                    return failure(u"That would make more than 10000 bins"_s);
                for (int k = 0; k <= int(count); ++k)
                    edges.append(start + binWidth * k);
            }
        }
    }

    const qsizetype bins = edges.size() - 1;
    QList<double> counts(bins, 0);
    for (double v : std::as_const(values)) {
        if (v < edges.first() || v > edges.last())
            continue;
        qsizetype k = std::upper_bound(edges.cbegin(), edges.cend(), v) - edges.cbegin() - 1;
        // The last bin holds its right edge too.
        counts[std::min(k, bins - 1)] += 1;
    }
    const QString normalization = own.value(u"normalization"_s, u"count"_s).toString().toLower();
    const double total = double(values.size());
    QList<double> heights = counts;
    double running = 0;
    for (qsizetype k = 0; k < bins; ++k) {
        const double w = edges[k + 1] - edges[k];
        running += counts[k];
        if (normalization == u"count")
            heights[k] = counts[k];
        else if (normalization == u"probability")
            heights[k] = total > 0 ? counts[k] / total : 0;
        else if (normalization == u"countdensity")
            heights[k] = counts[k] / w;
        else if (normalization == u"pdf")
            heights[k] = total > 0 ? counts[k] / (total * w) : 0;
        else if (normalization == u"cumcount")
            heights[k] = running;
        else if (normalization == u"cdf")
            heights[k] = total > 0 ? running / total : 0;
        else
            return failure(u"Normalization is count, probability, countdensity, pdf, cumcount or cdf, not %1"_s
                               .arg(normalization));
    }

    Axes::Series series;
    series.kind = Axes::Kind::Bar;
    series.isData = true;
    series.faceAlpha = 0.6;
    for (qsizetype k = 0; k < bins; ++k) {
        series.points.append({(edges[k] + edges[k + 1]) / 2, heights[k]});
        series.bars.append(QRectF(QPointF(edges[k], 0), QPointF(edges[k + 1], heights[k])).normalized());
    }
    QList<Axes::Series> added{series};
    if (const QString error = applyOptions(added, rest, 0); !error.isEmpty())
        return failure(error);
    if (const QString error = current()->add(added, false); !error.isEmpty())
        return failure(error);
    QVariantList valueList;
    for (double h : std::as_const(heights))
        valueList.append(h);
    QVariantList edgeList;
    for (double e : std::as_const(edges))
        edgeList.append(e);
    return {{u"values"_s, valueList}, {u"edges"_s, edgeList}};
}

QString Figure::stem(const QVariantList &args)
{
    if (args.isEmpty() || !isData(args[0]))
        return u"stem needs data, such as stem(y)"_s;
    qsizetype i = 0;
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
    bool filled = false;
    while (i < args.size() && isText(args[i])) {
        if (args[i].toString().toLower() == u"filled") {
            filled = true;
        } else if (!spec && (spec = lineSpec(args[i].toString()))) {
        } else {
            break;
        }
        ++i;
    }
    QVariantMap own;
    QVariantList rest;
    if (const QString e = splitOptions(args, i, {u"basevalue"_s}, &own, &rest); !e.isEmpty())
        return e;
    QList<Axes::Series> added;
    for (const QList<QPointF> &points : std::as_const(lines)) {
        Axes::Series series;
        series.kind = Axes::Kind::Stem;
        series.isData = true;
        series.points = points;
        series.marker = u"o"_s;
        series.baseline = own.value(u"basevalue"_s, 0.0).toDouble();
        if (spec) {
            apply(series, *spec);
            // A marker alone in stem's spec keeps the stems.
            if (series.lineStyle == u"none" && spec->lineStyle == u"none")
                series.lineStyle = u"-"_s;
        }
        added.append(series);
    }
    if (const QString e = applyOptions(added, rest, 0); !e.isEmpty())
        return e;
    if (filled) {
        for (Axes::Series &series : added) {
            if (series.markerFace == u"none")
                series.markerFace = u"fill"_s;
        }
    }
    return current()->add(added, false);
}

QString Figure::area(const QVariantList &args)
{
    if (args.isEmpty() || !isData(args[0]))
        return u"area needs data, such as area(y)"_s;
    qsizetype i = 1;
    const QVariant *xArg = nullptr;
    QVariant yArg = args[0];
    if (i < args.size() && isList(args[i])) {
        xArg = &args[0];
        yArg = args[i++];
    }
    QVariantMap own;
    if (i < args.size() && isNumber(args[i]))
        own.insert(u"basevalue"_s, args[i++]);
    QVariantList rest;
    if (const QString e = splitOptions(args, i, {u"basevalue"_s}, &own, &rest); !e.isEmpty())
        return e;
    const double base = own.value(u"basevalue"_s, 0.0).toDouble();

    // Rows of y are points, columns series stacked on each other.
    QList<QList<double>> points;
    if (isMatrix(yArg)) {
        const auto parsed = rows(yArg);
        if (!parsed)
            return u"Expected numbers or arrays of them"_s;
        points = *parsed;
    } else {
        const auto values = vector(yArg);
        if (!values)
            return u"Expected numbers or arrays of them"_s;
        for (double v : *values)
            points.append(QList<double>{v});
    }
    if (points.isEmpty())
        return u"area needs data, such as area(y)"_s;
    const qsizetype seriesCount = points.first().size();
    for (const QList<double> &row : std::as_const(points)) {
        if (row.size() != seriesCount)
            return u"Every row of y needs as many values"_s;
    }
    QList<double> xs;
    if (xArg) {
        const auto parsed = vector(*xArg);
        if (!parsed)
            return u"Expected numbers or arrays of them"_s;
        xs = *parsed;
        if (xs.size() != points.size())
            return u"x has %1 values and y %2 rows"_s.arg(xs.size()).arg(points.size());
    } else {
        for (qsizetype k = 0; k < points.size(); ++k)
            xs.append(double(k + 1));
    }
    QList<double> stack(points.size(), base);
    QList<Axes::Series> added;
    for (qsizetype s = 0; s < seriesCount; ++s) {
        Axes::Series series;
        series.kind = Axes::Kind::Area;
        series.isData = true;
        // The first area reaches from the base to its values, each next
        // one from the top of the last by its values.
        for (qsizetype k = 0; k < points.size(); ++k) {
            const double value = points[k][s];
            const double top = s == 0 ? value : stack[k] + value;
            series.lower.append(stack[k]);
            series.points.append({xs[k], top});
            if (num::isfinite(top))
                stack[k] = top;
        }
        added.append(series);
    }
    if (const QString e = applyOptions(added, rest, 0); !e.isEmpty())
        return e;
    return current()->add(added, false);
}

QString Figure::subplot(const QVariantList &args)
{
    if (args.size() != 3 || !isWholeNumber(args[0]) || !isWholeNumber(args[1]))
        return u"subplot takes rows, columns and a position, such as subplot(2, 1, 1)"_s;
    const int rowCount = args[0].toInt();
    const int columnCount = args[1].toInt();
    if (rowCount < 1 || columnCount < 1 || rowCount * columnCount > 100)
        return u"subplot takes from 1 to 100 cells"_s;
    const auto positions = vector(args[2]);
    if (!positions || positions->isEmpty())
        return u"subplot's position is a number or a list of them"_s;
    QRectF cell;
    for (double p : *positions) {
        if (p != num::floor(p) || p < 1 || p > rowCount * columnCount)
            return u"subplot's position is from 1 to %1"_s.arg(rowCount * columnCount);
        const int index = int(p) - 1;
        const QRectF one(double(index % columnCount) / columnCount, double(index / columnCount) / rowCount,
                         1.0 / columnCount, 1.0 / rowCount);
        cell = cell.isNull() ? one : cell.united(one);
    }
    auto same = [](const QRectF &a, const QRectF &b) {
        return num::fabs(a.x() - b.x()) < 1e-9 && num::fabs(a.y() - b.y()) < 1e-9
               && num::fabs(a.width() - b.width()) < 1e-9 && num::fabs(a.height() - b.height()) < 1e-9;
    };
    for (Axes *axes : std::as_const(m_axes)) {
        if (same(axes->cell(), cell)) {
            m_current = axes;
            return {};
        }
    }
    // Axes the new ones would cover go, as in MATLAB.
    QList<Axes *> covered;
    for (Axes *axes : std::as_const(m_axes)) {
        const QRectF overlap = axes->cell().intersected(cell);
        if (overlap.width() > 1e-9 && overlap.height() > 1e-9)
            covered.append(axes);
    }
    for (Axes *axes : std::as_const(covered)) {
        m_axes.removeOne(axes);
        if (m_current == axes)
            m_current = nullptr;
    }
    m_current = new Axes(cell, this);
    m_current->setColormap(m_colormap);
    m_axes.append(m_current);
    emit changed();
    for (Axes *axes : std::as_const(covered))
        axes->deleteLater();
    return {};
}

QString Figure::setText(const QString &which, const QString &text)
{
    if (which == u"sgtitle") {
        m_title = text;
        emit changed();
        return {};
    }
    if (which != u"title" && which != u"xlabel" && which != u"ylabel" && which != u"zlabel")
        return u"There is no %1"_s.arg(which);
    current()->setText(which, text);
    return {};
}

QString Figure::setLegend(const QVariantList &args)
{
    if (args.size() == 1 && args[0].typeId() == QMetaType::Bool) {
        current()->setLegend(args[0].toBool());
        return {};
    }
    if (args.size() == 1 && isText(args[0])) {
        const QString command = args[0].toString().toLower();
        if (command == u"off" || command == u"hide") {
            current()->setLegend(false);
            return {};
        }
        if (command == u"show" || command == u"on") {
            current()->setLegend(true);
            return {};
        }
        if (command == u"toggle") {
            current()->setLegend(!current()->legend());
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
    if (labels.isEmpty())
        current()->setLegend(true);
    else
        current()->setLabels(labels);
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
    current()->setGrid(grid);
    return {};
}

QString Figure::setHold(const QVariantList &args)
{
    bool hold = !current()->hold();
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
    current()->setHold(hold);
    return {};
}

QString Figure::setAxis(const QVariantList &args)
{
    Axes *axes = current();
    QList<double> limits = axes->limits();
    bool equal = axes->equal();
    bool tight = axes->tight();
    QList<double> zLimits = axes->zLimits();
    const QList<double> automatic{Axes::Auto, Axes::Auto, Axes::Auto, Axes::Auto};
    for (const QVariant &arg : args) {
        if (isList(arg)) {
            // With zmin and zmax too for 3D axes.
            const auto values = vector(arg);
            if (!values || (values->size() != 4 && values->size() != 6))
                return u"axis takes [xmin, xmax, ymin, ymax] or [xmin, xmax, ymin, ymax, zmin, zmax]"_s;
            QList<double> v = *values;
            for (double &one : v) {
                if (num::isinf(one))
                    one = Axes::Auto;
            }
            for (int k = 0; k < v.size(); k += 2) {
                if (!num::isnan(v[k]) && !num::isnan(v[k + 1]) && !(v[k] < v[k + 1]))
                    return u"axis needs each min below its max"_s;
            }
            limits = v.mid(0, 4);
            if (v.size() == 6)
                zLimits = v.mid(4, 2);
            continue;
        }
        const QString option = arg.toString().toLower();
        if (option == u"auto") {
            limits = automatic;
            zLimits = {Axes::Auto, Axes::Auto};
            tight = false;
        } else if (option == u"tight") {
            limits = automatic;
            zLimits = {Axes::Auto, Axes::Auto};
            tight = true;
        } else if (option == u"vis3d") {
            // The size kept while rotating, which here it always is.
        } else if (option == u"padded" || option == u"tickaligned") {
            tight = false;
        } else if (option == u"equal") {
            equal = true;
        } else if (option == u"image") {
            equal = true;
            tight = true;
            limits = automatic;
        } else if (option == u"normal") {
            equal = false;
        } else if (option == u"ij" || option == u"xy") {
            axes->setYReverse(option == u"ij");
        } else {
            return u"axis takes [xmin, xmax, ymin, ymax], \"auto\", \"tight\", \"equal\", \"image\", "
                   "\"normal\", \"ij\" or \"xy\", not %1"_s.arg(arg.toString());
        }
    }
    axes->setZLimits(zLimits);
    axes->setView(limits, equal, tight);
    return {};
}

QString Figure::setLimits(int axis, const QVariant &value)
{
    const QString name = axis == 0 ? u"xlim"_s : axis == 1 ? u"ylim"_s : axis == 2 ? u"rlim"_s : u"zlim"_s;
    double low = Axes::Auto;
    double high = Axes::Auto;
    if (isText(value)) {
        if (value.toString().toLower() != u"auto")
            return u"%1 takes [min, max] or \"auto\""_s.arg(name);
    } else {
        const auto values = vector(value);
        if (!values || values->size() != 2)
            return u"%1 takes [min, max] or \"auto\""_s.arg(name);
        low = num::isinf((*values)[0]) ? Axes::Auto : (*values)[0];
        high = num::isinf((*values)[1]) ? Axes::Auto : (*values)[1];
        if (!num::isnan(low) && !num::isnan(high) && !(low < high))
            return u"%1 needs min < max"_s.arg(name);
    }
    Axes *axes = current();
    if (axis == 2) {
        // Polar axes here start at the middle.
        if (!num::isnan(low) && low != 0)
            return u"rlim starts at 0 here, such as rlim([0, 2])"_s;
        axes->setRLimit(high);
        return {};
    }
    if (axis == 3) {
        axes->setZLimits({low, high});
        return {};
    }
    QList<double> limits = axes->limits();
    limits[axis * 2] = low;
    limits[axis * 2 + 1] = high;
    axes->setView(limits, axes->equal(), axes->tight());
    return {};
}

QString Figure::setColormap(const QString &name)
{
    const QString lower = name.trimmed().toLower();
    if (!Colormap::exists(lower))
        return u"There is no colormap %1; there are %2"_s.arg(name, Colormap::names().join(u", "_s));
    m_colormap = lower;
    for (Axes *axes : std::as_const(m_axes))
        axes->setColormap(lower);
    emit changed();
    return {};
}

namespace {

// A matrix of numbers, every row as long; a vector is one row.
QString matrixOf(const QVariant &value, QList<QList<double>> *matrix)
{
    const auto parsed = rows(value);
    if (!parsed || parsed->isEmpty() || parsed->first().isEmpty())
        return u"Expected a matrix: an array of rows of numbers"_s;
    for (const QList<double> &row : *parsed) {
        if (row.size() != parsed->first().size())
            return u"Every row of the matrix needs as many values"_s;
    }
    *matrix = *parsed;
    return {};
}

// Where the columns or rows of a matrix go: a vector with one value
// each, or a matrix as meshgrid makes them, whose first row (for x) or
// first column (for y) says.
QString placesOf(const QVariant &value, qsizetype count, bool across, QList<double> *places)
{
    QList<double> result;
    if (isMatrix(value)) {
        QList<QList<double>> matrix;
        if (const QString error = matrixOf(value, &matrix); !error.isEmpty())
            return error;
        if (across) {
            result = matrix.first();
        } else {
            for (const QList<double> &row : std::as_const(matrix))
                result.append(row.first());
        }
    } else {
        const auto parsed = vector(value);
        if (!parsed)
            return u"Expected numbers or arrays of them"_s;
        result = *parsed;
    }
    if (result.size() != count) {
        return across ? u"x has %1 values for %2 columns"_s.arg(result.size()).arg(count)
                      : u"y has %1 values for %2 rows"_s.arg(result.size()).arg(count);
    }
    for (double v : std::as_const(result)) {
        if (!num::isfinite(v))
            return across ? u"x needs finite numbers"_s : u"y needs finite numbers"_s;
    }
    *places = result;
    return {};
}

// Where an image's cells go across or down: from the first center to
// the last, given as two values or one per cell, or 1, 2, 3 ...
QString cellsOf(const QVariant *value, qsizetype count, double *from, double *to)
{
    *from = 1;
    *to = double(count);
    if (!value)
        return {};
    const auto parsed = vector(*value);
    if (!parsed || parsed->isEmpty() || !num::isfinite(parsed->first()) || !num::isfinite(parsed->last()))
        return u"An image's x and y are its first and last centers, such as [0, 1]"_s;
    *from = parsed->first();
    *to = parsed->size() == 1 ? parsed->first() + double(count - 1) : parsed->last();
    return {};
}

// The edges of `count` cells centered from `from` to `to`.
std::pair<double, double> edgesOf(double from, double to, qsizetype count)
{
    const double half = count > 1 ? (to - from) / double(count - 1) / 2 : 0.5;
    return {from - half, to + half};
}

bool isOn(const QVariant &value)
{
    if (value.typeId() == QMetaType::Bool)
        return value.toBool();
    return value.toString().toLower() == u"on";
}

} // namespace

QString Figure::imagesc(const QVariantList &args)
{
    if (args.isEmpty() || !isData(args[0]))
        return u"imagesc needs a matrix, such as imagesc([[1, 2], [3, 4]])"_s;
    qsizetype i = 0;
    const QVariant *xArg = nullptr;
    const QVariant *yArg = nullptr;
    if (args.size() >= 3 && isData(args[1]) && isData(args[2])) {
        xArg = &args[0];
        yArg = &args[1];
        i = 2;
    }
    QList<QList<double>> matrix;
    if (const QString error = matrixOf(args[i++], &matrix); !error.isEmpty())
        return error;
    const qsizetype rowCount = matrix.size();
    const qsizetype columnCount = matrix.first().size();
    double x0, x1, y0, y1;
    if (QString error = cellsOf(xArg, columnCount, &x0, &x1); !error.isEmpty())
        return error;
    if (QString error = cellsOf(yArg, rowCount, &y0, &y1); !error.isEmpty())
        return error;
    std::optional<QList<double>> limits;
    if (i < args.size() && isList(args[i])) {
        limits = vector(args[i++]);
        if (!limits || limits->size() != 2 || !((*limits)[0] < (*limits)[1]))
            return u"imagesc's color limits are [low, high] with low < high"_s;
    }
    Axes::Series series;
    series.kind = Axes::Kind::Image;
    series.isData = true;
    series.columns = columnCount;
    for (const QList<double> &row : std::as_const(matrix))
        series.colorValues.append(row);
    const auto [left, right] = edgesOf(x0, x1, columnCount);
    const auto [top, bottom] = edgesOf(y0, y1, rowCount);
    series.extent = QRectF(QPointF(left, top), QPointF(right, bottom));
    QList<Axes::Series> added{series};
    if (const QString error = applyOptions(added, args, i); !error.isEmpty())
        return error;
    Axes *axes = current();
    const bool fresh = !axes->hold() || axes->count() == 0;
    if (const QString error = axes->add(added, false); !error.isEmpty())
        return error;
    // As MATLAB shows an image: the first row on top, no room around it.
    if (fresh) {
        axes->setView(axes->limits(), axes->equal(), true);
        axes->setYReverse(true);
    }
    if (limits)
        axes->setColorLimits(*limits);
    return {};
}

QString Figure::heatmap(const QVariantList &args)
{
    if (args.isEmpty())
        return u"heatmap needs a matrix, such as heatmap([[1, 2], [3, 4]])"_s;
    qsizetype i = 0;
    const QVariant *xArg = nullptr;
    const QVariant *yArg = nullptr;
    if (args.size() >= 3 && isList(args[0]) && isList(args[1]) && isList(args[2])) {
        xArg = &args[0];
        yArg = &args[1];
        i = 2;
    }
    QList<QList<double>> matrix;
    if (const QString error = matrixOf(args[i++], &matrix); !error.isEmpty())
        return error;
    const qsizetype rowCount = matrix.size();
    const qsizetype columnCount = matrix.first().size();
    // Labels, which may be numbers or text.
    auto labelsOf = [](const QVariant *value, qsizetype count, QStringList *labels) {
        if (!value) {
            for (qsizetype k = 1; k <= count; ++k)
                labels->append(QString::number(k));
            return true;
        }
        const QVariantList list = value->toList();
        if (list.size() != count)
            return false;
        for (const QVariant &item : list)
            labels->append(isNumber(item) ? QString::number(item.toDouble(), 'g', 6) : item.toString());
        return true;
    };
    QStringList xLabels;
    QStringList yLabels;
    if (!labelsOf(xArg, columnCount, &xLabels))
        return u"heatmap needs a label for each of the %1 columns"_s.arg(columnCount);
    if (!labelsOf(yArg, rowCount, &yLabels))
        return u"heatmap needs a label for each of the %1 rows"_s.arg(rowCount);
    QVariantMap own;
    QVariantList rest;
    if (const QString error = splitOptions(args, i,
                                           {u"title"_s, u"xlabel"_s, u"ylabel"_s, u"celllabelcolor"_s,
                                            u"colorbarvisible"_s, u"colorlimits"_s},
                                           &own, &rest);
        !error.isEmpty()) {
        return error;
    }
    std::optional<QList<double>> limits;
    if (own.contains(u"colorlimits"_s)) {
        limits = vector(own.value(u"colorlimits"_s));
        if (!limits || limits->size() != 2 || !((*limits)[0] < (*limits)[1]))
            return u"ColorLimits is [low, high] with low < high"_s;
    }
    Axes::Series series;
    series.kind = Axes::Kind::Image;
    series.isData = true;
    series.columns = columnCount;
    series.cellText = own.value(u"celllabelcolor"_s).toString().toLower() != u"none";
    for (const QList<double> &row : std::as_const(matrix))
        series.colorValues.append(row);
    series.extent = QRectF(QPointF(0.5, 0.5), QPointF(columnCount + 0.5, rowCount + 0.5));
    QList<Axes::Series> added{series};
    if (const QString error = applyOptions(added, rest, 0); !error.isEmpty())
        return error;
    // A heatmap is a chart of its own: it replaces what is there.
    Axes *axes = current();
    axes->setHold(false);
    if (const QString error = axes->add(added, false); !error.isEmpty())
        return error;
    axes->setView(axes->limits(), false, true);
    axes->setYReverse(true);
    axes->setGrid(0);
    QList<double> xTicks;
    for (qsizetype k = 1; k <= columnCount; ++k)
        xTicks.append(double(k));
    QList<double> yTicks;
    for (qsizetype k = 1; k <= rowCount; ++k)
        yTicks.append(double(k));
    axes->setTicks(0, xTicks);
    axes->setTicks(1, yTicks);
    axes->setTickLabels(0, xLabels);
    axes->setTickLabels(1, yLabels);
    axes->setColorbar(!own.contains(u"colorbarvisible"_s) || isOn(own.value(u"colorbarvisible"_s)));
    if (limits)
        axes->setColorLimits(*limits);
    for (const QString &which : {u"title"_s, u"xlabel"_s, u"ylabel"_s}) {
        if (own.contains(which))
            axes->setText(which, own.value(which).toString());
    }
    return {};
}

QString Figure::contour(const QVariantList &args, bool filled)
{
    const QString name = filled ? u"contourf"_s : u"contour"_s;
    if (args.isEmpty() || (!isMatrix(args[0]) && !(args.size() >= 3 && isMatrix(args[2]))))
        return u"%1 needs a matrix of values, such as %1(peaks(30))"_s.arg(name);
    qsizetype i = 0;
    const QVariant *xArg = nullptr;
    const QVariant *yArg = nullptr;
    if (args.size() >= 3 && isData(args[0]) && isData(args[1]) && isMatrix(args[2])) {
        xArg = &args[0];
        yArg = &args[1];
        i = 2;
    }
    QList<QList<double>> matrix;
    if (const QString error = matrixOf(args[i++], &matrix); !error.isEmpty())
        return error;
    const qsizetype rowCount = matrix.size();
    const qsizetype columnCount = matrix.first().size();
    if (rowCount < 2 || columnCount < 2)
        return u"%1 needs at least 2 by 2 values"_s.arg(name);
    Contours::Grid grid;
    if (xArg) {
        if (const QString error = placesOf(*xArg, columnCount, true, &grid.x); !error.isEmpty())
            return error;
        if (const QString error = placesOf(*yArg, rowCount, false, &grid.y); !error.isEmpty())
            return error;
    } else {
        for (qsizetype c = 1; c <= columnCount; ++c)
            grid.x.append(double(c));
        for (qsizetype r = 1; r <= rowCount; ++r)
            grid.y.append(double(r));
    }
    for (const QList<double> &row : std::as_const(matrix))
        grid.z.append(row);
    double zMin = std::numeric_limits<double>::infinity();
    double zMax = -zMin;
    for (double z : std::as_const(grid.z)) {
        if (num::isfinite(z)) {
            zMin = std::min(zMin, z);
            zMax = std::max(zMax, z);
        }
    }
    if (!(zMin <= zMax))
        return u"%1 needs some finite values"_s.arg(name);

    // Levels: how many, or which.
    QList<double> levels;
    bool chosen = false;
    if (i < args.size() && isNumber(args[i])) {
        if (!isWholeNumber(args[i]) || args[i].toDouble() < 1 || args[i].toDouble() > 1000)
            return u"The number of levels is a whole number from 1 to 1000"_s;
        levels = Contours::levels(zMin, zMax, args[i++].toInt());
        chosen = true;
    } else if (i < args.size() && isList(args[i])) {
        const auto given = vector(args[i++]);
        if (!given || given->isEmpty())
            return u"The levels are a list of numbers"_s;
        levels = *given;
        chosen = true;
    }
    std::optional<LineSpec> spec;
    if (i < args.size() && isText(args[i])) {
        static const QStringList names{u"levellist"_s, u"levelstep"_s, u"showtext"_s, u"linecolor"_s};
        if (!names.contains(args[i].toString().toLower())) {
            spec = lineSpec(args[i].toString());
            if (spec)
                ++i;
        }
    }
    QVariantMap own;
    QVariantList rest;
    if (const QString error = splitOptions(args, i, {u"levellist"_s, u"levelstep"_s, u"showtext"_s, u"linecolor"_s},
                                           &own, &rest);
        !error.isEmpty()) {
        return error;
    }
    if (own.contains(u"levellist"_s)) {
        const auto given = vector(own.value(u"levellist"_s));
        if (!given || given->isEmpty())
            return u"LevelList is a list of numbers"_s;
        levels = *given;
        chosen = true;
    }
    if (own.contains(u"levelstep"_s)) {
        const double step = own.value(u"levelstep"_s).toDouble();
        if (!(step > 0) || (zMax - zMin) / step > 1000)
            return u"LevelStep needs a positive number, at most 1000 levels apart"_s;
        levels.clear();
        for (double v = num::ceil(zMin / step) * step; v <= zMax; v += step)
            levels.append(num::round(v / step) * step);
        chosen = true;
    }
    if (!chosen)
        levels = Contours::levels(zMin, zMax);
    for (double level : std::as_const(levels)) {
        if (!num::isfinite(level))
            return u"The levels need finite numbers"_s;
    }
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());

    Axes::Series series;
    series.kind = filled ? Axes::Kind::ContourFill : Axes::Kind::Contour;
    series.isData = true;
    series.colorValues = {zMin, zMax};
    const auto [xMin, xMax] = std::minmax_element(grid.x.cbegin(), grid.x.cend());
    const auto [yMin, yMax] = std::minmax_element(grid.y.cbegin(), grid.y.cend());
    series.extent = QRectF(QPointF(*xMin, *yMin), QPointF(*xMax, *yMax));
    // contourf draws its lines black, contour in the colormap's colors.
    if (filled)
        series.color = u"#000000"_s;
    // Thin lines, as MATLAB draws contours.
    series.lineWidth = filled ? 0.5 : 1;
    for (double level : std::as_const(levels)) {
        const QList<QPolygonF> lines = Contours::lines(grid, level);
        if (!lines.isEmpty())
            series.lines.append({level, lines});
    }
    if (filled) {
        // From below the lowest level up, each band colored by its lower
        // level, the first by the lowest value.
        QList<double> bounds{-std::numeric_limits<double>::infinity()};
        bounds.append(levels);
        bounds.append(std::numeric_limits<double>::infinity());
        for (qsizetype k = 0; k + 1 < bounds.size(); ++k) {
            const QList<QPolygonF> patches = Contours::band(grid, bounds[k], bounds[k + 1]);
            if (!patches.isEmpty())
                series.fills.append({k == 0 ? zMin : bounds[k], patches});
        }
    }
    if (spec) {
        apply(series, *spec);
        // A color in the spec colors the lines; a marker means nothing here.
        series.marker.clear();
    }
    if (own.contains(u"showtext"_s))
        series.showText = isOn(own.value(u"showtext"_s));
    if (own.contains(u"linecolor"_s)) {
        const QVariant value = own.value(u"linecolor"_s);
        const QString text = value.toString().toLower();
        if (isText(value) && text == u"none") {
            series.lineStyle = u"none"_s;
        } else if (isText(value) && text == u"flat") {
            series.color.clear();
        } else if (const auto color = colorOf(value)) {
            series.color = *color;
        } else {
            return u"%1 is not a color"_s.arg(value.toString());
        }
    }
    QList<Axes::Series> added{series};
    if (const QString error = applyOptions(added, rest, 0); !error.isEmpty())
        return error;
    Axes *axes = current();
    const bool fresh = !axes->hold() || axes->count() == 0;
    if (const QString error = axes->add(added, false); !error.isEmpty())
        return error;
    // MATLAB fits contours tightly.
    if (fresh)
        axes->setView(axes->limits(), axes->equal(), true);
    return {};
}

QString Figure::setColorbar(const QVariantList &args)
{
    bool shown = true;
    if (args.size() > 1)
        return u"colorbar takes \"on\" or \"off\""_s;
    if (args.size() == 1) {
        const QString value = args[0].toString().toLower();
        if (args[0].typeId() == QMetaType::Bool)
            shown = args[0].toBool();
        else if (value == u"off" || value == u"hide" || value == u"delete")
            shown = false;
        // On, or a place for it, which here is always to the right.
    }
    current()->setColorbar(shown);
    return {};
}

QString Figure::setColorLimits(const QVariant &value)
{
    QList<double> limits{Axes::Auto, Axes::Auto};
    if (isText(value)) {
        if (value.toString().toLower() != u"auto")
            return u"clim takes [low, high] or \"auto\""_s;
    } else {
        const auto given = vector(value);
        if (!given || given->size() != 2)
            return u"clim takes [low, high] or \"auto\""_s;
        for (int k = 0; k < 2; ++k)
            limits[k] = num::isinf((*given)[k]) ? Axes::Auto : (*given)[k];
        if (!num::isnan(limits[0]) && !num::isnan(limits[1]) && !(limits[0] < limits[1]))
            return u"clim needs low < high"_s;
    }
    current()->setColorLimits(limits);
    return {};
}

QVariantList Figure::colorLimits()
{
    const auto [low, high] = current()->colorRange();
    return {low, high};
}

QString Figure::setTicks(int axis, const QVariant &value)
{
    const QString name = axis == 0 ? u"xticks"_s : u"yticks"_s;
    QList<double> ticks;
    if (isText(value)) {
        if (value.toString().toLower() != u"auto")
            return u"%1 takes increasing numbers or \"auto\""_s.arg(name);
    } else {
        const auto given = vector(value);
        if (!given)
            return u"%1 takes increasing numbers or \"auto\""_s.arg(name);
        for (qsizetype k = 0; k < given->size(); ++k) {
            if (!num::isfinite((*given)[k]) || (k > 0 && !((*given)[k] > (*given)[k - 1])))
                return u"%1 takes increasing numbers or \"auto\""_s.arg(name);
        }
        ticks = *given;
        if (ticks.size() > 1000)
            return u"%1 takes at most 1000 ticks"_s.arg(name);
    }
    current()->setTicks(axis, ticks);
    return {};
}

QString Figure::setTickLabels(int axis, const QVariant &value)
{
    QStringList labels;
    if (isText(value)) {
        if (value.toString().toLower() != u"auto")
            labels = value.toString().split(u'\n');
    } else if (isList(value)) {
        for (const QVariant &item : value.toList())
            labels.append(isNumber(item) ? QString::number(item.toDouble(), 'g', 6) : item.toString());
    } else {
        return u"%1 takes a list of labels or \"auto\""_s.arg(axis == 0 ? u"xticklabels"_s : u"yticklabels"_s);
    }
    current()->setTickLabels(axis, labels);
    return {};
}

QVariantList Figure::ticks(int axis)
{
    QVariantList list;
    for (double tick : current()->ticks(axis))
        list.append(tick);
    return list;
}

QString Figure::plot3(const QVariantList &args)
{
    QList<Axes::Series> added;
    qsizetype i = 0;
    while (i < args.size() && isData(args[i])) {
        if (i + 2 >= args.size() || !isData(args[i + 1]) || !isData(args[i + 2]))
            return u"plot3 takes x, y and z, such as plot3(x, y, z)"_s;
        // Each a vector, or a matrix of a series per row; one row goes
        // with every row of the others.
        QList<QList<QList<double>>> xyz;
        for (int k = 0; k < 3; ++k) {
            const auto parsed = rows(args[i + k]);
            if (!parsed)
                return u"Expected numbers or arrays of them"_s;
            xyz.append(*parsed);
        }
        i += 3;
        const qsizetype count = std::max({xyz[0].size(), xyz[1].size(), xyz[2].size()});
        for (const auto &one : std::as_const(xyz)) {
            if (one.size() != 1 && one.size() != count)
                return u"x, y and z need as many rows, or one"_s;
        }
        std::optional<LineSpec> spec;
        if (i < args.size() && isText(args[i])) {
            spec = lineSpec(args[i].toString());
            if (spec)
                ++i;
        }
        for (qsizetype r = 0; r < count; ++r) {
            const QList<double> &x = xyz[0][xyz[0].size() == 1 ? 0 : r];
            const QList<double> &y = xyz[1][xyz[1].size() == 1 ? 0 : r];
            const QList<double> &z = xyz[2][xyz[2].size() == 1 ? 0 : r];
            if (x.size() != y.size() || x.size() != z.size())
                return u"x, y and z have %1, %2 and %3 values"_s.arg(x.size()).arg(y.size()).arg(z.size());
            Axes::Series series;
            series.isData = true;
            for (qsizetype k = 0; k < x.size(); ++k)
                series.points.append({x[k], y[k]});
            series.zs = z;
            if (spec)
                apply(series, *spec);
            added.append(series);
        }
    }
    if (added.isEmpty())
        return u"plot3 needs data, such as plot3(x, y, z)"_s;
    if (const QString error = applyOptions(added, args, i); !error.isEmpty())
        return error;
    return current()->add(added, false);
}

QString Figure::surface(const QVariantList &args, bool mesh)
{
    const QString name = mesh ? u"mesh"_s : u"surf"_s;
    if (args.isEmpty() || (!isMatrix(args[0]) && !(args.size() >= 3 && isMatrix(args[2]))))
        return u"%1 needs a matrix of heights, such as %1(peaks(30))"_s.arg(name);
    qsizetype i = 0;
    const QVariant *xArg = nullptr;
    const QVariant *yArg = nullptr;
    if (args.size() >= 3 && isData(args[0]) && isData(args[1]) && isMatrix(args[2])) {
        xArg = &args[0];
        yArg = &args[1];
        i = 2;
    }
    QList<QList<double>> z;
    if (const QString error = matrixOf(args[i++], &z); !error.isEmpty())
        return error;
    const qsizetype rowCount = z.size();
    const qsizetype columnCount = z.first().size();
    if (rowCount < 2 || columnCount < 2)
        return u"%1 needs at least 2 by 2 heights"_s.arg(name);
    // Colors from their own matrix, or the heights.
    QList<QList<double>> c = z;
    if (i < args.size() && isMatrix(args[i])) {
        if (const QString error = matrixOf(args[i++], &c); !error.isEmpty())
            return error;
        if (c.size() != rowCount || c.first().size() != columnCount)
            return u"The colors need as many rows and columns as the heights"_s;
    }
    // Where each point is: vectors across and down, or a matrix each.
    auto coordinate = [&](const QVariant *arg, bool across, QList<double> *out) -> QString {
        out->clear();
        if (!arg) {
            for (qsizetype r = 0; r < rowCount; ++r) {
                for (qsizetype k = 0; k < columnCount; ++k)
                    out->append(double(across ? k + 1 : r + 1));
            }
            return {};
        }
        if (isMatrix(*arg)) {
            QList<QList<double>> matrix;
            if (const QString error = matrixOf(*arg, &matrix); !error.isEmpty())
                return error;
            if (matrix.size() == rowCount && matrix.first().size() == columnCount) {
                for (const QList<double> &row : std::as_const(matrix))
                    out->append(row);
                return {};
            }
        }
        QList<double> places;
        if (const QString error = placesOf(*arg, across ? columnCount : rowCount, across, &places); !error.isEmpty())
            return error;
        for (qsizetype r = 0; r < rowCount; ++r) {
            for (qsizetype k = 0; k < columnCount; ++k)
                out->append(places[across ? k : r]);
        }
        return {};
    };
    QList<double> xs;
    QList<double> ys;
    if (const QString error = coordinate(xArg, true, &xs); !error.isEmpty())
        return error;
    if (const QString error = coordinate(yArg, false, &ys); !error.isEmpty())
        return error;

    Axes::Series series;
    series.kind = mesh ? Axes::Kind::Mesh : Axes::Kind::Surface;
    series.isData = true;
    series.columns = columnCount;
    for (qsizetype r = 0; r < rowCount; ++r) {
        for (qsizetype k = 0; k < columnCount; ++k) {
            series.points.append({xs[r * columnCount + k], ys[r * columnCount + k]});
            series.zs.append(z[r][k]);
            series.colorValues.append(c[r][k]);
        }
    }
    // surf: patches in the colormap's colors with black edges; mesh: the
    // edges in those colors over patches of the background.
    series.faceColor = mesh ? u"background"_s : u"flat"_s;
    series.edgeColor = mesh ? u"flat"_s : QString();
    series.lineWidth = 0.5;
    if (i < args.size() && isText(args[i])) {
        if (const auto spec = lineSpec(args[i].toString())) {
            apply(series, *spec);
            if (!spec->color.isEmpty())
                series.edgeColor = spec->color;
            ++i;
        }
    }
    QVariantMap own;
    QVariantList rest;
    if (const QString error = splitOptions(args, i, {u"facecolor"_s, u"edgecolor"_s}, &own, &rest); !error.isEmpty())
        return error;
    for (const QString &option : {u"facecolor"_s, u"edgecolor"_s}) {
        if (!own.contains(option))
            continue;
        const QVariant value = own.value(option);
        const QString text = value.toString().toLower();
        QString color;
        if (isText(value) && (text == u"flat" || text == u"interp" || text == u"none")) {
            color = text;
        } else if (const auto parsed = colorOf(value)) {
            color = *parsed;
        } else {
            return u"%1 is not a color, \"flat\", \"interp\" or \"none\""_s.arg(value.toString());
        }
        (option == u"facecolor" ? series.faceColor : series.edgeColor) = color;
    }
    QList<Axes::Series> added{series};
    if (const QString error = applyOptions(added, rest, 0); !error.isEmpty())
        return error;
    return current()->add(added, false);
}

QString Figure::setView(const QVariantList &args)
{
    QList<double> values;
    for (const QVariant &arg : args) {
        const auto parsed = vector(arg);
        if (!parsed)
            return u"view takes an azimuth and an elevation, such as view(45, 30), or 2 or 3"_s;
        values.append(*parsed);
    }
    double azimuth = Axes::DefaultAzimuth;
    double elevation = Axes::DefaultElevation;
    if (values.size() == 1 && values[0] == 2) {
        azimuth = 0;
        elevation = 90;
    } else if (values.size() == 2 && num::isfinite(values[0]) && num::isfinite(values[1])) {
        azimuth = values[0];
        elevation = std::clamp(values[1], -90.0, 90.0);
    } else if (!(values.size() == 1 && values[0] == 3)) {
        return u"view takes an azimuth and an elevation, such as view(45, 30), or 2 or 3"_s;
    }
    current()->setViewAngles(azimuth, elevation);
    return {};
}

QVariantList Figure::viewAngles()
{
    return {current()->azimuth(), current()->elevation()};
}

QString Figure::setShading(const QString &mode)
{
    const QString lower = mode.toLower();
    if (lower != u"flat" && lower != u"faceted" && lower != u"interp")
        return u"shading takes \"flat\", \"faceted\" or \"interp\""_s;
    current()->setShading(lower);
    return {};
}
