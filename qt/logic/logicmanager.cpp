#include "logicmanager.h"
#include "fx2lafwusb.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStringDecoder>
#include <QTextStream>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

const QVector<double> kSampleRates = {
    24000000, 16000000, 12000000, 8000000, 4000000, 2000000,
    1000000, 500000, 200000, 100000, 50000, 20000
};
const QStringList kRateConfigs = {
    QStringLiteral("24m"), QStringLiteral("16m"), QStringLiteral("12m"), QStringLiteral("8m"),
    QStringLiteral("4m"), QStringLiteral("2m"), QStringLiteral("1m"), QStringLiteral("500k"),
    QStringLiteral("200k"), QStringLiteral("100k"), QStringLiteral("50k"), QStringLiteral("20k")
};
const QStringList kRateLabels = {
    QStringLiteral("24 MHz"), QStringLiteral("16 MHz"), QStringLiteral("12 MHz"), QStringLiteral("8 MHz"),
    QStringLiteral("4 MHz"), QStringLiteral("2 MHz"), QStringLiteral("1 MHz"), QStringLiteral("500 kHz"),
    QStringLiteral("200 kHz"), QStringLiteral("100 kHz"), QStringLiteral("50 kHz"), QStringLiteral("20 kHz")
};
const QVector<int> kCaptureTimesMs = {10, 50, 100, 200, 500, 1000, 2000, 5000};
const QStringList kCaptureTimeLabels = {
    QStringLiteral("10 ms"), QStringLiteral("50 ms"), QStringLiteral("100 ms"), QStringLiteral("200 ms"),
    QStringLiteral("500 ms"), QStringLiteral("1 s"), QStringLiteral("2 s"), QStringLiteral("5 s")
};
const QVector<int> kBauds = {9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600};
const QStringList kBaudLabels = {
    QStringLiteral("9600"), QStringLiteral("19200"), QStringLiteral("38400"), QStringLiteral("57600"),
    QStringLiteral("115200"), QStringLiteral("230400"), QStringLiteral("460800"), QStringLiteral("921600")
};
// UART 帧格式：数据位 + 校验（N/E/O）+ 停止位
struct UartFrameSpec {
    const char *label;
    int dataBits;
    int parity;   // 0 无校验, 1 偶校验, 2 奇校验
    int stopBits; // 1 或 2
};
const UartFrameSpec kUartFrames[] = {
    {"8N1", 8, 0, 1}, {"8E1", 8, 1, 1}, {"8O1", 8, 2, 1}, {"8N2", 8, 0, 2},
    {"7E1", 7, 1, 1}, {"7O1", 7, 2, 1}, {"7N2", 7, 0, 2}, {"5N1", 5, 0, 1}
};
constexpr int kUartFrameCount = int(sizeof(kUartFrames) / sizeof(kUartFrames[0]));
QStringList uartFrameLabels()
{
    QStringList list;
    for (int i = 0; i < kUartFrameCount; ++i)
        list << QString::fromLatin1(kUartFrames[i].label);
    return list;
}

const QVector<int> kCanBauds = {125000, 250000, 500000, 1000000};
const QStringList kCanBaudLabels = {
    QStringLiteral("125 kbps"), QStringLiteral("250 kbps"),
    QStringLiteral("500 kbps"), QStringLiteral("1 Mbps")
};
const QVector<int> kTriggerPrePercents = {0, 25, 50, 75};
const QStringList kTriggerPreLabels = {
    QStringLiteral("0%（触发后采集）"), QStringLiteral("25% 预触发"),
    QStringLiteral("50% 预触发"), QStringLiteral("75% 预触发")
};
const QStringList kI2sWordLabels = {QStringLiteral("16 位"), QStringLiteral("24 位"), QStringLiteral("32 位")};
const QStringList kI2sFormatLabels = {QStringLiteral("标准 I2S（Philips）"), QStringLiteral("左对齐（Left-Justified）")};
const QStringList kSpiModeLabels = {
    QStringLiteral("模式 0（CPOL=0, CPHA=0）"), QStringLiteral("模式 1（CPOL=0, CPHA=1）"),
    QStringLiteral("模式 2（CPOL=1, CPHA=0）"), QStringLiteral("模式 3（CPOL=1, CPHA=1）")
};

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

// 位填充：连续 5 个相同位后插入一个相反位
QVector<int> canStuffBits(const QVector<int> &bits)
{
    QVector<int> out;
    int same = 0;
    int last = -1;
    for (int b : bits) {
        if (b == last)
            ++same;
        else {
            last = b;
            same = 1;
        }
        out.append(b);
        if (same == 5) {
            out.append(b ^ 1);
            same = 0;
            last = -1;
        }
    }
    return out;
}

constexpr int kMaxContinuousSamples = 64 * 1024 * 1024;
constexpr int kMaxDecodedRows = 4000;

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

QByteArray stripTrailer(QByteArray buf)
{
    static const QByteArray kTrailer("FRAME-END\nFRAME-BEGIN\n");
    if (buf.endsWith(kTrailer))
        buf.chop(kTrailer.size());
    else if (buf.endsWith("FRAME-END\n"))
        buf.chop(10);
    else if (buf.endsWith("FRAME-BEGIN\n"))
        buf.chop(12);
    return buf;
}

// 把 n 个采样字节追加到各通道跳变表（prev 为紧邻前一个样本；base 为这段采样在整段数据中的起始下标）
// 8 字节一组用 64 位字比较一次得出所有跳变位，再用 ctz 只遍历真正发生跳变的通道
inline void appendEdgesForSamples(const quint8 *p, int n, quint32 base, quint8 prev, QVector<quint32> edges[8])
{
    int i = 0;
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    while (i + 8 <= n) {
        quint64 cur;
        memcpy(&cur, p + i, sizeof(cur));
        // 每个字节与前一个字节异或：高 7 字节来自 cur << 8，最低字节来自 prev
        quint64 diff = cur ^ ((cur << 8) | quint64(prev));
        while (diff) {
            const int bit = __builtin_ctzll(diff);
            edges[bit & 7].append(base + quint32(i) + quint32(bit >> 3));
            diff &= diff - 1;
        }
        prev = p[i + 7];
        i += 8;
    }
#endif
    for (; i < n; ++i) {
        quint8 diff = p[i] ^ prev;
        prev = p[i];
        while (diff) {
            const int bit = __builtin_ctz(diff);
            edges[bit].append(base + quint32(i));
            diff = static_cast<quint8>(diff & (diff - 1));
        }
    }
}

void setLevel(QByteArray &buf, int ch, int from, int to, int level)
{
    from = qMax(0, from);
    to = qMin(buf.size(), to);
    const quint8 mask = static_cast<quint8>(1u << ch);
    for (int i = from; i < to; ++i) {
        const quint8 v = static_cast<quint8>(buf.at(i));
        buf[i] = static_cast<char>(level ? (v | mask) : (v & ~mask));
    }
}

// 按指定帧格式（数据位/校验/停止位）生成 UART 波形
void appendUartBytesFmt(QByteArray &buf, int ch, double sampleRate, int baud, const QByteArray &text,
                        int startSample, int dataBits, int parity, int stopBits)
{
    const double bit = sampleRate / baud;
    const int frameBits = 1 + dataBits + (parity ? 1 : 0) + stopBits;
    int byteIndex = 0;
    for (char c : text) {
        const double base = startSample + byteIndex * frameBits * bit;
        const quint8 v = static_cast<quint8>(c) & static_cast<quint8>((1 << dataBits) - 1);
        setLevel(buf, ch, qRound(base), qRound(base + bit), 0);
        for (int b = 0; b < dataBits; ++b)
            setLevel(buf, ch, qRound(base + (1 + b) * bit), qRound(base + (2 + b) * bit), (v >> b) & 1);
        int pos = 1 + dataBits;
        if (parity) {
            int ones = 0;
            for (int b = 0; b < dataBits; ++b)
                ones += (v >> b) & 1;
            const int pbit = (parity == 1) ? (ones & 1) : ((ones & 1) ^ 1);
            setLevel(buf, ch, qRound(base + pos * bit), qRound(base + (pos + 1) * bit), pbit);
            ++pos;
        }
        setLevel(buf, ch, qRound(base + pos * bit), qRound(base + frameBits * bit), 1);
        ++byteIndex;
    }
}

void appendUartBytes(QByteArray &buf, int ch, double sampleRate, int baud, const QByteArray &text, int startSample)
{
    appendUartBytesFmt(buf, ch, sampleRate, baud, text, startSample, 8, 0, 1);
}

// 1-Wire 标准速率：一个时隙 70 µs，写 0 拉低 65 µs，写 1 拉低 6 µs
void appendOneWireSlot(QByteArray &buf, int ch, double sr, int &pos, int bit)
{
    const double us = sr / 1e6;
    const int lowS = qMax(1, qRound((bit ? 6.0 : 65.0) * us));
    const int slotS = qMax(lowS + 1, qRound(70.0 * us));
    setLevel(buf, ch, pos, pos + lowS, 0);
    setLevel(buf, ch, pos + lowS, pos + slotS, 1);
    pos += slotS;
}

void appendOneWireTransaction(QByteArray &buf, int ch, double sr, int startSample, const QVector<int> &bytes)
{
    const double us = sr / 1e6;
    int pos = startSample;
    auto levelFor = [&](double durUs, int level) {
        const int s = qMax(1, qRound(durUs * us));
        setLevel(buf, ch, pos, pos + s, level);
        pos += s;
    };
    levelFor(500.0, 0); // Reset 脉冲
    levelFor(30.0, 1);
    levelFor(120.0, 0); // Presence 脉冲
    levelFor(30.0, 1);
    for (int v : bytes) {
        for (int b = 0; b < 8; ++b)
            appendOneWireSlot(buf, ch, sr, pos, (v >> b) & 1);
    }
}

void setLevelFrom(QByteArray &buf, int ch, int from, int level)
{
    setLevel(buf, ch, from, buf.size(), level);
}

void appendI2cByte(QByteArray &buf, int sdaCh, int sclCh, double sr, int &pos, int value)
{
    const int half = qMax(1, int(sr * 50e-6)); // 10 kHz SCL
    const int hold = qMax(1, half / 4);        // 时钟下降后 SDA 保持时间
    for (int b = 7; b >= 0; --b) {
        setLevelFrom(buf, sclCh, pos, 0);
        setLevelFrom(buf, sdaCh, pos + hold, (value >> b) & 1);
        pos += half;
        setLevelFrom(buf, sclCh, pos, 1);
        pos += half;
    }
    // 第 9 个时钟：ACK（从机拉低 SDA）
    setLevelFrom(buf, sclCh, pos, 0);
    setLevelFrom(buf, sdaCh, pos + hold, 0);
    pos += half;
    setLevelFrom(buf, sclCh, pos, 1);
    pos += half;
}

void appendI2cTransaction(QByteArray &buf, int sdaCh, int sclCh, double sr, int startSample, const QVector<int> &bytes)
{
    const int half = qMax(1, int(sr * 50e-6));
    int pos = startSample;
    // 起始条件：SCL 高时 SDA 下降
    setLevelFrom(buf, sdaCh, pos, 0);
    pos += half;
    setLevelFrom(buf, sclCh, pos, 0);
    pos += half;
    for (int v : bytes)
        appendI2cByte(buf, sdaCh, sclCh, sr, pos, v);
    // 停止条件：SCL 高时 SDA 上升
    setLevelFrom(buf, sclCh, pos, 0);
    setLevelFrom(buf, sdaCh, pos, 0);
    pos += half;
    setLevelFrom(buf, sclCh, pos, 1);
    pos += half;
    setLevelFrom(buf, sdaCh, pos, 1);
    pos += half;
}

} // namespace

struct SampledUartByte {
    int value;
    qint64 start;
    qint64 end; // 停止位中心采样点
};
int bitOfSample(const QByteArray &data, int ch, qint64 idx)
{
    if (idx < 0 || idx >= data.size())
        return 0;
    return (static_cast<quint8>(data.at(int(idx))) >> ch) & 1;
}
// 按 8N1 采样从 fromSample 到 toSample 之间的所有字节（空闲高、起始位下降沿）
QVector<SampledUartByte> sampleUart8N1Bytes(const QByteArray &data, int ch,
                                           const QVector<quint32> &edges, double bitSamples,
                                           qint64 fromSample = 0, qint64 toSample = -1)
{
    QVector<SampledUartByte> out;
    if (bitSamples < 2.0)
        return out;
    const qint64 n = toSample >= 0 ? qMin<qint64>(toSample, data.size()) : data.size();
    size_t ei = 0;
    while (ei < edges.size() && qint64(edges.at(ei)) < fromSample)
        ++ei;
    qint64 cursor = fromSample;
    auto bitAtIdx = [&](qint64 idx) { return bitOfSample(data, ch, idx); };
    while (ei < edges.size()) {
        const qint64 e = edges.at(ei);
        if (e >= n)
            break;
        if (bitAtIdx(e) != 0 || e < cursor) {
            ++ei;
            continue;
        }
        const qint64 mid = qRound64(e + bitSamples * 0.5);
        if (mid >= n || bitAtIdx(mid) != 0) {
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
            if (bitAtIdx(si))
                val |= (1 << i);
        }
        const qint64 stop = qRound64(e + bitSamples * 9.5);
        if (!ok || stop >= n || bitAtIdx(stop) != 1) {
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


const QVector<double> LogicManager::s_sampleRates = kSampleRates;
const QVector<int> LogicManager::s_bauds = kBauds;

LogicManager::LogicManager(QObject *parent)
    : QObject(parent)
    , m_settings(QStringLiteral("LBView"), QStringLiteral("LBView"))
{
    m_decodeTimer.setSingleShot(true);
    m_decodeTimer.setInterval(250);
    connect(&m_decodeTimer, &QTimer::timeout, this, &LogicManager::decode);

    loadConfig();
    m_statusText = QStringLiteral("未采集");
    if (!qEnvironmentVariableIsSet("LBVIEW_NO_AUTOSCAN"))
        QTimer::singleShot(250, this, &LogicManager::scan);
}

LogicManager::~LogicManager()
{
    if (m_usbThread) {
        m_usbThread->requestStop();
        m_usbThread->wait(6000);
        m_usbThread = nullptr;
    }
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_process->kill();
        m_process->waitForFinished(1000);
    }
    if (m_scanProcess && m_scanProcess->state() != QProcess::NotRunning) {
        m_scanProcess->kill();
        m_scanProcess->waitForFinished(1000);
    }
}

QStringList LogicManager::channelNames() const
{
    QStringList list;
    for (int i = 0; i < 8; ++i)
        list << QStringLiteral("D%1").arg(i);
    return list;
}

QStringList LogicManager::sampleRateLabels() const { return kRateLabels; }
QStringList LogicManager::captureTimeLabels() const { return kCaptureTimeLabels; }

double LogicManager::captureTimeMs() const
{
    return kCaptureTimesMs.value(m_captureTimeIndex, 100);
}
QStringList LogicManager::baudLabels() const { return kBaudLabels; }
QStringList LogicManager::uartFormatLabels() const { return uartFrameLabels(); }
QStringList LogicManager::spiModeLabels() const { return kSpiModeLabels; }
QStringList LogicManager::canBaudLabels() const { return kCanBaudLabels; }
QStringList LogicManager::i2sWordLabels() const { return kI2sWordLabels; }
QStringList LogicManager::i2sFormatLabels() const { return kI2sFormatLabels; }
int LogicManager::canBaudRate() const
{
    return kCanBauds.value(qBound(0, m_canBaudIndex, int(kCanBauds.size()) - 1), 500000);
}
QStringList LogicManager::triggerPreLabels() const { return kTriggerPreLabels; }

int LogicManager::triggerPrePercent() const
{
    return kTriggerPrePercents.value(qBound(0, m_triggerPreIndex, int(kTriggerPrePercents.size()) - 1), 50);
}

QStringList LogicManager::channelBadges() const
{
    QStringList badges(8);
    if (m_uartChannel >= 0 && m_uartChannel < 8)
        badges[m_uartChannel] = QStringLiteral("UART %1").arg(baudRate());
    if (m_modbusChannel >= 0 && m_modbusChannel < 8) {
        const QString mb = QStringLiteral("Modbus %1").arg(baudRate());
        badges[m_modbusChannel] = badges[m_modbusChannel].isEmpty() ? mb : badges[m_modbusChannel] + QStringLiteral(" · ") + mb;
    }
    if (m_canChannel >= 0 && m_canChannel < 8) {
        const QString cb = QStringLiteral("CAN %1").arg(kCanBaudLabels.value(qBound(0, m_canBaudIndex, int(kCanBaudLabels.size()) - 1)));
        badges[m_canChannel] = badges[m_canChannel].isEmpty() ? cb : badges[m_canChannel] + QStringLiteral(" · ") + cb;
    }
    if (m_linChannel >= 0 && m_linChannel < 8) {
        const QString lb = QStringLiteral("LIN %1").arg(baudRate());
        badges[m_linChannel] = badges[m_linChannel].isEmpty() ? lb : badges[m_linChannel] + QStringLiteral(" · ") + lb;
    }
    if (m_oneWireChannel >= 0 && m_oneWireChannel < 8) {
        const QString name = QStringLiteral("1-Wire");
        badges[m_oneWireChannel] = badges[m_oneWireChannel].isEmpty() ? name : badges[m_oneWireChannel] + QStringLiteral(" · ") + name;
    }
    if (m_i2cSda >= 0 && m_i2cSda < 8)
        badges[m_i2cSda] = badges[m_i2cSda].isEmpty() ? QStringLiteral("I2C SDA") : badges[m_i2cSda] + QStringLiteral(" · I2C SDA");
    if (m_i2cScl >= 0 && m_i2cScl < 8)
        badges[m_i2cScl] = badges[m_i2cScl].isEmpty() ? QStringLiteral("I2C SCL") : badges[m_i2cScl] + QStringLiteral(" · I2C SCL");
    auto addSpi = [&](int ch, const QString &name) {
        if (ch < 0 || ch >= 8)
            return;
        badges[ch] = badges[ch].isEmpty() ? name : badges[ch] + QStringLiteral(" · ") + name;
    };
    if (m_spiClk >= 0) {
        addSpi(m_spiClk, QStringLiteral("SPI CLK"));
        addSpi(m_spiMosi, QStringLiteral("SPI MOSI"));
        addSpi(m_spiMiso, QStringLiteral("SPI MISO"));
        addSpi(m_spiCs, QStringLiteral("SPI CS"));
    }
    addSpi(m_i2sWs, QStringLiteral("I2S WS"));
    addSpi(m_i2sBclk, QStringLiteral("I2S BCLK"));
    addSpi(m_i2sSd, QStringLiteral("I2S SD"));
    addSpi(m_jtagTck, QStringLiteral("JTAG TCK"));
    addSpi(m_jtagTms, QStringLiteral("JTAG TMS"));
    addSpi(m_jtagTdi, QStringLiteral("JTAG TDI"));
    addSpi(m_jtagTdo, QStringLiteral("JTAG TDO"));
    addSpi(m_swdClk, QStringLiteral("SWD CLK"));
    addSpi(m_swdIo, QStringLiteral("SWD IO"));
    addSpi(m_dmxChannel, QStringLiteral("DMX512"));
    addSpi(m_hdlcChannel, QStringLiteral("HDLC/PPP"));
    addSpi(m_midiChannel, QStringLiteral("MIDI"));
    addSpi(m_smbusSda, QStringLiteral("SMBus SDA"));
    addSpi(m_smbusScl, QStringLiteral("SMBus SCL"));
    return badges;
}

QString LogicManager::sigrokPath() const
{
    const QString env = QProcessEnvironment::systemEnvironment().value(QStringLiteral("LBVIEW_SIGROK_CLI"));
    if (!env.isEmpty() && QFileInfo::exists(env))
        return QFileInfo(env).absoluteFilePath();

    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/tools/sigrok-cli/sigrok-cli.exe"),
        appDir + QStringLiteral("/../../tools/sigrok-cli/sigrok-cli.exe"),
        appDir + QStringLiteral("/../tools/sigrok-cli/sigrok-cli.exe"),
        QDir::currentPath() + QStringLiteral("/tools/sigrok-cli/sigrok-cli.exe"),
        QDir::currentPath() + QStringLiteral("/../tools/sigrok-cli/sigrok-cli.exe")
    };
    for (const QString &c : candidates) {
        if (QFileInfo::exists(c))
            return QFileInfo(c).absoluteFilePath();
    }
    return QString();
}

void LogicManager::loadConfig()
{
    m_sampleRateIndex = qBound(0, m_settings.value(QStringLiteral("logic/sampleRateIndex"), 6).toInt(), int(kSampleRates.size()) - 1);
    m_captureTimeIndex = qBound(0, m_settings.value(QStringLiteral("logic/captureTimeIndex"), 2).toInt(), int(kCaptureTimesMs.size()) - 1);
    m_continuousMode = m_settings.value(QStringLiteral("logic/continuousMode"), false).toBool();
    if (m_settings.contains(QStringLiteral("logic/sampleMode")))
        m_sampleMode = qBound(0, m_settings.value(QStringLiteral("logic/sampleMode")).toInt(), 2);
    else
        m_sampleMode = m_continuousMode ? 1 : 0;
    m_channelMask = m_settings.value(QStringLiteral("logic/channelMask"), 0xFF).toInt() & 0xFF;
    if (m_channelMask == 0)
        m_channelMask = 0xFF;
    m_triggerChannel = qBound(-1, m_settings.value(QStringLiteral("logic/triggerChannel"), -1).toInt(), 7);
    m_triggerEdge = qBound(0, m_settings.value(QStringLiteral("logic/triggerEdge"), 0).toInt(), 1);
    m_triggerPreIndex = qBound(0, m_settings.value(QStringLiteral("logic/triggerPreIndex"), 2).toInt(), int(kTriggerPrePercents.size()) - 1);
    m_uartChannel = qBound(-1, m_settings.value(QStringLiteral("logic/uartChannel"), -1).toInt(), 7);
    m_uartBaudIndex = qBound(0, m_settings.value(QStringLiteral("logic/uartBaudIndex"), 4).toInt(), int(kBauds.size()) - 1);
    m_uartEncoding = qBound(0, m_settings.value(QStringLiteral("logic/uartEncoding"), 0).toInt(), 2);
    m_uartFormatIndex = qBound(0, m_settings.value(QStringLiteral("logic/uartFormatIndex"), 0).toInt(), kUartFrameCount - 1);
    m_oneWireChannel = qBound(-1, m_settings.value(QStringLiteral("logic/oneWireChannel"), -1).toInt(), 7);
    m_i2cSda = qBound(-1, m_settings.value(QStringLiteral("logic/i2cSda"), -1).toInt(), 7);
    m_i2cScl = qBound(-1, m_settings.value(QStringLiteral("logic/i2cScl"), -1).toInt(), 7);
    m_spiClk = qBound(-1, m_settings.value(QStringLiteral("logic/spiClk"), -1).toInt(), 7);
    m_spiMosi = qBound(-1, m_settings.value(QStringLiteral("logic/spiMosi"), -1).toInt(), 7);
    m_spiMiso = qBound(-1, m_settings.value(QStringLiteral("logic/spiMiso"), -1).toInt(), 7);
    m_spiCs = qBound(-1, m_settings.value(QStringLiteral("logic/spiCs"), -1).toInt(), 7);
    m_spiMode = qBound(0, m_settings.value(QStringLiteral("logic/spiMode"), 0).toInt(), 3);
    m_modbusChannel = qBound(-1, m_settings.value(QStringLiteral("logic/modbusChannel"), -1).toInt(), 7);
    m_canChannel = qBound(-1, m_settings.value(QStringLiteral("logic/canChannel"), -1).toInt(), 7);
    m_canBaudIndex = qBound(0, m_settings.value(QStringLiteral("logic/canBaudIndex"), 2).toInt(), int(kCanBauds.size()) - 1);
    m_linChannel = qBound(-1, m_settings.value(QStringLiteral("logic/linChannel"), -1).toInt(), 7);
    m_i2sWs = qBound(-1, m_settings.value(QStringLiteral("logic/i2sWs"), -1).toInt(), 7);
    m_i2sBclk = qBound(-1, m_settings.value(QStringLiteral("logic/i2sBclk"), -1).toInt(), 7);
    m_i2sSd = qBound(-1, m_settings.value(QStringLiteral("logic/i2sSd"), -1).toInt(), 7);
    m_i2sWordIndex = qBound(0, m_settings.value(QStringLiteral("logic/i2sWordIndex"), 0).toInt(), 2);
    m_i2sFormatIndex = qBound(0, m_settings.value(QStringLiteral("logic/i2sFormatIndex"), 0).toInt(), 1);
    m_jtagTck = qBound(-1, m_settings.value(QStringLiteral("logic/jtagTck"), -1).toInt(), 7);
    m_jtagTms = qBound(-1, m_settings.value(QStringLiteral("logic/jtagTms"), -1).toInt(), 7);
    m_jtagTdi = qBound(-1, m_settings.value(QStringLiteral("logic/jtagTdi"), -1).toInt(), 7);
    m_jtagTdo = qBound(-1, m_settings.value(QStringLiteral("logic/jtagTdo"), -1).toInt(), 7);
    m_swdClk = qBound(-1, m_settings.value(QStringLiteral("logic/swdClk"), -1).toInt(), 7);
    m_swdIo = qBound(-1, m_settings.value(QStringLiteral("logic/swdIo"), -1).toInt(), 7);
    m_dmxChannel = qBound(-1, m_settings.value(QStringLiteral("logic/dmxChannel"), -1).toInt(), 7);
    m_hdlcChannel = qBound(-1, m_settings.value(QStringLiteral("logic/hdlcChannel"), -1).toInt(), 7);
    m_midiChannel = qBound(-1, m_settings.value(QStringLiteral("logic/midiChannel"), -1).toInt(), 7);
    m_smbusSda = qBound(-1, m_settings.value(QStringLiteral("logic/smbusSda"), -1).toInt(), 7);
    m_smbusScl = qBound(-1, m_settings.value(QStringLiteral("logic/smbusScl"), -1).toInt(), 7);
    m_decodedWidth = qBound(240, m_settings.value(QStringLiteral("logic/decodedWidth"), 320).toInt(), 560);
}

void LogicManager::saveConfig()
{
    if (!m_persistConfig)
        return;
    m_settings.setValue(QStringLiteral("logic/sampleRateIndex"), m_sampleRateIndex);
    m_settings.setValue(QStringLiteral("logic/captureTimeIndex"), m_captureTimeIndex);
    m_settings.setValue(QStringLiteral("logic/channelMask"), m_channelMask);
    m_settings.setValue(QStringLiteral("logic/continuousMode"), m_continuousMode);
    m_settings.setValue(QStringLiteral("logic/sampleMode"), m_sampleMode);
    m_settings.setValue(QStringLiteral("logic/triggerChannel"), m_triggerChannel);
    m_settings.setValue(QStringLiteral("logic/triggerEdge"), m_triggerEdge);
    m_settings.setValue(QStringLiteral("logic/triggerPreIndex"), m_triggerPreIndex);
    m_settings.setValue(QStringLiteral("logic/uartChannel"), m_uartChannel);
    m_settings.setValue(QStringLiteral("logic/uartBaudIndex"), m_uartBaudIndex);
    m_settings.setValue(QStringLiteral("logic/uartEncoding"), m_uartEncoding);
    m_settings.setValue(QStringLiteral("logic/uartFormatIndex"), m_uartFormatIndex);
    m_settings.setValue(QStringLiteral("logic/oneWireChannel"), m_oneWireChannel);
    m_settings.setValue(QStringLiteral("logic/i2cSda"), m_i2cSda);
    m_settings.setValue(QStringLiteral("logic/i2cScl"), m_i2cScl);
    m_settings.setValue(QStringLiteral("logic/spiClk"), m_spiClk);
    m_settings.setValue(QStringLiteral("logic/spiMosi"), m_spiMosi);
    m_settings.setValue(QStringLiteral("logic/spiMiso"), m_spiMiso);
    m_settings.setValue(QStringLiteral("logic/spiCs"), m_spiCs);
    m_settings.setValue(QStringLiteral("logic/spiMode"), m_spiMode);
    m_settings.setValue(QStringLiteral("logic/modbusChannel"), m_modbusChannel);
    m_settings.setValue(QStringLiteral("logic/canChannel"), m_canChannel);
    m_settings.setValue(QStringLiteral("logic/canBaudIndex"), m_canBaudIndex);
    m_settings.setValue(QStringLiteral("logic/linChannel"), m_linChannel);
    m_settings.setValue(QStringLiteral("logic/i2sWs"), m_i2sWs);
    m_settings.setValue(QStringLiteral("logic/i2sBclk"), m_i2sBclk);
    m_settings.setValue(QStringLiteral("logic/i2sSd"), m_i2sSd);
    m_settings.setValue(QStringLiteral("logic/i2sWordIndex"), m_i2sWordIndex);
    m_settings.setValue(QStringLiteral("logic/i2sFormatIndex"), m_i2sFormatIndex);
    m_settings.setValue(QStringLiteral("logic/jtagTck"), m_jtagTck);
    m_settings.setValue(QStringLiteral("logic/jtagTms"), m_jtagTms);
    m_settings.setValue(QStringLiteral("logic/jtagTdi"), m_jtagTdi);
    m_settings.setValue(QStringLiteral("logic/jtagTdo"), m_jtagTdo);
    m_settings.setValue(QStringLiteral("logic/swdClk"), m_swdClk);
    m_settings.setValue(QStringLiteral("logic/swdIo"), m_swdIo);
    m_settings.setValue(QStringLiteral("logic/dmxChannel"), m_dmxChannel);
    m_settings.setValue(QStringLiteral("logic/hdlcChannel"), m_hdlcChannel);
    m_settings.setValue(QStringLiteral("logic/midiChannel"), m_midiChannel);
    m_settings.setValue(QStringLiteral("logic/smbusSda"), m_smbusSda);
    m_settings.setValue(QStringLiteral("logic/smbusScl"), m_smbusScl);
    m_settings.setValue(QStringLiteral("logic/decodedWidth"), m_decodedWidth);
    m_settings.sync();
}

void LogicManager::setStatus(const QString &text)
{
    if (m_statusText == text)
        return;
    m_statusText = text;
    emit statusChanged();
}

// ===================== 配置 setter =====================

void LogicManager::setSampleRateIndex(int index)
{
    index = qBound(0, index, int(kSampleRates.size()) - 1);
    if (m_sampleRateIndex == index)
        return;
    m_sampleRateIndex = index;
    saveConfig();
    emit configChanged();
}

bool LogicManager::setSampleRateHz(double hz)
{
    if (hz <= 0.0)
        return false;
    int best = -1;
    double bestDiff = 1e30;
    for (int i = 0; i < kSampleRates.size(); ++i) {
        const double d = std::fabs(kSampleRates.at(i) - hz) / hz;
        if (d < bestDiff) {
            bestDiff = d;
            best = i;
        }
    }
    if (best < 0 || bestDiff > 0.02)
        return false; // 只支持预设采样率档位
    setSampleRateIndex(best);
    return true;
}

bool LogicManager::setCaptureTimeMs(int ms)
{
    if (ms <= 0)
        return false;
    int best = 0;
    double bestDiff = 1e30;
    for (int i = 0; i < kCaptureTimesMs.size(); ++i) {
        const double d = std::fabs(kCaptureTimesMs.at(i) - double(ms));
        if (d < bestDiff) {
            bestDiff = d;
            best = i;
        }
    }
    setCaptureTimeIndex(best);
    return true;
}

bool LogicManager::setUartBaudRate(int baud)
{
    if (baud <= 0)
        return false;
    int best = 0;
    double bestDiff = 1e30;
    for (int i = 0; i < kBauds.size(); ++i) {
        const double d = std::fabs(kBauds.at(i) - double(baud)) / double(baud);
        if (d < bestDiff) {
            bestDiff = d;
            best = i;
        }
    }
    if (bestDiff > 0.05)
        return false;
    setUartBaudIndex(best);
    return true;
}

bool LogicManager::setCanBaudRate(int baud)
{
    if (baud <= 0)
        return false;
    int best = 0;
    double bestDiff = 1e30;
    for (int i = 0; i < kCanBauds.size(); ++i) {
        const double d = std::fabs(kCanBauds.at(i) - double(baud)) / double(baud);
        if (d < bestDiff) {
            bestDiff = d;
            best = i;
        }
    }
    if (bestDiff > 0.05)
        return false;
    setCanBaudIndex(best);
    return true;
}

void LogicManager::setCaptureTimeIndex(int index)
{
    index = qBound(0, index, int(kCaptureTimesMs.size()) - 1);
    if (m_captureTimeIndex == index)
        return;
    m_captureTimeIndex = index;
    saveConfig();
    emit configChanged();
}

void LogicManager::setChannelMask(int mask)
{
    mask &= 0xFF;
    if (mask == 0 || m_channelMask == mask)
        return;
    m_channelMask = mask;
    saveConfig();
    emit configChanged();
}

void LogicManager::toggleChannel(int ch)
{
    if (ch < 0 || ch > 7)
        return;
    setChannelMask(m_channelMask ^ (1 << ch));
}

void LogicManager::setContinuousMode(bool enabled)
{
    setSampleMode(enabled ? 1 : 0);
}

void LogicManager::setSampleMode(int mode)
{
    mode = qBound(0, mode, 2);
    if (m_sampleMode == mode)
        return;
    m_sampleMode = mode;
    m_continuousMode = (mode == 1);
    if (mode == 2 && m_triggerChannel < 0)
        m_triggerChannel = 0;
    saveConfig();
    emit configChanged();
}

QString LogicManager::channelRole(int ch) const
{
    if (ch < 0 || ch > 7)
        return QString();
    if (m_uartChannel == ch) return QStringLiteral("uart");
    if (m_modbusChannel == ch) return QStringLiteral("modbus");
    if (m_canChannel == ch) return QStringLiteral("can");
    if (m_linChannel == ch) return QStringLiteral("lin");
    if (m_i2sWs == ch) return QStringLiteral("i2s-ws");
    if (m_i2sBclk == ch) return QStringLiteral("i2s-bclk");
    if (m_i2sSd == ch) return QStringLiteral("i2s-sd");
    if (m_jtagTck == ch) return QStringLiteral("jtag-tck");
    if (m_jtagTms == ch) return QStringLiteral("jtag-tms");
    if (m_jtagTdi == ch) return QStringLiteral("jtag-tdi");
    if (m_jtagTdo == ch) return QStringLiteral("jtag-tdo");
    if (m_swdClk == ch) return QStringLiteral("swd-clk");
    if (m_swdIo == ch) return QStringLiteral("swd-io");
    if (m_dmxChannel == ch) return QStringLiteral("dmx");
    if (m_hdlcChannel == ch) return QStringLiteral("hdlc");
    if (m_midiChannel == ch) return QStringLiteral("midi");
    if (m_smbusSda == ch) return QStringLiteral("smbus-sda");
    if (m_smbusScl == ch) return QStringLiteral("smbus-scl");
    if (m_oneWireChannel == ch) return QStringLiteral("onewire");
    if (m_i2cSda == ch) return QStringLiteral("i2c-sda");
    if (m_i2cScl == ch) return QStringLiteral("i2c-scl");
    if (m_spiClk == ch) return QStringLiteral("spi-clk");
    if (m_spiMosi == ch) return QStringLiteral("spi-mosi");
    if (m_spiMiso == ch) return QStringLiteral("spi-miso");
    if (m_spiCs == ch) return QStringLiteral("spi-cs");
    return QString();
}

void LogicManager::setChannelRole(int ch, const QString &role)
{
    if (ch < 0 || ch > 7)
        return;
    // 先清除该通道上的所有角色（一个通道同一时间只承担一种解码角色）
    auto clearOn = [ch](int &v) { if (v == ch) v = -1; };
    clearOn(m_uartChannel);
    clearOn(m_modbusChannel);
    clearOn(m_canChannel);
    clearOn(m_linChannel);
    clearOn(m_i2sWs);
    clearOn(m_i2sBclk);
    clearOn(m_i2sSd);
    clearOn(m_jtagTck);
    clearOn(m_jtagTms);
    clearOn(m_jtagTdi);
    clearOn(m_jtagTdo);
    clearOn(m_swdClk);
    clearOn(m_swdIo);
    clearOn(m_dmxChannel);
    clearOn(m_hdlcChannel);
    clearOn(m_midiChannel);
    clearOn(m_smbusSda);
    clearOn(m_smbusScl);
    clearOn(m_oneWireChannel);
    clearOn(m_i2cSda);
    clearOn(m_i2cScl);
    clearOn(m_spiClk);
    clearOn(m_spiMosi);
    clearOn(m_spiMiso);
    clearOn(m_spiCs);

    if (role == QLatin1String("uart")) m_uartChannel = ch;
    else if (role == QLatin1String("modbus")) m_modbusChannel = ch;
    else if (role == QLatin1String("can")) m_canChannel = ch;
    else if (role == QLatin1String("lin")) m_linChannel = ch;
    else if (role == QLatin1String("i2s-ws")) m_i2sWs = ch;
    else if (role == QLatin1String("i2s-bclk")) m_i2sBclk = ch;
    else if (role == QLatin1String("i2s-sd")) m_i2sSd = ch;
    else if (role == QLatin1String("jtag-tck")) m_jtagTck = ch;
    else if (role == QLatin1String("jtag-tms")) m_jtagTms = ch;
    else if (role == QLatin1String("jtag-tdi")) m_jtagTdi = ch;
    else if (role == QLatin1String("jtag-tdo")) m_jtagTdo = ch;
    else if (role == QLatin1String("swd-clk")) m_swdClk = ch;
    else if (role == QLatin1String("swd-io")) m_swdIo = ch;
    else if (role == QLatin1String("dmx")) m_dmxChannel = ch;
    else if (role == QLatin1String("hdlc")) m_hdlcChannel = ch;
    else if (role == QLatin1String("midi")) m_midiChannel = ch;
    else if (role == QLatin1String("smbus-sda")) m_smbusSda = ch;
    else if (role == QLatin1String("smbus-scl")) m_smbusScl = ch;
    else if (role == QLatin1String("onewire")) m_oneWireChannel = ch;
    else if (role == QLatin1String("i2c-sda")) m_i2cSda = ch;
    else if (role == QLatin1String("i2c-scl")) m_i2cScl = ch;
    else if (role == QLatin1String("spi-clk")) m_spiClk = ch;
    else if (role == QLatin1String("spi-mosi")) m_spiMosi = ch;
    else if (role == QLatin1String("spi-miso")) m_spiMiso = ch;
    else if (role == QLatin1String("spi-cs")) m_spiCs = ch;

    saveConfig();
    emit configChanged();
    decode();
}

QString LogicManager::channelFormat(int ch) const
{
    const QString role = channelRole(ch);
    if (role == QLatin1String("uart"))
        return QStringLiteral("uart");
    if (role == QLatin1String("modbus"))
        return QStringLiteral("modbus");
    if (role == QLatin1String("can"))
        return QStringLiteral("can");
    if (role == QLatin1String("lin"))
        return QStringLiteral("lin");
    if (role.startsWith(QLatin1String("i2s")))
        return QStringLiteral("i2s");
    if (role.startsWith(QLatin1String("jtag")))
        return QStringLiteral("jtag");
    if (role.startsWith(QLatin1String("swd")))
        return QStringLiteral("swd");
    if (role == QLatin1String("dmx"))
        return QStringLiteral("dmx");
    if (role == QLatin1String("hdlc"))
        return QStringLiteral("hdlc");
    if (role == QLatin1String("midi"))
        return QStringLiteral("midi");
    if (role.startsWith(QLatin1String("smbus")))
        return QStringLiteral("smbus");
    if (role == QLatin1String("onewire"))
        return QStringLiteral("onewire");
    if (role.startsWith(QLatin1String("i2c")))
        return QStringLiteral("i2c");
    if (role.startsWith(QLatin1String("spi")))
        return QStringLiteral("spi");
    return QString();
}

void LogicManager::setDecodeFormat(int ch, const QString &format)
{
    if (ch < 0 || ch > 7)
        return;
    const QString cur = channelRole(ch);
    if (format == QLatin1String("none")) {
        if (!cur.isEmpty())
            setChannelRole(ch, QStringLiteral("none"));
        return;
    }
    if (format == QLatin1String("uart")) {
        setChannelRole(ch, QStringLiteral("uart"));
        return;
    }
    if (format == QLatin1String("modbus")) {
        setChannelRole(ch, QStringLiteral("modbus"));
        return;
    }
    if (format == QLatin1String("can")) {
        setChannelRole(ch, QStringLiteral("can"));
        return;
    }
    if (format == QLatin1String("lin")) {
        setChannelRole(ch, QStringLiteral("lin"));
        return;
    }
    if (format == QLatin1String("i2s")) {
        if (cur.startsWith(QLatin1String("i2s")))
            return;
        if (m_i2sWs < 0) setChannelRole(ch, QStringLiteral("i2s-ws"));
        else if (m_i2sBclk < 0) setChannelRole(ch, QStringLiteral("i2s-bclk"));
        else if (m_i2sSd < 0) setChannelRole(ch, QStringLiteral("i2s-sd"));
        else setChannelRole(ch, QStringLiteral("i2s-sd"));
        return;
    }
    if (format == QLatin1String("jtag")) {
        if (cur.startsWith(QLatin1String("jtag")))
            return;
        if (m_jtagTck < 0) setChannelRole(ch, QStringLiteral("jtag-tck"));
        else if (m_jtagTms < 0) setChannelRole(ch, QStringLiteral("jtag-tms"));
        else if (m_jtagTdi < 0) setChannelRole(ch, QStringLiteral("jtag-tdi"));
        else setChannelRole(ch, QStringLiteral("jtag-tdo"));
        return;
    }
    if (format == QLatin1String("swd")) {
        if (cur.startsWith(QLatin1String("swd")))
            return;
        if (m_swdClk < 0) setChannelRole(ch, QStringLiteral("swd-clk"));
        else setChannelRole(ch, QStringLiteral("swd-io"));
        return;
    }
    if (format == QLatin1String("dmx")) {
        setChannelRole(ch, QStringLiteral("dmx"));
        return;
    }
    if (format == QLatin1String("hdlc")) {
        setChannelRole(ch, QStringLiteral("hdlc"));
        return;
    }
    if (format == QLatin1String("midi")) {
        setChannelRole(ch, QStringLiteral("midi"));
        return;
    }
    if (format == QLatin1String("smbus")) {
        if (cur == QLatin1String("smbus-sda") || cur == QLatin1String("smbus-scl"))
            return;
        if (m_smbusSda < 0)
            setChannelRole(ch, QStringLiteral("smbus-sda"));
        else if (m_smbusScl < 0)
            setChannelRole(ch, QStringLiteral("smbus-scl"));
        else
            setChannelRole(ch, QStringLiteral("smbus-sda"));
        return;
    }
    if (format == QLatin1String("onewire")) {
        setChannelRole(ch, QStringLiteral("onewire"));
        return;
    }
    if (format == QLatin1String("i2c")) {
        if (cur == QLatin1String("i2c-sda") || cur == QLatin1String("i2c-scl"))
            return;
        // 优先占用空闲角色，两个都占用时替换 SDA
        if (m_i2cSda < 0 || m_i2cSda == ch)
            setChannelRole(ch, QStringLiteral("i2c-sda"));
        else if (m_i2cScl < 0 || m_i2cScl == ch)
            setChannelRole(ch, QStringLiteral("i2c-scl"));
        else
            setChannelRole(ch, QStringLiteral("i2c-sda"));
        return;
    }
    if (format == QLatin1String("spi")) {
        if (cur == QLatin1String("spi-clk") || cur == QLatin1String("spi-mosi")
                || cur == QLatin1String("spi-miso") || cur == QLatin1String("spi-cs"))
            return;
        if (m_spiClk < 0)
            setChannelRole(ch, QStringLiteral("spi-clk"));
        else if (m_spiMosi < 0)
            setChannelRole(ch, QStringLiteral("spi-mosi"));
        else if (m_spiMiso < 0)
            setChannelRole(ch, QStringLiteral("spi-miso"));
        else if (m_spiCs < 0)
            setChannelRole(ch, QStringLiteral("spi-cs"));
        else
            setChannelRole(ch, QStringLiteral("spi-clk"));
    }
}

void LogicManager::setChannelTrigger(int ch, int edge)
{
    if (edge < 0) {
        if (m_triggerChannel == ch) {
            m_triggerChannel = -1;
            saveConfig();
            emit configChanged();
        }
        return;
    }
    if (ch < 0 || ch > 7)
        return;
    const int e = qBound(0, edge, 1);
    if (m_triggerChannel == ch && m_triggerEdge == e)
        return;
    m_triggerChannel = ch;
    m_triggerEdge = e;
    saveConfig();
    emit configChanged();
}

void LogicManager::setTriggerChannel(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_triggerChannel == ch)
        return;
    m_triggerChannel = ch;
    saveConfig();
    emit configChanged();
}

void LogicManager::setTriggerEdge(int edge)
{
    edge = qBound(0, edge, 1);
    if (m_triggerEdge == edge)
        return;
    m_triggerEdge = edge;
    saveConfig();
    emit configChanged();
}

void LogicManager::setTriggerPreIndex(int index)
{
    index = qBound(0, index, int(kTriggerPrePercents.size()) - 1);
    if (m_triggerPreIndex == index)
        return;
    m_triggerPreIndex = index;
    saveConfig();
    emit configChanged();
}

void LogicManager::setSpiMode(int mode)
{
    mode = qBound(0, mode, 3);
    if (m_spiMode == mode)
        return;
    m_spiMode = mode;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setModbusChannel(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_modbusChannel == ch)
        return;
    if (ch >= 0) {
        if (m_uartChannel == ch) m_uartChannel = -1;
        if (m_oneWireChannel == ch) m_oneWireChannel = -1;
        if (m_i2cSda == ch) m_i2cSda = -1;
        if (m_i2cScl == ch) m_i2cScl = -1;
        if (m_spiClk == ch) m_spiClk = -1;
        if (m_spiMosi == ch) m_spiMosi = -1;
        if (m_spiMiso == ch) m_spiMiso = -1;
        if (m_spiCs == ch) m_spiCs = -1;
    }
    m_modbusChannel = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setCanChannel(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_canChannel == ch)
        return;
    if (ch >= 0) {
        if (m_uartChannel == ch) m_uartChannel = -1;
        if (m_modbusChannel == ch) m_modbusChannel = -1;
        if (m_oneWireChannel == ch) m_oneWireChannel = -1;
        if (m_i2cSda == ch) m_i2cSda = -1;
        if (m_i2cScl == ch) m_i2cScl = -1;
        if (m_spiClk == ch) m_spiClk = -1;
        if (m_spiMosi == ch) m_spiMosi = -1;
        if (m_spiMiso == ch) m_spiMiso = -1;
        if (m_spiCs == ch) m_spiCs = -1;
    }
    m_canChannel = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setCanBaudIndex(int index)
{
    index = qBound(0, index, int(kCanBauds.size()) - 1);
    if (m_canBaudIndex == index)
        return;
    m_canBaudIndex = index;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setLinChannel(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_linChannel == ch)
        return;
    if (ch >= 0) {
        if (m_uartChannel == ch) m_uartChannel = -1;
        if (m_modbusChannel == ch) m_modbusChannel = -1;
        if (m_canChannel == ch) m_canChannel = -1;
        if (m_oneWireChannel == ch) m_oneWireChannel = -1;
        if (m_i2cSda == ch) m_i2cSda = -1;
        if (m_i2cScl == ch) m_i2cScl = -1;
        if (m_spiClk == ch) m_spiClk = -1;
        if (m_spiMosi == ch) m_spiMosi = -1;
        if (m_spiMiso == ch) m_spiMiso = -1;
        if (m_spiCs == ch) m_spiCs = -1;
    }
    m_linChannel = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setI2sWordIndex(int index)
{
    index = qBound(0, index, 2);
    if (m_i2sWordIndex == index)
        return;
    m_i2sWordIndex = index;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setI2sFormatIndex(int index)
{
    index = qBound(0, index, 1);
    if (m_i2sFormatIndex == index)
        return;
    m_i2sFormatIndex = index;
    saveConfig();
    emit configChanged();
    decode();
}

#define LB_ROLE_SETTER(fn, role, member) \
    void LogicManager::fn(int ch) { \
        if (ch < 0) { \
            if (member >= 0) { \
                member = -1; \
                saveConfig(); \
                emit configChanged(); \
                decode(); \
            } \
            return; \
        } \
        setChannelRole(ch, QStringLiteral(role)); \
    }
LB_ROLE_SETTER(setI2sWs, "i2s-ws", m_i2sWs)
LB_ROLE_SETTER(setI2sBclk, "i2s-bclk", m_i2sBclk)
LB_ROLE_SETTER(setI2sSd, "i2s-sd", m_i2sSd)
LB_ROLE_SETTER(setJtagTck, "jtag-tck", m_jtagTck)
LB_ROLE_SETTER(setJtagTms, "jtag-tms", m_jtagTms)
LB_ROLE_SETTER(setJtagTdi, "jtag-tdi", m_jtagTdi)
LB_ROLE_SETTER(setJtagTdo, "jtag-tdo", m_jtagTdo)
LB_ROLE_SETTER(setSwdClk, "swd-clk", m_swdClk)
LB_ROLE_SETTER(setSwdIo, "swd-io", m_swdIo)
LB_ROLE_SETTER(setDmxChannel, "dmx", m_dmxChannel)
LB_ROLE_SETTER(setHdlcChannel, "hdlc", m_hdlcChannel)
LB_ROLE_SETTER(setMidiChannel, "midi", m_midiChannel)
LB_ROLE_SETTER(setSmbusSda, "smbus-sda", m_smbusSda)
LB_ROLE_SETTER(setSmbusScl, "smbus-scl", m_smbusScl)
#undef LB_ROLE_SETTER

void LogicManager::setUartChannel(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_uartChannel == ch)
        return;
    m_uartChannel = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setUartBaudIndex(int index)
{
    index = qBound(0, index, int(kBauds.size()) - 1);
    if (m_uartBaudIndex == index)
        return;
    m_uartBaudIndex = index;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setUartEncoding(int enc)
{
    enc = qBound(0, enc, 2);
    if (m_uartEncoding == enc)
        return;
    m_uartEncoding = enc;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setUartFormatIndex(int index)
{
    index = qBound(0, index, kUartFrameCount - 1);
    if (m_uartFormatIndex == index)
        return;
    m_uartFormatIndex = index;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setOneWireChannel(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_oneWireChannel == ch)
        return;
    m_oneWireChannel = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setI2cSda(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_i2cSda == ch)
        return;
    m_i2cSda = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setI2cScl(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_i2cScl == ch)
        return;
    m_i2cScl = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setSpiClk(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_spiClk == ch)
        return;
    m_spiClk = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setSpiMosi(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_spiMosi == ch)
        return;
    m_spiMosi = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setSpiMiso(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_spiMiso == ch)
        return;
    m_spiMiso = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setSpiCs(int ch)
{
    ch = qBound(-1, ch, 7);
    if (m_spiCs == ch)
        return;
    m_spiCs = ch;
    saveConfig();
    emit configChanged();
    decode();
}

void LogicManager::setDecodedWidth(int width)
{
    width = qBound(240, width, 560);
    if (m_decodedWidth == width)
        return;
    m_decodedWidth = width;
    saveConfig();
    emit configChanged();
}

// ===================== 设备扫描 =====================

void LogicManager::scan()
{
    if (m_scanning || m_capturing)
        return;

    // 优先走 WinUSB 直连：本地枚举 FX2 设备（无需启动 sigrok-cli，也不触发固件重传）
    if (!qEnvironmentVariableIsSet("LBVIEW_NO_DIRECT_USB")) {
        const QList<Fx2DeviceInfo> direct = Fx2LafwUsb::enumerate();
        if (!direct.isEmpty()) {
            m_scanning = false;
            m_deviceFound = true;
            m_deviceText = QStringLiteral("%1（USB 直连）").arg(direct.first().name());
            if (!m_demo && (m_statusText.isEmpty() || m_statusText.startsWith(QStringLiteral("未检测到"))))
                setStatus(QStringLiteral("设备就绪（USB 直连）"));
            emit deviceChanged();
            emit stateChanged();
            return;
        }
    }

    const QString exe = sigrokPath();
    if (exe.isEmpty()) {
        m_deviceFound = false;
        m_deviceText = QStringLiteral("未检测到可直连设备，也未找到 sigrok-cli.exe（tools/sigrok-cli）");
        emit deviceChanged();
        if (!m_demo)
            setStatus(QStringLiteral("未检测到逻辑分析仪，请检查 USB 连接与驱动（WinUSB）"));
        return;
    }

    if (!m_scanProcess) {
        m_scanProcess = new QProcess(this);
        m_scanProcess->setWorkingDirectory(QFileInfo(exe).absolutePath());
#ifdef Q_OS_WIN
        m_scanProcess->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
            args->flags |= CREATE_NO_WINDOW;
        });
#endif
        connect(m_scanProcess, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, &LogicManager::onScanFinished);
    }

    m_scanning = true;
    emit stateChanged();
    m_scanProcess->start(exe, {QStringLiteral("--driver=fx2lafw"), QStringLiteral("--scan")});
    if (!m_scanProcess->waitForStarted(3000)) {
        m_scanning = false;
        m_deviceFound = false;
        m_deviceText = QStringLiteral("启动扫描失败");
        emit deviceChanged();
        emit stateChanged();
    }
}

void LogicManager::onScanFinished(int exitCode, QProcess::ExitStatus status)
{
    Q_UNUSED(exitCode);
    Q_UNUSED(status);
    m_scanning = false;
    const QString out = QString::fromLocal8Bit(m_scanProcess->readAllStandardOutput());
    QString found;
    const QStringList lines = out.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString t = line.trimmed();
        if (t.toLower().contains(QStringLiteral("fx2lafw"))) {
            found = t;
            break;
        }
    }
    if (!found.isEmpty()) {
        m_deviceFound = true;
        m_deviceText = found;
        if (m_statusText.isEmpty() || m_statusText.startsWith(QStringLiteral("未检测到")))
            setStatus(QStringLiteral("设备就绪"));
    } else {
        m_deviceFound = false;
        m_deviceText = QStringLiteral("未检测到设备（fx2lafw）");
        if (!m_demo)
            setStatus(QStringLiteral("未检测到逻辑分析仪，请检查 USB 连接与驱动（WinUSB）"));
    }
    emit deviceChanged();
    emit stateChanged();
}

// ===================== 采集 =====================

void LogicManager::startCapture()
{
    if (m_capturing) {
        stopCapture();
        return;
    }
    beginCapture(m_sampleMode);
}

void LogicManager::toggleContinuous()
{
    if (m_capturing) {
        stopCapture();
        return;
    }
    beginCapture(1);
}

void LogicManager::stopCapture()
{
    if (!m_capturing)
        return;
    m_stopping = true;
    setStatus(QStringLiteral("正在停止采集..."));
    if (m_directCapture && m_usbThread) {
        m_usbThread->requestStop();
        return;
    }
    if (m_process)
        m_process->kill();
}

bool LogicManager::tryStartDirectCapture(bool continuous, bool streamTriggered)
{
    if (qEnvironmentVariableIsSet("LBVIEW_NO_DIRECT_USB"))
        return false;
    const auto devices = Fx2LafwUsb::enumerate();
    if (devices.isEmpty())
        return false;

    // 先探测一次能否用 WinUSB 打开（驱动不是 WinUSB 时交回 sigrok-cli 兜底）
    {
        Fx2LafwUsb probe;
        if (!probe.open(devices.first().path))
            return false;
        probe.close();
    }

    Fx2CaptureThread::Config cfg;
    cfg.vid = devices.first().vid;
    cfg.pid = devices.first().pid;
    cfg.sampleRate = sampleRate();
    if (!continuous && !streamTriggered)
        cfg.limitSamples = qMax<qint64>(1, qRound64(sampleRate() * captureTimeMs() / 1000.0));
    cfg.firmwareDir = Fx2LafwUsb::firmwareDir();
    cfg.firmwareName = devices.first().firmware;

    auto *thread = new Fx2CaptureThread(cfg, this);
    m_usbThread = thread;
    m_directCapture = true;
    m_directFirmwareUploaded = false;
    connect(thread, &Fx2CaptureThread::chunkReady, this, &LogicManager::onDirectChunk, Qt::QueuedConnection);
    connect(thread, &Fx2CaptureThread::captureStarted, this, &LogicManager::onDirectStarted, Qt::QueuedConnection);
    connect(thread, &QThread::finished, this, &LogicManager::onDirectFinished, Qt::QueuedConnection);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
    return true;
}

void LogicManager::onDirectStarted(bool firmwareUploaded)
{
    m_directFirmwareUploaded = firmwareUploaded;
    if (firmwareUploaded)
        qInfo() << "fx2lafw 固件已通过 WinUSB 直连上传";
}

void LogicManager::onDirectChunk(const QByteArray &chunk)
{
    if (!m_directCapture || chunk.isEmpty())
        return;
    if (m_triggerStream) {
        if (m_data.size() + chunk.size() > kMaxContinuousSamples) {
            stopCapture();
            return;
        }
        appendChunk(chunk);
        ++m_dataVersion;
        emit dataChanged();
        scheduleDecode();
        checkSoftwareTrigger();
    } else if (m_continuous) {
        appendData(chunk);
        scheduleDecode();
    } else {
        m_captureBuffer += chunk;
    }
}

void LogicManager::onDirectFinished()
{
    Fx2CaptureThread *thread = m_usbThread;
    if (!thread)
        return;
    const QString errText = thread->errorText().trimmed();
    if (!errText.isEmpty())
        qWarning("fx2lafw 直连采集结束：%s", qPrintable(errText));
    m_usbThread = nullptr;
    m_directCapture = false;

    const bool wasContinuous = m_continuous;
    const bool wasStopping = m_stopping;
    const bool wasTriggerStream = m_triggerStream;
    const bool triggerFired = m_triggerFired;
    const qint64 triggerAt = m_triggerSample;
    const qint64 triggerPre = m_triggerPreSamples;
    const qint64 triggerPost = m_triggerPostSamples;
    m_capturing = false;
    m_continuous = false;
    m_triggerStream = false;
    m_triggerFired = false;
    m_triggerKillSent = false;
    m_stopping = false;
    m_decodeTimer.stop();

    if (wasTriggerStream) {
        if (triggerFired && triggerAt >= 0) {
            const qint64 endWant = qMin<qint64>(triggerAt + triggerPost, m_data.size());
            const qint64 startWant = qMax<qint64>(0, triggerAt - triggerPre);
            const qint64 endClamped = qMax<qint64>(startWant, endWant);
            m_data = m_data.mid(int(startWant), int(endClamped - startWant));
            rebuildEdges();
            ++m_dataVersion;
            emit dataReset();
            emit dataChanged();
            decode();
            setStatus(QStringLiteral("触发采集完成（直连） · D%1 · 预触发 %2% · %3 样本 · %4 ms")
                          .arg(m_triggerChannel)
                          .arg(triggerPre * 100 / qMax<qint64>(1, triggerPre + triggerPost))
                          .arg(sampleCount())
                          .arg(durationMs(), 0, 'f', 2));
        } else if (m_data.isEmpty()) {
            setStatus(QStringLiteral("采集失败：%1").arg(errText.isEmpty() ? QStringLiteral("未收到数据，请检查设备连接") : errText));
        } else {
            rebuildEdges();
            ++m_dataVersion;
            emit dataReset();
            emit dataChanged();
            decode();
            setStatus(QStringLiteral("%1 · 未触发 · %2 样本 · %3 ms（直连）")
                          .arg(wasStopping ? QStringLiteral("已停止采集") : QStringLiteral("采集结束"))
                          .arg(sampleCount())
                          .arg(durationMs(), 0, 'f', 2));
        }
    } else if (wasContinuous) {
        decode();
        if (m_data.isEmpty()) {
            setStatus(QStringLiteral("采集失败：%1").arg(errText.isEmpty() ? QStringLiteral("未收到数据，请检查设备连接") : errText));
        } else if (!errText.isEmpty()) {
            setStatus(QStringLiteral("采集中断（直连） · %1 样本 · %2 ms")
                          .arg(sampleCount())
                          .arg(durationMs(), 0, 'f', 2));
        } else {
            setStatus(QStringLiteral("%1 · %2 样本 · %3 ms（直连）")
                          .arg(wasStopping ? QStringLiteral("已停止采集") : QStringLiteral("连续采集已停止"))
                          .arg(sampleCount())
                          .arg(durationMs(), 0, 'f', 2));
        }
    } else {
        const QByteArray buf = m_captureBuffer;
        m_captureBuffer.clear();
        if (!buf.isEmpty()) {
            setData(buf);
            decode();
            setStatus(!errText.isEmpty()
                          ? QStringLiteral("采集不完整（直连） · %1 样本 · %2 ms")
                                .arg(sampleCount()).arg(durationMs(), 0, 'f', 2)
                          : QStringLiteral("%1 · %2 样本 · %3 ms（直连）")
                                .arg(wasStopping ? QStringLiteral("已停止采集") : QStringLiteral("采集完成"))
                                .arg(sampleCount())
                                .arg(durationMs(), 0, 'f', 2));
        } else {
            setStatus(QStringLiteral("采集失败：%1").arg(errText.isEmpty() ? QStringLiteral("未收到数据，请检查设备连接") : errText));
        }
    }
    emit stateChanged();
    emit configChanged();
}

void LogicManager::beginCapture(int mode)
{
    if (m_capturing || m_scanning)
        return;

    const bool continuous = (mode == 1);
    const bool triggered = (mode == 2);
    if (triggered && m_triggerChannel < 0)
        m_triggerChannel = 0;
    // 触发采样用软件预触发：跑连续流，本地检测触发边沿，再按比例裁剪触发点前后样本
    const bool streamTriggered = triggered && m_triggerChannel >= 0 && m_triggerChannel <= 7;

    m_demo = false;
    m_captureBuffer.clear();
    m_captureError.clear();
    m_stopping = false;
    m_continuous = continuous;
    m_capturing = true;
    m_triggerStream = streamTriggered;
    m_triggerFired = false;
    m_triggerKillSent = false;
    m_triggerSample = -1;
    m_triggerEdgeCursor = 0;
    m_triggerPreSamples = 0;
    m_triggerPostSamples = 0;
    if (streamTriggered) {
        const qint64 total = qMax<qint64>(1, qRound64(sampleRate() * captureTimeMs() / 1000.0));
        m_triggerPreSamples = total * triggerPrePercent() / 100;
        m_triggerPostSamples = qMax<qint64>(1, total - m_triggerPreSamples);
    }

    setData(QByteArray());
    m_items.clear();
    m_decoded.clear();
    emit decodedChanged();

    setStatus(continuous ? QStringLiteral("连续采集中...")
                         : (streamTriggered
                                ? QStringLiteral("等待触发条件（D%1 %2 · 预触发 %3%）...")
                                      .arg(m_triggerChannel)
                                      .arg(m_triggerEdge == 0 ? QStringLiteral("↑") : QStringLiteral("↓"))
                                      .arg(triggerPrePercent())
                                : QStringLiteral("正在采集数据...")));
    emit stateChanged();
    emit configChanged();

    // 优先使用 WinUSB 直连（无需 sigrok-cli 子进程）
    if (tryStartDirectCapture(continuous, streamTriggered))
        return;

    const QString exe = sigrokPath();
    if (exe.isEmpty()) {
        m_capturing = false;
        m_continuous = false;
        m_triggerStream = false;
        setStatus(QStringLiteral("采集失败：未检测到 USB 直连设备，且未找到 sigrok-cli.exe（tools/sigrok-cli）"));
        emit stateChanged();
        return;
    }

    if (!m_process) {
        m_process = new QProcess(this);
#ifdef Q_OS_WIN
        m_process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
            args->flags |= CREATE_NO_WINDOW;
        });
#endif
        connect(m_process, &QProcess::readyReadStandardOutput, this, &LogicManager::onCaptureReadyRead);
        connect(m_process, &QProcess::readyReadStandardError, this, &LogicManager::onCaptureErrorReady);
        connect(m_process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, &LogicManager::onCaptureFinished);
    }
    m_process->setWorkingDirectory(QFileInfo(exe).absolutePath());

    QStringList args;
    args << QStringLiteral("--driver=fx2lafw")
         << QStringLiteral("--config=samplerate=%1").arg(kRateConfigs.value(m_sampleRateIndex))
         << QStringLiteral("-O") << QStringLiteral("binary");
    if (continuous || streamTriggered)
        args << QStringLiteral("--continuous");
    else
        args << QStringLiteral("--time") << QString::number(kCaptureTimesMs.value(m_captureTimeIndex));

    m_process->start(exe, args, QIODevice::ReadOnly);
    if (!m_process->waitForStarted(3000)) {
        m_capturing = false;
        m_continuous = false;
        m_triggerStream = false;
        setStatus(QStringLiteral("启动采集失败：%1").arg(m_process->errorString()));
        emit stateChanged();
    }
}

void LogicManager::onCaptureReadyRead()
{
    if (!m_process)
        return;
    const QByteArray chunk = m_process->readAllStandardOutput();
    if (chunk.isEmpty())
        return;
    if (m_triggerStream) {
        if (m_data.size() + chunk.size() > kMaxContinuousSamples) {
            stopCapture();
            return;
        }
        appendChunk(chunk);
        ++m_dataVersion;
        emit dataChanged();
        scheduleDecode();
        checkSoftwareTrigger();
    } else if (m_continuous) {
        appendData(chunk);
        scheduleDecode();
    } else {
        m_captureBuffer += chunk;
    }
}

void LogicManager::checkSoftwareTrigger()
{
    if (!m_triggerStream || m_triggerChannel < 0 || m_triggerChannel > 7)
        return;
    if (!m_triggerFired) {
        const auto &edges = m_edges[m_triggerChannel];
        while (m_triggerEdgeCursor < size_t(edges.size())) {
            const quint32 e = edges.at(m_triggerEdgeCursor++);
            if (e == 0)
                continue;
            const bool rising = (bitAt(m_triggerChannel, qint64(e)) == 1);
            const bool match = (m_triggerEdge == 0) ? rising : !rising;
            if (match) {
                m_triggerFired = true;
                m_triggerSample = qint64(e);
                setStatus(QStringLiteral("已触发 D%1 %2 · 正在采集触发后数据...")
                              .arg(m_triggerChannel)
                              .arg(m_triggerEdge == 0 ? QStringLiteral("↑") : QStringLiteral("↓")));
                break;
            }
        }
    }
    if (!m_triggerFired) {
        // 未触发时只保留最近的预触发样本：
        // 超过 2 倍预触发量才批量丢弃一次（而不是每来一个数据块就裁剪+重建），
        // 长等待时既不会占用大量内存，也不会把 CPU 花在反复重建跳变表上。
        if (m_triggerPreSamples <= 0) {
            if (m_data.size() >= 65536) {
                m_data.clear();
                rebuildEdges();
                m_triggerEdgeCursor = 0;
            }
        } else if (qint64(m_data.size()) > m_triggerPreSamples * 2) {
            const int keep = int(m_triggerPreSamples);
            m_data.remove(0, m_data.size() - keep);
            rebuildEdges();
            m_triggerEdgeCursor = m_edges[m_triggerChannel].size();
        }
        return;
    }
    if (m_triggerFired && m_triggerSample >= 0 && !m_triggerKillSent
            && qint64(m_data.size()) >= m_triggerSample + m_triggerPostSamples) {
        m_triggerKillSent = true;
        if (m_directCapture && m_usbThread)
            m_usbThread->requestStop();
        else if (m_process)
            m_process->kill();
    }
}

void LogicManager::onCaptureErrorReady()
{
    if (!m_process)
        return;
    const QByteArray err = m_process->readAllStandardError();
    if (m_captureError.size() < 4096)
        m_captureError += err;
}

void LogicManager::onCaptureFinished(int exitCode, QProcess::ExitStatus status)
{
    Q_UNUSED(exitCode);
    Q_UNUSED(status);
    QByteArray rest;
    QByteArray err;
    if (m_process) {
        rest = m_process->readAllStandardOutput();
        err = m_captureError + m_process->readAllStandardError();
    }
    m_captureError.clear();
    const QString errText = QString::fromLocal8Bit(err).trimmed();

    const bool wasContinuous = m_continuous;
    const bool wasStopping = m_stopping;
    const bool wasTriggerStream = m_triggerStream;
    const bool triggerFired = m_triggerFired;
    const qint64 triggerAt = m_triggerSample;
    const qint64 triggerPre = m_triggerPreSamples;
    const qint64 triggerPost = m_triggerPostSamples;
    m_capturing = false;
    m_continuous = false;
    m_triggerStream = false;
    m_triggerFired = false;
    m_triggerKillSent = false;
    m_stopping = false;
    m_decodeTimer.stop();

    if (wasTriggerStream) {
        if (!rest.isEmpty() && m_data.size() + rest.size() <= kMaxContinuousSamples)
            appendChunk(rest);
        // 去掉连续流末尾可能附带的帧标记
        static const QByteArray kTrailer("FRAME-END\nFRAME-BEGIN\n");
        if (m_data.endsWith(kTrailer))
            m_data.chop(kTrailer.size());
        else if (m_data.endsWith("FRAME-END\n"))
            m_data.chop(10);
        else if (m_data.endsWith("FRAME-BEGIN\n"))
            m_data.chop(12);

        if (triggerFired && triggerAt >= 0) {
            const qint64 endWant = qMin<qint64>(triggerAt + triggerPost, m_data.size());
            const qint64 startWant = qMax<qint64>(0, triggerAt - triggerPre);
            const qint64 endClamped = qMax<qint64>(startWant, endWant);
            m_data = m_data.mid(int(startWant), int(endClamped - startWant));
            rebuildEdges();
            ++m_dataVersion;
            emit dataReset();
            emit dataChanged();
            decode();
            setStatus(QStringLiteral("触发采集完成 · D%1 · 预触发 %2% · %3 样本 · %4 ms")
                          .arg(m_triggerChannel)
                          .arg(triggerPre * 100 / qMax<qint64>(1, triggerPre + triggerPost))
                          .arg(sampleCount())
                          .arg(durationMs(), 0, 'f', 2));
        } else if (m_data.isEmpty()) {
            setStatus(QStringLiteral("采集失败：%1").arg(errText.isEmpty() ? QStringLiteral("未收到数据，请检查设备连接") : errText));
        } else {
            rebuildEdges();
            ++m_dataVersion;
            emit dataReset();
            emit dataChanged();
            decode();
            setStatus(QStringLiteral("%1 · 未触发 · %2 样本 · %3 ms")
                          .arg(wasStopping ? QStringLiteral("已停止采集") : QStringLiteral("采集结束"))
                          .arg(sampleCount())
                          .arg(durationMs(), 0, 'f', 2));
        }
    } else if (wasContinuous) {
        if (!rest.isEmpty())
            appendChunk(rest);
        // 连续模式结束时输出末尾带帧标记，去掉后重建跳变表
        static const QByteArray kTrailer("FRAME-END\nFRAME-BEGIN\n");
        bool chopped = false;
        if (m_data.endsWith(kTrailer)) {
            m_data.chop(kTrailer.size());
            chopped = true;
        } else if (m_data.endsWith("FRAME-END\n")) {
            m_data.chop(10);
            chopped = true;
        } else if (m_data.endsWith("FRAME-BEGIN\n")) {
            m_data.chop(12);
            chopped = true;
        }
        if (chopped) {
            rebuildEdges();
            ++m_dataVersion;
            emit dataChanged();
        }
        decode();
        if (m_data.isEmpty()) {
            setStatus(QStringLiteral("采集失败：%1").arg(errText.isEmpty() ? QStringLiteral("未收到数据，请检查设备连接") : errText));
        } else {
            const QString prefix = wasStopping ? QStringLiteral("已停止采集") : QStringLiteral("连续采集已停止");
            setStatus(QStringLiteral("%1 · %2 样本 · %3 ms")
                          .arg(prefix)
                          .arg(sampleCount())
                          .arg(durationMs(), 0, 'f', 2));
        }
    } else {
        QByteArray buf = m_captureBuffer + rest;
        m_captureBuffer.clear();
        buf = stripTrailer(buf);
        if (!buf.isEmpty()) {
            setData(buf);
            decode();
            setStatus(QStringLiteral("%1 · %2 样本 · %3 ms")
                          .arg(wasStopping ? QStringLiteral("已停止采集") : QStringLiteral("采集完成"))
                          .arg(buf.size())
                          .arg(durationMs(), 0, 'f', 2));
        } else {
            setStatus(QStringLiteral("采集失败：%1").arg(errText.isEmpty() ? QStringLiteral("未收到数据，请检查设备连接") : errText));
        }
    }
    emit stateChanged();
    emit configChanged();
}

void LogicManager::loadRawData(const QByteArray &data)
{
    m_demo = true;
    setData(data);
    decode();
    m_statusText = QStringLiteral("原始数据 · %1 样本 · %2 ms")
                       .arg(data.size()).arg(durationMs(), 0, 'f', 2);
    emit statusChanged();
}

void LogicManager::clear()
{
    if (m_capturing) {
        stopCapture();
        return;
    }
    setData(QByteArray());
    m_items.clear();
    m_decoded.clear();
    emit decodedChanged();
    setStatus(m_demo ? QStringLiteral("演示数据已清空") : QStringLiteral("已清空，等待采集"));
}

void LogicManager::setData(const QByteArray &data)
{
    m_data = data;
    rebuildEdges();
    ++m_dataVersion;
    emit dataReset();
    emit dataChanged();
}

void LogicManager::rebuildEdges()
{
    for (int ch = 0; ch < 8; ++ch)
        m_edges[ch].clear();
    const int n = m_data.size();
    if (n <= 0) {
        for (int ch = 0; ch < 8; ++ch)
            m_initial[ch] = false;
        return;
    }
    const quint8 *p = reinterpret_cast<const quint8 *>(m_data.constData());
    const quint8 first = p[0];
    for (int ch = 0; ch < 8; ++ch)
        m_initial[ch] = ((first >> ch) & 1) != 0;
    appendEdgesForSamples(p + 1, n - 1, 1u, first, m_edges);
}

void LogicManager::appendChunk(const QByteArray &chunk)
{
    if (chunk.isEmpty())
        return;
    const quint8 *p = reinterpret_cast<const quint8 *>(chunk.constData());
    const int n = chunk.size();
    if (m_data.isEmpty()) {
        const quint8 first = p[0];
        for (int ch = 0; ch < 8; ++ch) {
            m_initial[ch] = ((first >> ch) & 1) != 0;
            m_edges[ch].clear();
        }
        m_data = chunk;
        appendEdgesForSamples(p + 1, n - 1, 1u, first, m_edges);
        return;
    }
    const quint32 base = static_cast<quint32>(m_data.size());
    const quint8 prev = static_cast<quint8>(m_data.at(m_data.size() - 1));
    m_data.append(chunk);
    appendEdgesForSamples(p, n, base, prev, m_edges);
}

void LogicManager::appendData(const QByteArray &chunk)
{
    if (chunk.isEmpty())
        return;
    const int remaining = kMaxContinuousSamples - m_data.size();
    if (remaining <= 0) {
        stopCapture();
        return;
    }
    const bool overflow = chunk.size() > remaining;
    appendChunk(overflow ? chunk.left(remaining) : chunk);
    ++m_dataVersion;
    emit dataChanged();
    if (overflow) {
        m_stopping = true;
        if (m_directCapture && m_usbThread)
            m_usbThread->requestStop();
        else if (m_process)
            m_process->kill();
    }
}

void LogicManager::scheduleDecode()
{
    if (!m_decodeTimer.isActive())
        m_decodeTimer.start();
}

int LogicManager::bitAt(int ch, qint64 index) const
{
    if (index < 0 || index >= m_data.size())
        return 0;
    return (static_cast<quint8>(m_data.at(static_cast<int>(index))) >> ch) & 1;
}

// ===================== 协议解码 =====================

void LogicManager::decode()
{
    m_items.clear();
    if (!m_data.isEmpty()) {
        if (m_uartChannel >= 0 && m_uartChannel <= 7)
            decodeUart(m_uartChannel, baudRate(), m_uartEncoding);
        if (m_modbusChannel >= 0 && m_modbusChannel <= 7)
            decodeModbus(m_modbusChannel, baudRate());
        if (m_canChannel >= 0 && m_canChannel <= 7)
            decodeCan(m_canChannel, canBaudRate());
        if (m_linChannel >= 0 && m_linChannel <= 7)
            decodeLin(m_linChannel, baudRate());
        if (m_i2sWs >= 0 && m_i2sBclk >= 0 && m_i2sSd >= 0
                && m_i2sWs != m_i2sBclk && m_i2sBclk != m_i2sSd && m_i2sWs != m_i2sSd)
            decodeI2S(m_i2sWs, m_i2sBclk, m_i2sSd);
        if (m_jtagTck >= 0 && m_jtagTms >= 0)
            decodeJtag(m_jtagTck, m_jtagTms, m_jtagTdi, m_jtagTdo);
        if (m_swdClk >= 0 && m_swdIo >= 0 && m_swdClk != m_swdIo)
            decodeSwd(m_swdClk, m_swdIo);
        if (m_dmxChannel >= 0 && m_dmxChannel <= 7)
            decodeDmx(m_dmxChannel);
        if (m_hdlcChannel >= 0 && m_hdlcChannel <= 7)
            decodeHdlc(m_hdlcChannel, baudRate());
        if (m_midiChannel >= 0 && m_midiChannel <= 7)
            decodeMidi(m_midiChannel);
        if (m_smbusSda >= 0 && m_smbusScl >= 0 && m_smbusSda != m_smbusScl)
            decodeSmbus(m_smbusSda, m_smbusScl);
        if (m_oneWireChannel >= 0 && m_oneWireChannel <= 7)
            decodeOneWire(m_oneWireChannel);
        if (m_i2cSda >= 0 && m_i2cScl >= 0 && m_i2cSda != m_i2cScl)
            decodeI2C(m_i2cSda, m_i2cScl);
        if (m_spiClk >= 0 && (m_spiMosi >= 0 || m_spiMiso >= 0))
            decodeSPI(m_spiCs, m_spiClk, m_spiMosi, m_spiMiso);
    }
    std::stable_sort(m_items.begin(), m_items.end(), [](const DecodedItem &a, const DecodedItem &b) {
        return a.startSample < b.startSample;
    });
    rebuildDecodedList();
    emit decodedChanged();
}

void LogicManager::rebuildDecodedList()
{
    m_decoded.clear();
    const double sr = sampleRate();
    if (sr <= 0.0)
        return;
    const QString needle = m_search.trimmed();
    auto appendItem = [&](const DecodedItem &it) {
        QVariantMap m;
        m.insert(QStringLiteral("protocol"), it.protocol);
        m.insert(QStringLiteral("label"), it.label);
        m.insert(QStringLiteral("timeMs"), QString::number(it.startSample / sr * 1000.0, 'f', 3));
        m.insert(QStringLiteral("widthUs"), QString::number((it.endSample - it.startSample) / sr * 1e6, 'f', 1));
        m.insert(QStringLiteral("data"), it.text);
        m.insert(QStringLiteral("startSample"), static_cast<qulonglong>(it.startSample));
        m.insert(QStringLiteral("endSample"), static_cast<qulonglong>(it.endSample));
        m_decoded.append(m);
    };

    if (needle.isEmpty()) {
        const int total = m_items.size();
        const int start = qMax(0, total - kMaxDecodedRows);
        for (int i = start; i < total; ++i)
            appendItem(m_items.at(i));
    } else {
        for (const DecodedItem &it : m_items) {
            if (m_decoded.size() >= kMaxDecodedRows)
                break;
            if (it.text.contains(needle, Qt::CaseInsensitive)
                || it.label.contains(needle, Qt::CaseInsensitive)
                || it.protocol.contains(needle, Qt::CaseInsensitive))
                appendItem(it);
        }
    }
}

void LogicManager::setSearch(const QString &text)
{
    if (m_search == text)
        return;
    m_search = text;
    rebuildDecodedList();
    emit decodedChanged();
}

void LogicManager::decodeUart(int ch, int baud, int encoding)
{
    const double sr = sampleRate();
    if (baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 2.0)
        return;

    const UartFrameSpec spec = kUartFrames[qBound(0, m_uartFormatIndex, kUartFrameCount - 1)];
    const int dataBits = spec.dataBits;
    const int parity = spec.parity;
    const int stopBits = spec.stopBits;
    const int parityPos = 1 + dataBits;
    const int stopPos = 1 + dataBits + (parity ? 1 : 0);
    const int frameBits = stopPos + stopBits;
    const int valueMask = (1 << dataBits) - 1;

    const auto &edges = m_edges[ch];
    const qint64 n = m_data.size();
    QVector<DecodedItem> raw;
    qint64 lastProcessed = -1;
    for (quint32 e32 : edges) {
        const qint64 e = e32;
        if (e <= lastProcessed)
            continue;
        if (bitAt(ch, e) != 0)
            continue; // 仅处理下降沿（起始位）
        const qint64 mid = qRound64(e + bitSamples * 0.5);
        if (mid >= n || bitAt(ch, mid) != 0)
            continue;
        int val = 0;
        bool ok = true;
        for (int b = 0; b < dataBits; ++b) {
            const qint64 si = qRound64(e + bitSamples * (1.5 + b));
            if (si >= n) {
                ok = false;
                break;
            }
            val |= (bitAt(ch, si) << b);
        }
        val &= valueMask;
        if (ok && parity) {
            const qint64 pi = qRound64(e + bitSamples * (0.5 + parityPos));
            if (pi >= n) {
                ok = false;
            } else {
                int ones = 0;
                for (int b = 0; b < dataBits; ++b)
                    ones += (val >> b) & 1;
                const int expected = (parity == 1) ? (ones & 1) : ((ones & 1) ^ 1);
                if (bitAt(ch, pi) != expected)
                    ok = false; // 校验位不匹配：丢弃该字节
            }
        }
        qint64 lastStop = -1;
        if (ok) {
            for (int s = 0; s < stopBits; ++s) {
                lastStop = qRound64(e + bitSamples * (0.5 + stopPos + s));
                if (lastStop >= n || bitAt(ch, lastStop) != 1) {
                    ok = false;
                    break;
                }
            }
        }
        if (!ok)
            continue;
        DecodedItem it;
        it.protocol = QStringLiteral("UART");
        it.label = QStringLiteral("D%1").arg(ch);
        it.channel = ch;
        it.kind = QStringLiteral("uart");
        it.startSample = static_cast<quint64>(e);
        it.endSample = static_cast<quint64>(qRound64(e + bitSamples * frameBits));
        it.value = val;
        raw.append(it);
        lastProcessed = lastStop;
    }
    if (raw.isEmpty())
        return;

    if (encoding == 2) {
        for (DecodedItem &it : raw) {
            it.text = hexByte(it.value, true);
            m_items.append(it);
        }
        return;
    }

    int i = 0;
    while (i < raw.size()) {
        const int b = raw.at(i).value;
        int charLen = 1;
        if (encoding == 0) { // UTF-8
            if (b >= 0xF0 && b <= 0xF7) charLen = 4;
            else if (b >= 0xE0 && b <= 0xEF) charLen = 3;
            else if (b >= 0xC0 && b <= 0xDF) charLen = 2;
        } else { // GBK
            if (b >= 0x81 && b <= 0xFE) charLen = 2;
        }

        bool combined = false;
        if (charLen > 1 && i + charLen <= raw.size()) {
            bool adjacent = true;
            const double unit = qMax(1.0, double(raw.at(i).endSample - raw.at(i).startSample));
            for (int k = 1; k < charLen; ++k) {
                const double gap = double(raw.at(i + k).startSample) - double(raw.at(i + k - 1).endSample);
                if (gap > unit * 1.5) {
                    adjacent = false;
                    break;
                }
            }
            if (adjacent) {
                QByteArray bytes;
                for (int k = 0; k < charLen; ++k)
                    bytes.append(static_cast<char>(raw.at(i + k).value));
                QString decoded;
                if (encoding == 0) {
                    QStringDecoder dec(QStringConverter::Utf8);
                    decoded = dec(bytes);
                } else {
                    QStringDecoder dec(QStringConverter::System);
                    decoded = dec(bytes);
                }
                if (!decoded.isEmpty() && !decoded.contains(QChar::ReplacementCharacter)) {
                    DecodedItem it = raw.at(i);
                    it.endSample = raw.at(i + charLen - 1).endSample;
                    it.text = decoded;
                    m_items.append(it);
                    i += charLen;
                    combined = true;
                }
            }
        }
        if (!combined) {
            DecodedItem it = raw.at(i);
            it.text = escapeByte(it.value);
            m_items.append(it);
            ++i;
        }
    }
}

void LogicManager::decodeOneWire(int ch)
{
    const double sr = sampleRate();
    if (sr < 100000.0)
        return; // 采样率不足以分辨 1-Wire 时隙
    const double usPerSample = 1e6 / sr;
    const auto &edges = m_edges[ch];
    if (edges.isEmpty())
        return;
    const QString label = QStringLiteral("D%1").arg(ch);
    int bitCount = 0;
    int curByte = 0;
    quint64 byteStart = 0;
    bool expectPresence = false;
    quint64 resetEnd = 0;

    for (size_t i = 0; i < edges.size(); ++i) {
        const quint64 e0 = edges[i];
        if (bitAt(ch, static_cast<qint64>(e0)) != 0)
            continue; // 只从下降沿开始看一个低电平脉冲
        if (i + 1 >= edges.size())
            break;
        const quint64 e1 = edges[i + 1];
        if (bitAt(ch, static_cast<qint64>(e1)) == 0)
            continue;
        ++i; // 跳过配对上升沿
        const double lowUs = double(e1 - e0) * usPerSample;

        if (lowUs >= 300.0) {
            // Reset 脉冲：结束当前字节，等待从机的 Presence 脉冲
            bitCount = 0;
            curByte = 0;
            DecodedItem it;
            it.protocol = QStringLiteral("1-Wire");
            it.label = label;
            it.channel = ch;
            it.kind = QStringLiteral("reset");
            it.startSample = e0;
            it.endSample = e1;
            it.text = QStringLiteral("R");
            m_items.append(it);
            expectPresence = true;
            resetEnd = e1;
            continue;
        }
        if (expectPresence) {
            expectPresence = false;
            const double gapUs = double(e0 - resetEnd) * usPerSample;
            if (gapUs <= 120.0 && lowUs >= 30.0) {
                DecodedItem it;
                it.protocol = QStringLiteral("1-Wire");
                it.label = label;
                it.channel = ch;
                it.kind = QStringLiteral("presence");
                it.startSample = e0;
                it.endSample = e1;
                it.text = QStringLiteral("P");
                m_items.append(it);
                continue;
            }
        }
        // 数据时隙：标准速率下低电平 ≥30 µs 为 0，否则为 1（LSB 先行）
        const int bit = (lowUs >= 30.0) ? 0 : 1;
        if (bitCount == 0)
            byteStart = e0;
        curByte |= (bit << bitCount);
        ++bitCount;
        if (bitCount == 8) {
            DecodedItem it;
            it.protocol = QStringLiteral("1-Wire");
            it.label = label;
            it.channel = ch;
            it.kind = QStringLiteral("data");
            it.value = curByte;
            it.startSample = byteStart;
            it.endSample = e1;
            it.text = hexByte(curByte, true);
            m_items.append(it);
            bitCount = 0;
            curByte = 0;
        }
    }
}

void LogicManager::decodeI2C(int sdaCh, int sclCh)
{
    struct Ev {
        quint32 index;
        int type; // 0 = sda, 1 = scl
        int state;
    };
    QVector<Ev> events;
    const auto &sdaEdges = m_edges[sdaCh];
    const auto &sclEdges = m_edges[sclCh];
    events.reserve(sdaEdges.size() + sclEdges.size());
    for (quint32 e : sdaEdges)
        events.append({e, 0, bitAt(sdaCh, e)});
    for (quint32 e : sclEdges)
        events.append({e, 1, bitAt(sclCh, e)});
    std::stable_sort(events.begin(), events.end(), [](const Ev &a, const Ev &b) {
        if (a.index != b.index)
            return a.index < b.index;
        return a.type > b.type; // 同一采样点：SCL 边沿先于 SDA 变化
    });

    int sda = initialBit(sdaCh) ? 1 : 0;
    int scl = initialBit(sclCh) ? 1 : 0;
    bool inTransaction = false;
    int bitCount = 0;
    int curByte = 0;
    quint64 startByteSample = 0;

    const QString label = QStringLiteral("D%1").arg(sdaCh);
    for (const Ev &ev : events) {
        if (ev.type == 0) sda = ev.state; else scl = ev.state;
        const quint64 idx = ev.index;
        if (ev.type == 0 && ev.state == 0 && scl == 1) {
            inTransaction = true;
            bitCount = 0;
            curByte = 0;
            DecodedItem it;
            it.protocol = QStringLiteral("I2C");
            it.label = label;
            it.channel = sdaCh;
            it.kind = QStringLiteral("start");
            it.startSample = idx > 10 ? idx - 10 : 0;
            it.endSample = idx + 10;
            it.text = QStringLiteral("S");
            m_items.append(it);
        } else if (ev.type == 0 && ev.state == 1 && scl == 1) {
            if (inTransaction) {
                inTransaction = false;
                DecodedItem it;
                it.protocol = QStringLiteral("I2C");
                it.label = label;
                it.channel = sdaCh;
                it.kind = QStringLiteral("stop");
                it.startSample = idx > 10 ? idx - 10 : 0;
                it.endSample = idx + 10;
                it.text = QStringLiteral("P");
                m_items.append(it);
            }
        } else if (ev.type == 1 && ev.state == 1 && inTransaction) {
            if (bitCount == 0)
                startByteSample = idx;
            if (bitCount < 8) {
                curByte = (curByte << 1) | sda;
                ++bitCount;
            } else {
                const bool ack = (sda == 0);
                DecodedItem it;
                it.protocol = QStringLiteral("I2C");
                it.label = label;
                it.channel = sdaCh;
                it.kind = QStringLiteral("data");
                it.value = curByte;
                it.startSample = startByteSample;
                it.endSample = idx;
                it.text = hexByte(curByte, true) + (ack ? QStringLiteral(" (A)") : QStringLiteral(" (N)"));
                m_items.append(it);
                bitCount = 0;
                curByte = 0;
            }
        }
    }
}

void LogicManager::decodeSPI(int csCh, int clkCh, int mosiCh, int misoCh)
{
    struct Ev {
        quint32 index;
        int type; // 0 = cs, 1 = clk
        int state;
    };
    QVector<Ev> events;
    if (csCh >= 0) {
        for (quint32 e : m_edges[csCh])
            events.append({e, 0, bitAt(csCh, e)});
    }
    for (quint32 e : m_edges[clkCh])
        events.append({e, 1, bitAt(clkCh, e)});
    std::stable_sort(events.begin(), events.end(), [](const Ev &a, const Ev &b) {
        if (a.index != b.index)
            return a.index < b.index;
        return a.type < b.type;
    });

    int cs = csCh >= 0 ? (initialBit(csCh) ? 1 : 0) : 0;
    int bitCount = 0;
    int mosiByte = 0;
    int misoByte = 0;
    quint64 startByteSample = 0;
    const int overlay = mosiCh >= 0 ? mosiCh : (misoCh >= 0 ? misoCh : clkCh);
    const QString label = QStringLiteral("D%1").arg(overlay);
    // SPI 模式 0..3 决定采样沿：CPHA=0 在首个跳变沿采样，CPHA=1 在第二个跳变沿采样
    const int spiMode = qBound(0, m_spiMode, 3);
    const int cpol = (spiMode >> 1) & 1;
    const int cpha = spiMode & 1;
    const int sampleClkLevel = (cpha == 0) ? (1 - cpol) : cpol;

    for (const Ev &ev : events) {
        if (ev.type == 0) {
            cs = ev.state;
            if (cs == 1)
                bitCount = 0;
        } else {
            const int clk = ev.state;
            if (cs == 0 && clk == sampleClkLevel) {
                if (bitCount == 0)
                    startByteSample = ev.index;
                const int mosi = mosiCh >= 0 ? bitAt(mosiCh, ev.index) : 0;
                const int miso = misoCh >= 0 ? bitAt(misoCh, ev.index) : 0;
                mosiByte = (mosiByte << 1) | mosi;
                misoByte = (misoByte << 1) | miso;
                ++bitCount;
                if (bitCount == 8) {
                    DecodedItem it;
                    it.protocol = QStringLiteral("SPI");
                    it.label = label;
                    it.channel = overlay;
                    it.kind = QStringLiteral("data");
                    it.value = mosiByte;
                    it.startSample = startByteSample;
                    it.endSample = ev.index;
                    it.text = QStringLiteral("M:%1 S:%2").arg(byteText(mosiByte), byteText(misoByte));
                    m_items.append(it);
                    bitCount = 0;
                    mosiByte = 0;
                    misoByte = 0;
                }
            }
        }
    }
}

void LogicManager::decodeModbus(int ch, int baud)
{
    const double sr = sampleRate();
    if (baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 2.0)
        return;
    const UartFrameSpec spec = kUartFrames[qBound(0, m_uartFormatIndex, kUartFrameCount - 1)];
    const int dataBits = spec.dataBits;
    const int parity = spec.parity;
    const int stopBits = spec.stopBits;
    const int parityPos = 1 + dataBits;
    const int stopPos = 1 + dataBits + (parity ? 1 : 0);
    const int frameBits = stopPos + stopBits;
    const int valueMask = (1 << dataBits) - 1;
    const auto &edges = m_edges[ch];
    const qint64 n = m_data.size();

    struct MbByte {
        quint8 value;
        qint64 start;
        qint64 end;
    };
    QVector<MbByte> bytes;
    qint64 lastProcessed = -1;
    for (quint32 e32 : edges) {
        const qint64 e = e32;
        if (e <= lastProcessed)
            continue;
        if (bitAt(ch, e) != 0)
            continue;
        const qint64 mid = qRound64(e + bitSamples * 0.5);
        if (mid >= n || bitAt(ch, mid) != 0)
            continue;
        int val = 0;
        bool ok = true;
        for (int b = 0; b < dataBits; ++b) {
            const qint64 si = qRound64(e + bitSamples * (1.5 + b));
            if (si >= n) {
                ok = false;
                break;
            }
            val |= (bitAt(ch, si) << b);
        }
        val &= valueMask;
        if (ok && parity) {
            const qint64 pi = qRound64(e + bitSamples * (0.5 + parityPos));
            if (pi >= n) {
                ok = false;
            } else {
                int ones = 0;
                for (int b = 0; b < dataBits; ++b)
                    ones += (val >> b) & 1;
                const int expected = (parity == 1) ? (ones & 1) : ((ones & 1) ^ 1);
                if (bitAt(ch, pi) != expected)
                    ok = false;
            }
        }
        qint64 lastStop = -1;
        if (ok) {
            for (int s = 0; s < stopBits; ++s) {
                lastStop = qRound64(e + bitSamples * (0.5 + stopPos + s));
                if (lastStop >= n || bitAt(ch, lastStop) != 1) {
                    ok = false;
                    break;
                }
            }
        }
        if (!ok)
            continue;
        MbByte mb;
        mb.value = static_cast<quint8>(val & 0xFF);
        mb.start = e;
        mb.end = qRound64(e + bitSamples * frameBits);
        bytes.append(mb);
        lastProcessed = lastStop;
    }
    if (bytes.isEmpty())
        return;

    const QString label = QStringLiteral("D%1").arg(ch);
    const double gapLimit = 3.5 * frameBits * bitSamples; // Modbus RTU 帧间隔 ≥ 3.5 字符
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
    auto flush = [&](int from, int to) {
        const int len = to - from;
        if (len < 4 || len > 256)
            return;
        QByteArray frame;
        frame.reserve(len);
        for (int i = from; i < to; ++i)
            frame.append(static_cast<char>(bytes.at(i).value));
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
        DecodedItem it;
        it.protocol = QStringLiteral("Modbus");
        it.label = label;
        it.channel = ch;
        it.kind = QStringLiteral("modbus");
        it.startSample = static_cast<quint64>(bytes.at(from).start);
        it.endSample = static_cast<quint64>(bytes.at(to - 1).end);
        it.value = addr;
        it.valid = ok;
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
        m_items.append(it);
    };

    int groupStart = 0;
    for (int i = 1; i < bytes.size(); ++i) {
        const double gap = double(bytes.at(i).start - bytes.at(i - 1).end);
        if (gap > gapLimit) {
            flush(groupStart, i);
            groupStart = i;
        }
    }
    flush(groupStart, bytes.size());
}

void LogicManager::decodeCan(int ch, int baud)
{
    const double sr = sampleRate();
    if (baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 4.0)
        return; // 采样率至少为波特率的 4 倍
    const qint64 n = m_data.size();
    if (n < qint64(bitSamples * 20))
        return;
    const auto &edges = m_edges[ch];
    const QString label = QStringLiteral("D%1").arg(ch);

    auto decodeAt = [&](qint64 startSample, QString *text, int *idOut, bool *validOut, qint64 *endSample) -> bool {
        auto readBit = [&](qint64 rawIdx) -> int {
            const qint64 s = startSample + qRound64(rawIdx * bitSamples + bitSamples * 0.5);
            if (s < 0 || s >= n)
                return -1;
            return bitAt(ch, s);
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
            if (b < 0)
                return false;
            if (b == last)
                ++same;
            else {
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
        const int ackSlot = readBit(rawIdx++);
        Q_UNUSED(ackSlot);
        const int ackDelim = readBit(rawIdx++);
        bool eofOk = true;
        for (int i = 0; i < 7; ++i) {
            if (readBit(rawIdx++) != 1) {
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
    };

    int i = 0;
    while (i < edges.size()) {
        const qint64 e = edges.at(i++);
        if (bitAt(ch, e) != 0)
            continue; // 仅从下降沿（显性位起点）尝试
        const qint64 prevSample = e - qRound64(bitSamples * 0.5);
        if (prevSample < 0 || bitAt(ch, prevSample) != 1)
            continue; // SOF 前应为隐性空闲
        QString text;
        int id = 0;
        bool valid = false;
        qint64 endS = e;
        if (decodeAt(e, &text, &id, &valid, &endS)) {
            DecodedItem it;
            it.protocol = QStringLiteral("CAN");
            it.label = label;
            it.channel = ch;
            it.kind = QStringLiteral("can");
            it.startSample = static_cast<quint64>(e);
            it.endSample = static_cast<quint64>(qMin(endS, n - 1));
            it.value = id;
            it.valid = valid;
            it.text = text;
            m_items.append(it);
            while (i < edges.size() && qint64(edges.at(i)) <= endS)
                ++i;
        }
    }
}

void LogicManager::decodeLin(int ch, int baud)
{
    const double sr = sampleRate();
    if (baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 4.0)
        return;
    const qint64 n = m_data.size();
    const auto &edges = m_edges[ch];
    const QString label = QStringLiteral("D%1").arg(ch);

    struct LinBreak {
        qint64 start;
        qint64 end;
    };
    QVector<LinBreak> breaks;
    for (size_t idx = 0; idx < edges.size();) {
        const qint64 e = edges.at(idx);
        if (bitAt(ch, e) != 0) {
            ++idx;
            continue;
        }
        if (idx + 1 >= edges.size())
            break;
        const qint64 r = edges.at(idx + 1);
        if (bitAt(ch, r) != 1) {
            idx += 2;
            continue;
        }
        if (double(r - e) >= 11.0 * bitSamples)
            breaks.append({e, r});
        idx += 2;
    }
    if (breaks.isEmpty())
        return;

    auto sampleByteAt = [&](qint64 startSample, int *outValue, qint64 *outEnd) -> bool {
        const qint64 mid = qRound64(startSample + bitSamples * 0.5);
        if (mid >= n || bitAt(ch, mid) != 0)
            return false;
        int val = 0;
        for (int i = 0; i < 8; ++i) {
            const qint64 s = qRound64(startSample + bitSamples * (1.5 + i));
            if (s >= n)
                return false;
            if (bitAt(ch, s))
                val |= (1 << i);
        }
        const qint64 stop = qRound64(startSample + bitSamples * 9.5);
        if (stop >= n || bitAt(ch, stop) != 1)
            return false;
        *outValue = val;
        *outEnd = stop;
        return true;
    };

    for (int bi = 0; bi < breaks.size(); ++bi) {
        const LinBreak &br = breaks.at(bi);
        const qint64 regionEnd = (bi + 1 < breaks.size()) ? breaks.at(bi + 1).start : n;
        struct LinByte {
            int value;
            qint64 start;
            qint64 end;
        };
        QVector<LinByte> bytes;
        size_t ei = 0;
        while (ei < edges.size() && edges.at(ei) < quint32(br.end))
            ++ei;
        qint64 cursor = br.end;
        while (ei < edges.size()) {
            const qint64 e = edges.at(ei);
            if (e >= regionEnd)
                break;
            if (bitAt(ch, e) != 0 || e < cursor) {
                ++ei;
                continue;
            }
            int val = 0;
            qint64 endS = 0;
            if (sampleByteAt(e, &val, &endS)) {
                bytes.append({val, e, endS});
                cursor = endS;
                while (ei < edges.size() && edges.at(ei) <= quint32(endS))
                    ++ei;
            } else {
                ++ei;
            }
        }
        if (bytes.size() < 4 || bytes.at(0).value != 0x55)
            continue; // 需要 Sync 0x55 + PID + 至少 1 数据 + 校验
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
            continue;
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
        DecodedItem it;
        it.protocol = QStringLiteral("LIN");
        it.label = label;
        it.channel = ch;
        it.kind = QStringLiteral("lin");
        it.startSample = static_cast<quint64>(br.start);
        it.endSample = static_cast<quint64>(qMin(bytes.at(total - 1).end + qRound64(bitSamples * 0.5), n - 1));
        it.value = id;
        it.valid = pidOk && (classicOk || enhancedOk);
        QString text = QStringLiteral("ID %1 · 数据 %2 · %3")
                           .arg(QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(2, QLatin1Char('0')),
                                dataHex.join(QLatin1Char(' ')),
                                enhancedOk ? QStringLiteral("校验 OK（增强）")
                                           : (classicOk ? QStringLiteral("校验 OK（经典）")
                                                        : QStringLiteral("校验错误 0x") + QString::number(checksum, 16).toUpper().rightJustified(2, QLatin1Char('0'))));
        if (!pidOk)
            text = QStringLiteral("PID 校验错误 · ") + text;
        it.text = text;
        m_items.append(it);
    }
}

void LogicManager::decodeI2S(int wsCh, int bclkCh, int sdCh)
{
    const int wordBits = m_i2sWordIndex == 0 ? 16 : (m_i2sWordIndex == 1 ? 24 : 32);
    const bool leftJustified = (m_i2sFormatIndex == 1);
    struct Ev {
        quint32 index;
        int type; // 0 = WS, 1 = BCLK 上升沿
        int state;
    };
    QVector<Ev> events;
    for (quint32 e : m_edges[wsCh])
        events.append({e, 0, bitAt(wsCh, e)});
    for (quint32 e : m_edges[bclkCh]) {
        if (bitAt(bclkCh, e) == 1)
            events.append({e, 1, 1});
    }
    std::stable_sort(events.begin(), events.end(), [](const Ev &a, const Ev &b) {
        if (a.index != b.index)
            return a.index < b.index;
        return a.type < b.type; // WS 变化先于同点 BCLK
    });
    int ws = initialBit(wsCh) ? 1 : 0;
    bool haveWord = false;
    bool skippedFirst = false;
    int bitPos = 0;
    quint32 word = 0;
    int wordChannel = ws;
    quint64 wordStart = 0;
    const QString label = QStringLiteral("D%1").arg(sdCh);
    for (const Ev &ev : events) {
        if (ev.type == 0) {
            ws = ev.state;
            wordChannel = ws;
            word = 0;
            bitPos = 0;
            haveWord = true;
            skippedFirst = false;
            wordStart = ev.index;
            continue;
        }
        if (!haveWord)
            continue;
        if (!leftJustified && !skippedFirst) {
            skippedFirst = true; // 标准 I2S：WS 变化后第一个时钟位为上一字 LSB，跳过
            continue;
        }
        const int bit = sdCh >= 0 ? bitAt(sdCh, ev.index) : 0;
        word = (word << 1) | quint32(bit);
        ++bitPos;
        if (bitPos >= wordBits) {
            const quint32 mask = (wordBits >= 32) ? 0xFFFFFFFFu : ((1u << wordBits) - 1u);
            const quint32 w = word & mask;
            qint32 signedVal = 0;
            if (wordBits >= 32) {
                signedVal = static_cast<qint32>(w);
            } else if (w & (1u << (wordBits - 1))) {
                signedVal = static_cast<qint32>(w | ~mask);
            } else {
                signedVal = static_cast<qint32>(w);
            }
            const int hexDigits = wordBits / 4;
            DecodedItem it;
            it.protocol = QStringLiteral("I2S");
            it.label = label;
            it.channel = sdCh;
            it.kind = QStringLiteral("i2s");
            it.startSample = wordStart;
            it.endSample = ev.index;
            it.value = signedVal;
            it.valid = true;
            it.text = QStringLiteral("%1 0x%2 (%3)")
                          .arg(wordChannel ? QStringLiteral("R") : QStringLiteral("L"),
                               QString::number(w, 16).toUpper().rightJustified(hexDigits, QLatin1Char('0')))
                          .arg(signedVal);
            m_items.append(it);
            haveWord = false;
        }
    }
}

void LogicManager::decodeJtag(int tckCh, int tmsCh, int tdiCh, int tdoCh)
{
    auto nextState = [](int s, int tms) -> int {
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
    };
    const QString label = QStringLiteral("D%1").arg(tckCh);
    int state = 0; // Test-Logic-Reset
    int bitCount = 0;
    quint64 tdiVal = 0, tdoVal = 0;
    quint64 startSample = 0;
    bool shifting = false;
    for (quint32 e : m_edges[tckCh]) {
        if (bitAt(tckCh, e) != 1)
            continue; // 仅在 TCK 上升沿采样
        const int tms = bitAt(tmsCh, e);
        if (state == 4 || state == 11) {
            if (!shifting) {
                shifting = true;
                bitCount = 0;
                tdiVal = 0;
                tdoVal = 0;
                startSample = e;
            }
            const int tdi = tdiCh >= 0 ? bitAt(tdiCh, e) : 0;
            const int tdo = tdoCh >= 0 ? bitAt(tdoCh, e) : 0;
            if (bitCount < 64) {
                tdiVal |= (quint64(tdi) << bitCount);
                tdoVal |= (quint64(tdo) << bitCount);
            }
            ++bitCount;
            const int next = nextState(state, tms);
            if (next != 4 && next != 11) {
                DecodedItem it;
                it.protocol = QStringLiteral("JTAG");
                it.label = label;
                it.channel = tckCh;
                it.kind = QStringLiteral("jtag");
                it.startSample = startSample;
                it.endSample = e;
                it.valid = true;
                const QString tdiHex = QStringLiteral("0x") + QString::number(tdiVal, 16).toUpper();
                if (state == 11) {
                    it.value = int(tdiVal & 0xFFFF);
                    it.text = QStringLiteral("IR 0x%1 (%2 位)")
                                  .arg(QString::number(tdiVal, 16).toUpper(), QString::number(bitCount));
                } else {
                    it.value = int(tdiVal & 0xFFFF);
                    it.text = QStringLiteral("DR TDI=%1 TDO=%2 (%3 位)")
                                  .arg(tdiHex,
                                       QStringLiteral("0x") + QString::number(tdoVal, 16).toUpper(),
                                       QString::number(bitCount));
                }
                m_items.append(it);
                shifting = false;
            }
            state = next;
            continue;
        }
        const int next = nextState(state, tms);
        if ((next == 4 || next == 11) && state != next) {
            shifting = false;
        }
        state = next;
    }
}

void LogicManager::decodeSwd(int clkCh, int ioCh)
{
    QVector<int> bits;
    QVector<quint32> times;
    for (quint32 e : m_edges[clkCh]) {
        if (bitAt(clkCh, e) != 1)
            continue;
        bits.append(bitAt(ioCh, e));
        times.append(e);
    }
    const QString label = QStringLiteral("D%1").arg(ioCh);
    int i = 0;
    while (i + 8 <= bits.size()) {
        if (bits.at(i) == 1 && bits.at(i + 6) == 0 && bits.at(i + 7) == 1) {
            const int apndp = bits.at(i + 1);
            const int rnw = bits.at(i + 2);
            const int a2 = bits.at(i + 3);
            const int a3 = bits.at(i + 4);
            const int parity = bits.at(i + 5);
            if ((apndp ^ rnw ^ a2 ^ a3) == parity) {
                const quint64 startSample = times.at(i);
                int j = i + 8 + 1; // 跳过 8 位请求 + 1 位 turnaround
                if (j + 3 > bits.size())
                    break;
                const int ack = bits.at(j) | (bits.at(j + 1) << 1) | (bits.at(j + 2) << 2);
                j += 3;
                QString ackText = QStringLiteral("无应答");
                if (ack == 1) ackText = QStringLiteral("OK");
                else if (ack == 2) ackText = QStringLiteral("WAIT");
                else if (ack == 4) ackText = QStringLiteral("FAULT");
                quint32 dataVal = 0;
                bool hasData = false;
                if (ack == 1) {
                    if (rnw)
                        ++j; // 读操作数据前有 1 位 turnaround
                    if (j + 33 <= bits.size()) {
                        dataVal = 0;
                        int ones = 0;
                        for (int k = 0; k < 32; ++k) {
                            const int b = bits.at(j + k);
                            dataVal |= (quint32(b) << k);
                            ones += b;
                        }
                        const int parBit = bits.at(j + 32);
                        hasData = ((ones + parBit) % 2) == 0;
                        j += 33;
                        if (!rnw)
                            ++j; // 写操作数据后 turnaround
                    }
                }
                DecodedItem it;
                it.protocol = QStringLiteral("SWD");
                it.label = label;
                it.channel = ioCh;
                it.kind = QStringLiteral("swd");
                it.startSample = startSample;
                it.endSample = (j - 1 < times.size() && j > 0) ? times.at(j - 1) : startSample;
                it.valid = (ack == 1);
                it.value = int(dataVal & 0xFFFF);
                QString text = QStringLiteral("SWD %1 %2 A[3:2]=%3 · %4")
                                   .arg(rnw ? QStringLiteral("读") : QStringLiteral("写"),
                                        apndp ? QStringLiteral("AP") : QStringLiteral("DP"),
                                        QString::number((a3 << 1) | a2))
                                   .arg(ackText);
                if (ack == 1 && hasData)
                    text += QStringLiteral(" · 0x") + QString::number(dataVal, 16).toUpper().rightJustified(8, QLatin1Char('0'));
                it.text = text;
                m_items.append(it);
                i = j;
                continue;
            }
        }
        ++i;
    }
}

void LogicManager::decodeDmx(int ch)
{
    const double sr = sampleRate();
    const double bitSamples = sr / 250000.0; // DMX512 固定 250 kbps
    if (bitSamples < 4.0)
        return;
    const double usPerSample = 1e6 / sr;
    const qint64 n = m_data.size();
    const auto &edges = m_edges[ch];
    struct DmxBreak {
        qint64 start;
        qint64 end;
    };
    QVector<DmxBreak> breaks;
    for (size_t idx = 0; idx < edges.size();) {
        const qint64 e = edges.at(idx);
        if (bitAt(ch, e) != 0) {
            ++idx;
            continue;
        }
        if (idx + 1 >= edges.size())
            break;
        const qint64 r = edges.at(idx + 1);
        if (bitAt(ch, r) == 1 && double(r - e) * usPerSample >= 80.0)
            breaks.append({e, r});
        idx += 2;
    }
    if (breaks.isEmpty())
        return;
    const QString label = QStringLiteral("D%1").arg(ch);
    for (int bi = 0; bi < breaks.size(); ++bi) {
        const qint64 regionEnd = (bi + 1 < breaks.size()) ? breaks.at(bi + 1).start : n;
        const QVector<SampledUartByte> bytes = sampleUart8N1Bytes(m_data, ch, edges, bitSamples, breaks.at(bi).end, regionEnd);
        if (bytes.isEmpty())
            continue;
        const int startCode = bytes.at(0).value;
        QStringList slotTexts;
        const int slotCount = bytes.size() - 1;
        for (int i = 1; i < bytes.size() && slotTexts.size() < 8; ++i)
            slotTexts << QStringLiteral("%1").arg(bytes.at(i).value, 2, 16, QLatin1Char('0')).toUpper();
        DecodedItem it;
        it.protocol = QStringLiteral("DMX512");
        it.label = label;
        it.channel = ch;
        it.kind = QStringLiteral("dmx");
        it.startSample = static_cast<quint64>(breaks.at(bi).start);
        it.endSample = static_cast<quint64>(bytes.last().end);
        it.value = startCode;
        it.valid = true;
        it.text = QStringLiteral("起始码 0x%1 · %2 槽%3")
                      .arg(QString::number(startCode, 16).toUpper().rightJustified(2, QLatin1Char('0')))
                      .arg(slotCount)
                      .arg(slotCount > 0 ? QStringLiteral(": ") + slotTexts.join(QLatin1Char(' ')) + (slotCount > 8 ? QStringLiteral(" …") : QString())
                                         : QString());
        m_items.append(it);
    }
}

void LogicManager::decodeHdlc(int ch, int baud)
{
    const double sr = sampleRate();
    if (baud <= 0 || sr <= 0.0)
        return;
    const double bitSamples = sr / baud;
    if (bitSamples < 2.0)
        return;
    const QVector<SampledUartByte> bytes = sampleUart8N1Bytes(m_data, ch, m_edges[ch], bitSamples);
    const QString label = QStringLiteral("D%1").arg(ch);
    bool inFrame = false;
    bool escape = false;
    QVector<quint8> frame;
    qint64 frameStart = 0;
    qint64 frameEnd = 0;
    auto crc16 = [](const QVector<quint8> &data, int len) {
        quint16 crc = 0xFFFF;
        for (int i = 0; i < len; ++i) {
            crc ^= data.at(i);
            for (int k = 0; k < 8; ++k)
                crc = (crc & 1) ? quint16((crc >> 1) ^ 0x8408) : quint16(crc >> 1);
        }
        return crc;
    };
    auto flushFrame = [&]() {
        if (frame.size() < 2) {
            frame.clear();
            inFrame = false;
            escape = false;
            return;
        }
        const bool fcsOk = (crc16(frame, frame.size()) == 0xF0B8);
        DecodedItem it;
        it.protocol = QStringLiteral("HDLC/PPP");
        it.label = label;
        it.channel = ch;
        it.kind = QStringLiteral("hdlc");
        it.startSample = static_cast<quint64>(frameStart);
        it.endSample = static_cast<quint64>(frameEnd);
        it.valid = fcsOk;
        QString text;
        if (frame.size() >= 4 && frame.at(0) == 0xFF && frame.at(1) == 0x03) {
            const int proto = (int(frame.at(2)) << 8) | frame.at(3);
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
                       .arg(frame.size());
        } else {
            text = QStringLiteral("HDLC 地址 0x%1 控制 0x%2 · %3 字节")
                       .arg(QString::number(frame.at(0), 16).toUpper().rightJustified(2, QLatin1Char('0')))
                       .arg(QString::number(frame.at(1), 16).toUpper().rightJustified(2, QLatin1Char('0')))
                       .arg(frame.size());
        }
        text += fcsOk ? QStringLiteral(" · FCS OK") : QStringLiteral(" · FCS 错误");
        it.text = text;
        m_items.append(it);
        frame.clear();
        inFrame = false;
        escape = false;
    };
    for (const SampledUartByte &b : bytes) {
        const quint8 v = static_cast<quint8>(b.value);
        if (v == 0x7E) {
            if (inFrame)
                flushFrame();
            inFrame = true;
            escape = false;
            frame.clear();
            frameStart = b.start;
            continue;
        }
        if (!inFrame)
            continue;
        if (escape) {
            frame.append(static_cast<quint8>(v ^ 0x20));
            escape = false;
            frameEnd = b.end;
            continue;
        }
        if (v == 0x7D) {
            escape = true;
            continue;
        }
        frame.append(v);
        frameEnd = b.end;
    }
    if (inFrame) {
        bool hadEscape = escape;
        escape = false;
        if (!hadEscape)
            flushFrame();
    }
}

void LogicManager::decodeMidi(int ch)
{
    const double sr = sampleRate();
    const double bitSamples = sr / 31250.0; // MIDI 固定 31250 bps 8N1
    if (bitSamples < 2.0)
        return;
    const QVector<SampledUartByte> bytes = sampleUart8N1Bytes(m_data, ch, m_edges[ch], bitSamples);
    const QString label = QStringLiteral("D%1").arg(ch);
    int status = 0;
    QVector<int> data;
    qint64 msgStart = 0;
    int sysexLen = 0;
    auto dataLen = [](int st) -> int {
        const int hi = st & 0xF0;
        if (hi == 0xC0 || hi == 0xD0) return 1;
        if (hi >= 0x80 && hi <= 0xE0) return 2;
        if (st == 0xF1 || st == 0xF3) return 1;
        if (st == 0xF2) return 2;
        return 0;
    };
    auto emitMsg = [&](int st, const QVector<int> &d, qint64 start, qint64 end) {
        if (d.size() < dataLen(st))
            return;
        const int chn = (st & 0x0F) + 1;
        QString text;
        switch (st & 0xF0) {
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
        DecodedItem it;
        it.protocol = QStringLiteral("MIDI");
        it.label = label;
        it.channel = ch;
        it.kind = QStringLiteral("midi");
        it.startSample = static_cast<quint64>(start);
        it.endSample = static_cast<quint64>(end);
        it.value = st;
        it.valid = true;
        it.text = text;
        m_items.append(it);
    };
    for (const SampledUartByte &sb : bytes) {
        const int b = sb.value;
        if (b & 0x80) {
            if (b >= 0xF8) { // 实时消息可插入任意位置
                DecodedItem it;
                it.protocol = QStringLiteral("MIDI");
                it.label = label;
                it.channel = ch;
                it.kind = QStringLiteral("midi");
                it.startSample = static_cast<quint64>(sb.start);
                it.endSample = static_cast<quint64>(sb.end);
                it.valid = true;
                it.text = QStringLiteral("实时消息 0x%1")
                              .arg(QString::number(b, 16).toUpper().rightJustified(2, QLatin1Char('0')));
                m_items.append(it);
                continue;
            }
            if (status == 0xF0 && b == 0xF7) {
                DecodedItem it;
                it.protocol = QStringLiteral("MIDI");
                it.label = label;
                it.channel = ch;
                it.kind = QStringLiteral("midi");
                it.startSample = static_cast<quint64>(msgStart);
                it.endSample = static_cast<quint64>(sb.end);
                it.valid = true;
                it.text = QStringLiteral("SysEx · %1 字节").arg(sysexLen);
                m_items.append(it);
            }
            status = b;
            data.clear();
            msgStart = sb.start;
            sysexLen = 0;
            if (dataLen(status) == 0 && status != 0xF0 && status != 0xF7 && status < 0xF8) {
                DecodedItem it;
                it.protocol = QStringLiteral("MIDI");
                it.label = label;
                it.channel = ch;
                it.kind = QStringLiteral("midi");
                it.startSample = static_cast<quint64>(sb.start);
                it.endSample = static_cast<quint64>(sb.end);
                it.valid = true;
                it.text = QStringLiteral("系统消息 0x%1")
                              .arg(QString::number(status, 16).toUpper().rightJustified(2, QLatin1Char('0')));
                m_items.append(it);
            }
            continue;
        }
        if (status == 0 || status >= 0xF8)
            continue;
        if (status == 0xF0) {
            ++sysexLen;
            continue;
        }
        data.append(b);
        const int need = dataLen(status);
        if (need > 0 && data.size() >= need) {
            emitMsg(status, data, msgStart, sb.end);
            data.clear();
        }
    }
}

void LogicManager::decodeSmbus(int sdaCh, int sclCh)
{
    struct Ev {
        quint32 index;
        int type; // 0 = SDA, 1 = SCL
        int state;
    };
    QVector<Ev> events;
    for (quint32 e : m_edges[sdaCh])
        events.append({e, 0, bitAt(sdaCh, e)});
    for (quint32 e : m_edges[sclCh])
        events.append({e, 1, bitAt(sclCh, e)});
    std::stable_sort(events.begin(), events.end(), [](const Ev &a, const Ev &b) {
        if (a.index != b.index)
            return a.index < b.index;
        return a.type > b.type;
    });
    struct SmbByte {
        int value;
        bool ack;
    };
    int sda = initialBit(sdaCh) ? 1 : 0;
    int scl = initialBit(sclCh) ? 1 : 0;
    bool inTransaction = false;
    int bitCount = 0;
    int curByte = 0;
    quint64 startSample = 0;
    QVector<SmbByte> bytes;
    const QString label = QStringLiteral("D%1").arg(sdaCh);
    for (const Ev &ev : events) {
        if (ev.type == 0) sda = ev.state; else scl = ev.state;
        const quint64 idx = ev.index;
        if (ev.type == 0 && ev.state == 0 && scl == 1) {
            inTransaction = true;
            bitCount = 0;
            curByte = 0;
            bytes.clear();
            startSample = idx;
        } else if (ev.type == 0 && ev.state == 1 && scl == 1) {
            if (inTransaction) {
                inTransaction = false;
                if (!bytes.isEmpty()) {
                    const int addrByte = bytes.at(0).value;
                    const int addr7 = addrByte >> 1;
                    const bool isRead = (addrByte & 1) != 0;
                    QVector<quint8> payload;
                    for (int k = 1; k < bytes.size(); ++k)
                        payload.append(quint8(bytes.at(k).value));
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
                    DecodedItem it;
                    it.protocol = QStringLiteral("SMBus");
                    it.label = label;
                    it.channel = sdaCh;
                    it.kind = QStringLiteral("smbus");
                    it.startSample = startSample;
                    it.endSample = idx;
                    it.value = addr7;
                    it.valid = true;
                    it.text = QStringLiteral("%1 0x%2 · %3 字节%4 · %5")
                                  .arg(isRead ? QStringLiteral("读") : QStringLiteral("写"),
                                       QString::number(addr7, 16).toUpper().rightJustified(2, QLatin1Char('0')))
                                  .arg(payload.size())
                                  .arg(payload.isEmpty() ? QString() : QStringLiteral(" ") + dataHex.join(QLatin1Char(' ')),
                                       pecOk ? QStringLiteral("PEC OK") : QStringLiteral("无 PEC"));
                    m_items.append(it);
                }
                bytes.clear();
            }
        } else if (ev.type == 1 && ev.state == 1 && inTransaction) {
            if (bitCount < 8) {
                curByte = (curByte << 1) | sda;
                ++bitCount;
            } else {
                bytes.append({curByte, sda == 0});
                bitCount = 0;
                curByte = 0;
            }
        }
    }
}

void LogicManager::exportCsv(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return;
    const double sr = sampleRate();
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << QStringLiteral("协议,通道,起始时间(ms),宽度(us),数据\n");
    for (const DecodedItem &it : m_items) {
        out << it.protocol << ','
            << it.label << ','
            << QString::number(it.startSample / sr * 1000.0, 'f', 3) << ','
            << QString::number((it.endSample - it.startSample) / sr * 1e6, 'f', 1) << ','
            << it.text << '\n';
    }
}

void LogicManager::loadDemoData()
{
    m_demo = true;
    m_sampleRateIndex = 6;   // 1 MHz
    m_captureTimeIndex = 3;  // 200 ms
    m_channelMask = 0xFF;
    m_triggerChannel = (m_sampleMode == 2) ? 0 : -1;
    m_uartChannel = 0;
    m_uartBaudIndex = 4;     // 115200
    m_uartEncoding = 0;      // UTF-8
    m_uartFormatIndex = 0;   // 8N1
    m_oneWireChannel = 6;    // D6 演示 1-Wire
    m_i2cSda = -1;
    m_i2cScl = -1;
    m_spiClk = -1;
    m_spiMosi = -1;
    m_spiMiso = -1;
    m_spiCs = -1;
    emit configChanged();

    const double sr = sampleRate();
    const int n = static_cast<int>(sr * 0.2); // 200 ms
    QByteArray buf(n, 0);
    setLevel(buf, 0, 0, n, 1); // UART 空闲为高
    const int lineStarts[] = {4000, 44000, 84000, 124000, 164000};
    for (int i = 0; i < 5; ++i) {
        const QByteArray line = QStringLiteral("LBView UART #%1 115200 8N1\r\n").arg(i + 1).toLatin1();
        appendUartBytes(buf, 0, sr, 115200, line, lineStarts[i]);
    }
    // D0 末尾追加一帧 Modbus RTU 读保持寄存器请求（切到 Modbus 解码可看到 CRC OK）
    appendUartBytes(buf, 0, sr, 115200, QByteArray::fromHex("0103000000044409"), int(sr * 0.180));
    // D1: LIN 帧（19200 bps，ID 0x12，数据 11 22 33 44，增强校验 0xC3）
    {
        setLevel(buf, 1, 0, n, 1);
        const double bitDur = sr / 19200.0;
        double pos = 40000.0;
        auto lowSpan = [&](double from, double len) {
            setLevel(buf, 1, qRound(from), qRound(from + len), 0);
        };
        lowSpan(pos, 13.0 * bitDur); // Break
        pos += 13.0 * bitDur + 1.0 * bitDur; // 界定符高电平
        auto writeLinByte = [&](int value) {
            lowSpan(pos, bitDur); // 起始位
            for (int i = 0; i < 8; ++i) {
                if (((value >> i) & 1) == 0)
                    lowSpan(pos + (1.0 + i) * bitDur, bitDur);
            }
            pos += 10.0 * bitDur;
        };
        writeLinByte(0x55); // Sync
        writeLinByte(0x92); // PID：ID=0x12
        writeLinByte(0x11);
        writeLinByte(0x22);
        writeLinByte(0x33);
        writeLinByte(0x44);
        writeLinByte(0xC3); // 增强校验
    }
    // D2: 100 Hz 方波
    for (int p = 0; p < n; p += 10000) {
        setLevel(buf, 2, p, p + 5000, 1);
        setLevel(buf, 2, p + 5000, p + 10000, 0);
    }
    // D3: CAN 标准帧（ID 0x123，数据 12 34，125 kbps，1 MHz 采样下 8 采样/位）
    {
        QVector<int> bits;
        auto pushBits = [&](quint32 v, int cnt) {
            for (int i = cnt - 1; i >= 0; --i)
                bits.append(int((v >> i) & 1u));
        };
        bits.append(0);          // SOF
        pushBits(0x123, 11);     // 标准 ID
        bits.append(0);          // RTR（数据帧）
        bits.append(0);          // IDE（标准帧）
        bits.append(0);          // r0
        pushBits(2, 4);          // DLC = 2
        pushBits(0x12, 8);
        pushBits(0x34, 8);
        pushBits(canCrc15(bits), 15);
        QVector<int> raw = canStuffBits(bits);
        raw.append(1); // CRC 界定符
        raw.append(0); // ACK 槽（显性=已应答）
        raw.append(1); // ACK 界定符
        for (int k = 0; k < 7; ++k)
            raw.append(1); // EOF
        setLevel(buf, 3, 0, n, 1);
        int pos = 30000; // 30 ms
        const int bitSamples = 8;
        for (int b : raw) {
            if (b == 0)
                setLevel(buf, 3, pos, pos + bitSamples, 0);
            pos += bitSamples;
        }
    }
    // D4 (SDA) / D5 (SCL): 一次 I2C 写事务（地址 0x50，数据 0x12 0x34）
    setLevel(buf, 4, 0, n, 1);
    setLevel(buf, 5, 0, n, 1);
    appendI2cTransaction(buf, 4, 5, sr, int(sr * 0.020), {0xA0, 0x12, 0x34});
    // D6: 1-Wire（Reset/Presence + Skip ROM 0xCC + Convert T 0x44）
    setLevel(buf, 6, 0, n, 1);
    appendOneWireTransaction(buf, 6, sr, int(sr * 0.100), {0xCC, 0x44});
    // D7: 7E1 串口帧（切换 UART 到 D7 并选择 7E1 可解出）
    setLevel(buf, 7, 0, n, 1);
    appendUartBytesFmt(buf, 7, sr, 115200, QByteArrayLiteral("LBView 7E1 OK\r\n"), int(sr * 0.080), 7, 1, 1);

    setData(buf);
    decode();
    m_statusText = QStringLiteral("演示数据 · 200 ms · 1 MHz · 200,000 样本");
    emit statusChanged();
    emit configChanged();
}
