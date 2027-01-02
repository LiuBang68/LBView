# LBView 开发文档

面向开发者的技术说明：构建、测试、内部实现要点、测试固件与发布流程。用户使用说明见根目录 [README.md](../README.md)。

- 技术栈：Qt 6.8.3 + QML + C++20 + CMake（旧 Electron 版源码保留在 git 历史与 `electron-legacy` 标签中）
- 当前版本：v1.2.0

## 目录结构

```text
LBView/
├─ qt/                         Qt 6.8.3 + QML + CMake 工程（按模块分目录）
│  ├─ CMakeLists.txt           构建脚本（LBViewQt 主程序 + lbview-cli + serial_selftest 自测）
│  ├─ main.cpp                 程序入口、命令行参数（--demo/--theme/--tab/--screenshot）
│  ├─ serial/                  串口：日志模型、会话（QSerialPort/收发/定时/协议/绘图）、多实例管理、XMODEM/YMODEM
│  ├─ protocol/                协议解析：自定义帧 / Modbus RTU / ASCII / 自定义脚本（QJSEngine 插件）、帧列表模型
│  ├─ plot/                    数据绘图：FireWater/JustFloat/RawData 协议引擎、波形绘制控件 PlotView
│  ├─ rtt/                     RTT / FreeRTOS：JLink 动态加载、RTT 日志模型与会话、SystemView 解析、FreeRTOS 时间轴
│  ├─ logic/                   逻辑分析仪：WinUSB 直连（fx2lafwusb）、采集逻辑（logicmanager）、增量协议解码引擎（logicdecoders）、解码结果增量模型（logicdecodemodel）、波形自绘控件 LogicWaveItem
│  ├─ ui/                      界面：Main.qml、App*.qml 通用控件、主题管理 ThemeManager
│  ├─ cli/cli_main.cpp         命令行无头模式（lbview-cli.exe：监视/解析/XMODEM/YMODEM）
│  ├─ common/                  chipdatabase.h 芯片预设、app.ico / app.png / app.rc 应用图标（exe 内嵌 + Qt 资源）
│  ├─ tests/serial_selftest.cpp  自测（串口回环、协议/脚本、持久化、RTT/SystemView/J-Link、逻辑分析仪、绘图、性能）
│  └─ build/                   本地构建输出（不提交仓库）
├─ examples/protocol/          自定义解码脚本示例（sensor_line.js）
├─ tools/sigrok-firmware/      fx2lafw 固件（WinUSB 直连自动上传用，约 200 KB 含许可证；GPLv2）
├─ tools/sigrok-cli/           可选兜底（Git 仓库与便携版均不包含；需要时把 sigrok-cli.exe 放到此目录）
├─ firmware/LBView_F103_Test/  STM32F103C8T6 测试固件（FreeRTOS + RTT + SystemView + USART1/测试信号）
├─ docs/                       本文档、发布包说明等
└─ preview*.png                界面预览图
```

## 环境与构建

- Qt 6.8.3（`D:\Qt\6.8.3\mingw_64`）+ MinGW 13.1（`D:\Qt\Tools\mingw1310_64`）+ Qt Creator（`D:\Qt\Tools\QtCreator`）+ Qt SerialPort 模块
- CMake / Ninja（沿用 `D:\Clion\STM32CubeCLT_1.18.0` 自带）
- Qt Creator 打开 `qt/CMakeLists.txt`，套件选 Qt 6.8.3 MinGW 64-bit

```powershell
$env:Path = "D:\Qt\6.8.3\mingw_64\bin;D:\Qt\Tools\mingw1310_64\bin;$env:Path"
cd qt
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=D:/Qt/6.8.3/mingw_64 -DCMAKE_CXX_COMPILER=D:/Qt/Tools/mingw1310_64/bin/g++.exe
cmake --build build
windeployqt --release --qmldir . build\LBViewQt.exe
```

启动参数：

- 双击 `run-qt.cmd` 或运行 `qt\build\LBViewQt.exe`
- `--demo`：串口 / RTT / FreeRTOS / 逻辑分析仪四页加载演示数据（不改写已保存的会话配置）
- `--theme dark|warm|warm-dark|light`、`--tab serial|protocol|rtt|freertos|logic`、`--theme-menu`、`--screenshot <png>`

## 各模块实现要点

### 串口工作台

- 收发日志增量追加：`QAbstractListModel` + `ListView` 虚拟化，5000 行环形上限，溢出按前缀发 `rowsRemoved` 增量通知（原整表 reset 会在高频日志下整屏重建委托）
- 文本/HEX 发送、追加换行、Ctrl+Enter、发送历史、定时发送、预设指令、保存日志、分块发送文件
- 日志终端：ANSI SGR 转义（16 色 / 256 色 / 24 位真彩色、粗体、下划线，其他 CSI/OSC 丢弃），串口与 RTT 日志委托均用 `Text.RichText`；关键字过滤（不区分大小写）、方向过滤（全部/RX/TX/SYS/ERR）、自定义高亮规则（最多 32 条，关键字 + 5 色，按会话独立持久化）；用法：点日志栏右侧「高亮规则」→「添加规则」→ 输入关键字即时生效，点彩色圆点选颜色
- 文件传输：XMODEM（128 字节块，CRC16 / 校验和）与 YMODEM（1K 块 + 文件名/大小）发送/接收，弹窗选择协议与文件，带进度/状态/取消；传输期间暂停日志并屏蔽常规发送
- 日志行内缓存 HEX 文本与时间字符串，HEX 模式切换/过滤/导出不再逐行重复格式化
- 串口 RX 一次事件解析出的多行经 `SerialLogModel::appendRows` 整批追加（一次 `rowsInserted` + 一次 `countChanged`）；RTT 实时数据与 `.lbrtt` 离线打开同样批量追加

### 数据绘图（VOFA+ 风格，已并入串口工作台）

- 协议引擎三选一：FireWater（文本 CSV，支持 `任意前缀: v0,v1,v2\n`）、JustFloat（小端 float32 数组 + 帧尾 `00 00 80 7F`）、RawData（原始字节 = 普通串口助手，不画波形）
- 新会话以及旧版本升级上来的会话默认都是 RawData；选择 FireWater / JustFloat 自动展开波形区，波形工具栏「收起」切回 RawData（记住上一次绘图引擎），日志工具栏「展开波形区」恢复
- 点开「协议引擎」下拉框后悬停在选项上，右侧浮出说明卡片，展示数据格式、固件端 C 代码示例（FireWater 的 `printf("samples:1.1,3.2,-0.6,-0.9\n")`、JustFloat 小端 float 数组 + `0x7F800000` 帧尾、RawData 任意字节）与注意事项
- 波形区：Y 轴整数刻度、时间轴最右为 0 ms、向左为负毫秒、悬停十字读数、滚轮缩放、拖动平移、双击自适应；右侧通道图例（实时值、点击显示/隐藏）；工具栏：收起、暂停/继续、自适应、清空、导出 CSV
- 布局：串口页自上而下为实例标签 → 波形工具栏 → 波形区 + 通道图例（高 `ui/plotAreaHeight` 默认 230，RowLayout 同时设 `Layout.preferredHeight` 与 `Layout.maximumHeight`）→ 可拖分隔条 → 日志 → 发送区
- `plotengine.*`：三协议解析 + 50k 帧环 + 16 通道 + CSV 导出；`plotview.*`：自绘波形（自动 Y、网格、悬停读数、缩放/平移/自适应）

### 协议解析

- 自定义帧 / Modbus RTU / Modbus ASCII / 自定义脚本（协议插件），CRC-8/16/32 与 LRC 校验，帧字段彩色高亮
- 自定义解码脚本：协议格式选「自定义脚本」后加载 `.js`，脚本定义 `decode(bytes)`（可选 `init()` / `flush()`），返回 `{ summary, rawHex?, ok?, fields:[{ label, value, tone }] }` 或数组，支持跨包状态与助手 `lb.hex/bytes/crc8/crc16/crc32/lrc/u16be/u16le/u32be/u32le`；路径随会话保存（`protocolScriptPath`），报错在左侧状态区显示；示例 `examples/protocol/sensor_line.js`
- 协议组帧发送（协议页底部）：自定义帧按当前帧头/长度位置/长度字节数/CRC/帧尾自动组帧；Modbus RTU/ASCII 支持 03/04 读寄存器、06 写单个、16 写多个，自动计算 CRC16/LRC 并实时预览，一键经当前串口发出

### RTT 打印与 FreeRTOS / SystemView

- 64 位 `JLink_x64.dll` 动态加载（默认 `C:/Program Files (x86)/SEGGER/JLink_V512/bin_x64/JLink_x64.dll`，可手动填写），封装 Open/Close/ExecCommand/TIF_Select/SetSpeed/Connect/RttControl/Read/Write
- **Open 前必须先用 `isJLinkPresent()`（SetupAPI 枚举 USB 设备路径含 `vid_1366`）检查**：V5.12 的 `JLINKARM_EMU_GetList` 卸载时会崩溃，无设备直接 Open 会弹出阻塞的 Emulator selection 对话框
- 目标芯片下拉内置 STM32F103C8T6（默认）、STM32F103CBT6/RCT6/ZET6、STM32F030F4P6、STM32F401CCU6、STM32F411CEU6、STM32F407VET6、STM32F429IGT6、STM32G431CBT6、STM32H743VIT6、GD32F103C8T6；选择后自动填充 J-Link 型号、CPU 频率与 RTT 搜索范围，可手动修改
- 两页共用同一块 J-Link，连接其中一个时自动断开另一个
- 标题栏状态胶囊跟随当前页签：串口/协议页「串口已连接 · COMx / 串口未连接」，RTT 页 RTT 状态，FreeRTOS 页 SystemView 状态，逻辑分析仪页「分析仪已就绪 / 采集中 / 未检测到分析仪」（胶囊在 RowLayout 中用 `implicitWidth` + `Layout.preferredWidth`，直接绑 `width` 会被布局覆盖）
- SystemView 协议：包 = 事件 ID（+ ≥24 时 payload 长度）+ payload + varint 时间戳增量；时间戳增量为 U32 回绕差值，解析器用 quint64 累加；`SEGGER_SYSVIEW_RTT_CHANNEL==0` 时 RTT AllocUpBuffer 会拿到 1 号通道
- 收到 `EVT_TRACE_START` 必须先清空 `m_tasks/m_events/m_segments/m_currentRun/m_isrStart/m_switchCount/m_totalEventCount/m_sysDesc` 再以当前 ts 作为 `m_base`：主机连接前 RTT 缓冲残留的上一会话事件否则会混入新会话，因 ts < base 显示成 0.0 µs、任务名显示 `Task<TCB偏移>`；`ensureTask` 改名/改优先级时回填 `m_events` 旧任务名和优先级（GET_TASKLIST 晚于事件到达）
- SYSDESC 解析：逗号分隔 `N=` 应用名 / `D=` 设备 / `O=` OS / `I#n=` 中断名；时间轴标题只显示应用名（非 key=value 的纯文本描述原样保留，演示流用），中断名用于事件列表与时间轴中断行
- `SvEventModel` 事件列表增量模型（roles: eventIndex/timeMs/context/event/resource/detail/kind）：`sync()` 只做前端删除/末尾插入/局部 `dataChanged`；`trimmed(count)` 信号让 QML 在非自动滚动时 `Qt.callLater` 补偿 `contentY -= count*28`
- 时间轴视图：`viewSpanMs`（默认 300ms，存 `freertos/viewSpanMs`）、`viewEndMs/viewStartMs` 由 `m_follow` 与 `m_manualStartMs` 决定；`panTimeline(startMs)`、`zoomTimeline(factor, anchorFraction)`、`resetTimelineView()`；拖动/缩放自动关闭 follow；CPU 占比按当前可见窗口统计
- 任务详情表：表头与行用固定 x 定位（14/192/264/320/418/502/606，CPU 列 fill），不要用嵌套 RowLayout + `Layout.preferredWidth` 做列（宽屏下列整体右移）
- 会话保存 / 离线打开：RTT `.lbrtt`（JSON，保留通道、时间戳、级别与文本），SystemView `.lbsv`（头部记录 CPU 频率 + 原始事件流，离线重建任务/时间轴/事件）；打开离线会话前需先断开连接，清空或重新连接后退出离线状态，离线状态 RTT 禁止下行发送

### 逻辑分析仪

- **WinUSB 直连采集**（`logic/fx2lafwusb.*`，不依赖 libusb/sigrok-cli 子进程）：
  - 通过 SetupAPI 枚举 USB 设备接口，按 VID/PID 匹配 fx2lafw 支持的 FX2 设备（Saleae Logic 0925:3881、Cypress FX2 04b4:8613、sigrok 8/16ch、CWAV USBee SX/ZX/AX/DX、Braintechnology USB-LPS）；设备需已绑定 WinUSB 驱动
  - 首次采集时若设备尚未运行 fx2lafw 固件，自动完成 ezusb 固件上传（CPU 复位保持 → 4KB 分块写入 → 释放复位 → 等待重新枚举），固件保留在设备内，后续无需重新上传
  - 采集使用 32 笔并发异步 bulk IN 请求（每笔约 8 ms、最大 64 KB）避免 FX2 小 FIFO 溢出；设备句柄需 `FILE_FLAG_OVERLAPPED`；控制请求 `0xB0/0xB2/0xB1/0xA0`；支持定时、连续、触发采样，停止可立即中止并返回已收样本
  - 约 0.5 s 无数据判定断流，自动结束并保留已收样本，状态栏显示「采集不完整（直连）/ 采集中断（直连）」，CLI 原因输出到标准错误
  - 回退：直连不可用或 `LBVIEW_NO_DIRECT_USB=1` 时回退 `tools/sigrok-cli/sigrok-cli.exe`（`LBVIEW_SIGROK_CLI` 可指定路径）；调试：`LBVIEW_FX2_FORCE_UPLOAD=1`、`LBVIEW_FX2_FIRMWARE_DIR`
  - 本机接 USB 集线器高采样率时偶发断流（sigrok 亦复现）
- 采集：8 通道，采样率 20 kHz–24 MHz（20k/50k/100k/200k/500k/1M/2M/4M/8M/12M/16M/24M）；连续采集最长 64 M 样本自动停止；**软件预触发**：连续流 + 本地边沿检测，触发前只保留最近预触发比例样本，触发后采满窗口裁剪，预触发 0/25/50/75%
- 解码：**增量解析**（`logic/logicdecoders.*`），14 个解码器（下拉框 15 项含「无」）各自维护边沿游标与未决状态（UART/Modbus 多字节字符与帧分组、LIN/DMX 尾部帧、CAN/SWD 半截事务等在收尾 flush 时处理）；连续/触发采集每次刷新只解析新增边沿；新条目按 (起始采样点, 解码器序号) 有序并入；`decode()`（切换配置/载入数据/采集结束）做一次完整解析并 flush，结果与分块增量逐条一致
- 解码格式：UART（UTF-8/GBK/HEX，8N1/8E1/8O1/8N2/7E1/7O1/7N2/5N1）、I2C、SPI（模式 0–3）、1-Wire（标准速率）、Modbus RTU（3.5 字符静默分帧 + CRC16）、CAN 2.0（位填充/CRC-15，125k–1Mbps）、LIN（Break/0x55/PID/经典·增强校验和）、I2S（WS/BCLK/SD，16/24/32 位，标准/左对齐）、JTAG（TAP 状态机、IR/DR）、SWD、DMX512、SMBus（PEC CRC-8）、HDLC/PPP（0x7E/0x7D/FCS）、MIDI（31250 bps）；撤销了 DHT/NEC 等传感器类解码器（只做通用协议）；同点跳变先处理 SCL 再处理 SDA（I2C）
- 性能优化：
  - 跳变表构建改为 64 位字并行比较 + `ctz` 位枚举（8 样本一组，只访问真正跳变的通道），4 MB 随机数据建表+解码约 30–36 ms
  - 预触发等待超过 2 倍预触发量才批量裁剪，裁剪时边沿表只做下标整体前移
  - 连续/触发流的 `dataChanged` 合并到约 30 fps，全量解码间隔按数据量自适应
  - 解码结果增量模型 `LogicDecodeModel`：按前缀/后缀对齐发最小 `rowsInserted/rowsRemoved`，时间与宽度按行懒格式化并缓存
  - 连续增量解析默认最多保留 200,000 条解码（`LogicManager::setRetainedItemLimit`，超出成批丢弃最旧约 1/4；全量解码/固定采集不受限）
  - 波形控件绘制解码色块前按通道分桶，跨通道复用绘线缓冲，缩放绘制用 lower_bound，字体静态，`QLineF` 缓冲复用
  - 采集结束/清空后 `compactStorage()` 收缩采样缓冲、跳变表与解码条目多余容量；定时采集前按「采样率 × 时长」预留缓冲
  - 设备扫描在后台线程枚举 USB（启动自动扫描/点击扫描不阻塞界面），开始采集复用上次扫描结果
  - 启动时 `LBVIEW_NO_AUTOSCAN=1` 可跳过自动扫描（测试用）
- 实测：2 MB 连续 UART（23,038 条）：一次性全量解码约 13–14 ms；按 64 KB 分块增量 31 次合计约 32–35 ms（解码累计约 17–22 ms，最慢一块 2 ms、收尾 0 ms）
- 绘制：左侧标签栏 126 px、顶部标尺 26 px；解码色块叠加在通道行底部；滚轮缩放 0.8/1.25、左键拖动平移、双击自适应、悬停虚线+时间标签；`zoomIn/zoomOut/zoomFit/ensureSampleVisible`；通道行高可拖动（`logic/waveRowHeights`）、双击标签恢复默认、`logic/waveRowFit` 自适应铺满
- 测量：单通道测量标线（多组、吸附跳变沿、Shift 关闭吸附、5 色、可拖动微调、注释、删除），信息卡含 ΔT、占空比、N rising/falling、f max/min/mean、T std、脉宽 min/max；悬停自动测量（顶部电平脉宽括号、底部周期括号，右侧信息卡 Duty/Freq/width⁻¹/电平/持续时间/到下一周期时间，`logicmeasure.*`）
- `--demo` 生成 200 ms / 1 MHz 演示波形：D0 UART、D1 PWM、D2 方波、D3 脉冲、D4/D5 I2C、D6 1-Wire（R/P/0xCC/0x44）、D7 7E1 文本

### 界面与体验

- 4 套主题（id: dark/warm/warm-dark/light；显示名：深色·深海 / 暖色·陶土 / 暗色·暖炭 / 浅色·晴空），兼容旧 id `claude`/`claude-dark` 自动归一；主题持久化到 QSettings `theme`
- 无边框圆角窗口（透明背景 + rootFrame radius 14，标题栏/底栏圆角跟随，八方向 ResizeArea 调 `window.startSystemResize()`，标题栏拖动/双击最大化，描边 z=100、缩放热区 z=120）；`main.cpp` 加载后按 `availableGeometry()` 夹取窗口几何
- 界面按需加载：五个标签页的内容区与各自侧栏分别包进 `Loader`（`sourceComponent: Component`，`active` 由首次访问锁存标记 `serialLoaded/protocolLoaded/rttLoaded/freertosLoaded/logicLoaded` 控制），启动只实例化当前标签页；跨页面访问经根级只读引用（`window.sbSerial / ... / pgLogic`，组件根节点以 `property alias c_*` 暴露控件），同步函数与 `Connections` 加空值保护并在 `onLoaded` 补一次同步；首屏工作集约 171 MB → 145 MB（私有内存约 168 → 133 MB），窗口出现时间约 0.63–0.66 s
- 内侧分隔条拖拽：左栏 220–520、发送区 130–400、FreeRTOS 时间轴 120–420/任务 140–480、逻辑解码面板 240–560；尺寸存 QSettings `ui/*` 与 `logic/decodedWidth`
- 应用图标：透明底 + 蓝宝石渐变（`#28A8FF→#0A74F5→#0054D4→#003CA8`）的粗几何字母 L，内角 45° 折缝、底横末端斜切；16–256 多尺寸 ICO 内嵌 exe（`app.rc` 的 `OBJECT_DEPENDS` 指向 `app.ico` 确保更新重编），标题栏用 `app.png`（`qt_add_resources`）
- QML 注意点：`font.pixelSize` 必须整数；自定义按钮内容用普通子项 `Row { anchors.centerIn: parent }` 而非 contentItem；`data` 不能作 QML 委托属性名；`Text.RichText` 才支持 `<span style="color">`；QML 日志需 `QT_FORCE_STDERR_LOGGING=1`、`QT_ASSUME_STDERR_HAS_CONSOLE=1` 才输出到 stderr
- `--screenshot` 用 `grabWindow()` 输出 RGBA（圆角处 alpha=0）
- 设置持久化于 `HKCU\Software\LBView\LBView`（QSettings，org/app = LBView）

## 命令行无头模式（lbview-cli.exe）

复用同一套串口 / 协议 / 文件传输核心代码，不启动界面：

```text
qt\build\lbview-cli.exe ports
qt\build\lbview-cli.exe monitor COM6 --baud 115200 --ms 1000 --out rx.bin
qt\build\lbview-cli.exe monitor COM6 --ms 800 --hex --send "AT+GMR"（默认追加 \r\n，--no-newline 关闭）
qt\build\lbview-cli.exe monitor COM6 --ms 3000 --script examples\protocol\sensor_line.js
qt\build\lbview-cli.exe monitor COM6 --ms 1000 --format rtu --raw
qt\build\lbview-cli.exe decode --script examples\protocol\sensor_line.js --file data.bin
qt\build\lbview-cli.exe decode --format custom --header "AA 55" --tail "55 AA" --length-pos 2 --length-bytes 1 --crc 2 --file frame.bin
qt\build\lbview-cli.exe ymodem-send COM6 --file app.bin --pre yrx
qt\build\lbview-cli.exe ymodem-recv COM6 --out app.bin --pre ytx
qt\build\lbview-cli.exe xmodem-send COM6 --file app.bin --baud 115200
qt\build\lbview-cli.exe logic --capture --rate 1000000 --ms 200 --mask 01 --out cap.bin --decode D0=uart:115200:8N1:utf8
qt\build\lbview-cli.exe logic --file cap.bin --rate 1000000 --decode D0=uart:115200:8N1 --json
qt\build\lbview-cli.exe sv --file trace.lbsv
qt\build\lbview-cli.exe sv --demo --events --limit 20
qt\build\lbview-cli.exe rtt --file session.lbrtt --out session.txt
qt\build\lbview-cli.exe rtt --file session.lbrtt --channel 0 --format json
```

- `logic --decode` 规格：`D<0-7>=<格式>[:参数...]`——`uart:<波特率>:<帧格式>:<utf8|gbk|hex>`、`modbus:<波特率>:<帧格式>`、`can:<波特率>`、`lin:<波特率>`、`hdlc:<波特率>`、`spi:<模式0-3>`、`i2s:<16|24|32>:<std|left>`、`i2c` / `smbus`（按出现顺序分配 SDA/SCL）、`jtag`（TCK/TMS/TDI/TDO 顺序）、`swd`（CLK/IO 顺序）、`onewire`、`dmx`、`midi`。采样率需为预设档位，CLI 配置不写回界面设置
- 通用串口选项：`--baud`、`--databits`、`--stopbits`、`--parity none|even|odd`、`--flow none|hardware`；`--pre` 可先发送命令进入设备接收模式，`--timeout` 整体超时
- 退出码：0 成功、1 参数/打开串口错误、2 超时或传输失败；stdout 只放数据/解析帧，统计与进度走 stderr

## 自测

自测开始前备份 `HKCU\Software\LBView\LBView` 全部键值，结束后原样恢复，不会改写用户配置。未插 USB-TTL 时串口相关项会失败，其余项仍可验证。

```powershell
# 回环自测（USB-TTL 的 TX 与 RX 短接）
qt\build\serial_selftest.exe COM6
```

覆盖 99 项（默认 `serial_selftest.exe COM99` 为 99 PASS + 2 预期 FAIL，COM99 不存在）：

- 存储回收（清空后采样缓冲/跳变表/条目容量释放、重新载入解码结果与全新实例一致）
- 日志模型：批量追加（串口/RTT 整批一次插入通知、过滤后可见行、不匹配批次不通知）、溢出成批淘汰（增量删除通知、不触发整表 reset）、时间/HEX 缓存与过滤、ANSI 富文本、高亮规则、HEX 模式、无结果、纯文本导出
- 解码：连续采集条目上限（丢弃最旧、保持有序、保留最新）、增量解码回放对比（演示数据与合成波形覆盖 14 种解码格式，按多块大小分块增量 + flush 与全量逐条比对协议/通道/起止采样点/文本/valid/次序）、2 MB 连续 UART 增量与全量一致且单块更快、跳变表位并行构建一致性、4 MB 载入耗时基准、`LogicDecodeModel` 增量通知/窗口/采样率变化/`toVariantList` 兼容、预触发滚动裁剪、逻辑分析仪 UART/1-Wire/I2C/Modbus/CAN/LIN/I2S/JTAG/SWD/DMX512/SMBus/HDLC/PPP/MIDI/SPI 模式与预触发配置、悬停自动测量（占空比、首边沿前、恒定电平、格式化）
- RTT/SystemView：JLink_x64.dll 加载与导出函数、SystemView 单包/演示流/会话切换丢弃旧事件/任务名回填/系统描述与中断名/纯文本描述、`.lbrtt` 与 `.lbsv` 保存离线打开及错误提示
- 串口与协议：自定义帧 / Modbus RTU / Modbus ASCII、自定义解码脚本、协议组帧发送、XMODEM/YMODEM 协议引擎（CRC16 向量、33KB XMODEM 块号回绕回环、YMODEM 文件名/大小回环）、数据绘图协议引擎（FireWater/JustFloat/RawData、显隐、时间戳单调、CSV 导出）、新会话默认 RawData 与旧会话升级、引擎选择持久化、串口/主题配置持久化、旧主题标识兼容、端口枚举、打开/关闭、文本收发、字节计数、HEX、定时发送、文件发送、GBK 中文回环、清空日志

真机测试命令（需已烧录测试固件并接好硬件）：

```powershell
qt\build\serial_selftest.exe COM6 --xfer    # 文件传输：YMODEM/XMODEM 双向，输出 XFER TEST OK
qt\build\serial_selftest.exe COM99 --logic # 逻辑分析仪：SPI 模式 0 真机解码 + 软件预触发，输出 LOGIC HW TEST OK
qt\build\serial_selftest.exe COM6 --plot    # 数据绘图：FireWater/JustFloat/RawData，输出 PLOT TEST OK
```

## 测试固件（STM32F103C8T6）

`firmware/LBView_F103_Test` 基于 StdPeriph + FreeRTOS 10.5.1 + SEGGER RTT/SystemView（ARM GCC + CMake + Ninja）：

- 7 个任务：`RTT_Task`（每 250 ms 输出 INFO/WARN/DEBUG/ERROR 日志到 RTT 通道 0，并回显下行数据）、`UART_Task`（每 200 ms 从 PA9 输出 `LBView UART #n 115200 8N1`，并把 PA10 收到的数据回显到 PA9；USART1 RXNE 中断 + 256 字节环形缓冲）、`Pattern_Task`（周期输出多路测试信号）、`Sensor_Task`、`Comm_Task`、`LED_Task`（PC13 闪灯）等
- SystemView 通过 RTT 通道 1 输出任务创建/切换/栈信息/中断事件；DWT 周期计数器提供微秒级时间戳
- 多路测试信号接线（逻辑分析仪 GND 与板子 GND 必须共地）：D0→PA9（USART1_TX 日志）、D1→PA4（SPI CS）、D2→PA5（SPI SCK）、D3→PA7（SPI MOSI）、D4→PB6（I2C SCL）、D5→PB7（I2C SDA）、D6→PA0（TIM2_CH1 PWM 1 kHz / 30%）、D7→PB12（模拟 1-Wire Reset/Presence + `0xCC 0x44`）；I2C 每 100 ms 输出一次带 ACK 的 `0xA0 0x12 0x34`，SPI 每 100 ms 输出 `0x9F 0x12 0x34`（模式 0，约 100 kHz），1-Wire 每 100 ms 一次
- USB-TTL 交叉接线：**TXD→PA10、RXD→PA9**、GND→GND（VCC 不接，3.3V 电平）
- 文件传输测试命令（串口文本，带回车换行）：`yrx` / `xrx` 让设备作为 YMODEM / XMODEM 接收端并打印 `[XFER] YMODEM RX OK name=… size=… crc16=…`；`ytx` / `xtx` 让设备作为发送端发送 700 字节固定数据（YMODEM 文件名 `stm32_test.bin`）。传输期间暂停周期日志与回显，结束后恢复
- 数据绘图测试命令：`fw` 以 50 Hz 发送 3 通道 FireWater 文本帧 `wave:v0,v1,v2\n`；`jf` 以 50 Hz 发送 3 通道 JustFloat 二进制帧；`stop` 停止流并恢复周期日志。需要浮点 printf（链接参数含 `-Wl,-u,_printf_float`）
- 烧录：`JLink.exe -device STM32F103C8 -if SWD -speed 4000 -CommanderScript flash.jlink`

实测记录（STM32F103C8T6 + J-Link + Saleae 兼容 fx2lafw 分析仪）：RTT 448 行日志 + 下行回显正常；FreeRTOS 页 6–7 任务（含 `Pattern_Task`，栈 920/952 偏紧）、1044 切换/3904 事件、CPU 49.7–49.8%；逻辑分析仪 1 MHz/200 ms 采 200000 样本、54 条解码（I2C `S/0xA0(A)/0x12(A)/0x34(A)/P`、SPI `M:0x9F/0x12/0x34`、1-Wire `R/P/0xCC/0x44`、UART 字符）；D6 标线占空比 30.00%、f≈1 kHz、脉宽 300 µs；COM6 串口接收日志正常；RTT CH0 日志正常；XMODEM/YMODEM 双向真机传输通过

用户固件 FreeRTOS 实测（`STM32F103C8T6 + HAL + FreeRTOS + SEGGER SystemView`，任务 ADCTask / Task_info / Tmr Svc / IDLE）：SystemView 使用 RTT 通道 1，时间戳由 DWT_CYCCNT 提供（32 位周期计数约 59.65 s 回绕，解析器按无符号差值累加不受影响）；CPU 约 0.7%，栈用量与时间轴正常；事件列表从 0.0 µs 起连续显示，取消/勾选自动滚动均保持位置

排查技巧：PowerShell `>` 重定向 sigrok-cli 二进制会损坏数据，须用 `-o file`。

## 打包发布

便携版压缩包 `LBView-1.2.0-win64.zip`（约 46 MB，sha256 见同目录 `.sha256`），解压后目录包含：

- `LBViewQt.exe` / `启动 LBView.cmd`：启动图形界面
- `lbview-cli.exe` / `run-cli.cmd <命令> [选项]`：命令行工具
- `serial_selftest.exe`：离线/回环自测
- `tools/sigrok-firmware/`（fx2lafw 固件 + COPYING）、`examples/`、Qt 运行库与 QML 模块、`README.md`

自 v1.1.0 起逻辑分析仪改为 WinUSB 直连，仓库与便携包均不再包含 45 MB 的 `tools/sigrok-cli`（需要兜底时自行放到该目录），压缩包从约 73 MB 缩小到约 46 MB。

本地打包步骤（生成 `dist\LBView\` 与 `dist\LBView-1.2.0-win64.zip`）：

```powershell
windeployqt --release --qmldir D:\Keil5\MDK\LBView\qt --compiler-runtime --no-translations dist\LBView\LBViewQt.exe
windeployqt --release --compiler-runtime --no-translations dist\LBView\lbview-cli.exe
```

发布位置：GitHub Releases（附件）与 Gitee 仓库 `release/` 目录（同一仓库同时放源码与发布包）；源码同时推送到 GitHub `LiuBang68/LBView` 与 Gitee `Liu-Bang68/LBView`。

## 其他备注

- Qt 版空载工作集内存约 134 MB（界面按需加载后首屏约 145 MB）
- 已知非阻塞：Main.qml 启动时有一条 `Conflicting properties 'visible' and 'visibility'` 警告
- 旧 Electron 版源码保留在 git 历史与 `electron-legacy` 标签中

## 后续计划

1. 逻辑分析仪：多次触发/触发计数、更精细的触发条件（多通道与/或、脉宽触发）、更多解码器
2. 串口原始数据录制与离线回放、协议解码结果导出
3. 可选：Inno Setup 安装包（当前提供便携 zip）
