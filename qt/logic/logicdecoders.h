#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>
#include <QtGlobal>
#include <memory>

// 单条协议解析结果（逻辑分析仪解码器共用）
struct LogicDecodedItem {
    QString protocol;      // "UART" / "I2C" / "SPI" ...
    QString label;         // 通道列显示文本，如 "D0"
    int channel = -1;      // 波形上叠加显示的通道
    QString kind;          // "uart" / "start" / "stop" / "data" ...
    quint64 startSample = 0;
    quint64 endSample = 0;
    int value = 0;
    QString text;
    bool valid = true;
    // 解码器序号：用于同一起始采样点时的稳定排序（与 decode() 里解码器的调用顺序一致）
    int order = 0;
};

// 解码器配置快照：用于判断是否需要重置增量状态
struct LogicDecodeConfig {
    double sampleRate = 0.0;
    int uartChannel = -1;
    int uartBaud = 115200;
    int uartEncoding = 0;
    int uartFormatIndex = 0;
    int modbusChannel = -1;
    int canChannel = -1;
    int canBaud = 0;
    int linChannel = -1;
    int i2sWs = -1;
    int i2sBclk = -1;
    int i2sSd = -1;
    int i2sWordIndex = 0;
    int i2sFormatIndex = 0;
    int jtagTck = -1;
    int jtagTms = -1;
    int jtagTdi = -1;
    int jtagTdo = -1;
    int swdClk = -1;
    int swdIo = -1;
    int dmxChannel = -1;
    int hdlcChannel = -1;
    int midiChannel = -1;
    int smbusSda = -1;
    int smbusScl = -1;
    int oneWireChannel = -1;
    int i2cSda = -1;
    int i2cScl = -1;
    int spiClk = -1;
    int spiMosi = -1;
    int spiMiso = -1;
    int spiCs = -1;
    int spiMode = 0;

    bool operator==(const LogicDecodeConfig &o) const;
    bool operator!=(const LogicDecodeConfig &o) const { return !(*this == o); }
};

// 增量协议解码引擎：各解码器记住各自已处理到的边沿游标与未决状态，
// 每次 feed 只解析新增的边沿/样本；flush=true 时按“数据到此为止”收尾未决事务，
// 结果与对完整缓冲一次性全量解码一致。
class LogicDecodeEngine
{
public:
    LogicDecodeEngine();
    ~LogicDecodeEngine();
    LogicDecodeEngine(const LogicDecodeEngine &) = delete;
    LogicDecodeEngine &operator=(const LogicDecodeEngine &) = delete;

    // 清空全部解码器状态（下次 feed 从头解析）
    void reset();

    // data / edges / initial 为完整采样缓冲（调用方保证只追加不改写；发生裁剪/替换前需 reset）。
    // 新产生的条目追加到 out（只保证同一解码器内按发射顺序，跨解码器未排序；调用方按 (startSample, order) 稳定排序）。
    void feed(const QByteArray &data, const QVector<quint32> *edges, const bool *initial,
              const LogicDecodeConfig &cfg, bool flush, QVector<LogicDecodedItem> *out);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
