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
    QString out;
    out.reserve(bytes.size() * 3);
    for (int i = 0; i < bytes.size(); ++i) {
        if (i > 0) out += QLatin1Char(' ');
        out += QStringLiteral("%1").arg(static_cast<quint8>(bytes.at(i)), 2, 16, QLatin1Char('0')).toUpper();
    }
    return out;
}

QString SerialLogModel::displayPlain(const Row &row) const
{
    if (m_hexMode && !row.raw.isEmpty() && (row.dir == 0 || row.dir == 1))
        return hexString(row.raw);
    return row.plain;
}

QString SerialLogModel::displayText(const Row &row) const
{
    if (m_hexMode && !row.raw.isEmpty() && (row.dir == 0 || row.dir == 1))
        return hexString(row.raw);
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
        return row.time.toString(QStringLiteral("HH:mm:ss.zzz"));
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

void SerialLogModel::appendRow(int dir, const QByteArray &raw, const QString &text, const QDateTime &time)
{
    if (m_rows.size() >= MaxRows) {
        const int removeCount = qMin(MaxRows / 5, m_rows.size());
        beginResetModel();
        m_rows.remove(0, removeCount);
        m_visible.clear();
        for (int i = 0; i < m_rows.size(); ++i) {
            if (matchesFilter(m_rows.at(i)))
                m_visible.append(i);
        }
        endResetModel();
        emit countChanged();
    }

    Row row;
    row.dir = dir;
    row.time = time.isValid() ? time : QDateTime::currentDateTime();
    row.raw = raw;
    row.text = text;
    row.plain = AnsiText::stripAnsi(text);
    rebuildRich(row);

    // m_rows 保存全部行；只有可见行才通过 m_visible 通知视图插入，
    // 否则同一次追加会出现两次行插入通知（视图行数与通知不一致会破坏委托模型）。
    const int rowIdx = m_rows.size();
    m_rows.append(row);
    if (matchesFilter(row)) {
        const int visPos = m_visible.size();
        beginInsertRows(QModelIndex(), visPos, visPos);
        m_visible.append(rowIdx);
        endInsertRows();
    }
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
        out += QLatin1Char('[') + row.time.toString(QStringLiteral("HH:mm:ss.zzz")) + QLatin1String("] ")
             + dir + QStringLiteral("  ") + displayPlain(row) + QLatin1Char('\n');
    }
    return out;
}
