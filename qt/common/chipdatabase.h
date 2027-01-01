#pragma once

#include <QVariantList>
#include <QVariantMap>
#include <QString>

// 常用 Cortex-M 芯片预设：界面显示名、J-Link 器件名、主频与 RTT 默认搜索范围。
// 后续新增芯片只需在这里追加一条；界面上的 J-Link 型号/主频也允许手动修改以支持任意芯片。
inline QVariantList lbviewChipList()
{
    auto make = [](const QString &name, const QString &device, int cpuFreq,
                   const QString &ramStart, const QString &ramSize) {
        QVariantMap m;
        m.insert(QStringLiteral("name"), name);
        m.insert(QStringLiteral("device"), device);
        m.insert(QStringLiteral("cpuFreq"), cpuFreq);
        m.insert(QStringLiteral("ramStart"), ramStart);
        m.insert(QStringLiteral("ramSize"), ramSize);
        return m;
    };

    return {
        make(QStringLiteral("STM32F103C8T6"), QStringLiteral("STM32F103C8"), 72000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x5000")),
        make(QStringLiteral("STM32F103CBT6"), QStringLiteral("STM32F103CB"), 72000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x5000")),
        make(QStringLiteral("STM32F103RCT6"), QStringLiteral("STM32F103RC"), 72000000,
             QStringLiteral("0x20000000"), QStringLiteral("0xC000")),
        make(QStringLiteral("STM32F103ZET6"), QStringLiteral("STM32F103ZE"), 72000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x10000")),
        make(QStringLiteral("STM32F030F4P6"), QStringLiteral("STM32F030F4"), 48000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x1000")),
        make(QStringLiteral("STM32F401CCU6"), QStringLiteral("STM32F401CC"), 84000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x10000")),
        make(QStringLiteral("STM32F411CEU6"), QStringLiteral("STM32F411CE"), 100000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x20000")),
        make(QStringLiteral("STM32F407VET6"), QStringLiteral("STM32F407VE"), 168000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x20000")),
        make(QStringLiteral("STM32F429IGT6"), QStringLiteral("STM32F429IG"), 180000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x20000")),
        make(QStringLiteral("STM32G431CBT6"), QStringLiteral("STM32G431CB"), 170000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x8000")),
        make(QStringLiteral("STM32H743VIT6"), QStringLiteral("STM32H743VI"), 480000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x20000")),
        make(QStringLiteral("GD32F103C8T6"), QStringLiteral("GD32F103C8"), 108000000,
             QStringLiteral("0x20000000"), QStringLiteral("0x5000"))
    };
}
