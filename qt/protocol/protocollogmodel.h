#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QVariantList>
#include <QVector>

class ProtocolLogModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles {
        TimeRole = Qt::UserRole + 1,
        SummaryRole,
        RawRole,
        ValidRole,
        FieldsRole
    };

    struct Row {
        QDateTime time;
        QString summary;
        QString rawHex;
        bool valid = true;
        QVariantList fields;
    };

    explicit ProtocolLogModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_rows.size(); }
    void appendFrame(const QString &rawHex, const QString &summary, bool valid,
                     const QVariantList &fields);
    void clear();

signals:
    void countChanged();

private:
    QVector<Row> m_rows;
    static constexpr int MaxRows = 1000;
};
