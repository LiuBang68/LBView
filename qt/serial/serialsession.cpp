#include "serialsession.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringConverter>
#include <QDateTime>
#include <cmath>

SerialSession::SerialSession(const QString &name, QObject *parent)
    : QObject(parent)
    , m_name(name)
    , m_port(new QSerialPort(this))
    , m_protocol(this)
{
    connect(m_port, &QSerialPort::readyRead, this, &SerialSession::onReadyRead);
    connect(m_port, &QSerialPort::errorOccurred, this, &SerialSession::onSerialError);

    m_flushTimer.setSingleShot(true);
    m_flushTimer.setInterval(60);
    connect(&m_flushTimer, &QTimer::timeout, this, &SerialSession::onFlushTimeout);

    m_rateTimer.setInterval(1000);
    connect(&m_rateTimer, &QTimer::timeout, this, &SerialSession::onRateTick);
    m_rateTimer.start();

    m_timedTimer.setInterval(m_timedInterval);
    connect(&m_timedTimer, &QTimer::timeout, this, &SerialSession::onTimedTick);

    m_fileTimer.setInterval(20);
    connect(&m_fileTimer, &QTimer::timeout, this, &SerialSession::onFileTick);

    m_xfer.setParent(this);
    m_xferTimer.setInterval(300);
    connect(&m_xferTimer, &QTimer::timeout, this, &SerialSession::onTransferTick);
    connect(&m_xfer, &XmodemTransfer::finished, this, &SerialSession::onTransferFinished);
    connect(&m_xfer, &XmodemTransfer::progressChanged, this, [this](qint64 done, qint64 total) {
        if (!m_xferActive)
            return;
        m_xferKnown = total > 0;
        m_xferProgress = total > 0 ? qBound(0.0, double(done) / double(total), 1.0) : 0.0;
        if (done != m_xferLastDone) {
            m_xferLastDone = done;
            updateTransferStatus();
            emit transferChanged();
        }
    });
    connect(&m_plot, &PlotEngine::configChanged, this, &SerialSession::configChanged);
    // 新会话默认 RawData（普通串口助手，不显示波形区）；选中 FireWater / JustFloat 时再展开波形
    m_plot.setProtocol(PlotEngine::RawData);
}

SerialSession::~SerialSession()
{
    if (m_port->isOpen())
        m_port->close();
}

bool SerialSession::isOpen() const
{
    return m_port->isOpen() || m_demo;
}

void SerialSession::setPortName(const QString &name)
{
    if (m_portName == name)
        return;
    m_portName = name;
    emit portNameChanged();
}

void SerialSession::setBaudRate(int value)
{
    if (m_baudRate == value)
        return;
    m_baudRate = value;
    emit configChanged();
}

void SerialSession::setDataBits(int value)
{
    if (m_dataBits == value)
        return;
    m_dataBits = value;
    emit configChanged();
}

void SerialSession::setStopBits(int value)
{
    if (m_stopBits == value)
        return;
    m_stopBits = value;
    emit configChanged();
}

void SerialSession::setParity(int value)
{
    if (m_parity == value)
        return;
    m_parity = value;
    emit configChanged();
}

void SerialSession::setFlowControl(int value)
{
    if (m_flowControl == value)
        return;
    m_flowControl = value;
    emit configChanged();
}

QString SerialSession::configSummary() const
{
    const QString parityChar = m_parity == 1 ? QStringLiteral("E")
                             : (m_parity == 2 ? QStringLiteral("O") : QStringLiteral("N"));
    const QString stopText = m_stopBits == 1 ? QStringLiteral("1.5")
                           : (m_stopBits == 2 ? QStringLiteral("2") : QStringLiteral("1"));
    return QStringLiteral("%1 %2%3%4").arg(m_baudRate).arg(m_dataBits).arg(parityChar, stopText);
}

void SerialSession::setHexDisplay(bool value)
{
    if (m_hexDisplay == value)
        return;
    m_hexDisplay = value;
    m_model.setHexMode(value);
    emit hexDisplayChanged();
}

void SerialSession::setShowTimestamp(bool value)
{
    if (m_showTimestamp == value)
        return;
    m_showTimestamp = value;
    emit showTimestampChanged();
}

void SerialSession::setAutoScroll(bool value)
{
    if (m_autoScroll == value)
        return;
    m_autoScroll = value;
    emit autoScrollChanged();
}

void SerialSession::setEncoding(int value)
{
    if (m_encoding == value)
        return;
    m_encoding = value;
    m_model.redecodeRx([this](const QByteArray &raw) { return decodeBytes(raw); });
    emit encodingChanged();
}

void SerialSession::setHexSend(bool value)
{
    if (m_hexSend == value)
        return;
    m_hexSend = value;
    emit sendOptionsChanged();
}

void SerialSession::setAppendNewline(bool value)
{
    if (m_appendNewline == value)
        return;
    m_appendNewline = value;
    emit sendOptionsChanged();
}

void SerialSession::setTimedInterval(int value)
{
    value = qMax(50, value);
    if (m_timedInterval == value)
        return;
    m_timedInterval = value;
    m_timedTimer.setInterval(value);
    emit timedIntervalChanged();
}

QString SerialSession::formatRate(double bps)
{
    if (bps < 1024.0)
        return QStringLiteral("%1 B/s").arg(qRound(bps));
    if (bps < 1024.0 * 1024.0)
        return QStringLiteral("%1 KB/s").arg(bps / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB/s").arg(bps / (1024.0 * 1024.0), 0, 'f', 1);
}

QString SerialSession::rxRateText() const
{
    return formatRate(m_rxRate);
}

QString SerialSession::txRateText() const
{
    return formatRate(m_txRate);
}

QString SerialSession::decodeBytes(const QByteArray &raw) const
{
    if (m_encoding == 1) {
        QStringDecoder decoder(QStringConverter::System);
        return decoder(raw);
    }
    QStringDecoder decoder(QStringConverter::Utf8);
    return decoder(raw);
}

QByteArray SerialSession::encodeText(const QString &text) const
{
    if (m_encoding == 1) {
        QStringEncoder encoder(QStringConverter::System);
        return encoder(text);
    }
    return text.toUtf8();
}

void SerialSession::appendError(const QString &text)
{
    m_model.appendError(text);
}

void SerialSession::appendSystem(const QString &text)
{
    m_model.appendSystem(text);
}

void SerialSession::openPort()
{
    if (isOpen())
        return;

    if (m_portName.isEmpty()) {
        appendError(QStringLiteral("请选择串口"));
        return;
    }

    m_port->setPortName(m_portName);
    m_port->setBaudRate(m_baudRate);
    m_port->setDataBits(static_cast<QSerialPort::DataBits>(m_dataBits));
    m_port->setStopBits(m_stopBits == 1 ? QSerialPort::OneAndHalfStop
                      : (m_stopBits == 2 ? QSerialPort::TwoStop : QSerialPort::OneStop));
    m_port->setParity(m_parity == 1 ? QSerialPort::EvenParity
                    : (m_parity == 2 ? QSerialPort::OddParity : QSerialPort::NoParity));
    m_port->setFlowControl(m_flowControl == 1 ? QSerialPort::HardwareControl : QSerialPort::NoFlowControl);

    if (!m_port->open(QIODevice::ReadWrite)) {
        appendError(QStringLiteral("打开 %1 失败：%2").arg(m_portName, m_port->errorString()));
        return;
    }

    m_port->setDataTerminalReady(true);
    m_port->setRequestToSend(true);

    m_demo = false;
    m_rxRaw.clear();
    m_rxBytes = 0;
    m_txBytes = 0;
    m_prevRx = 0;
    m_prevTx = 0;
    m_rxRate = 0;
    m_txRate = 0;
    emit statsChanged();
    emit isOpenChanged();

    appendSystem(QStringLiteral("串口已打开：%1 · %2 · %3")
                     .arg(m_portName, configSummary(), m_encoding == 1 ? QStringLiteral("GBK") : QStringLiteral("UTF-8")));
}

void SerialSession::closePort()
{
    if (m_xferActive) {
        m_xferTimer.stop();
        m_xfer.reset();
        m_xferActive = false;
        m_xferStatus = QStringLiteral("串口已关闭，传输已中止");
        emit transferChanged();
    }
    if (m_demo) {
        m_demo = false;
        emit isOpenChanged();
        appendSystem(QStringLiteral("串口已关闭"));
        return;
    }

    if (!m_port->isOpen())
        return;

    stopTimedSend();
    m_fileTimer.stop();
    m_flushTimer.stop();
    m_port->close();
    m_rxRaw.clear();
    emit isOpenChanged();
    appendSystem(QStringLiteral("串口已关闭"));
}

void SerialSession::onReadyRead()
{
    const QByteArray data = m_port->readAll();
    if (data.isEmpty())
        return;
    m_rxBytes += data.size();
    emit statsChanged();
    if (m_xferActive) {
        // 传输期间：收到的字节逐个交给协议引擎，不写入日志/解析器；
        // 若同一批数据里传输刚好结束，剩余字节按普通接收处理（例如固件打印的传输结果）。
        QByteArray out;
        QByteArray rest;
        for (int i = 0; i < data.size(); ++i) {
            if (!m_xferActive) {
                rest = data.mid(i);
                break;
            }
            const QByteArray one(1, data.at(i));
            m_xfer.feed(one, &out);
            if (!out.isEmpty()) {
                writeTransferBytes(out);
                out.clear();
            }
        }
        if (!out.isEmpty())
            writeTransferBytes(out);
        if (m_xferActive) {
            m_xferTimer.start();
            updateTransferStatus();
            emit transferChanged();
        }
        if (!rest.isEmpty()) {
            m_protocol.feed(rest);
            m_plot.feed(rest);
            m_rxRaw += rest;
            processRxBuffer(false);
            m_flushTimer.start();
        }
        return;
    }
    m_protocol.feed(data);
    m_plot.feed(data);
    m_rxRaw += data;
    processRxBuffer(false);
    m_flushTimer.start();
}

void SerialSession::onFlushTimeout()
{
    m_protocol.flush();
    processRxBuffer(true);
}

void SerialSession::processRxBuffer(bool flush)
{
    // 一次事件里可能解析出多行：攒成一批交给模型，只触发一次视图插入与计数刷新
    QVector<SerialLogModel::PendingRow> batch;
    int start = 0;
    while (true) {
        const int nl = m_rxRaw.indexOf('\n', start);
        if (nl < 0)
            break;
        QByteArray line = m_rxRaw.mid(start, nl - start);
        if (line.endsWith('\r'))
            line.chop(1);
        if (!line.isEmpty()) {
            SerialLogModel::PendingRow p;
            p.dir = 0;
            p.text = decodeBytes(line);
            p.raw = line;
            batch.append(p);
        }
        start = nl + 1;
    }
    if (start > 0)
        m_rxRaw.remove(0, start);

    if (flush && !m_rxRaw.isEmpty()) {
        QByteArray line = m_rxRaw;
        m_rxRaw.clear();
        if (line.endsWith('\r'))
            line.chop(1);
        if (!line.isEmpty()) {
            SerialLogModel::PendingRow p;
            p.dir = 0;
            p.text = decodeBytes(line);
            p.raw = line;
            batch.append(p);
        }
    }
    if (!batch.isEmpty())
        m_model.appendRows(batch);
}

void SerialSession::writeText(const QString &text, bool recordHistory)
{
    if (m_xferActive) {
        appendError(QStringLiteral("文件传输进行中，暂不能发送文本"));
        return;
    }
    if (!isOpen()) {
        appendError(QStringLiteral("串口未打开"));
        return;
    }

    QByteArray bytes;
    if (m_hexSend) {
        QString hex = text;
        hex.remove(QRegularExpression(QStringLiteral("[^0-9a-fA-F]")));
        if (hex.size() % 2 != 0) {
            appendError(QStringLiteral("HEX 格式无效"));
            return;
        }
        bytes = QByteArray::fromHex(hex.toLatin1());
    } else {
        QString out = text;
        if (m_appendNewline)
            out += QStringLiteral("\r\n");
        bytes = encodeText(out);
    }

    if (bytes.isEmpty())
        return;

    if (m_demo) {
        m_txBytes += bytes.size();
        emit statsChanged();
        m_model.appendRow(1, bytes, text);
        if (recordHistory)
            emit textSent(text);
        return;
    }

    const qint64 written = m_port->write(bytes);
    if (written < 0) {
        appendError(QStringLiteral("发送失败：%1").arg(m_port->errorString()));
        return;
    }

    m_txBytes += written;
    emit statsChanged();
    m_model.appendRow(1, bytes, text);
    if (recordHistory)
        emit textSent(text);
}

void SerialSession::sendText(const QString &text)
{
    writeText(text, true);
}

void SerialSession::sendHexBytes(const QString &hex)
{
    QString clean = hex;
    clean.remove(QRegularExpression(QStringLiteral("[^0-9a-fA-F]")));
    if (clean.isEmpty() || clean.size() % 2 != 0) {
        appendError(QStringLiteral("HEX 格式无效"));
        return;
    }
    const QByteArray bytes = QByteArray::fromHex(clean.toLatin1());
    writeBytes(bytes, ProtocolParser::hexString(bytes));
}

void SerialSession::writeBytes(const QByteArray &bytes, const QString &displayText)
{
    if (bytes.isEmpty())
        return;
    if (m_xferActive) {
        appendError(QStringLiteral("文件传输进行中，暂不能发送数据"));
        return;
    }
    if (!isOpen()) {
        appendError(QStringLiteral("串口未打开"));
        return;
    }
    if (m_demo) {
        m_txBytes += bytes.size();
        emit statsChanged();
        m_model.appendRow(1, bytes, displayText);
        return;
    }
    const qint64 written = m_port->write(bytes);
    if (written < 0) {
        appendError(QStringLiteral("发送失败：%1").arg(m_port->errorString()));
        return;
    }
    m_txBytes += written;
    emit statsChanged();
    m_model.appendRow(1, bytes, displayText);
}

void SerialSession::startTimedSend(const QString &text)
{
    if (!isOpen()) {
        appendError(QStringLiteral("串口未打开"));
        return;
    }
    if (text.isEmpty())
        return;

    m_timedText = text;
    m_timedTimer.setInterval(qMax(50, m_timedInterval));
    m_timedTimer.start();
    if (!m_timedActive) {
        m_timedActive = true;
        emit timedActiveChanged();
    }
    writeText(text, false);
}

void SerialSession::stopTimedSend()
{
    if (m_timedTimer.isActive())
        m_timedTimer.stop();
    if (m_timedActive) {
        m_timedActive = false;
        emit timedActiveChanged();
    }
}

void SerialSession::onTimedTick()
{
    if (!isOpen()) {
        stopTimedSend();
        return;
    }
    writeText(m_timedText, false);
}

void SerialSession::sendFile(const QUrl &url)
{
    if (m_xferActive) {
        appendError(QStringLiteral("文件传输进行中"));
        return;
    }
    if (!isOpen()) {
        appendError(QStringLiteral("串口未打开"));
        return;
    }

    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        appendError(QStringLiteral("无法打开文件：%1").arg(path));
        return;
    }

    m_fileData = file.readAll();
    m_fileOffset = 0;
    if (m_fileData.isEmpty())
        return;

    appendSystem(QStringLiteral("开始发送文件：%1 (%2 字节)").arg(QFileInfo(path).fileName()).arg(m_fileData.size()));
    m_fileTimer.start();
}

void SerialSession::onFileTick()
{
    if (!isOpen() || m_fileOffset >= m_fileData.size()) {
        m_fileTimer.stop();
        return;
    }

    const int chunk = qMin(4096, m_fileData.size() - m_fileOffset);
    const QByteArray part = m_fileData.mid(m_fileOffset, chunk);
    const qint64 written = m_demo ? chunk : m_port->write(part);
    if (written < 0) {
        appendError(QStringLiteral("文件发送失败：%1").arg(m_port->errorString()));
        m_fileTimer.stop();
        return;
    }

    m_fileOffset += static_cast<int>(written);
    m_txBytes += written;
    emit statsChanged();

    if (m_fileOffset >= m_fileData.size()) {
        m_fileTimer.stop();
        appendSystem(QStringLiteral("文件发送完成：%1 字节").arg(m_fileData.size()));
    }
}

// ===================== XMODEM / YMODEM 文件传输 =====================

void SerialSession::writeTransferBytes(const QByteArray &bytes)
{
    if (bytes.isEmpty() || !m_port || !m_port->isOpen())
        return;
    const qint64 written = m_port->write(bytes);
    if (written > 0) {
        m_txBytes += written;
        emit statsChanged();
    }
}

void SerialSession::updateTransferStatus()
{
    if (!m_xferActive)
        return;
    const qint64 done = m_xfer.transferred();
    const qint64 total = m_xfer.total();
    const bool sending = (m_xfer.direction() == XmodemTransfer::Send);
    if (done <= 0) {
        m_xferStatus = sending ? QStringLiteral("等待接收方发起握手（发送 C 或 NAK）…")
                               : QStringLiteral("等待发送方发送数据…");
    } else if (total > 0) {
        m_xferStatus = QStringLiteral("%1 %2 / %3 字节（%4%）")
                .arg(sending ? QStringLiteral("已发送") : QStringLiteral("已接收"))
                .arg(done).arg(total)
                .arg(int(qBound(0.0, m_xferProgress, 1.0) * 100.0));
    } else {
        m_xferStatus = QStringLiteral("%1 %2 字节")
                .arg(sending ? QStringLiteral("已发送") : QStringLiteral("已接收")).arg(done);
    }
}

void SerialSession::xmodemSend(const QUrl &url, int protocol)
{
    if (m_xferActive)
        return;
    if (!isOpen()) {
        appendError(QStringLiteral("串口未打开"));
        return;
    }
    if (m_demo) {
        appendError(QStringLiteral("演示模式不支持文件传输"));
        return;
    }
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        appendError(QStringLiteral("无法打开文件：%1").arg(path));
        return;
    }
    const QByteArray data = file.readAll();
    file.close();
    if (data.isEmpty()) {
        appendError(QStringLiteral("文件为空，无法发送"));
        return;
    }
    const bool ymodem = (protocol == 1);
    stopTimedSend();
    m_xferDestPath.clear();
    m_xferTitle = QStringLiteral("%1 发送 · %2").arg(ymodem ? QStringLiteral("YMODEM") : QStringLiteral("XMODEM"),
                                                   QFileInfo(path).fileName());
    m_xferProgress = 0.0;
    m_xferKnown = true;
    m_xferLastDone = -1;
    m_xferActive = true;
    m_xferStatus = QStringLiteral("等待接收方发起握手（发送 C 或 NAK）…");
    m_protocol.clearBuffer();
    m_rxRaw.clear();
    m_flushTimer.stop();
    m_xfer.startSend(data, QFileInfo(path).fileName(), ymodem ? XmodemTransfer::Ymodem : XmodemTransfer::Xmodem);
    appendSystem(QStringLiteral("开始 %1 发送：%2（%3 字节）")
                     .arg(ymodem ? QStringLiteral("YMODEM") : QStringLiteral("XMODEM"),
                          QFileInfo(path).fileName()).arg(data.size()));
    emit transferChanged();
    m_xferTimer.start();
}

void SerialSession::xmodemReceive(int protocol, const QUrl &saveUrl)
{
    if (m_xferActive)
        return;
    if (!isOpen()) {
        appendError(QStringLiteral("串口未打开"));
        return;
    }
    if (m_demo) {
        appendError(QStringLiteral("演示模式不支持文件传输"));
        return;
    }
    const QString path = saveUrl.isLocalFile() ? saveUrl.toLocalFile() : saveUrl.toString();
    if (path.isEmpty()) {
        appendError(QStringLiteral("未指定保存路径"));
        return;
    }
    const bool ymodem = (protocol == 1);
    stopTimedSend();
    m_xferDestPath = path;
    m_xferTitle = QStringLiteral("%1 接收 · %2").arg(ymodem ? QStringLiteral("YMODEM") : QStringLiteral("XMODEM"),
                                                   QFileInfo(path).fileName());
    m_xferProgress = 0.0;
    m_xferKnown = false;
    m_xferLastDone = -1;
    m_xferActive = true;
    m_xferStatus = QStringLiteral("等待发送方发送数据…");
    m_protocol.clearBuffer();
    m_rxRaw.clear();
    m_flushTimer.stop();
    m_xfer.startReceive(ymodem ? XmodemTransfer::Ymodem : XmodemTransfer::Xmodem);
    appendSystem(QStringLiteral("开始 %1 接收：保存到 %2")
                     .arg(ymodem ? QStringLiteral("YMODEM") : QStringLiteral("XMODEM"),
                          QFileInfo(path).fileName()));
    emit transferChanged();
    m_xferTimer.start();
    onTransferTick(); // 立即发出首个 'C' 发起握手
}

void SerialSession::cancelTransfer()
{
    if (!m_xferActive)
        return;
    if (m_port && m_port->isOpen()) {
        const QByteArray can(2, static_cast<char>(0x18));
        m_port->write(can);
        m_txBytes += can.size();
        emit statsChanged();
    }
    m_xferTimer.stop();
    m_xfer.reset();
    m_xferActive = false;
    m_xferStatus = QStringLiteral("传输已取消");
    appendSystem(QStringLiteral("%1 传输已取消").arg(m_xferTitle));
    emit transferChanged();
}

void SerialSession::onTransferTick()
{
    if (!m_xferActive) {
        m_xferTimer.stop();
        return;
    }
    const QByteArray out = m_xfer.pollTimeout();
    writeTransferBytes(out);
    if (m_xferActive) {
        updateTransferStatus();
        emit transferChanged();
    }
}

void SerialSession::onTransferFinished(bool ok, const QString &message)
{
    if (!m_xferActive)
        return;
    m_xferTimer.stop();
    QString detail;
    if (ok && m_xfer.direction() == XmodemTransfer::Receive) {
        const QByteArray data = m_xfer.receivedData();
        QFile f(m_xferDestPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            ok = false;
            detail = QStringLiteral("无法写入文件：%1").arg(m_xferDestPath);
        } else {
            const qint64 written = f.write(data);
            f.close();
            if (written != data.size()) {
                ok = false;
                detail = QStringLiteral("写入文件失败：%1").arg(m_xferDestPath);
            } else {
                detail = QStringLiteral("已保存 %1 字节到 %2").arg(data.size()).arg(QFileInfo(m_xferDestPath).fileName());
                if (!m_xfer.receivedName().isEmpty())
                    detail = QStringLiteral("文件 %1 · %2").arg(m_xfer.receivedName(), detail);
            }
        }
    }
    m_xferLastDone = m_xfer.transferred();
    if (ok)
        m_xferProgress = 1.0;
    m_xferKnown = m_xferKnown || ok;
    m_xferActive = false;
    m_xferStatus = ok ? (detail.isEmpty() ? QStringLiteral("传输完成") : QStringLiteral("传输完成 · %1").arg(detail))
                      : QStringLiteral("传输失败：%1").arg(detail.isEmpty() ? message : detail);
    if (ok)
        appendSystem(QStringLiteral("%1 %2").arg(m_xferTitle, m_xferStatus));
    else
        appendError(QStringLiteral("%1 %2").arg(m_xferTitle, m_xferStatus));
    emit transferChanged();
}

void SerialSession::saveLog(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        appendError(QStringLiteral("保存失败：%1").arg(path));
        return;
    }
    file.write(m_model.toPlainText().toUtf8());
    file.close();
    appendSystem(QStringLiteral("数据已保存：%1").arg(path));
}

void SerialSession::clearLog()
{
    m_model.clear();
    m_rxRaw.clear();
    m_rxBytes = 0;
    m_txBytes = 0;
    m_prevRx = 0;
    m_prevTx = 0;
    m_rxRate = 0;
    m_txRate = 0;
    emit statsChanged();
}

void SerialSession::onRateTick()
{
    const double rx = static_cast<double>(m_rxBytes - m_prevRx);
    const double tx = static_cast<double>(m_txBytes - m_prevTx);
    m_prevRx = m_rxBytes;
    m_prevTx = m_txBytes;
    if (rx != m_rxRate || tx != m_txRate) {
        m_rxRate = rx;
        m_txRate = tx;
        emit statsChanged();
    }
}

void SerialSession::onSerialError(QSerialPort::SerialPortError error)
{
    if (error == QSerialPort::NoError)
        return;
    if (error == QSerialPort::ResourceError) {
        appendError(QStringLiteral("串口错误：%1").arg(m_port->errorString()));
        closePort();
    }
}

QVariantMap SerialSession::toVariantMap() const
{
    QVariantMap map;
    map.insert(QStringLiteral("portName"), m_portName);
    map.insert(QStringLiteral("baudRate"), m_baudRate);
    map.insert(QStringLiteral("dataBits"), m_dataBits);
    map.insert(QStringLiteral("stopBits"), m_stopBits);
    map.insert(QStringLiteral("parity"), m_parity);
    map.insert(QStringLiteral("flowControl"), m_flowControl);
    map.insert(QStringLiteral("hexDisplay"), m_hexDisplay);
    map.insert(QStringLiteral("showTimestamp"), m_showTimestamp);
    map.insert(QStringLiteral("autoScroll"), m_autoScroll);
    map.insert(QStringLiteral("encoding"), m_encoding);
    map.insert(QStringLiteral("hexSend"), m_hexSend);
    map.insert(QStringLiteral("appendNewline"), m_appendNewline);
    map.insert(QStringLiteral("timedInterval"), m_timedInterval);
    map.insert(QStringLiteral("protocolFormat"), m_protocol.format());
    map.insert(QStringLiteral("headerHex"), m_protocol.headerHex());
    map.insert(QStringLiteral("tailHex"), m_protocol.tailHex());
    map.insert(QStringLiteral("lengthPos"), m_protocol.lengthPos());
    map.insert(QStringLiteral("lengthBytes"), m_protocol.lengthBytes());
    map.insert(QStringLiteral("crcType"), m_protocol.crcType());
    map.insert(QStringLiteral("protocolScriptPath"), m_protocol.scriptPath());
    map.insert(QStringLiteral("plotProtocol"), m_plot.protocol());
    // 标记：旧版本保存的会话没有该键，升级后默认回到 RawData（普通串口助手，不显示波形区）
    map.insert(QStringLiteral("plotProtocolSet"), true);
    map.insert(QStringLiteral("logFilterDir"), m_model.filterDir());
    map.insert(QStringLiteral("highlightRules"), m_model.highlightRules());
    return map;
}

void SerialSession::applyVariantMap(const QVariantMap &map)
{
    setPortName(map.value(QStringLiteral("portName"), m_portName).toString());
    setBaudRate(map.value(QStringLiteral("baudRate"), m_baudRate).toInt());
    setDataBits(map.value(QStringLiteral("dataBits"), m_dataBits).toInt());
    setStopBits(map.value(QStringLiteral("stopBits"), m_stopBits).toInt());
    setParity(map.value(QStringLiteral("parity"), m_parity).toInt());
    setFlowControl(map.value(QStringLiteral("flowControl"), m_flowControl).toInt());
    setHexDisplay(map.value(QStringLiteral("hexDisplay"), m_hexDisplay).toBool());
    setShowTimestamp(map.value(QStringLiteral("showTimestamp"), m_showTimestamp).toBool());
    setAutoScroll(map.value(QStringLiteral("autoScroll"), m_autoScroll).toBool());
    setEncoding(map.value(QStringLiteral("encoding"), m_encoding).toInt());
    setHexSend(map.value(QStringLiteral("hexSend"), m_hexSend).toBool());
    setAppendNewline(map.value(QStringLiteral("appendNewline"), m_appendNewline).toBool());
    setTimedInterval(map.value(QStringLiteral("timedInterval"), m_timedInterval).toInt());

    m_protocol.setFormat(map.value(QStringLiteral("protocolFormat"), 0).toInt());
    m_protocol.setHeaderHex(map.value(QStringLiteral("headerHex"), QStringLiteral("AA 55")).toString());
    m_protocol.setTailHex(map.value(QStringLiteral("tailHex"), QStringLiteral("55 AA")).toString());
    m_protocol.setLengthPos(map.value(QStringLiteral("lengthPos"), 2).toInt());
    m_protocol.setLengthBytes(map.value(QStringLiteral("lengthBytes"), 1).toInt());
    m_protocol.setCrcType(map.value(QStringLiteral("crcType"), 2).toInt());
    m_protocol.setScriptPath(map.value(QStringLiteral("protocolScriptPath"), QString()).toString());
    if (map.value(QStringLiteral("plotProtocolSet"), false).toBool())
        m_plot.setProtocol(map.value(QStringLiteral("plotProtocol"), PlotEngine::RawData).toInt());
    else
        m_plot.setProtocol(PlotEngine::RawData); // 旧会话默认普通串口助手
    m_model.setFilterDir(map.value(QStringLiteral("logFilterDir"), -1).toInt());
    m_model.setHighlightRules(map.value(QStringLiteral("highlightRules")).toList());
}

void SerialSession::loadDemoData()
{
    m_demo = true;
    m_portName = QStringLiteral("COM3");
    emit portNameChanged();
    m_baudRate = 115200;
    m_dataBits = 8;
    m_stopBits = 0;
    m_parity = 0;
    emit configChanged();

    m_model.clear();
    m_rxBytes = 0;
    m_txBytes = 0;

    auto add = [this](int dir, const QString &text) {
        m_model.appendRow(dir, dir == 2 || dir == 3 ? QByteArray() : text.toUtf8(), text);
        if (dir == 0) m_rxBytes += text.toUtf8().size();
        if (dir == 1) m_txBytes += text.toUtf8().size();
    };

    add(2, QStringLiteral("串口已打开：COM3 · CH340 USB-SERIAL · 115200 8N1 · 流控 None"));
    add(1, QStringLiteral("AT+GMR"));
    add(0, QStringLiteral("AT version:2.2.0.0 (Jul 12 2026 10:21:33)"));
    add(0, QStringLiteral("SDK version:v4.4.6"));
    add(0, QStringLiteral("compile time(1234): Aug 20 2026 10:21:33"));
    add(0, QStringLiteral("Bin version:2.4.0(WROOM-32)"));
    add(0, QStringLiteral("OK"));
    add(1, QStringLiteral("AT+CWMODE?"));
    add(0, QStringLiteral("+CWMODE:1"));
    add(0, QStringLiteral("OK"));
    add(2, QStringLiteral("设备已连接，自动滚动已开启 · 编码 UTF-8"));
    add(0, QStringLiteral("AA 55 03 01 00 2C 1F 55 AA"));
    add(2, QStringLiteral("协议解析：帧头 AA 55 · 长度 3 · 数据 01 00 2C · CRC16 0x1F55 校验通过"));
    add(1, QStringLiteral("AT+CWJAP=\"LBView-Lab\",\"12345678\""));
    add(0, QStringLiteral("WIFI CONNECTED"));
    add(0, QStringLiteral("WIFI GOT IP"));
    add(0, QStringLiteral("OK"));
    add(0, QStringLiteral("temperature=26.4C, humidity=51.2%, vbat=3.31V"));
    add(0, QStringLiteral("temperature=26.5C, humidity=51.1%, vbat=3.31V"));
    add(0, QStringLiteral("\x1b[32m[INFO]\x1b[0m \x1b[1;36mSENSOR\x1b[0m \x1b[32mOK\x1b[0m temp=26.5C hum=51.1%"));
    add(0, QStringLiteral("\x1b[33m[WARN]\x1b[0m \x1b[33mUART\033[0m retry 1/3, \x1b[31m[ERROR]\x1b[0m checksum mismatch"));

    // 协议解析演示帧：一条 CRC 正确、一条 CRC 错误
    m_protocol.setFormat(0);
    m_protocol.setHeaderHex(QStringLiteral("AA 55"));
    m_protocol.setTailHex(QStringLiteral("55 AA"));
    m_protocol.setLengthPos(2);
    m_protocol.setLengthBytes(1);
    m_protocol.setCrcType(2);
    m_protocol.clear();
    {
        const QByteArray covered = QByteArray::fromHex("AA550301002C");
        const QByteArray frame = covered + ProtocolParser::computeCrc(covered, 2) + QByteArray::fromHex("55AA");
        m_protocol.feed(frame);

        const QByteArray covered2 = QByteArray::fromHex("AA55020102");
        QByteArray crc2 = ProtocolParser::computeCrc(covered2, 2);
        crc2[0] = static_cast<char>(crc2.at(0) ^ 0xFF);
        const QByteArray bad = covered2 + crc2 + QByteArray::fromHex("55AA");
        m_protocol.feed(bad);
        m_protocol.flush();
    }

    // 数据绘图演示：FireWater 三通道（温度 / 湿度 / 电池电压），按 50Hz 间隔打时间戳
    m_plot.setProtocol(PlotEngine::FireWater);
    {
        for (int i = 0; i < 260; ++i) {
            const double t = i * 0.09;
            const double temp = 25.0 + 2.2 * std::sin(t) + 0.25 * std::sin(t * 4.1);
            const double humi = 52.0 + 7.0 * std::cos(t * 0.8) + 0.6 * std::sin(t * 3.3);
            const double vbat = 3.31 + 0.03 * std::sin(t * 2.0);
            m_plot.addFrameAt(QVector<float>{float(temp), float(humi), float(vbat)}, i * 20.0);
        }
    }

    m_rxRate = 2457;
    m_txRate = 307;
    m_prevRx = m_rxBytes - 2457;
    m_prevTx = m_txBytes - 307;
    emit statsChanged();
    emit isOpenChanged();
}
