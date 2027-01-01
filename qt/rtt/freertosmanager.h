#pragma once

#include <QObject>
#include <QAbstractListModel>
#include <QVariantList>
#include <QVariantMap>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QByteArray>
#include "systemviewparser.h"
#include "jlinkapi.h"

class SystemViewWorker : public QObject
{
    Q_OBJECT
public slots:
    void start(const QVariantMap &cfg);
    void stop();

signals:
    void status(const QString &text);
    void error(const QString &text);
    void connectedChanged(bool connected);
    void data(const QByteArray &bytes);

private slots:
    void poll();

private:
    void cleanup();
    bool sleepInterruptible(int ms);

    JLinkApi m_api;
    bool m_running = false;
    bool m_stopping = false;
    int m_channel = 1;
    QTimer *m_timer = nullptr;
};

// 事件列表增量模型：支持追加/淘汰前端行，避免整体替换模型导致 ListView 滚动位置丢失
class SvEventModel : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Role {
        EventIndexRole = Qt::UserRole + 1,
        TimeMsRole,
        ContextRole,
        EventNameRole,
        ResourceRole,
        DetailRole,
        KindRole
    };

    struct Row {
        int eventIndex = 0;
        double timeMs = 0.0;
        QString context;
        QString event;
        QString resource;
        QString detail;
        QString kind;
    };

    explicit SvEventModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void clear();
    void sync(const QVector<SystemViewParser::Event> &events, quint64 base, double msPerCycle);

signals:
    void trimmed(int count);

private:
    QVector<Row> m_rows;
};

class FreeRtosManager : public QObject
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
    Q_PROPERTY(int svChannel READ svChannel WRITE setSvChannel NOTIFY configChanged)
    Q_PROPERTY(double cpuFreq READ cpuFreq WRITE setCpuFreq NOTIFY configChanged)
    Q_PROPERTY(bool autoScroll READ autoScroll WRITE setAutoScroll NOTIFY configChanged)
    Q_PROPERTY(bool follow READ follow WRITE setFollow NOTIFY configChanged)
    Q_PROPERTY(QString sysDesc READ sysDesc NOTIFY dataUpdated)
    Q_PROPERTY(int taskCount READ taskCount NOTIFY dataUpdated)
    Q_PROPERTY(int eventTotal READ eventTotal NOTIFY dataUpdated)
    Q_PROPERTY(int switchCount READ switchCount NOTIFY dataUpdated)
    Q_PROPERTY(double runTimeMs READ runTimeMs NOTIFY dataUpdated)
    Q_PROPERTY(double cpuLoad READ cpuLoad NOTIFY dataUpdated)
    Q_PROPERTY(QVariantList tasks READ tasks NOTIFY dataUpdated)
    Q_PROPERTY(SvEventModel* eventModel READ eventModel CONSTANT)
    Q_PROPERTY(QVariantList timelineRows READ timelineRows NOTIFY dataUpdated)
    Q_PROPERTY(double viewStartMs READ viewStartMs NOTIFY dataUpdated)
    Q_PROPERTY(double viewEndMs READ viewEndMs NOTIFY dataUpdated)
    Q_PROPERTY(double viewSpanMs READ viewSpanMs NOTIFY dataUpdated)
    Q_PROPERTY(int dataVersion READ dataVersion NOTIFY dataUpdated)

public:
    explicit FreeRtosManager(QObject *parent = nullptr);
    ~FreeRtosManager() override;

    bool connected() const { return m_connected; }
    bool connecting() const { return m_connecting; }
    bool paused() const { return m_paused; }
    bool offline() const { return m_offline; }
    QString statusText() const { return m_statusText; }
    // 当前会话收到的 SystemView 原始字节流（保存会话 / CLI 离线解析用）
    const QByteArray &rawTrace() const { return m_traceRaw; }
    QVariantList chips() const { return m_chips; }
    int chipIndex() const;
    QString chipName() const { return m_chipName; }
    QString device() const { return m_device; }
    QString interfaceName() const { return m_interfaceName; }
    int speed() const { return m_speed; }
    QString dllPath() const { return m_dllPath; }
    QString searchStart() const { return m_searchStart; }
    QString searchSize() const { return m_searchSize; }
    int svChannel() const { return m_svChannel; }
    double cpuFreq() const { return static_cast<double>(m_cpuFreq); }
    bool autoScroll() const { return m_autoScroll; }
    bool follow() const { return m_follow; }
    QString sysDesc() const { return m_sysDesc; }
    int taskCount() const { return m_taskCount; }
    int eventTotal() const { return m_eventTotal; }
    int switchCount() const { return m_switchCount; }
    double runTimeMs() const { return m_runTimeMs; }
    double cpuLoad() const { return m_cpuLoad; }
    QVariantList tasks() const { return m_tasks; }
    SvEventModel *eventModel() { return &m_eventModel; }
    QVariantList timelineRows() const { return m_timelineRows; }
    double viewStartMs() const { return m_viewStartMs; }
    double viewEndMs() const { return m_viewEndMs; }
    double viewSpanMs() const { return m_viewSpanMs; }
    int dataVersion() const { return m_dataVersion; }

    void setPaused(bool paused);
    void setDevice(const QString &device);
    void setInterfaceName(const QString &name);
    void setSpeed(int speed);
    void setDllPath(const QString &path);
    void setSearchStart(const QString &value);
    void setSearchSize(const QString &value);
    void setSvChannel(int channel);
    void setCpuFreq(double freq);
    void setAutoScroll(bool enabled);
    void setFollow(bool enabled);

    Q_INVOKABLE void toggle();
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void selectChip(int index);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void panTimeline(double startMs);
    Q_INVOKABLE void zoomTimeline(double factor, double anchorFraction);
    Q_INVOKABLE void resetTimelineView();
    Q_INVOKABLE void saveCsv(const QUrl &url);
    // 保存 / 离线打开 SystemView 会话（.lbsv：CPU 频率 + 原始事件流，复现时间轴/任务/事件）
    Q_INVOKABLE void saveSession(const QUrl &url);
    Q_INVOKABLE bool openSession(const QUrl &url);
    Q_INVOKABLE void loadDemoData();

signals:
    void stateChanged();
    void statusChanged();
    void configChanged();
    void pausedChanged();
    void dataUpdated();
    void aboutToConnect();

private slots:
    void onWorkerStatus(const QString &text);
    void onWorkerError(const QString &text);
    void onWorkerConnected(bool connected);
    void onWorkerData(const QByteArray &bytes);
    void refresh();

private:
    void loadConfig();
    void saveConfig();
    void scheduleRefresh();
    void rebuildSnapshots();
    void syncEventModel();

    QThread m_thread;
    SystemViewWorker *m_worker = nullptr;
    SystemViewParser m_parser;
    QSettings m_settings;
    QTimer m_refreshTimer;

    QVariantList m_chips;
    QString m_chipName;
    QString m_device;
    QString m_interfaceName = QStringLiteral("swd");
    int m_speed = 4000;
    QString m_dllPath;
    QString m_searchStart;
    QString m_searchSize;
    int m_svChannel = 1;
    quint32 m_cpuFreq = 72000000;
    bool m_autoScroll = true;
    bool m_follow = true;

    bool m_connected = false;
    bool m_connecting = false;
    bool m_paused = false;
    bool m_demo = false;
    bool m_offline = false;
    QByteArray m_traceRaw;
    QString m_statusText = QStringLiteral("未连接");

    QString m_sysDesc;
    int m_taskCount = 0;
    int m_eventTotal = 0;
    int m_switchCount = 0;
    double m_runTimeMs = 0.0;
    double m_cpuLoad = 0.0;
    double m_viewStartMs = 0.0;
    double m_viewEndMs = 0.0;
    double m_viewSpanMs = 300.0;
    double m_manualStartMs = 0.0;
    QVariantList m_tasks;
    SvEventModel m_eventModel;
    int m_lastTotalEventCount = 0;
    QVariantList m_timelineRows;
    int m_dataVersion = 0;
};
