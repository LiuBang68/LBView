#include "fx2lafwusb.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QThread>
#include <vector>

#include <setupapi.h>

namespace {

// GUID_DEVINTERFACE_USB_DEVICE
const GUID kUsbDeviceInterfaceGuid = {
    0xA5DCBF10, 0x6530, 0x11D2, { 0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED }
};

struct Fx2Profile {
    quint16 vid;
    quint16 pid;
    const char *vendor;
    const char *model;
    const char *firmware;
};

// 与 libsigrok supported_fx2[] 中常用设备对应
const Fx2Profile kProfiles[] = {
    { 0x0925, 0x3881, "Saleae", "Logic", "fx2lafw-saleae-logic.fw" },
    { 0x04b4, 0x8613, "Cypress", "FX2", "fx2lafw-cypress-fx2.fw" },
    { 0x1d50, 0x608c, "sigrok", "FX2 LA (8ch)", "fx2lafw-sigrok-fx2-8ch.fw" },
    { 0x1d50, 0x608d, "sigrok", "FX2 LA (16ch)", "fx2lafw-sigrok-fx2-16ch.fw" },
    { 0x08a9, 0x0009, "CWAV", "USBee SX", "fx2lafw-cwav-usbeesx.fw" },
    { 0x08a9, 0x0005, "CWAV", "USBee ZX", "fx2lafw-cwav-usbeezx.fw" },
    { 0x08a9, 0x0014, "CWAV", "USBee AX", "fx2lafw-cwav-usbeeax.fw" },
    { 0x08a9, 0x0015, "CWAV", "USBee DX", "fx2lafw-cwav-usbeedx.fw" },
    { 0x16d0, 0x0498, "Braintechnology", "USB-LPS", "fx2lafw-braintechnology-usb-lps.fw" },
};

const Fx2Profile *findProfile(quint16 vid, quint16 pid)
{
    for (const Fx2Profile &p : kProfiles) {
        if (p.vid == vid && p.pid == pid)
            return &p;
    }
    return nullptr;
}

bool parseVidPid(const QString &path, quint16 *vidOut, quint16 *pidOut)
{
    const QString lower = path.toLower();
    const int vi = lower.indexOf(QStringLiteral("vid_"));
    const int pi = lower.indexOf(QStringLiteral("pid_"));
    if (vi < 0 || pi < 0)
        return false;
    bool okV = false;
    bool okP = false;
    const uint v = lower.mid(vi + 4, 4).toUInt(&okV, 16);
    const uint p = lower.mid(pi + 4, 4).toUInt(&okP, 16);
    if (!okV || !okP)
        return false;
    *vidOut = static_cast<quint16>(v);
    *pidOut = static_cast<quint16>(p);
    return true;
}

} // namespace

Fx2LafwUsb::Fx2LafwUsb() = default;

Fx2LafwUsb::~Fx2LafwUsb()
{
    close();
}

QList<Fx2DeviceInfo> Fx2LafwUsb::enumerate()
{
    QList<Fx2DeviceInfo> result;
    HDEVINFO devInfo = SetupDiGetClassDevsW(&kUsbDeviceInterfaceGuid, nullptr, nullptr,
                                            DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devInfo == INVALID_HANDLE_VALUE)
        return result;

    for (DWORD i = 0; ; ++i) {
        SP_DEVICE_INTERFACE_DATA iface;
        ZeroMemory(&iface, sizeof(iface));
        iface.cbSize = sizeof(iface);
        if (!SetupDiEnumDeviceInterfaces(devInfo, nullptr, &kUsbDeviceInterfaceGuid, i, &iface))
            break;

        DWORD required = 0;
        SetupDiGetDeviceInterfaceDetailW(devInfo, &iface, nullptr, 0, &required, nullptr);
        if (required == 0)
            continue;
        QByteArray buffer(static_cast<int>(required), 0);
        auto *detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(buffer.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(devInfo, &iface, detail, required, nullptr, nullptr))
            continue;

        const QString path = QString::fromWCharArray(detail->DevicePath);
        quint16 vid = 0;
        quint16 pid = 0;
        if (!parseVidPid(path, &vid, &pid))
            continue;
        const Fx2Profile *prof = findProfile(vid, pid);
        if (!prof)
            continue;

        Fx2DeviceInfo info;
        info.vid = vid;
        info.pid = pid;
        info.vendor = QString::fromLatin1(prof->vendor);
        info.model = QString::fromLatin1(prof->model);
        info.firmware = QString::fromLatin1(prof->firmware);
        info.path = path;
        result.append(info);
    }
    SetupDiDestroyDeviceInfoList(devInfo);
    return result;
}

QString Fx2LafwUsb::firmwareDir()
{
    const QString env = QProcessEnvironment::systemEnvironment().value(QStringLiteral("LBVIEW_FX2_FIRMWARE_DIR"));
    if (!env.isEmpty() && QDir(env).exists())
        return QDir(env).absolutePath();

    const QString appDir = QCoreApplication::applicationDirPath();
    const QString curDir = QDir::currentPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/tools/sigrok-firmware"),
        appDir + QStringLiteral("/tools/sigrok-cli/share/sigrok-firmware"),
        appDir + QStringLiteral("/../../tools/sigrok-cli/share/sigrok-firmware"),
        appDir + QStringLiteral("/../tools/sigrok-cli/share/sigrok-firmware"),
        curDir + QStringLiteral("/tools/sigrok-firmware"),
        curDir + QStringLiteral("/tools/sigrok-cli/share/sigrok-firmware"),
        curDir + QStringLiteral("/../tools/sigrok-cli/share/sigrok-firmware"),
    };
    for (const QString &c : candidates) {
        QDir dir(c);
        if (dir.exists() && !dir.entryList({QStringLiteral("fx2lafw-*.fw")}, QDir::Files).isEmpty())
            return dir.absolutePath();
    }
    return QString();
}

bool Fx2LafwUsb::open(const QString &devicePath)
{
    close();
    m_error.clear();
    // WinUSB 设备句柄需要 FILE_FLAG_OVERLAPPED（异步 bulk 读取使用 OVERLAPPED）
    m_file = CreateFileW(reinterpret_cast<LPCWSTR>(devicePath.utf16()),
                         GENERIC_READ | GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
    if (m_file == INVALID_HANDLE_VALUE) {
        m_error = QStringLiteral("无法打开设备（Win32 错误 %1）").arg(GetLastError());
        return false;
    }
    if (!WinUsb_Initialize(m_file, &m_winusb)) {
        m_error = QStringLiteral("WinUSB 初始化失败（Win32 错误 %1），请确认设备驱动为 WinUSB").arg(GetLastError());
        CloseHandle(m_file);
        m_file = INVALID_HANDLE_VALUE;
        m_winusb = nullptr;
        return false;
    }
    return true;
}

void Fx2LafwUsb::close()
{
    if (m_winusb) {
        WinUsb_Free(m_winusb);
        m_winusb = nullptr;
    }
    if (m_file != INVALID_HANDLE_VALUE) {
        CloseHandle(m_file);
        m_file = INVALID_HANDLE_VALUE;
    }
    m_bulkIn = 0;
}

bool Fx2LafwUsb::controlTransfer(quint8 requestType, quint8 request, quint16 value,
                                 quint16 index, void *data, quint16 length)
{
    if (!m_winusb) {
        m_error = QStringLiteral("USB 设备未打开");
        return false;
    }
    WINUSB_SETUP_PACKET setup;
    ZeroMemory(&setup, sizeof(setup));
    setup.RequestType = requestType;
    setup.Request = request;
    setup.Value = value;
    setup.Index = index;
    setup.Length = length;

    OVERLAPPED ov;
    ZeroMemory(&ov, sizeof(ov));
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ULONG transferred = 0;
    BOOL ok = WinUsb_ControlTransfer(m_winusb, setup, static_cast<PUCHAR>(data), length, &transferred, &ov);
    DWORD err = ok ? ERROR_SUCCESS : GetLastError();
    if (!ok && err == ERROR_IO_PENDING) {
        const DWORD wait = WaitForSingleObject(ov.hEvent, 1000);
        if (wait == WAIT_OBJECT_0) {
            if (WinUsb_GetOverlappedResult(m_winusb, &ov, &transferred, TRUE)) {
                ok = TRUE;
                err = ERROR_SUCCESS;
            } else {
                err = GetLastError();
            }
        } else {
            CancelIoEx(m_file, &ov);
            WaitForSingleObject(ov.hEvent, 1000);
            err = ERROR_TIMEOUT;
        }
    }
    CloseHandle(ov.hEvent);
    if (!ok) {
        m_error = QStringLiteral("控制传输失败（请求 0x%1，Win32 错误 %2）")
                      .arg(request, 2, 16, QChar('0')).arg(err);
        return false;
    }
    return true;
}

bool Fx2LafwUsb::firmwareReady(quint8 *majorOut, quint8 *minorOut)
{
    quint8 vi[2] = {0, 0};
    if (!controlIn(0xB0, 0, 0, vi, 2))
        return false;
    if (vi[0] != 1)
        return false;
    if (majorOut)
        *majorOut = vi[0];
    if (minorOut)
        *minorOut = vi[1];
    return true;
}

bool Fx2LafwUsb::uploadFirmware(const QByteArray &firmware)
{
    if (firmware.isEmpty()) {
        m_error = QStringLiteral("固件文件为空");
        return false;
    }
    // 让 8051 保持复位（vendor OUT 0xA0, wValue=0xE600, 1 字节 1）
    quint8 hold = 1;
    if (!controlOut(0xA0, 0xE600, 0, &hold, 1))
        return false;

    int offset = 0;
    while (offset < firmware.size()) {
        const int chunk = qMin(4096, firmware.size() - offset);
        if (!controlOut(0xA0, static_cast<quint16>(offset), 0,
                        firmware.constData() + offset, static_cast<quint16>(chunk)))
            return false;
        offset += chunk;
    }

    // 释放复位：CPU 开始运行新固件并重新枚举；该请求可能因设备立即断开而失败，忽略结果
    quint8 run = 0;
    controlOut(0xA0, 0xE600, 0, &run, 1);
    return true;
}

bool Fx2LafwUsb::configureBulkIn()
{
    if (!m_winusb) {
        m_error = QStringLiteral("USB 设备未打开");
        return false;
    }
    USB_INTERFACE_DESCRIPTOR ifaceDesc;
    ZeroMemory(&ifaceDesc, sizeof(ifaceDesc));
    if (!WinUsb_QueryInterfaceSettings(m_winusb, 0, &ifaceDesc)) {
        m_error = QStringLiteral("读取 USB 接口描述符失败（Win32 错误 %1）").arg(GetLastError());
        return false;
    }
    m_bulkIn = 0;
    for (UCHAR i = 0; i < ifaceDesc.bNumEndpoints; ++i) {
        WINUSB_PIPE_INFORMATION pipeInfo;
        ZeroMemory(&pipeInfo, sizeof(pipeInfo));
        if (!WinUsb_QueryPipe(m_winusb, 0, i, &pipeInfo))
            continue;
        if (pipeInfo.PipeId == 0x82) {
            m_bulkIn = pipeInfo.PipeId;
            break;
        }
    }
    if (m_bulkIn == 0) {
        m_error = QStringLiteral("未找到采样数据端点 EP2 IN（0x82），设备固件可能未正确加载");
        return false;
    }
    // 单笔读取的超时由线程的 OVERLAPPED 等待控制，这里不启用管道级超时
    ULONG timeout = 0;
    WinUsb_SetPipePolicy(m_winusb, m_bulkIn, PIPE_TRANSFER_TIMEOUT, sizeof(timeout), &timeout);
    return true;
}

bool Fx2LafwUsb::start(double sampleRateHz)
{
    const qint64 rate = qRound64(sampleRateHz);
    if (rate <= 0) {
        m_error = QStringLiteral("无效的采样率");
        return false;
    }
    // 与 libsigrok fx2lafw command_start_acquisition 相同的时钟源与 GPIF 延时计算
    quint8 flags = 0;
    int delay = -1;
    if (rate <= 48000000 && (48000000 % rate) == 0) {
        flags = 1u << 6; // CMD_START_FLAGS_CLK_48MHZ
        delay = static_cast<int>(48000000 / rate) - 1;
        if (delay > 6 * 256)
            delay = 0;
    }
    if (delay == 0 && rate <= 30000000 && (30000000 % rate) == 0) {
        flags = 0; // 30 MHz 时钟源
        delay = static_cast<int>(30000000 / rate) - 1;
    }
    if (delay < 0 || delay > 6 * 256) {
        m_error = QStringLiteral("不支持的采样率：%1 Hz").arg(rate);
        return false;
    }
    const quint8 cmd[3] = {
        flags,
        static_cast<quint8>((delay >> 8) & 0xFF),
        static_cast<quint8>(delay & 0xFF),
    };
    return controlOut(0xB1, 0, 0, cmd, sizeof(cmd));
}

bool Fx2LafwUsb::submitRead(char *buf, int capacity, OVERLAPPED *ov, bool *completedNow, int *bytesNow)
{
    if (!m_winusb || m_bulkIn == 0) {
        m_error = QStringLiteral("USB 设备未就绪");
        return false;
    }
    ResetEvent(ov->hEvent);
    ov->Internal = 0;
    ov->InternalHigh = 0;
    ov->Offset = 0;
    ov->OffsetHigh = 0;
    ULONG transferred = 0;
    const BOOL ok = WinUsb_ReadPipe(m_winusb, m_bulkIn, reinterpret_cast<PUCHAR>(buf),
                                    static_cast<ULONG>(capacity), &transferred, ov);
    if (ok) {
        if (completedNow)
            *completedNow = true;
        if (bytesNow)
            *bytesNow = static_cast<int>(transferred);
        return true;
    }
    const DWORD err = GetLastError();
    if (err == ERROR_IO_PENDING) {
        if (completedNow)
            *completedNow = false;
        return true;
    }
    m_error = QStringLiteral("USB 读取提交失败（Win32 错误 %1）").arg(err);
    return false;
}

int Fx2LafwUsb::waitRead(OVERLAPPED *ov, int timeoutMs, int *bytesOut)
{
    const DWORD wait = WaitForSingleObject(ov->hEvent, timeoutMs < 0 ? INFINITE : static_cast<DWORD>(timeoutMs));
    if (wait == WAIT_TIMEOUT)
        return 0;
    if (wait != WAIT_OBJECT_0) {
        m_error = QStringLiteral("等待 USB 读取完成失败（Win32 错误 %1）").arg(GetLastError());
        return -1;
    }
    ULONG transferred = 0;
    if (!WinUsb_GetOverlappedResult(m_winusb, ov, &transferred, FALSE)) {
        const DWORD err = GetLastError();
        if (err == ERROR_OPERATION_ABORTED || err == ERROR_SEM_TIMEOUT) {
            if (bytesOut)
                *bytesOut = 0;
            return 1;
        }
        m_error = QStringLiteral("USB 读取失败（Win32 错误 %1）").arg(err);
        return -1;
    }
    if (bytesOut)
        *bytesOut = static_cast<int>(transferred);
    return 1;
}

void Fx2LafwUsb::abortPipe()
{
    if (m_winusb && m_bulkIn != 0) {
        WinUsb_AbortPipe(m_winusb, m_bulkIn);
        WinUsb_ResetPipe(m_winusb, m_bulkIn);
    }
}

// ===================== 采集线程 =====================

Fx2CaptureThread::Fx2CaptureThread(const Config &config, QObject *parent)
    : QThread(parent)
    , m_cfg(config)
{
    m_stop.storeRelease(0);
}

void Fx2CaptureThread::requestStop()
{
    m_stop.storeRelease(1);
}

void Fx2CaptureThread::setError(const QString &text)
{
    m_error = text;
}

void Fx2CaptureThread::run()
{
    const auto devices = Fx2LafwUsb::enumerate();
    Fx2DeviceInfo info;
    bool haveCandidate = false;
    for (const Fx2DeviceInfo &d : devices) {
        if (m_cfg.vid == 0 || (d.vid == m_cfg.vid && d.pid == m_cfg.pid)) {
            info = d;
            haveCandidate = true;
            break;
        }
    }
    if (!haveCandidate) {
        setError(QStringLiteral("未检测到可直连的逻辑分析仪"));
        return;
    }
    m_deviceName = info.name();

    Fx2LafwUsb usb;
    auto openAndCheck = [&](const Fx2DeviceInfo &di) -> bool {
        if (!usb.open(di.path))
            return false;
        if (usb.firmwareReady())
            return true;
        usb.close();
        return false;
    };

    // 调试用：设置 LBVIEW_FX2_FORCE_UPLOAD 可强制重传固件（等效复位设备状态）
    const bool forceUpload = qEnvironmentVariableIsSet("LBVIEW_FX2_FORCE_UPLOAD");
    bool ready = !forceUpload && openAndCheck(info);
    if (!ready) {
        // 设备尚未运行 fx2lafw 固件：上传固件并等待重新枚举
        const QString fwDir = m_cfg.firmwareDir.isEmpty() ? Fx2LafwUsb::firmwareDir() : m_cfg.firmwareDir;
        const QString fwName = m_cfg.firmwareName.isEmpty() ? info.firmware : m_cfg.firmwareName;
        if (fwDir.isEmpty()) {
            setError(QStringLiteral("未找到 fx2lafw 固件目录（tools/sigrok-firmware 或 tools/sigrok-cli/share/sigrok-firmware）"));
            return;
        }
        const QString fwPath = QDir(fwDir).filePath(fwName);
        QFile fwFile(fwPath);
        if (!fwFile.open(QIODevice::ReadOnly)) {
            setError(QStringLiteral("无法读取固件文件：%1").arg(fwPath));
            return;
        }
        const QByteArray firmware = fwFile.readAll();
        fwFile.close();

        if (!usb.open(info.path)) {
            setError(QStringLiteral("打开 USB 设备失败：%1").arg(usb.errorText()));
            return;
        }
        const bool uploaded = usb.uploadFirmware(firmware);
        const QString uploadError = usb.errorText();
        usb.close();
        if (!uploaded) {
            setError(QStringLiteral("上传 fx2lafw 固件失败：%1").arg(uploadError));
            return;
        }
        m_firmwareUploaded = true;
        if (m_stop.loadAcquire())
            return;

        bool reenumerated = false;
        for (int waited = 0; waited < 5000 && !m_stop.loadAcquire(); waited += 100) {
            QThread::msleep(100);
            const auto list = Fx2LafwUsb::enumerate();
            for (const Fx2DeviceInfo &d : list) {
                if (d.vid != info.vid || d.pid != info.pid)
                    continue;
                if (openAndCheck(d)) {
                    info = d;
                    reenumerated = true;
                    break;
                }
            }
            if (reenumerated)
                break;
        }
        if (!reenumerated) {
            setError(QStringLiteral("固件已上传，但设备未重新枚举（请确认已安装 WinUSB 驱动）"));
            return;
        }
    }
    if (m_stop.loadAcquire()) {
        usb.close();
        return;
    }
    if (!usb.configureBulkIn()) {
        setError(usb.errorText());
        usb.close();
        return;
    }
    if (!usb.start(m_cfg.sampleRate)) {
        setError(usb.errorText());
        usb.close();
        return;
    }
    emit captureStarted(m_firmwareUploaded);

    // 多笔异步 bulk IN 同时在途：FX2 只有很小的 FIFO，单笔同步读取在高速采样下来不及补请求会溢出停采。
    // 每笔约 8ms 数据量（最多 64KB），共 32 笔在途（与 libsigrok 的 32 个 transfer 类似）。
    const qint64 rateInt = qMax<qint64>(1000, qRound64(m_cfg.sampleRate));
    int requestSize = static_cast<int>(rateInt * 8 / 1000);
    requestSize = qBound(512, requestSize, 65536);
    requestSize = (requestSize + 511) & ~511;
    if (requestSize > 65536)
        requestSize = 65536;
    constexpr int kSlotCount = 32;

    struct ReadSlot {
        OVERLAPPED ov;
        QByteArray buffer;
        bool pending = false;
        bool completedNow = false;
        int nowBytes = 0;
    };
    std::vector<ReadSlot> readSlots(kSlotCount);
    bool poolOk = true;
    for (ReadSlot &s : readSlots) {
        ZeroMemory(&s.ov, sizeof(s.ov));
        s.ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        s.buffer.resize(requestSize);
        if (!s.ov.hEvent) {
            poolOk = false;
            break;
        }
    }
    if (!poolOk)
        setError(QStringLiteral("创建 USB 读取事件失败"));

    int head = 0;
    qint64 total = 0;
    const qint64 limit = m_cfg.limitSamples;

    for (int i = 0; poolOk && i < kSlotCount; ++i) {
        ReadSlot &s = readSlots[i];
        if (!usb.submitRead(s.buffer.data(), requestSize, &s.ov, &s.completedNow, &s.nowBytes)) {
            setError(usb.lastIoError());
            poolOk = false;
            break;
        }
        s.pending = !s.completedNow;
    }

    if (poolOk) {
        QElapsedTimer silence;
        silence.start();
        qint64 lastDataAt = 0;
        constexpr qint64 kStallMs = 500;
        while (!m_stop.loadAcquire()) {
            ReadSlot &s = readSlots[head];
            int bytes = 0;
            if (s.completedNow) {
                bytes = s.nowBytes;
                s.completedNow = false;
                s.nowBytes = 0;
                s.pending = false;
            } else {
                const int r = usb.waitRead(&s.ov, 100, &bytes);
                if (r == 0) {
                    if (silence.elapsed() - lastDataAt >= kStallMs) {
                        setError(QStringLiteral("USB 数据流中断：设备已停止发送（已采集 %1 样本，请检查 USB 连接/带宽或降低采样率）").arg(total));
                        break;
                    }
                    continue;
                }
                if (r < 0) {
                    setError(usb.lastIoError());
                    break;
                }
                s.pending = false;
            }
            if (bytes > 0) {
                lastDataAt = silence.elapsed();
                int emitN = bytes;
                if (limit > 0 && total + emitN > limit)
                    emitN = static_cast<int>(limit - total);
                if (emitN > 0) {
                    emit chunkReady(QByteArray(s.buffer.constData(), emitN));
                    total += emitN;
                }
                if (limit > 0 && total >= limit)
                    break;
            }
            if (m_stop.loadAcquire())
                break;
            bool doneNow = false;
            int nowBytes = 0;
            if (!usb.submitRead(s.buffer.data(), requestSize, &s.ov, &doneNow, &nowBytes)) {
                setError(usb.lastIoError());
                break;
            }
            s.completedNow = doneNow;
            s.nowBytes = nowBytes;
            s.pending = !doneNow;
            head = (head + 1) % kSlotCount;
        }
    }

    // 中止所有在途请求并等待其收尾，再释放缓冲区与事件
    if (poolOk) {
        usb.abortPipe();
        for (ReadSlot &s : readSlots) {
            if (s.pending) {
                WaitForSingleObject(s.ov.hEvent, 200);
                s.pending = false;
            }
        }
    }
    for (ReadSlot &s : readSlots) {
        if (s.ov.hEvent) {
            CloseHandle(s.ov.hEvent);
            s.ov.hEvent = nullptr;
        }
    }
    usb.close();
}
