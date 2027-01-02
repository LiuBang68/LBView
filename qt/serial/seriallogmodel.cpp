#include "seriallogmodel.h"

#include <QVariantMap>

SerialLogModel::SerialLogModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int SerialLogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_visible.size();
}

QString SerialLogModel::hexString(const QByteArray &bytes)
{
    static const char kHex[] = "0123456789ABCDEF";
    const int n = bytes.size();
    if (n <= 0)
        return QString();
    QString out;
    out.resize(n * 3 - 1);
    QChar *dst = out.data();
    const char *src = bytes.constData();
    for (int i = 0; i < n; ++i) {
        if (i > 0)
            *dst++ = QLatin1Char(' ');
        const quint8 b = static_cast<quint8>(src[i]);
        *dst++ = QLatin1Char(kHex[b >> 4]);
        *dst++ = QLatin1Char(kHex[b & 0x0F]);
    }
    return out;
}

bool SerialLogModel::usesHex(const Row &row) const
{
    return m_hexMode && !row.raw.isEmpty() && (row.dir == 0 || row.dir == 1);
}

const QString &SerialLogModel::hexTextFor(const Row &row)
{
    if (!row.hexCacheReady) {
        row.hexCache = hexString(row.raw);
        row.hexCacheReady = true;
    }
    return row.hexCache;
}

const QString &SerialLogModel::displayPlain(const Row &row) const
{
    if (usesHex(row))
        return hexTextFor(row);
    return row.plain;
}

const QString &SerialLogModel::displayText(const Row &row) const
{
    if (usesHex(row))
        return hexTextFor(row);
    return row.plain;
}

bool SerialLogModel::matchesFilter(const Row &row) const
{
    if (m_filterDir >= 0 && row.dir != m_filterDir)
        return false;
    if (m_filterText.isEmpty())
        return true;
    return displayPlain(row).contains(m_filterText, Qt::CaseInsensitive);
}

void SerialLogModel::rebuildRich(Row &row) const
{
    if (m_hexMode && !row.raw.isEmpty() && (row.dir == 0 || row.dir == 1)) {
        row.rich.clear();
        return;
    }
    row.rich = AnsiText::toHtml(row.text, m_highlights);
}

void SerialLogModel::rebuildView()
{
    beginResetModel();
    m_visible.clear();
    m_visible.reserve(m_rows.size());
    for (int i = 0; i < m_rows.size(); ++i) {
        if (matchesFilter(m_rows.at(i)))
            m_visible.append(i);
    }
    endResetModel();
    emit countChanged();
}

QVariant SerialLogModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_visible.size())
        return {};

    const Row &row = m_rows.at(m_visible.at(index.row()));
    switch (role) {
    case DirectionRole:
        switch (row.dir) {
        case 0: return QStringLiteral("RX");
        case 1: return QStringLiteral("TX");
        case 3: return QStringLiteral("ERR");
        default: return QStringLiteral("SYS");
        }
    case TimeRole:
        return row.timeText;
    case TextRole:
        return displayText(row);
    case DirTypeRole:
        return row.dir;
    case RichTextRole:
        if (m_hexMode && !row.raw.isEmpty() && (row.dir == 0 || row.dir == 1))
            return QString();
        return row.rich;
    default:
        return {};
    }
}

QHash<int, QByteArray> SerialLogModel::roleNames() const
{
    return {
        { DirectionRole, "direction" },
        { TimeRole, "time" },
        { TextRole, "text" },
        { DirTypeRole, "dirType" },
        { RichTextRole, "richText" }
    };
}

void SerialLogModel::setHexMode(bool hex)
{
    if (m_hexMode == hex)
        return;
    m_hexMode = hex;
    rebuildView();
}

void SerialLogModel::setFilterText(const QString &text)
{
    if (m_filterText == text)
        return;
    m_filterText = text;
    rebuildView();
    emit filterChanged();
}

void SerialLogModel::setFilterDir(int dir)
{
    dir = (dir >= 0 && dir <= 3) ? dir : -1;
    if (m_filterDir == dir)
        return;
    m_filterDir = dir;
    rebuildView();
    emit filterChanged();
}

QVariantList SerialLogModel::highlightRules() const
{
    QVariantList out;
    for (const AnsiHighlight &h : m_highlights) {
        QVariantMap m;
        m.insert(QStringLiteral("text"), h.text);
        m.insert(QStringLiteral("color"), h.color);
        out.append(m);
    }
    return out;
}

void SerialLogModel::setHighlightRules(const QVariantList &rules)
{
    QList<AnsiHighlight> parsed;
    for (const QVariant &v : rules) {
        const QVariantMap m = v.toMap();
        AnsiHighlight h;
        h.text = m.value(QStringLiteral("text")).toString();
        if (h.text.isEmpty())
            continue;
        h.color = m.value(QStringLiteral("color"), QStringLiteral("#FBBF24")).toString();
        parsed.append(h);
        if (parsed.size() >= 32)
            break;
    }
    m_highlights = parsed;
    for (Row &row : m_rows)
        rebuildRich(row);
    if (!m_visible.isEmpty())
        emit dataChanged(index(0), index(m_visible.size() - 1), { RichTextRole });
    emit highlightChanged();
}

// 成批淘汰最旧行：只对可见行发删除通知并修正索引，避免整表 reset（高频日志时界面不再整屏重建）
void SerialLogModel::trimOldestRows(int removeCount)
{
    removeCount = qBound(0, removeCount, m_rows.size());
    if (removeCount <= 0)
        return;
    int visRemoved = 0;
    while (visRemoved < m_visible.size() && m_visible.at(visRemoved) < removeCount)
        ++visRemoved;
    if (visRemoved > 0) {
        beginRemoveRows(QModelIndex(), 0, visRemoved - 1);
        m_visible.remove(0, visRemoved);
        for (int &idx : m_visible)
            idx -= removeCount;
        m_rows.remove(0, removeCount);
        endRemoveRows();
    } else {
        for (int &idx : m_visible)
            idx -= removeCount;
        m_rows.remove(0, removeCount);
    }
}

void SerialLogModel::appendRow(int dir, const QByteArray &raw, const QString &text, const QDateTime &time)
{
    PendingRow p;
    p.dir = dir;
    p.raw = raw;
    p.text = text;
    p.time = time;
    appendRows(QVector<PendingRow>{p});
}

void SerialLogModel::appendRows(const QVector<PendingRow> &batch)
{
    if (batch.isEmpty())
        return;

    // 先构造行（此时 m_rows 尚未变化，matchesFilter 只看行内容与过滤条件）
    QVector<Row> staged;
    staged.reserve(batch.size());
    for (const PendingRow &p : batch) {
        Row row;
        row.dir = p.dir;
        row.time = p.time.isValid() ? p.time : QDateTime::currentDateTime();
        row.timeText = row.time.toString(QStringLiteral("HH:mm:ss.zzz"));
        row.raw = p.raw;
        row.text = p.text;
        row.plain = AnsiText::stripAnsi(p.text);
        rebuildRich(row);
        staged.append(row);
    }
    if (staged.size() > MaxRows)
        staged.remove(0, staged.size() - MaxRows);

    // 淘汰旧行直到能容纳本批（与逐行追加相同的 MaxRows 上限与成批粒度）
    while (!m_rows.isEmpty() && m_rows.size() + staged.size() > MaxRows) {
        const int need = m_rows.size() + staged.size() - MaxRows;
        trimOldestRows(qMin(qMax(MaxRows / 5, need), m_rows.size()));
    }

    // 匹配过滤的新行在可见列表末尾连续追加，只需一次插入通知
    QVector<int> visiblePositions;
    visiblePositions.reserve(staged.size());
    for (int i = 0; i < staged.size(); ++i) {
        if (matchesFilter(staged.at(i)))
            visiblePositions.append(i);
    }
    const int rowBase = m_rows.size();
    const int visStart = m_visible.size();
    if (!visiblePositions.isEmpty())
        beginInsertRows(QModelIndex(), visStart, visStart + visiblePositions.size() - 1);
    m_rows.reserve(rowBase + staged.size());
    for (const Row &row : staged)
        m_rows.append(row);
    for (int pos : visiblePositions)
        m_visible.append(rowBase + pos);
    if (!visiblePositions.isEmpty())
        endInsertRows();
    emit countChanged();
}

void SerialLogModel::appendSystem(const QString &text)
{
    appendRow(2, QByteArray(), text);
}

void SerialLogModel::appendError(const QString &text)
{
    appendRow(3, QByteArray(), text);
}

void SerialLogModel::redecodeRx(const std::function<QString(const QByteArray &)> &decoder)
{
    if (m_rows.isEmpty())
        return;
    for (Row &row : m_rows) {
        if (row.dir == 0 && !row.raw.isEmpty()) {
            row.text = decoder(row.raw);
            row.plain = AnsiText::stripAnsi(row.text);
            rebuildRich(row);
        }
    }
    rebuildView();
}

void SerialLogModel::clear()
{
    beginResetModel();
    m_rows.clear();
    m_visible.clear();
    endResetModel();
    emit countChanged();
}

QString SerialLogModel::toPlainText() const
{
    QString out;
    out.reserve(m_rows.size() * 48);
    for (const Row &row : m_rows) {
        QString dir;
        switch (row.dir) {
        case 0: dir = QStringLiteral("RX"); break;
        case 1: dir = QStringLiteral("TX"); break;
        case 3: dir = QStringLiteral("ERR"); break;
        default: dir = QStringLiteral("SYS"); break;
        }
        out += QLatin1Char('[') + row.timeText + QLatin1String("] ")
             + dir + QStringLiteral("  ") + displayPlain(row) + QLatin1Char('\n');
    }
    return out;
}
