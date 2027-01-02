#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QVariantList>
#include <QVector>
#include <functional>

#include "ansi.h"

class SerialLogModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countChanged)
    Q_PROPERTY(QString filterText READ filterText WRITE setFilterText NOTIFY filterChanged)
    Q_PROPERTY(int filterDir READ filterDir WRITE setFilterDir NOTIFY filterChanged)
    Q_PROPERTY(QVariantList highlightRules READ highlightRules WRITE setHighlightRules NOTIFY highlightChanged)

public:
    enum Roles {
        DirectionRole = Qt::UserRole + 1,
        TimeRole,
        TextRole,
        DirTypeRole,
        RichTextRole
    };

    struct Row {
        int dir = 0; // 0 RX, 1 TX, 2 SYS, 3 ERR
        QDateTime time;
        QString timeText; // 缓存的 "HH:mm:ss.zzz"
        QByteArray raw;
        QString text;   // 原始解码文本（可能含 ANSI 转义）
        QString plain;  // 去掉 ANSI 后的纯文本
        QString rich;   // 富文本（ANSI 样式 + 高亮规则），无样式时为空
        // HEX 显示文本：首次以 HEX 显示时生成并缓存（raw 写入后不再变化）
        mutable QString hexCache;
        mutable bool hexCacheReady = false;
    };

    explicit SerialLogModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // count 为过滤后可见行数，totalCount 为全部行数
    int count() const { return m_visible.size(); }
    int totalCount() const { return m_rows.size(); }

    void setHexMode(bool hex);
    bool hexMode() const { return m_hexMode; }

    // 日志过滤（关键字不区分大小写，按当前显示文本匹配）与方向过滤（-1 全部 / 0 RX / 1 TX / 2 SYS / 3 ERR）
    QString filterText() const { return m_filterText; }
    void setFilterText(const QString &text);
    int filterDir() const { return m_filterDir; }
    void setFilterDir(int dir);

    // 高亮规则：[{ "text": "ERROR", "color": "#F87171" }, ...]
    QVariantList highlightRules() const;
    void setHighlightRules(const QVariantList &rules);

    // 批量追加（同一事件循环内连续到达的多行）：整批只发一次行插入通知与 countChanged
    struct PendingRow {
        int dir = 0;
        QByteArray raw;
        QString text;
        QDateTime time;
    };
    void appendRows(const QVector<PendingRow> &batch);
    void appendRow(int dir, const QByteArray &raw, const QString &text,
                   const QDateTime &time = QDateTime());
    void appendSystem(const QString &text);
    void appendError(const QString &text);

    void redecodeRx(const std::function<QString(const QByteArray &)> &decoder);
    void clear();
    QString toPlainText() const;

signals:
    void countChanged();
    void filterChanged();
    void highlightChanged();

private:
    static QString hexString(const QByteArray &bytes);
    static const QString &hexTextFor(const Row &row);
    bool usesHex(const Row &row) const;
    const QString &displayPlain(const Row &row) const;
    const QString &displayText(const Row &row) const;
    bool matchesFilter(const Row &row) const;
    void trimOldestRows(int removeCount);
    void rebuildView();
    void rebuildRich(Row &row) const;

    QVector<Row> m_rows;
    QVector<int> m_visible; // 过滤后可见行在 m_rows 中的下标
    bool m_hexMode = false;
    QString m_filterText;
    int m_filterDir = -1;
    QList<AnsiHighlight> m_highlights;
    static constexpr int MaxRows = 5000;
};
