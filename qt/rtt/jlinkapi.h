#pragma once

#include <QString>

// J-Link 64 位 SDK 动态加载封装。
// 所有函数指针只在工作线程中使用，避免跨线程调用 DLL。
struct JLinkApi
{
    using OpenFn = const char *(*)();
    using CloseFn = void (*)();
    using ExecFn = int (*)(const char *cmd, char *output, int outputSize);
    using TifFn = int (*)(int interfaceId);
    using SpeedFn = void (*)(int speedKhz);
    using ConnectFn = int (*)();
    using GoFn = void (*)();
    using RttControlFn = int (*)(unsigned int cmd, void *arg);
    using RttReadFn = int (*)(unsigned int bufferIndex, char *buffer, unsigned int bufferSize);
    using RttWriteFn = int (*)(unsigned int bufferIndex, const char *buffer, unsigned int bufferSize);

    void *module = nullptr;
    OpenFn open = nullptr;
    CloseFn close = nullptr;
    ExecFn exec = nullptr;
    TifFn tifSelect = nullptr;
    SpeedFn setSpeed = nullptr;
    ConnectFn connect = nullptr;
    GoFn go = nullptr;
    RttControlFn rttControl = nullptr;
    RttReadFn rttRead = nullptr;
    RttWriteFn rttWrite = nullptr;

    bool load(const QString &path, QString *error);
    void unload();
    bool isLoaded() const { return module != nullptr; }


    // 执行 J-Link 命令，失败时返回 false 并填充 errorText
    bool execCommand(const QString &cmd, QString *errorText = nullptr);
};

// 查找本机可用的 64 位 JLink_x64.dll（环境变量、程序目录、常见 SEGGER 安装目录）
QString defaultJLinkX64Path();

// 通过 USB 设备接口判断当前是否插着 J-Link（VID 0x1366）。
// 不调用 JLink DLL 的枚举函数：V5.12 的 JLINKARM_EMU_GetList 在卸载时会崩溃。
bool isJLinkPresent();
