#include "systemviewparser.h"

#include <QStringList>

namespace {

enum SvEventId {
    EVT_NOP = 0,
    EVT_OVERFLOW = 1,
    EVT_ISR_ENTER = 2,
    EVT_ISR_EXIT = 3,
    EVT_TASK_START_EXEC = 4,
    EVT_TASK_STOP_EXEC = 5,
    EVT_TASK_START_READY = 6,
    EVT_TASK_STOP_READY = 7,
    EVT_TASK_CREATE = 8,
    EVT_TASK_INFO = 9,
    EVT_TRACE_START = 10,
    EVT_TRACE_STOP = 11,
    EVT_SYSTIME_CYCLES = 12,
    EVT_SYSTIME_US = 13,
    EVT_SYSDESC = 14,
    EVT_IDLE = 17,
    EVT_ISR_TO_SCHEDULER = 18,
    EVT_STACK_INFO = 21,
    EVT_INIT = 24,
    EVT_NAME_RESOURCE = 25,
    EVT_TASK_TERMINATE = 29
};

} // namespace

SystemViewParser::SystemViewParser(quint32 cpuFreq)
    : m_cpuFreq(cpuFreq)
{
}

void SystemViewParser::reset()
{
    m_buffer.clear();
    m_timestamp = 0;
    m_base = 0;
    m_traceConnected = false;
    m_sysDesc.clear();
    m_appName.clear();
    m_deviceName.clear();
    m_osName.clear();
    m_isrNames.clear();
    m_switchCount = 0;
    m_totalEventCount = 0;
    m_currentRun = CurrentRun();
    m_currentISR = -1;
    m_isrStart.clear();
    m_tasks.clear();
    m_events.clear();
    m_segments.clear();
}

QString SystemViewParser::colorForTask(int id, const QString &name)
{
    if (id == -1 || name.compare(QStringLiteral("idle"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("#7d8fa8");
    if (name.compare(QStringLiteral("tmr svc"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("#f48aa2");
    if (name.startsWith(QStringLiteral("ISR"), Qt::CaseInsensitive))
        return QStringLiteral("#ff5c73");

    static const QStringList palette = {
        QStringLiteral("#6dd6bd"), QStringLiteral("#74b7ff"), QStringLiteral("#f4c35e"),
        QStringLiteral("#f07f93"), QStringLiteral("#a98cff"), QStringLiteral("#74d66b"),
        QStringLiteral("#ff9f58"), QStringLiteral("#59d4e8")
    };
    uint hash = 0;
    for (const QChar &c : name)
        hash = hash * 31u + c.unicode();
    return palette.at(static_cast<int>(hash % static_cast<uint>(palette.size())));
}

int SystemViewParser::readU32(const QByteArray &data, int &offset, int limit, quint32 &value)
{
    quint32 result = 0;
    int shift = 0;
    int i = offset;
    while (i < limit) {
        const quint8 b = static_cast<quint8>(data.at(i++));
        result |= static_cast<quint32>(b & 0x7F) << shift;
        shift += 7;
        if ((b & 0x80) == 0) {
            value = result;
            offset = i;
            return 1;
        }
        if (shift > 28)
            return -1;
    }
    return 0;
}

int SystemViewParser::readString(const QByteArray &data, int &offset, int limit, QString &value)
{
    if (offset >= limit)
        return 0;
    int pos = offset;
    int len = static_cast<quint8>(data.at(pos++));
    if (len == 255) {
        if (pos + 2 > limit)
            return 0;
        len = (static_cast<quint8>(data.at(pos)) << 8) | static_cast<quint8>(data.at(pos + 1));
        pos += 2;
    }
    if (len < 0 || pos + len > limit)
        return 0;
    value = QString::fromLatin1(data.constData() + pos, len);
    offset = pos + len;
    return 1;
}

int SystemViewParser::parsePacket(const QByteArray &data, int offset, Packet &pkt)
{
    const int size = data.size();
    if (size - offset < 2)
        return 0;

    int pos = offset;
    pkt = Packet();
    pkt.eventId = static_cast<quint8>(data.at(pos++));

    if (pkt.eventId == EVT_NOP) {
        pkt.timestamp = m_timestamp;
        pkt.totalLen = 1;
        return 1;
    }

    auto pushU32 = [&]() -> int {
        quint32 v = 0;
        const int r = readU32(data, pos, size, v);
        if (r == 1)
            pkt.params.append(QVariant::fromValue<qulonglong>(v));
        return r;
    };

    if (pkt.eventId >= EVT_INIT) {
        quint32 payloadLen = 0;
        int r = readU32(data, pos, size, payloadLen);
        if (r != 1)
            return r;
        if (pos + static_cast<int>(payloadLen) > size)
            return 0;
        const int end = pos + static_cast<int>(payloadLen);
        int p = pos;
        if (pkt.eventId == EVT_INIT) {
            while (p < end) {
                quint32 v = 0;
                const int pr = readU32(data, p, end, v);
                if (pr != 1)
                    break;
                pkt.params.append(QVariant::fromValue<qulonglong>(v));
            }
        } else if (pkt.eventId == EVT_NAME_RESOURCE) {
            quint32 id = 0;
            const int pr = readU32(data, p, end, id);
            if (pr == 1) {
                pkt.params.append(QVariant::fromValue<qulonglong>(id));
                QString name;
                if (readString(data, p, end, name) == 1)
                    pkt.params.append(name);
            }
        }
        pos = end;
        quint32 tsDelta = 0;
        r = readU32(data, pos, size, tsDelta);
        if (r != 1)
            return r;
        m_timestamp += tsDelta;
        pkt.timestamp = m_timestamp;
        pkt.totalLen = pos - offset;
        return 1;
    }

    int r = 0;
    switch (pkt.eventId) {
    case EVT_OVERFLOW:
    case EVT_ISR_ENTER:
    case EVT_TASK_START_EXEC:
    case EVT_TASK_START_READY:
    case EVT_TASK_CREATE:
    case EVT_TASK_TERMINATE:
        if ((r = pushU32()) != 1)
            return r;
        break;
    case EVT_TASK_STOP_READY:
        if ((r = pushU32()) != 1) return r;
        if ((r = pushU32()) != 1) return r;
        break;
    case EVT_TASK_INFO: {
        if ((r = pushU32()) != 1) return r;
        if ((r = pushU32()) != 1) return r;
        QString name;
        if ((r = readString(data, pos, size, name)) != 1) return r;
        pkt.params.append(name);
        break;
    }
    case EVT_SYSTIME_CYCLES:
        if ((r = pushU32()) != 1) return r;
        break;
    case EVT_SYSTIME_US:
        if ((r = pushU32()) != 1) return r;
        if ((r = pushU32()) != 1) return r;
        break;
    case EVT_SYSDESC: {
        QString desc;
        if ((r = readString(data, pos, size, desc)) != 1) return r;
        pkt.params.append(desc);
        break;
    }
    case EVT_STACK_INFO:
        if ((r = pushU32()) != 1) return r;
        if ((r = pushU32()) != 1) return r;
        if ((r = pushU32()) != 1) return r;
        if ((r = pushU32()) != 1) return r;
        break;
    case EVT_ISR_EXIT:
    case EVT_TASK_STOP_EXEC:
    case EVT_TRACE_START:
    case EVT_TRACE_STOP:
    case EVT_IDLE:
    case EVT_ISR_TO_SCHEDULER:
        break;
    default:
        // 未支持的短包按无参数处理，避免阻塞后续事件
        break;
    }

    quint32 tsDelta = 0;
    r = readU32(data, pos, size, tsDelta);
    if (r != 1)
        return r;
    m_timestamp += tsDelta;
    pkt.timestamp = m_timestamp;
    pkt.totalLen = pos - offset;
    return 1;
}

SystemViewParser::Task &SystemViewParser::ensureTask(int id, const QString &name, int prio)
{
    auto it = m_tasks.find(id);
    if (it == m_tasks.end()) {
        Task task;
        task.id = id;
        if (!name.isEmpty())
            task.name = name;
        else if (id == -1)
            task.name = QStringLiteral("Idle");
        else
            task.name = QStringLiteral("Task%1").arg(id);
        if (prio >= 0)
            task.prio = prio;
        task.color = colorForTask(id, task.name);
        it = m_tasks.insert(id, task);
    } else {
        const QString oldName = it->name;
        const int oldPrio = it->prio;
        bool renamed = false;
        bool prioChanged = false;
        if (!name.isEmpty() && it->name != name) {
            it->name = name;
            if (id != -1)
                it->color = colorForTask(id, name);
            renamed = true;
        }
        if (prio >= 0 && it->prio != prio) {
            it->prio = prio;
            prioChanged = true;
        }
        if (renamed || prioChanged) {
            // 任务信息可能在事件之后才通过 GET_TASKLIST 下发：回填已记录的历史事件
            const QString oldPrioText = oldPrio >= 0 ? QStringLiteral("优先级 %1").arg(oldPrio) : QStringLiteral("优先级 —");
            const QString newPrioText = it->prio >= 0 ? QStringLiteral("优先级 %1").arg(it->prio) : QStringLiteral("优先级 —");
            for (Event &ev : m_events) {
                if (renamed) {
                    if (ev.context == oldName)
                        ev.context = it->name;
                    if (ev.resource == oldName)
                        ev.resource = it->name;
                }
                if (prioChanged && ev.context == it->name && ev.detail == oldPrioText)
                    ev.detail = newPrioText;
            }
        }
    }
    return it.value();
}

void SystemViewParser::pushEvent(quint64 timestamp, const QString &context, const QString &event,
                                 const QString &resource, const QString &detail, const QString &kind)
{
    Event ev;
    ev.index = ++m_totalEventCount;
    ev.timestamp = timestamp;
    ev.context = context;
    ev.event = event;
    ev.resource = resource;
    ev.detail = detail;
    ev.kind = kind;
    m_events.append(ev);
    if (m_events.size() > m_maxEvents)
        m_events.remove(0, m_events.size() - m_maxEvents);
}

quint64 SystemViewParser::closeCurrentRun(quint64 timestamp)
{
    if (!m_currentRun.active)
        return 0;
    const CurrentRun run = m_currentRun;
    m_currentRun.active = false;
    if (timestamp < run.start)
        return 0;

    const quint64 duration = timestamp - run.start;
    Task &task = ensureTask(run.taskId, run.name);
    if (duration > 0) {
        task.execTime += duration;
        task.lastRun = duration;
        task.minRun = task.minRun ? qMin(task.minRun, duration) : duration;
        task.maxRun = qMax(task.maxRun, duration);

        Segment seg;
        seg.taskId = run.taskId;
        seg.name = task.name;
        seg.start = run.start;
        seg.end = timestamp;
        seg.kind = run.taskId == -1 ? QStringLiteral("idle") : QStringLiteral("task");
        seg.color = task.color;
        m_segments.append(seg);
        if (m_segments.size() > m_maxSegments)
            m_segments.remove(0, m_segments.size() - m_maxSegments);
    }
    task.state = QStringLiteral("ready");
    return duration;
}

void SystemViewParser::startTaskRun(int id, quint64 timestamp)
{
    closeCurrentRun(timestamp);
    Task &task = ensureTask(id);
    task.state = QStringLiteral("running");
    task.activations++;

    m_currentRun.active = true;
    m_currentRun.taskId = id;
    m_currentRun.name = task.name;
    m_currentRun.start = timestamp;
    m_switchCount++;

    const QString prioText = task.prio >= 0 ? QStringLiteral("优先级 %1").arg(task.prio) : QStringLiteral("优先级 —");
    pushEvent(timestamp, task.name, QStringLiteral("开始运行"), task.name, prioText, QStringLiteral("run"));
}

void SystemViewParser::startIdleRun(quint64 timestamp)
{
    closeCurrentRun(timestamp);
    Task &idle = ensureTask(-1, QStringLiteral("Idle"));
    idle.state = QStringLiteral("running");
    idle.activations++;

    m_currentRun.active = true;
    m_currentRun.taskId = -1;
    m_currentRun.name = idle.name;
    m_currentRun.start = timestamp;

    pushEvent(timestamp, QStringLiteral("Idle"), QStringLiteral("进入空闲"), QStringLiteral("Idle"),
              QStringLiteral("CPU 进入空闲"), QStringLiteral("idle"));
}

void SystemViewParser::handlePacket(const Packet &pkt)
{
    const quint64 ts = pkt.timestamp;
    const QVariantList &p = pkt.params;

    switch (pkt.eventId) {
    case EVT_TRACE_START:
        // 新一次采集会话开始。主机连接前 RTT 上行缓冲里可能残留上一次会话的事件，
        // 固件收到 START 后会重新开始记录并重置时间基准；这里必须把旧会话的
        // 任务、事件、片段和统计全部丢弃，否则旧事件会混进新会话（且时间早于
        // 新基准被显示成 0.0 us）。
        m_tasks.clear();
        m_events.clear();
        m_segments.clear();
        m_currentRun = CurrentRun();
        m_currentISR = -1;
        m_isrStart.clear();
        m_switchCount = 0;
        m_totalEventCount = 0;
        m_sysDesc.clear();
        m_appName.clear();
        m_deviceName.clear();
        m_osName.clear();
        m_isrNames.clear();
        m_traceConnected = true;
        m_base = ts;
        pushEvent(ts, QStringLiteral("System"), QStringLiteral("开始采集"), QStringLiteral("SystemView"),
                  QStringLiteral("Trace start"), QStringLiteral("ready"));
        break;

    case EVT_TRACE_STOP:
        closeCurrentRun(ts);
        m_traceConnected = false;
        pushEvent(ts, QStringLiteral("System"), QStringLiteral("停止采集"), QStringLiteral("SystemView"),
                  QStringLiteral("Trace stop"), QStringLiteral("warn"));
        break;

    case EVT_SYSDESC: {
        if (p.isEmpty() || p.at(0).toString().isEmpty())
            break;
        // SystemView 的系统描述是逗号分隔的 key=value 列表，例如：
        //   N=<应用名>,D=<设备名>,O=<OS 名>
        //   I#15=SysTick   （中断号 -> 名称）
        const QString raw = p.at(0).toString();
        bool parsedField = false;
        const QStringList parts = raw.split(QLatin1Char(','));
        for (const QString &part : parts) {
            const int eq = part.indexOf(QLatin1Char('='));
            if (eq <= 0)
                continue;
            const QString key = part.left(eq).trimmed();
            const QString value = part.mid(eq + 1).trimmed();
            if (value.isEmpty())
                continue;
            if (key == QLatin1String("N")) {
                m_appName = value;
                parsedField = true;
            } else if (key == QLatin1String("D")) {
                m_deviceName = value;
                parsedField = true;
            } else if (key == QLatin1String("O")) {
                m_osName = value;
                parsedField = true;
            } else if (key.startsWith(QLatin1String("I#"))) {
                bool ok = false;
                const int irq = key.mid(2).toInt(&ok);
                if (ok) {
                    m_isrNames.insert(irq, value);
                    parsedField = true;
                }
            }
        }
        if (parsedField) {
            // 顶部只展示简洁的应用名；中断名等字段单独收集，不拼进描述文本
            if (!m_appName.isEmpty())
                m_sysDesc = m_appName;
            else if (m_sysDesc.isEmpty() && !m_deviceName.isEmpty())
                m_sysDesc = m_deviceName;
        } else {
            // 非 key=value 形式的描述（如演示数据），原样展示
            m_sysDesc = raw;
        }
        pushEvent(ts, QStringLiteral("System"), QStringLiteral("系统描述"), QStringLiteral("Target"),
                  raw, QStringLiteral("ready"));
        break;
    }

    case EVT_TASK_INFO: {
        if (p.size() < 3)
            break;
        const int id = p.at(0).toInt();
        const int prio = p.at(1).toInt();
        const QString name = p.at(2).toString();
        Task &task = ensureTask(id, name, prio);
        pushEvent(ts, task.name, QStringLiteral("任务信息"), task.name,
                  QStringLiteral("优先级 %1").arg(prio), QStringLiteral("ready"));
        break;
    }

    case EVT_NAME_RESOURCE: {
        if (p.size() < 2)
            break;
        const int id = p.at(0).toInt();
        const QString name = p.at(1).toString();
        if (!name.isEmpty()) {
            Task &task = ensureTask(id, name);
            pushEvent(ts, task.name, QStringLiteral("资源命名"), task.name,
                      QStringLiteral("资源 ID %1").arg(id), QStringLiteral("ready"));
        }
        break;
    }

    case EVT_TASK_CREATE: {
        if (p.isEmpty())
            break;
        Task &task = ensureTask(p.at(0).toInt());
        task.state = QStringLiteral("ready");
        pushEvent(ts, task.name, QStringLiteral("任务创建"), task.name,
                  QStringLiteral("任务创建"), QStringLiteral("ready"));
        break;
    }

    case EVT_TASK_START_READY: {
        if (p.isEmpty())
            break;
        Task &task = ensureTask(p.at(0).toInt());
        task.state = QStringLiteral("ready");
        pushEvent(ts, task.name, QStringLiteral("进入就绪态"), task.name,
                  QStringLiteral("进入就绪态"), QStringLiteral("ready"));
        break;
    }

    case EVT_TASK_STOP_READY: {
        if (p.isEmpty())
            break;
        Task &task = ensureTask(p.at(0).toInt());
        task.state = QStringLiteral("blocked");
        QString detail = QStringLiteral("离开就绪态");
        if (p.size() > 1 && p.at(1).toULongLong() > 0)
            detail += QStringLiteral("，等待 %1 ms").arg(static_cast<double>(p.at(1).toULongLong()) / (m_cpuFreq / 1000.0), 0, 'f', 2);
        pushEvent(ts, task.name, QStringLiteral("离开就绪态"), task.name, detail, QStringLiteral("warn"));
        break;
    }

    case EVT_TASK_START_EXEC:
        if (!p.isEmpty())
            startTaskRun(p.at(0).toInt(), ts);
        break;

    case EVT_TASK_STOP_EXEC: {
        const bool hadRun = m_currentRun.active;
        const int runId = m_currentRun.taskId;
        QString runName = m_currentRun.name;
        const quint64 duration = closeCurrentRun(ts);
        if (hadRun) {
            Task &task = ensureTask(runId, runName);
            pushEvent(ts, task.name, QStringLiteral("停止运行"), task.name,
                      QStringLiteral("本次运行 %1 ms").arg(static_cast<double>(duration) / (m_cpuFreq / 1000.0), 0, 'f', 3),
                      QStringLiteral("run"));
        }
        break;
    }

    case EVT_TASK_TERMINATE: {
        if (p.isEmpty())
            break;
        Task &task = ensureTask(p.at(0).toInt());
        task.state = QStringLiteral("terminated");
        pushEvent(ts, task.name, QStringLiteral("任务删除"), task.name,
                  QStringLiteral("任务删除"), QStringLiteral("warn"));
        break;
    }

    case EVT_STACK_INFO: {
        if (p.size() < 4)
            break;
        Task &task = ensureTask(p.at(0).toInt());
        task.hasStack = true;
        task.stackBase = static_cast<quint32>(p.at(1).toULongLong());
        task.stackSize = static_cast<quint32>(p.at(2).toULongLong());
        task.stackUsage = static_cast<quint32>(p.at(3).toULongLong());
        const quint32 remain = task.stackUsage > 0 && task.stackSize > task.stackUsage ? task.stackSize - task.stackUsage : task.stackSize;
        pushEvent(ts, task.name, QStringLiteral("栈信息"), task.name,
                  QStringLiteral("剩余 %1 / 总 %2").arg(remain).arg(task.stackSize), QStringLiteral("ready"));
        break;
    }

    case EVT_ISR_ENTER: {
        if (p.isEmpty())
            break;
        const int isr = p.at(0).toInt();
        m_currentISR = isr;
        m_isrStart.insert(isr, ts);
        const QString isrLabel = m_isrNames.value(isr, QStringLiteral("ISR%1").arg(isr));
        pushEvent(ts, isrLabel, QStringLiteral("进入中断"),
                  QStringLiteral("#%1").arg(isr), QStringLiteral("进入中断"), QStringLiteral("isr"));
        break;
    }

    case EVT_ISR_EXIT: {
        const int isr = m_currentISR;
        if (isr >= 0 && m_isrStart.contains(isr)) {
            const quint64 start = m_isrStart.take(isr);
            const QString isrLabel = m_isrNames.value(isr, QStringLiteral("ISR%1").arg(isr));
            if (ts >= start) {
                Segment seg;
                seg.taskId = -100 - isr;
                seg.name = isrLabel;
                seg.start = start;
                seg.end = ts;
                seg.kind = QStringLiteral("isr");
                seg.color = QStringLiteral("#ff5c73");
                m_segments.append(seg);
                if (m_segments.size() > m_maxSegments)
                    m_segments.remove(0, m_segments.size() - m_maxSegments);
            }
            pushEvent(ts, isrLabel, QStringLiteral("退出中断"),
                      QStringLiteral("#%1").arg(isr),
                      QStringLiteral("耗时 %1 ms").arg(static_cast<double>(ts - start) / (m_cpuFreq / 1000.0), 0, 'f', 3),
                      QStringLiteral("isr"));
        }
        m_currentISR = -1;
        break;
    }

    case EVT_IDLE:
        startIdleRun(ts);
        break;

    case EVT_ISR_TO_SCHEDULER:
        pushEvent(ts, QStringLiteral("Scheduler"), QStringLiteral("切换到调度器"),
                  QStringLiteral("Core 0"), QStringLiteral("从中断切到调度器"), QStringLiteral("isr"));
        break;

    case EVT_OVERFLOW:
        pushEvent(ts, QStringLiteral("System"), QStringLiteral("溢出丢包"), QStringLiteral("RTT"),
                  QStringLiteral("丢失 %1 个包").arg(p.isEmpty() ? 0 : p.at(0).toInt()),
                  QStringLiteral("warn"));
        break;

    default:
        break;
    }
}

void SystemViewParser::feed(const QByteArray &data)
{
    if (data.isEmpty())
        return;
    m_buffer.append(data);

    int offset = 0;
    while (offset < m_buffer.size()) {
        // SystemView 启动阶段会先发一串 0 同步包，直接跳过
        if (static_cast<quint8>(m_buffer.at(offset)) == 0) {
            int zeroCount = 0;
            while (offset + zeroCount < m_buffer.size()
                   && static_cast<quint8>(m_buffer.at(offset + zeroCount)) == 0) {
                ++zeroCount;
            }
            if (zeroCount >= 4) {
                offset += zeroCount;
                continue;
            }
        }

        Packet pkt;
        const int result = parsePacket(m_buffer, offset, pkt);
        if (result == 1 && pkt.totalLen > 0) {
            handlePacket(pkt);
            offset += pkt.totalLen;
        } else if (result == 0) {
            // 数据包不完整，保留剩余字节等待下一批数据
            break;
        } else {
            if (m_buffer.size() - offset < 8)
                break;
            ++offset;
        }
    }

    m_buffer.remove(0, offset);
    if (m_buffer.size() > 4096)
        m_buffer = m_buffer.right(1024);
}

QByteArray buildDemoSystemViewStream(quint32 cpuFreq)
{
    auto appendU32 = [](QByteArray &out, quint32 value) {
        while (value >= 0x80) {
            out.append(static_cast<char>((value & 0x7F) | 0x80));
            value >>= 7;
        }
        out.append(static_cast<char>(value));
    };
    auto appendString = [](QByteArray &out, const QByteArray &text) {
        out.append(static_cast<char>(text.size()));
        out.append(text);
    };

    const quint64 cyclesPerMs = cpuFreq / 1000ULL;
    QByteArray stream;
    quint64 curCycles = 0;
    auto advanceTo = [&](quint64 targetMs) -> quint32 {
        const quint64 target = targetMs * cyclesPerMs;
        const quint32 delta = target >= curCycles ? static_cast<quint32>(target - curCycles) : 0;
        curCycles = target;
        return delta;
    };

    stream.append(static_cast<char>(EVT_TRACE_START));
    appendU32(stream, advanceTo(0));

    stream.append(static_cast<char>(EVT_SYSDESC));
    appendString(stream, QByteArrayLiteral("FreeRTOS V10.4.6 - STM32F103C8T6"));
    appendU32(stream, advanceTo(1));

    struct DemoTask { int id; const char *name; int prio; quint32 stackSize; quint32 stackUsage; quint32 stackBase; };
    const DemoTask demoTasks[] = {
        {1, "LED_Task", 1, 128, 116, 0x20001000},
        {2, "Sensor_Task", 3, 192, 168, 0x20001200},
        {3, "UART_Task", 2, 256, 196, 0x20001600},
        {4, "Comm_Task", 2, 320, 244, 0x20001A00},
        {5, "Key_Task", 1, 128, 92, 0x20002000}
    };
    quint64 t = 2;
    for (const DemoTask &dt : demoTasks) {
        stream.append(static_cast<char>(EVT_TASK_INFO));
        appendU32(stream, static_cast<quint32>(dt.id));
        appendU32(stream, static_cast<quint32>(dt.prio));
        appendString(stream, QByteArray(dt.name));
        appendU32(stream, advanceTo(t));
        t += 1;
    }
    for (const DemoTask &dt : demoTasks) {
        stream.append(static_cast<char>(EVT_STACK_INFO));
        appendU32(stream, static_cast<quint32>(dt.id));
        appendU32(stream, dt.stackBase);
        appendU32(stream, dt.stackSize);
        appendU32(stream, dt.stackUsage);
        appendU32(stream, advanceTo(t));
        t += 1;
    }

    struct PatternStep { int id; int durMs; };
    const PatternStep pattern[] = {
        {2, 12}, {0, 2}, {3, 8}, {4, 10}, {0, 2}, {5, 1}, {1, 2}, {0, 3}
    };

    t = 20;
    for (int cycle = 0; cycle < 15; ++cycle) {
        for (const PatternStep &step : pattern) {
            if (step.id == 0) {
                stream.append(static_cast<char>(EVT_IDLE));
                appendU32(stream, advanceTo(t));
                t += static_cast<quint64>(step.durMs);
            } else {
                stream.append(static_cast<char>(EVT_TASK_START_EXEC));
                appendU32(stream, static_cast<quint32>(step.id));
                appendU32(stream, advanceTo(t));
                t += static_cast<quint64>(step.durMs);
                stream.append(static_cast<char>(EVT_TASK_STOP_EXEC));
                appendU32(stream, advanceTo(t));
            }
        }
        if (cycle % 4 == 1) {
            stream.append(static_cast<char>(EVT_ISR_ENTER));
            appendU32(stream, 15);
            appendU32(stream, advanceTo(t));
            t += 1;
            stream.append(static_cast<char>(EVT_ISR_EXIT));
            appendU32(stream, advanceTo(t));
        }
    }

    stream.append(static_cast<char>(EVT_TRACE_STOP));
    appendU32(stream, advanceTo(t));
    return stream;
}
