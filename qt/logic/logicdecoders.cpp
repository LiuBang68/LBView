#include "logicdecoders.h"

#include <QStringDecoder>
#include <algorithm>
#include <cmath>

namespace {

// 解码器稳定排序序号（与 LogicManager 里解码器的调用顺序保持一致）
constexpr int kOrderUart = 1;
constexpr int kOrderModbus = 2;
constexpr int kOrderCan = 3;
constexpr int kOrderLin = 4;
constexpr int kOrderI2s = 5;
constexpr int kOrderJtag = 6;
constexpr int kOrderSwd = 7;
constexpr int kOrderDmx = 8;
constexpr int kOrderHdlc = 9;
constexpr int kOrderMidi = 10;
constexpr int kOrderSmbus = 11;
constexpr int kOrderOneWire = 12;
constexpr int kOrderI2c = 13;
constexpr int kOrderSpi = 14;

struct UartFrameSpec {
    int dataBits;
    int parity;   // 0 无校验, 1 偶校验, 2 奇校验
    int stopBits; // 1 或 2
};
const UartFrameSpec kUartFrames[] = {
    {8, 0, 1}, {8, 1, 1}, {8, 2, 1}, {8, 0, 2},
    {7, 1, 1}, {7, 2, 1}, {7, 0, 2}, {5, 0, 1}
};
constexpr int kUartFrameCount = int(sizeof(kUartFrames) / sizeof(kUartFrames[0]));
const UartFrameSpec kSpec8N1 = {8, 0, 1};

inline int bitAt(const QByteArray &data, int ch, qint64 idx)
{
    if (idx < 0 || idx >= data.size())
        return 0;
    return (static_cast<quint8>(data.at(int(idx))) >> ch) & 1;
}

QString hexByte(int v, bool with0x)
{
    const QString digits = QStringLiteral("%1").arg(v & 0xFF, 2, 16, QChar('0')).toUpper();
    return (with0x ? QStringLiteral("0x") : QStringLiteral("\\x")) + digits;
}

QString byteText(int v)
{
    if (v >= 0x20 && v <= 0x7E)
        return QString(QChar(v));
    return hexByte(v, true);
}

QString escapeByte(int v)
{
    if (v == 13) return QStringLiteral("\\r");
    if (v == 10) return QStringLiteral("\\n");
    if (v == 9) return QStringLiteral("\\t");
    if (v >= 0x20 && v <= 0x7E) return QString(QChar(v));
    return hexByte(v, false);
}

// CAN 2.0 CRC-15（多项式 0x4599，init 0），按位 MSB 先行计算
quint16 canCrc15(const QVector<int> &bits)
{
    quint16 crc = 0;
    for (int b : bits) {
        const int nxt = (b ^ ((crc >> 14) & 1)) & 1;
        crc = static_cast<quint16>((crc << 1) & 0x7FFF);
        if (nxt)
            crc ^= 0x4599;
    }
    return crc;
}

struct SampledByte {
    int value;
    qint64 start;
    qint64 end; // 停止位中心采样点
};

// 按 8N1 采样 [fromSample, toSample) 之间的所有字节（空闲高、起始位下降沿）
QVector<SampledByte> sampleUart8N1Bytes(const QByteArray &data, int ch, const QVector<quint32> &edges,
                                        double bitSamples, qint64 fromSample, qint64 toSample)
{
    QVector<SampledByte> out;
    if (bitSamples < 2.0)
        return out;
    const qint64 n = toSample >= 0 ? qMin<qint64>(toSample, data.size()) : data.size();
    size_t ei = 0;
    while (ei < edges.size() && qint64(edges.at(ei)) < fromSample)
        ++ei;
    qint64 cursor = fromSample;
    while (ei < edges.size()) {
        const qint64 e = edges.at(ei);
        if (e >= n)
            break;
        if (bitAt(data, ch, e) != 0 || e < cursor) {
            ++ei;
            continue;
        }
        const qint64 mid = qRound64(e + bitSamples * 0.5);
        if (mid >= n || bitAt(data, ch, mid) != 0) {
            ++ei;
            continue;
        }
        int val = 0;
        bool ok = true;
        for (int i = 0; i < 8; ++i) {
            const qint64 si = qRound64(e + bitSamples * (1.5 + i));
            if (si >= n) {
                ok = false;
                break;
            }
            if (bitAt(data, ch, si))
                val |= (1 << i);
        }
        const qint64 stop = qRound64(e + bitSamples * 9.5);
        if (!ok || stop >= n || bitAt(data, ch, stop) != 1) {
            ++ei;
            continue;
        }
        out.append({val, e, stop});
        cursor = stop;
        while (ei < edges.size() && qint64(edges.at(ei)) <= stop)
            ++ei;
    }
    return out;
}

enum class ByteResult { Ok, Invalid, Incomplete };

// 连续模式（UART / Modbus / HDLC / MIDI）单帧采样：Incomplete 表示当前数据还没采到这一帧的末尾
ByteResult sampleUartFrame(const QByteArray &data, int ch, qint64 e, double bitSamples,
                           const UartFrameSpec &spec, qint64 n, int *valueOut, qint64 *lastStopOut)
{
    const int dataBits = spec.dataBits;
    const int parityPos = 1 + dataBits;
    const int stopPos = 1 + dataBits + (spec.parity ? 1 : 0);
    const qint64 mid = qRound64(e + bitSamples * 0.5);
    if (mid >= n)
        return ByteResult::Incomplete;
    if (bitAt(data, ch, mid) != 0)
        return ByteResult::Invalid;
    int val = 0;
    for (int b = 0; b < dataBits; ++b) {
        const qint64 si = qRound64(e + bitSamples * (1.5 + b));
        if (si >= n)
            return ByteResult::Incomplete;
        val |= (bitAt(data, ch, si) << b);
    }
    val &= (1 << dataBits) - 1;
    if (spec.parity) {
        const qint64 pi = qRound64(e + bitSamples * (0.5 + parityPos));
        if (pi >= n)
            return ByteResult::Incomplete;
        int ones = 0;
        for (int b = 0; b < dataBits; ++b)
            ones += (val >> b) & 1;
        const int expected = (spec.parity == 1) ? (ones & 1) : ((ones & 1) ^ 1);
        if (bitAt(data, ch, pi) != expected)
            return ByteResult::Invalid;
    }
    qint64 lastStop = -1;
    for (int s = 0; s < spec.stopBits; ++s) {
        lastStop = qRound64(e + bitSamples * (0.5 + stopPos + s));
        if (lastStop >= n)
            return ByteResult::Incomplete;
        if (bitAt(data, ch, lastStop) != 1)
            return ByteResult::Invalid;
    }
    *valueOut = val;
    *lastStopOut = lastStop;
    return ByteResult::Ok;
}

struct FeedCtx {
    const QByteArray &data;
    const QVector<quint32> *edges;
    const bool *initial;
    const LogicDecodeConfig &cfg;
    qint64 n;
    bool flush;
};

// ===================== UART =====================
struct UartState {
    size_t cursor = 0;
    qint64 lastStop = -1;
    QVector<LogicDecodedItem> pending; // 已收全的原始帧；多字节字符收全前保留在尾部
};

void feedUart(const FeedCtx &c, UartState &st, QVector<LogicDecodedItem> *out)
{
    const int ch = c.cfg.uartChannel;
    const double sr = c.cfg.sampleRate;
    const int baud = c.cfg.uartBaud;
    if (ch < 0 || ch > 7 || baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 2.0)
        return;
    const UartFrameSpec spec = kUartFrames[qBound(0, c.cfg.uartFormatIndex, kUartFrameCount - 1)];
    const int frameBits = 1 + spec.dataBits + (spec.parity ? 1 : 0) + spec.stopBits;
    const auto &edges = c.edges[ch];
    const qint64 n = c.n;

    while (st.cursor < edges.size()) {
        const qint64 e = edges.at(st.cursor);
        if (e <= st.lastStop) {
            ++st.cursor;
            continue;
        }
        if (bitAt(c.data, ch, e) != 0) {
            ++st.cursor;
            continue;
        }
        int val = 0;
        qint64 lastStop = 0;
        const ByteResult r = sampleUartFrame(c.data, ch, e, bitSamples, spec, n, &val, &lastStop);
        if (r == ByteResult::Incomplete) {
            if (!c.flush)
                break; // 帧末尾采样点还没采到：保留游标，等后续数据
            ++st.cursor;
            continue;
        }
        if (r == ByteResult::Invalid) {
            ++st.cursor;
            continue;
        }
        LogicDecodedItem raw;
        raw.protocol = QStringLiteral("UART");
        raw.label = QStringLiteral("D%1").arg(ch);
        raw.channel = ch;
        raw.kind = QStringLiteral("uart");
        raw.startSample = static_cast<quint64>(e);
        raw.endSample = static_cast<quint64>(qRound64(e + bitSamples * frameBits));
        raw.value = val;
        raw.order = kOrderUart;
        st.pending.append(raw);
        st.lastStop = lastStop;
        ++st.cursor;
    }
    if (st.pending.isEmpty())
        return;

    const int encoding = c.cfg.uartEncoding;
    if (encoding == 2) {
        for (LogicDecodedItem &it : st.pending) {
            it.text = hexByte(it.value, true);
            out->append(it);
        }
        st.pending.clear();
        return;
    }

    int i = 0;
    const int sz = st.pending.size();
    while (i < sz) {
        const int b = st.pending.at(i).value;
        int charLen = 1;
        if (encoding == 0) { // UTF-8
            if (b >= 0xF0 && b <= 0xF7) charLen = 4;
            else if (b >= 0xE0 && b <= 0xEF) charLen = 3;
            else if (b >= 0xC0 && b <= 0xDF) charLen = 2;
        } else { // GBK
            if (b >= 0x81 && b <= 0xFE) charLen = 2;
        }
        bool combined = false;
        if (charLen > 1) {
            if (i + charLen > sz) {
                if (!c.flush)
                    break; // 多字节字符尚未收全，整段留待下次
            } else {
                bool adjacent = true;
                const double unit = qMax(1.0, double(st.pending.at(i).endSample - st.pending.at(i).startSample));
                for (int k = 1; k < charLen; ++k) {
                    const double gap = double(st.pending.at(i + k).startSample) - double(st.pending.at(i + k - 1).endSample);
                    if (gap > unit * 1.5) {
                        adjacent = false;
                        break;
                    }
                }
                if (adjacent) {
                    QByteArray bytes;
                    for (int k = 0; k < charLen; ++k)
                        bytes.append(static_cast<char>(st.pending.at(i + k).value));
                    QString decoded;
                    if (encoding == 0) {
                        QStringDecoder dec(QStringConverter::Utf8);
                        decoded = dec(bytes);
                    } else {
                        QStringDecoder dec(QStringConverter::System);
                        decoded = dec(bytes);
                    }
                    if (!decoded.isEmpty() && !decoded.contains(QChar::ReplacementCharacter)) {
                        LogicDecodedItem it = st.pending.at(i);
                        it.endSample = st.pending.at(i + charLen - 1).endSample;
                        it.text = decoded;
                        out->append(it);
                        i += charLen;
                        combined = true;
                    }
                }
            }
        }
        if (!combined) {
            LogicDecodedItem it = st.pending.at(i);
            it.text = escapeByte(it.value);
            out->append(it);
            ++i;
        }
    }
    if (i > 0)
        st.pending.remove(0, i);
}

// ===================== Modbus RTU =====================
struct MbByte {
    quint8 value;
    qint64 start;
    qint64 end;
};
struct ModbusState {
    size_t cursor = 0;
    qint64 lastStop = -1;
    QVector<MbByte> group; // 当前帧（尚未遇到 >=3.5 字符静默）
};

void flushModbusGroup(const QVector<MbByte> &group, int ch, QVector<LogicDecodedItem> *out)
{
    const int len = group.size();
    if (len < 4 || len > 256)
        return;
    QByteArray frame;
    frame.reserve(len);
    for (int i = 0; i < len; ++i)
        frame.append(static_cast<char>(group.at(i).value));
    quint16 crc = 0xFFFF;
    for (int i = 0; i < len - 2; ++i) {
        crc ^= static_cast<quint8>(frame.at(i));
        for (int b = 0; b < 8; ++b)
            crc = (crc & 1) ? static_cast<quint16>((crc >> 1) ^ 0xA001) : static_cast<quint16>(crc >> 1);
    }
    const quint16 rxCrc = static_cast<quint16>(static_cast<quint8>(frame.at(len - 2))
                                               | (static_cast<quint16>(static_cast<quint8>(frame.at(len - 1))) << 8));
    const bool ok = (crc == rxCrc);
    const int addr = static_cast<quint8>(frame.at(0));
    const int func = static_cast<quint8>(frame.at(1));
    auto funcName = [](int f) -> QString {
        switch (f) {
        case 0x01: return QStringLiteral("读线圈");
        case 0x02: return QStringLiteral("读离散输入");
        case 0x03: return QStringLiteral("读保持寄存器");
        case 0x04: return QStringLiteral("读输入寄存器");
        case 0x05: return QStringLiteral("写单个线圈");
        case 0x06: return QStringLiteral("写单个寄存器");
        case 0x0F: return QStringLiteral("写多个线圈");
        case 0x10: return QStringLiteral("写多个寄存器");
        default: return QStringLiteral("功能 0x%1").arg(f, 2, 16, QLatin1Char('0')).toUpper();
        }
    };
    LogicDecodedItem it;
    it.protocol = QStringLiteral("Modbus");
    it.label = QStringLiteral("D%1").arg(ch);
    it.channel = ch;
    it.kind = QStringLiteral("modbus");
    it.startSample = static_cast<quint64>(group.first().start);
    it.endSample = static_cast<quint64>(group.last().end);
    it.value = addr;
    it.valid = ok;
    it.order = kOrderModbus;
    QString text;
    if (func & 0x80) {
        text = QStringLiteral("从站 %1 · 异常响应 功能 0x%2")
                   .arg(hexByte(addr, true))
                   .arg(func & 0x7F, 2, 16, QLatin1Char('0')).toUpper();
        if (len >= 5)
            text += QStringLiteral(" · 异常码 0x%1").arg(static_cast<quint8>(frame.at(2)), 2, 16, QLatin1Char('0')).toUpper();
    } else {
        text = QStringLiteral("从站 %1 · 0x%2 %3 · %4 字节")
                   .arg(hexByte(addr, true))
                   .arg(func, 2, 16, QLatin1Char('0'))
                   .arg(funcName(func))
                   .arg(len);
    }
    text += ok ? QStringLiteral(" · CRC OK") : QStringLiteral(" · CRC 错误");
    it.text = text;
    out->append(it);
}

void feedModbus(const FeedCtx &c, ModbusState &st, QVector<LogicDecodedItem> *out)
{
    const int ch = c.cfg.modbusChannel;
    const double sr = c.cfg.sampleRate;
    const int baud = c.cfg.uartBaud;
    if (ch < 0 || ch > 7 || baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 2.0)
        return;
    const UartFrameSpec spec = kUartFrames[qBound(0, c.cfg.uartFormatIndex, kUartFrameCount - 1)];
    const int frameBits = 1 + spec.dataBits + (spec.parity ? 1 : 0) + spec.stopBits;
    const double gapLimit = 3.5 * frameBits * bitSamples;
    const auto &edges = c.edges[ch];
    const qint64 n = c.n;

    while (st.cursor < edges.size()) {
        const qint64 e = edges.at(st.cursor);
        if (e <= st.lastStop) {
            ++st.cursor;
            continue;
        }
        if (bitAt(c.data, ch, e) != 0) {
            ++st.cursor;
            continue;
        }
        int val = 0;
        qint64 lastStop = 0;
        const ByteResult r = sampleUartFrame(c.data, ch, e, bitSamples, spec, n, &val, &lastStop);
        if (r == ByteResult::Incomplete) {
            if (!c.flush)
                break;
            ++st.cursor;
            continue;
        }
        if (r == ByteResult::Invalid) {
            ++st.cursor;
            continue;
        }
        const MbByte mb{static_cast<quint8>(val & 0xFF), e, qRound64(e + bitSamples * frameBits)};
        if (!st.group.isEmpty() && double(mb.start - st.group.last().end) > gapLimit) {
            flushModbusGroup(st.group, ch, out);
            st.group.clear();
        }
        st.group.append(mb);
        st.lastStop = lastStop;
        ++st.cursor;
    }
    if (c.flush && !st.group.isEmpty()) {
        flushModbusGroup(st.group, ch, out);
        st.group.clear();
    }
}

// ===================== CAN 2.0 =====================
struct CanState {
    size_t cursor = 0;
};

bool canDecodeAt(const QByteArray &data, int ch, qint64 n, double bitSamples, qint64 startSample,
                 QString *text, int *idOut, bool *validOut, qint64 *endSample, bool *truncated)
{
    auto readBit = [&](qint64 rawIdx) -> int {
        const qint64 s = startSample + qRound64(rawIdx * bitSamples + bitSamples * 0.5);
        if (s < 0 || s >= n)
            return -1;
        return bitAt(data, ch, s);
    };
    qint64 rawIdx = 0;
    int same = 0;
    int last = -1;
    auto nextDataBit = [&](int *out) -> bool {
        if (same >= 5) {
            ++rawIdx; // 跳过填充位
            same = 0;
            last = -1;
        }
        const int b = readBit(rawIdx++);
        if (b < 0) {
            *truncated = true;
            return false;
        }
        if (b == last) {
            ++same;
        } else {
            last = b;
            same = 1;
        }
        *out = b;
        return true;
    };

    QVector<int> bits;
    int b = -1;
    if (!nextDataBit(&b) || b != 0)
        return false; // SOF 必须为显性 0
    bits.append(b);
    quint32 id = 0;
    for (int i = 0; i < 11; ++i) {
        if (!nextDataBit(&b))
            return false;
        bits.append(b);
        id = (id << 1) | quint32(b);
    }
    int rtrOrSrr = 0;
    int ide = 0;
    if (!nextDataBit(&rtrOrSrr) || !nextDataBit(&ide))
        return false;
    bits.append(rtrOrSrr);
    bits.append(ide);
    int rtr = 0;
    if (ide == 0) {
        rtr = rtrOrSrr;
    } else {
        for (int i = 0; i < 18; ++i) {
            if (!nextDataBit(&b))
                return false;
            bits.append(b);
            id = (id << 1) | quint32(b);
        }
        if (!nextDataBit(&rtr))
            return false;
        bits.append(rtr);
        if (!nextDataBit(&b))
            return false;
        bits.append(b); // r1
    }
    if (!nextDataBit(&b))
        return false;
    bits.append(b); // r0
    int dlc = 0;
    for (int i = 0; i < 4; ++i) {
        if (!nextDataBit(&b))
            return false;
        bits.append(b);
        dlc = (dlc << 1) | b;
    }
    if (dlc > 8)
        return false;
    const int dataStart = bits.size();
    for (int i = 0; i < dlc * 8; ++i) {
        if (!nextDataBit(&b))
            return false;
        bits.append(b);
    }
    quint16 crcRx = 0;
    for (int i = 0; i < 15; ++i) {
        if (!nextDataBit(&b))
            return false;
        bits.append(b);
        crcRx = static_cast<quint16>((crcRx << 1) | b);
    }
    const QVector<int> crcInput = bits.mid(0, bits.size() - 15);
    const bool crcOk = (canCrc15(crcInput) == crcRx);

    if (same >= 5)
        ++rawIdx; // 最后一个 CRC 位后可能还有填充位
    const int crcDelim = readBit(rawIdx++);
    if (crcDelim < 0) {
        *truncated = true;
        return false;
    }
    const int ackSlot = readBit(rawIdx++);
    if (ackSlot < 0) {
        *truncated = true;
        return false;
    }
    const int ackDelim = readBit(rawIdx++);
    if (ackDelim < 0) {
        *truncated = true;
        return false;
    }
    bool eofOk = true;
    for (int i = 0; i < 7; ++i) {
        const int eofBit = readBit(rawIdx++);
        if (eofBit < 0) {
            *truncated = true;
            return false;
        }
        if (eofBit != 1) {
            eofOk = false;
            break;
        }
    }
    if (crcDelim != 1 || ackDelim != 1 || !eofOk)
        return false;

    QStringList dataHex;
    for (int i = 0; i < dlc; ++i) {
        int v = 0;
        for (int k = 0; k < 8; ++k)
            v = (v << 1) | bits.at(dataStart + i * 8 + k);
        dataHex << QStringLiteral("%1").arg(v, 2, 16, QLatin1Char('0')).toUpper();
    }
    const QString idText = ide
            ? QStringLiteral("0x") + QString::number(quint64(id), 16).toUpper().rightJustified(8, QLatin1Char('0'))
            : QStringLiteral("0x") + QString::number(quint64(id), 16).toUpper().rightJustified(3, QLatin1Char('0'));
    QString t = QStringLiteral("%1 %2")
                    .arg(ide ? QStringLiteral("CAN 扩展帧") : QStringLiteral("CAN 标准帧"), idText);
    if (rtr)
        t += QStringLiteral(" · 远程帧 DLC=%1").arg(dlc);
    else
        t += QStringLiteral(" · %1 字节%2")
                 .arg(dlc)
                 .arg(dlc > 0 ? QStringLiteral(" ") + dataHex.join(QLatin1Char(' ')) : QString());
    t += crcOk ? QStringLiteral(" · CRC OK") : QStringLiteral(" · CRC 错误");
    *text = t;
    *idOut = int(id);
    *validOut = crcOk;
    *endSample = startSample + qRound64(rawIdx * bitSamples + bitSamples * 0.5);
    return true;
}

void feedCan(const FeedCtx &c, CanState &st, QVector<LogicDecodedItem> *out)
{
    const int ch = c.cfg.canChannel;
    const double sr = c.cfg.sampleRate;
    const int baud = c.cfg.canBaud;
    if (ch < 0 || ch > 7 || baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 4.0)
        return;
    const qint64 n = c.n;
    if (n < qint64(bitSamples * 20))
        return;
    const auto &edges = c.edges[ch];
    const QString label = QStringLiteral("D%1").arg(ch);

    while (st.cursor < edges.size()) {
        const qint64 e = edges.at(st.cursor);
        if (bitAt(c.data, ch, e) != 0) {
            ++st.cursor;
            continue;
        }
        const qint64 prevSample = e - qRound64(bitSamples * 0.5);
        if (prevSample < 0) {
            ++st.cursor;
            continue;
        }
        if (bitAt(c.data, ch, prevSample) != 1) {
            ++st.cursor;
            continue;
        }
        QString text;
        int id = 0;
        bool valid = false;
        qint64 endS = e;
        bool truncated = false;
        if (canDecodeAt(c.data, ch, n, bitSamples, e, &text, &id, &valid, &endS, &truncated)) {
            if (!c.flush && endS > n - 1)
                break; // 等样本覆盖到 endS+1，避免 endSample 被当前 n-1 截断而与最终结果不一致
            LogicDecodedItem it;
            it.protocol = QStringLiteral("CAN");
            it.label = label;
            it.channel = ch;
            it.kind = QStringLiteral("can");
            it.startSample = static_cast<quint64>(e);
            it.endSample = static_cast<quint64>(qMin(endS, n - 1));
            it.value = id;
            it.valid = valid;
            it.text = text;
            it.order = kOrderCan;
            out->append(it);
            while (st.cursor < edges.size() && qint64(edges.at(st.cursor)) <= endS)
                ++st.cursor;
        } else if (truncated && !c.flush) {
            break; // 帧还没采全：保留游标下次重试
        } else {
            ++st.cursor;
        }
    }
}

// ===================== LIN =====================
struct LinState {
    size_t pairCursor = 0;
    bool haveOpen = false;
    qint64 openStart = 0;
    qint64 openEnd = 0;
};

void emitLinFrame(const FeedCtx &c, int ch, qint64 brStart, qint64 brEnd, qint64 regionEnd,
                  QVector<LogicDecodedItem> *out)
{
    const double bitSamples = c.cfg.sampleRate / c.cfg.uartBaud;
    const qint64 n = c.n;
    const auto &edges = c.edges[ch];
    struct LinByte {
        int value;
        qint64 start;
        qint64 end;
    };
    QVector<LinByte> bytes;
    size_t ei = 0;
    while (ei < edges.size() && edges.at(ei) < quint32(brEnd))
        ++ei;
    qint64 cursor = brEnd;
    while (ei < edges.size()) {
        const qint64 e = edges.at(ei);
        if (e >= regionEnd)
            break;
        if (bitAt(c.data, ch, e) != 0 || e < cursor) {
            ++ei;
            continue;
        }
        const qint64 mid = qRound64(e + bitSamples * 0.5);
        if (mid >= n || bitAt(c.data, ch, mid) != 0) {
            ++ei;
            continue;
        }
        int val = 0;
        bool ok = true;
        for (int i = 0; i < 8; ++i) {
            const qint64 s = qRound64(e + bitSamples * (1.5 + i));
            if (s >= n) {
                ok = false;
                break;
            }
            if (bitAt(c.data, ch, s))
                val |= (1 << i);
        }
        const qint64 stop = qRound64(e + bitSamples * 9.5);
        if (!ok || stop >= n || bitAt(c.data, ch, stop) != 1) {
            ++ei;
            continue;
        }
        bytes.append({val, e, stop});
        cursor = stop;
        while (ei < edges.size() && edges.at(ei) <= quint32(stop))
            ++ei;
    }
    if (bytes.size() < 4 || bytes.at(0).value != 0x55)
        return; // 需要 Sync 0x55 + PID + 至少 1 数据 + 校验
    const int pid = bytes.at(1).value;
    const int id = pid & 0x3F;
    const int p0 = (pid >> 6) & 1;
    const int p1 = (pid >> 7) & 1;
    const int calcP0 = ((id >> 0) ^ (id >> 1) ^ (id >> 2) ^ (id >> 4)) & 1;
    const int calcP1 = (~((id >> 1) ^ (id >> 3) ^ (id >> 4) ^ (id >> 5))) & 1;
    const bool pidOk = (p0 == calcP0 && p1 == calcP1);
    const int total = bytes.size();
    const int dataCount = total - 3;
    if (dataCount < 1 || dataCount > 8)
        return;
    const int checksum = bytes.at(total - 1).value;
    quint8 sumClassic = 0;
    quint8 sumEnhanced = static_cast<quint8>(pid);
    QStringList dataHex;
    for (int k = 0; k < dataCount; ++k) {
        const int dv = bytes.at(2 + k).value;
        sumClassic = static_cast<quint8>(sumClassic + static_cast<quint8>(dv));
        sumEnhanced = static_cast<quint8>(sumEnhanced + static_cast<quint8>(dv));
        dataHex << QStringLiteral("%1").arg(dv, 2, 16, QLatin1Char('0')).toUpper();
    }
    const int classic = static_cast<quint8>(~sumClassic);
    const int enhanced = static_cast<quint8>(~sumEnhanced);
    const bool classicOk = (classic == checksum);
    const bool enhancedOk = (enhanced == checksum);
    LogicDecodedItem it;
    it.protocol = QStringLiteral("LIN");
    it.label = QStringLiteral("D%1").arg(ch);
    it.channel = ch;
    it.kind = QStringLiteral("lin");
    it.startSample = static_cast<quint64>(brStart);
    it.endSample = static_cast<quint64>(qMin(bytes.at(total - 1).end + qRound64(bitSamples * 0.5), n - 1));
    it.value = id;
    it.valid = pidOk && (classicOk || enhancedOk);
    it.order = kOrderLin;
    QString text = QStringLiteral("ID %1 · 数据 %2 · %3")
                       .arg(QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(2, QLatin1Char('0')),
                            dataHex.join(QLatin1Char(' ')),
                            enhancedOk ? QStringLiteral("校验 OK（增强）")
                                       : (classicOk ? QStringLiteral("校验 OK（经典）")
                                                    : QStringLiteral("校验错误 0x") + QString::number(checksum, 16).toUpper().rightJustified(2, QLatin1Char('0'))));
    if (!pidOk)
        text = QStringLiteral("PID 校验错误 · ") + text;
    it.text = text;
    out->append(it);
}

void feedLin(const FeedCtx &c, LinState &st, QVector<LogicDecodedItem> *out)
{
    const int ch = c.cfg.linChannel;
    const double sr = c.cfg.sampleRate;
    const int baud = c.cfg.uartBaud;
    if (ch < 0 || ch > 7 || baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 4.0)
        return;
    const auto &edges = c.edges[ch];
    const qint64 n = c.n;
    const qint64 guard = qint64(std::ceil(bitSamples * 10.0)) + 2;

    while (st.pairCursor < edges.size()) {
        const qint64 e = edges.at(st.pairCursor);
        if (bitAt(c.data, ch, e) != 0) {
            ++st.pairCursor;
            continue;
        }
        if (st.pairCursor + 1 >= edges.size())
            break;
        const qint64 r = edges.at(st.pairCursor + 1);
        if (bitAt(c.data, ch, r) != 1) {
            st.pairCursor += 2;
            continue;
        }
        if (double(r - e) >= 11.0 * bitSamples) {
            if (st.haveOpen) {
                if (!c.flush && n < e + guard)
                    break; // 上一帧尾部（紧邻下一个 Break）采样点未齐，先不结算
                emitLinFrame(c, ch, st.openStart, st.openEnd, e, out);
            }
            st.haveOpen = true;
            st.openStart = e;
            st.openEnd = r;
        }
        st.pairCursor += 2;
    }
    if (c.flush && st.haveOpen) {
        emitLinFrame(c, ch, st.openStart, st.openEnd, n, out);
        st.haveOpen = false;
    }
}

// ===================== I2S =====================
struct I2sState {
    size_t wsCur = 0;
    size_t bclkCur = 0;
    bool started = false;
    int ws = 0;
    bool haveWord = false;
    bool skippedFirst = false;
    int bitPos = 0;
    quint32 word = 0;
    int wordChannel = 0;
    quint64 wordStart = 0;
};

void feedI2s(const FeedCtx &c, I2sState &st, QVector<LogicDecodedItem> *out)
{
    const int wsCh = c.cfg.i2sWs;
    const int bclkCh = c.cfg.i2sBclk;
    const int sdCh = c.cfg.i2sSd;
    const int wordBits = c.cfg.i2sWordIndex == 0 ? 16 : (c.cfg.i2sWordIndex == 1 ? 24 : 32);
    const bool leftJustified = (c.cfg.i2sFormatIndex == 1);
    if (!st.started) {
        st.ws = c.initial[wsCh] ? 1 : 0;
        st.started = true;
    }
    const auto &wsE = c.edges[wsCh];
    const auto &clkE = c.edges[bclkCh];
    const QString label = QStringLiteral("D%1").arg(sdCh);
    while (true) {
        while (st.bclkCur < clkE.size() && bitAt(c.data, bclkCh, qint64(clkE.at(st.bclkCur))) != 1)
            ++st.bclkCur; // 仅 BCLK 上升沿产生事件
        const bool haveWs = st.wsCur < wsE.size();
        const bool haveClk = st.bclkCur < clkE.size();
        if (!haveWs && !haveClk)
            break;
        bool takeWs;
        if (!haveClk)
            takeWs = true;
        else if (!haveWs)
            takeWs = false;
        else
            takeWs = wsE.at(st.wsCur) <= clkE.at(st.bclkCur); // 同一采样点 WS 先于 BCLK
        if (takeWs) {
            const quint64 idx = wsE.at(st.wsCur++);
            st.ws = bitAt(c.data, wsCh, qint64(idx));
            st.wordChannel = st.ws;
            st.word = 0;
            st.bitPos = 0;
            st.haveWord = true;
            st.skippedFirst = false;
            st.wordStart = idx;
            continue;
        }
        const quint64 idx = clkE.at(st.bclkCur++);
        if (!st.haveWord)
            continue;
        if (!leftJustified && !st.skippedFirst) {
            st.skippedFirst = true; // 标准 I2S：WS 变化后第一个时钟位为上一字 LSB，跳过
            continue;
        }
        const int bit = sdCh >= 0 ? bitAt(c.data, sdCh, qint64(idx)) : 0;
        st.word = (st.word << 1) | quint32(bit);
        ++st.bitPos;
        if (st.bitPos >= wordBits) {
            const quint32 mask = (wordBits >= 32) ? 0xFFFFFFFFu : ((1u << wordBits) - 1u);
            const quint32 w = st.word & mask;
            qint32 signedVal = 0;
            if (wordBits >= 32) {
                signedVal = static_cast<qint32>(w);
            } else if (w & (1u << (wordBits - 1))) {
                signedVal = static_cast<qint32>(w | ~mask);
            } else {
                signedVal = static_cast<qint32>(w);
            }
            const int hexDigits = wordBits / 4;
            LogicDecodedItem it;
            it.protocol = QStringLiteral("I2S");
            it.label = label;
            it.channel = sdCh;
            it.kind = QStringLiteral("i2s");
            it.startSample = st.wordStart;
            it.endSample = idx;
            it.value = signedVal;
            it.valid = true;
            it.order = kOrderI2s;
            it.text = QStringLiteral("%1 0x%2 (%3)")
                          .arg(st.wordChannel ? QStringLiteral("R") : QStringLiteral("L"),
                               QString::number(w, 16).toUpper().rightJustified(hexDigits, QLatin1Char('0')))
                          .arg(signedVal);
            out->append(it);
            st.haveWord = false;
        }
    }
}

// ===================== JTAG =====================
struct JtagState {
    size_t cursor = 0;
    int state = 0; // Test-Logic-Reset
    int bitCount = 0;
    quint64 tdiVal = 0;
    quint64 tdoVal = 0;
    quint64 startSample = 0;
    bool shifting = false;
};

int jtagNextState(int s, int tms)
{
    switch (s) {
    case 0: return tms ? 0 : 1;      // TLR
    case 1: return tms ? 2 : 1;      // RTI
    case 2: return tms ? 9 : 3;      // Select-DR
    case 3: return tms ? 5 : 4;      // Capture-DR
    case 4: return tms ? 5 : 4;      // Shift-DR
    case 5: return tms ? 8 : 6;      // Exit1-DR
    case 6: return tms ? 7 : 6;      // Pause-DR
    case 7: return tms ? 8 : 4;      // Exit2-DR
    case 8: return tms ? 2 : 1;      // Update-DR
    case 9: return tms ? 0 : 10;     // Select-IR
    case 10: return tms ? 12 : 11;   // Capture-IR
    case 11: return tms ? 12 : 11;   // Shift-IR
    case 12: return tms ? 15 : 13;   // Exit1-IR
    case 13: return tms ? 14 : 13;   // Pause-IR
    case 14: return tms ? 15 : 11;   // Exit2-IR
    default: return tms ? 2 : 1;     // Update-IR
    }
}

void feedJtag(const FeedCtx &c, JtagState &st, QVector<LogicDecodedItem> *out)
{
    const int tckCh = c.cfg.jtagTck;
    const int tmsCh = c.cfg.jtagTms;
    const int tdiCh = c.cfg.jtagTdi;
    const int tdoCh = c.cfg.jtagTdo;
    const auto &edges = c.edges[tckCh];
    const QString label = QStringLiteral("D%1").arg(tckCh);
    while (st.cursor < edges.size()) {
        const quint32 e = edges.at(st.cursor++);
        if (bitAt(c.data, tckCh, qint64(e)) != 1)
            continue; // 仅在 TCK 上升沿采样
        const int tms = bitAt(c.data, tmsCh, qint64(e));
        if (st.state == 4 || st.state == 11) {
            if (!st.shifting) {
                st.shifting = true;
                st.bitCount = 0;
                st.tdiVal = 0;
                st.tdoVal = 0;
                st.startSample = e;
            }
            const int tdi = tdiCh >= 0 ? bitAt(c.data, tdiCh, qint64(e)) : 0;
            const int tdo = tdoCh >= 0 ? bitAt(c.data, tdoCh, qint64(e)) : 0;
            if (st.bitCount < 64) {
                st.tdiVal |= (quint64(tdi) << st.bitCount);
                st.tdoVal |= (quint64(tdo) << st.bitCount);
            }
            ++st.bitCount;
            const int next = jtagNextState(st.state, tms);
            if (next != 4 && next != 11) {
                LogicDecodedItem it;
                it.protocol = QStringLiteral("JTAG");
                it.label = label;
                it.channel = tckCh;
                it.kind = QStringLiteral("jtag");
                it.startSample = st.startSample;
                it.endSample = e;
                it.valid = true;
                it.order = kOrderJtag;
                const QString tdiHex = QStringLiteral("0x") + QString::number(st.tdiVal, 16).toUpper();
                if (st.state == 11) {
                    it.value = int(st.tdiVal & 0xFFFF);
                    it.text = QStringLiteral("IR 0x%1 (%2 位)")
                                  .arg(QString::number(st.tdiVal, 16).toUpper(), QString::number(st.bitCount));
                } else {
                    it.value = int(st.tdiVal & 0xFFFF);
                    it.text = QStringLiteral("DR TDI=%1 TDO=%2 (%3 位)")
                                  .arg(tdiHex,
                                       QStringLiteral("0x") + QString::number(st.tdoVal, 16).toUpper(),
                                       QString::number(st.bitCount));
                }
                out->append(it);
                st.shifting = false;
            }
            st.state = next;
            continue;
        }
        const int next = jtagNextState(st.state, tms);
        if ((next == 4 || next == 11) && st.state != next)
            st.shifting = false;
        st.state = next;
    }
}

// ===================== SWD =====================
struct SwdState {
    size_t clkCur = 0;
    QVector<int> bits;      // 尚未解析的时钟采样位
    QVector<quint32> times; // 与 bits 对应的采样点
};

void feedSwd(const FeedCtx &c, SwdState &st, QVector<LogicDecodedItem> *out)
{
    const int clkCh = c.cfg.swdClk;
    const int ioCh = c.cfg.swdIo;
    const auto &edges = c.edges[clkCh];
    while (st.clkCur < edges.size()) {
        const quint32 e = edges.at(st.clkCur++);
        if (bitAt(c.data, clkCh, qint64(e)) != 1)
            continue;
        st.bits.append(bitAt(c.data, ioCh, qint64(e)));
        st.times.append(e);
    }
    const QString label = QStringLiteral("D%1").arg(ioCh);
    int p = 0;
    const int total = st.bits.size();
    while (p + 8 <= total) {
        if (st.bits.at(p) == 1 && st.bits.at(p + 6) == 0 && st.bits.at(p + 7) == 1) {
            const int apndp = st.bits.at(p + 1);
            const int rnw = st.bits.at(p + 2);
            const int a2 = st.bits.at(p + 3);
            const int a3 = st.bits.at(p + 4);
            const int parity = st.bits.at(p + 5);
            if ((apndp ^ rnw ^ a2 ^ a3) == parity) {
                const quint64 startSample = st.times.at(p);
                int j = p + 8 + 1; // 跳过 8 位请求 + 1 位 turnaround
                if (j + 3 > total)
                    break; // ACK 位未到齐：保留 p
                const int ack = st.bits.at(j) | (st.bits.at(j + 1) << 1) | (st.bits.at(j + 2) << 2);
                j += 3;
                QString ackText = QStringLiteral("无应答");
                if (ack == 1) ackText = QStringLiteral("OK");
                else if (ack == 2) ackText = QStringLiteral("WAIT");
                else if (ack == 4) ackText = QStringLiteral("FAULT");
                quint32 dataVal = 0;
                bool hasData = false;
                if (ack == 1) {
                    const int jData = j + (rnw ? 1 : 0);
                    if (jData + 33 > total && !c.flush)
                        break; // 数据位未到齐：等后续时钟
                    if (rnw)
                        ++j; // 读操作数据前有 1 位 turnaround
                    if (j + 33 <= total) {
                        dataVal = 0;
                        int ones = 0;
                        for (int k = 0; k < 32; ++k) {
                            const int b = st.bits.at(j + k);
                            dataVal |= (quint32(b) << k);
                            ones += b;
                        }
                        const int parBit = st.bits.at(j + 32);
                        hasData = ((ones + parBit) % 2) == 0;
                        j += 33;
                        if (!rnw)
                            ++j; // 写操作数据后 turnaround
                    }
                }
                LogicDecodedItem it;
                it.protocol = QStringLiteral("SWD");
                it.label = label;
                it.channel = ioCh;
                it.kind = QStringLiteral("swd");
                it.startSample = startSample;
                it.endSample = (j - 1 < total && j > 0) ? st.times.at(j - 1) : startSample;
                it.valid = (ack == 1);
                it.value = int(dataVal & 0xFFFF);
                it.order = kOrderSwd;
                QString text = QStringLiteral("SWD %1 %2 A[3:2]=%3 · %4")
                                   .arg(rnw ? QStringLiteral("读") : QStringLiteral("写"),
                                        apndp ? QStringLiteral("AP") : QStringLiteral("DP"),
                                        QString::number((a3 << 1) | a2))
                                   .arg(ackText);
                if (ack == 1 && hasData)
                    text += QStringLiteral(" · 0x") + QString::number(dataVal, 16).toUpper().rightJustified(8, QLatin1Char('0'));
                it.text = text;
                out->append(it);
                p = j;
                continue;
            }
        }
        ++p;
    }
    if (p > 0) {
        st.bits.remove(0, p);
        st.times.remove(0, p);
    }
}

// ===================== DMX512 =====================
struct DmxState {
    size_t pairCursor = 0;
    bool haveOpen = false;
    qint64 openStart = 0;
    qint64 openEnd = 0;
};

void emitDmxFrame(const FeedCtx &c, int ch, qint64 brStart, qint64 brEnd, qint64 regionEnd,
                  QVector<LogicDecodedItem> *out)
{
    const double bitSamples = c.cfg.sampleRate / 250000.0; // DMX512 固定 250 kbps
    const auto &edges = c.edges[ch];
    const QVector<SampledByte> bytes = sampleUart8N1Bytes(c.data, ch, edges, bitSamples, brEnd, regionEnd);
    if (bytes.isEmpty())
        return;
    const QString label = QStringLiteral("D%1").arg(ch);
    const int startCode = bytes.at(0).value;
    QStringList slotTexts;
    const int slotCount = bytes.size() - 1;
    for (int i = 1; i < bytes.size() && slotTexts.size() < 8; ++i)
        slotTexts << QStringLiteral("%1").arg(bytes.at(i).value, 2, 16, QLatin1Char('0')).toUpper();
    LogicDecodedItem it;
    it.protocol = QStringLiteral("DMX512");
    it.label = label;
    it.channel = ch;
    it.kind = QStringLiteral("dmx");
    it.startSample = static_cast<quint64>(brStart);
    it.endSample = static_cast<quint64>(bytes.last().end);
    it.value = startCode;
    it.valid = true;
    it.order = kOrderDmx;
    it.text = QStringLiteral("起始码 0x%1 · %2 槽%3")
                  .arg(QString::number(startCode, 16).toUpper().rightJustified(2, QLatin1Char('0')))
                  .arg(slotCount)
                  .arg(slotCount > 0 ? QStringLiteral(": ") + slotTexts.join(QLatin1Char(' ')) + (slotCount > 8 ? QStringLiteral(" …") : QString())
                                     : QString());
    out->append(it);
}

void feedDmx(const FeedCtx &c, DmxState &st, QVector<LogicDecodedItem> *out)
{
    const int ch = c.cfg.dmxChannel;
    const double sr = c.cfg.sampleRate;
    if (ch < 0 || ch > 7)
        return;
    const double bitSamples = sr / 250000.0;
    if (bitSamples < 4.0)
        return;
    const double usPerSample = 1e6 / sr;
    const auto &edges = c.edges[ch];
    while (st.pairCursor < edges.size()) {
        const qint64 e = edges.at(st.pairCursor);
        if (bitAt(c.data, ch, e) != 0) {
            ++st.pairCursor;
            continue;
        }
        if (st.pairCursor + 1 >= edges.size())
            break;
        const qint64 r = edges.at(st.pairCursor + 1);
        if (bitAt(c.data, ch, r) == 1 && double(r - e) * usPerSample >= 80.0) {
            if (st.haveOpen)
                emitDmxFrame(c, ch, st.openStart, st.openEnd, e, out);
            st.haveOpen = true;
            st.openStart = e;
            st.openEnd = r;
        }
        st.pairCursor += 2;
    }
    if (c.flush && st.haveOpen) {
        emitDmxFrame(c, ch, st.openStart, st.openEnd, c.n, out);
        st.haveOpen = false;
    }
}

// ===================== HDLC / PPP =====================
struct HdlcState {
    size_t cursor = 0;
    qint64 minSample = 0; // 已接受字节的停止位中心：早于它的边沿不再作为起始位
    bool inFrame = false;
    bool escape = false;
    QVector<quint8> frame;
    qint64 frameStart = 0;
    qint64 frameEnd = 0;
};

void hdlcFlushFrame(HdlcState &st, int ch, QVector<LogicDecodedItem> *out)
{
    if (st.frame.size() < 2) {
        st.frame.clear();
        st.inFrame = false;
        st.escape = false;
        return;
    }
    auto crc16 = [](const QVector<quint8> &data) {
        quint16 crc = 0xFFFF;
        for (quint8 byte : data) {
            crc ^= byte;
            for (int k = 0; k < 8; ++k)
                crc = (crc & 1) ? quint16((crc >> 1) ^ 0x8408) : quint16(crc >> 1);
        }
        return crc;
    };
    const bool fcsOk = (crc16(st.frame) == 0xF0B8);
    LogicDecodedItem it;
    it.protocol = QStringLiteral("HDLC/PPP");
    it.label = QStringLiteral("D%1").arg(ch);
    it.channel = ch;
    it.kind = QStringLiteral("hdlc");
    it.startSample = static_cast<quint64>(st.frameStart);
    it.endSample = static_cast<quint64>(st.frameEnd);
    it.valid = fcsOk;
    it.order = kOrderHdlc;
    QString text;
    if (st.frame.size() >= 4 && st.frame.at(0) == 0xFF && st.frame.at(1) == 0x03) {
        const int proto = (int(st.frame.at(2)) << 8) | st.frame.at(3);
        QString name;
        switch (proto) {
        case 0x0021: name = QStringLiteral("IPv4"); break;
        case 0x0057: name = QStringLiteral("IPv6"); break;
        case 0xC021: name = QStringLiteral("LCP"); break;
        case 0x8021: name = QStringLiteral("IPCP"); break;
        case 0xC023: name = QStringLiteral("PAP"); break;
        case 0xC223: name = QStringLiteral("CHAP"); break;
        default: break;
        }
        text = QStringLiteral("PPP 协议 0x%1%2 · %3 字节")
                   .arg(QString::number(proto, 16).toUpper().rightJustified(4, QLatin1Char('0')))
                   .arg(name.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(name))
                   .arg(st.frame.size());
    } else {
        text = QStringLiteral("HDLC 地址 0x%1 控制 0x%2 · %3 字节")
                   .arg(QString::number(st.frame.at(0), 16).toUpper().rightJustified(2, QLatin1Char('0')))
                   .arg(QString::number(st.frame.at(1), 16).toUpper().rightJustified(2, QLatin1Char('0')))
                   .arg(st.frame.size());
    }
    text += fcsOk ? QStringLiteral(" · FCS OK") : QStringLiteral(" · FCS 错误");
    it.text = text;
    out->append(it);
    st.frame.clear();
    st.inFrame = false;
    st.escape = false;
}

void feedHdlc(const FeedCtx &c, HdlcState &st, QVector<LogicDecodedItem> *out)
{
    const int ch = c.cfg.hdlcChannel;
    const double sr = c.cfg.sampleRate;
    const int baud = c.cfg.uartBaud;
    if (ch < 0 || ch > 7 || baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 2.0)
        return;
    const auto &edges = c.edges[ch];
    const qint64 n = c.n;
    while (st.cursor < edges.size()) {
        const qint64 e = edges.at(st.cursor);
        if (bitAt(c.data, ch, e) != 0 || e < st.minSample) {
            ++st.cursor;
            continue;
        }
        int val = 0;
        qint64 lastStop = 0;
        const ByteResult r = sampleUartFrame(c.data, ch, e, bitSamples, kSpec8N1, n, &val, &lastStop);
        if (r == ByteResult::Incomplete) {
            if (!c.flush)
                break;
            ++st.cursor;
            continue;
        }
        if (r == ByteResult::Invalid) {
            ++st.cursor;
            continue;
        }
        st.minSample = lastStop;
        ++st.cursor;
        const quint8 v = static_cast<quint8>(val & 0xFF);
        const qint64 bStart = e;
        const qint64 bEnd = qRound64(e + bitSamples * 9.5);
        if (v == 0x7E) {
            if (st.inFrame)
                hdlcFlushFrame(st, ch, out);
            st.inFrame = true;
            st.escape = false;
            st.frame.clear();
            st.frameStart = bStart;
            continue;
        }
        if (!st.inFrame)
            continue;
        if (st.escape) {
            st.frame.append(static_cast<quint8>(v ^ 0x20));
            st.escape = false;
            st.frameEnd = bEnd;
            continue;
        }
        if (v == 0x7D) {
            st.escape = true;
            continue;
        }
        st.frame.append(v);
        st.frameEnd = bEnd;
    }
    if (c.flush && st.inFrame) {
        const bool hadEscape = st.escape;
        st.escape = false;
        if (!hadEscape)
            hdlcFlushFrame(st, ch, out);
        st.inFrame = false;
        st.frame.clear();
        st.escape = false;
    }
}

// ===================== MIDI =====================
struct MidiState {
    size_t cursor = 0;
    qint64 minSample = 0; // 已接受字节的停止位中心：早于它的边沿不再作为起始位
    int status = 0;
    QVector<int> data;
    qint64 msgStart = 0;
    int sysexLen = 0;
};

int midiDataLen(int st)
{
    const int hi = st & 0xF0;
    if (hi == 0xC0 || hi == 0xD0) return 1;
    if (hi >= 0x80 && hi <= 0xE0) return 2;
    if (st == 0xF1 || st == 0xF3) return 1;
    if (st == 0xF2) return 2;
    return 0;
}

void feedMidi(const FeedCtx &c, MidiState &st, QVector<LogicDecodedItem> *out)
{
    const int ch = c.cfg.midiChannel;
    const double sr = c.cfg.sampleRate;
    if (ch < 0 || ch > 7)
        return;
    const double bitSamples = sr / 31250.0; // MIDI 固定 31250 bps 8N1
    if (bitSamples < 2.0)
        return;
    const auto &edges = c.edges[ch];
    const qint64 n = c.n;
    const QString label = QStringLiteral("D%1").arg(ch);
    auto emitMsg = [&](int statusVal, const QVector<int> &d, qint64 start, qint64 end) {
        if (d.size() < midiDataLen(statusVal))
            return;
        const int chn = (statusVal & 0x0F) + 1;
        QString text;
        switch (statusVal & 0xF0) {
        case 0x80: text = QStringLiteral("Note Off ch%1 音 %2 力度 %3").arg(chn).arg(d.at(0)).arg(d.at(1)); break;
        case 0x90:
            if (d.at(1) == 0)
                text = QStringLiteral("Note Off ch%1 音 %2").arg(chn).arg(d.at(0));
            else
                text = QStringLiteral("Note On ch%1 音 %2 力度 %3").arg(chn).arg(d.at(0)).arg(d.at(1));
            break;
        case 0xA0: text = QStringLiteral("Poly Aftertouch ch%1 音 %2 值 %3").arg(chn).arg(d.at(0)).arg(d.at(1)); break;
        case 0xB0: text = QStringLiteral("CC ch%1 控制器 %2 = %3").arg(chn).arg(d.at(0)).arg(d.at(1)); break;
        case 0xC0: text = QStringLiteral("Program Change ch%1 音色 %2").arg(chn).arg(d.at(0)); break;
        case 0xD0: text = QStringLiteral("Channel Pressure ch%1 值 %2").arg(chn).arg(d.at(0)); break;
        case 0xE0: text = QStringLiteral("Pitch Bend ch%1 值 %2").arg(chn).arg(d.at(0) | (d.at(1) << 7)); break;
        default: break;
        }
        if (text.isEmpty())
            return;
        LogicDecodedItem it;
        it.protocol = QStringLiteral("MIDI");
        it.label = label;
        it.channel = ch;
        it.kind = QStringLiteral("midi");
        it.startSample = static_cast<quint64>(start);
        it.endSample = static_cast<quint64>(end);
        it.value = statusVal;
        it.valid = true;
        it.order = kOrderMidi;
        it.text = text;
        out->append(it);
    };

    while (st.cursor < edges.size()) {
        const qint64 e = edges.at(st.cursor);
        if (bitAt(c.data, ch, e) != 0 || e < st.minSample) {
            ++st.cursor;
            continue;
        }
        int val = 0;
        qint64 lastStop = 0;
        const ByteResult r = sampleUartFrame(c.data, ch, e, bitSamples, kSpec8N1, n, &val, &lastStop);
        if (r == ByteResult::Incomplete) {
            if (!c.flush)
                break;
            ++st.cursor;
            continue;
        }
        if (r == ByteResult::Invalid) {
            ++st.cursor;
            continue;
        }
        st.minSample = lastStop;
        ++st.cursor;
        const int b = val & 0xFF;
        if (b & 0x80) {
            if (b >= 0xF8) { // 实时消息可插入任意位置
                LogicDecodedItem it;
                it.protocol = QStringLiteral("MIDI");
                it.label = label;
                it.channel = ch;
                it.kind = QStringLiteral("midi");
                it.startSample = static_cast<quint64>(e);
                it.endSample = static_cast<quint64>(lastStop);
                it.valid = true;
                it.order = kOrderMidi;
                it.text = QStringLiteral("实时消息 0x%1")
                              .arg(QString::number(b, 16).toUpper().rightJustified(2, QLatin1Char('0')));
                out->append(it);
                continue;
            }
            if (st.status == 0xF0 && b == 0xF7) {
                LogicDecodedItem it;
                it.protocol = QStringLiteral("MIDI");
                it.label = label;
                it.channel = ch;
                it.kind = QStringLiteral("midi");
                it.startSample = static_cast<quint64>(st.msgStart);
                it.endSample = static_cast<quint64>(lastStop);
                it.valid = true;
                it.order = kOrderMidi;
                it.text = QStringLiteral("SysEx · %1 字节").arg(st.sysexLen);
                out->append(it);
            }
            st.status = b;
            st.data.clear();
            st.msgStart = e;
            st.sysexLen = 0;
            if (midiDataLen(st.status) == 0 && st.status != 0xF0 && st.status != 0xF7 && st.status < 0xF8) {
                LogicDecodedItem it;
                it.protocol = QStringLiteral("MIDI");
                it.label = label;
                it.channel = ch;
                it.kind = QStringLiteral("midi");
                it.startSample = static_cast<quint64>(e);
                it.endSample = static_cast<quint64>(lastStop);
                it.valid = true;
                it.order = kOrderMidi;
                it.text = QStringLiteral("系统消息 0x%1")
                              .arg(QString::number(st.status, 16).toUpper().rightJustified(2, QLatin1Char('0')));
                out->append(it);
            }
            continue;
        }
        if (st.status == 0 || st.status >= 0xF8)
            continue;
        if (st.status == 0xF0) {
            ++st.sysexLen;
            continue;
        }
        st.data.append(b);
        const int need = midiDataLen(st.status);
        if (need > 0 && st.data.size() >= need) {
            emitMsg(st.status, st.data, st.msgStart, lastStop);
            st.data.clear();
        }
    }
}

// ===================== SMBus =====================
struct SmbByte {
    int value;
    bool ack;
};
struct SmbusState {
    size_t sdaCur = 0;
    size_t sclCur = 0;
    bool started = false;
    int sda = 0;
    int scl = 0;
    bool inTransaction = false;
    int bitCount = 0;
    int curByte = 0;
    quint64 startSample = 0;
    QVector<SmbByte> bytes;
};

void feedSmbus(const FeedCtx &c, SmbusState &st, QVector<LogicDecodedItem> *out)
{
    const int sdaCh = c.cfg.smbusSda;
    const int sclCh = c.cfg.smbusScl;
    if (!st.started) {
        st.sda = c.initial[sdaCh] ? 1 : 0;
        st.scl = c.initial[sclCh] ? 1 : 0;
        st.started = true;
    }
    const auto &sdaE = c.edges[sdaCh];
    const auto &sclE = c.edges[sclCh];
    const QString label = QStringLiteral("D%1").arg(sdaCh);
    while (st.sdaCur < sdaE.size() || st.sclCur < sclE.size()) {
        bool takeScl;
        if (st.sclCur >= sclE.size())
            takeScl = false;
        else if (st.sdaCur >= sdaE.size())
            takeScl = true;
        else
            takeScl = sclE.at(st.sclCur) <= sdaE.at(st.sdaCur);
        quint64 idx;
        int type;
        int state;
        if (takeScl) {
            idx = sclE.at(st.sclCur++);
            type = 1;
            state = bitAt(c.data, sclCh, qint64(idx));
            st.scl = state;
        } else {
            idx = sdaE.at(st.sdaCur++);
            type = 0;
            state = bitAt(c.data, sdaCh, qint64(idx));
            st.sda = state;
        }
        if (type == 0 && state == 0 && st.scl == 1) {
            st.inTransaction = true;
            st.bitCount = 0;
            st.curByte = 0;
            st.bytes.clear();
            st.startSample = idx;
        } else if (type == 0 && state == 1 && st.scl == 1) {
            if (st.inTransaction) {
                st.inTransaction = false;
                if (!st.bytes.isEmpty()) {
                    const int addrByte = st.bytes.at(0).value;
                    const int addr7 = addrByte >> 1;
                    const bool isRead = (addrByte & 1) != 0;
                    QVector<quint8> payload;
                    for (int k = 1; k < st.bytes.size(); ++k)
                        payload.append(quint8(st.bytes.at(k).value));
                    bool pecOk = false;
                    if (payload.size() >= 1) {
                        quint8 crc = 0;
                        auto feed = [&](quint8 v) {
                            crc ^= v;
                            for (int i = 0; i < 8; ++i)
                                crc = (crc & 0x80) ? quint8((crc << 1) ^ 0x07) : quint8(crc << 1);
                        };
                        feed(quint8(addrByte));
                        for (int k = 0; k + 1 < payload.size(); ++k)
                            feed(payload.at(k));
                        if (payload.size() >= 2 && crc == payload.last()) {
                            pecOk = true;
                            payload.removeLast();
                        }
                    }
                    QStringList dataHex;
                    for (quint8 v : payload)
                        dataHex << QStringLiteral("%1").arg(v, 2, 16, QLatin1Char('0')).toUpper();
                    LogicDecodedItem it;
                    it.protocol = QStringLiteral("SMBus");
                    it.label = label;
                    it.channel = sdaCh;
                    it.kind = QStringLiteral("smbus");
                    it.startSample = st.startSample;
                    it.endSample = idx;
                    it.value = addr7;
                    it.valid = true;
                    it.order = kOrderSmbus;
                    it.text = QStringLiteral("%1 0x%2 · %3 字节%4 · %5")
                                  .arg(isRead ? QStringLiteral("读") : QStringLiteral("写"),
                                       QString::number(addr7, 16).toUpper().rightJustified(2, QLatin1Char('0')))
                                  .arg(payload.size())
                                  .arg(payload.isEmpty() ? QString() : QStringLiteral(" ") + dataHex.join(QLatin1Char(' ')),
                                       pecOk ? QStringLiteral("PEC OK") : QStringLiteral("无 PEC"));
                    out->append(it);
                }
                st.bytes.clear();
            }
        } else if (type == 1 && state == 1 && st.inTransaction) {
            if (st.bitCount < 8) {
                st.curByte = (st.curByte << 1) | st.sda;
                ++st.bitCount;
            } else {
                st.bytes.append({st.curByte, st.sda == 0});
                st.bitCount = 0;
                st.curByte = 0;
            }
        }
    }
}

// ===================== 1-Wire =====================
struct OneWireState {
    size_t cursor = 0;
    int bitCount = 0;
    int curByte = 0;
    quint64 byteStart = 0;
    bool expectPresence = false;
    quint64 resetEnd = 0;
};

void feedOneWire(const FeedCtx &c, OneWireState &st, QVector<LogicDecodedItem> *out)
{
    const int ch = c.cfg.oneWireChannel;
    const double sr = c.cfg.sampleRate;
    if (ch < 0 || ch > 7 || sr < 100000.0)
        return; // 采样率不足以分辨 1-Wire 时隙
    const double usPerSample = 1e6 / sr;
    const auto &edges = c.edges[ch];
    if (edges.isEmpty())
        return;
    const QString label = QStringLiteral("D%1").arg(ch);
    while (st.cursor < edges.size()) {
        const quint64 e0 = edges.at(st.cursor);
        if (bitAt(c.data, ch, qint64(e0)) != 0) {
            ++st.cursor;
            continue; // 只从下降沿开始看一个低电平脉冲
        }
        if (st.cursor + 1 >= edges.size())
            break;
        const quint64 e1 = edges.at(st.cursor + 1);
        if (bitAt(c.data, ch, qint64(e1)) == 0) {
            ++st.cursor;
            continue;
        }
        st.cursor += 2; // 跳过配对上升沿
        const double lowUs = double(e1 - e0) * usPerSample;
        if (lowUs >= 300.0) {
            // Reset 脉冲：结束当前字节，等待从机的 Presence 脉冲
            st.bitCount = 0;
            st.curByte = 0;
            LogicDecodedItem it;
            it.protocol = QStringLiteral("1-Wire");
            it.label = label;
            it.channel = ch;
            it.kind = QStringLiteral("reset");
            it.startSample = e0;
            it.endSample = e1;
            it.text = QStringLiteral("R");
            it.order = kOrderOneWire;
            out->append(it);
            st.expectPresence = true;
            st.resetEnd = e1;
            continue;
        }
        if (st.expectPresence) {
            st.expectPresence = false;
            const double gapUs = double(e0 - st.resetEnd) * usPerSample;
            if (gapUs <= 120.0 && lowUs >= 30.0) {
                LogicDecodedItem it;
                it.protocol = QStringLiteral("1-Wire");
                it.label = label;
                it.channel = ch;
                it.kind = QStringLiteral("presence");
                it.startSample = e0;
                it.endSample = e1;
                it.text = QStringLiteral("P");
                it.order = kOrderOneWire;
                out->append(it);
                continue;
            }
        }
        // 数据时隙：标准速率下低电平 ≥30 µs 为 0，否则为 1（LSB 先行）
        const int bit = (lowUs >= 30.0) ? 0 : 1;
        if (st.bitCount == 0)
            st.byteStart = e0;
        st.curByte |= (bit << st.bitCount);
        ++st.bitCount;
        if (st.bitCount == 8) {
            LogicDecodedItem it;
            it.protocol = QStringLiteral("1-Wire");
            it.label = label;
            it.channel = ch;
            it.kind = QStringLiteral("data");
            it.value = st.curByte;
            it.startSample = st.byteStart;
            it.endSample = e1;
            it.text = hexByte(st.curByte, true);
            it.order = kOrderOneWire;
            out->append(it);
            st.bitCount = 0;
            st.curByte = 0;
        }
    }
}

// ===================== I2C =====================
struct I2cState {
    size_t sdaCur = 0;
    size_t sclCur = 0;
    bool started = false;
    int sda = 0;
    int scl = 0;
    bool inTransaction = false;
    int bitCount = 0;
    int curByte = 0;
    quint64 startByteSample = 0;
};

void feedI2c(const FeedCtx &c, I2cState &st, QVector<LogicDecodedItem> *out)
{
    const int sdaCh = c.cfg.i2cSda;
    const int sclCh = c.cfg.i2cScl;
    if (!st.started) {
        st.sda = c.initial[sdaCh] ? 1 : 0;
        st.scl = c.initial[sclCh] ? 1 : 0;
        st.started = true;
    }
    const auto &sdaE = c.edges[sdaCh];
    const auto &sclE = c.edges[sclCh];
    const QString label = QStringLiteral("D%1").arg(sdaCh);
    while (st.sdaCur < sdaE.size() || st.sclCur < sclE.size()) {
        bool takeScl;
        if (st.sclCur >= sclE.size())
            takeScl = false;
        else if (st.sdaCur >= sdaE.size())
            takeScl = true;
        else
            takeScl = sclE.at(st.sclCur) <= sdaE.at(st.sdaCur); // 同一采样点：SCL 边沿先于 SDA 变化
        quint64 idx;
        int type;
        int state;
        if (takeScl) {
            idx = sclE.at(st.sclCur++);
            type = 1;
            state = bitAt(c.data, sclCh, qint64(idx));
            st.scl = state;
        } else {
            idx = sdaE.at(st.sdaCur++);
            type = 0;
            state = bitAt(c.data, sdaCh, qint64(idx));
            st.sda = state;
        }
        if (type == 0 && state == 0 && st.scl == 1) {
            st.inTransaction = true;
            st.bitCount = 0;
            st.curByte = 0;
            LogicDecodedItem it;
            it.protocol = QStringLiteral("I2C");
            it.label = label;
            it.channel = sdaCh;
            it.kind = QStringLiteral("start");
            it.startSample = idx > 10 ? idx - 10 : 0;
            it.endSample = idx + 10;
            it.text = QStringLiteral("S");
            it.order = kOrderI2c;
            out->append(it);
        } else if (type == 0 && state == 1 && st.scl == 1) {
            if (st.inTransaction) {
                st.inTransaction = false;
                LogicDecodedItem it;
                it.protocol = QStringLiteral("I2C");
                it.label = label;
                it.channel = sdaCh;
                it.kind = QStringLiteral("stop");
                it.startSample = idx > 10 ? idx - 10 : 0;
                it.endSample = idx + 10;
                it.text = QStringLiteral("P");
                it.order = kOrderI2c;
                out->append(it);
            }
        } else if (type == 1 && state == 1 && st.inTransaction) {
            if (st.bitCount == 0)
                st.startByteSample = idx;
            if (st.bitCount < 8) {
                st.curByte = (st.curByte << 1) | st.sda;
                ++st.bitCount;
            } else {
                const bool ack = (st.sda == 0);
                LogicDecodedItem it;
                it.protocol = QStringLiteral("I2C");
                it.label = label;
                it.channel = sdaCh;
                it.kind = QStringLiteral("data");
                it.value = st.curByte;
                it.startSample = st.startByteSample;
                it.endSample = idx;
                it.text = hexByte(st.curByte, true) + (ack ? QStringLiteral(" (A)") : QStringLiteral(" (N)"));
                it.order = kOrderI2c;
                out->append(it);
                st.bitCount = 0;
                st.curByte = 0;
            }
        }
    }
}

// ===================== SPI =====================
struct SpiState {
    size_t csCur = 0;
    size_t clkCur = 0;
    bool started = false;
    int cs = 0;
    int bitCount = 0;
    int mosiByte = 0;
    int misoByte = 0;
    quint64 startByteSample = 0;
};

void feedSpi(const FeedCtx &c, SpiState &st, QVector<LogicDecodedItem> *out)
{
    const int clkCh = c.cfg.spiClk;
    const int mosiCh = c.cfg.spiMosi;
    const int misoCh = c.cfg.spiMiso;
    const int csCh = c.cfg.spiCs;
    const QVector<quint32> emptyEdges;
    const auto &csE = csCh >= 0 ? c.edges[csCh] : emptyEdges;
    const auto &clkE = c.edges[clkCh];
    if (!st.started) {
        st.cs = csCh >= 0 ? (c.initial[csCh] ? 1 : 0) : 0;
        st.started = true;
    }
    const int spiMode = qBound(0, c.cfg.spiMode, 3);
    const int cpol = (spiMode >> 1) & 1;
    const int cpha = spiMode & 1;
    const int sampleClkLevel = (cpha == 0) ? (1 - cpol) : cpol;
    const int overlay = mosiCh >= 0 ? mosiCh : (misoCh >= 0 ? misoCh : clkCh);
    const QString label = QStringLiteral("D%1").arg(overlay);
    while (st.csCur < csE.size() || st.clkCur < clkE.size()) {
        bool takeCs;
        if (st.csCur >= csE.size())
            takeCs = false;
        else if (st.clkCur >= clkE.size())
            takeCs = true;
        else
            takeCs = csE.at(st.csCur) <= clkE.at(st.clkCur); // 同点时 CS 先处理
        if (takeCs) {
            const quint64 idx = csE.at(st.csCur++);
            st.cs = bitAt(c.data, csCh, qint64(idx));
            if (st.cs == 1)
                st.bitCount = 0;
        } else {
            const quint64 idx = clkE.at(st.clkCur++);
            const int clk = bitAt(c.data, clkCh, qint64(idx));
            if (st.cs == 0 && clk == sampleClkLevel) {
                if (st.bitCount == 0)
                    st.startByteSample = idx;
                const int mosi = mosiCh >= 0 ? bitAt(c.data, mosiCh, qint64(idx)) : 0;
                const int miso = misoCh >= 0 ? bitAt(c.data, misoCh, qint64(idx)) : 0;
                st.mosiByte = (st.mosiByte << 1) | mosi;
                st.misoByte = (st.misoByte << 1) | miso;
                ++st.bitCount;
                if (st.bitCount == 8) {
                    LogicDecodedItem it;
                    it.protocol = QStringLiteral("SPI");
                    it.label = label;
                    it.channel = overlay;
                    it.kind = QStringLiteral("data");
                    it.value = st.mosiByte;
                    it.startSample = st.startByteSample;
                    it.endSample = idx;
                    it.text = QStringLiteral("M:%1 S:%2").arg(byteText(st.mosiByte), byteText(st.misoByte));
                    it.order = kOrderSpi;
                    out->append(it);
                    st.bitCount = 0;
                    st.mosiByte = 0;
                    st.misoByte = 0;
                }
            }
        }
    }
}

} // namespace

struct LogicDecodeEngine::Impl {
    LogicDecodeConfig cfg;
    bool hasCfg = false;
    qint64 dataSize = 0;

    UartState uart;
    ModbusState modbus;
    CanState can;
    LinState lin;
    I2sState i2s;
    JtagState jtag;
    SwdState swd;
    DmxState dmx;
    HdlcState hdlc;
    MidiState midi;
    SmbusState smbus;
    OneWireState oneWire;
    I2cState i2c;
    SpiState spi;

    void resetAll()
    {
        uart = UartState();
        modbus = ModbusState();
        can = CanState();
        lin = LinState();
        i2s = I2sState();
        jtag = JtagState();
        swd = SwdState();
        dmx = DmxState();
        hdlc = HdlcState();
        midi = MidiState();
        smbus = SmbusState();
        oneWire = OneWireState();
        i2c = I2cState();
        spi = SpiState();
        hasCfg = false;
        dataSize = 0;
    }

    void feed(const QByteArray &data, const QVector<quint32> *edges, const bool *initial,
              const LogicDecodeConfig &newCfg, bool flush, QVector<LogicDecodedItem> *out)
    {
        if (!hasCfg || newCfg != cfg || data.size() < dataSize) {
            resetAll();
            cfg = newCfg;
            hasCfg = true;
        }
        dataSize = data.size();
        FeedCtx c{data, edges, initial, cfg, data.size(), flush};
        if (cfg.uartChannel >= 0 && cfg.uartChannel <= 7)
            feedUart(c, uart, out);
        if (cfg.modbusChannel >= 0 && cfg.modbusChannel <= 7)
            feedModbus(c, modbus, out);
        if (cfg.canChannel >= 0 && cfg.canChannel <= 7)
            feedCan(c, can, out);
        if (cfg.linChannel >= 0 && cfg.linChannel <= 7)
            feedLin(c, lin, out);
        if (cfg.i2sWs >= 0 && cfg.i2sBclk >= 0 && cfg.i2sSd >= 0
                && cfg.i2sWs != cfg.i2sBclk && cfg.i2sBclk != cfg.i2sSd && cfg.i2sWs != cfg.i2sSd)
            feedI2s(c, i2s, out);
        if (cfg.jtagTck >= 0 && cfg.jtagTms >= 0)
            feedJtag(c, jtag, out);
        if (cfg.swdClk >= 0 && cfg.swdIo >= 0 && cfg.swdClk != cfg.swdIo)
            feedSwd(c, swd, out);
        if (cfg.dmxChannel >= 0 && cfg.dmxChannel <= 7)
            feedDmx(c, dmx, out);
        if (cfg.hdlcChannel >= 0 && cfg.hdlcChannel <= 7)
            feedHdlc(c, hdlc, out);
        if (cfg.midiChannel >= 0 && cfg.midiChannel <= 7)
            feedMidi(c, midi, out);
        if (cfg.smbusSda >= 0 && cfg.smbusScl >= 0 && cfg.smbusSda != cfg.smbusScl)
            feedSmbus(c, smbus, out);
        if (cfg.oneWireChannel >= 0 && cfg.oneWireChannel <= 7)
            feedOneWire(c, oneWire, out);
        if (cfg.i2cSda >= 0 && cfg.i2cScl >= 0 && cfg.i2cSda != cfg.i2cScl)
            feedI2c(c, i2c, out);
        if (cfg.spiClk >= 0 && (cfg.spiMosi >= 0 || cfg.spiMiso >= 0))
            feedSpi(c, spi, out);
    }
};

bool LogicDecodeConfig::operator==(const LogicDecodeConfig &o) const
{
    return sampleRate == o.sampleRate
        && uartChannel == o.uartChannel && uartBaud == o.uartBaud
        && uartEncoding == o.uartEncoding && uartFormatIndex == o.uartFormatIndex
        && modbusChannel == o.modbusChannel
        && canChannel == o.canChannel && canBaud == o.canBaud
        && linChannel == o.linChannel
        && i2sWs == o.i2sWs && i2sBclk == o.i2sBclk && i2sSd == o.i2sSd
        && i2sWordIndex == o.i2sWordIndex && i2sFormatIndex == o.i2sFormatIndex
        && jtagTck == o.jtagTck && jtagTms == o.jtagTms && jtagTdi == o.jtagTdi && jtagTdo == o.jtagTdo
        && swdClk == o.swdClk && swdIo == o.swdIo
        && dmxChannel == o.dmxChannel
        && hdlcChannel == o.hdlcChannel
        && midiChannel == o.midiChannel
        && smbusSda == o.smbusSda && smbusScl == o.smbusScl
        && oneWireChannel == o.oneWireChannel
        && i2cSda == o.i2cSda && i2cScl == o.i2cScl
        && spiClk == o.spiClk && spiMosi == o.spiMosi && spiMiso == o.spiMiso
        && spiCs == o.spiCs && spiMode == o.spiMode;
}

LogicDecodeEngine::LogicDecodeEngine()
    : d(new Impl)
{
}

LogicDecodeEngine::~LogicDecodeEngine() = default;

void LogicDecodeEngine::reset()
{
    d->resetAll();
}

void LogicDecodeEngine::feed(const QByteArray &data, const QVector<quint32> *edges, const bool *initial,
                             const LogicDecodeConfig &cfg, bool flush, QVector<LogicDecodedItem> *out)
{
    d->feed(data, edges, initial, cfg, flush, out);
}
