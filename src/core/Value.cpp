#include "Value.h"

#include <QStringList>

using namespace Qt::StringLiterals;

Number Value::number(int position) const
{
    if (m_array) {
        throw CalcError{m_rows == 1 || m_cols == 1 ? u"A vector where a number is needed"_s
                                                   : u"A matrix where a number is needed"_s,
                        position};
    }
    return m_number;
}

Value Value::scaled() const
{
    Value plain = elementwise(*this, [this](Number x) { return x / m_unitScale; });
    return isLogical() ? plain.logical() : plain;
}

QString Value::source() const
{
    if (hasUnit()) {
        // The SI unit, which reads back the same way.
        QString unit;
        static const char *symbols[7] = {"m", "kg", "s", "A", "K", "mol", "cd"};
        QStringList above;
        QStringList below;
        for (size_t i = 0; i < 7; ++i) {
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
        return QString::number(m_number, 'g', 17);
    QStringList rows;
    for (qsizetype r = 0; r < m_rows; ++r) {
        QStringList row;
        for (qsizetype c = 0; c < m_cols; ++c)
            row.append(QString::number(at(r, c), 'g', 17));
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
