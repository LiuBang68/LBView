#include "logicmanager.h"
#include "fx2lafwusb.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStringDecoder>
#include <QTextStream>
#include <QThread>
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

const QVector<double> LogicManager::s_sampleRates = kSampleRates;
const QVector<int> LogicManager::s_bauds = kBauds;

LogicManager::LogicManager(QObject *parent)
    : QObject(parent)
    , m_settings(QStringLiteral("LBView"), QStringLiteral("LBView"))
{
    m_decodeTimer.setSingleShot(true);
    m_decodeTimer.setInterval(250);
    // 定时刷新用增量解析（只解析新增数据）；全量重建走 decode()
    connect(&m_decodeTimer, &QTimer::timeout, this, [this] { refreshDecode(false); });
    m_decodeModel = new LogicDecodeModel(this);

    // 连续/触发流采集时采样以数十~数百次/秒到达：合并 dataChanged 到约 30fps，避免高频重绘与绑定刷新
    m_dataNotifyTimer.setSingleShot(true);
    m_dataNotifyTimer.setInterval(33);
    connect(&m_dataNotifyTimer, &QTimer::timeout, this, &LogicManager::dataChanged);

    loadConfig();
    m_statusText = QStringLiteral("未采集");
    if (!qEnvironmentVariableIsSet("LBVIEW_NO_AUTOSCAN"))
        QTimer::singleShot(250, this, &LogicManager::scan);
}

LogicManager::~LogicManager()
{
    ++m_scanToken; // 使尚未返回的后台枚举结果失效
    if (m_scanThread) {
        m_scanThread->wait(3000);
        m_scanThread = nullptr;
    }
    delete m_directDevice;
    m_directDevice = nullptr;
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
        startDirectScan();
        return;
    }
    startSigrokScan();
}

// 后台线程枚举 USB 设备：SetupAPI 枚举不再占用界面线程（启动自动扫描、点击“扫描设备”都不再卡一下）
void LogicManager::startDirectScan()
{
    m_scanning = true;
    emit stateChanged();
    const int token = ++m_scanToken;
    QThread *thread = QThread::create([this, token]() {
        const QList<Fx2DeviceInfo> list = Fx2LafwUsb::enumerate();
        QMetaObject::invokeMethod(this, [this, token, list]() {
            if (token != m_scanToken)
                return;
            if (!list.isEmpty()) {
                delete m_directDevice;
                m_directDevice = new Fx2DeviceInfo(list.first());
                m_scanning = false;
                m_deviceFound = true;
                m_deviceText = QStringLiteral("%1（USB 直连）").arg(list.first().name());
                if (!m_demo && (m_statusText.isEmpty() || m_statusText.startsWith(QStringLiteral("未检测到"))))
                    setStatus(QStringLiteral("设备就绪（USB 直连）"));
                emit deviceChanged();
                emit stateChanged();
                return;
            }
            delete m_directDevice;
            m_directDevice = nullptr;
            m_scanning = false;
            startSigrokScan();
        }, Qt::QueuedConnection);
    });
    m_scanThread = thread;
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, thread]() {
        if (m_scanThread == thread)
            m_scanThread = nullptr;
    });
    thread->start();
}

void LogicManager::startSigrokScan()
{
    const QString exe = sigrokPath();
    if (exe.isEmpty()) {
        m_scanning = false;
        m_deviceFound = false;
        m_deviceText = QStringLiteral("未检测到可直连设备，也未找到 sigrok-cli.exe（tools/sigrok-cli）");
        emit deviceChanged();
        emit stateChanged();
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
    // 复用上次扫描到的设备，避免每次点击开始采集都重新枚举 USB
    QList<Fx2DeviceInfo> devices;
    if (m_directDevice)
        devices.append(*m_directDevice);
    else
        devices = Fx2LafwUsb::enumerate();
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
        scheduleDataNotify();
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
    if (m_dataNotifyTimer.isActive()) {
        m_dataNotifyTimer.stop();
        emit dataChanged();
    }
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
    compactStorage();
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
    m_lastDecodeMs = 0;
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
    m_decodeModel->clearAll();
    emit decodedChanged();

    // 定时采集：按“采样率 × 采集时长”预估总量一次性预留缓冲，避免数据增长时反复倍增重分配拷贝
    if (!continuous && !streamTriggered) {
        const qint64 expected = qMax<qint64>(0, qRound64(sampleRate() * captureTimeMs() / 1000.0));
        m_captureBuffer.reserve(int(qMin<qint64>(expected, qint64(kMaxContinuousSamples))));
    }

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
        scheduleDataNotify();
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
            // 只把边沿下标整体前移，无需重新扫描保留样本
            trimFrontSamples(m_data.size() - keep);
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
    if (m_dataNotifyTimer.isActive()) {
        m_dataNotifyTimer.stop();
        emit dataChanged();
    }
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
    rest.clear(); // 释放对 m_data 共享缓冲的引用，便于 compactStorage 原地收缩
    compactStorage();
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

void LogicManager::appendSamplesIncremental(const QByteArray &chunk, bool flush)
{
    if (!chunk.isEmpty()) {
        appendChunk(chunk);
        ++m_dataVersion;
    }
    refreshDecode(flush);
}

void LogicManager::setRetainedItemLimit(int limit)
{
    m_itemLimit = qMax(0, limit);
}

qint64 LogicManager::storageCapacityBytes() const
{
    qint64 bytes = qint64(m_data.capacity()) + qint64(m_captureBuffer.capacity());
    for (int ch = 0; ch < 8; ++ch)
        bytes += qint64(m_edges[ch].capacity()) * qint64(sizeof(quint32));
    bytes += qint64(m_items.capacity()) * qint64(sizeof(DecodedItem));
    return bytes;
}

// 采集/解码结束后释放多余容量：QByteArray/QVector 增长后只会保留峰值容量，
// 不压缩的话长时间运行会一直占着比当前数据大得多的内存。
// 注意：只在没有其他 QByteArray 引用同一缓冲的时机调用（否则 squeeze 会触发整块拷贝）。
void LogicManager::compactStorage()
{
    m_data.squeeze();
    m_captureBuffer.squeeze();
    for (int ch = 0; ch < 8; ++ch)
        m_edges[ch].squeeze();
    m_items.squeeze();
}

void LogicManager::clear()
{
    if (m_capturing) {
        stopCapture();
        return;
    }
    setData(QByteArray());
    m_items.clear();
    m_decodeModel->clearAll();
    emit decodedChanged();
    compactStorage();
    setStatus(m_demo ? QStringLiteral("演示数据已清空") : QStringLiteral("已清空，等待采集"));
}

void LogicManager::setData(const QByteArray &data)
{
    if (m_dataNotifyTimer.isActive())
        m_dataNotifyTimer.stop();
    m_data = data;
    m_engineValid = false; // 缓冲被整体替换：增量解码状态失效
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

// 丢弃最前面的 drop 个样本后同步跳变表：只需把各通道的边沿下标整体前移并去掉越界前缀，
// 不必按字节重新扫描全部保留样本。落在被丢弃区间内（含紧邻新起点的下标 0 边沿）的边沿会被去掉，
// 新起点的初始电平由 m_data[0] 决定。
void LogicManager::trimEdgesFromFront(int drop)
{
    if (drop <= 0)
        return;
    const quint32 d = static_cast<quint32>(drop);
    for (int ch = 0; ch < 8; ++ch) {
        QVector<quint32> &e = m_edges[ch];
        if (e.isEmpty())
            continue;
        auto it = std::upper_bound(e.begin(), e.end(), d);
        const int cut = int(it - e.begin());
        if (cut > 0)
            e.remove(0, cut);
        for (quint32 &v : e)
            v -= d;
    }
    const quint8 first = m_data.isEmpty() ? 0 : static_cast<quint8>(m_data.at(0));
    for (int ch = 0; ch < 8; ++ch)
        m_initial[ch] = ((first >> ch) & 1) != 0;
}

void LogicManager::trimFrontSamples(int drop)
{
    drop = qBound(0, drop, m_data.size());
    if (drop <= 0)
        return;
    m_data.remove(0, drop);
    trimEdgesFromFront(drop);
    m_engineValid = false; // 样本下标整体前移：增量状态失效，下次解析从头重建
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
    scheduleDataNotify();
    if (overflow) {
        m_stopping = true;
        if (m_directCapture && m_usbThread)
            m_usbThread->requestStop();
        else if (m_process)
            m_process->kill();
    }
}

void LogicManager::scheduleDataNotify()
{
    if (!m_dataNotifyTimer.isActive())
        m_dataNotifyTimer.start();
}

int LogicManager::decodeDelayMs() const
{
    int delay = 250;
    if (m_capturing && (m_continuous || m_triggerStream)) {
        if (m_engineValid) {
            // 增量解析只处理新增数据：刷新间隔可以保持较小，仅按上次耗时略作自适应
            return int(qBound<qint64>(qint64(120), qMax<qint64>(qint64(150), m_lastDecodeMs * 3 + 80), qint64(1000)));
        }
        // 增量状态无效（刚重置/裁剪后需要全量重建）：按数据量自适应拉长间隔，避免解码占满主线程
        const qint64 bytes = m_data.size();
        delay = int(qBound<qint64>(qint64(250), qint64(250) + (bytes / (512 * 1024)) * qint64(250), qint64(5000)));
        if (m_lastDecodeMs > 0)
            delay = int(qMax<qint64>(delay, qMin<qint64>(5000, m_lastDecodeMs * 2 + 50)));
    }
    return delay;
}

void LogicManager::scheduleDecode()
{
    if (!m_decodeTimer.isActive())
        m_decodeTimer.start(decodeDelayMs());
}

int LogicManager::bitAt(int ch, qint64 index) const
{
    if (index < 0 || index >= m_data.size())
        return 0;
    return (static_cast<quint8>(m_data.at(static_cast<int>(index))) >> ch) & 1;
}

// ===================== 协议解码（增量） =====================

LogicDecodeConfig LogicManager::buildDecodeConfig() const
{
    LogicDecodeConfig c;
    c.sampleRate = sampleRate();
    c.uartChannel = m_uartChannel;
    c.uartBaud = baudRate();
    c.uartEncoding = m_uartEncoding;
    c.uartFormatIndex = m_uartFormatIndex;
    c.modbusChannel = m_modbusChannel;
    c.canChannel = m_canChannel;
    c.canBaud = canBaudRate();
    c.linChannel = m_linChannel;
    c.i2sWs = m_i2sWs;
    c.i2sBclk = m_i2sBclk;
    c.i2sSd = m_i2sSd;
    c.i2sWordIndex = m_i2sWordIndex;
    c.i2sFormatIndex = m_i2sFormatIndex;
    c.jtagTck = m_jtagTck;
    c.jtagTms = m_jtagTms;
    c.jtagTdi = m_jtagTdi;
    c.jtagTdo = m_jtagTdo;
    c.swdClk = m_swdClk;
    c.swdIo = m_swdIo;
    c.dmxChannel = m_dmxChannel;
    c.hdlcChannel = m_hdlcChannel;
    c.midiChannel = m_midiChannel;
    c.smbusSda = m_smbusSda;
    c.smbusScl = m_smbusScl;
    c.oneWireChannel = m_oneWireChannel;
    c.i2cSda = m_i2cSda;
    c.i2cScl = m_i2cScl;
    c.spiClk = m_spiClk;
    c.spiMosi = m_spiMosi;
    c.spiMiso = m_spiMiso;
    c.spiCs = m_spiCs;
    c.spiMode = m_spiMode;
    return c;
}

// 解码条目按 (startSample, 解码器序号) 有序插入；正常流式追加时只需 push_back
void LogicManager::appendItemOrdered(const LogicDecodedItem &it)
{
    auto less = [](const LogicDecodedItem &a, const LogicDecodedItem &b) {
        if (a.startSample != b.startSample)
            return a.startSample < b.startSample;
        return a.order < b.order;
    };
    if (m_items.isEmpty() || !less(it, m_items.last())) {
        m_items.append(it);
        return;
    }
    const auto pos = std::upper_bound(m_items.begin(), m_items.end(), it, less);
    m_items.insert(pos, it);
}

// 全量重新解码：清空增量状态与已有条目，对完整缓冲从头解析（切换配置 / 载入数据 / 采集结束）
void LogicManager::decode()
{
    m_engineValid = false;
    refreshDecode(true);
}

// flush=false：增量解析新增数据（连续采集定时刷新）；flush=true：未决事务按“数据到此为止”收尾
void LogicManager::refreshDecode(bool flush)
{
    QElapsedTimer decodeTimer;
    decodeTimer.start();
    const LogicDecodeConfig cfg = buildDecodeConfig();

    if (m_data.isEmpty()) {
        const bool hadItems = !m_items.isEmpty();
        m_items.clear();
        m_engine.reset();
        m_engineConfig = cfg;
        m_engineValid = true;
        m_engineDataSize = 0;
        if (hadItems) {
            rebuildDecodedList();
            emit decodedChanged();
        }
        m_lastDecodeMs = decodeTimer.elapsed();
        return;
    }

    bool full = false;
    bool changed = false;
    if (!m_engineValid || cfg != m_engineConfig || m_data.size() < m_engineDataSize) {
        changed = !m_items.isEmpty();
        m_items.clear();
        m_engine.reset();
        m_engineConfig = cfg;
        m_engineValid = true;
        m_engineDataSize = 0;
        full = true;
    }

    QVector<LogicDecodedItem> batch;
    m_engine.feed(m_data, m_edges, m_initial, cfg, flush, &batch);
    m_engineDataSize = m_data.size();

    if (!batch.isEmpty()) {
        std::stable_sort(batch.begin(), batch.end(), [](const LogicDecodedItem &a, const LogicDecodedItem &b) {
            if (a.startSample != b.startSample)
                return a.startSample < b.startSample;
            return a.order < b.order;
        });
        if (full) {
            m_items = std::move(batch);
        } else {
            for (const LogicDecodedItem &it : batch)
                appendItemOrdered(it);
            // 长连续采集时解码条目持续累积：超过上限后成批丢弃最旧的条目（界面/搜索只展示最近部分）
            if (m_itemLimit > 0 && m_items.size() > m_itemLimit) {
                const int keep = qMax(1, m_itemLimit * 3 / 4);
                m_items.remove(0, m_items.size() - keep);
            }
        }
        changed = true;
    }
    if (changed) {
        rebuildDecodedList();
        emit decodedChanged();
    }
    m_lastDecodeMs = decodeTimer.elapsed();
}

void LogicManager::rebuildDecodedList()
{
    const double sr = sampleRate();
    QVector<LogicDecodeModel::Row> rows;
    if (sr > 0.0) {
        const QString needle = m_search.trimmed();
        auto makeRow = [](const DecodedItem &it) {
            LogicDecodeModel::Row r;
            r.protocol = it.protocol;
            r.label = it.label;
            r.data = it.text;
            r.startSample = static_cast<qint64>(it.startSample);
            r.endSample = static_cast<qint64>(it.endSample);
            return r;
        };
        const int total = m_items.size();
        if (needle.isEmpty()) {
            const int start = qMax(0, total - kMaxDecodedRows);
            rows.reserve(total - start);
            for (int i = start; i < total; ++i)
                rows.append(makeRow(m_items.at(i)));
        } else {
            rows.reserve(qMin(total, kMaxDecodedRows));
            for (const LogicDecodedItem &it : m_items) {
                if (rows.size() >= kMaxDecodedRows)
                    break;
                if (it.text.contains(needle, Qt::CaseInsensitive)
                    || it.label.contains(needle, Qt::CaseInsensitive)
                    || it.protocol.contains(needle, Qt::CaseInsensitive))
                    rows.append(makeRow(it));
            }
        }
    }
    m_decodeModel->syncFrom(rows, sr);
}

void LogicManager::setSearch(const QString &text)
{
    if (m_search == text)
        return;
    m_search = text;
    rebuildDecodedList();
    emit decodedChanged();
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
