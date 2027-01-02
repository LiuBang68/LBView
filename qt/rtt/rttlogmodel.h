#pragma once

#include <QAbstractListModel>
#include <QVector>
#include <QString>

class RttLogModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles {
        ChannelRole = Qt::UserRole + 1,
        TimeRole,
        TextRole,
        LevelRole,
        TagRole,
        RichTextRole
    };

    struct Row {
        int channel = -1;
        QString time;
        QString text;
        QString rich; // ANSI 富文本，无样式时为空
        int level = 0;
    };

    explicit RttLogModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_view.size(); }
    int totalCount() const { return m_all.size(); }
    int filterChannel() const { return m_filter; }
    int allCount() const { return m_all.size(); }
    Row allRow(int index) const { return m_all.value(index); }

    // 批量追加（同一批 RTT 数据/离线会话中的多行）：只发一次行插入通知与 countChanged
    struct PendingRow {
        int channel = -1;
        QString time; // 为空时取当前时间
        QString text;
        int level = 0;
    };
    void appendRows(const QVector<PendingRow> &batch);
    void append(int channel, const QString &text, int level);
    // 带指定时间戳追加（离线会话回放用）
    void appendWithTime(int channel, const QString &time, const QString &text, int level);
    void clear();
    void setFilterChannel(int channel);

signals:
    void countChanged();

private:
    bool matches(const Row &row) const;
    void trimView();

    QVector<Row> m_all;
    QVector<Row> m_view;
    int m_filter = -1;
    int m_maxRows = 5000;
    int m_maxAllRows = 20000;
};
