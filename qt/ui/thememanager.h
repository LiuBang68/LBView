#pragma once

#include <QObject>
#include <QVariantMap>
#include <QVariantList>
#include <QSettings>

class ThemeManager : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString currentTheme READ currentTheme WRITE setCurrentTheme NOTIFY themeChanged)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY themeChanged)
    Q_PROPERTY(QVariantList themes READ themes CONSTANT)

public:
    explicit ThemeManager(QObject *parent = nullptr);

    QString currentTheme() const { return m_current; }
    void setCurrentTheme(const QString &id);
    QVariantMap colors() const;
    QVariantList themes() const;

signals:
    void themeChanged();

private:
    QString m_current;
    QSettings m_settings;
};
