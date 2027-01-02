#include "logicdecodemodel.h"

#include <QVariantMap>

LogicDecodeModel::LogicDecodeModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int LogicDecodeModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

bool LogicDecodeModel::sameRow(const Row &a, const Row &b)
{
    // 字符串来自同一 DecodedItem 时 QString 比较命中指针短路，接近 O(1)
    return a.startSample == b.startSample
        && a.endSample == b.endSample
        && a.label == b.label
        && a.protocol == b.protocol
        && a.data == b.data;
}

void LogicDecodeModel::ensureFormatted(const Row &row, double sr)
{
    if (row.formattedSr == sr)
        return;
    if (sr > 0.0) {
        row.timeMsText = QString::number(double(row.startSample) / sr * 1000.0, 'f', 3);
        row.widthUsText = QString::number(double(row.endSample - row.startSample) / sr * 1e6, 'f', 1);
    } else {
        row.timeMsText.clear();
        row.widthUsText.clear();
    }
    row.formattedSr = sr;
}

QVariant LogicDecodeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case ProtocolRole:
        return row.protocol;
    case LabelRole:
        return row.label;
    case TimeMsRole:
        ensureFormatted(row, m_sampleRate);
        return row.timeMsText;
    case WidthUsRole:
        ensureFormatted(row, m_sampleRate);
        return row.widthUsText;
    case DataRole:
        return row.data;
    case StartSampleRole:
        return static_cast<qulonglong>(row.startSample);
    case EndSampleRole:
        return static_cast<qulonglong>(row.endSample);
    default:
        return {};
    }
}

QHash<int, QByteArray> LogicDecodeModel::roleNames() const
{
    return {
        { ProtocolRole, "protocol" },
        { LabelRole, "label" },
        { TimeMsRole, "timeMs" },
        { WidthUsRole, "widthUs" },
        { DataRole, "data" },
        { StartSampleRole, "startSample" },
        { EndSampleRole, "endSample" }
    };
}

void LogicDecodeModel::syncFrom(const QVector<Row> &desired, double sampleRate)
{
    const bool rateChanged = m_sampleRate != sampleRate;
    m_sampleRate = sampleRate;

    const int oldN = m_rows.size();
    const int newN = desired.size();

    // 找对齐偏移：m_rows[bestS..] 与 desired[0..] 的最长公共前缀 bestL。
    // 连续采集时 desired 是 m_items 的滑动窗口：尾部追加新行、头部淘汰旧行，
    // 只有 s = 淘汰行数 才会产生很长的匹配；其它偏移通常首行就不等，开销很小。
    int bestS = 0;
    int bestL = 0;
    if (oldN > 0 && newN > 0) {
        int budget = qMax(20000, oldN * 8);
        for (int s = 0; s < oldN; ++s) {
            if (!sameRow(m_rows.at(s), desired.at(0)))
                continue;
            const int maxL = qMin(oldN - s, newN);
            int l = 0;
            while (l < maxL && sameRow(m_rows.at(s + l), desired.at(l))) {
                ++l;
                if (--budget <= 0)
                    break;
            }
            if (l > bestL) {
                bestL = l;
                bestS = s;
            }
            if (budget <= 0)
                break;
        }
    }

    // 1) 头部淘汰
    if (bestS > 0) {
        beginRemoveRows(QModelIndex(), 0, bestS - 1);
        m_rows.remove(0, bestS);
        endRemoveRows();
    }
    // 2) 尾部多余行删除（此时 m_rows 的前 bestL 行与 desired 相同）
    if (m_rows.size() > bestL) {
        beginRemoveRows(QModelIndex(), bestL, m_rows.size() - 1);
        m_rows.remove(bestL, m_rows.size() - bestL);
        endRemoveRows();
    }
    // 3) 尾部追加新行
    if (newN > bestL) {
        beginInsertRows(QModelIndex(), bestL, newN - 1);
        m_rows.reserve(newN);
        for (int i = bestL; i < newN; ++i)
            m_rows.append(desired.at(i));
        endInsertRows();
    }
    if (rateChanged && !m_rows.isEmpty()) {
        emit dataChanged(index(0), index(m_rows.size() - 1), { TimeMsRole, WidthUsRole });
    }
}

void LogicDecodeModel::clearAll()
{
    if (m_rows.isEmpty())
        return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

QVariantMap LogicDecodeModel::rowToVariantMap(const Row &row) const
{
    ensureFormatted(row, m_sampleRate);
    QVariantMap m;
    m.insert(QStringLiteral("protocol"), row.protocol);
    m.insert(QStringLiteral("label"), row.label);
    m.insert(QStringLiteral("timeMs"), row.timeMsText);
    m.insert(QStringLiteral("widthUs"), row.widthUsText);
    m.insert(QStringLiteral("data"), row.data);
    m.insert(QStringLiteral("startSample"), static_cast<qulonglong>(row.startSample));
    m.insert(QStringLiteral("endSample"), static_cast<qulonglong>(row.endSample));
    return m;
}

QVariantList LogicDecodeModel::toVariantList() const
{
    QVariantList out;
    out.reserve(m_rows.size());
    for (const Row &row : m_rows)
        out.append(rowToVariantMap(row));
    return out;
}
