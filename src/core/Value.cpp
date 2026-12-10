#include "Value.h"

#include <QStringList>

using namespace Qt::StringLiterals;

Number Value::number(int position) const
{
    if (m_vector)
        throw CalcError{u"A vector where a number is needed"_s, position};
    return m_number;
}

QString Value::source() const
{
    if (!m_vector)
        return QString::number(m_number, 'g', 17);
    QStringList parts;
    parts.reserve(m_elements.size());
    for (Number element : m_elements)
        parts.append(QString::number(element, 'g', 17));
    return u'[' + parts.join(u", "_s) + u']';
}

void checkSameSize(const Value &a, const Value &b, int position)
{
    if (a.isVector() && b.isVector() && a.size() != b.size()) {
        throw CalcError{u"The vectors have different lengths, %1 and %2"_s.arg(a.size()).arg(b.size()),
                        position};
    }
}
