#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVariantList>
#include <QVector>

// SEGGER SystemView 二进制事件解析器（FreeRTOS 调试页使用）
class SystemViewParser
{
public:
    struct Task {
        int id = 0;
        QString name;
        int prio = -1;
        QString state = QStringLiteral("ready");
        quint64 execTime = 0;
        int activations = 0;
        quint64 lastRun = 0;
        quint64 minRun = 0;
        quint64 maxRun = 0;
        bool hasStack = false;
        quint32 stackBase = 0;
        quint32 stackSize = 0;
        quint32 stackUsage = 0; // 峰值使用量（0 表示固件未上报）
        QString color;
    };

    struct Event {
        int index = 0;
        quint64 timestamp = 0;
        QString context;
        QString event;
        QString resource;
        QString detail;
        QString kind;
    };

    struct Segment {
        int taskId = 0;
        QString name;
        quint64 start = 0;
        quint64 end = 0;
        QString kind; // task / idle / isr
        QString color;
    };

    explicit SystemViewParser(quint32 cpuFreq = 72000000);

    void setCpuFreq(quint32 freq) { m_cpuFreq = freq; }
    quint32 cpuFreq() const { return m_cpuFreq; }
    void reset();
    void feed(const QByteArray &data);

    bool traceConnected() const { return m_traceConnected; }
    quint64 timestampBase() const { return m_base; }
    quint64 lastTimestamp() const { return m_timestamp; }
    QString sysDesc() const { return m_sysDesc; }
    // 中断名（来自 SYSDESC 的 I#<n>=<name> 字段），未知时返回空
    QString isrName(int irq) const { return m_isrNames.value(irq); }
    int switchCount() const { return m_switchCount; }
    int totalEventCount() const { return m_totalEventCount; }
    const QHash<int, Task> &tasks() const { return m_tasks; }
    const QVector<Event> &events() const { return m_events; }
    const QVector<Segment> &segments() const { return m_segments; }

    static QString colorForTask(int id, const QString &name);

private:
    struct Packet {
        int eventId = 0;
        quint64 timestamp = 0;
        QVariantList params;
        int totalLen = 0;
    };

    // 返回值: 1=解析成功, 0=数据不完整需要等待, -1=数据无效需要跳过
    int parsePacket(const QByteArray &data, int offset, Packet &pkt);
    void handlePacket(const Packet &pkt);
    Task &ensureTask(int id, const QString &name = QString(), int prio = -1);
    quint64 closeCurrentRun(quint64 timestamp);
    void startTaskRun(int id, quint64 timestamp);
    void startIdleRun(quint64 timestamp);
    void pushEvent(quint64 timestamp, const QString &context, const QString &event,
                   const QString &resource, const QString &detail, const QString &kind);

    static int readU32(const QByteArray &data, int &offset, int limit, quint32 &value);
    static int readString(const QByteArray &data, int &offset, int limit, QString &value);

    QByteArray m_buffer;
    quint64 m_timestamp = 0;
    quint64 m_base = 0;
    quint32 m_cpuFreq = 72000000;
    bool m_traceConnected = false;
    QString m_sysDesc;      // 界面显示用的目标描述（优先取 SYSDESC 的 N= 应用名）
    QString m_appName;
    QString m_deviceName;
    QString m_osName;
    QHash<int, QString> m_isrNames;
    int m_switchCount = 0;
    int m_totalEventCount = 0;

    struct CurrentRun {
        bool active = false;
        int taskId = 0;
        QString name;
        quint64 start = 0;
    };
    CurrentRun m_currentRun;
    int m_currentISR = -1;
    QHash<int, quint64> m_isrStart;

    QHash<int, Task> m_tasks;
    QVector<Event> m_events;
    QVector<Segment> m_segments;

    int m_maxEvents = 2000;
    int m_maxSegments = 12000;
};

// 生成一段演示用的 SystemView 二进制事件流（用于 --demo 与自测）
QByteArray buildDemoSystemViewStream(quint32 cpuFreq);
