#include "protocollogmodel.h"

ProtocolLogModel::ProtocolLogModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int ProtocolLogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant ProtocolLogModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};

    const Row &row = m_rows.at(index.row());
    switch (role) {
    case TimeRole: return row.time.toString(QStringLiteral("HH:mm:ss.zzz"));
    case SummaryRole: return row.summary;
    case RawRole: return row.rawHex;
    case ValidRole: return row.valid;
    case FieldsRole: return row.fields;
    default: return {};
    }
}

QHash<int, QByteArray> ProtocolLogModel::roleNames() const
{
    return {
        { TimeRole, "time" },
        { SummaryRole, "summary" },
        { RawRole, "rawHex" },
        { ValidRole, "valid" },
        { FieldsRole, "fields" }
    };
}

void ProtocolLogModel::appendFrame(const QString &rawHex, const QString &summary, bool valid,
                                   const QVariantList &fields)
{
    if (m_rows.size() >= MaxRows) {
        const int removeCount = qMin(MaxRows / 5, m_rows.size());
        beginRemoveRows(QModelIndex(), 0, removeCount - 1);
        m_rows.remove(0, removeCount);
        endRemoveRows();
    }

    Row row;
    row.time = QDateTime::currentDateTime();
    row.rawHex = rawHex;
    row.summary = summary;
    row.valid = valid;
    row.fields = fields;

    const int pos = m_rows.size();
    beginInsertRows(QModelIndex(), pos, pos);
    m_rows.append(row);
    endInsertRows();
    emit countChanged();
}

void ProtocolLogModel::clear()
{
    beginResetModel();
    m_rows.clear();
    endResetModel();
    emit countChanged();
}
