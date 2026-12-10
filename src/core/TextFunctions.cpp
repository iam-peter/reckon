#include "Environment.h"
#include "Formatter.h"
#include "Functions.h"
#include "Symbolic.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QTimeZone>

using namespace Qt::StringLiterals;

namespace {

QString needText(const Value &value, const QString &function, int place = 1)
{
    if (!value.isText())
        throw CalcError{u"%1 needs text%2, not %3"_s.arg(function,
                                                         place > 1 ? u" as argument %1"_s.arg(place) : QString(),
                                                         value.kindName())};
    return value.text();
}

Number needDate(const Value &value, const QString &function)
{
    if (!value.isDate())
        throw CalcError{u"%1 needs a date, not %2"_s.arg(function, value.kindName())};
    return value.seconds();
}

QDateTime localMoment(const Number &seconds)
{
    return QDateTime::fromMSecsSinceEpoch(qint64(num::toDouble(num::floor(seconds))) * 1000).toLocalTime();
}

Value textList(const QStringList &texts)
{
    QList<Value> items;
    for (const QString &text : texts)
        items.append(Value::text(text));
    return Value::cell(items);
}

// A value as text: text as it is, numbers as reckon shows them.
QString asText(const Value &value)
{
    if (value.isText())
        return value.text();
    if (value.isDate())
        return dateText(value.seconds());
    NumberFormat format;
    format.digits = NumberFormat::ElementDigits;
    return formatResult(value, format);
}

// sprintf's conversions: %d %i %u %f %e %g %x %o %c %s and %%, with
// flags, width and precision, the format again for the values left.
QString printf(const QString &format, const QList<Value> &values)
{
    QList<Value> queue;
    for (const Value &value : values) {
        if (value.isNumeric() && value.isArray()) {
            for (qsizetype i = 0; i < value.size(); ++i)
                queue.append(value.at(i));
        } else {
            queue.append(value);
        }
    }
    static const QRegularExpression spec(uR"(%([-+ 0#]*)(\d*)(?:\.(\d+))?([diufeEgGxXocs%]))"_s);
    QString result;
    qsizetype used = 0;
    do {
        qsizetype at = 0;
        bool consumed = false;
        QRegularExpressionMatchIterator it = spec.globalMatch(format);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            result += format.mid(at, match.capturedStart() - at);
            at = match.capturedEnd();
            const QChar conversion = match.captured(4).at(0);
            if (conversion == u'%') {
                result += u'%';
                continue;
            }
            if (used >= queue.size()) {
                if (!queue.isEmpty() || consumed)
                    return result.replace(u"\\n"_s, u"\n"_s).replace(u"\\t"_s, u"\t"_s);
                break;
            }
            consumed = true;
            const Value &value = queue[used++];
            const QString flags = match.captured(1);
            const QString width = match.captured(2);
            const QString precision = match.captured(3);
            QString piece;
            if (conversion == u's' || !value.isNumeric()) {
                piece = asText(value);
                if (!precision.isEmpty())
                    piece.truncate(precision.toInt());
            } else {
                const Number x = value.scaled().at(0);
                QChar c = conversion;
                const bool whole = num::isfinite(x) && num::floor(x) == x;
                if ((c == u'd' || c == u'i' || c == u'u') && whole && num::abs(x) < Number(1e18)) {
                    piece = QString::number(qint64(num::toDouble(x)));
                    if (flags.contains(u'+') && x >= 0)
                        piece.prepend(u'+');
                } else if (c == u'c') {
                    piece = QChar(char16_t(num::toDouble(x)));
                } else if ((c == u'x' || c == u'X' || c == u'o') && whole && x >= 0) {
                    piece = QString::number(quint64(num::toDouble(x)), c == u'o' ? 8 : 16);
                    if (c == u'X')
                        piece = piece.toUpper();
                } else {
                    if (c == u'd' || c == u'i' || c == u'u' || c == u'x' || c == u'X' || c == u'o' || c == u'c')
                        c = u'g';
                    const QString cFormat = u"%"_s + flags + (precision.isEmpty() ? QString() : u"."_s + precision) + c;
                    piece = QString::asprintf(cFormat.toLatin1().constData(), num::toDouble(x));
                }
            }
            const int w = width.toInt();
            if (piece.size() < w) {
                const bool left = flags.contains(u'-');
                const QChar fill = flags.contains(u'0') && !left && conversion != u's' ? u'0' : u' ';
                const QString padding(w - piece.size(), fill);
                if (left) {
                    piece += padding;
                } else if (fill == u'0' && (piece.startsWith(u'-') || piece.startsWith(u'+'))) {
                    piece = piece.left(1) + padding + piece.mid(1);
                } else {
                    piece = padding + piece;
                }
            }
            result += piece;
        }
        result += format.mid(at);
        if (!consumed)
            break;
    } while (used < queue.size());
    return result.replace(u"\\n"_s, u"\n"_s).replace(u"\\t"_s, u"\t"_s);
}

Symbolic::Resolver resolverOf(const Environment &env)
{
    return [&env](const QString &name) -> std::optional<std::pair<QStringList, QString>> {
        const std::optional<UserFunction> function = env.userFunction(name);
        if (!function)
            return std::nullopt;
        return std::pair{function->parameters, function->source};
    };
}

// The date of a local time, the seconds with their fraction.
Number dateOf(int year, int month, int day, int hour, int minute, const Number &second)
{
    const QDate date(year, month, day);
    if (!date.isValid())
        throw CalcError{u"There is no day %1-%2-%3"_s.arg(year).arg(month).arg(day)};
    const QTime time(hour, minute);
    if (!time.isValid() || second < 0 || second >= 61)
        throw CalcError{u"There is no time %1:%2"_s.arg(hour).arg(minute, 2, 10, u'0')};
    return Number(QDateTime(date, time).toSecsSinceEpoch()) + second;
}

int wholeOf(const Value &value, const QString &function)
{
    const Number x = value.number();
    if (num::floor(x) != x || num::abs(x) > 1e6)
        throw CalcError{u"%1 needs whole numbers"_s.arg(function)};
    return int(num::toDouble(x));
}

} // namespace

std::optional<Value> callOnKinds(const QString &name, const QList<Value> &a, const Environment &env)
{
    if (a.isEmpty())
        return std::nullopt;
    const Value &first = a.first();
    if (a.size() == 1 && (first.isText() || first.isCell())) {
        const qsizetype rows = first.isText() ? 1 : first.rows();
        const qsizetype cols = first.isText() ? first.text().size() : first.cols();
        if (name == u"length"_s)
            return Value(rows * cols == 0 ? 0 : std::max(rows, cols));
        if (name == u"numel"_s)
            return Value(rows * cols);
        if (name == u"isempty"_s)
            return Value(rows * cols == 0 ? 1 : 0);
        if (name == u"size"_s)
            return Value::vector({Number(rows), Number(cols)});
    }
    // diff("x^2 sin(x)"), diff("a t^2", "t"), diff("x^4", 2), diff("x^4", "x", 2)
    if (name == u"diff"_s && first.isText()) {
        if (a.size() > 3)
            throw CalcError{u"diff of text takes the text, the name to go by and how often"_s};
        QString variable;
        int order = 1;
        for (qsizetype i = 1; i < a.size(); ++i) {
            if (a[i].isText()) {
                variable = a[i].text().trimmed();
            } else {
                order = wholeOf(a[i], u"diff"_s);
                if (order < 0 || order > 20)
                    throw CalcError{u"diff takes the derivative 0 to 20 times"_s};
            }
        }
        return Value::text(Symbolic::derivative(first.text(), variable, order, resolverOf(env)));
    }
    return std::nullopt;
}

void addTextFunctions(QList<FunctionInfo> &f)
{
    auto add = [&f](const QString &category, const QString &name, const QString &usage, const QString &description,
                    int minArgs, int maxArgs, std::function<Value(const QList<Value> &, const Environment &)> call) {
        FunctionInfo info{name, usage, description, category, minArgs, maxArgs, {}};
        info.callValues = std::move(call);
        info.anyKind = true;
        f.append(info);
    };

    // Text.
    const QString text = u"Text"_s;
    add(text, u"string"_s, u"string(x)"_s, u"x as text: string(2/3) is \"0.666666666666667\""_s, 1, 1,
        [](const QList<Value> &a, const Environment &) { return Value::text(asText(a[0])); });
    add(text, u"num2str"_s, u"num2str(x, digits)"_s, u"A number as text, to as many significant digits as given"_s,
        1, 2, [](const QList<Value> &a, const Environment &) {
            if (a.size() == 1)
                return Value::text(asText(a[0]));
            NumberFormat format;
            format.digits = std::clamp(wholeOf(a[1], u"num2str"_s), 1, 50);
            return Value::text(formatResult(a[0], format));
        });
    add(text, u"str2double"_s, u"str2double(text)"_s, u"The number text holds, or NaN"_s, 1, 1,
        [](const QList<Value> &a, const Environment &) {
            Number x;
            if (!a[0].isText() || !num::fromText(a[0].text().trimmed(), x))
                return Value(num::nan());
            return Value(x);
        });
    add(text, u"upper"_s, u"upper(text)"_s, u"Text in capitals"_s, 1, 1,
        [](const QList<Value> &a, const Environment &) { return Value::text(needText(a[0], u"upper"_s).toUpper()); });
    add(text, u"lower"_s, u"lower(text)"_s, u"Text in small letters"_s, 1, 1,
        [](const QList<Value> &a, const Environment &) { return Value::text(needText(a[0], u"lower"_s).toLower()); });
    add(text, u"strtrim"_s, u"strtrim(text)"_s, u"Text without the spaces around it"_s, 1, 1,
        [](const QList<Value> &a, const Environment &) {
            return Value::text(needText(a[0], u"strtrim"_s).trimmed());
        });
    add(text, u"strrep"_s, u"strrep(text, old, new)"_s, u"Text with every old replaced by new"_s, 3, 3,
        [](const QList<Value> &a, const Environment &) {
            QString t = needText(a[0], u"strrep"_s);
            return Value::text(t.replace(needText(a[1], u"strrep"_s, 2), needText(a[2], u"strrep"_s, 3)));
        });
    add(text, u"strsplit"_s, u"strsplit(text, delimiter)"_s,
        u"The parts of text between the delimiters, spaces if none is given, as a cell"_s, 1, 2,
        [](const QList<Value> &a, const Environment &) {
            const QString t = needText(a[0], u"strsplit"_s);
            if (a.size() == 1)
                return textList(t.split(QRegularExpression(u"\\s+"_s), Qt::SkipEmptyParts));
            return textList(t.split(needText(a[1], u"strsplit"_s, 2)));
        });
    add(text, u"strjoin"_s, u"strjoin(c, delimiter)"_s, u"The texts of a cell joined, by spaces if nothing is given"_s,
        1, 2, [](const QList<Value> &a, const Environment &) {
            if (!a[0].isCell())
                throw CalcError{u"strjoin needs a cell of texts, not %1"_s.arg(a[0].kindName())};
            QStringList parts;
            for (const Value &item : a[0].cells())
                parts.append(asText(item));
            return Value::text(parts.join(a.size() > 1 ? needText(a[1], u"strjoin"_s, 2) : u" "_s));
        });
    add(text, u"strcmp"_s, u"strcmp(a, b)"_s, u"1 where a and b are the same text, else 0"_s, 2, 2,
        [](const QList<Value> &a, const Environment &) {
            return Value(a[0].isText() && a[1].isText() && a[0].text() == a[1].text() ? 1 : 0);
        });
    add(text, u"contains"_s, u"contains(text, part)"_s, u"1 if the text has the part in it, else 0"_s, 2, 2,
        [](const QList<Value> &a, const Environment &) {
            return Value(needText(a[0], u"contains"_s).contains(needText(a[1], u"contains"_s, 2)) ? 1 : 0);
        });
    add(text, u"startsWith"_s, u"startsWith(text, part)"_s, u"1 if the text starts with the part, else 0"_s, 2, 2,
        [](const QList<Value> &a, const Environment &) {
            return Value(needText(a[0], u"startsWith"_s).startsWith(needText(a[1], u"startsWith"_s, 2)) ? 1 : 0);
        });
    add(text, u"endsWith"_s, u"endsWith(text, part)"_s, u"1 if the text ends with the part, else 0"_s, 2, 2,
        [](const QList<Value> &a, const Environment &) {
            return Value(needText(a[0], u"endsWith"_s).endsWith(needText(a[1], u"endsWith"_s, 2)) ? 1 : 0);
        });
    add(text, u"strfind"_s, u"strfind(text, part)"_s, u"Where the part starts in the text, counted from 1"_s, 2, 2,
        [](const QList<Value> &a, const Environment &) {
            const QString t = needText(a[0], u"strfind"_s);
            const QString part = needText(a[1], u"strfind"_s, 2);
            QList<Number> places;
            if (!part.isEmpty()) {
                for (qsizetype at = t.indexOf(part); at >= 0; at = t.indexOf(part, at + 1))
                    places.append(Number(at + 1));
            }
            return Value::vector(places);
        });
    add(text, u"regexprep"_s, u"regexprep(text, pattern, new)"_s,
        u"Text with what the regular expression matches replaced; $1 is the first group"_s, 3, 3,
        [](const QList<Value> &a, const Environment &) {
            const QRegularExpression pattern(needText(a[1], u"regexprep"_s, 2));
            if (!pattern.isValid())
                throw CalcError{u"The pattern is no regular expression: %1"_s.arg(pattern.errorString())};
            QString replacement = needText(a[2], u"regexprep"_s, 3);
            replacement.replace(QRegularExpression(u"\\$(\\d)"_s), u"\\\\1"_s);
            QString t = needText(a[0], u"regexprep"_s);
            return Value::text(t.replace(pattern, replacement));
        });
    add(text, u"sprintf"_s, u"sprintf(format, values…)"_s,
        u"Values written into the format: sprintf(\"%.2f m\", 3.14159) is \"3.14 m\""_s, 1, -1,
        [](const QList<Value> &a, const Environment &) {
            return Value::text(printf(needText(a[0], u"sprintf"_s), a.mid(1)));
        });
    add(text, u"istext"_s, u"istext(x)"_s, u"1 for text, else 0"_s, 1, 1,
        [](const QList<Value> &a, const Environment &) { return Value(a[0].isText() ? 1 : 0); });
    add(text, u"iscell"_s, u"iscell(x)"_s, u"1 for a cell, else 0"_s, 1, 1,
        [](const QList<Value> &a, const Environment &) { return Value(a[0].isCell() ? 1 : 0); });
    add(text, u"isnumeric"_s, u"isnumeric(x)"_s, u"1 for numbers, else 0"_s, 1, 1,
        [](const QList<Value> &a, const Environment &) { return Value(a[0].isNumeric() ? 1 : 0); });

    // Dates.
    const QString dates = u"Dates"_s;
    add(dates, u"now"_s, u"now"_s, u"This moment, as a date"_s, 0, 0, [](const QList<Value> &, const Environment &) {
        return Value::date(Number(QDateTime::currentMSecsSinceEpoch()) / 1000);
    });
    add(dates, u"today"_s, u"today"_s, u"Today at midnight, as a date"_s, 0, 0,
        [](const QList<Value> &, const Environment &) {
            return Value::date(Number(QDateTime(QDate::currentDate(), QTime(0, 0)).toSecsSinceEpoch()));
        });
    add(dates, u"date"_s, u"date(y, m, d, h, min, s)"_s,
        u"A date: date(2026, 12, 24), date(\"2026-12-24 18:00\"), or of seconds since 1970"_s, 1, 6,
        [](const QList<Value> &a, const Environment &) {
            if (a.size() == 1 && a[0].isText()) {
                const std::optional<Number> seconds = dateFromText(a[0].text());
                if (!seconds)
                    throw CalcError{u"\"%1\" is no date: date(\"2026-12-24 18:00\")"_s.arg(a[0].text())};
                return Value::date(*seconds);
            }
            if (a.size() == 1 && a[0].isDate())
                return a[0];
            if (a.size() == 1)
                return Value::date(a[0].number());
            if (a.size() == 2)
                throw CalcError{u"date takes a year, month and day at least"_s};
            QList<int> parts;
            for (qsizetype i = 0; i < std::min(a.size(), qsizetype(5)); ++i)
                parts.append(wholeOf(a[i], u"date"_s));
            while (parts.size() < 5)
                parts.append(0);
            return Value::date(dateOf(parts[0], parts[1], parts[2], parts[3], parts[4],
                                      a.size() == 6 ? a[5].number() : Number(0)));
        });
    auto part = [&](const QString &name, const QString &description, std::function<Number(const QDateTime &, const Number &)> of) {
        add(dates, name, name + u"(d)"_s, description, 1, 1, [name, of](const QList<Value> &a, const Environment &) {
            const Number seconds = needDate(a[0], name);
            return Value(of(localMoment(seconds), seconds));
        });
    };
    part(u"year"_s, u"The year of a date"_s, [](const QDateTime &d, const Number &) { return Number(d.date().year()); });
    part(u"month"_s, u"The month of a date, 1 to 12"_s,
         [](const QDateTime &d, const Number &) { return Number(d.date().month()); });
    part(u"day"_s, u"The day of the month of a date"_s,
         [](const QDateTime &d, const Number &) { return Number(d.date().day()); });
    part(u"hour"_s, u"The hour of a date, 0 to 23"_s,
         [](const QDateTime &d, const Number &) { return Number(d.time().hour()); });
    part(u"minute"_s, u"The minute of a date"_s,
         [](const QDateTime &d, const Number &) { return Number(d.time().minute()); });
    part(u"second"_s, u"The second of a date, with its fraction"_s, [](const QDateTime &d, const Number &s) {
        return Number(d.time().second()) + (s - num::floor(s));
    });
    part(u"weekday"_s, u"The day of the week of a date, 1 for Sunday to 7 for Saturday"_s,
         [](const QDateTime &d, const Number &) { return Number(d.date().dayOfWeek() % 7 + 1); });
    part(u"posixtime"_s, u"The seconds of a date since 1970 UTC"_s, [](const QDateTime &, const Number &s) { return s; });
    add(dates, u"datestr"_s, u"datestr(d, format)"_s,
        u"A date as text, in a format such as \"dd.MM.yyyy HH:mm\""_s, 1, 2, [](const QList<Value> &a, const Environment &) {
            const Number seconds = needDate(a[0], u"datestr"_s);
            if (a.size() == 1)
                return Value::text(dateText(seconds));
            return Value::text(localMoment(seconds).toString(needText(a[1], u"datestr"_s, 2)));
        });

    // Algebra on text.
    const QString algebra = u"Algebra"_s;
    add(algebra, u"simplify"_s, u"simplify(\"expression\")"_s,
        u"The expression simplified, its fractions exact: simplify(\"x + x/2\") is \"3/2 x\""_s, 1, 1,
        [](const QList<Value> &a, const Environment &env) {
            return Value::text(Symbolic::simplify(needText(a[0], u"simplify"_s), resolverOf(env)));
        });
    add(algebra, u"expand"_s, u"expand(\"expression\")"_s,
        u"The products of sums multiplied out: expand(\"(x + 1)^2\") is \"x^2 + 2 x + 1\""_s, 1, 1,
        [](const QList<Value> &a, const Environment &env) {
            return Value::text(Symbolic::expand(needText(a[0], u"expand"_s), resolverOf(env)));
        });
    add(algebra, u"solve"_s, u"solve(\"equation\", \"x\")"_s,
        u"Where the equation holds: numbers, or the solution in the other names, solve(\"a x + b = 0\", \"x\")"_s, 1,
        2, [](const QList<Value> &a, const Environment &env) {
            return Symbolic::solve(needText(a[0], u"solve"_s),
                                   a.size() > 1 ? needText(a[1], u"solve"_s, 2).trimmed() : QString(),
                                   resolverOf(env));
        });
}
