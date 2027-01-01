#ifndef FX2LAFWUSB_H
#define FX2LAFWUSB_H

#include <QAtomicInt>
#include <QByteArray>
#include <QList>
#include <QString>
#include <QThread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winusb.h>

// 支持 fx2lafw 固件的设备描述（与 libsigrok 的 supported_fx2 对应）
struct Fx2DeviceInfo {
    quint16 vid = 0;
    quint16 pid = 0;
    QString vendor;
    QString model;
    QString firmware; // 固件文件名，如 fx2lafw-saleae-logic.fw
    QString path;     // Windows 设备接口路径（\\?\usb#vid_...）
    QString name() const { return vendor + QLatin1Char(' ') + model; }
};

// 基于 WinUSB 的 fx2lafw 直连设备（不需要 libusb / sigrok-cli）
class Fx2LafwUsb
{
public:
    Fx2LafwUsb();
    ~Fx2LafwUsb();

    // 枚举当前已插入且受支持的 FX2 逻辑分析仪
    static QList<Fx2DeviceInfo> enumerate();
    // 查找固件目录（含 fx2lafw-*.fw），找不到返回空
    static QString firmwareDir();

    bool open(const QString &devicePath);
    void close();
    bool isOpen() const { return m_winusb != nullptr; }
    QString errorText() const { return m_error; }

    // 判断设备上是否已经运行 fx2lafw 固件（GET_FW_VERSION 返回 1.x）
    bool firmwareReady(quint8 *majorOut = nullptr, quint8 *minorOut = nullptr);
    // ezusb 固件下载（Hold CPU reset → 分块写入 → 释放复位）
    bool uploadFirmware(const QByteArray &firmware);

    // 固件启动后查找 EP2 IN（0x82）批量端点
    bool configureBulkIn();
    // 发送 0xB1 START 采样命令（采样率 → 时钟源 + GPIF 延时）
    bool start(double sampleRateHz);
    // 异步批量读：把一个 EP2 IN 请求挂起（ov 由调用方分配，hEvent 为手动复位事件）
    bool submitRead(char *buf, int capacity, OVERLAPPED *ov, bool *completedNow, int *bytesNow);
    // 等待请求完成：1 已处理（bytesOut 为字节数，取消/超时视为 0），0 等待超时，-1 错误
    int waitRead(OVERLAPPED *ov, int timeoutMs, int *bytesOut);
    void abortPipe();
    QString lastIoError() const { return m_error; }

private:
    bool controlTransfer(quint8 requestType, quint8 request, quint16 value,
                         quint16 index, void *data, quint16 length);
    bool controlIn(quint8 request, quint16 value, quint16 index, void *data, quint16 length)
    {
        return controlTransfer(0xC0, request, value, index, data, length);
    }
    bool controlOut(quint8 request, quint16 value, quint16 index, const void *data, quint16 length)
    {
        return controlTransfer(0x40, request, value, index, const_cast<void *>(data), length);
    }

    HANDLE m_file = INVALID_HANDLE_VALUE;
    WINUSB_INTERFACE_HANDLE m_winusb = nullptr;
    UCHAR m_bulkIn = 0;
    QString m_error;
};

// 后台采集线程：打开设备（必要时自动上传固件）→ START → 持续 bulk 读取
class Fx2CaptureThread : public QThread
{
    Q_OBJECT
public:
    struct Config {
        quint16 vid = 0;
        quint16 pid = 0;
        double sampleRate = 1000000.0;
        qint64 limitSamples = 0; // 0 表示不限（连续采集/触发等待）
        QString firmwareDir;     // 为空则自动查找
        QString firmwareName;    // 为空则按 VID/PID 查表
    };

    explicit Fx2CaptureThread(const Config &config, QObject *parent = nullptr);
    void requestStop();
    QString errorText() const { return m_error; }
    bool firmwareUploaded() const { return m_firmwareUploaded; }
    QString deviceName() const { return m_deviceName; }

signals:
    void chunkReady(const QByteArray &chunk);
    void captureStarted(bool firmwareUploaded);

protected:
    void run() override;

private:
    void setError(const QString &text);

    Config m_cfg;
    QAtomicInt m_stop;
    QString m_error;
    bool m_firmwareUploaded = false;
    QString m_deviceName;
};

#endif // FX2LAFWUSB_H
