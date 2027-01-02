#include "freertosmanager.h"
#include "../common/chipdatabase.h"

#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QUrl>
#include <QDateTime>
#include <algorithm>
#include <cmath>

// ===================== 工具函数 =====================

namespace {

QString stateText(const QString &state)
{
    if (state == QLatin1String("running")) return QStringLiteral("运行");
    if (state == QLatin1String("ready")) return QStringLiteral("就绪");
    if (state == QLatin1String("blocked")) return QStringLiteral("阻塞");
    if (state == QLatin1String("terminated")) return QStringLiteral("已删除");
    return state;
}

} // namespace


// ===================== SvEventModel =====================

SvEventModel::SvEventModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int SvEventModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant SvEventModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return QVariant();
    const Row &r = m_rows.at(index.row());
    switch (role) {
    case EventIndexRole: return r.eventIndex;
    case TimeMsRole: return r.timeMs;
    case ContextRole: return r.context;
    case EventNameRole: return r.event;
    case ResourceRole: return r.resource;
    case DetailRole: return r.detail;
    case KindRole: return r.kind;
    default: break;
    }
    return QVariant();
}

QHash<int, QByteArray> SvEventModel::roleNames() const
{
    return {
        { EventIndexRole, "eventIndex" },
        { TimeMsRole, "timeMs" },
        { ContextRole, "context" },
        { EventNameRole, "event" },
        { ResourceRole, "resource" },
        { DetailRole, "detail" },
        { KindRole, "kind" }
    };
}

void SvEventModel::clear()
{
    if (m_rows.isEmpty())
        return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

void SvEventModel::sync(const QVector<SystemViewParser::Event> &events, quint64 base, double msPerCycle)
{
    auto makeRow = [&](const SystemViewParser::Event &ev) {
        Row r;
        r.eventIndex = ev.index;
        r.timeMs = ev.timestamp >= base ? static_cast<double>(ev.timestamp - base) * msPerCycle : 0.0;
        r.context = ev.context;
        r.event = ev.event;
        r.resource = ev.resource;
        r.detail = ev.detail;
        r.kind = ev.kind;
        return r;
    };

    if (events.isEmpty()) {
        clear();
        return;
    }

    // 1) 移除前端已被解析器淘汰的事件
    const int firstIdx = events.first().index;
    int drop = 0;
    while (drop < m_rows.size() && m_rows.at(drop).eventIndex < firstIdx)
        ++drop;
    if (drop > 0) {
        beginRemoveRows(QModelIndex(), 0, drop - 1);
        m_rows.remove(0, drop);
        endRemoveRows();
        emit trimmed(drop);
    }

    // 2) 追加新事件
    const int lastIdx = m_rows.isEmpty() ? 0 : m_rows.last().eventIndex;
    int firstNew = -1;
    for (int i = 0; i < events.size(); ++i) {
        if (events.at(i).index > lastIdx) {
            firstNew = i;
            break;
        }
    }
    if (firstNew >= 0) {
        QVector<Row> newRows;
        newRows.reserve(events.size() - firstNew);
        for (int i = firstNew; i < events.size(); ++i)
            newRows.append(makeRow(events.at(i)));
        beginInsertRows(QModelIndex(), m_rows.size(), m_rows.size() + newRows.size() - 1);
        m_rows += newRows;
        endInsertRows();
    }

    // 3) 对齐已存在行（任务名/优先级后补、基准时间变化等）
    const int offset = events.size() - m_rows.size();
    if (offset < 0) {
        beginResetModel();
        m_rows.clear();
        for (const SystemViewParser::Event &ev : events)
            m_rows.append(makeRow(ev));
        endResetModel();
        return;
    }
    int firstChanged = -1;
    int lastChanged = -1;
    for (int k = 0; k < m_rows.size(); ++k) {
        const SystemViewParser::Event &ev = events.at(offset + k);
        Row &r = m_rows[k];
        if (r.eventIndex != ev.index) {
            // 索引错位（例如重新开始采集）：整体重建
            beginResetModel();
            m_rows.clear();
            for (const SystemViewParser::Event &e : events)
                m_rows.append(makeRow(e));
            endResetModel();
            return;
        }
        const Row nr = makeRow(ev);
        if (r.timeMs != nr.timeMs || r.context != nr.context || r.event != nr.event
            || r.resource != nr.resource || r.detail != nr.detail || r.kind != nr.kind) {
            r = nr;
            if (firstChanged < 0)
                firstChanged = k;
            lastChanged = k;
        }
    }
    if (firstChanged >= 0)
        emit dataChanged(index(firstChanged, 0), index(lastChanged, 0));
}

// ===================== SystemViewWorker =====================


bool SystemViewWorker::sleepInterruptible(int ms)
{
    int remaining = ms;
    while (remaining > 0 && !m_stopping) {
        const int step = qMin(remaining, 20);
        QThread::msleep(static_cast<unsigned long>(step));
        remaining -= step;
    }
    return !m_stopping;
}

void SystemViewWorker::start(const QVariantMap &cfg)
{
    m_stopping = false;
    if (m_running || m_api.isLoaded())
        cleanup();

    QString path = cfg.value(QStringLiteral("dllPath")).toString();
    if (path.isEmpty())
        path = defaultJLinkX64Path();
    if (path.isEmpty()) {
        emit error(QStringLiteral("未找到 64 位 JLink_x64.dll，请在左侧填写正确的 DLL 路径。"));
        emit connectedChanged(false);
        return;
    }

    QString loadError;
    emit status(QStringLiteral("正在加载 J-Link 动态库..."));
    if (!m_api.load(path, &loadError)) {
        emit error(loadError);
        emit connectedChanged(false);
        return;
    }

    if (!isJLinkPresent()) {
        emit error(QStringLiteral("未检测到 J-Link 仿真器，请检查 USB 连接和 SEGGER 驱动。"));
        cleanup();
        emit connectedChanged(false);
        return;
    }

    emit status(QStringLiteral("正在打开 J-Link..."));
    const char *openError = m_api.open();
    if (openError) {
        emit error(QStringLiteral("打开 J-Link 失败：%1").arg(QString::fromLocal8Bit(openError)));
        cleanup();
        emit connectedChanged(false);
        return;
    }

    const QString device = cfg.value(QStringLiteral("device"), QStringLiteral("STM32F103C8")).toString().trimmed();
    QString execError;
    if (!device.isEmpty() && !m_api.execCommand(QStringLiteral("Device = ") + device, &execError)) {
        emit error(QStringLiteral("设置芯片型号失败：%1").arg(execError));
        cleanup();
        emit connectedChanged(false);
        return;
    }

    const bool jtag = cfg.value(QStringLiteral("interface"), QStringLiteral("swd")).toString().compare(QStringLiteral("jtag"), Qt::CaseInsensitive) == 0;
    m_api.tifSelect(jtag ? 0 : 1);

    const int speed = cfg.value(QStringLiteral("speed"), 4000).toInt();
    if (speed > 0)
        m_api.setSpeed(speed);

    const QString searchStart = cfg.value(QStringLiteral("searchStart")).toString().trimmed();
    const QString searchSize = cfg.value(QStringLiteral("searchSize")).toString().trimmed();
    if (!searchStart.isEmpty() && !searchSize.isEmpty())
        m_api.execCommand(QStringLiteral("SetRTTSearchRanges %1 %2").arg(searchStart, searchSize));

    emit status(QStringLiteral("正在连接目标芯片..."));
    if (m_api.connect() < 0) {
        emit error(QStringLiteral("连接目标芯片失败，请检查 J-Link、供电、SWD 接线和芯片型号。"));
        cleanup();
        emit connectedChanged(false);
        return;
    }

    m_api.execCommand(QStringLiteral("g"));
    if (!sleepInterruptible(400)) {
        cleanup();
        emit connectedChanged(false);
        return;
    }

    emit status(QStringLiteral("正在启动 SystemView 采集..."));
    if (m_api.rttControl(0, nullptr) < 0) {
        emit error(QStringLiteral("启动 RTT 会话失败，请确认目标固件已启用 SEGGER RTT 与 SystemView。"));
        cleanup();
        emit connectedChanged(false);
        return;
    }

    if (!sleepInterruptible(500)) {
        cleanup();
        emit connectedChanged(false);
        return;
    }

    m_channel = qBound(0, cfg.value(QStringLiteral("channel"), 1).toInt(), 15);

    // SystemView 控制命令: START(1) / GET_SYSDESC(5) / GET_TASKLIST(4)
    const char commands[] = {1, 5, 4};
    for (char cmd : commands) {
        m_api.rttWrite(static_cast<unsigned int>(m_channel), &cmd, 1);
        if (!sleepInterruptible(150)) {
            cleanup();
            emit connectedChanged(false);
            return;
        }
    }
    if (!sleepInterruptible(200)) {
        cleanup();
        emit connectedChanged(false);
        return;
    }

    if (!m_timer) {
        m_timer = new QTimer(this);
        m_timer->setInterval(15);
        connect(m_timer, &QTimer::timeout, this, &SystemViewWorker::poll);
    }
    m_running = true;
    m_timer->start();
    emit connectedChanged(true);
    emit status(QStringLiteral("SystemView 已连接，等待目标事件数据..."));
}

void SystemViewWorker::poll()
{
    if (!m_running || m_stopping)
        return;
    QByteArray buffer(4096, Qt::Uninitialized);
    const int n = m_api.rttRead(static_cast<unsigned int>(m_channel), buffer.data(), static_cast<unsigned int>(buffer.size()));
    if (n > 0) {
        emit data(QByteArray(buffer.constData(), n));
        if (m_timer)
            m_timer->setInterval(5);
    } else if (m_timer) {
        m_timer->setInterval(15);
    }
}

void SystemViewWorker::stop()
{
    m_stopping = true;
    cleanup();
    emit connectedChanged(false);
    emit status(QStringLiteral("已断开"));
}

void SystemViewWorker::cleanup()
{
    if (m_timer)
        m_timer->stop();
    const bool wasRunning = m_running;
    m_running = false;
    if (m_api.isLoaded()) {
        if (wasRunning)
            m_api.rttControl(1, nullptr);
        if (m_api.close)
            m_api.close();
        m_api.unload();
    }
}

// ===================== FreeRtosManager =====================

FreeRtosManager::FreeRtosManager(QObject *parent)
    : QObject(parent)
    , m_settings(QStringLiteral("LBView"), QStringLiteral("LBView"))
{
    m_chips = lbviewChipList();
    loadConfig();
    m_parser.setCpuFreq(m_cpuFreq);

    m_worker = new SystemViewWorker;
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &SystemViewWorker::status, this, &FreeRtosManager::onWorkerStatus);
    connect(m_worker, &SystemViewWorker::error, this, &FreeRtosManager::onWorkerError);
    connect(m_worker, &SystemViewWorker::connectedChanged, this, &FreeRtosManager::onWorkerConnected);
    connect(m_worker, &SystemViewWorker::data, this, &FreeRtosManager::onWorkerData);
    m_thread.start();

    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(120);
    connect(&m_refreshTimer, &QTimer::timeout, this, &FreeRtosManager::refresh);
}

FreeRtosManager::~FreeRtosManager()
{
    if (m_worker)
        QMetaObject::invokeMethod(m_worker, "stop", Qt::QueuedConnection);
    m_thread.quit();
    m_thread.wait(2000);
}

int FreeRtosManager::chipIndex() const
{
    for (int i = 0; i < m_chips.size(); ++i) {
        if (m_chips.at(i).toMap().value(QStringLiteral("name")).toString() == m_chipName)
            return i;
    }
    return 0;
}

void FreeRtosManager::loadConfig()
{
    const QVariantMap firstChip = m_chips.isEmpty() ? QVariantMap() : m_chips.first().toMap();
    const QString defaultChip = firstChip.value(QStringLiteral("name"), QStringLiteral("STM32F103C8T6")).toString();
    const QString defaultDevice = firstChip.value(QStringLiteral("device"), QStringLiteral("STM32F103C8")).toString();
    const QString defaultStart = firstChip.value(QStringLiteral("ramStart"), QStringLiteral("0x20000000")).toString();
    const QString defaultSize = firstChip.value(QStringLiteral("ramSize"), QStringLiteral("0x5000")).toString();

    m_dllPath = m_settings.value(QStringLiteral("freertos/dllPath"), defaultJLinkX64Path()).toString();
    if (m_dllPath.isEmpty())
        m_dllPath = defaultJLinkX64Path();
    m_chipName = m_settings.value(QStringLiteral("freertos/chipName"), defaultChip).toString();
    m_device = m_settings.value(QStringLiteral("freertos/device"), defaultDevice).toString();
    m_interfaceName = m_settings.value(QStringLiteral("freertos/interface"), QStringLiteral("swd")).toString();
    m_speed = m_settings.value(QStringLiteral("freertos/speed"), 4000).toInt();
    m_searchStart = m_settings.value(QStringLiteral("freertos/searchStart"), defaultStart).toString();
    m_searchSize = m_settings.value(QStringLiteral("freertos/searchSize"), defaultSize).toString();
    m_svChannel = qBound(0, m_settings.value(QStringLiteral("freertos/channel"), 1).toInt(), 15);
    m_cpuFreq = static_cast<quint32>(m_settings.value(QStringLiteral("freertos/cpuFreq"), firstChip.value(QStringLiteral("cpuFreq"), 72000000).toLongLong()).toLongLong());
    if (m_cpuFreq == 0)
        m_cpuFreq = 72000000;
    m_autoScroll = m_settings.value(QStringLiteral("freertos/autoScroll"), true).toBool();
    m_follow = m_settings.value(QStringLiteral("freertos/follow"), true).toBool();
    m_viewSpanMs = qBound(5.0, m_settings.value(QStringLiteral("freertos/viewSpanMs"), 300.0).toDouble(), 600000.0);
}

void FreeRtosManager::saveConfig()
{
    m_settings.setValue(QStringLiteral("freertos/dllPath"), m_dllPath);
    m_settings.setValue(QStringLiteral("freertos/chipName"), m_chipName);
    m_settings.setValue(QStringLiteral("freertos/device"), m_device);
    m_settings.setValue(QStringLiteral("freertos/interface"), m_interfaceName);
    m_settings.setValue(QStringLiteral("freertos/speed"), m_speed);
    m_settings.setValue(QStringLiteral("freertos/searchStart"), m_searchStart);
    m_settings.setValue(QStringLiteral("freertos/searchSize"), m_searchSize);
    m_settings.setValue(QStringLiteral("freertos/channel"), m_svChannel);
    m_settings.setValue(QStringLiteral("freertos/cpuFreq"), static_cast<qlonglong>(m_cpuFreq));
    m_settings.setValue(QStringLiteral("freertos/autoScroll"), m_autoScroll);
    m_settings.setValue(QStringLiteral("freertos/follow"), m_follow);
    m_settings.setValue(QStringLiteral("freertos/viewSpanMs"), m_viewSpanMs);
    m_settings.sync();
}

void FreeRtosManager::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    emit pausedChanged();
}

void FreeRtosManager::setDevice(const QString &device)
{
    if (m_device == device.trimmed())
        return;
    m_device = device.trimmed();
    saveConfig();
    emit configChanged();
}

void FreeRtosManager::setInterfaceName(const QString &name)
{
    const QString normalized = name.compare(QStringLiteral("jtag"), Qt::CaseInsensitive) == 0 ? QStringLiteral("jtag") : QStringLiteral("swd");
    if (m_interfaceName == normalized)
        return;
    m_interfaceName = normalized;
    saveConfig();
    emit configChanged();
}

void FreeRtosManager::setSpeed(int speed)
{
    speed = qBound(100, speed, 50000);
    if (m_speed == speed)
        return;
    m_speed = speed;
    saveConfig();
    emit configChanged();
}

void FreeRtosManager::setDllPath(const QString &path)
{
    if (m_dllPath == path.trimmed())
        return;
    m_dllPath = path.trimmed();
    saveConfig();
    emit configChanged();
}

void FreeRtosManager::setSearchStart(const QString &value)
{
    if (m_searchStart == value.trimmed())
        return;
    m_searchStart = value.trimmed();
    saveConfig();
    emit configChanged();
}

void FreeRtosManager::setSearchSize(const QString &value)
{
    if (m_searchSize == value.trimmed())
        return;
    m_searchSize = value.trimmed();
    saveConfig();
    emit configChanged();
}

void FreeRtosManager::setSvChannel(int channel)
{
    channel = qBound(0, channel, 15);
    if (m_svChannel == channel)
        return;
    m_svChannel = channel;
    saveConfig();
    emit configChanged();
}

void FreeRtosManager::setCpuFreq(double freq)
{
    const quint32 value = static_cast<quint32>(qBound(1000000.0, freq, 1000000000.0));
    if (m_cpuFreq == value)
        return;
    m_cpuFreq = value;
    m_parser.setCpuFreq(m_cpuFreq);
    saveConfig();
    emit configChanged();
    scheduleRefresh();
}

void FreeRtosManager::setAutoScroll(bool enabled)
{
    if (m_autoScroll == enabled)
        return;
    m_autoScroll = enabled;
    saveConfig();
    emit configChanged();
}

void FreeRtosManager::setFollow(bool enabled)
{
    if (m_follow == enabled)
        return;
    m_follow = enabled;
    if (!enabled)
        m_manualStartMs = m_viewStartMs;
    saveConfig();
    emit configChanged();
    refresh();
}

void FreeRtosManager::panTimeline(double startMs)
{
    const double span = qMax(5.0, m_viewSpanMs);
    const double totalMs = m_runTimeMs;
    const double maxStart = qMax(0.0, totalMs - span);
    if (maxStart <= 0.0)
        return;
    const double s = qBound(0.0, startMs, maxStart);
    const bool wasFollow = m_follow;
    m_follow = false;
    m_manualStartMs = s;
    if (wasFollow) {
        saveConfig();
        emit configChanged();
    }
    refresh();
}

void FreeRtosManager::zoomTimeline(double factor, double anchorFraction)
{
    if (factor <= 0.0)
        return;
    const double oldSpan = qMax(5.0, m_viewEndMs - m_viewStartMs);
    const double totalMs = m_runTimeMs;
    const double newSpan = qBound(5.0, oldSpan * factor, qMax(300.0, totalMs));
    if (qAbs(newSpan - oldSpan) < 0.01)
        return;

    if (m_follow || totalMs <= newSpan) {
        // 跟随最新数据时保持右边缘贴住最新时间，只改变显示跨度
        m_viewSpanMs = newSpan;
        m_follow = true;
        saveConfig();
        refresh();
        return;
    }

    const double frac = qBound(0.0, anchorFraction, 1.0);
    const double anchorTime = m_viewStartMs + oldSpan * frac;
    double newStart = anchorTime - newSpan * frac;
    newStart = qBound(0.0, newStart, qMax(0.0, totalMs - newSpan));
    m_viewSpanMs = newSpan;
    m_manualStartMs = newStart;
    saveConfig();
    refresh();
}

void FreeRtosManager::resetTimelineView()
{
    const bool changed = !m_follow || qAbs(m_viewSpanMs - 300.0) > 0.01;
    m_follow = true;
    m_viewSpanMs = 300.0;
    m_manualStartMs = 0.0;
    saveConfig();
    if (changed)
        emit configChanged();
    refresh();
}

void FreeRtosManager::selectChip(int index)
{
    if (index < 0 || index >= m_chips.size())
        return;
    const QVariantMap chip = m_chips.at(index).toMap();
    m_chipName = chip.value(QStringLiteral("name")).toString();
    m_device = chip.value(QStringLiteral("device")).toString();
    m_searchStart = chip.value(QStringLiteral("ramStart")).toString();
    m_searchSize = chip.value(QStringLiteral("ramSize")).toString();
    m_cpuFreq = static_cast<quint32>(chip.value(QStringLiteral("cpuFreq"), 72000000).toLongLong());
    m_parser.setCpuFreq(m_cpuFreq);
    saveConfig();
    emit configChanged();
    scheduleRefresh();
}

void FreeRtosManager::toggle()
{
    if (m_connected || m_connecting)
        stop();
    else
        start();
}

void FreeRtosManager::start()
{
    if (m_connected || m_connecting)
        return;

    m_connecting = true;
    m_demo = false;
    m_offline = false;
    m_traceRaw.clear();
    m_statusText = QStringLiteral("正在连接...");
    emit stateChanged();
    emit statusChanged();
    emit aboutToConnect();

    saveConfig();

    QVariantMap cfg;
    cfg.insert(QStringLiteral("dllPath"), m_dllPath);
    cfg.insert(QStringLiteral("device"), m_device);
    cfg.insert(QStringLiteral("interface"), m_interfaceName);
    cfg.insert(QStringLiteral("speed"), m_speed);
    cfg.insert(QStringLiteral("searchStart"), m_searchStart);
    cfg.insert(QStringLiteral("searchSize"), m_searchSize);
    cfg.insert(QStringLiteral("channel"), m_svChannel);
    QMetaObject::invokeMethod(m_worker, "start", Qt::QueuedConnection, Q_ARG(QVariantMap, cfg));
}

void FreeRtosManager::stop()
{
    if (!m_connected && !m_connecting)
        return;
    m_statusText = QStringLiteral("正在断开...");
    emit statusChanged();
    QMetaObject::invokeMethod(m_worker, "stop", Qt::QueuedConnection);
}

void FreeRtosManager::onWorkerStatus(const QString &text)
{
    m_statusText = text;
    emit statusChanged();
}

void FreeRtosManager::onWorkerError(const QString &text)
{
    m_statusText = text;
    m_connecting = false;
    emit stateChanged();
    emit statusChanged();
}

void FreeRtosManager::onWorkerConnected(bool connected)
{
    m_connected = connected;
    m_connecting = false;
    emit stateChanged();
}

void FreeRtosManager::onWorkerData(const QByteArray &bytes)
{
    if (m_paused || bytes.isEmpty())
        return;
    // 记录原始 SystemView 流供保存会话（上限 64 MB，防止长时间运行内存无限增长）
    if (m_traceRaw.size() < 64 * 1024 * 1024)
        m_traceRaw += bytes;
    m_parser.feed(bytes);
    scheduleRefresh();
}

void FreeRtosManager::scheduleRefresh()
{
    if (!m_refreshTimer.isActive())
        m_refreshTimer.start();
}

void FreeRtosManager::clear()
{
    m_parser.reset();
    m_parser.setCpuFreq(m_cpuFreq);
    m_traceRaw.clear();
    m_tasks.clear();
    m_eventModel.clear();
    m_lastTotalEventCount = 0;
    m_timelineRows.clear();
    m_sysDesc.clear();
    m_taskCount = 0;
    m_eventTotal = 0;
    m_switchCount = 0;
    m_runTimeMs = 0.0;
    m_cpuLoad = 0.0;
    m_viewStartMs = 0.0;
    m_viewEndMs = 0.0;
    m_manualStartMs = 0.0;
    if (m_offline) {
        m_offline = false;
        m_statusText = QStringLiteral("未连接");
        emit stateChanged();
        emit statusChanged();
    }
    ++m_dataVersion;
    emit dataUpdated();
}

void FreeRtosManager::refresh()
{
    rebuildSnapshots();
    ++m_dataVersion;
    emit dataUpdated();
}

void FreeRtosManager::rebuildSnapshots()
{
    const double msPerCycle = 1000.0 / static_cast<double>(m_cpuFreq);
    const quint64 base = m_parser.timestampBase();
    const quint64 last = m_parser.lastTimestamp();
    const double totalMs = last > base ? static_cast<double>(last - base) * msPerCycle : 0.0;

    const double winSpan = qMax(5.0, m_viewSpanMs);
    const double maxEnd = qMax(totalMs, winSpan);
    double viewEnd;
    if (m_follow) {
        viewEnd = maxEnd;
    } else {
        viewEnd = qBound(winSpan, m_manualStartMs + winSpan, maxEnd);
    }
    const double viewStart = viewEnd - winSpan;
    const quint64 winStartCycle = base + static_cast<quint64>(qMax(0.0, viewStart) / msPerCycle);
    const quint64 winEndCycle = base + static_cast<quint64>(qMin(viewEnd, totalMs) / msPerCycle);
    const bool hasWindowData = winEndCycle > winStartCycle;
    const double windowDur = qMax(1.0, static_cast<double>(hasWindowData ? (winEndCycle - winStartCycle) : 0) * msPerCycle);

    // 只挑出落在当前可见窗口内的片段：既用于本窗口 CPU 统计，也用于时间轴快照，后续不再重复扫描全量片段
    QVector<const SystemViewParser::Segment *> winSegs;
    QHash<int, double> runMs;
    for (const SystemViewParser::Segment &seg : m_parser.segments()) {
        if (seg.end <= winStartCycle || seg.start >= winEndCycle)
            continue;
        winSegs.append(&seg);
        const quint64 s = qMax(seg.start, winStartCycle);
        const quint64 e = qMin(seg.end, winEndCycle);
        if (e > s)
            runMs[seg.taskId] += static_cast<double>(e - s) * msPerCycle;
    }

    // 任务快照
    struct TaskRow {
        int id;
        double cpu;
        double execMs;
        QVariantMap map;
    };
    QVector<TaskRow> rows;
    QVector<TaskRow> idleRows;
    const auto &taskMap = m_parser.tasks();
    for (auto it = taskMap.cbegin(); it != taskMap.cend(); ++it) {
        const SystemViewParser::Task &t = it.value();
        const bool isIdle = (t.id == -1);
        const double cpu = qBound(0.0, runMs.value(t.id, 0.0) / windowDur * 100.0, 100.0);
        const double execMs = static_cast<double>(t.execTime) * msPerCycle;

        QVariantMap m;
        m.insert(QStringLiteral("id"), t.id);
        m.insert(QStringLiteral("name"), t.name);
        m.insert(QStringLiteral("prio"), t.prio >= 0 ? QString::number(t.prio) : QStringLiteral("-"));
        m.insert(QStringLiteral("state"), t.state);
        m.insert(QStringLiteral("stateText"), stateText(t.state));
        m.insert(QStringLiteral("hasStack"), t.hasStack);
        if (t.hasStack) {
            m.insert(QStringLiteral("stackTotal"), static_cast<int>(t.stackSize));
            m.insert(QStringLiteral("stackPeak"), t.stackUsage > 0 ? QString::number(t.stackUsage) : QStringLiteral("—"));
            m.insert(QStringLiteral("stackRemain"), QString::number(t.stackUsage > 0 && t.stackSize > t.stackUsage ? t.stackSize - t.stackUsage : t.stackSize));
        } else {
            m.insert(QStringLiteral("stackTotal"), QStringLiteral("—"));
            m.insert(QStringLiteral("stackPeak"), QStringLiteral("—"));
            m.insert(QStringLiteral("stackRemain"), QStringLiteral("—"));
        }
        m.insert(QStringLiteral("activations"), t.activations);
        m.insert(QStringLiteral("execMs"), execMs);
        m.insert(QStringLiteral("cpu"), cpu);
        m.insert(QStringLiteral("lastRunMs"), static_cast<double>(t.lastRun) * msPerCycle);
        m.insert(QStringLiteral("maxRunMs"), static_cast<double>(t.maxRun) * msPerCycle);
        m.insert(QStringLiteral("color"), t.color);
        m.insert(QStringLiteral("isIdle"), isIdle);

        TaskRow row{t.id, cpu, execMs, m};
        if (isIdle)
            idleRows.append(row);
        else
            rows.append(row);
    }
    std::sort(rows.begin(), rows.end(), [](const TaskRow &a, const TaskRow &b) {
        if (a.cpu != b.cpu)
            return a.cpu > b.cpu;
        if (a.execMs != b.execMs)
            return a.execMs > b.execMs;
        return a.id < b.id;
    });
    rows.append(idleRows);

    m_tasks.clear();
    for (const TaskRow &row : rows)
        m_tasks.append(row.map);
    m_taskCount = rows.size() - (idleRows.isEmpty() ? 0 : 1);

    // CPU 总占用（当前窗口内非空闲比例）
    const double idleCpu = qBound(0.0, runMs.value(-1, 0.0) / windowDur * 100.0, 100.0);
    m_cpuLoad = (m_parser.segments().isEmpty() || !hasWindowData) ? 0.0 : qBound(0.0, 100.0 - idleCpu, 100.0);

    // 时间轴快照（只包含窗口内的片段）
    QHash<int, QVariantList> segsByTask;
    for (const SystemViewParser::Segment *segp : winSegs) {
        const SystemViewParser::Segment &seg = *segp;
        const quint64 s = qMax(seg.start, winStartCycle);
        const quint64 e = qMin(seg.end, winEndCycle);
        if (e <= s)
            continue;
        QVariantList &list = segsByTask[seg.taskId];
        if (list.size() >= 240)
            continue;
        QVariantMap sm;
        sm.insert(QStringLiteral("startMs"), static_cast<double>(s - base) * msPerCycle);
        sm.insert(QStringLiteral("endMs"), static_cast<double>(e - base) * msPerCycle);
        list.append(sm);
    }

    m_timelineRows.clear();
    QHash<int, bool> rowAdded;
    for (const TaskRow &row : rows) {
        if (!segsByTask.contains(row.id) || rowAdded.contains(row.id))
            continue;
        QVariantMap rm;
        rm.insert(QStringLiteral("name"), row.map.value(QStringLiteral("name")));
        rm.insert(QStringLiteral("color"), row.map.value(QStringLiteral("color")));
        rm.insert(QStringLiteral("isIdle"), row.map.value(QStringLiteral("isIdle")));
        rm.insert(QStringLiteral("isIsr"), false);
        rm.insert(QStringLiteral("segments"), segsByTask.value(row.id));
        m_timelineRows.append(rm);
        rowAdded.insert(row.id, true);
        if (m_timelineRows.size() >= 14)
            break;
    }
    // 中断行（不在任务表里）
    QStringList isrKeys;
    for (auto it = segsByTask.cbegin(); it != segsByTask.cend(); ++it) {
        if (!rowAdded.contains(it.key()))
            isrKeys.append(QString::number(it.key()));
    }
    std::sort(isrKeys.begin(), isrKeys.end(), [](const QString &a, const QString &b) {
        return a.toInt() < b.toInt();
    });
    for (const QString &key : isrKeys) {
        if (m_timelineRows.size() >= 14)
            break;
        const int taskId = key.toInt();
        const int isrNum = -100 - taskId;
        QVariantMap rm;
        const QString isrLabel = m_parser.isrName(isrNum);
        rm.insert(QStringLiteral("name"), isrLabel.isEmpty() ? QStringLiteral("ISR#%1").arg(isrNum) : isrLabel);
        rm.insert(QStringLiteral("color"), QStringLiteral("#ff5c73"));
        rm.insert(QStringLiteral("isIdle"), false);
        rm.insert(QStringLiteral("isIsr"), true);
        rm.insert(QStringLiteral("segments"), segsByTask.value(taskId));
        m_timelineRows.append(rm);
    }

    // 事件列表增量同步
    syncEventModel();

    m_sysDesc = m_parser.sysDesc();
    m_eventTotal = m_parser.totalEventCount();
    m_switchCount = m_parser.switchCount();
    m_runTimeMs = totalMs;
    m_viewStartMs = viewStart;
    m_viewEndMs = viewEnd;
}

void FreeRtosManager::syncEventModel()
{
    if (m_parser.totalEventCount() < m_lastTotalEventCount)
        m_eventModel.clear();
    m_lastTotalEventCount = m_parser.totalEventCount();
    m_eventModel.sync(m_parser.events(), m_parser.timestampBase(), 1000.0 / static_cast<double>(m_cpuFreq));
}

void FreeRtosManager::saveCsv(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return;
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << QStringLiteral("任务,状态,优先级,总栈,剩余栈,峰值占用,激活次数,总运行(ms),CPU(%),最近运行(ms),最长运行(ms)\n");
    for (const QVariant &v : m_tasks) {
        const QVariantMap m = v.toMap();
        out << m.value(QStringLiteral("name")).toString() << ','
            << m.value(QStringLiteral("stateText")).toString() << ','
            << m.value(QStringLiteral("prio")).toString() << ','
            << m.value(QStringLiteral("stackTotal")).toString() << ','
            << m.value(QStringLiteral("stackRemain")).toString() << ','
            << m.value(QStringLiteral("stackPeak")).toString() << ','
            << m.value(QStringLiteral("activations")).toInt() << ','
            << QString::number(m.value(QStringLiteral("execMs")).toDouble(), 'f', 3) << ','
            << QString::number(m.value(QStringLiteral("cpu")).toDouble(), 'f', 2) << ','
            << QString::number(m.value(QStringLiteral("lastRunMs")).toDouble(), 'f', 3) << ','
            << QString::number(m.value(QStringLiteral("maxRunMs")).toDouble(), 'f', 3) << '\n';
    }
}

void FreeRtosManager::saveSession(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (m_traceRaw.isEmpty()) {
        m_statusText = QStringLiteral("没有可保存的 SystemView 数据（请先连接或打开演示数据）");
        emit statusChanged();
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_statusText = QStringLiteral("保存会话失败：%1").arg(path);
        emit statusChanged();
        return;
    }
    const QByteArray header = QByteArrayLiteral("LBVIEWSV1 ") + QByteArray::number(m_cpuFreq) + '\n';
    file.write(header);
    file.write(m_traceRaw);
    file.close();
    const QString msg = QStringLiteral("会话已保存：%1").arg(QFileInfo(path).fileName());
    if (!m_connected && !m_connecting) {
        m_statusText = msg;
        emit statusChanged();
    }
}

bool FreeRtosManager::openSession(const QUrl &url)
{
    if (m_connected || m_connecting) {
        m_statusText = QStringLiteral("请先断开 SystemView 连接，再打开离线会话");
        emit statusChanged();
        return false;
    }
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        m_statusText = QStringLiteral("无法打开会话文件：%1").arg(path);
        emit statusChanged();
        return false;
    }
    const QByteArray all = file.readAll();
    file.close();
    const int nl = all.indexOf('\n');
    if (nl < 0 || !all.startsWith(QByteArrayLiteral("LBVIEWSV1 "))) {
        m_statusText = QStringLiteral("会话文件格式无效：%1").arg(QFileInfo(path).fileName());
        emit statusChanged();
        return false;
    }
    bool ok = false;
    const quint32 freq = all.mid(10, nl - 10).trimmed().toUInt(&ok);
    const QByteArray raw = all.mid(nl + 1);

    m_offline = true;
    m_demo = false;
    m_connected = false;
    m_connecting = false;
    m_paused = false;
    m_follow = true;
    m_manualStartMs = 0.0;
    if (ok && freq >= 1000) {
        m_cpuFreq = freq;
        emit configChanged();
    }
    m_parser.reset();
    m_parser.setCpuFreq(m_cpuFreq);
    m_traceRaw = raw;
    m_eventModel.clear();
    m_lastTotalEventCount = 0;
    for (int i = 0; i < raw.size(); i += 512)
        m_parser.feed(raw.mid(i, 512));
    m_statusText = QStringLiteral("离线会话 · %1").arg(QFileInfo(path).fileName());
    emit stateChanged();
    emit statusChanged();
    refresh();
    return true;
}

void FreeRtosManager::loadDemoData()
{
    m_demo = true;
    m_offline = false;
    m_connected = false;
    m_connecting = false;
    m_statusText = QStringLiteral("演示模式 · 展示示例 SystemView 数据");
    m_follow = true;
    m_manualStartMs = 0.0;
    m_viewSpanMs = 300.0;
    m_eventModel.clear();
    m_lastTotalEventCount = 0;
    m_parser.reset();
    m_parser.setCpuFreq(m_cpuFreq);

    const QByteArray stream = buildDemoSystemViewStream(m_cpuFreq);
    m_traceRaw = stream;
    for (int i = 0; i < stream.size(); i += 48)
        m_parser.feed(stream.mid(i, 48));

    emit stateChanged();
    emit statusChanged();
    emit configChanged();
    refresh();
}
