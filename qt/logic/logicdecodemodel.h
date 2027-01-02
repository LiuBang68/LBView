#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QVariantList>
#include <QVector>

// 协议解析结果列表模型：供 QML ListView 直接绑定。
// 增量更新（syncFrom）只在尾部追加/头部淘汰时发出最小行通知，
// 显示用时间/宽度字符串按行懒格式化并缓存，避免每次解码重建全部 QVariantMap。
class LogicDecodeModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Roles {
        ProtocolRole = Qt::UserRole + 1,
        LabelRole,
        TimeMsRole,
        WidthUsRole,
        DataRole,
        StartSampleRole,
        EndSampleRole
    };

    struct Row {
        QString protocol;
        QString label;
        QString data;
        qint64 startSample = 0;
        qint64 endSample = 0;
        // 按采样率懒格式化的显示文本
        mutable QString timeMsText;
        mutable QString widthUsText;
        mutable double formattedSr = -1.0;
    };

    explicit LogicDecodeModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_rows.size(); }
    double sampleRate() const { return m_sampleRate; }

    // 将模型同步为 desired：保留公共前缀与公共后缀，只对中间差异发 remove/insert 通知
    void syncFrom(const QVector<Row> &desired, double sampleRate);
    void clearAll();
    QVariantList toVariantList() const;

    const QVector<Row> &rows() const { return m_rows; }

    // 与旧 decoded() 的 QVariantMap 键一致：protocol/label/timeMs/widthUs/data/startSample/endSample
    QVariantMap rowToVariantMap(const Row &row) const;

private:
    static bool sameRow(const Row &a, const Row &b);
    static void ensureFormatted(const Row &row, double sr);

    QVector<Row> m_rows;
    double m_sampleRate = 0.0;
};
