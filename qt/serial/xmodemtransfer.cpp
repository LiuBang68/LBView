#include "xmodemtransfer.h"

namespace {

constexpr quint8 kSoh = 0x01;
constexpr quint8 kStx = 0x02;
constexpr quint8 kEot = 0x04;
constexpr quint8 kAck = 0x06;
constexpr quint8 kNak = 0x15;
constexpr quint8 kCan = 0x18;
constexpr quint8 kCrcRequest = 0x43; // 'C'

constexpr int kMaxRetries = 10;
constexpr int kMaxStartTicks = 70;
constexpr int kMaxReceivePrompts = 80;

} // namespace

XmodemTransfer::XmodemTransfer(QObject *parent)
    : QObject(parent)
{
}

QByteArray XmodemTransfer::crc16Xmodem(const QByteArray &data)
{
    quint16 crc = 0;
    for (const char c : data) {
        crc ^= static_cast<quint16>(static_cast<quint8>(c)) << 8;
        for (int i = 0; i < 8; ++i)
            crc = (crc & 0x8000) ? static_cast<quint16>((crc << 1) ^ 0x1021) : static_cast<quint16>(crc << 1);
    }
    QByteArray out;
    out.append(static_cast<char>((crc >> 8) & 0xFF));
    out.append(static_cast<char>(crc & 0xFF));
    return out;
}

QByteArray XmodemTransfer::makePacket(int blockNumber, const QByteArray &payload, bool useCrc)
{
    const int blockSize = payload.size();
    QByteArray pkt;
    pkt.reserve(3 + blockSize + 2);
    pkt.append(static_cast<char>(blockSize > 128 ? kStx : kSoh));
    const quint8 blk = static_cast<quint8>(blockNumber & 0xFF);
    pkt.append(static_cast<char>(blk));
    pkt.append(static_cast<char>(static_cast<quint8>(~blk)));
    pkt.append(payload);
    if (useCrc) {
        pkt.append(crc16Xmodem(payload));
    } else {
        quint8 sum = 0;
        for (const char c : payload)
            sum = static_cast<quint8>(sum + static_cast<quint8>(c));
        pkt.append(static_cast<char>(sum));
    }
    return pkt;
}

void XmodemTransfer::reset()
{
    m_state = Idle;
    m_error.clear();
    m_idleTicks = 0;
    m_retries = 0;
    m_canCount = 0;
    m_transferred = 0;
    m_total = 0;
    m_sendData.clear();
    m_fileName.clear();
    m_blocks.clear();
    m_blockIndex = 0;
    m_waitingStart = false;
    m_waitingAck = false;
    m_waitingEotAck = false;
    m_useCrc = true;
    m_pktBuf.clear();
    m_recvData.clear();
    m_recvName.clear();
    m_expectHeader = false;
    m_expectedBlock = 1;
    m_promptNow = false;
}

void XmodemTransfer::buildSendBlocks()
{
    m_blocks.clear();
    if (m_protocol == Ymodem) {
        // 头块：文件名\0大小 0 0\0，固定 128 字节
        QByteArray name = m_fileName.toUtf8();
        const int slash = qMax(name.lastIndexOf('/'), name.lastIndexOf('\\'));
        if (slash >= 0)
            name = name.mid(slash + 1);
        if (name.isEmpty())
            name = QByteArrayLiteral("file.bin");
        if (name.size() > 100)
            name = name.left(100);
        QByteArray hdr = name + '\0' + QByteArray::number(static_cast<qint64>(m_sendData.size())) + QByteArrayLiteral(" 0 0") + '\0';
        hdr.truncate(128);
        while (hdr.size() < 128)
            hdr.append('\0');
        Block b;
        b.number = 0;
        b.header = true;
        b.payload = hdr;
        b.dataBytes = 0;
        m_blocks.append(b);
    }

    const int chunk = (m_protocol == Ymodem) ? 1024 : 128;
    int pos = 0;
    while (pos < m_sendData.size()) {
        Block b;
        b.number = (m_protocol == Ymodem) ? (m_blocks.size() & 0xFF) : ((m_blocks.size() + 1) & 0xFF);
        b.dataBytes = qMin(chunk, int(m_sendData.size() - pos));
        b.payload = m_sendData.mid(pos, b.dataBytes);
        while (b.payload.size() < chunk)
            b.payload.append(static_cast<char>(0x1A));
        if (m_blocks.isEmpty() && m_protocol == Xmodem && b.number != 1)
            b.number = 1;
        m_blocks.append(b);
        pos += b.dataBytes;
    }
}

void XmodemTransfer::startSend(const QByteArray &data, const QString &fileName, Protocol protocol)
{
    reset();
    m_direction = Send;
    m_protocol = protocol;
    m_sendData = data;
    m_fileName = fileName;
    m_total = data.size();
    m_transferred = 0;
    m_useCrc = true;
    buildSendBlocks();
    m_waitingStart = true;
    m_waitingAck = false;
    m_waitingEotAck = false;
    m_blockIndex = 0;
    m_state = Active;
    emitProgress();
}

void XmodemTransfer::startReceive(Protocol protocol)
{
    reset();
    m_direction = Receive;
    m_protocol = protocol;
    m_expectHeader = (protocol == Ymodem);
    m_expectedBlock = 1;
    m_promptNow = true;
    m_state = Active;
    emitProgress();
}

void XmodemTransfer::emitProgress()
{
    emit progressChanged(m_transferred, m_total);
}

void XmodemTransfer::fail(const QString &message)
{
    m_error = message;
    m_state = Failed;
    emit finished(false, message);
}

void XmodemTransfer::finishOk(const QString &message)
{
    m_state = Done;
    emit finished(true, message);
}

void XmodemTransfer::sendCurrentBlock(QByteArray *out)
{
    if (!out || m_blockIndex < 0 || m_blockIndex >= m_blocks.size())
        return;
    const Block &b = m_blocks.at(m_blockIndex);
    const bool useCrc = (m_protocol == Ymodem) ? true : m_useCrc;
    *out += makePacket(b.number, b.payload, useCrc);
    m_waitingStart = false;
    m_waitingAck = true;
    m_waitingEotAck = false;
}

void XmodemTransfer::sendEot(QByteArray *out)
{
    if (!out)
        return;
    *out += static_cast<char>(kEot);
    m_waitingAck = false;
    m_waitingEotAck = true;
}

void XmodemTransfer::onDataAcked(QByteArray *out)
{
    if (m_blockIndex < 0 || m_blockIndex >= m_blocks.size())
        return;
    const Block &b = m_blocks.at(m_blockIndex);
    if (!b.header) {
        m_transferred += b.dataBytes;
        emitProgress();
    }
    ++m_blockIndex;
    if (m_blockIndex >= m_blocks.size()) {
        sendEot(out);
    } else {
        sendCurrentBlock(out);
    }
}

void XmodemTransfer::handleSendFeed(quint8 c, QByteArray *out)
{
    if (m_waitingStart) {
        if (c == kCan) {
            if (++m_canCount >= 2)
                fail(QStringLiteral("接收方取消传输"));
            return;
        }
        m_canCount = 0;
        if (m_protocol == Ymodem) {
            if (c == kCrcRequest) {
                m_waitingStart = false;
                m_retries = 0;
                sendCurrentBlock(out);
            }
        } else {
            if (c == kCrcRequest) {
                m_useCrc = true;
                m_waitingStart = false;
                m_retries = 0;
                sendCurrentBlock(out);
            } else if (c == kNak) {
                m_useCrc = false;
                m_waitingStart = false;
                m_retries = 0;
                sendCurrentBlock(out);
            }
        }
        return;
    }

    if (c == kCan) {
        if (++m_canCount >= 2)
            fail(QStringLiteral("接收方取消传输"));
        return;
    }
    m_canCount = 0;

    if (m_waitingAck) {
        if (c == kAck) {
            m_retries = 0;
            onDataAcked(out);
        } else if (c == kNak) {
            if (++m_retries > kMaxRetries) {
                fail(QStringLiteral("对方拒绝，重传次数过多"));
                return;
            }
            sendCurrentBlock(out);
        }
        // 其它字节（例如 YMODEM 头块 ACK 之后的 'C'）忽略
        return;
    }

    if (m_waitingEotAck) {
        if (c == kAck) {
            if (m_protocol == Ymodem) {
                // YMODEM 批结束：发送全零空头块，不等待应答
                *out += makePacket(0, QByteArray(128, '\0'), true);
            }
            finishOk(QStringLiteral("传输完成"));
        } else if (c == kNak) {
            if (++m_retries > kMaxRetries) {
                fail(QStringLiteral("结束应答超时"));
                return;
            }
            sendEot(out);
        }
    }
}

void XmodemTransfer::handleReceiveFeed(QByteArray *out)
{
    while (m_state == Active && !m_pktBuf.isEmpty()) {
        const quint8 first = static_cast<quint8>(m_pktBuf.at(0));
        if (first == kEot) {
            m_pktBuf.remove(0, 1);
            *out += static_cast<char>(kAck);
            if (m_protocol == Ymodem && m_total > 0 && m_recvData.size() > m_total)
                m_recvData.truncate(static_cast<int>(m_total));
            m_transferred = m_recvData.size();
            emitProgress();
            finishOk(QStringLiteral("传输完成"));
            return;
        }
        if (first == kSoh || first == kStx) {
            const int dataLen = (first == kSoh) ? 128 : 1024;
            const int pktLen = 1 + 2 + dataLen + 2;
            if (m_pktBuf.size() < pktLen)
                return;
            const QByteArray pkt = m_pktBuf.left(pktLen);
            m_pktBuf.remove(0, pktLen);
            const quint8 blk = static_cast<quint8>(pkt.at(1));
            const quint8 inv = static_cast<quint8>(pkt.at(2));
            const QByteArray payload = pkt.mid(3, dataLen);
            const QByteArray crcGot = pkt.mid(3 + dataLen, 2);
            const bool ok = (static_cast<quint8>(blk + inv) == 0xFF) && (crc16Xmodem(payload) == crcGot);
            if (!ok) {
                *out += static_cast<char>(kNak);
                if (++m_retries > 20) {
                    fail(QStringLiteral("校验失败次数过多"));
                    return;
                }
                continue;
            }
            m_retries = 0;
            processReceivePacket(payload, blk, out);
            continue;
        }
        if (first == kCan) {
            m_pktBuf.remove(0, 1);
            if (++m_canCount >= 2) {
                fail(QStringLiteral("发送方取消传输"));
                return;
            }
            continue;
        }
        // 其它字节视为噪声（例如握手前残留的日志数据）丢弃
        m_canCount = 0;
        m_pktBuf.remove(0, 1);
    }
}

void XmodemTransfer::processReceivePacket(const QByteArray &payload, int blockNumber, QByteArray *out)
{
    if (m_protocol == Ymodem && m_expectHeader) {
        if (blockNumber != 0) {
            *out += static_cast<char>(kNak);
            return;
        }
        if (payload.isEmpty() || payload.at(0) == '\0') {
            // 空头块：批传输结束
            *out += static_cast<char>(kAck);
            if (m_total > 0 && m_recvData.size() > m_total)
                m_recvData.truncate(static_cast<int>(m_total));
            m_transferred = m_recvData.size();
            emitProgress();
            finishOk(QStringLiteral("传输完成"));
            return;
        }
        const int nul = payload.indexOf('\0');
        const QByteArray nameBytes = (nul >= 0) ? payload.left(nul) : payload;
        m_recvName = QString::fromUtf8(nameBytes);
        QByteArray rest = (nul >= 0) ? payload.mid(nul + 1) : QByteArray();
        const int end = rest.indexOf('\0');
        if (end >= 0)
            rest = rest.left(end);
        const QList<QByteArray> parts = rest.simplified().split(' ');
        bool okNum = false;
        const qint64 sz = parts.isEmpty() ? 0 : parts.first().toLongLong(&okNum);
        m_total = (okNum && sz > 0) ? sz : 0;
        m_expectHeader = false;
        m_expectedBlock = 1;
        m_transferred = 0;
        *out += static_cast<char>(kAck);
        *out += static_cast<char>(kCrcRequest);
        emitProgress();
        return;
    }

    const int expected = m_expectedBlock & 0xFF;
    if (blockNumber == expected) {
        m_recvData += payload;
        m_expectedBlock = (m_expectedBlock + 1) & 0xFF;
        m_transferred = m_recvData.size();
        *out += static_cast<char>(kAck);
        emitProgress();
    } else if (blockNumber == ((expected - 1) & 0xFF)) {
        // 重复块（ACK 丢失）：只补发 ACK，不追加数据
        *out += static_cast<char>(kAck);
    } else {
        *out += static_cast<char>(kNak);
    }
}

void XmodemTransfer::feed(const QByteArray &in, QByteArray *out)
{
    if (!out || in.isEmpty() || m_state != Active)
        return;
    m_idleTicks = 0;
    if (m_direction == Send) {
        for (const char ch : in) {
            if (m_state != Active)
                break;
            handleSendFeed(static_cast<quint8>(ch), out);
        }
    } else {
        m_pktBuf += in;
        handleReceiveFeed(out);
    }
}

QByteArray XmodemTransfer::pollTimeout()
{
    QByteArray out;
    if (m_state != Active)
        return out;

    if (m_direction == Send) {
        if (m_waitingStart) {
            if (++m_idleTicks >= kMaxStartTicks)
                fail(QStringLiteral("等待接收方请求超时"));
            return out;
        }
        if (m_waitingAck) {
            if (++m_idleTicks >= 2) {
                m_idleTicks = 0;
                if (++m_retries > kMaxRetries) {
                    fail(QStringLiteral("应答超时，重传次数过多"));
                    return out;
                }
                sendCurrentBlock(&out);
            }
            return out;
        }
        if (m_waitingEotAck) {
            if (++m_idleTicks >= 2) {
                m_idleTicks = 0;
                if (++m_retries > kMaxRetries) {
                    fail(QStringLiteral("结束应答超时"));
                    return out;
                }
                sendEot(&out);
            }
        }
        return out;
    }

    // 接收端：空闲时发 'C' 发起握手或催促重发
    if (m_promptNow) {
        m_promptNow = false;
        m_idleTicks = 0;
        out += static_cast<char>(kCrcRequest);
        return out;
    }
    if (++m_idleTicks >= 2) {
        m_idleTicks = 0;
        if (++m_retries > kMaxReceivePrompts) {
            fail(QStringLiteral("等待发送方超时"));
            return out;
        }
        m_pktBuf.clear();
        out += static_cast<char>(kCrcRequest);
    }
    return out;
}
