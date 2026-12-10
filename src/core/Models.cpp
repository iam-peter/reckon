#include "Models.h"

#include <QSet>

using namespace Qt::StringLiterals;

int HistoryModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}

QVariant HistoryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_entries.size())
        return {};
    const HistoryEntry &entry = m_entries[index.row()];
    switch (role) {
    case ExpressionRole:
        return entry.expression;
    case ValueRole: {
        // A number, a vector's list of numbers, a matrix' list of rows.
        const Value &value = entry.value;
        if (!value.isArray())
            return num::toDouble(value.at(0));
        QVariantList rows;
        for (qsizetype r = 0; r < value.rows(); ++r) {
            QVariantList row;
            for (qsizetype c = 0; c < value.cols(); ++c)
                row.append(num::toDouble(value.at(r, c)));
            rows.append(QVariant(row));
        }
        return value.rows() == 1 ? rows.value(0) : QVariant(rows);
    }
    case OutputsRole: {
        // As maps of name, result and grid.
        QVariantList outputs;
        for (const HistoryEntry::Output &output : entry.outputs) {
            QVariantList rows;
            for (const QStringList &row : output.grid)
                rows.append(row);
            outputs.append(QVariantMap{{u"name"_s, output.name}, {u"result"_s, output.result}, {u"grid"_s, rows}});
        }
        return outputs;
    }
    case GridRole: {
        QVariantList rows;
        for (const QStringList &row : entry.grid)
            rows.append(row);
        return rows;
    }
    case ResultRole:
        return entry.result;
    case ErrorRole:
        return entry.error;
    case ErrorPositionRole:
        return entry.errorPosition;
    case IsErrorRole:
        return !entry.error.isEmpty();
    case NameRole:
        return u'$' + QString::number(entry.id);
    case IsDefinitionRole:
        return entry.definition;
    case ReplacedRole:
        return entry.replaced;
    case RevisionRole:
        return entry.revision;
    }
    return {};
}

QHash<int, QByteArray> HistoryModel::roleNames() const
{
    return {
        {ExpressionRole, "expression"}, {ValueRole, "value"},
        {ResultRole, "result"}, {ErrorRole, "error"},
        {ErrorPositionRole, "errorPosition"}, {IsErrorRole, "isError"},
        {NameRole, "name"}, {IsDefinitionRole, "isDefinition"},
        {ReplacedRole, "replaced"}, {RevisionRole, "revision"}, {GridRole, "grid"}, {OutputsRole, "outputs"},
    };
}

void HistoryModel::append(const HistoryEntry &entry)
{
    beginInsertRows({}, int(m_entries.size()), int(m_entries.size()));
    m_entries.append(entry);
    endInsertRows();
    emit countChanged();
}

void HistoryModel::clear()
{
    setEntries({});
}

void HistoryModel::setEntries(const QList<HistoryEntry> &entries)
{
    beginResetModel();
    m_entries = entries;
    endResetModel();
    emit countChanged();
}

void HistoryModel::sync(const QList<HistoryEntry> &entries)
{
    const int countBefore = int(m_entries.size());
    QSet<int> ids;
    for (const HistoryEntry &entry : entries)
        ids.insert(entry.id);
    for (int row = int(m_entries.size()) - 1; row >= 0; --row) {
        if (!ids.contains(m_entries[row].id)) {
            beginRemoveRows({}, row, row);
            m_entries.removeAt(row);
            endRemoveRows();
        }
    }
    for (int row = 0; row < entries.size(); ++row) {
        if (row < m_entries.size() && m_entries[row].id == entries[row].id) {
            if (!(m_entries[row] == entries[row])) {
                m_entries[row] = entries[row];
                emit dataChanged(index(row), index(row));
            }
            continue;
        }
        beginInsertRows({}, row, row);
        m_entries.insert(row, entries[row]);
        endInsertRows();
    }
    // Rows the new list does not have at its end, as when ids repeat.
    if (m_entries.size() > entries.size()) {
        beginRemoveRows({}, int(entries.size()), int(m_entries.size()) - 1);
        m_entries.resize(entries.size());
        endRemoveRows();
    }
    if (m_entries.size() != countBefore)
        emit countChanged();
}

void HistoryModel::reformat(const std::function<QString(const Value &)> &format,
                            const std::function<QList<QStringList>(const Value &)> &grid)
{
    for (HistoryEntry &entry : m_entries) {
        if (entry.error.isEmpty() && !entry.definition) {
            entry.result = format(entry.value);
            entry.grid = grid(entry.value);
            for (HistoryEntry::Output &output : entry.outputs) {
                output.result = format(output.value);
                output.grid = grid(output.value);
            }
        }
    }
    if (!m_entries.isEmpty())
        emit dataChanged(index(0), index(int(m_entries.size()) - 1), {ResultRole, GridRole, OutputsRole});
}

QString HistoryModel::expressionAt(int row) const
{
    return row >= 0 && row < m_entries.size() ? m_entries[row].expression : QString();
}

QString HistoryModel::resultAt(int row) const
{
    return row >= 0 && row < m_entries.size() ? m_entries[row].result : QString();
}

QStringList HistoryModel::expressions() const
{
    QStringList list;
    for (auto it = m_entries.crbegin(); it != m_entries.crend(); ++it) {
        if (!list.contains(it->expression))
            list.append(it->expression);
    }
    return list;
}

int NameListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_shown.size());
}

QVariant NameListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_shown.size())
        return {};
    const NamedEntry &entry = m_shown[index.row()];
    switch (role) {
    case NameRole:
        return entry.name;
    case ValueRole:
        return entry.value;
    case DescriptionRole:
        return entry.description;
    case CategoryRole:
        return entry.category;
    case BuiltinRole:
        return entry.builtin;
    case InsertTextRole:
        return entry.insertText;
    case EditTextRole:
        return entry.editText;
    case ReferencesRole:
        return entry.references;
    }
    return {};
}

QHash<int, QByteArray> NameListModel::roleNames() const
{
    return {
        {NameRole, "name"}, {ValueRole, "value"}, {DescriptionRole, "description"},
        {CategoryRole, "category"}, {BuiltinRole, "builtin"}, {InsertTextRole, "insertText"},
        {EditTextRole, "editText"}, {ReferencesRole, "references"},
    };
}

void NameListModel::setEntries(const QList<NamedEntry> &entries)
{
    m_entries = entries;
    applyFilter();
}

void NameListModel::setFilter(const QString &filter)
{
    if (m_filter == filter)
        return;
    m_filter = filter;
    emit filterChanged();
    applyFilter();
}

void NameListModel::applyFilter()
{
    beginResetModel();
    m_shown.clear();
    for (const NamedEntry &entry : std::as_const(m_entries)) {
        if (m_filter.isEmpty() || entry.name.contains(m_filter, Qt::CaseInsensitive)
            || entry.description.contains(m_filter, Qt::CaseInsensitive)
            || entry.category.contains(m_filter, Qt::CaseInsensitive)) {
            m_shown.append(entry);
        }
    }
    endResetModel();
    emit countChanged();
}

QString NameListModel::nameAt(int row) const
{
    return row >= 0 && row < m_shown.size() ? m_shown[row].name : QString();
}

QString NameListModel::insertTextAt(int row) const
{
    return row >= 0 && row < m_shown.size() ? m_shown[row].insertText : QString();
}
