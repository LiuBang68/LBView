#include "rttmanager.h"
#include "../common/chipdatabase.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QTime>
#include <QUrl>
#include <QDebug>
#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

// ===================== RttWorker =====================

bool RttWorker::sleepInterruptible(int ms)
{
    int remaining = ms;
    while (remaining > 0 && !m_stopping) {
        const int step = qMin(remaining, 20);
        QThread::msleep(static_cast<unsigned long>(step));
        remaining -= step;
    }
    return !m_stopping;
}

void RttWorker::start(const QVariantMap &cfg)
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
    const int connectResult = m_api.connect();
    if (connectResult < 0) {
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

    emit status(QStringLiteral("正在启动 RTT 会话..."));
    const int rttResult = m_api.rttControl(0, nullptr);
    if (rttResult < 0) {
        emit error(QStringLiteral("启动 RTT 会话失败，请确认目标固件已启用 SEGGER RTT。"));
        cleanup();
        emit connectedChanged(false);
        return;
    }

    if (!sleepInterruptible(600)) {
        cleanup();
        emit connectedChanged(false);
        return;
    }

    QList<int> detected;
    const bool autoDetect = cfg.value(QStringLiteral("autoDetect"), true).toBool();
    if (autoDetect) {
        char probe[4096];
        for (int ch = 0; ch < 16; ++ch) {
            const int n = m_api.rttRead(static_cast<unsigned int>(ch), probe, sizeof(probe));
            if (n > 0)
                detected.append(ch);
        }
        // 清空探测阶段读到的旧数据，避免把历史日志一次性刷出来
        for (int ch : detected) {
            while (m_api.rttRead(static_cast<unsigned int>(ch), probe, sizeof(probe)) > 0) {}
        }
        if (detected.isEmpty())
            detected.append(0);
    } else {
        const QVariantList list = cfg.value(QStringLiteral("channels")).toList();
        for (const QVariant &v : list) {
            const int ch = v.toInt();
            if (ch >= 0 && ch < 16 && !detected.contains(ch))
                detected.append(ch);
        }
        if (detected.isEmpty())
            detected.append(0);
    }

    m_channels = detected;
    QVariantList channelList;
    for (int ch : detected)
        channelList.append(ch);
    emit channelsDetected(channelList);

    if (!m_timer) {
        m_timer = new QTimer(this);
        m_timer->setInterval(15);
        connect(m_timer, &QTimer::timeout, this, &RttWorker::poll);
    }
    m_running = true;
    m_timer->start();
    emit connectedChanged(true);
    emit status(QStringLiteral("RTT 已连接，正在等待目标输出。"));
}

void RttWorker::poll()
{
    if (!m_running || m_stopping || m_channels.isEmpty())
        return;

    QByteArray buffer(4096, Qt::Uninitialized);
    bool hadData = false;
    for (int ch : m_channels) {
        const int n = m_api.rttRead(static_cast<unsigned int>(ch), buffer.data(), static_cast<unsigned int>(buffer.size()));
        if (n > 0) {
            hadData = true;
            emit data(ch, QByteArray(buffer.constData(), n));
        }
    }
    if (m_timer)
        m_timer->setInterval(hadData ? 5 : 15);
}

void RttWorker::write(int channel, const QByteArray &data)
{
    if (!m_running || !m_api.rttWrite) {
        emit error(QStringLiteral("RTT 尚未连接，无法发送。"));
        return;
    }
    const int written = m_api.rttWrite(static_cast<unsigned int>(channel), data.constData(), static_cast<unsigned int>(data.size()));
    if (written < 0)
        emit error(QStringLiteral("RTT 下行写入失败（通道 %1）。").arg(channel));
}

void RttWorker::stop()
{
    m_stopping = true;
    if (m_timer)
        m_timer->stop();
    cleanup();
    emit connectedChanged(false);
    emit status(QStringLiteral("已断开"));
}

void RttWorker::cleanup()
{
    if (m_timer)
        m_timer->stop();
    const bool wasRunning = m_running;
    m_running = false;
    m_channels.clear();
    if (m_api.isLoaded()) {
        if (wasRunning)
            m_api.rttControl(1, nullptr);
        if (m_api.close)
            m_api.close();
        m_api.unload();
    }
}

// ===================== RttManager =====================

RttManager::RttManager(QObject *parent)
    : QObject(parent)
    , m_settings(QStringLiteral("LBView"), QStringLiteral("LBView"))
{
    m_chips = lbviewChipList();
    loadConfig();

    m_worker = new RttWorker;
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &RttWorker::status, this, &RttManager::onWorkerStatus);
    connect(m_worker, &RttWorker::error, this, &RttManager::onWorkerError);
    connect(m_worker, &RttWorker::connectedChanged, this, &RttManager::onWorkerConnected);
    connect(m_worker, &RttWorker::data, this, &RttManager::onWorkerData);
    connect(m_worker, &RttWorker::channelsDetected, this, &RttManager::onWorkerChannels);
    m_thread.start();

    m_flushTimer.setSingleShot(true);
    m_flushTimer.setInterval(120);
    connect(&m_flushTimer, &QTimer::timeout, this, &RttManager::flushPending);
}

RttManager::~RttManager()
{
    if (m_worker)
        QMetaObject::invokeMethod(m_worker, "stop", Qt::QueuedConnection);
    m_thread.quit();
    m_thread.wait(2000);
}

int RttManager::chipIndex() const
{
    for (int i = 0; i < m_chips.size(); ++i) {
        if (m_chips.at(i).toMap().value(QStringLiteral("name")).toString() == m_chipName)
            return i;
    }
    return 0;
}

QVariantList RttManager::selectedChannels() const
{
    QVariantList list;
    for (int ch : m_selectedChannels)
        list.append(ch);
    return list;
}

void RttManager::loadConfig()
{
    const QVariantMap firstChip = m_chips.isEmpty() ? QVariantMap() : m_chips.first().toMap();
    const QString defaultChip = firstChip.value(QStringLiteral("name"), QStringLiteral("STM32F103C8T6")).toString();
    const QString defaultDevice = firstChip.value(QStringLiteral("device"), QStringLiteral("STM32F103C8")).toString();
    const QString defaultStart = firstChip.value(QStringLiteral("ramStart"), QStringLiteral("0x20000000")).toString();
    const QString defaultSize = firstChip.value(QStringLiteral("ramSize"), QStringLiteral("0x5000")).toString();

    m_dllPath = m_settings.value(QStringLiteral("rtt/dllPath"), defaultJLinkX64Path()).toString();
    if (m_dllPath.isEmpty())
        m_dllPath = defaultJLinkX64Path();
    m_chipName = m_settings.value(QStringLiteral("rtt/chipName"), defaultChip).toString();
    m_device = m_settings.value(QStringLiteral("rtt/device"), defaultDevice).toString();
    m_interfaceName = m_settings.value(QStringLiteral("rtt/interface"), QStringLiteral("swd")).toString();
    m_speed = m_settings.value(QStringLiteral("rtt/speed"), 4000).toInt();
    m_encoding = m_settings.value(QStringLiteral("rtt/encoding"), 0).toInt();
    m_autoDetect = m_settings.value(QStringLiteral("rtt/autoDetect"), true).toBool();
    m_searchStart = m_settings.value(QStringLiteral("rtt/searchStart"), defaultStart).toString();
    m_searchSize = m_settings.value(QStringLiteral("rtt/searchSize"), defaultSize).toString();
    m_showTimestamp = m_settings.value(QStringLiteral("rtt/showTimestamp"), true).toBool();
    m_autoScroll = m_settings.value(QStringLiteral("rtt/autoScroll"), true).toBool();

    const QVariantList savedChannels = m_settings.value(QStringLiteral("rtt/channels")).toList();
    for (const QVariant &v : savedChannels) {
        const int ch = v.toInt();
        if (ch >= 0 && ch < 16 && !m_selectedChannels.contains(ch))
            m_selectedChannels.append(ch);
    }
    if (m_selectedChannels.isEmpty())
        m_selectedChannels.append(0);
}

void RttManager::saveConfig()
{
    m_settings.setValue(QStringLiteral("rtt/dllPath"), m_dllPath);
    m_settings.setValue(QStringLiteral("rtt/chipName"), m_chipName);
    m_settings.setValue(QStringLiteral("rtt/device"), m_device);
    m_settings.setValue(QStringLiteral("rtt/interface"), m_interfaceName);
    m_settings.setValue(QStringLiteral("rtt/speed"), m_speed);
    m_settings.setValue(QStringLiteral("rtt/encoding"), m_encoding);
    m_settings.setValue(QStringLiteral("rtt/autoDetect"), m_autoDetect);
    m_settings.setValue(QStringLiteral("rtt/searchStart"), m_searchStart);
    m_settings.setValue(QStringLiteral("rtt/searchSize"), m_searchSize);
    m_settings.setValue(QStringLiteral("rtt/showTimestamp"), m_showTimestamp);
    m_settings.setValue(QStringLiteral("rtt/autoScroll"), m_autoScroll);
    QVariantList chans;
    for (int ch : m_selectedChannels)
        chans.append(ch);
    m_settings.setValue(QStringLiteral("rtt/channels"), chans);
    m_settings.sync();
}

void RttManager::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    emit pausedChanged();
}

void RttManager::setDevice(const QString &device)
{
    if (m_device == device)
        return;
    m_device = device.trimmed();
    saveConfig();
    emit configChanged();
}

void RttManager::setInterfaceName(const QString &name)
{
    const QString normalized = name.compare(QStringLiteral("jtag"), Qt::CaseInsensitive) == 0 ? QStringLiteral("jtag") : QStringLiteral("swd");
    if (m_interfaceName == normalized)
        return;
    m_interfaceName = normalized;
    saveConfig();
    emit configChanged();
}

void RttManager::setSpeed(int speed)
{
    speed = qBound(100, speed, 50000);
    if (m_speed == speed)
        return;
    m_speed = speed;
    saveConfig();
    emit configChanged();
}

void RttManager::setDllPath(const QString &path)
{
    if (m_dllPath == path)
        return;
    m_dllPath = path.trimmed();
    saveConfig();
    emit configChanged();
}

void RttManager::setSearchStart(const QString &value)
{
    if (m_searchStart == value)
        return;
    m_searchStart = value.trimmed();
    saveConfig();
    emit configChanged();
}

void RttManager::setSearchSize(const QString &value)
{
    if (m_searchSize == value)
        return;
    m_searchSize = value.trimmed();
    saveConfig();
    emit configChanged();
}

void RttManager::setEncoding(int encoding)
{
    encoding = qBound(0, encoding, 1);
    if (m_encoding == encoding)
        return;
    m_encoding = encoding;
    saveConfig();
    emit configChanged();
}

void RttManager::setAutoDetect(bool enabled)
{
    if (m_autoDetect == enabled)
        return;
    m_autoDetect = enabled;
    saveConfig();
    emit configChanged();
}

void RttManager::setShowTimestamp(bool enabled)
{
    if (m_showTimestamp == enabled)
        return;
    m_showTimestamp = enabled;
    saveConfig();
    emit configChanged();
}

void RttManager::setAutoScroll(bool enabled)
{
    if (m_autoScroll == enabled)
        return;
    m_autoScroll = enabled;
    saveConfig();
    emit configChanged();
}

void RttManager::selectChip(int index)
{
    if (index < 0 || index >= m_chips.size())
        return;
    const QVariantMap chip = m_chips.at(index).toMap();
    m_chipName = chip.value(QStringLiteral("name")).toString();
    m_device = chip.value(QStringLiteral("device")).toString();
    m_searchStart = chip.value(QStringLiteral("ramStart")).toString();
    m_searchSize = chip.value(QStringLiteral("ramSize")).toString();
    saveConfig();
    emit configChanged();
}

void RttManager::toggleChannel(int channel)
{
    if (channel < 0 || channel >= 16)
        return;
    if (m_selectedChannels.contains(channel)) {
        if (m_selectedChannels.size() > 1)
            m_selectedChannels.removeAll(channel);
    } else {
        m_selectedChannels.append(channel);
        std::sort(m_selectedChannels.begin(), m_selectedChannels.end());
    }
    saveConfig();
    emit configChanged();
}

void RttManager::toggle()
{
    if (m_connected || m_connecting)
        stop();
    else
        start();
}

void RttManager::start()
{
    if (m_connected || m_connecting)
        return;

    m_connecting = true;
    m_demo = false;
    m_offline = false;
    m_statusText = QStringLiteral("正在连接...");
    m_pending.clear();
    m_model.clear();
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
    cfg.insert(QStringLiteral("autoDetect"), m_autoDetect);
    QVariantList chans;
    for (int ch : m_selectedChannels)
        chans.append(ch);
    cfg.insert(QStringLiteral("channels"), chans);

    QMetaObject::invokeMethod(m_worker, "start", Qt::QueuedConnection, Q_ARG(QVariantMap, cfg));
}

void RttManager::stop()
{
    if (!m_connected && !m_connecting)
        return;
    m_statusText = QStringLiteral("正在断开...");
    emit statusChanged();
    QMetaObject::invokeMethod(m_worker, "stop", Qt::QueuedConnection);
}

void RttManager::onWorkerStatus(const QString &text)
{
    m_statusText = text;
    emit statusChanged();
}

void RttManager::onWorkerError(const QString &text)
{
    m_model.append(-1, text, 3);
    m_statusText = text;
    m_connecting = false;
    emit stateChanged();
    emit statusChanged();
}

void RttManager::onWorkerConnected(bool connected)
{
    m_connected = connected;
    m_connecting = false;
    emit stateChanged();
}

void RttManager::onWorkerChannels(const QVariantList &channels)
{
    m_channels = channels;
    if (m_activeChannel >= 0) {
        bool found = false;
        for (const QVariant &v : channels) {
            if (v.toInt() == m_activeChannel) {
                found = true;
                break;
            }
        }
        if (!found) {
            m_activeChannel = -1;
            m_model.setFilterChannel(-1);
            emit activeChannelChanged();
        }
    }
    emit channelsChanged();
}

QString RttManager::decodeBytes(const QByteArray &bytes, int encoding)
{
    if (encoding == 1) {
#ifdef Q_OS_WIN
        if (bytes.isEmpty())
            return QString();
        const int len = MultiByteToWideChar(936, 0, bytes.constData(), bytes.size(), nullptr, 0);
        if (len > 0) {
            QVector<wchar_t> buf(len);
            MultiByteToWideChar(936, 0, bytes.constData(), bytes.size(), buf.data(), len);
            return QString::fromWCharArray(buf.constData(), len);
        }
#endif
    }
    return QString::fromUtf8(bytes);
}

QByteArray RttManager::encodeText(const QString &text, int encoding)
{
    if (encoding == 1) {
#ifdef Q_OS_WIN
        const int len = WideCharToMultiByte(936, 0, reinterpret_cast<const wchar_t *>(text.utf16()), text.size(), nullptr, 0, nullptr, nullptr);
        if (len > 0) {
            QByteArray out(len, Qt::Uninitialized);
            WideCharToMultiByte(936, 0, reinterpret_cast<const wchar_t *>(text.utf16()), text.size(), out.data(), len, nullptr, nullptr);
            return out;
        }
#endif
    }
    return text.toUtf8();
}

int RttManager::detectLevel(const QString &text)
{
    const QString t = text.trimmed();
    const QString up = t.toUpper();
    if (up.startsWith(QStringLiteral("[ERROR]")) || up.startsWith(QStringLiteral("ERROR")) || up.startsWith(QStringLiteral("E/")) || up.startsWith(QStringLiteral("[E]")))
        return 3;
    if (up.startsWith(QStringLiteral("[WARN]")) || up.startsWith(QStringLiteral("WARN")) || up.startsWith(QStringLiteral("W/")) || up.startsWith(QStringLiteral("[W]")))
        return 2;
    if (up.startsWith(QStringLiteral("[INFO]")) || up.startsWith(QStringLiteral("INFO")) || up.startsWith(QStringLiteral("I/")) || up.startsWith(QStringLiteral("[I]")))
        return 1;
    if (up.startsWith(QStringLiteral("[DEBUG]")) || up.startsWith(QStringLiteral("DEBUG")) || up.startsWith(QStringLiteral("D/")) || up.startsWith(QStringLiteral("[D]")))
        return 4;
    return 0;
}

void RttManager::appendLine(int channel, const QString &text, int level)
{
    m_model.append(channel, text, level);
}

void RttManager::handleDecodedLine(int channel, const QString &text)
{
    appendLine(channel, text, detectLevel(text));
}

void RttManager::onWorkerData(int channel, const QByteArray &bytes)
{
    if (m_paused || bytes.isEmpty())
        return;

    QByteArray &pending = m_pending[channel];
    pending += bytes;
    // 一次到达的数据可能包含多行：解码后整批追加到日志模型，只发一次行插入通知
    QVector<RttLogModel::PendingRow> batch;
    int idx = -1;
    while ((idx = pending.indexOf('\n')) >= 0) {
        QByteArray line = pending.left(idx);
        pending.remove(0, idx + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        const QString text = decodeBytes(line, m_encoding);
        RttLogModel::PendingRow p;
        p.channel = channel;
        p.text = text;
        p.level = detectLevel(text);
        batch.append(p);
    }
    if (pending.size() > 8192) {
        const QString text = decodeBytes(pending, m_encoding);
        pending.clear();
        RttLogModel::PendingRow p;
        p.channel = channel;
        p.text = text;
        p.level = detectLevel(text);
        batch.append(p);
    }
    if (!batch.isEmpty())
        m_model.appendRows(batch);
    m_flushTimer.start();
}

void RttManager::flushPending()
{
    QVector<RttLogModel::PendingRow> batch;
    for (auto it = m_pending.begin(); it != m_pending.end(); ++it) {
        if (it.value().isEmpty())
            continue;
        const QString text = decodeBytes(it.value(), m_encoding);
        it.value().clear();
        RttLogModel::PendingRow p;
        p.channel = it.key();
        p.text = text;
        p.level = detectLevel(text);
        batch.append(p);
    }
    if (!batch.isEmpty())
        m_model.appendRows(batch);
}

void RttManager::setActiveChannel(int channel)
{
    if (m_activeChannel == channel)
        return;
    m_activeChannel = channel;
    m_model.setFilterChannel(channel);
    emit activeChannelChanged();
}

void RttManager::clear()
{
    m_pending.clear();
    m_model.clear();
    if (m_offline) {
        m_offline = false;
        m_statusText = QStringLiteral("未连接");
        emit stateChanged();
        emit statusChanged();
    }
}

void RttManager::write(const QString &text, bool appendNewline)
{
    if (text.isEmpty())
        return;

    if (m_offline) {
        appendLine(-1, QStringLiteral("离线会话，无法向目标发送数据。"), 3);
        return;
    }

    if (!m_connected) {
        if (m_demo) {
            appendLine(-2, text + (appendNewline ? QStringLiteral(" ↵") : QString()), 6);
            return;
        }
        appendLine(-1, QStringLiteral("RTT 尚未连接，无法发送。"), 3);
        return;
    }

    QByteArray data = encodeText(text, m_encoding);
    if (appendNewline)
        data += "\r\n";

    int channel = m_activeChannel;
    if (channel < 0) {
        if (!m_channels.isEmpty())
            channel = m_channels.first().toInt();
        else
            channel = 0;
    }
    QMetaObject::invokeMethod(m_worker, "write", Qt::QueuedConnection,
                              Q_ARG(int, channel), Q_ARG(QByteArray, data));
    appendLine(-2, text + (appendNewline ? QStringLiteral(" ↵") : QString()), 6);
}

void RttManager::saveLog(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return;
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    for (int i = 0; i < m_model.rowCount(); ++i) {
        const QModelIndex idx = m_model.index(i);
        const QString tag = m_model.data(idx, RttLogModel::TagRole).toString();
        const QString time = m_model.data(idx, RttLogModel::TimeRole).toString();
        const QString text = m_model.data(idx, RttLogModel::TextRole).toString();
        out << '[' << time << "] [" << tag << "] " << text << '\n';
    }
}

void RttManager::saveSession(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_model.append(-1, QStringLiteral("保存 RTT 会话失败：%1").arg(path), 3);
        return;
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("LBView-RTT-Session"));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("encoding"), m_encoding);
    QJsonArray chans;
    for (int ch : m_selectedChannels)
        chans.append(ch);
    root.insert(QStringLiteral("selectedChannels"), chans);
    QJsonArray rows;
    for (int i = 0; i < m_model.allCount(); ++i) {
        const RttLogModel::Row r = m_model.allRow(i);
        QJsonObject o;
        o.insert(QStringLiteral("c"), r.channel);
        o.insert(QStringLiteral("t"), r.time);
        o.insert(QStringLiteral("l"), r.level);
        o.insert(QStringLiteral("x"), r.text);
        rows.append(o);
    }
    root.insert(QStringLiteral("rows"), rows);
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    file.close();
}

bool RttManager::openSession(const QUrl &url)
{
    if (m_connected || m_connecting) {
        m_model.append(-1, QStringLiteral("请先断开 RTT 连接，再打开离线会话。"), 3);
        return false;
    }
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        m_model.append(-1, QStringLiteral("无法打开会话文件：%1").arg(path), 3);
        return false;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    file.close();
    if (err.error != QJsonParseError::NoError || !doc.isObject()
            || doc.object().value(QStringLiteral("format")).toString() != QLatin1String("LBView-RTT-Session")) {
        m_model.append(-1, QStringLiteral("会话文件格式无效：%1").arg(QFileInfo(path).fileName()), 3);
        return false;
    }
    const QJsonObject root = doc.object();
    const QJsonArray rows = root.value(QStringLiteral("rows")).toArray();

    m_pending.clear();
    m_model.clear();
    QList<int> foundChannels;
    QVector<RttLogModel::PendingRow> batch;
    batch.reserve(rows.size());
    for (const QJsonValue &v : rows) {
        const QJsonObject o = v.toObject();
        const int ch = o.value(QStringLiteral("c")).toInt(-1);
        RttLogModel::PendingRow p;
        p.channel = ch;
        p.time = o.value(QStringLiteral("t")).toString();
        p.text = o.value(QStringLiteral("x")).toString();
        p.level = o.value(QStringLiteral("l")).toInt(0);
        batch.append(p);
        if (ch >= 0 && !foundChannels.contains(ch))
            foundChannels.append(ch);
    }
    if (!batch.isEmpty())
        m_model.appendRows(batch);
    std::sort(foundChannels.begin(), foundChannels.end());

    m_channels.clear();
    for (int ch : foundChannels)
        m_channels.append(ch);
    m_activeChannel = -1;
    m_model.setFilterChannel(-1);
    m_offline = true;
    m_demo = false;
    m_connected = false;
    m_connecting = false;
    m_paused = false;
    m_statusText = QStringLiteral("离线会话 · %1").arg(QFileInfo(path).fileName());
    emit channelsChanged();
    emit activeChannelChanged();
    emit stateChanged();
    emit statusChanged();
    return true;
}

void RttManager::loadDemoData()
{
    m_demo = true;
    m_offline = false;
    m_connected = false;
    m_connecting = false;
    m_channels = QVariantList{0, 1};
    m_activeChannel = -1;
    m_model.setFilterChannel(-1);
    m_statusText = QStringLiteral("演示模式 · 未连接真实 J-Link");
    m_model.clear();
    m_pending.clear();

    struct DemoLine { int ch; const char *text; };
    const DemoLine lines[] = {
        {0, "[INFO] LBView RTT demo · STM32F103C8T6 @ 72 MHz"},
        {0, "[INFO] System boot, HSE 8 MHz -> PLL 72 MHz"},
        {0, "[INFO] FreeRTOS V10.4.6 started, heap 10240 bytes"},
        {0, "task                    state  prio  stack  num"},
        {0, "IDLE                    R      0     92    3"},
        {0, "Tmr Svc                 B      2    180    1"},
        {0, "LED_Task                B      1    120    4"},
        {0, "Sensor_Task             R      3    156    2"},
        {0, "[WARN] I2C bus timeout, retry 1/3"},
        {0, "[INFO] Sensor_Task: temp=26.4C hum=48%"},
        {0, "[DEBUG] ADC raw: 0x7A3, 0x7B1, 0x7A8, 0x79F"},
        {0, "[INFO] UART_Task: rx 128 bytes, crc ok"},
        {0, "[ERROR] UART DMA overrun, dropped 3 bytes"},
        {0, "[INFO] LED_Task: heartbeat 500 ms"},
        {1, "[INFO] SystemView trace channel ready"},
        {1, "[DEBUG] sv packet stream: 12 events/s"},
        {0, "\x1b[32m[OK]\x1b[0m ANSI color console output"},
        {0, "\x1b[1;33m[WARN]\x1b[0m queue \x1b[31mnearly full\x1b[0m (9/10)"}
    };
    for (const DemoLine &line : lines) {
        const QString text = QString::fromUtf8(line.text);
        appendLine(line.ch, text, detectLevel(text));
    }
    emit channelsChanged();
    emit activeChannelChanged();
    emit stateChanged();
    emit statusChanged();
}
