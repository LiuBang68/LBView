#pragma once

#include <QObject>
#include <QVariantList>
#include <QStringList>
#include <QSettings>
#include <QList>
#include "serialsession.h"

class SerialManager : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY sessionsChanged)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY currentIndexChanged)
    Q_PROPERTY(SerialSession* currentSession READ currentSession NOTIFY currentIndexChanged)
    Q_PROPERTY(QVariantList ports READ ports NOTIFY portsChanged)
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QStringList history READ history NOTIFY historyChanged)

public:
    explicit SerialManager(QObject *parent = nullptr);

    QVariantList sessions() const;
    int currentIndex() const { return m_currentIndex; }
    SerialSession *currentSession() const;
    QVariantList ports() const { return m_ports; }
    QVariantList presets() const { return m_presets; }
    QStringList history() const { return m_history; }

    Q_INVOKABLE void refreshPorts();
    Q_INVOKABLE void addSession();
    Q_INVOKABLE void removeSession(int index);
    Q_INVOKABLE void selectSession(int index);
    Q_INVOKABLE void addPreset(const QString &name, const QString &value);
    Q_INVOKABLE void removePreset(int index);
    Q_INVOKABLE void sendPreset(int index);
    Q_INVOKABLE void loadDemoData();
    Q_INVOKABLE QVariantMap windowState() const;
    Q_INVOKABLE void saveWindowState(int x, int y, int width, int height, bool maximized);
    Q_INVOKABLE int sidebarWidth() const;
    Q_INVOKABLE int sendAreaHeight() const;
    Q_INVOKABLE int plotAreaHeight() const;
    Q_INVOKABLE void savePlotHeight(int height);
    Q_INVOKABLE int freertosTimelineHeight() const;
    Q_INVOKABLE int freertosTasksHeight() const;
    Q_INVOKABLE int freertosEventsHeight() const;
    Q_INVOKABLE void saveUiSizes(int sidebarWidth, int sendAreaHeight, int timelineHeight, int tasksHeight, int eventsHeight = 280);

signals:
    void sessionsChanged();
    void currentIndexChanged();
    void portsChanged();
    void presetsChanged();
    void historyChanged();

private slots:
    void addHistory(const QString &text);

private:
    void loadSettings();
    void restoreSessions();
    void saveSessions();
    void connectSession(SerialSession *session);
    void savePresets();
    void saveHistory();
    static int portNumber(const QString &portName);

    QList<SerialSession *> m_sessions;
    int m_currentIndex = -1;
    int m_nextId = 1;
    QVariantList m_ports;
    QVariantList m_presets;
    QStringList m_history;
    QVariantList m_savedSessions;
    int m_savedIndex = 0;
    bool m_restoring = false;
    QSettings m_settings;
};
