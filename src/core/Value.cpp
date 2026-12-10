#include "Value.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QStringList>
#include <QTimeZone>

using namespace Qt::StringLiterals;

QString Value::kindName() const
{
    switch (m_kind) {
    case Kind::Text:
        return u"text"_s;
    case Kind::Cell:
        return u"a cell"_s;
    case Kind::Date:
        return u"a date"_s;
    case Kind::Number:
        break;
    }
    return m_array ? (m_rows == 1 || m_cols == 1 ? u"a vector"_s : u"a matrix"_s) : u"a number"_s;
}

bool Value::operator==(const Value &other) const
{
    if (m_kind != other.m_kind || m_text != other.m_text || m_number != other.m_number || m_elements != other.m_elements
        || m_rows != other.m_rows || m_cols != other.m_cols || m_array != other.m_array || m_logical != other.m_logical
        || m_dimension != other.m_dimension || m_unit != other.m_unit || m_unitScale != other.m_unitScale
        || m_unitOffset != other.m_unitOffset)
        return false;
    return m_cells == other.m_cells || (m_cells && other.m_cells && *m_cells == *other.m_cells);
}

QString quotedText(const QString &text)
{
    QString quoted = text;
    quoted.replace(u'"', u"\"\""_s);
    return u'"' + quoted + u'"';
}

Number Value::number(int position) const
{
    if (m_kind != Kind::Number)
        throw CalcError{u"%1 where a number is needed"_s.arg(kindName().replace(0, 1, kindName().at(0).toUpper())),
                        position};
    if (m_array) {
        throw CalcError{m_rows == 1 || m_cols == 1 ? u"A vector where a number is needed"_s
                                                   : u"A matrix where a number is needed"_s,
                        position};
    }
    return m_number;
}

Value Value::scaled() const
{
    Value plain = elementwise(*this, [this](const Number &x) { return (x - m_unitOffset) / m_unitScale; });
    return isLogical() ? plain.logical() : plain;
}

QString Value::source() const
{
    switch (m_kind) {
    case Kind::Text:
        return quotedText(m_text);
    case Kind::Date:
        return u"date(%1)"_s.arg(quotedText(dateText(m_number)));
    case Kind::Cell: {
        QStringList rows;
        for (qsizetype r = 0; r < m_rows; ++r) {
            QStringList row;
            for (qsizetype c = 0; c < m_cols; ++c)
                row.append(m_cells->at(c * m_rows + r).source());
            rows.append(row.join(u", "_s));
        }
        return u'{' + rows.join(u"; "_s) + u'}';
    }
    case Kind::Number:
        break;
    }
    if (hasUnit()) {
        // The SI unit, which reads back the same way.
        QString unit;
        static const char *symbols[8] = {"m", "kg", "s", "A", "K", "mol", "cd", "EUR"};
        QStringList above;
        QStringList below;
        for (size_t i = 0; i < 8; ++i) {
            const int e = m_dimension.exponents[i];
            const QString symbol = QLatin1StringView(symbols[i]);
            if (e > 0)
                above.append(e == 1 ? symbol : u"%1^%2"_s.arg(symbol).arg(e));
            else if (e < 0)
                below.append(e == -1 ? symbol : u"%1^%2"_s.arg(symbol).arg(-e));
        }
        unit = (above.isEmpty() ? u"1"_s : above.join(u'*')) + (below.isEmpty() ? QString() : u'/' + (below.size() == 1 ? below.first() : u'(' + below.join(u'*') + u')'));
        return u"(%1 %2)"_s.arg(withDimension({}).source(), unit.contains(u'/') || unit.contains(u'*') ? u'(' + unit + u')' : unit);
    }
    if (!m_array)
        return num::exactText(m_number);
    QStringList rows;
    for (qsizetype r = 0; r < m_rows; ++r) {
        QStringList row;
        for (qsizetype c = 0; c < m_cols; ++c)
            row.append(num::exactText(at(r, c)));
        rows.append(row.join(u", "_s));
    }
    return u'[' + rows.join(u"; "_s) + u']';
}

QString Value::sizeText() const
{
    return u"%1×%2"_s.arg(rows()).arg(cols());
}

void checkSameSize(const Value &a, const Value &b, int position)
{
    if (!a.isArray() || !b.isArray() || (a.rows() == b.rows() && a.cols() == b.cols()))
        return;
    if (a.rows() == 1 && b.rows() == 1)
        throw CalcError{u"The vectors have different lengths, %1 and %2"_s.arg(a.size()).arg(b.size()), position};
    throw CalcError{u"The sizes differ, %1 and %2"_s.arg(a.sizeText(), b.sizeText()), position};
}

QString dateText(const Number &seconds)
{
    const Number whole = num::floor(seconds);
    const QDateTime moment = QDateTime::fromSecsSinceEpoch(qint64(num::toDouble(whole))).toLocalTime();
    QString text = moment.toString(u"yyyy-MM-dd"_s);
    const Number fraction = seconds - whole;
    if (moment.time() != QTime(0, 0) || fraction != 0) {
        text += moment.toString(u" HH:mm:ss"_s);
        if (fraction != 0) {
            // .25 of 0.25, to the millisecond and no further.
            QString digits = num::shortText(num::round(fraction * 1000) / 1000);
            if (digits.startsWith(u"0."_s))
                text += digits.mid(1);
        }
    }
    return text;
}

std::optional<Number> dateFromText(const QString &text)
{
    static const QRegularExpression pattern(
        uR"(^\s*(\d{4})-(\d{1,2})-(\d{1,2})(?:[ T](\d{1,2}):(\d{2})(?::(\d{2})(\.\d+)?)?)?\s*(Z|UTC|[+-]\d{2}:?\d{2})?\s*$)"_s);
    const QRegularExpressionMatch match = pattern.match(text);
    if (!match.hasMatch())
        return std::nullopt;
    const QDate date(match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt());
    const QTime time(match.captured(4).toInt(), match.captured(5).toInt(), match.captured(6).toInt());
    if (!date.isValid() || !time.isValid())
        return std::nullopt;
    const QString zone = match.captured(8);
    QDateTime moment;
    if (zone.isEmpty()) {
        moment = QDateTime(date, time);
    } else if (zone == u"Z"_s || zone == u"UTC"_s) {
        moment = QDateTime(date, time, QTimeZone::UTC);
    } else {
        QString digits = zone.mid(1);
        digits.remove(u':');
        const int offset = (digits.left(2).toInt() * 60 + digits.mid(2).toInt()) * 60;
        moment = QDateTime(date, time, QTimeZone::fromSecondsAheadOfUtc(zone.startsWith(u'-') ? -offset : offset));
    }
    if (!moment.isValid())
        return std::nullopt;
    Number seconds(moment.toSecsSinceEpoch());
    if (!match.captured(7).isEmpty()) {
        Number fraction;
        if (num::fromText(u"0"_s + match.captured(7), fraction))
            seconds += fraction;
    }
    return seconds;
}
