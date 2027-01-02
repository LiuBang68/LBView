#include "rttlogmodel.h"
#include "../serial/ansi.h"

#include <QTime>

RttLogModel::RttLogModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int RttLogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_view.size();
}

QVariant RttLogModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_view.size())
        return QVariant();

    const Row &row = m_view.at(index.row());
    switch (role) {
    case ChannelRole:
        return row.channel;
    case TimeRole:
        return row.time;
    case TextRole:
        return row.text;
    case RichTextRole:
        return row.rich;
    case LevelRole:
        return row.level;
    case TagRole:
        if (row.channel >= 0)
            return QStringLiteral("CH%1").arg(row.channel);
        if (row.channel == -2)
            return QStringLiteral("TX");
        return QStringLiteral("SYS");
    default:
        return QVariant();
    }
}

QHash<int, QByteArray> RttLogModel::roleNames() const
{
    return {
        { ChannelRole, "channel" },
        { TimeRole, "time" },
        { TextRole, "text" },
        { LevelRole, "level" },
        { TagRole, "tag" },
        { RichTextRole, "richText" }
    };
}

bool RttLogModel::matches(const Row &row) const
{
    if (m_filter < 0)
        return true;
    return row.channel == m_filter || row.channel < 0;
}

void RttLogModel::trimView()
{
    if (m_view.size() <= m_maxRows)
        return;
    const int removeCount = m_view.size() - m_maxRows;
    beginRemoveRows(QModelIndex(), 0, removeCount - 1);
    m_view.remove(0, removeCount);
    endRemoveRows();
}

void RttLogModel::append(int channel, const QString &text, int level)
{
    appendWithTime(channel, QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz")), text, level);
}

void RttLogModel::appendWithTime(int channel, const QString &time, const QString &text, int level)
{
    PendingRow p;
    p.channel = channel;
    p.time = time;
    p.text = text;
    p.level = level;
    appendRows(QVector<PendingRow>{p});
}

void RttLogModel::appendRows(const QVector<PendingRow> &batch)
{
    if (batch.isEmpty())
        return;
    QVector<Row> staged;
    staged.reserve(batch.size());
    for (const PendingRow &p : batch) {
        Row row;
        row.channel = p.channel;
        row.time = p.time.isEmpty() ? QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz")) : p.time;
        row.text = AnsiText::stripAnsi(p.text);
        row.rich = AnsiText::toHtml(p.text);
        row.level = p.level;
        staged.append(row);
    }
    m_all.reserve(m_all.size() + staged.size());
    for (const Row &row : staged)
        m_all.append(row);
    if (m_all.size() > m_maxAllRows)
        m_all.remove(0, m_all.size() - m_maxAllRows);

    QVector<Row> matched;
    matched.reserve(staged.size());
    for (const Row &row : staged) {
        if (matches(row))
            matched.append(row);
    }
    if (matched.isEmpty())
        return;
    const int pos = m_view.size();
    beginInsertRows(QModelIndex(), pos, pos + matched.size() - 1);
    for (const Row &row : matched)
        m_view.append(row);
    endInsertRows();
    trimView();
    emit countChanged();
}

void RttLogModel::clear()
{
    beginResetModel();
    m_all.clear();
    m_view.clear();
    endResetModel();
    emit countChanged();
}

void RttLogModel::setFilterChannel(int channel)
{
    if (m_filter == channel)
        return;
    m_filter = channel;
    beginResetModel();
    m_view.clear();
    for (const Row &row : m_all) {
        if (matches(row))
            m_view.append(row);
    }
    if (m_view.size() > m_maxRows)
        m_view.remove(0, m_view.size() - m_maxRows);
    endResetModel();
    emit countChanged();
}
