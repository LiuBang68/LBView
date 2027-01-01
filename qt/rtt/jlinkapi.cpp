#include "jlinkapi.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStringList>

#ifdef Q_OS_WIN
#include <windows.h>
#include <setupapi.h>
#include <vector>
#endif

QString defaultJLinkX64Path()
{
    QStringList candidates;
    const QString env = QProcessEnvironment::systemEnvironment().value(QStringLiteral("LBVIEW_JLINK_DLL"));
    if (!env.isEmpty())
        candidates << env;

    const QString appDir = QCoreApplication::applicationDirPath();
    candidates << appDir + QStringLiteral("/JLink_x64.dll")
               << appDir + QStringLiteral("/jlink/JLink_x64.dll")
               << QStringLiteral("D:/Keil5/MDK/Segger/JLink_x64.dll")
               << QStringLiteral("C:/Program Files (x86)/SEGGER/JLink_V512/bin_x64/JLink_x64.dll");

    const QStringList roots = {
        QStringLiteral("C:/Program Files (x86)/SEGGER"),
        QStringLiteral("C:/Program Files/SEGGER"),
        QStringLiteral("D:/SEGGER")
    };
    for (const QString &root : roots) {
        QDir dir(root);
        const QStringList entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &entry : entries) {
            candidates << root + QLatin1Char('/') + entry + QStringLiteral("/bin_x64/JLink_x64.dll")
                       << root + QLatin1Char('/') + entry + QStringLiteral("/JLink_x64.dll");
        }
        candidates << root + QStringLiteral("/JLink_x64.dll");
    }

    for (const QString &path : candidates) {
        if (QFileInfo::exists(path))
            return QDir::toNativeSeparators(path);
    }
    return QString();
}

bool isJLinkPresent()
{
#ifdef Q_OS_WIN
    static const GUID kUsbDeviceGuid = {0xA5DCBF10, 0x6530, 0x11D2, {0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED}};
    HDEVINFO info = SetupDiGetClassDevsW(&kUsbDeviceGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (info == INVALID_HANDLE_VALUE)
        return false;

    bool found = false;
    SP_DEVICE_INTERFACE_DATA data;
    data.cbSize = sizeof(data);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(info, nullptr, &kUsbDeviceGuid, i, &data); ++i) {
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(info, &data, nullptr, 0, &needed, nullptr);
        if (!needed)
            continue;
        std::vector<BYTE> buffer(needed);
        auto *detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(buffer.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (SetupDiGetDeviceInterfaceDetailW(info, &data, detail, needed, nullptr, nullptr)) {
            const QString path = QString::fromWCharArray(detail->DevicePath).toLower();
            if (path.contains(QStringLiteral("vid_1366"))) {
                found = true;
                break;
            }
        }
    }
    SetupDiDestroyDeviceInfoList(info);
    return found;
#else
    return false;
#endif
}

bool JLinkApi::load(const QString &path, QString *error)
{
    unload();

    const QFileInfo info(path);
    if (!info.exists() || !info.isFile()) {
        if (error)
            *error = QStringLiteral("找不到 J-Link 动态库：%1").arg(path);
        return false;
    }

#ifdef Q_OS_WIN
    // 让 JLink_x64.dll 能加载同目录下的依赖库
    const QString dir = QDir::toNativeSeparators(info.absolutePath());
    SetDllDirectoryW(reinterpret_cast<const wchar_t *>(dir.utf16()));
    HMODULE mod = LoadLibraryW(reinterpret_cast<const wchar_t *>(info.absoluteFilePath().utf16()));
    if (!mod) {
        if (error)
            *error = QStringLiteral("加载 J-Link 动态库失败：%1 (错误码 %2)").arg(info.fileName()).arg(GetLastError());
        return false;
    }
    module = mod;

    auto resolve = [this, error](const char *name) -> FARPROC {
        FARPROC proc = GetProcAddress(static_cast<HMODULE>(module), name);
        if (!proc && error)
            *error = QStringLiteral("J-Link 动态库缺少导出函数：%1").arg(QString::fromLatin1(name));
        return proc;
    };

    open = reinterpret_cast<OpenFn>(resolve("JLINKARM_Open"));
    close = reinterpret_cast<CloseFn>(resolve("JLINKARM_Close"));
    exec = reinterpret_cast<ExecFn>(resolve("JLINKARM_ExecCommand"));
    tifSelect = reinterpret_cast<TifFn>(resolve("JLINKARM_TIF_Select"));
    setSpeed = reinterpret_cast<SpeedFn>(resolve("JLINKARM_SetSpeed"));
    connect = reinterpret_cast<ConnectFn>(resolve("JLINKARM_Connect"));
    go = reinterpret_cast<GoFn>(resolve("JLINKARM_Go"));
    rttControl = reinterpret_cast<RttControlFn>(resolve("JLINK_RTTERMINAL_Control"));
    rttRead = reinterpret_cast<RttReadFn>(resolve("JLINK_RTTERMINAL_Read"));
    rttWrite = reinterpret_cast<RttWriteFn>(resolve("JLINK_RTTERMINAL_Write"));

    if (!open || !close || !exec || !tifSelect || !setSpeed || !connect
        || !rttControl || !rttRead || !rttWrite) {
        unload();
        return false;
    }
    return true;
#else
    Q_UNUSED(error);
    return false;
#endif
}

void JLinkApi::unload()
{
#ifdef Q_OS_WIN
    if (module) {
        FreeLibrary(static_cast<HMODULE>(module));
        module = nullptr;
    }
#endif
    open = nullptr;
    close = nullptr;
    exec = nullptr;
    tifSelect = nullptr;
    setSpeed = nullptr;
    connect = nullptr;
    go = nullptr;
    rttControl = nullptr;
    rttRead = nullptr;
    rttWrite = nullptr;
}

bool JLinkApi::execCommand(const QString &cmd, QString *errorText)
{
    if (!exec) {
        if (errorText)
            *errorText = QStringLiteral("J-Link 动态库未加载");
        return false;
    }
    const QByteArray in = cmd.toLocal8Bit();
    char out[1024] = {0};
    const int result = exec(in.constData(), out, static_cast<int>(sizeof(out)));
    if (result < 0) {
        if (errorText) {
            const QString msg = QString::fromLocal8Bit(out).trimmed();
            *errorText = msg.isEmpty() ? QStringLiteral("J-Link 命令失败：%1").arg(cmd) : msg;
        }
        return false;
    }
    return true;
}
