#ifndef LOGICMANAGER_H
#define LOGICMANAGER_H

#include <QObject>
#include <QByteArray>
#include <QVector>
#include <QVariantList>
#include <QStringList>
#include <QProcess>
#include <QTimer>
#include <QSettings>

#include "logicdecoders.h"
#include "logicdecodemodel.h"

class Fx2CaptureThread;
struct Fx2DeviceInfo;
class QThread;

class LogicManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString deviceText READ deviceText NOTIFY deviceChanged)
    Q_PROPERTY(bool deviceFound READ deviceFound NOTIFY deviceChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY stateChanged)
    Q_PROPERTY(bool capturing READ capturing NOTIFY stateChanged)
    Q_PROPERTY(bool continuous READ continuous NOTIFY stateChanged)
    Q_PROPERTY(bool continuousMode READ continuousMode WRITE setContinuousMode NOTIFY configChanged)
    // 采集模式：0 = 采样时间，1 = 连续采集，2 = 触发采样
    Q_PROPERTY(int sampleMode READ sampleMode WRITE setSampleMode NOTIFY configChanged)
    Q_PROPERTY(int sampleRateIndex READ sampleRateIndex WRITE setSampleRateIndex NOTIFY configChanged)
    Q_PROPERTY(int captureTimeIndex READ captureTimeIndex WRITE setCaptureTimeIndex NOTIFY configChanged)
    Q_PROPERTY(int channelMask READ channelMask WRITE setChannelMask NOTIFY configChanged)
    Q_PROPERTY(int triggerChannel READ triggerChannel WRITE setTriggerChannel NOTIFY configChanged)
    Q_PROPERTY(int triggerEdge READ triggerEdge WRITE setTriggerEdge NOTIFY configChanged)
    // 触发采样预触发比例索引：0=0%（触发后采集）、1=25%、2=50%、3=75%
    Q_PROPERTY(int triggerPreIndex READ triggerPreIndex WRITE setTriggerPreIndex NOTIFY configChanged)
    Q_PROPERTY(int uartChannel READ uartChannel WRITE setUartChannel NOTIFY configChanged)
    Q_PROPERTY(int uartBaudIndex READ uartBaudIndex WRITE setUartBaudIndex NOTIFY configChanged)
    Q_PROPERTY(int uartEncoding READ uartEncoding WRITE setUartEncoding NOTIFY configChanged)
    // UART 帧格式：数据位/校验位/停止位组合（8N1、8E1、7E1…）
    Q_PROPERTY(int uartFormatIndex READ uartFormatIndex WRITE setUartFormatIndex NOTIFY configChanged)
    Q_PROPERTY(int oneWireChannel READ oneWireChannel WRITE setOneWireChannel NOTIFY configChanged)
    Q_PROPERTY(int i2cSda READ i2cSda WRITE setI2cSda NOTIFY configChanged)
    Q_PROPERTY(int i2cScl READ i2cScl WRITE setI2cScl NOTIFY configChanged)
    Q_PROPERTY(int spiClk READ spiClk WRITE setSpiClk NOTIFY configChanged)
    Q_PROPERTY(int spiMosi READ spiMosi WRITE setSpiMosi NOTIFY configChanged)
    Q_PROPERTY(int spiMiso READ spiMiso WRITE setSpiMiso NOTIFY configChanged)
    Q_PROPERTY(int spiCs READ spiCs WRITE setSpiCs NOTIFY configChanged)
    // SPI 模式 0..3（CPOL/CPHA）
    Q_PROPERTY(int spiMode READ spiMode WRITE setSpiMode NOTIFY configChanged)
    Q_PROPERTY(int modbusChannel READ modbusChannel WRITE setModbusChannel NOTIFY configChanged)
    // 多通道协议角色：I2S（WS/BCLK/SD）、JTAG（TCK/TMS/TDI/TDO）、SWD（CLK/IO）、SMBus（SDA/SCL）
    Q_PROPERTY(int i2sWs READ i2sWs WRITE setI2sWs NOTIFY configChanged)
    Q_PROPERTY(int i2sBclk READ i2sBclk WRITE setI2sBclk NOTIFY configChanged)
    Q_PROPERTY(int i2sSd READ i2sSd WRITE setI2sSd NOTIFY configChanged)
    Q_PROPERTY(int i2sWordIndex READ i2sWordIndex WRITE setI2sWordIndex NOTIFY configChanged)
    Q_PROPERTY(int i2sFormatIndex READ i2sFormatIndex WRITE setI2sFormatIndex NOTIFY configChanged)
    Q_PROPERTY(int jtagTck READ jtagTck WRITE setJtagTck NOTIFY configChanged)
    Q_PROPERTY(int jtagTms READ jtagTms WRITE setJtagTms NOTIFY configChanged)
    Q_PROPERTY(int jtagTdi READ jtagTdi WRITE setJtagTdi NOTIFY configChanged)
    Q_PROPERTY(int jtagTdo READ jtagTdo WRITE setJtagTdo NOTIFY configChanged)
    Q_PROPERTY(int swdClk READ swdClk WRITE setSwdClk NOTIFY configChanged)
    Q_PROPERTY(int swdIo READ swdIo WRITE setSwdIo NOTIFY configChanged)
    Q_PROPERTY(int dmxChannel READ dmxChannel WRITE setDmxChannel NOTIFY configChanged)
    Q_PROPERTY(int hdlcChannel READ hdlcChannel WRITE setHdlcChannel NOTIFY configChanged)
    Q_PROPERTY(int midiChannel READ midiChannel WRITE setMidiChannel NOTIFY configChanged)
    Q_PROPERTY(int smbusSda READ smbusSda WRITE setSmbusSda NOTIFY configChanged)
    Q_PROPERTY(int smbusScl READ smbusScl WRITE setSmbusScl NOTIFY configChanged)
    Q_PROPERTY(QStringList i2sWordLabels READ i2sWordLabels CONSTANT)
    Q_PROPERTY(QStringList i2sFormatLabels READ i2sFormatLabels CONSTANT)
    Q_PROPERTY(int canChannel READ canChannel WRITE setCanChannel NOTIFY configChanged)
    Q_PROPERTY(int canBaudIndex READ canBaudIndex WRITE setCanBaudIndex NOTIFY configChanged)
    Q_PROPERTY(int linChannel READ linChannel WRITE setLinChannel NOTIFY configChanged)
    Q_PROPERTY(int decodedWidth READ decodedWidth WRITE setDecodedWidth NOTIFY configChanged)
    Q_PROPERTY(double sampleRate READ sampleRate NOTIFY dataChanged)
    Q_PROPERTY(quint64 sampleCount READ sampleCount NOTIFY dataChanged)
    Q_PROPERTY(double durationMs READ durationMs NOTIFY dataChanged)
    Q_PROPERTY(int decodedCount READ decodedCount NOTIFY decodedChanged)
    Q_PROPERTY(QVariantList decoded READ decoded NOTIFY decodedChanged)
    Q_PROPERTY(LogicDecodeModel* decodedModel READ decodedModel CONSTANT)
    Q_PROPERTY(int dataVersion READ dataVersion NOTIFY dataChanged)
    Q_PROPERTY(QStringList channelNames READ channelNames CONSTANT)
    Q_PROPERTY(QStringList sampleRateLabels READ sampleRateLabels CONSTANT)
    Q_PROPERTY(QStringList captureTimeLabels READ captureTimeLabels CONSTANT)
    Q_PROPERTY(QStringList baudLabels READ baudLabels CONSTANT)
    Q_PROPERTY(QStringList uartFormatLabels READ uartFormatLabels CONSTANT)
    Q_PROPERTY(QStringList spiModeLabels READ spiModeLabels CONSTANT)
    Q_PROPERTY(QStringList triggerPreLabels READ triggerPreLabels CONSTANT)
    Q_PROPERTY(QStringList canBaudLabels READ canBaudLabels CONSTANT)
    Q_PROPERTY(QStringList channelBadges READ channelBadges NOTIFY configChanged)

public:
    using DecodedItem = LogicDecodedItem;

    explicit LogicManager(QObject *parent = nullptr);
    ~LogicManager() override;

    QString deviceText() const { return m_deviceText; }
    bool deviceFound() const { return m_deviceFound; }
    QString statusText() const { return m_statusText; }
    bool scanning() const { return m_scanning; }
    bool capturing() const { return m_capturing; }
    bool continuous() const { return m_continuous; }
    bool continuousMode() const { return m_continuousMode; }
    int sampleMode() const { return m_sampleMode; }

    int sampleRateIndex() const { return m_sampleRateIndex; }
    int captureTimeIndex() const { return m_captureTimeIndex; }
    int channelMask() const { return m_channelMask; }
    int triggerChannel() const { return m_triggerChannel; }
    int triggerEdge() const { return m_triggerEdge; }
    int triggerPreIndex() const { return m_triggerPreIndex; }
    int uartChannel() const { return m_uartChannel; }
    int uartBaudIndex() const { return m_uartBaudIndex; }
    int uartEncoding() const { return m_uartEncoding; }
    int uartFormatIndex() const { return m_uartFormatIndex; }
    int oneWireChannel() const { return m_oneWireChannel; }
    int i2cSda() const { return m_i2cSda; }
    int i2cScl() const { return m_i2cScl; }
    int spiClk() const { return m_spiClk; }
    int spiMosi() const { return m_spiMosi; }
    int spiMiso() const { return m_spiMiso; }
    int spiCs() const { return m_spiCs; }
    int spiMode() const { return m_spiMode; }
    int modbusChannel() const { return m_modbusChannel; }
    int i2sWs() const { return m_i2sWs; }
    int i2sBclk() const { return m_i2sBclk; }
    int i2sSd() const { return m_i2sSd; }
    int i2sWordIndex() const { return m_i2sWordIndex; }
    int i2sFormatIndex() const { return m_i2sFormatIndex; }
    int jtagTck() const { return m_jtagTck; }
    int jtagTms() const { return m_jtagTms; }
    int jtagTdi() const { return m_jtagTdi; }
    int jtagTdo() const { return m_jtagTdo; }
    int swdClk() const { return m_swdClk; }
    int swdIo() const { return m_swdIo; }
    int dmxChannel() const { return m_dmxChannel; }
    int hdlcChannel() const { return m_hdlcChannel; }
    int midiChannel() const { return m_midiChannel; }
    int smbusSda() const { return m_smbusSda; }
    int smbusScl() const { return m_smbusScl; }
    int canChannel() const { return m_canChannel; }
    int canBaudIndex() const { return m_canBaudIndex; }
    int canBaudRate() const;
    int linChannel() const { return m_linChannel; }
    int decodedWidth() const { return m_decodedWidth; }

    double sampleRate() const { return s_sampleRates.value(m_sampleRateIndex, 1000000); }
    double captureTimeMs() const;
    quint64 sampleCount() const { return static_cast<quint64>(m_data.size()); }
    double durationMs() const { return sampleCount() * 1000.0 / sampleRate(); }
    int decodedCount() const { return m_decodeModel->count(); }
    QVariantList decoded() const { return m_decodeModel->toVariantList(); }
    LogicDecodeModel *decodedModel() const { return m_decodeModel; }
    int dataVersion() const { return m_dataVersion; }
    QStringList channelNames() const;
    QStringList sampleRateLabels() const;
    QStringList captureTimeLabels() const;
    QStringList baudLabels() const;
    QStringList uartFormatLabels() const;
    QStringList spiModeLabels() const;
    QStringList triggerPreLabels() const;
    QStringList canBaudLabels() const;
    QStringList i2sWordLabels() const;
    QStringList i2sFormatLabels() const;
    QStringList channelBadges() const;

    // 供波形控件读取
    const QByteArray &rawData() const { return m_data; }
    const QVector<quint32> &edges(int ch) const { return m_edges[ch]; }
    bool initialBit(int ch) const { return m_initial[ch]; }
    const QVector<DecodedItem> &items() const { return m_items; }
    bool channelEnabled(int ch) const { return (m_channelMask & (1 << ch)) != 0; }
    int baudRate() const { return s_bauds.value(m_uartBaudIndex, 115200); }
    QString sigrokPath() const;

    Q_INVOKABLE void scan();
    Q_INVOKABLE void startCapture();
    Q_INVOKABLE void stopCapture();
    Q_INVOKABLE void toggleContinuous();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void toggleChannel(int ch);
    // 通道角色：none / uart / i2c-sda / i2c-scl / spi-clk / spi-mosi / spi-miso / spi-cs / onewire
    Q_INVOKABLE void setChannelRole(int ch, const QString &role);
    Q_INVOKABLE QString channelRole(int ch) const;
    // 通道解码格式：none / uart / i2c / spi / onewire（选定格式后自动分配合适的角色）
    Q_INVOKABLE void setDecodeFormat(int ch, const QString &format);
    Q_INVOKABLE QString channelFormat(int ch) const;
    // edge < 0 清除触发（仅当当前触发通道为该通道时），否则设为触发通道并指定边沿 0=上升 1=下降
    Q_INVOKABLE void setChannelTrigger(int ch, int edge);
    Q_INVOKABLE void setSearch(const QString &text);
    Q_INVOKABLE void exportCsv(const QUrl &url);
    Q_INVOKABLE void loadDemoData();
    // 直接载入一段原始采样（1 字节/样本）并重新解码（测试/导入用）
    void loadRawData(const QByteArray &data);
    // 追加一段原始采样并按增量方式刷新解码（模拟连续采集/离线回放；flush=true 收尾未决事务）
    void appendSamplesIncremental(const QByteArray &chunk, bool flush);
    // 连续增量解析时内存中最多保留的解码条目数（0 = 不限制）；超出后成批丢弃最旧条目，默认 200000
    void setRetainedItemLimit(int limit);
    // 当前采样缓冲 / 跳变表 / 解码条目占用容量（字节；诊断与测试用）
    qint64 storageCapacityBytes() const;
    // 丢弃最前面的 drop 个样本并同步边沿表（预触发滚动裁剪用，不触发通知）
    void trimFrontSamples(int drop);

    void setSampleRateIndex(int index);
    void setCaptureTimeIndex(int index);
    // 供 CLI / 离线解码等场景使用：不把临时配置写回用户设置
    void setPersistConfig(bool persist) { m_persistConfig = persist; }
    bool setSampleRateHz(double hz);
    bool setCaptureTimeMs(int ms);
    bool setUartBaudRate(int baud);
    bool setCanBaudRate(int baud);
    void setChannelMask(int mask);
    void setContinuousMode(bool enabled);
    void setSampleMode(int mode);
    void setTriggerChannel(int ch);
    void setTriggerEdge(int edge);
    void setTriggerPreIndex(int index);
    void setUartChannel(int ch);
    void setUartBaudIndex(int index);
    void setUartEncoding(int enc);
    void setUartFormatIndex(int index);
    void setOneWireChannel(int ch);
    void setI2cSda(int ch);
    void setI2cScl(int ch);
    void setSpiClk(int ch);
    void setSpiMosi(int ch);
    void setSpiMiso(int ch);
    void setSpiCs(int ch);
    void setSpiMode(int mode);
    void setModbusChannel(int ch);
    void setCanChannel(int ch);
    void setI2sWs(int ch);
    void setI2sBclk(int ch);
    void setI2sSd(int ch);
    void setI2sWordIndex(int index);
    void setI2sFormatIndex(int index);
    void setJtagTck(int ch);
    void setJtagTms(int ch);
    void setJtagTdi(int ch);
    void setJtagTdo(int ch);
    void setSwdClk(int ch);
    void setSwdIo(int ch);
    void setDmxChannel(int ch);
    void setHdlcChannel(int ch);
    void setMidiChannel(int ch);
    void setSmbusSda(int ch);
    void setSmbusScl(int ch);
    void setCanBaudIndex(int index);
    void setLinChannel(int ch);
    void setDecodedWidth(int width);

signals:
    void deviceChanged();
    void statusChanged();
    void stateChanged();
    void configChanged();
    void dataChanged();
    void dataReset();
    void decodedChanged();

private slots:
    void onScanFinished(int exitCode, QProcess::ExitStatus status);
    void onCaptureReadyRead();
    void onCaptureErrorReady();
    void onCaptureFinished(int exitCode, QProcess::ExitStatus status);
    void onDirectChunk(const QByteArray &chunk);
    void onDirectStarted(bool firmwareUploaded);
    void onDirectFinished();

private:
    void loadConfig();
    void saveConfig();
    void setStatus(const QString &text);
    void startDirectScan();
    void startSigrokScan();
    void beginCapture(int mode);
    bool tryStartDirectCapture(bool continuous, bool streamTriggered);
    void appendChunk(const QByteArray &chunk);
    void appendData(const QByteArray &chunk);
    void setData(const QByteArray &data);
    void compactStorage();
    void rebuildEdges();
    void trimEdgesFromFront(int drop);
    void decode();
    // flush=false 时增量解析新增数据（连续采集定时刷新用）；flush=true 时把未决事务收尾
    void refreshDecode(bool flush);
    LogicDecodeConfig buildDecodeConfig() const;
    void appendItemOrdered(const LogicDecodedItem &it);
    void rebuildDecodedList();
    void checkSoftwareTrigger();
    int triggerPrePercent() const;
    int bitAt(int ch, qint64 index) const;
    void scheduleDecode();
    int decodeDelayMs() const;
    void scheduleDataNotify();

    QSettings m_settings;
    bool m_persistConfig = true;
    QProcess *m_scanProcess = nullptr;
    QProcess *m_process = nullptr;
    QThread *m_scanThread = nullptr; // 后台枚举 FX2 设备的线程
    Fx2DeviceInfo *m_directDevice = nullptr; // 最近一次扫描到的直连设备（开始采集时复用，避免再次枚举）
    int m_scanToken = 0;                     // 扫描序号：丢弃过期的枚举结果
    Fx2CaptureThread *m_usbThread = nullptr;
    bool m_directCapture = false;
    bool m_directFirmwareUploaded = false;
    QTimer m_decodeTimer;
    QTimer m_dataNotifyTimer;      // 连续/触发流采集时合并 dataChanged，约 30fps 通知界面重绘
    qint64 m_lastDecodeMs = 0;
    LogicDecodeEngine m_engine;
    LogicDecodeConfig m_engineConfig;
    bool m_engineValid = false;    // 增量状态是否对应当前缓冲与配置（裁剪/替换缓冲后失效）
    qint64 m_engineDataSize = 0;
    int m_itemLimit = 200000;      // 增量解析保留的解码条目上限（0 = 不限制）

    QString m_deviceText;
    bool m_deviceFound = false;
    QString m_statusText;
    bool m_scanning = false;
    bool m_capturing = false;
    bool m_continuous = false;
    bool m_continuousMode = false;
    int m_sampleMode = 0; // 0 采样时间 / 1 连续采集 / 2 触发采样
    bool m_stopping = false;
    bool m_demo = false;

    int m_sampleRateIndex = 6;
    int m_captureTimeIndex = 2;
    int m_channelMask = 0xFF;
    int m_triggerChannel = -1;
    int m_triggerEdge = 0;
    int m_triggerPreIndex = 2;
    int m_uartChannel = -1;
    int m_uartBaudIndex = 4;
    int m_uartEncoding = 0;
    int m_uartFormatIndex = 0;
    int m_oneWireChannel = -1;
    int m_i2cSda = -1;
    int m_i2cScl = -1;
    int m_spiClk = -1;
    int m_spiMosi = -1;
    int m_spiMiso = -1;
    int m_spiCs = -1;
    int m_spiMode = 0;
    int m_modbusChannel = -1;
    int m_canChannel = -1;
    int m_canBaudIndex = 2;
    int m_linChannel = -1;
    int m_i2sWs = -1;
    int m_i2sBclk = -1;
    int m_i2sSd = -1;
    int m_i2sWordIndex = 0;
    int m_i2sFormatIndex = 0;
    int m_jtagTck = -1;
    int m_jtagTms = -1;
    int m_jtagTdi = -1;
    int m_jtagTdo = -1;
    int m_swdClk = -1;
    int m_swdIo = -1;
    int m_dmxChannel = -1;
    int m_hdlcChannel = -1;
    int m_midiChannel = -1;
    int m_smbusSda = -1;
    int m_smbusScl = -1;
    int m_decodedWidth = 320;
    // 触发采样（软件预触发）：连续流采集 + 本地边沿检测 + 触发前后裁剪
    bool m_triggerStream = false;
    bool m_triggerFired = false;
    bool m_triggerKillSent = false;
    qint64 m_triggerSample = -1;
    qint64 m_triggerPreSamples = 0;
    qint64 m_triggerPostSamples = 0;
    size_t m_triggerEdgeCursor = 0;

    QByteArray m_captureBuffer;
    QByteArray m_captureError;
    QByteArray m_data;
    QVector<quint32> m_edges[8];
    bool m_initial[8] = {false, false, false, false, false, false, false, false};
    int m_dataVersion = 0;

    QVector<DecodedItem> m_items;
    LogicDecodeModel *m_decodeModel = nullptr;
    QString m_search;

    static const QVector<double> s_sampleRates;
    static const QVector<int> s_bauds;
};

#endif // LOGICMANAGER_H
