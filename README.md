# LBView

**嵌入式调试助手 —— 串口 · 数据绘图 · 协议解析 · RTT · FreeRTOS SystemView · 逻辑分析仪**

LBView 是一款面向嵌入式开发的 Windows 桌面调试工具，把日常调试最常用的几个工具整合进一个轻量客户端：串口助手、VOFA+ 风格波形绘图、协议解析与组帧、J-Link RTT 日志、FreeRTOS SystemView 任务分析，以及开箱即用的逻辑分析仪。界面清爽，解压即用，不需要安装 Qt 或配置额外的运行环境。

![LBView 主界面](preview.png)

## 下载

- **Windows 10/11 x64 便携版**（解压即用，约 46 MB，无需安装）：
  - [GitHub Releases](https://github.com/LiuBang68/LBView/releases/latest)
  - [Gitee `release/` 目录](https://gitee.com/Liu-Bang68/LBView/tree/main/release)（附带 `.sha256` 校验文件）
- **源码**：[GitHub](https://github.com/LiuBang68/LBView) ｜ [Gitee](https://gitee.com/Liu-Bang68/LBView)

解压后双击 `LBViewQt.exe`（或 `启动 LBView.cmd`）即可运行。没有连接硬件也可以体验：启动参数加 `--demo`，四页都会自动加载演示数据。

## 界面预览

| 串口工作台（含波形绘图） | RTT 打印 |
| --- | --- |
| ![串口工作台](preview.png) | ![RTT 打印](preview-rtt.png) |
| FreeRTOS / SystemView | 逻辑分析仪 |
| ![FreeRTOS](preview-freertos.png) | ![逻辑分析仪](preview-logic.png) |

## 功能一览

### 串口工作台

- 多串口会话标签，每个会话独立配置、日志与计数；实时显示 RX/TX 字节数和速率
- 波特率、数据位、停止位、校验位、流控；UTF-8 / GBK / HEX 显示，切换编码会重解码已有日志
- 文本 / HEX 发送、追加换行、Ctrl+Enter 发送、发送历史、定时发送、常用指令预设、分块发送文件
- 日志：时间戳、自动滚动、关键字过滤、方向过滤（全部/RX/TX/SYS/ERR）、自定义高亮规则（最多 32 条）
- 支持 ANSI 彩色日志（16 色 / 256 色 / 24 位真彩色、粗体、下划线），串口与 RTT 日志均为富文本显示
- 文件传输：XMODEM（128 字节块，CRC16 / 校验和）与 YMODEM（1K 块 + 文件名/大小）收发，带进度与取消

### 数据绘图（VOFA+ 风格）

- 已并入串口工作台，与串口日志、协议解析同时工作
- 三种协议引擎：**FireWater**（文本 CSV）、**JustFloat**（小端 float32 + 帧尾 `00 00 80 7F`）、**RawData**（原始字节，即普通串口助手）
- 默认就是普通串口助手（RawData，不显示波形区）；只有选择 FireWater / JustFloat 时才展开波形区，点「收起」可切回普通串口助手
- 点开「协议引擎」下拉框后，鼠标悬停在选项上，右侧会浮出该引擎的格式说明和固件端 C 代码示例，不占界面空间
- 波形交互：滚轮缩放、拖动平移、双击自适应、悬停显示相对时间与读数、通道图例显示/隐藏、导出 CSV，Y 轴采用整数刻度

### 协议解析

- 内置自定义帧、Modbus RTU、Modbus ASCII 三种解析器，并支持 CRC-8/16/32、LRC 校验，帧字段高亮显示
- 自定义解码脚本：加载 `.js` 文件即可接入任意私有协议（`init()` / `decode(bytes)` / `flush()`），示例见 `examples/protocol/sensor_line.js`
- 协议组帧发送：按帧头、长度位置与字节数、CRC、帧尾自动组帧；Modbus 支持 03/04 读寄存器、06 写单个、16 写多个，自动计算校验，一键经当前串口发出

### RTT 打印

- 通过 64 位 `JLink_x64.dll` 直连 J-Link，读取目标芯片的 SEGGER RTT 日志
- 内置常用芯片预设（默认 STM32F103C8T6，另含 F0/F1/F4/G4/H7/GD32 等），选中后自动填充 J-Link 型号、CPU 频率与搜索范围，也可以手动改成任意型号
- 自动检测活跃通道（也可手动选通道）、UTF-8 / GBK 解码、时间戳、日志级别着色、暂停、清空、保存日志、下行发送
- 会话保存 / 离线打开（`.lbrtt`），离线状态可回看但禁止下行发送

### FreeRTOS / SystemView

- 通过 RTT 通道采集 SEGGER SystemView 事件流，实时展示任务列表：栈、优先级、激活次数、运行时间、CPU 占用
- 可拖拽、缩放的时间轴（支持跟随与手动查看），事件列表、中断行、CPU 负载统计
- 自动、手动均可；拒绝自动滚动时新事件不会打乱当前查看位置；导出 CSV
- 会话保存 / 离线打开（`.lbsv`），离线重放结果与采集时一致

### 逻辑分析仪

- 支持常见 fx2lafw 兼容分析仪（Saleae Logic、Cypress FX2、USBee、CWAV 等 10 种预设），**WinUSB 直连采集**，无需安装 sigrok 或驱动额外组件
- 8 通道，采样率 20 kHz – 24 MHz；定时采集、连续采集（最长 64 M 样本）、触发采集（上升/下降沿，预触发 0–75%）
- 14 种协议解码：UART、I2C、SPI（模式 0–3）、1-Wire、Modbus RTU、CAN 2.0、LIN、I2S、JTAG、SWD、DMX512、SMBus、HDLC/PPP、MIDI，解码色块叠加在波形上，结果可搜索、跳转与导出 CSV
- 悬停自动测量（Logic 2 风格）：鼠标停在通道上即显示占空比、频率、当前脉宽、电平与持续时间、到下一周期的时间
- 多组测量标线：ΔT、占空比、边沿计数、频率统计（f max/min/mean、周期标准差）、脉宽、自由注释、5 色标记、可拖动微调边界
- 通道行高可拖动调整、右键设置解码格式、波形缩放/平移/自适应、演示模式

### 其他

- 4 套主题：深色·深海 / 暖色·陶土 / 暗色·暖炭 / 浅色·晴空
- 无边框圆角窗口、八方向拖拽缩放、标题栏显示应用图标、版本号与当前页连接状态
- 设置自动持久化（主题、窗口布局、会话配置、面板尺寸等）
- 只有约 130 MB 内存占用，页面按需加载

## 快速上手

### 串口

1. 左侧选择串口（如 `COM6`）和波特率（如 `115200`），点击「打开串口」
2. 在下方输入框输入内容，回车或点「发送」；接收区会实时显示数据
3. 想要彩色日志或过滤？点日志区右上角「高亮规则」添加关键字规则，或在顶部过滤栏输入关键字
4. 做固件升级或传文件？点「文件传输」选择 XMODEM / YMODEM 与文件即可

### 数据绘图

1. 在串口工作台点开「协议引擎」下拉框，悬停在 **FireWater** 或 **JustFloat** 上查看数据格式和固件端示例代码
2. 选择引擎后波形区会自动展开，按说明在固件端发送对应格式的数据即可看到波形
3. 不想画波形时点波形工具栏的「收起」，回到普通串口助手界面

### RTT / FreeRTOS

1. 安装好 SEGGER J-Link 驱动/软件（默认使用 `C:\Program Files (x86)\SEGGER\JLink_V512\bin_x64\JLink_x64.dll`，路径可在页面内修改）
2. 在 RTT 或 FreeRTOS 页选择目标芯片、连接方式（SWD/JTAG）、速度后点击「连接」
3. 目标固件需集成 SEGGER RTT（FreeRTOS 页需集成 SystemView，并通过 RTT 通道输出）

### 逻辑分析仪

1. 插入兼容的分析仪（如 Saleae Logic），在左侧选择设备和采样率；
2. 选择采集模式（采样时间 / 连续采集 / 触发采样）并点击「启动采集」；
3. 右键某个通道行可设置该通道的协议解码格式及参数（波特率、帧格式等）；
4. 把鼠标停在通道波形上可以自动测量脉宽/频率；顶部「添加标线」可放置多组测量区间。

> 注意：许多 Saleae 兼容分析仪外壳上丝印的 **CH1** 对应软件里的 **D0**（第一路）。

## 命令行工具

发布包内附 `lbview-cli.exe`（`run-cli.cmd` 可直接调用），不启动界面即可自动化处理：

```bat
:: 列出串口
lbview-cli.exe ports

:: 监视 COM6 一秒，原始数据写文件
lbview-cli.exe monitor COM6 --baud 115200 --ms 1000 --out rx.bin

:: 逻辑分析仪采集并解码 D0 上的 115200 8N1 UART，输出 JSON
lbview-cli.exe logic --capture --rate 1000000 --ms 200 --mask 01 --decode D0=uart:115200:8N1 --json

:: 离线解码已保存的采样文件
lbview-cli.exe logic --file cap.bin --rate 1000000 --decode D0=uart:115200:8N1

:: XMODEM / YMODEM 发送文件（可先发送命令让设备进入接收状态）
lbview-cli.exe ymodem-send COM6 --file app.bin --pre yrx

:: SystemView 会话离线解析
lbview-cli.exe sv --file trace.lbsv
```

退出码：0 成功、1 参数/串口错误、2 超时或传输失败；标准输出只输出数据与解析结果，可直接重定向。

## 常见问题

**没有硬件可以体验吗？**
可以，启动时加 `--demo`，串口、RTT、FreeRTOS、逻辑分析仪四页都会加载内置演示数据。

**提示未检测到 J-Link？**
本工具通过 64 位 `JLink_x64.dll` 访问 J-Link，需要本机已安装 SEGGER J-Link 软件。没有连接仿真器时不会弹出 SEGGER 的对话框，而是直接提示。

**目标芯片列表里没有我的型号？**
下拉列表只是常用型号预设，选好后可以直接手动修改 J-Link 器件型号和 CPU 频率，支持任意 J-Link 支持的型号。

**逻辑分析仪无法识别？**
请确认分析仪是 fx2lafw 兼容设备（常见 Saleae Logic 等），并且已绑定 WinUSB 驱动（安装官方 Saleae 软件后会自带）。如果设备没有识别到，尝试重新插拔或点击「扫描设备」。

**为什么打开串口后没有波形？**
波形区默认收起，普通串口助手就是 RawData 模式。需要绘图时在「协议引擎」下拉框选择 FireWater 或 JustFloat，波形区会自动展开。

**日志颜色没有显示？**
需要固件输出 ANSI 转义序列（如 `\x1b[31mERROR\x1b[0m`），LBView 会自动解析成彩色文本。

**数据绘图怎么在固件里发送数据？**
在串口工作台点开「协议引擎」下拉框，鼠标悬停在引擎选项上即可看到对应格式说明与 C 代码示例。

**我的配置保存在哪里？**
配置保存在当前用户的注册表中（`HKCU\Software\LBView`，可随卸载或重置清理），日志只有手动点击「保存日志」才会写入文件。

## 目录结构

```text
LBView/
├─ qt/                         主程序源码（Qt 6.8.3 + QML + C++20 + CMake）
│  ├─ serial/                  串口工作台与文件传输
│  ├─ protocol/                协议解析与自定义脚本
│  ├─ plot/                    数据绘图（FireWater / JustFloat / RawData）
│  ├─ rtt/                     RTT 日志与 FreeRTOS / SystemView
│  ├─ logic/                   逻辑分析仪（WinUSB 直连与协议解码）
│  ├─ ui/                      QML 界面与主题
│  ├─ cli/                     命令行工具 lbview-cli
│  ├─ common/                  芯片预设、应用图标
│  └─ tests/                   自测程序
├─ firmware/LBView_F103_Test/  STM32F103C8T6 测试固件（RTT / SystemView / 测试信号）
├─ examples/protocol/          自定义解码脚本示例
├─ tools/sigrok-firmware/      fx2lafw 固件（首次连接分析仪时自动上传）
├─ preview*.png                界面预览图
└─ docs/DEVELOPMENT.md         开发文档（构建、测试、实现细节）
```

## 从源码构建

需要 Qt 6.8.3（含 Qt SerialPort）、MinGW 13.1 与 CMake / Ninja，详见 [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md)。

```powershell
$env:Path = "D:\Qt\6.8.3\mingw_64\bin;D:\Qt\Tools\mingw1310_64\bin;$env:Path"
cd qt
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=D:/Qt/6.8.3/mingw_64 -DCMAKE_CXX_COMPILER=D:/Qt/Tools/mingw1310_64/bin/g++.exe
cmake --build build
```

## 第三方组件

- [Qt 6.8.3](https://www.qt.io/)（界面与运行库，随发布包分发）
- [fx2lafw](https://sigrok.org/) 固件（GPLv2，许可证见 `tools/sigrok-firmware/COPYING`），逻辑分析仪连接时自动上传
- SEGGER J-Link DLL（运行时动态加载，需本机自行安装 SEGGER J-Link 软件）
