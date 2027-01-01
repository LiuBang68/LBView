#pragma once

#include <QObject>
#include <QByteArray>
#include <QVariantList>
#include <QVector>
#include <QUrl>
#include <QTimer>
#include <QElapsedTimer>
#include <QColor>

// 数据绘图协议引擎（对齐 VOFA+ 的三种数据引擎）：
//  FireWater：文本 CSV，帧尾 '\n'，可带 "any:" 前缀，字段用 ',' 分隔，如 "d:1.23,4.56\n"
//  JustFloat：小端 float32 数组 + 帧尾 00 00 80 7F（0x7F800000 小端），如 4 通道浮点 + 4 字节帧尾
//  RawData：不解析，仅统计原始字节（纯串口助手模式）
class PlotEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int protocol READ protocol WRITE setProtocol NOTIFY configChanged)
    Q_PROPERTY(QString protocolName READ protocolName NOTIFY configChanged)
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY pausedChanged)
    Q_PROPERTY(int frameCount READ frameCount NOTIFY statsChanged)
    Q_PROPERTY(int totalFrames READ totalFrames NOTIFY statsChanged)
    Q_PROPERTY(int channelCount READ channelCount NOTIFY statsChanged)
    Q_PROPERTY(int rawBytes READ rawBytes NOTIFY statsChanged)
    Q_PROPERTY(QVariantList channels READ channels NOTIFY statsChanged)

public:
    enum Protocol { FireWater = 0, JustFloat = 1, RawData = 2 };
    static constexpr int kMaxChannels = 16;
    static constexpr int kMaxFrames = 50000;

    struct Frame {
        float v[kMaxChannels];
        qint64 tUs = 0;   // 相对引擎起点的采样时间（微秒）
    };

    explicit PlotEngine(QObject *parent = nullptr);

    int protocol() const { return m_protocol; }
    void setProtocol(int protocol);
    QString protocolName() const;
    bool paused() const { return m_paused; }
    void setPaused(bool paused);
    int frameCount() const { return m_count; }
    int totalFrames() const { return m_total; }
    int channelCount() const { return m_channels; }
    int rawBytes() const { return m_rawBytes; }
    QVariantList channels() const;
    // 时间轴：相对引擎起点的毫秒时间戳（单调递增）
    double timeMsAt(int idx) const;
    double latestTimeMs() const;

    // 供 PlotView 读取（idx 为当前环形缓冲内逻辑序号：0 = 最旧）
    double xAt(int idx) const;
    float valueAt(int idx, int ch) const;
    bool channelVisible(int ch) const;
    Q_INVOKABLE void setChannelVisible(int ch, bool visible);
    Q_INVOKABLE void toggleChannel(int ch);
    Q_INVOKABLE void clear();
    Q_INVOKABLE bool exportCsv(const QUrl &url);

    void feed(const QByteArray &data);
    // 指定时间戳追加一帧（演示数据/外部回放使用）
    void addFrameAt(const QVector<float> &values, double timeMs);

    static QColor channelColor(int ch);
    static QString channelColorName(int ch);

signals:
    void configChanged();
    void pausedChanged();
    void statsChanged();
    void dataUpdated();

private:
    void addFrame(const QVector<float> &values);
    void processFireWater();
    void processJustFloat();
    void scheduleUpdate();
    void flushUpdate();
    void resetData();

    int m_protocol = FireWater;
    bool m_paused = false;
    QByteArray m_textBuf;
    QByteArray m_binBuf;
    QVector<Frame> m_ring;
    int m_head = 0;
    int m_count = 0;
    int m_channels = 0;
    int m_total = 0;
    int m_rawBytes = 0;
    bool m_visible[kMaxChannels];
    bool m_dirty = false;
    QElapsedTimer m_clock;
    QTimer m_updateTimer;
};
