#include "AlgebraView.h"

#include "PlotStyle.h"
#include "core/Environment.h"
#include "core/Expression.h"
#include "core/Lexer.h"
#include "core/Linear.h"

#include <QCursor>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

// Grid lines about this far apart in 2D, in pixels.
constexpr qreal GridSpacing = 70;
// How near the pointer an arrow's tip must be to take it.
constexpr qreal Reach = 12;
// The most lines of a matrix' grid drawn either way.
constexpr int MaxGridLines = 200;

// MATLAB's viewmtx, as GraphView's 3D axes have it: across, up, and
// towards the viewer.
struct Rows
{
    double r[3][3];
};

Rows viewRows(double azimuth, double elevation)
{
    const double az = qDegreesToRadians(azimuth);
    const double el = qDegreesToRadians(elevation);
    return {{{std::cos(az), std::sin(az), 0},
             {-std::sin(el) * std::sin(az), std::sin(el) * std::cos(az), std::cos(el)},
             {std::cos(el) * std::sin(az), -std::cos(el) * std::cos(az), std::sin(el)}}};
}

QString number(double value)
{
    return QString::number(std::fabs(value) < 1e-12 ? 0.0 : value, 'g', 12);
}

const QString Subscripts[3] = {u"₁"_s, u"₂"_s, u"₃"_s};

using Point = std::array<double, 3>;

Point operator+(const Point &a, const Point &b)
{
    return {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
}

Point operator-(const Point &a, const Point &b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Point operator*(const Point &a, double k)
{
    return {a[0] * k, a[1] * k, a[2] * k};
}

double dot(const Point &a, const Point &b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Point cross(const Point &a, const Point &b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

double length(const Point &a)
{
    return std::sqrt(dot(a, a));
}

Point unit(const Point &a)
{
    return a * (1 / length(a));
}

// (1, 2) or (1, 2, 3).
QString pointText(const Point &p, int size)
{
    QStringList parts;
    for (int i = 0; i < size; ++i)
        parts.append(number(p[size_t(i)]));
    return u'(' + parts.join(u", "_s) + u')';
}

// n · (x, y, z) = d, written out: 2x − y + z = 3.
QString equation(const Point &n, double d)
{
    // Scaled so the largest coefficient is about 1 when they are not
    // whole numbers.
    QString text;
    const char *names[3] = {"x", "y", "z"};
    for (int i = 0; i < 3; ++i) {
        const double c = std::fabs(n[size_t(i)]) < 1e-12 ? 0 : n[size_t(i)];
        if (c == 0)
            continue;
        const QString magnitude = std::fabs(c) == 1 ? QString() : number(std::fabs(c));
        if (text.isEmpty())
            text = (c < 0 ? u"−"_s : QString()) + magnitude + QLatin1StringView(names[i]);
        else
            text += (c < 0 ? u" − "_s : u" + "_s) + magnitude + QLatin1StringView(names[i]);
    }
    return text + u" = "_s + number(d);
}

// line(p, q): the kind and the text of each argument.
struct ConstructionText
{
    QString name; // P of P = point([1, 2]); empty for none
    QString kind;
    QStringList arguments;

    // Written again, with the arguments given.
    QString text(const QStringList &with) const
    {
        const QString call = u"%1(%2)"_s.arg(kind, with.join(u", "_s));
        return name.isEmpty() ? call : u"%1 = %2"_s.arg(name, call);
    }
};

const QStringList &constructionKinds()
{
    static const QStringList kinds = {u"point"_s,     u"line"_s,     u"plane"_s, u"span"_s,
                                      u"intersect"_s, u"midpoint"_s, u"foot"_s};
    return kinds;
}

// [1, 2] or [1; -2.5]: numbers only, which a drag may write again.
bool isVectorLiteral(const QString &text)
{
    QList<Token> tokens;
    try {
        tokens = tokenize(text, false);
    } catch (...) {
        return false;
    }
    if (tokens.isEmpty() || tokens.first().type != Token::LeftBracket)
        return false;
    for (const Token &token : std::as_const(tokens)) {
        const bool fine = token.type == Token::Number || token.type == Token::LeftBracket
                          || token.type == Token::RightBracket || token.type == Token::Comma
                          || token.type == Token::Semicolon || token.type == Token::End
                          || (token.type == Token::Operator && (token.text == u"-"_s || token.text == u"+"_s));
        if (!fine)
            return false;
    }
    return true;
}

std::optional<ConstructionText> splitConstruction(const QString &text)
{
    QList<Token> tokens;
    try {
        tokens = tokenize(text, true);
    } catch (...) {
        return std::nullopt;
    }
    while (!tokens.isEmpty() && tokens.last().type == Token::End)
        tokens.removeLast();
    ConstructionText result;
    // P = point(…): a name for it, to use in other constructions.
    if (tokens.size() > 2 && tokens[0].type == Token::Identifier && tokens[1].type == Token::Assign) {
        result.name = tokens[0].text;
        tokens.remove(0, 2);
    }
    if (tokens.size() < 3 || tokens[0].type != Token::Identifier || !constructionKinds().contains(tokens[0].text)
        || tokens[1].type != Token::LeftParen || tokens.last().type != Token::RightParen) {
        return std::nullopt;
    }
    result.kind = tokens[0].text;
    int depth = 0;
    int start = tokens[1].position + 1;
    for (qsizetype i = 1; i < tokens.size(); ++i) {
        const Token &token = tokens[i];
        if (token.type == Token::LeftParen || token.type == Token::LeftBracket) {
            ++depth;
        } else if (token.type == Token::RightParen || token.type == Token::RightBracket) {
            --depth;
            // The call's parenthesis closes before the end: point(p) + 1.
            if (depth == 0 && i != tokens.size() - 1)
                return std::nullopt;
        } else if (depth == 1 && token.type == Token::Comma) {
            result.arguments.append(text.mid(start, token.position - start).trimmed());
            start = token.position + 1;
        }
    }
    result.arguments.append(text.mid(start, tokens.last().position - start).trimmed());
    return result;
}

} // namespace

AlgebraView::AlgebraView(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    setAntialiasing(true);
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
    connect(this, &AlgebraView::styleChanged, this, &AlgebraView::scheduleRefresh);
}

void AlgebraView::setCalculator(Calculator *calculator)
{
    if (m_calculator == calculator)
        return;
    if (m_calculator)
        disconnect(m_calculator, nullptr, this, nullptr);
    m_calculator = calculator;
    if (m_calculator) {
        connect(m_calculator, &Calculator::evaluated, this, &AlgebraView::scheduleRefresh);
        connect(m_calculator, &Calculator::formatChanged, this, &AlgebraView::scheduleRefresh);
        // A new or loaded session resets the lists.
        connect(m_calculator->variables(), &QAbstractItemModel::modelReset, this, &AlgebraView::scheduleRefresh);
    }
    emit calculatorChanged();
    refresh();
}

void AlgebraView::setConstructions(const QStringList &constructions)
{
    if (m_constructionTexts == constructions)
        return;
    m_constructionTexts = constructions;
    emit constructionsChanged();
    refresh();
}

bool AlgebraView::isConstruction(const QString &text) const
{
    const std::optional<ConstructionText> split = splitConstruction(text.trimmed());
    // A function of the user's by that name is theirs.
    return split && !(m_calculator && m_calculator->environment().isFunction(split->kind));
}

QString AlgebraView::constructionError(const QString &text) const
{
    return build(text.trimmed(), m_constructions).error;
}

AlgebraView::Construction AlgebraView::build(const QString &text, const QList<Construction> &before) const
{
    Construction c;
    c.text = text;
    try {
        const std::optional<ConstructionText> split = splitConstruction(text);
        if (!split)
            throw CalcError{tr("Constructions are point(p), line(p, q), plane(p, q, r), span(u), span(u, w), "
                               "intersect(a, b), midpoint(p, q) and foot(p, a)"),
                            0};
        c.name = split->name;
        c.call = split->kind;
        c.kind = split->kind;
        c.arguments = split->arguments;
        const QStringList &arguments = split->arguments;
        const auto [fewest, most] = c.call == u"point"_s                          ? std::pair{1, 1}
                                    : c.call == u"plane"_s                        ? std::pair{3, 3}
                                    : c.call == u"span"_s                         ? std::pair{1, 2}
                                                                                  : std::pair{2, 2};
        if (arguments.size() < fewest || arguments.size() > most || arguments.contains(QString())) {
            throw CalcError{c.call == u"span"_s  ? tr("span takes one or two vectors")
                            : c.call == u"foot"_s ? tr("foot takes a point and a line or plane")
                            : c.call == u"intersect"_s ? tr("intersect takes two lines or planes")
                                                        : tr("%1 takes %n point(s)", nullptr, fewest).arg(c.call),
                            0};
        }
        if (!m_calculator)
            throw CalcError{QString(), 0};
        Environment &env = m_calculator->environment();
        if (!c.name.isEmpty()) {
            if (env.hasVariable(c.name) || env.isFunction(c.name))
                throw CalcError{tr("%1 is a variable already").arg(c.name), 0};
            for (const Construction &other : before) {
                if (other.name == c.name && other.text != text)
                    throw CalcError{tr("%1 names another construction").arg(c.name), 0};
            }
        }
        // The named constructions before it: points stand for their
        // vectors, lines and planes for themselves.
        QHash<QString, Value> frame;
        QHash<QString, const Construction *> shapes;
        for (const Construction &other : before) {
            if (other.name.isEmpty() || !other.error.isEmpty() || other.text == text)
                continue;
            shapes.insert(other.name, &other);
            if (other.kind == u"point"_s) {
                QList<Number> elements;
                for (int i = 0; i < other.size; ++i)
                    elements.append(Number(other.points[0][size_t(i)]));
                frame.insert(other.name, Value::vector(elements));
            }
        }
        // A line or plane the argument names, spans as lines and planes
        // through the origin.
        struct Shape
        {
            bool plane = false;
            Point at{};
            Point u{};
            Point w{};
        };
        auto shapeOf = [&](const QString &argument) -> std::optional<Shape> {
            const Construction *other = shapes.value(argument);
            if (!other || other->kind == u"point"_s)
                return std::nullopt;
            if (other->kind == u"line"_s)
                return Shape{false, other->points[0], other->points[1] - other->points[0], {}};
            if (other->kind == u"plane"_s)
                return Shape{true, other->points[0], other->points[1] - other->points[0],
                             other->points[2] - other->points[0]};
            if (other->points.size() == 2 && length(cross(other->points[0], other->points[1])) > 1e-12)
                return Shape{true, {0, 0, 0}, other->points[0], other->points[1]};
            return Shape{false, {0, 0, 0}, other->points[0], {}};
        };
        auto pointOf = [&](qsizetype k) {
            const QString &argument = arguments[k];
            const Value value = env.evaluateWith(parseExpression(argument, env.callPredicate()), frame);
            if (!value.isVector() || (value.size() != 2 && value.size() != 3) || value.hasUnit())
                throw CalcError{tr("%1 is not a vector of two or three numbers").arg(argument), 0};
            if (!c.points.isEmpty() && value.size() != c.size)
                throw CalcError{tr("The vectors of %1 differ in length").arg(c.call), 0};
            c.size = int(value.size());
            Point p{num::toDouble(value.at(0)), num::toDouble(value.at(1)),
                    c.size == 3 ? num::toDouble(value.at(2)) : 0};
            if (!std::isfinite(p[0] + p[1] + p[2]))
                throw CalcError{tr("%1 is not finite").arg(argument), 0};
            // What a drag moves: a vector written out, or a plain variable.
            if (c.call == u"point"_s || c.call == u"line"_s || c.call == u"plane"_s || c.call == u"midpoint"_s) {
                if (isVectorLiteral(argument))
                    c.handles.append({int(k), QString(), p});
                else if (m_calculator->isPlainValue(argument) && !frame.contains(argument))
                    c.handles.append({int(k), argument, p});
            }
            return p;
        };
        const double tiny = 1e-12;
        if (c.call == u"intersect"_s || c.call == u"foot"_s) {
            const std::optional<Shape> b = shapeOf(arguments[1]);
            if (!b)
                throw CalcError{tr("%1 is not the name of a line or plane").arg(arguments[1]), 0};
            std::optional<Shape> a;
            Point p{};
            if (c.call == u"foot"_s) {
                p = pointOf(0);
                c.points.clear();
            } else if (!(a = shapeOf(arguments[0]))) {
                throw CalcError{tr("%1 is not the name of a line or plane").arg(arguments[0]), 0};
            }
            const Construction *named = shapes.value(arguments[1]);
            c.size = std::max(c.size, named->size);
            if (a)
                c.size = std::max(c.size, shapes.value(arguments[0])->size);
            if (c.call == u"foot"_s) {
                // The nearest point of the line or plane.
                Point foot;
                if (b->plane) {
                    const Point n = unit(cross(b->u, b->w));
                    foot = p - n * dot(p - b->at, n);
                } else {
                    const Point d = unit(b->u);
                    foot = b->at + d * dot(p - b->at, d);
                }
                c.kind = u"point"_s;
                c.points = {foot};
                c.info = tr("%1 · distance %2").arg(pointText(foot, c.size), number(length(p - foot)));
            } else if (!a->plane && !b->plane) {
                // p + s u = q + t v, by least squares; on both if near.
                const Point r = b->at - a->at;
                const double uu = dot(a->u, a->u), uv = dot(a->u, b->u), vv = dot(b->u, b->u);
                const double det = uu * vv - uv * uv;
                if (std::fabs(det) < tiny * uu * vv)
                    throw CalcError{tr("The lines are parallel"), 0};
                const double s = (dot(r, a->u) * vv - dot(r, b->u) * uv) / det;
                const double t = (dot(r, a->u) * uv - dot(r, b->u) * uu) / det;
                const Point onA = a->at + a->u * s;
                const Point onB = b->at + b->u * t;
                if (length(onA - onB) > 1e-9 * std::max(1.0, length(onA)))
                    throw CalcError{tr("The lines do not meet"), 0};
                c.kind = u"point"_s;
                c.points = {onA};
                c.info = pointText(onA, c.size);
            } else if (a->plane != b->plane) {
                const Shape &line = a->plane ? *b : *a;
                const Shape &plane = a->plane ? *a : *b;
                const Point n = cross(plane.u, plane.w);
                const double along = dot(n, line.u);
                if (std::fabs(along) < tiny * length(n) * length(line.u))
                    throw CalcError{tr("The line runs along the plane"), 0};
                const Point meet = line.at + line.u * (dot(n, plane.at - line.at) / along);
                c.kind = u"point"_s;
                c.points = {meet};
                c.info = pointText(meet, 3);
            } else {
                const Point n1 = cross(a->u, a->w);
                const Point n2 = cross(b->u, b->w);
                const Point d = cross(n1, n2);
                if (length(d) < tiny * length(n1) * length(n2))
                    throw CalcError{tr("The planes are parallel"), 0};
                // The point of the line nearest the origin.
                const double h1 = dot(n1, a->at), h2 = dot(n2, b->at);
                const Point at = (cross(n2, d) * h1 + cross(d, n1) * h2) * (1 / dot(d, d));
                c.kind = u"line"_s;
                c.size = 3;
                c.points = {at, at + d};
                c.info = tr("through %1, along %2").arg(pointText(at, 3), pointText(d, 3));
            }
            return c;
        }
        for (qsizetype k = 0; k < arguments.size(); ++k)
            c.points.append(pointOf(k));
        if (c.call == u"midpoint"_s) {
            c.kind = u"point"_s;
            c.points = {(c.points[0] + c.points[1]) * 0.5};
            c.info = pointText(c.points[0], c.size);
        } else if (c.kind == u"point"_s) {
            c.info = pointText(c.points[0], c.size);
        } else if (c.kind == u"line"_s) {
            const Point d = c.points[1] - c.points[0];
            if (length(d) < tiny)
                throw CalcError{tr("The points of a line need to differ"), 0};
            c.info = tr("through %1, along %2").arg(pointText(c.points[0], c.size), pointText(d, c.size));
        } else if (c.kind == u"plane"_s) {
            if (c.size != 3)
                throw CalcError{tr("A plane needs points of three numbers"), 0};
            const Point n = cross(c.points[1] - c.points[0], c.points[2] - c.points[0]);
            if (length(n) < tiny)
                throw CalcError{tr("The points of a plane must not lie on one line"), 0};
            c.info = equation(n, dot(n, c.points[0]));
        } else {
            for (const Point &p : std::as_const(c.points)) {
                if (length(p) < tiny)
                    throw CalcError{tr("span needs vectors other than zero"), 0};
            }
            const bool two = c.points.size() == 2 && length(cross(c.points[0], c.points[1])) > tiny;
            if (!two)
                c.info = tr("the line along %1").arg(pointText(c.points[0], c.size));
            else if (c.size == 2)
                c.info = tr("the whole plane");
            else
                c.info = equation(cross(c.points[0], c.points[1]), 0);
        }
    } catch (const CalcError &error) {
        c.error = error.message;
        c.info = error.message;
        c.points.clear();
        c.handles.clear();
    }
    return c;
}

void AlgebraView::setMode(const QString &mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    emit modeChanged();
    refresh();
    fit();
}

bool AlgebraView::threeD() const
{
    if (m_mode == u"3d"_s)
        return true;
    if (m_mode == u"2d"_s)
        return false;
    return std::any_of(m_objects.cbegin(), m_objects.cend(),
                       [](const Object &object) { return object.shown && object.size == 3; })
           || std::any_of(m_constructions.cbegin(), m_constructions.cend(), [](const Construction &c) {
                  return c.shown && c.error.isEmpty() && c.size == 3;
              });
}

void AlgebraView::setShown(const QString &name, bool shown)
{
    if (shown == !m_hidden.contains(name))
        return;
    if (shown)
        m_hidden.remove(name);
    else
        m_hidden.insert(name);
    emit hiddenChanged();
    emit hiddenEdited();
    refresh();
}

QStringList AlgebraView::hidden() const
{
    QStringList names(m_hidden.cbegin(), m_hidden.cend());
    names.sort();
    return names;
}

void AlgebraView::setHidden(const QStringList &hidden)
{
    const QSet<QString> names(hidden.cbegin(), hidden.cend());
    if (names == m_hidden)
        return;
    m_hidden = names;
    emit hiddenChanged();
    refresh();
}

// Many changes at once, a session loading say, refresh once.
void AlgebraView::scheduleRefresh()
{
    if (m_refreshPending)
        return;
    m_refreshPending = true;
    QMetaObject::invokeMethod(this, &AlgebraView::refresh, Qt::QueuedConnection);
}

void AlgebraView::refresh()
{
    m_refreshPending = false;
    QList<Object> objects;
    if (m_calculator) {
        for (const auto &[name, value] : m_calculator->variableValues()) {
            Object object;
            object.name = name;
            object.value = value;
            if (value.isVector() && (value.size() == 2 || value.size() == 3)) {
                object.size = int(value.size());
            } else if (value.isSquare() && (value.rows() == 2 || value.rows() == 3)) {
                object.matrix = true;
                object.size = int(value.rows());
            } else {
                continue;
            }
            bool finite = true;
            for (qsizetype i = 0; i < value.size(); ++i)
                finite = finite && num::isfinite(value.at(i));
            if (!finite)
                continue;
            object.shown = !m_hidden.contains(name);
            object.plain = m_calculator->isPlainValue(name);
            objects.append(object);
        }
    }
    std::sort(objects.begin(), objects.end(), [](const Object &a, const Object &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    // Colors in the order names come, and for names that come at once in
    // the order they are listed, so the same steps give the same colors.
    for (Object &object : objects) {
        if (!m_colorIndex.contains(object.name))
            m_colorIndex.insert(object.name, int(m_colorIndex.size()));
        object.color = m_colors.isEmpty() ? QColor(0x1b, 0x7c, 0xed)
                                          : m_colors[m_colorIndex.value(object.name) % m_colors.size()];
    }

    // Something new, unless it is being dragged into being, is brought
    // into view.
    QSet<QString> before;
    for (const Object &object : std::as_const(m_objects))
        before.insert(object.name);
    bool added = false;
    for (const Object &object : std::as_const(objects))
        added = added || !before.contains(object.name);
    QList<Construction> constructions;
    for (const QString &text : std::as_const(m_constructionTexts)) {
        Construction c = build(text, constructions);
        if (!m_colorIndex.contains(text))
            m_colorIndex.insert(text, int(m_colorIndex.size()));
        c.color = m_colors.isEmpty() ? QColor(0x1b, 0x7c, 0xed) : m_colors[m_colorIndex.value(text) % m_colors.size()];
        c.shown = !m_hidden.contains(text);
        added = added || !std::any_of(m_constructions.cbegin(), m_constructions.cend(),
                                      [&text](const Construction &old) { return old.text == text; });
        constructions.append(c);
    }
    const bool was3D = threeD();
    m_objects = objects;
    m_constructions = constructions;

    m_objectList.clear();
    const bool space = threeD();
    for (const Object &object : std::as_const(m_objects)) {
        QString info;
        if (!object.matrix) {
            info = u"length %1"_s.arg(m_calculator->formatShort(Linear::norm(object.value)));
        } else {
            info = u"det %1"_s.arg(m_calculator->formatShort(Linear::determinant(object.value)));
            try {
                QStringList values;
                for (Number lambda : Linear::eigenvalues(object.value))
                    values.append(m_calculator->formatShort(lambda));
                info += u" · λ %1"_s.arg(values.join(u", "_s));
            } catch (const CalcError &) {
                info += u" · complex eigenvalues"_s;
            }
        }
        m_objectList.append(QVariantMap{
            {u"name"_s, object.name},
            {u"text"_s, m_calculator->formatShort(object.value)},
            {u"kind"_s, object.matrix ? u"matrix"_s : u"vector"_s},
            {u"size"_s, object.size},
            {u"color"_s, object.color},
            {u"shown"_s, object.shown},
            {u"plain"_s, object.plain},
            {u"drawn"_s, object.size == 2 || space},
            {u"info"_s, info},
        });
    }
    for (const Construction &c : std::as_const(m_constructions)) {
        m_objectList.append(QVariantMap{
            {u"name"_s, c.text},
            {u"text"_s, QString()},
            {u"kind"_s, u"construction"_s},
            {u"size"_s, c.size},
            {u"color"_s, c.color},
            {u"shown"_s, c.shown},
            {u"plain"_s, false},
            {u"drawn"_s, c.error.isEmpty() && (c.size == 2 || space)},
            {u"info"_s, c.info},
            {u"error"_s, c.error},
        });
    }
    emit objectsChanged();
    if (m_gesture != Gesture::Drag && (!m_fitted || added || was3D != space))
        fit();
    emit viewChanged();
    update();
}

QList<AlgebraView::Tip> AlgebraView::tips() const
{
    QList<Tip> result;
    const bool space = threeD();
    for (const Object &object : m_objects) {
        if (!object.shown || (object.size == 3 && !space))
            continue;
        const int columns = object.matrix ? object.size : 1;
        for (int c = 0; c < columns; ++c) {
            Tip tip;
            tip.name = object.name;
            tip.column = object.matrix ? c : -1;
            for (int r = 0; r < object.size; ++r)
                tip.point[r] = object.matrix ? num::toDouble(object.value.at(r, c)) : num::toDouble(object.value.at(r));
            tip.color = object.color;
            tip.plain = object.plain;
            result.append(tip);
        }
    }
    // The points of constructions that a drag moves.
    for (qsizetype k = 0; k < m_constructions.size(); ++k) {
        const Construction &c = m_constructions[k];
        if (!c.shown || !c.error.isEmpty() || (c.size == 3 && !space))
            continue;
        for (qsizetype h = 0; h < c.handles.size(); ++h) {
            const Handle &handle = c.handles[h];
            Tip tip;
            tip.name = handle.variable.isEmpty() ? c.text : handle.variable;
            tip.construction = int(k);
            tip.handle = int(h);
            std::copy(handle.point.cbegin(), handle.point.cend(), std::begin(tip.point));
            tip.color = c.color;
            tip.plain = true;
            result.append(tip);
        }
    }
    return result;
}

std::optional<AlgebraView::Tip> AlgebraView::tipAt(QPointF pixel) const
{
    const QList<Tip> found = tips();
    std::optional<Tip> best;
    qreal nearest = Reach;
    // The last drawn lies on top: vectors after matrices.
    for (auto tip = found.crbegin(); tip != found.crend(); ++tip) {
        const qreal distance = QLineF(toPixel(tip->point[0], tip->point[1], tip->point[2]), pixel).length();
        if (distance < nearest) {
            nearest = distance;
            best = *tip;
        }
    }
    return best;
}

QPointF AlgebraView::toPixel(double x, double y, double z) const
{
    if (!threeD())
        return {width() / 2 + (x - m_center.x()) * m_scale, height() / 2 - (y - m_center.y()) * m_scale};
    const Rows rows = viewRows(m_azimuth, m_elevation);
    const double u[3] = {x, y, z};
    double screen[2] = {0, 0};
    for (int r = 0; r < 2; ++r)
        screen[r] = rows.r[r][0] * u[0] + rows.r[r][1] * u[1] + rows.r[r][2] * u[2];
    const double s = scale3D();
    return {width() / 2 + screen[0] * s, height() / 2 - screen[1] * s};
}

double AlgebraView::scale3D() const
{
    return std::min(width(), height()) * 0.42 / m_extent * m_zoom3D;
}

QPointF AlgebraView::fromPixel(QPointF pixel) const
{
    return {m_center.x() + (pixel.x() - width() / 2) / m_scale, m_center.y() - (pixel.y() - height() / 2) / m_scale};
}

double AlgebraView::gridStep() const
{
    return threeD() ? PlotStyle::niceStep(m_extent / 4) : PlotStyle::niceStep(GridSpacing / m_scale);
}

void AlgebraView::fit()
{
    if (width() <= 0 || height() <= 0)
        return;
    m_fitted = true;
    const bool space = threeD();
    // What is shown, the origin and the unit square around it.
    double low[2] = {-1, -1};
    double high[2] = {1, 1};
    double extent = 1;
    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || (object.size == 3 && !space))
            continue;
        QList<QList<double>> points;
        const int columns = object.matrix ? object.size : 1;
        QList<double> sum(object.size, 0);
        for (int c = 0; c < columns; ++c) {
            QList<double> point;
            for (int r = 0; r < object.size; ++r) {
                point.append(object.matrix ? num::toDouble(object.value.at(r, c)) : num::toDouble(object.value.at(r)));
                sum[r] += point.last();
            }
            points.append(point);
        }
        if (object.matrix)
            points.append(sum);
        for (const QList<double> &point : std::as_const(points)) {
            for (int a = 0; a < point.size(); ++a) {
                extent = std::max(extent, std::fabs(point[a]));
                if (a < 2) {
                    low[a] = std::min(low[a], point[a]);
                    high[a] = std::max(high[a], point[a]);
                }
            }
        }
    }
    for (const Construction &c : std::as_const(m_constructions)) {
        if (!c.shown || (c.size == 3 && !space))
            continue;
        for (const Point &p : c.points) {
            for (int a = 0; a < 3; ++a) {
                extent = std::max(extent, std::fabs(p[size_t(a)]));
                if (a < 2) {
                    low[a] = std::min(low[a], p[size_t(a)]);
                    high[a] = std::max(high[a], p[size_t(a)]);
                }
            }
        }
    }
    if (space) {
        const double step = PlotStyle::niceStep(extent / 4);
        m_extent = std::ceil(extent / step - 1e-9) * step;
        m_zoom3D = 1;
    } else {
        const double dx = (high[0] - low[0]) * 1.3;
        const double dy = (high[1] - low[1]) * 1.3;
        m_scale = std::min(width() / dx, height() / dy);
        m_center = QPointF((low[0] + high[0]) / 2, (low[1] + high[1]) / 2);
    }
    emit viewChanged();
    update();
}

void AlgebraView::resetView()
{
    m_azimuth = -37.5;
    m_elevation = 30;
    fit();
}

void AlgebraView::zoomAt(double factor, QPointF pixel)
{
    if (threeD()) {
        m_zoom3D = std::clamp(m_zoom3D * factor, 0.1, 20.0);
    } else {
        const QPointF anchor = fromPixel(pixel);
        m_scale = std::clamp(m_scale * factor, 1e-6, 1e9);
        // The point under the pointer stays there.
        m_center = anchor - QPointF((pixel.x() - width() / 2) / m_scale, -(pixel.y() - height() / 2) / m_scale);
    }
    emit viewChanged();
    update();
}

void AlgebraView::zoomIn()
{
    zoomAt(1.25, QPointF(width() / 2, height() / 2));
}

void AlgebraView::zoomOut()
{
    zoomAt(0.8, QPointF(width() / 2, height() / 2));
}

// The tip goes where the pointer is, to a tenth of a grid step; in 3D it
// moves in the plane facing the viewer through where it was.
void AlgebraView::drag(const Tip &tip, QPointF pixel)
{
    const auto object = std::find_if(m_objects.cbegin(), m_objects.cend(),
                                     [&tip](const Object &o) { return o.name == tip.name; });
    // A vector written out in a construction: its text changes.
    const bool written = tip.construction >= 0 && tip.construction < m_constructions.size()
                         && m_constructions[tip.construction].handles.value(tip.handle).variable.isEmpty();
    if (!m_calculator || (object == m_objects.cend() && !written))
        return;
    const int n = written ? m_constructions[tip.construction].size : object->size;
    const double snap = gridStep() / 10;
    double at[3] = {m_pressPoint[0], m_pressPoint[1], m_pressPoint[2]};
    if (threeD()) {
        const Rows rows = viewRows(m_azimuth, m_elevation);
        const QPointF delta = pixel - m_pressPos;
        const double s = scale3D();
        for (int i = 0; i < 3; ++i)
            at[i] += (delta.x() * rows.r[0][i] - delta.y() * rows.r[1][i]) / s;
    } else {
        const QPointF p = fromPixel(pixel);
        at[0] = p.x();
        at[1] = p.y();
    }
    bool same = true;
    for (int i = 0; i < n; ++i) {
        at[i] = std::round(at[i] / snap) * snap;
        same = same && std::fabs(at[i] - m_dragged.point[i]) < snap / 2;
    }
    if (same)
        return;
    for (int i = 0; i < n; ++i)
        m_dragged.point[i] = at[i];
    if (written) {
        const Construction &c = m_constructions[tip.construction];
        const Handle &handle = c.handles[tip.handle];
        QStringList parts;
        for (int i = 0; i < n; ++i)
            parts.append(number(at[i]));
        // A column stays one.
        const bool column = c.arguments.value(handle.argument).contains(u';');
        QStringList arguments = c.arguments;
        arguments[handle.argument] = u'[' + parts.join(column ? u"; "_s : u", "_s) + u']';
        const std::optional<ConstructionText> split = splitConstruction(c.text);
        if (!split)
            return;
        const QString text = split->text(arguments);
        // The same color and place in the list as before.
        m_colorIndex.insert(text, m_colorIndex.value(c.text));
        m_constructionTexts[tip.construction] = text;
        emit constructionsChanged();
        emit constructionsEdited();
        refresh();
        return;
    }
    const Value &value = object->value;
    QString text;
    if (tip.column < 0) {
        QStringList parts;
        for (int i = 0; i < n; ++i)
            parts.append(number(at[i]));
        text = u'[' + parts.join(value.rows() == 1 ? u", "_s : u"; "_s) + u']';
    } else {
        QStringList rows;
        for (int r = 0; r < n; ++r) {
            QStringList row;
            for (int c = 0; c < n; ++c)
                row.append(number(c == tip.column ? at[r] : num::toDouble(value.at(r, c))));
            rows.append(row.join(u", "_s));
        }
        text = u'[' + rows.join(u"; "_s) + u']';
    }
    // A plain value of the environment's own changes without a new
    // result, so the view looks again itself.
    if (m_calculator->setVariable(tip.name, text).isEmpty())
        scheduleRefresh();
}

void AlgebraView::addVectorAt(QPointF pixel)
{
    if (!m_calculator)
        return;
    const double snap = gridStep() / 2;
    QList<double> at;
    if (threeD()) {
        const Rows rows = viewRows(m_azimuth, m_elevation);
        const double s = scale3D();
        for (int i = 0; i < 3; ++i)
            at.append(((pixel.x() - width() / 2) * rows.r[0][i] - (pixel.y() - height() / 2) * rows.r[1][i]) / s);
    } else {
        const QPointF p = fromPixel(pixel);
        at = {p.x(), p.y()};
    }
    QStringList parts;
    for (double v : std::as_const(at))
        parts.append(number(std::round(v / snap) * snap));
    // The first free of u, v, w, then v1, v2 and on.
    auto free = [this](const QString &name) {
        return !m_calculator->isVariable(name) && !m_calculator->environment().isFunction(name);
    };
    QString name;
    for (const QString &candidate : {u"u"_s, u"v"_s, u"w"_s}) {
        if (free(candidate)) {
            name = candidate;
            break;
        }
    }
    for (int k = 1; name.isEmpty(); ++k) {
        if (free(u"v%1"_s.arg(k)))
            name = u"v%1"_s.arg(k);
    }
    if (m_calculator->evaluate(u"%1 = [%2]"_s.arg(name, parts.join(u", "_s))))
        emit vectorAdded(name);
}

void AlgebraView::mousePressEvent(QMouseEvent *event)
{
    m_pressPos = event->position();
    m_pressCenter = m_center;
    m_pressAzimuth = m_azimuth;
    m_pressElevation = m_elevation;
    const std::optional<Tip> tip = tipAt(event->position());
    if (tip && tip->plain) {
        m_gesture = Gesture::Drag;
        m_dragged = *tip;
        std::copy(std::begin(tip->point), std::end(tip->point), std::begin(m_pressPoint));
    } else if (m_addMode) {
        m_gesture = Gesture::None;
        addVectorAt(event->position());
    } else {
        m_gesture = threeD() ? Gesture::Rotate : Gesture::Pan;
    }
    setKeepMouseGrab(true);
    event->accept();
}

void AlgebraView::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF delta = event->position() - m_pressPos;
    m_hoverPos = event->position();
    switch (m_gesture) {
    case Gesture::Pan:
        m_center = m_pressCenter - QPointF(delta.x() / m_scale, -delta.y() / m_scale);
        emit viewChanged();
        break;
    case Gesture::Rotate:
        m_azimuth = m_pressAzimuth - delta.x() * 0.4;
        m_elevation = std::clamp(m_pressElevation + delta.y() * 0.4, -90.0, 90.0);
        emit viewChanged();
        break;
    case Gesture::Drag:
        drag(m_dragged, event->position());
        break;
    case Gesture::None:
        break;
    }
    update();
    event->accept();
}

void AlgebraView::mouseReleaseEvent(QMouseEvent *event)
{
    m_gesture = Gesture::None;
    setKeepMouseGrab(false);
    event->accept();
}

void AlgebraView::mouseDoubleClickEvent(QMouseEvent *event)
{
    resetView();
    event->accept();
}

void AlgebraView::wheelEvent(QWheelEvent *event)
{
    const qreal steps = event->angleDelta().y() / 120.0;
    if (steps != 0)
        zoomAt(std::pow(1.15, steps), event->position());
    event->accept();
}

void AlgebraView::hoverMoveEvent(QHoverEvent *event)
{
    m_hovering = true;
    m_hoverPos = event->position();
    const std::optional<Tip> tip = tipAt(m_hoverPos);
    setCursor(QCursor(tip && tip->plain ? Qt::OpenHandCursor : m_addMode ? Qt::CrossCursor : Qt::ArrowCursor));
    update();
}

void AlgebraView::hoverLeaveEvent(QHoverEvent *)
{
    m_hovering = false;
    update();
}

void AlgebraView::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (!m_fitted)
        fit();
    update();
}

void AlgebraView::paint(QPainter *painter)
{
    painter->setRenderHint(QPainter::Antialiasing);
    painter->fillRect(QRectF(0, 0, width(), height()), m_backgroundColor);
    painter->setFont(m_font);
    if (threeD())
        paint3D(painter);
    else
        paint2D(painter);
    const bool any = std::any_of(m_objects.cbegin(), m_objects.cend(), [](const Object &o) { return o.shown; });
    if (!any) {
        painter->setPen(m_textColor);
        painter->drawText(QRectF(0, 0, width(), height()).adjusted(20, 20, -20, -20),
                          Qt::AlignCenter | Qt::TextWordWrap,
                          tr("Vectors and matrices show here: v = [2, 1], A = [0 -1; 1 0]"));
    }
    paintHover(painter);
}

void AlgebraView::paintArrow(QPainter *painter, QPointF from, QPointF to, const QColor &color, qreal width) const
{
    const QLineF line(from, to);
    painter->setBrush(color);
    if (line.length() < 2) {
        painter->setPen(Qt::NoPen);
        painter->drawEllipse(to, width + 1, width + 1);
        return;
    }
    const qreal head = std::min<qreal>(7 + 2 * width, line.length() * 0.6);
    const QPointF unit = (to - from) / line.length();
    const QPointF normal(-unit.y(), unit.x());
    const QPointF base = to - unit * head;
    painter->setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(from, base + unit * 1);
    painter->setPen(Qt::NoPen);
    painter->drawPolygon(QPolygonF{to, base + normal * head * 0.45, base - normal * head * 0.45});
}

// `text` beside `at`, on the side away from `away`.
void AlgebraView::paintLabel(QPainter *painter, QPointF at, QPointF away, const QString &text,
                             const QColor &color) const
{
    const QFontMetricsF metrics(m_font);
    QPointF direction = at - away;
    const qreal length = std::hypot(direction.x(), direction.y());
    direction = length > 1e-9 ? direction / length : QPointF(0.7, -0.7);
    const QSizeF size(metrics.horizontalAdvance(text) + 4, metrics.height());
    const QPointF center = at + QPointF(direction.x() * (size.width() / 2 + 6), direction.y() * (size.height() / 2 + 6));
    painter->setPen(color);
    painter->drawText(QRectF(center - QPointF(size.width() / 2, size.height() / 2), size), Qt::AlignCenter, text);
}

void AlgebraView::paint2D(QPainter *painter)
{
    const QFontMetricsF metrics(m_font);
    const double step = gridStep();
    const QPointF topLeft = fromPixel(QPointF(0, 0));
    const QPointF bottomRight = fromPixel(QPointF(width(), height()));
    const double xMin = topLeft.x();
    const double xMax = bottomRight.x();
    const double yMin = bottomRight.y();
    const double yMax = topLeft.y();
    const QPointF origin = toPixel(0, 0);

    if (m_showGrid) {
        painter->setPen(QPen(m_gridColor, 1));
        for (double k = std::ceil(xMin / step); k * step <= xMax; ++k)
            painter->drawLine(QPointF(toPixel(k * step, 0).x(), 0), QPointF(toPixel(k * step, 0).x(), height()));
        for (double k = std::ceil(yMin / step); k * step <= yMax; ++k)
            painter->drawLine(QPointF(0, toPixel(0, k * step).y()), QPointF(width(), toPixel(0, k * step).y()));
    }
    painter->setPen(QPen(m_axisColor, 1.3));
    painter->drawLine(QPointF(0, origin.y()), QPointF(width(), origin.y()));
    painter->drawLine(QPointF(origin.x(), 0), QPointF(origin.x(), height()));
    // The labels along the axes, kept in view when an axis is not.
    painter->setPen(m_textColor);
    const qreal labelY = std::clamp(origin.y() + 4, 2.0, height() - metrics.height() - 2);
    for (double k = std::ceil(xMin / step); k * step <= xMax; ++k) {
        if (k == 0)
            continue;
        const QString text = PlotStyle::tickLabel(k * step, step);
        const qreal x = toPixel(k * step, 0).x();
        const qreal w = metrics.horizontalAdvance(text);
        painter->drawText(QRectF(x - w / 2 - 2, labelY, w + 4, metrics.height()), Qt::AlignCenter, text);
    }
    for (double k = std::ceil(yMin / step); k * step <= yMax; ++k) {
        if (k == 0)
            continue;
        const QString text = PlotStyle::tickLabel(k * step, step);
        const qreal w = metrics.horizontalAdvance(text);
        const qreal x = std::clamp(origin.x() - w - 6, 2.0, width() - w - 4);
        const qreal y = toPixel(0, k * step).y();
        painter->drawText(QRectF(x, y - metrics.height() / 2, w + 2, metrics.height()), Qt::AlignRight | Qt::AlignVCenter,
                          text);
    }

    // Matrices first, under the vectors: the grid as the matrix carries
    // it, the unit square's image, the eigenvector lines and the columns.
    const QRectF bounds(0, 0, width(), height());
    const double diagonal = std::hypot(xMax - xMin, yMax - yMin);
    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || !object.matrix || object.size != 2)
            continue;
        const Value &m = object.value;
        const QPointF a(num::toDouble(m.at(0, 0)), num::toDouble(m.at(1, 0)));
        const QPointF b(num::toDouble(m.at(0, 1)), num::toDouble(m.at(1, 1)));
        const double det = a.x() * b.y() - a.y() * b.x();
        QColor faint = object.color;
        faint.setAlpha(80);
        painter->setPen(QPen(faint, 1));
        if (std::fabs(det) > 1e-12 * std::max(1.0, QPointF::dotProduct(a, a) + QPointF::dotProduct(b, b))) {
            // The view's corners in the matrix' own coordinates say which
            // of its grid lines cross the view.
            double uLow = qInf(), uHigh = -qInf(), wLow = qInf(), wHigh = -qInf();
            for (const QPointF corner : {QPointF(xMin, yMin), QPointF(xMin, yMax), QPointF(xMax, yMin), QPointF(xMax, yMax)}) {
                const double u = (corner.x() * b.y() - corner.y() * b.x()) / det;
                const double w = (a.x() * corner.y() - a.y() * corner.x()) / det;
                uLow = std::min(uLow, u);
                uHigh = std::max(uHigh, u);
                wLow = std::min(wLow, w);
                wHigh = std::max(wHigh, w);
            }
            if ((uHigh - uLow) / step < MaxGridLines && (wHigh - wLow) / step < MaxGridLines) {
                for (double k = std::ceil(uLow / step); k * step <= uHigh; ++k) {
                    const QPointF p = a * (k * step);
                    painter->drawLine(toPixel(p.x() + b.x() * wLow, p.y() + b.y() * wLow),
                                      toPixel(p.x() + b.x() * wHigh, p.y() + b.y() * wHigh));
                }
                for (double k = std::ceil(wLow / step); k * step <= wHigh; ++k) {
                    const QPointF p = b * (k * step);
                    painter->drawLine(toPixel(p.x() + a.x() * uLow, p.y() + a.y() * uLow),
                                      toPixel(p.x() + a.x() * uHigh, p.y() + a.y() * uHigh));
                }
            }
        } else {
            // Singular: everything lands on a line, or on the origin.
            const QPointF along = std::hypot(a.x(), a.y()) > std::hypot(b.x(), b.y()) ? a : b;
            const double length = std::hypot(along.x(), along.y());
            if (length > 0) {
                const QPointF unit = along / length * diagonal;
                painter->setPen(QPen(faint, 2));
                painter->drawLine(toPixel(-unit.x(), -unit.y()), toPixel(unit.x(), unit.y()));
            }
        }
        QColor fill = object.color;
        fill.setAlpha(40);
        QColor edge = object.color;
        edge.setAlpha(170);
        painter->setPen(QPen(edge, 1));
        painter->setBrush(fill);
        painter->drawPolygon(QPolygonF{origin, toPixel(a.x(), a.y()), toPixel(a.x() + b.x(), a.y() + b.y()),
                                       toPixel(b.x(), b.y())});

        // Lines of vectors the matrix only stretches.
        const double p = num::toDouble(m.at(0, 0)), q = num::toDouble(m.at(0, 1)), r = num::toDouble(m.at(1, 0)), s = num::toDouble(m.at(1, 1));
        const double half = (p + s) / 2;
        const double discriminant = (p - s) * (p - s) / 4 + q * r;
        if (discriminant >= 0) {
            QList<std::pair<double, QPointF>> eigen;
            const double root = std::sqrt(discriminant);
            for (double lambda : {half - root, half + root}) {
                QPointF v;
                if (std::fabs(q) > 1e-12)
                    v = QPointF(q, lambda - p);
                else if (std::fabs(r) > 1e-12)
                    v = QPointF(lambda - s, r);
                else if (std::fabs(p - s) > 1e-12)
                    v = std::fabs(lambda - p) < std::fabs(lambda - s) ? QPointF(1, 0) : QPointF(0, 1);
                else
                    continue; // a multiple of the identity stretches everything
                const double length = std::hypot(v.x(), v.y());
                if (length > 0 && (eigen.isEmpty() || std::fabs(eigen.first().first - lambda) > 1e-12))
                    eigen.append({lambda, v / length});
            }
            QColor dashed = object.color.darker(120);
            dashed.setAlpha(200);
            for (const auto &[lambda, unit] : std::as_const(eigen)) {
                QPen pen(dashed, 1.4, Qt::DashLine);
                painter->setPen(pen);
                painter->drawLine(toPixel(-unit.x() * diagonal * 2, -unit.y() * diagonal * 2),
                                  toPixel(unit.x() * diagonal * 2, unit.y() * diagonal * 2));
                // The label along the line, near the middle of the view.
                const double t = QPointF::dotProduct(m_center, unit) + 0.3 * std::min(width(), height()) / m_scale;
                const QPointF at = toPixel(unit.x() * t, unit.y() * t);
                if (bounds.contains(at))
                    paintLabel(painter, at, at + QPointF(unit.y(), unit.x()), u"λ = %1"_s.arg(number(lambda)), dashed);
            }
        }
        for (int c = 0; c < 2; ++c) {
            const QPointF column = c == 0 ? a : b;
            const QPointF tip = toPixel(column.x(), column.y());
            paintArrow(painter, origin, tip, object.color, 2.2);
            paintLabel(painter, tip, origin, object.name + u'e' + Subscripts[c], object.color);
        }
    }
    paintConstructions(painter, false);
    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || object.matrix || object.size != 2)
            continue;
        const QPointF tip = toPixel(num::toDouble(object.value.at(0)), num::toDouble(object.value.at(1)));
        paintArrow(painter, origin, tip, object.color, 2.6);
        paintLabel(painter, tip, origin, object.name, object.color);
    }
    // Handles on what may be dragged.
    for (const Tip &tip : tips()) {
        if (!tip.plain)
            continue;
        painter->setPen(QPen(tip.color, 1.5));
        painter->setBrush(m_backgroundColor);
        painter->drawEllipse(toPixel(tip.point[0], tip.point[1]), 3.5, 3.5);
    }
}

void AlgebraView::paint3D(QPainter *painter)
{
    const QFontMetricsF metrics(m_font);
    const double extent = m_extent;
    const double step = gridStep();
    const int count = int(std::round(extent / step));
    const QPointF origin = toPixel(0, 0, 0);

    if (m_showGrid) {
        painter->setPen(QPen(m_gridColor, 1));
        for (int k = -count; k <= count; ++k) {
            painter->drawLine(toPixel(k * step, -extent, 0), toPixel(k * step, extent, 0));
            painter->drawLine(toPixel(-extent, k * step, 0), toPixel(extent, k * step, 0));
        }
    }
    const QString names[3] = {u"x"_s, u"y"_s, u"z"_s};
    for (int a = 0; a < 3; ++a) {
        double low[3] = {0, 0, 0};
        double high[3] = {0, 0, 0};
        low[a] = -extent;
        high[a] = extent;
        painter->setPen(QPen(m_axisColor, 1.3));
        const QPointF end = toPixel(high[0], high[1], high[2]);
        painter->drawLine(toPixel(low[0], low[1], low[2]), end);
        paintLabel(painter, end, origin, names[a], m_axisColor);
        // Ticks on the positive half, every other one labelled when
        // there are many.
        const int every = count > 3 ? 2 : 1;
        for (int k = 1; k < count; ++k) {
            double at[3] = {0, 0, 0};
            at[a] = k * step;
            const QPointF point = toPixel(at[0], at[1], at[2]);
            painter->setPen(QPen(m_axisColor, 1));
            painter->drawEllipse(point, 1.2, 1.2);
            if (k % every != 0)
                continue;
            const QString text = PlotStyle::tickLabel(k * step, step);
            painter->setPen(m_textColor);
            painter->drawText(QRectF(point.x() + 3, point.y(), metrics.horizontalAdvance(text) + 4, metrics.height()),
                              text);
        }
    }

    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || !object.matrix)
            continue;
        const int n = object.size;
        double columns[3][3] = {};
        for (int c = 0; c < n; ++c)
            for (int r = 0; r < n; ++r)
                columns[c][r] = num::toDouble(object.value.at(r, c));
        // The image of the unit square or cube: its corners are sums of
        // columns, and its edges join corners one column apart.
        auto corner = [&](int subset) {
            double p[3] = {0, 0, 0};
            for (int c = 0; c < n; ++c) {
                if (subset & (1 << c))
                    for (int r = 0; r < 3; ++r)
                        p[r] += columns[c][r];
            }
            return toPixel(p[0], p[1], p[2]);
        };
        QColor edge = object.color;
        edge.setAlpha(150);
        painter->setPen(QPen(edge, 1));
        for (int subset = 0; subset < (1 << n); ++subset) {
            for (int c = 0; c < n; ++c) {
                if (!(subset & (1 << c)))
                    painter->drawLine(corner(subset), corner(subset | (1 << c)));
            }
        }
        if (n == 2) {
            QColor fill = object.color;
            fill.setAlpha(40);
            painter->setPen(Qt::NoPen);
            painter->setBrush(fill);
            painter->drawPolygon(QPolygonF{corner(0), corner(1), corner(3), corner(2)});
        }
        if (n == 3)
            paintEigenlines3D(painter, object);
        for (int c = 0; c < n; ++c) {
            const QPointF tip = toPixel(columns[c][0], columns[c][1], columns[c][2]);
            paintArrow(painter, origin, tip, object.color, 2.2);
            paintLabel(painter, tip, origin, object.name + u'e' + Subscripts[c], object.color);
        }
    }
    paintConstructions(painter, true);
    for (const Object &object : std::as_const(m_objects)) {
        if (!object.shown || object.matrix)
            continue;
        const QPointF tip = toPixel(num::toDouble(object.value.at(0)), num::toDouble(object.value.at(1)), object.size == 3 ? num::toDouble(object.value.at(2)) : 0);
        paintArrow(painter, origin, tip, object.color, 2.6);
        paintLabel(painter, tip, origin, object.name, object.color);
    }
    for (const Tip &tip : tips()) {
        if (!tip.plain)
            continue;
        painter->setPen(QPen(tip.color, 1.5));
        painter->setBrush(m_backgroundColor);
        painter->drawEllipse(toPixel(tip.point[0], tip.point[1], tip.point[2]), 3.5, 3.5);
    }
}

// The lines of vectors a 3×3 matrix only stretches, through the origin.
void AlgebraView::paintEigenlines3D(QPainter *painter, const Object &object)
{
    const Value &m = object.value;
    // A multiple of the identity stretches every direction alike.
    bool scalar = true;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c)
            scalar = scalar && std::fabs(num::toDouble(m.at(r, c)) - (r == c ? num::toDouble(m.at(0, 0)) : 0)) < 1e-12;
    }
    if (scalar)
        return;
    QList<Number> values;
    Value vectors;
    try {
        values = Linear::eigenvalues(m);
        vectors = Linear::eigenvectors(m, values);
    } catch (const CalcError &) {
        return; // complex: no line of real vectors for those
    }
    QColor dashed = object.color.darker(120);
    dashed.setAlpha(200);
    const double reach = m_extent * 1.4;
    QList<Point> drawn;
    for (qsizetype k = 0; k < values.size(); ++k) {
        const Point d = unit(Point{num::toDouble(vectors.at(0, k)), num::toDouble(vectors.at(1, k)), num::toDouble(vectors.at(2, k))});
        if (!std::isfinite(d[0] + d[1] + d[2]))
            continue;
        if (std::any_of(drawn.cbegin(), drawn.cend(), [&d](const Point &e) { return length(cross(d, e)) < 1e-9; }))
            continue;
        drawn.append(d);
        painter->setPen(QPen(dashed, 1.4, Qt::DashLine));
        const Point far = d * reach;
        painter->drawLine(toPixel(-far[0], -far[1], -far[2]), toPixel(far[0], far[1], far[2]));
        const Point at = d * (reach * 0.85);
        const QPointF pixel = toPixel(at[0], at[1], at[2]);
        paintLabel(painter, pixel, toPixel(0, 0, 0), u"λ = %1"_s.arg(number(num::toDouble(values[k]))), dashed);
    }
}

void AlgebraView::paintConstructions(QPainter *painter, bool space)
{
    auto pixel = [&](const Point &p) { return toPixel(p[0], p[1], space ? p[2] : 0); };
    // Lines and planes are drawn around the point of them nearest the
    // middle of the view, out to its edges or the axes' ends.
    const Point middle = space ? Point{0, 0, 0} : Point{m_center.x(), m_center.y(), 0};
    const double reach = space ? m_extent * 1.5 : std::hypot(width(), height()) / m_scale;
    const QRectF bounds(0, 0, width(), height());
    for (const Construction &c : std::as_const(m_constructions)) {
        if (!c.shown || !c.error.isEmpty() || (c.size == 3 && !space))
            continue;
        const QColor color = c.color;
        QColor fill = color;
        fill.setAlpha(45);
        QColor edge = color;
        edge.setAlpha(170);
        auto label = [&](const Point &at, const Point &away) {
            const QPointF p = pixel(at);
            if (bounds.contains(p))
                paintLabel(painter, p, pixel(away), c.text, color);
        };
        auto line = [&](const Point &through, const Point &direction) {
            const Point d = unit(direction);
            const Point m = through + d * dot(middle - through, d);
            painter->setPen(QPen(color, 1.8));
            painter->drawLine(pixel(m - d * reach), pixel(m + d * reach));
            const Point at = m + d * (space ? reach * 0.8 : reach * 0.15);
            label(at, at + Point{-d[1], d[0], 0});
        };
        auto plane = [&](const Point &through, const Point &a, const Point &b) {
            const Point n = unit(cross(a, b));
            const Point u = unit(a);
            const Point w = cross(n, u);
            const Point m = middle - n * dot(middle - through, n);
            const double r = m_extent;
            const Point corners[4] = {m - u * r - w * r, m + u * r - w * r, m + u * r + w * r, m - u * r + w * r};
            painter->setPen(QPen(edge, 1));
            painter->setBrush(fill);
            painter->drawPolygon(QPolygonF{pixel(corners[0]), pixel(corners[1]), pixel(corners[2]), pixel(corners[3])});
            // A few lines across, so it reads as a surface.
            QColor faint = color;
            faint.setAlpha(70);
            painter->setPen(QPen(faint, 1));
            for (int k = 1; k < 4; ++k) {
                const double t = -r + 2 * r * k / 4;
                painter->drawLine(pixel(m + u * t - w * r), pixel(m + u * t + w * r));
                painter->drawLine(pixel(m - u * r + w * t), pixel(m + u * r + w * t));
            }
            label(corners[2], m);
        };
        auto dotAt = [&](const Point &p) {
            painter->setPen(QPen(m_backgroundColor, 1.5));
            painter->setBrush(color);
            painter->drawEllipse(pixel(p), 4.5, 4.5);
        };
        if (c.kind == u"point"_s) {
            dotAt(c.points[0]);
            label(c.points[0], c.points[0] + Point{-1, -1, 0});
        } else if (c.kind == u"line"_s) {
            line(c.points[0], c.points[1] - c.points[0]);
            dotAt(c.points[0]);
            dotAt(c.points[1]);
        } else if (c.kind == u"plane"_s) {
            plane(c.points[0], c.points[1] - c.points[0], c.points[2] - c.points[0]);
            for (const Point &p : c.points)
                dotAt(p);
        } else if (c.points.size() == 2 && length(cross(c.points[0], c.points[1])) > 1e-12) {
            if (space) {
                plane({0, 0, 0}, c.points[0], c.points[1]);
            } else {
                // Two independent vectors of the plane span all of it.
                QColor all = color;
                all.setAlpha(25);
                painter->fillRect(bounds, all);
                painter->setPen(color);
                painter->drawText(bounds.adjusted(10, 8, -10, -8), Qt::AlignLeft | Qt::AlignTop, c.text);
            }
        } else {
            line({0, 0, 0}, c.points[0]);
        }
    }
}

// The arrow under the pointer, with its value.
void AlgebraView::paintHover(QPainter *painter)
{
    if (!m_hovering || m_gesture == Gesture::Pan || m_gesture == Gesture::Rotate)
        return;
    const std::optional<Tip> tip = m_gesture == Gesture::Drag ? std::optional<Tip>(m_dragged) : tipAt(m_hoverPos);
    if (!tip || !m_calculator)
        return;
    const auto object = std::find_if(m_objects.cbegin(), m_objects.cend(),
                                     [tip](const Object &o) { return o.name == tip->name; });
    QString text;
    if (object == m_objects.cend()) {
        // A point written out in a construction.
        if (tip->construction < 0 || tip->construction >= m_constructions.size())
            return;
        const Construction &c = m_constructions[tip->construction];
        Point p{tip->point[0], tip->point[1], tip->point[2]};
        text = pointText(p, c.size);
    }
    // A vector as it is, row or column, and a matrix' column as a column.
    if (text.isEmpty()) {
        QList<Number> point;
        for (int r = 0; r < object->size; ++r)
            point.append(tip->point[r]);
        const bool row = tip->column < 0 && object->value.rows() == 1;
        const QString name = tip->column < 0 ? tip->name : tip->name + u'e' + Subscripts[tip->column];
        text = u"%1 = %2"_s.arg(name, m_calculator->formatShort(row ? Value::vector(point) : Value::column(point)));
    }
    const QFontMetricsF metrics(m_font);
    QRectF box(0, 0, metrics.horizontalAdvance(text) + 16, metrics.height() + 10);
    box.moveTopLeft(m_hoverPos + QPointF(14, 14));
    if (box.right() > width())
        box.moveRight(m_hoverPos.x() - 14);
    if (box.bottom() > height())
        box.moveBottom(m_hoverPos.y() - 14);
    QColor fill = m_backgroundColor;
    fill.setAlpha(230);
    painter->setPen(QPen(m_gridColor, 1));
    painter->setBrush(fill);
    painter->drawRoundedRect(box, 4, 4);
    painter->setPen(m_textColor);
    painter->drawText(box, Qt::AlignCenter, text);
}
