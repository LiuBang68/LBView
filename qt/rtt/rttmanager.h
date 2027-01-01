#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QHash>
#include <QByteArray>
#include "rttlogmodel.h"
#include "jlinkapi.h"

class RttWorker : public QObject
{
    Q_OBJECT
public slots:
    void start(const QVariantMap &cfg);
    void stop();
    void write(int channel, const QByteArray &data);

signals:
    void status(const QString &text);
    void error(const QString &text);
    void connectedChanged(bool connected);
    void data(int channel, const QByteArray &bytes);
    void channelsDetected(const QVariantList &channels);

private slots:
    void poll();

private:
    void cleanup();
    bool sleepInterruptible(int ms);

    JLinkApi m_api;
    bool m_running = false;
    bool m_stopping = false;
    QList<int> m_channels;
    QTimer *m_timer = nullptr;
};

class RttManager : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool connected READ connected NOTIFY stateChanged)
    Q_PROPERTY(bool connecting READ connecting NOTIFY stateChanged)
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY pausedChanged)
    Q_PROPERTY(bool offline READ offline NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(QVariantList chips READ chips CONSTANT)
    Q_PROPERTY(int chipIndex READ chipIndex NOTIFY configChanged)
    Q_PROPERTY(QString chipName READ chipName NOTIFY configChanged)
    Q_PROPERTY(QString device READ device WRITE setDevice NOTIFY configChanged)
    Q_PROPERTY(QString interfaceName READ interfaceName WRITE setInterfaceName NOTIFY configChanged)
    Q_PROPERTY(int speed READ speed WRITE setSpeed NOTIFY configChanged)
    Q_PROPERTY(QString dllPath READ dllPath WRITE setDllPath NOTIFY configChanged)
    Q_PROPERTY(QString searchStart READ searchStart WRITE setSearchStart NOTIFY configChanged)
    Q_PROPERTY(QString searchSize READ searchSize WRITE setSearchSize NOTIFY configChanged)
    Q_PROPERTY(int encoding READ encoding WRITE setEncoding NOTIFY configChanged)
    Q_PROPERTY(bool autoDetect READ autoDetect WRITE setAutoDetect NOTIFY configChanged)
    Q_PROPERTY(QVariantList selectedChannels READ selectedChannels NOTIFY configChanged)
    Q_PROPERTY(QVariantList channels READ channels NOTIFY channelsChanged)
    Q_PROPERTY(int activeChannel READ activeChannel NOTIFY activeChannelChanged)
    Q_PROPERTY(bool showTimestamp READ showTimestamp WRITE setShowTimestamp NOTIFY configChanged)
    Q_PROPERTY(bool autoScroll READ autoScroll WRITE setAutoScroll NOTIFY configChanged)
    Q_PROPERTY(RttLogModel *logModel READ logModel CONSTANT)

public:
    explicit RttManager(QObject *parent = nullptr);
    ~RttManager() override;

    bool connected() const { return m_connected; }
    bool connecting() const { return m_connecting; }
    bool paused() const { return m_paused; }
    bool offline() const { return m_offline; }
    QString statusText() const { return m_statusText; }
    QVariantList chips() const { return m_chips; }
    int chipIndex() const;
    QString chipName() const { return m_chipName; }
    QString device() const { return m_device; }
    QString interfaceName() const { return m_interfaceName; }
    int speed() const { return m_speed; }
    QString dllPath() const { return m_dllPath; }
    QString searchStart() const { return m_searchStart; }
    QString searchSize() const { return m_searchSize; }
    int encoding() const { return m_encoding; }
    bool autoDetect() const { return m_autoDetect; }
    QVariantList selectedChannels() const;
    QVariantList channels() const { return m_channels; }
    int activeChannel() const { return m_activeChannel; }
    bool showTimestamp() const { return m_showTimestamp; }
    bool autoScroll() const { return m_autoScroll; }
    RttLogModel *logModel() { return &m_model; }

    void setPaused(bool paused);
    void setDevice(const QString &device);
    void setInterfaceName(const QString &name);
    void setSpeed(int speed);
    void setDllPath(const QString &path);
    void setSearchStart(const QString &value);
    void setSearchSize(const QString &value);
    void setEncoding(int encoding);
    void setAutoDetect(bool enabled);
    void setShowTimestamp(bool enabled);
    void setAutoScroll(bool enabled);

    Q_INVOKABLE void toggle();
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void selectChip(int index);
    Q_INVOKABLE void toggleChannel(int channel);
    Q_INVOKABLE void setActiveChannel(int channel);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void write(const QString &text, bool appendNewline);
    Q_INVOKABLE void saveLog(const QUrl &url);
    // 会话保存 / 离线打开（.lbrtt，保留通道、时间戳、级别与原始文本）
    Q_INVOKABLE void saveSession(const QUrl &url);
    Q_INVOKABLE bool openSession(const QUrl &url);
    Q_INVOKABLE void loadDemoData();

signals:
    void stateChanged();
    void statusChanged();
    void configChanged();
    void channelsChanged();
    void activeChannelChanged();
    void pausedChanged();
    void aboutToConnect();

private slots:
    void onWorkerStatus(const QString &text);
    void onWorkerError(const QString &text);
    void onWorkerConnected(bool connected);
    void onWorkerData(int channel, const QByteArray &bytes);
    void onWorkerChannels(const QVariantList &channels);
    void flushPending();

private:
    void loadConfig();
    void saveConfig();
    void appendLine(int channel, const QString &text, int level);
    void handleDecodedLine(int channel, const QString &text);
    static QString decodeBytes(const QByteArray &bytes, int encoding);
    static QByteArray encodeText(const QString &text, int encoding);
    static int detectLevel(const QString &text);

    QThread m_thread;
    RttWorker *m_worker = nullptr;
    RttLogModel m_model;
    QSettings m_settings;
    QTimer m_flushTimer;
    QHash<int, QByteArray> m_pending;

    QVariantList m_chips;
    QString m_chipName;
    QString m_device;
    QString m_interfaceName = QStringLiteral("swd");
    int m_speed = 4000;
    QString m_dllPath;
    QString m_searchStart;
    QString m_searchSize;
    int m_encoding = 0;
    bool m_autoDetect = true;
    QList<int> m_selectedChannels;
    QVariantList m_channels;
    int m_activeChannel = -1;
    bool m_showTimestamp = true;
    bool m_autoScroll = true;
    bool m_connected = false;
    bool m_connecting = false;
    bool m_paused = false;
    bool m_demo = false;
    bool m_offline = false;
    QString m_statusText = QStringLiteral("未连接");
};
