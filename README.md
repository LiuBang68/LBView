# LBView 嵌入式调试助手

Qt 6.8.3 + QML + C++20 的嵌入式调试工具（旧 Electron 版保留在 git 历史与 `electron-legacy` 标签中）。

## 下载

- Windows x64 便携版（解压即用，无需安装 Qt）：[GitHub Releases](https://github.com/LiuBang68/LBView/releases/latest) ｜ [Gitee `release/` 目录](https://gitee.com/Liu-Bang68/LBView/tree/main/release)
- 源码：[GitHub](https://github.com/LiuBang68/LBView) ｜ [Gitee](https://gitee.com/Liu-Bang68/LBView)
- 源码与发布包都在同一个仓库中：GitHub 用 Releases 托管附件，Gitee 放在仓库的 `release/` 目录

## 当前进度

- [x] 串口页：真实串口枚举/刷新、打开/关闭、参数配置（波特率/数据位/停止位/校验位/流控）
- [x] 收发日志增量追加（`QAbstractListModel` + `ListView` 虚拟化，5000 行环形上限）
- [x] HEX 显示 / 时间戳 / 自动滚动 / UTF-8 与 GB2312(GBK) 编码切换（切换编码会重解码已有接收行）
- [x] 文本/HEX 发送、追加换行、Ctrl+Enter 发送、发送历史、定时发送、预设指令、保存日志、分块发送文件
- [x] 串口日志终端增强：解析 ANSI SGR 转义序列并以彩色富文本显示（16 色 / 256 色 / 24 位真彩色、粗体、下划线，其他 CSI/OSC 控制序列自动丢弃；串口与 RTT 日志委托都用 `Text.RichText` 渲染）；日志关键字过滤（不区分大小写）、方向过滤（全部/RX/TX/SYS/ERR）、自定义高亮规则（最多 32 条，关键字 + 5 种颜色，按会话独立持久化；用法：点日志栏右侧「高亮规则」→「添加规则」→ 输入关键字如 ERROR 即时生效，点右侧彩色圆点选颜色）
- [x] 文件传输：XMODEM（128 字节块，CRC16 / 校验和）与 YMODEM（1K 块 + 文件名/大小）发送/接收，串口页“文件传输”弹窗选择协议与文件，带进度、状态与取消；传输期间暂停日志并屏蔽常规发送
- [x] 多串口实例标签（新增/切换/关闭，每个实例独立配置、日志和计数）、RX/TX 字节计数与实时速率
- [x] 数据绘图（VOFA+ 风格，已并入串口工作台）：协议引擎**三选一：FireWater（文本 CSV，支持 `任意前缀: v0,v1,v2\n`）/ JustFloat（小端 float32 数组 + 帧尾 `00 00 80 7F`）/ RawData（原始字节 = 普通串口助手，不画波形）**。新会话以及旧版本升级上来的会话默认都是 RawData（普通串口助手、不显示波形区）；选择 FireWater / JustFloat 时自动展开波形区，波形工具栏「收起」切回 RawData（记住上一次绘图引擎），日志工具栏「展开波形区」可一键恢复。点开「协议引擎」下拉框后，鼠标悬停在某个引擎选项上时，会在下拉列表右侧浮出该引擎的说明卡片（VOFA 风格，不占据侧栏空间，关闭下拉即消失），展示当前悬停引擎的数据格式、**固件端 C 代码示例**（FireWater 的 `printf("samples:1.1,3.2,-0.6,-0.9\n")`、JustFloat 的小端 float 数组 + `0x7F800000` 帧尾发送代码、RawData 的任意字节发送）与关键注意事项。串口页上方为实时波形区（**Y 轴整数刻度**、**时间轴最右为 0 ms、向左为负毫秒**、悬停十字读数显示相对时间、滚轮缩放、拖动平移、双击自适应）与右侧通道图例（实时值、点击显示/隐藏），下方为串口原始日志与发送区，中间分隔条可拖动调高度（记住 `ui/plotAreaHeight`）；波形工具栏含收起、暂停/继续、自适应、清空波形、导出 CSV；绘图与串口日志、协议解析同时工作；`--demo` 模式不会改写已保存的会话配置
- [x] 协议解析页：自定义帧 / Modbus RTU / Modbus ASCII / **自定义脚本（协议插件）**，CRC-8/16/32 与 LRC 校验，帧字段彩色高亮
- [x] 自定义解码脚本：协议格式选「自定义脚本」后加载 `.js`，脚本定义 `decode(bytes)`（可选 `init()` / `flush()`），返回 `{ summary, rawHex?, ok?, fields:[{ label, value, tone }] }` 或数组，支持跨包状态与助手 `lb.hex/bytes/crc8/crc16/crc32/lrc/u16be/u16le/u32be/u32le`；路径随会话保存（`protocolScriptPath`），报错在左侧状态区显示；示例见 `examples/protocol/sensor_line.js`
- [x] 协议组帧发送（协议页底部）：自定义帧按当前帧头/长度位置/长度字节数/CRC/帧尾自动组帧；Modbus RTU/ASCII 支持 03/04 读寄存器、06 写单个、16 写多个，自动计算 CRC16/LRC 并实时预览，一键经当前串口发出
- [x] 多主题：深色·深海 / 暖色·陶土 / 暗色·暖炭 / 浅色·晴空，主题按钮弹窗切换
- [x] 无边框圆角窗口：四角透明圆角、八方向拖拽缩放、标题栏拖动与双击最大化；标题栏左侧显示应用图标与版本号；应用图标仿 VOFA+ 风格：透明底 + 蓝宝石渐变（`#28A8FF→#0A74F5→#0054D4→#003CA8`，左上柔和高光）的粗几何字母 L，内角一道 45° 折缝、底横末端斜切，呈折带/折纸质感（16–256 多尺寸 ICO 内嵌到可执行文件，并在标题栏以 `app.png` 显示）；右上角状态胶囊跟随当前页面（串口 / RTT / SystemView / 分析仪）显示各自连接状态
- [x] 页面按需加载：五个标签页及各自侧栏各自包进 `Loader`，启动时只实例化当前标签页（默认串口页），首次切到其他页时才构建并常驻，后续切换不重建；实测首屏工作集约 171 MB → 145 MB
- [x] 内侧面板拖拽：左侧配置栏宽度、发送区高度、FreeRTOS 时间轴/任务详情高度、逻辑分析仪解码面板宽度，尺寸自动持久化
- [x] 设置持久化：主题、窗口位置尺寸、多串口会话配置、显示/发送选项、协议配置、预设指令、发送历史、各页面配置与面板尺寸
- [x] RTT 打印页：64 位 `JLink_x64.dll` 动态加载、目标芯片选择（默认 STM32F103C8T6）、SWD/JTAG、速度、自动检测/多通道、UTF-8/GBK、搜索范围、连接/断开、暂停、清空、保存日志、下行发送、日志级别着色、演示模式；日志支持 ANSI 彩色渲染；**会话保存 / 离线打开**（`.lbrtt`，保留通道、时间戳、级别与文本，离线状态禁止下行发送）
- [x] FreeRTOS/SystemView 页：通过 J-Link RTT 通道采集 SystemView 事件流，任务详情（栈/优先级/激活次数/运行时间/CPU 占用）、可拖拽缩放的时间轴、增量事件列表（取消自动滚动后保持当前位置）、导出 CSV、暂停、自动滚动/跟随、演示模式；**会话保存 / 离线打开**（`.lbsv`，保存 CPU 频率与原始事件流，离线重建任务/时间轴/事件列表）
- [x] 逻辑分析仪页：**WinUSB 直连 fx2lafw 采集**（直接操作 USB 设备，无需 sigrok-cli 子进程；自动识别/上传固件、多笔异步 bulk 传输、开箱即用的 10 个常用 FX2 设备预设；需要时还可回退到 sigrok-cli 兜底）、fx2lafw（Saleae 兼容）8 通道显示、自绘波形（滚轮缩放/拖拽平移/双击自适应/悬停读数）、UART（UTF-8/GBK/HEX、8 种帧格式）、I2C、SPI（模式 0–3 可选）、1-Wire、**Modbus RTU**（静默分帧 + CRC16）、**CAN 2.0**（125k–1Mbps、标准/扩展帧、位填充、CRC-15、远程帧）、**LIN**（Break 分帧、0x55 同步、PID 校验、经典/增强校验和）、**I2S**（WS/BCLK/SD，16/24/32 位，标准 I2S/左对齐）、**JTAG**（TCK/TMS/TDI/TDO TAP 状态机、IR/DR 移位）、**SWD**（SWCLK/SWDIO 请求/ACK/32 位数据）、**DMX512**（250 kbps、Break 分帧、起始码+时隙）、**SMBus**（SDA/SCL 事务汇总 + PEC CRC-8）、**HDLC/PPP**（0x7E 定界/0x7D 转义/PPP FCS）、**MIDI**（31250 bps，Note/CC/Program/Bend 等）解码、解码色块叠加、解码列表搜索/点击跳转、导出 CSV、演示模式
  - 左侧配置（自上而下）：设备状态 / 显示通道（D0–D7，点击即时在右侧增删通道行，未开始采集也显示通道）/ 采样率 / 采集模式（三选一：采样时间、连续采集、触发采样）/ 启动或停止采集。选择哪个模式才显示对应设置：采样时间→采集时间；连续采集→无需时间；触发采样→触发通道 + 触发边沿（上升沿 / 下降沿）+ 触发位置（预触发 0% / 25% / 50% / 75%）
  - 通道行布局：默认行高 = 八个通道同时铺满波形区时单个通道的高度，通道行从波形区最顶端紧贴标尺依次排列、最后一个通道紧贴底部，上下不留空隙；在某通道左侧标签区上下拖动只调整该通道行高（持久化到 `logic/waveRowHeights`），双击该通道标签恢复默认；右上角“自适应”让当前显示的通道平分铺满波形区（`logic/waveRowFit`）
  - 通道解码：右键通道行，在“解码格式”**下拉框**选择 无 / UART / I2C / SPI / 1-Wire（便于以后扩展更多协议），只有选中对应格式才展开其设置——UART 显示波特率/帧格式（8N1/8E1/8O1/8N2/7E1/7O1/7N2/5N1）/字符编码，I2C 显示 SDA/SCL 角色下拉框，SPI 显示 CLK/MOSI/MISO/CS 角色下拉框，1-Wire 显示说明
  - 时间轴常显：未开始采集时也按当前采样率与采集时间显示时间标尺和网格，采集开始后切换为实际采样范围
  - 单通道测量标线（Logic 风格，支持多组共存）：右上角只有“添加标线”（或右键通道菜单“添加本通道测量标线（点两下）”）进入放置模式，鼠标在通道行内显示跟随竖线并自动吸附该通道信号跳变沿（按住 Shift 临时关闭吸附）；在通道波形上点击第一下定 A，再在同一通道另一时间点点第二下定 B，生成一组区间并显示为该通道行内的半透明色块（不同组用不同颜色）；可继续点“添加标线”在相同或其它通道再放多组，已有标线不会被删除。Esc 取消当前放置
  - 信息卡（Logic 2 风格）：默认只展开最新一组的信息卡，出现新一组时之前的自动收起；单击任意区间色块可展开/收起其信息卡，手动展开多组时可同时显示多张信息卡。卡片内容对齐 Logic 并补充占空比/脉宽：ΔT、占空比、N rising、N falling、f max、f min、f mean、T std（周期标准差，无足够边沿时显示 N/A）、脉宽 min/max（区间内完整高脉冲，无则用低脉冲），可编辑的 Comment 输入框、5 色色板（点击切换该组区间颜色）、右下角垃圾桶图标删除该组标线（其余组不受影响）；区间为通道行内对应颜色的半透明色块，展开的组有深色描边；A/B 边界可拖动微调（吸附保持）
  - 指标口径：N rising / N falling 统计区间内上升/下降沿次数；f max / f min / f mean 由相邻边沿周期换算（优先上升沿，不足两个时用下降沿），不足两个边沿为 N/A；T std 为周期样本标准差（ms）
  - 通道操作：在通道标签区上下拖动只调整该通道行高，双击恢复默认；单击标签选中该通道
  - 顶部工具栏：自适应（通道铺满波形区）、添加/清除标线、清空、导出 CSV；时间轴缩放控件位于波形区右下角
  - 悬停自动测量（Logic 2 风格）：鼠标停在通道行上时，波形顶部/底部分别用括号标出**当前电平脉宽**与**周期**，右侧信息卡显示 `Duty`（占空比）、`Freq`（频率）、`width⁻¹`（当前脉宽倒数）、当前电平、已持续时间、本电平持续与距离下一周期的时间；恒定电平通道显示“恒定高/低（无跳变）”与 N/A
- [x] CLI 扩展：`logic`（实时采集优先 WinUSB 直连，离线采样解码，支持 UART/I2C/SPI/1-Wire/Modbus/CAN/LIN/I2S/JTAG/SWD/DMX/SMBus/HDLC/MIDI，可选 JSON 输出）、`sv`（SystemView 会话/原始流离线解析，任务统计 + 可选事件列表/JSON、内置 `--demo`）、`rtt`（`.lbrtt` 会话导出为文本/JSON，可按通道过滤）
- [x] FreeRTOS 页整页滚动：窗口较矮时右侧内容（时间轴 / 任务详情 / 事件列表）可上下滚动；任务详情与事件列表列宽按面板宽度比例分配并铺满整行，表头与单元格居中对齐

## 目录结构

```text
LBView/
├─ qt/                         Qt 6.8.3 + QML + CMake 工程（按模块分目录）
│  ├─ CMakeLists.txt           构建脚本（LBViewQt 主程序 + serial_selftest 自测）
│  ├─ main.cpp                 程序入口、命令行参数（--demo/--theme/--tab/--screenshot）
│  ├─ serial/                  串口：日志模型、会话（QSerialPort/收发/定时/协议/绘图）、多实例管理、XMODEM/YMODEM
│  ├─ protocol/                协议解析：自定义帧 / Modbus RTU / ASCII / 自定义脚本（QJSEngine 插件）、帧列表模型
│  ├─ plot/                    数据绘图：FireWater/JustFloat/RawData 协议引擎、波形绘制控件 PlotView
│  ├─ rtt/                     RTT / FreeRTOS：JLink 动态加载、RTT 日志模型与会话、SystemView 解析、FreeRTOS 时间轴
│  ├─ logic/                   逻辑分析仪：WinUSB 直连（fx2lafwusb）、采集逻辑（logicmanager）、增量协议解码引擎（logicdecoders）、解码结果增量模型（logicdecodemodel）、波形自绘控件 LogicWaveItem
│  ├─ ui/                      界面：Main.qml、App*.qml 通用控件、主题管理 ThemeManager
│  ├─ cli/cli_main.cpp         命令行无头模式（lbview-cli.exe：监视/解析/XMODEM/YMODEM）
│  ├─ common/                  chipdatabase.h 芯片预设（默认 STM32F103C8T6，可改 J-Link 型号/主频）、app.ico / app.png / app.rc 应用图标（exe 内嵌 + Qt 资源）
│  ├─ tests/serial_selftest.cpp  自测（串口回环、协议/脚本、持久化、RTT/SystemView/J-Link、逻辑分析仪、绘图）
│  └─ build/                   本地构建输出（不提交仓库；构建命令见下文）
├─ examples/protocol/          自定义解码脚本示例（sensor_line.js）
├─ tools/sigrok-firmware/      fx2lafw 固件（WinUSB 直连自动上传用，约 200 KB 含许可证；GPLv2）
├─ tools/sigrok-cli/           可选兜底（Git 仓库与便携版均不包含；需要时把 sigrok-cli.exe 放到此目录）
├─ firmware/LBView_F103_Test/  STM32F103C8T6 测试固件（FreeRTOS + RTT + SystemView + USART1/测试信号）
├─ run-qt.cmd                  启动脚本
├─ preview.png                 串口页预览图
├─ preview-rtt.png             RTT 页预览图
├─ preview-freertos.png        FreeRTOS 页预览图
└─ preview-logic.png           逻辑分析仪页预览图
```

## 运行

- 双击 `run-qt.cmd`，或运行 `qt\build\LBViewQt.exe`
- 演示数据：`qt\build\LBViewQt.exe --demo`（串口/RTT/FreeRTOS/逻辑分析仪四页都会加载示例数据，无需真实硬件）
- 启动参数：`--theme dark|warm|warm-dark|light`、`--tab serial|protocol|rtt|freertos|logic`、`--theme-menu`

## RTT 与 FreeRTOS 说明

- 两个页面通过 64 位 `JLink_x64.dll` 直接访问 J-Link（当前默认路径 `C:\Program Files (x86)\SEGGER\JLink_V512\bin_x64\JLink_x64.dll`，也可在左侧手动填写）。
- 目标芯片下拉内置 STM32F103C8T6（默认）、STM32F103CBT6/RCT6/ZET6、STM32F030F4P6、STM32F401CCU6、STM32F411CEU6、STM32F407VET6、STM32F429IGT6、STM32G431CBT6、STM32H743VIT6、GD32F103C8T6；选择后自动填充 J-Link 型号、CPU 频率与 RTT 搜索范围，也可以手动改成任意 J-Link 支持的型号。
- RTT 默认自动检测活跃通道；关闭自动检测后可勾选 0–7 中任意通道。支持 UTF-8/GBK 解码、时间戳、日志级别着色（ERROR/WARN/INFO/DEBUG）、下行发送、暂停/继续、清空、保存日志。
- FreeRTOS 页默认通过 RTT 通道 1 采集 SystemView 事件流（需目标固件集成 SEGGER SystemView，RTT 搜索范围默认 0x20000000 / 0x5000）。连接后会发送 START / GET_SYSDESC / GET_TASKLIST 控制命令；任务 CPU 占用按最近 300 ms 窗口统计。
- 两个页面共用同一块 J-Link，连接其中一个时会自动断开另一个。当前机器未连接 J-Link 时，点击连接会直接提示“未检测到 J-Link 仿真器”，不会弹出 SEGGER 对话框。
- SystemView 的系统描述包（`N=` 应用名、`D=` 设备、`O=` OS、`I#n=` 中断名）按字段解析：时间轴标题只显示应用名（如 `STM32F103 FreeRTOS Debug`），`I#15=SysTick` 这类中断名用于事件列表与时间轴中断行的显示（`SysTick` 而不是 `ISR15`）。
- 标题栏右上角状态胶囊跟随当前页签：串口/协议页显示“串口已连接 · COMx / 串口未连接”，RTT 页显示 RTT 状态，FreeRTOS 页显示 SystemView 状态，逻辑分析仪页显示“分析仪已就绪 / 采集中 / 未检测到分析仪”。
- FreeRTOS 页连接时会先读到固件 RTT 上行缓冲里上一次会话残留的旧事件；收到新的 START 命令后解析器会在 `TRACE_START` 处清空旧任务、事件与统计，所以事件列表不会混入旧会话数据（旧事件的时间早于新基准，否则会全部显示 0.0 µs、任务名显示成 `Task<TCB地址>`）。任务名在 `TASK_INFO` 到达后会回填到已记录的事件。
- 事件列表使用增量模型（`SvEventModel`）：关闭“事件列表自动滚动”后，新事件只追加到末尾，不会重置当前滚动位置；前端淘汰旧事件时会自动补偿滚动偏移。
- 会话保存 / 离线打开：RTT 页“保存会话 / 打开会话”使用 `.lbrtt`（JSON，保留通道、时间戳、级别与文本），SystemView 页“保存会话 / 打开会话”使用 `.lbsv`（头部记录 CPU 频率 + 原始 SystemView 事件流，离线重放后任务/时间轴/事件与采集时一致）；打开离线会话前需先断开连接，清空或重新连接后退出离线状态，离线状态下 RTT 禁止下行发送。标题栏状态胶囊会显示“RTT 离线会话 / SystemView 离线会话”。
- 日志渲染：串口与 RTT 日志都会解析 ANSI SGR 转义（16 色、256 色、24 位真彩色、粗体、下划线），其余光标/清屏/标题等 CSI/OSC 序列自动丢弃；串口日志上方提供关键字过滤、方向过滤与“高亮规则”弹窗（关键字 + 5 色，不区分大小写，随会话保存）。

## 逻辑分析仪说明

- **默认使用 WinUSB 直连采集**（`qt/logic/fx2lafwusb.*`，不依赖 libusb/sigrok-cli 子进程）：
  - 通过 SetupAPI 枚举 USB 设备接口，按 VID/PID 匹配 fx2lafw 支持的 FX2 设备（Saleae Logic 0925:3881、Cypress FX2 04b4:8613、sigrok 8/16ch、CWAV USBee SX/ZX/AX/DX、Braintechnology USB-LPS）；设备需已绑定 WinUSB 驱动（本机 Saleae 驱动即 WinUSB）。
  - 首次采集时若设备尚未运行 fx2lafw 固件，会自动完成 ezusb 固件上传（CPU 复位保持 → 4KB 分块写入 → 释放复位 → 等待重新枚举），之后固件保留在设备内，后续采集无需重新上传（启动更快）。
  - 采集使用 32 笔并发异步 bulk IN 请求（每笔约 8 ms、最大 64 KB）避免 FX2 小 FIFO 溢出；支持定时、连续、触发采样，停止时可立即中止并返回已收样本。
  - 若 USB 数据流中途中断（设备停止发送，常见于 USB 带宽不足/接触不良），约 0.5 s 无数据后自动结束并保留已收样本，状态栏显示“采集不完整（直连）/ 采集中断（直连）”，CLI 把原因输出到标准错误；不会再无限等待。
  - 直连不可用（设备未绑定 WinUSB）或设置环境变量 `LBVIEW_NO_DIRECT_USB=1` 时，回退到 `tools/sigrok-cli/sigrok-cli.exe`（若存在）；可用 `LBVIEW_SIGROK_CLI` 指定其他路径。调试：`LBVIEW_FX2_FORCE_UPLOAD=1` 强制重传固件，`LBVIEW_FX2_FIRMWARE_DIR` 指定固件目录。
- 协议解码为**增量解析**（`logic/logicdecoders.*`）：15 个解码器各自维护边沿游标与未决状态（UART/Modbus 的多字节字符与帧分组、LIN/DMX 的尾部帧、CAN/SWD 的半截事务等会在收尾时处理），连续/触发采集时每次刷新只解析新增的边沿与样本；新条目按 (起始采样点, 解码器序号) 有序并入结果，不再每次全量重扫。`decode()`（切换配置 / 载入数据 / 采集结束）仍做一次完整解析并收尾（flush），结果与分块增量逐条一致。实测 2 MB 连续 UART（23,038 条）：一次性全量解码约 13–14 ms；按 64 KB 分块增量刷新 31 次合计约 32–35 ms（解码累计约 17–22 ms，最慢一块 2 ms、收尾 0 ms），而旧做法每次刷新都全量重扫（末段单次即约 14 ms）。
- 采集性能优化：跳变表构建改为 64 位字并行比较 + `ctz` 位枚举（8 个样本一组、只访问真正跳变的通道），4 MB 随机数据建表+解码约 30–36 ms；软件预触发等待阶段改为超过 2 倍预触发量才批量裁剪，裁剪时边沿表只做下标整体前移（不再重新扫描保留样本）；连续/触发流的 `dataChanged` 合并到约 30fps、全量解码间隔按数据量自适应；解码结果列表改为增量模型 `LogicDecodeModel`（尾部追加/头部淘汰只发最小行通知，时间与宽度字符串按行懒格式化并缓存），串口日志模型的 HEX 文本与时间字符串缓存到行内（HEX 模式切换/过滤/导出时不再逐行重复格式化）。连续增量解析时解码条目默认最多保留 200,000 条（`LogicManager::setRetainedItemLimit`，超出后成批丢弃最旧约 1/4；全量解码/固定采集不受限），长连续采集的内存与重绘开销有上界；波形控件绘制解码色块前先按通道分桶一次，不再让每个可见通道行各自重扫全部可见条目；串口日志模型 5000 行溢出淘汰改为对可见前缀发 `rowsRemoved` 增量通知（原为整表 reset，高频日志下不再整屏重建委托）；串口 RX 一次事件里解析出的多行通过 `SerialLogModel::appendRows` 整批追加（整批一次 `rowsInserted` + 一次 `countChanged`），RTT 实时数据与 `.lbrtt` 离线会话打开同样走 `RttLogModel::appendRows` 批量追加；SystemView 每次刷新只筛选一次当前可见窗口内的片段（CPU 统计与时间轴快照共用），不再对全部片段扫两遍；逻辑分析仪设备扫描改在后台线程枚举 USB（启动自动扫描/点击“扫描设备”不阻塞界面），开始采集时复用上次扫描到的设备信息、不再重复枚举。采集结束/清空后调用 `compactStorage()` 收缩采样缓冲、跳变表与解码条目的多余容量（`QByteArray`/`QVector` 增长后默认保留峰值容量，长时运行会一直占着比当前数据大得多的内存）；定时采集开始前按“采样率 × 采集时长”预估总量一次性预留缓冲，避免数据增长时反复倍增重分配；波形控件跨通道复用绘线缓冲、PlotView 坐标轴字体/度量只构造一次。界面按需加载：五个标签页的内容区与各自侧栏分别包进 `Loader`（`sourceComponent: Component`，`active` 由首次访问锁存标记 `serialLoaded/protocolLoaded/rttLoaded/freertosLoaded/logicLoaded` 控制），启动时只实例化当前标签页；跨页面访问统一经由根级只读引用（`window.sbSerial / sbProtocol / ... / pgLogic`，各组件根节点以 `property alias c_*` 暴露被外部访问的控件），根级同步函数与 `Connections` 全部加空值保护并在 `Loader.onLoaded` 里补一次同步；实测首屏工作集约 171 MB → 145 MB（私有内存约 168 → 133 MB），窗口出现时间约 0.63–0.66 s。
- 左侧自上而下：设备状态、显示通道（D0–D7）、采样率（20 kHz–24 MHz）、采集模式（采样时间 / 连续采集 / 触发采样）。连续采集模式最长 64 M 样本缓冲，直至手动停止；触发采样采用**软件预触发**：内部以连续流方式采集并在本地检测所选通道的上升/下降沿，触发点前保留所选比例（预触发 0/25/50/75%，未触发前仅保留最近预触发样本不占内存）样本、触发后采满剩余窗口后自动停止；采集时长沿用采样时间设置，完成后只保留触发窗口内的数据。
- 协议解码在波形区右键通道行设置：先在“解码格式”下拉框选择 无 / UART / I2C / SPI / 1-Wire / Modbus RTU / CAN / LIN / I2S / JTAG / SWD / DMX512 / SMBus / HDLC/PPP / MIDI，再设置该格式的对应参数（UART：本通道 RX + 波特率 + 帧格式 8N1/8E1/8O1/8N2/7E1/7O1/7N2/5N1 + 字符编码；I2C：SDA/SCL 角色下拉框；SPI：CLK/MOSI/MISO/CS 角色下拉框 + SPI 模式 0–3；1-Wire：本通道作为 DQ 数据线；Modbus RTU：本通道作为总线 RX + 波特率 + 帧格式，按 ≥3.5 字符静默分帧并校验 CRC16；CAN：本通道接 CAN 收发器逻辑电平，选波特率（125k/250k/500k/1M），自动去位填充并校验 CRC-15，输出标准/扩展帧 ID、数据字节与远程帧；LIN：本通道接 LIN 收发器逻辑电平，选波特率，以 Break 分帧并校验 Sync/PID/经典或增强校验和；I2S：WS/BCLK/SD 角色 + 位宽 + 标准/左对齐；JTAG：TCK/TMS/TDI/TDO 角色；SWD：CLK/IO 角色；DMX512：固定 250 kbps、≥80us Break；SMBus：SDA/SCL 角色 + PEC；HDLC/PPP：波特率 + 8N1；MIDI：固定 31250 bps；CAN/LIN 要求采样率至少为波特率的 4 倍，建议 8 倍以上）。
- 波形区：滚轮缩放、拖动平移、双击自适应时间轴、悬停显示时间与采样点；默认通道行高等于八通道铺满时单通道高度，通道行从顶部到底部铺满无空隙；未采集时时间标尺与网格仍按当前采样率/采集时间显示；标签区拖动只调整该通道行高，双击恢复默认；顶部“自适应”让当前显示的通道铺满波形区。
- 单通道测量标线（多组共存）：点击顶部“添加标线”后鼠标带竖线（吸附信号跳变沿），在通道波形上点第一下定 A、同一通道再点一下定 B；每组区间显示为通道行内的半透明色块（不同组可切换 5 种颜色），可多次点击“添加标线”继续添加多组；最新一组自动展开信息卡、之前自动收起；单击区间色块切换该组信息卡展开/收起（可手动同时展开多组）；卡片内容对齐 Logic 2 并补充占空比与脉宽：ΔT / 占空比 / N rising / N falling / f max / f min / f mean / T std / 脉宽 min / 脉宽 max、Comment 注释输入、5 色色板、右下角垃圾桶删除该组标线。
- 悬停自动测量（Logic 2 风格）：鼠标停在通道行上时自动分析该通道当前电平段与周期——波形区域内用带箭头的括号标出“当前电平脉宽”（行顶）与“周期”（行底），右侧浮动信息卡显示 `Duty`、`Freq`、`width⁻¹`（脉宽倒数即该脉宽对应的频率）、当前电平与已持续时间、本电平持续时间、到下一周期的时间；恒定电平通道显示“恒定高/低（无跳变）”及 N/A。无需添加标线，鼠标移开即消失。
- 解码结果以彩色色块叠加在通道行底部，右侧表格列出通道、起始时间（ms）、宽度（µs）和数据，支持搜索。
- 注意：常见 Saleae 兼容分析仪的丝印“CH1”对应软件的 **D0**（第一路）。默认配置已设为 UART RX = D0、115200、UTF-8，PA9 直接接上即可解出固件日志。

## 测试固件（STM32F103C8T6）

`firmware/LBView_F103_Test` 是基于 StdPeriph + FreeRTOS 10.5.1 + SEGGER RTT/SystemView 的测试固件（ARM GCC + CMake + Ninja 构建）：

- 6 个任务：`RTT_Task`（每 250 ms 输出 INFO/WARN/DEBUG/ERROR 级别日志到 RTT 通道 0，并回显下行数据）、`UART_Task`（每 200 ms 从 PA9 输出 `LBView UART #n 115200 8N1`，并把 PA10 收到的数据回显到 PA9；USART1 RXNE 中断 + 256 字节环形缓冲，回显不再丢字节）、`Pattern_Task`（周期输出多路测试信号，见下表）、`Sensor_Task`、`Comm_Task`、`LED_Task`（PC13 闪灯）。
- SystemView 通过 RTT 通道 1 输出任务创建/切换/栈信息/中断事件；DWT 周期计数器提供微秒级时间戳。
- 多路测试信号接线（逻辑分析仪 GND 与板子 GND 必须共地）：D0→PA9（USART1_TX 日志）、D1→PA4（SPI CS）、D2→PA5（SPI SCK）、D3→PA7（SPI MOSI）、D4→PB6（I2C SCL）、D5→PB7（I2C SDA）、D6→PA0（TIM2_CH1 PWM 1 kHz / 30%）、D7→PB12（模拟 1-Wire Reset/Presence + `0xCC 0x44`）；I2C 每 100 ms 输出一次带 ACK 的 `0xA0 0x12 0x34`，SPI 每 100 ms 输出 `0x9F 0x12 0x34`（模式 0，约 100 kHz），1-Wire 每 100 ms 一次。USB-TTL 交叉接线：**TXD→PA10、RXD→PA9**、GND→GND（VCC 不接，3.3V 电平）。
- 文件传输测试对端（串口文本命令，魔术命令带回车换行）：发送 `yrx` / `xrx` 让设备作为 YMODEM / XMODEM 接收端并打印 `[XFER] YMODEM RX OK name=… size=… crc16=…`；发送 `ytx` / `xtx` 让设备作为发送端发送 700 字节固定测试数据（YMODEM 文件名 `stm32_test.bin`）。传输期间暂停周期日志与回显，结束后恢复。
- 数据绘图测试流（串口文本命令）：`fw` 以 50 Hz 发送 3 通道 FireWater 文本帧 `wave:v0,v1,v2\n`；`jf` 以 50 Hz 发送 3 通道 JustFloat 二进制帧（3 个小端 float + `00 00 80 7F`）；`stop` 停止流并恢复周期日志。需要浮点 printf，链接参数含 `-Wl,-u,_printf_float`。
- 已用 J-Link 烧录并实测：串口日志接收与回显；逻辑分析仪 1 MHz / 200 ms 采集全部 8 路，解出 UART 字符、I2C `S / 0xA0 (A) / 0x12 (A) / 0x34 (A) / P`、SPI `M:0x9F / M:0x12 / M:0x34`、1-Wire `R / P / 0xCC / 0x44`；D6 PWM 标线测得占空比 30.00%、f≈1 kHz、脉宽 300 µs；RTT 日志与 FreeRTOS 7 任务（含 `Pattern_Task`）时间轴/事件正常；XMODEM / YMODEM 双向真机文件传输（PC→STM32 1500 字节 CRC16 校验、STM32→PC 700 字节文件内容比对）全部通过。

## FreeRTOS 页实测（用户固件）

已对 `D://Keil5//MDK//STM32Project//Test//2-1 Debug`（STM32F103C8T6 + HAL + FreeRTOS + SEGGER SystemView，任务 ADCTask / Task_info / Tmr Svc / IDLE）实测通过：

- SystemView 使用 RTT 通道 1（`SEGGER_SYSVIEW_RTT_CHANNEL` 未定义时 SystemView 自动分配到 1 号通道），时间戳由 DWT_CYCCNT 提供（32 位周期计数，约 59.65 s 回绕，解析器按无符号差值累加不受影响）。
- 页面识别到 ADCTask（优先级 24）与 Tmr Svc（优先级 2），Idle 单独统计；CPU 约 0.7%，栈用量与时间轴正常。
- 连接后事件列表从 0.0 µs 开始按序号连续显示，取消/勾选“事件列表自动滚动”均保持正确位置。

## 回环自测

把 USB-TTL 的 TX 与 RX 短接后运行：

```powershell
qt\build\serial_selftest.exe COM6
```

覆盖 99 项：存储回收（清空后采样缓冲/跳变表/条目容量释放、重新载入解码结果与全新实例一致）、日志模型批量追加（串口：整批一次插入通知、过滤后可见行与溢出淘汰正确；RTT：整批一次插入通知、通道过滤与不匹配批次不通知）、日志模型溢出成批淘汰（增量删除通知、不触发整表 reset、首尾行正确）、连续采集解码条目上限（超出后丢弃最旧、保持有序、保留最新结果）、增量解码回放对比（演示数据 UART/Modbus/CAN/LIN/I2C/1-Wire/7E1 与合成波形 HDLC/DMX/SMBus/Modbus/1-Wire/UART-UTF-8/MIDI/I2S/JTAG/SWD/SPI 共 9 组、覆盖 14 种解码格式；按多种块大小分块增量解析并 flush 收尾，与一次性全量解码逐条比对协议/通道/起止采样点/文本/valid/次序）、增量解码性能基准（2MB 连续 UART 分块增量与全量结果一致且单块刷新更快）、跳变表位并行构建与逐样本结果一致性、4MB 样本载入（建表+解码）耗时基准、解码结果模型（首次填充与角色格式、尾部追加只插入新行、相同内容同步无通知、滚动窗口只删头部与追加尾部、采样率变化重算、toVariantList 键兼容旧 decoded()）、预触发滚动裁剪（边沿表前移与重新扫描后缀一致、丢弃 0/全量边界）、日志模型（时间/HEX 缓存与过滤，以及关键字/方向过滤、ANSI 富文本、高亮规则、HEX 模式、无结果、纯文本导出）、RTT 日志追加/过滤/清空、SystemView 单包解析、SystemView 演示事件流、SystemView 会话切换丢弃旧事件、SystemView 任务名回填、SystemView 系统描述与中断名/纯文本描述、RTT 会话保存与离线打开（含离线禁止发送/清空/格式错误提示）、SystemView 会话保存与离线打开（含时间轴快照/清空/格式错误提示）、逻辑分析仪悬停自动测量（方波、30% 占空比高/低电平、首个边沿前、恒定电平、时间/频率格式化）、ANSI 转义解析（去控制序列、SGR 颜色、256 色/真彩色、高亮规则、忽略 CSI/OSC）、日志模型（关键字/方向过滤、ANSI 富文本、高亮规则、HEX 模式、无结果、纯文本导出）、新会话默认 RawData（串口助手、不显示波形区）与旧会话升级默认 RawData（忽略旧 plotProtocol）、引擎选择随会话持久化、JLink_x64.dll 加载与导出函数、逻辑分析仪 UART 解码/1-Wire 解码/搜索/HEX/I2C 解码/UART 帧格式（7E1/8E1）/Modbus RTU 解码/CAN 解码/LIN 解码/I2S 解码/JTAG 解码/SWD 解码/DMX512 解码/SMBus 解码/HDLC/PPP 解码/MIDI 解码/SPI 模式与预触发配置、自定义帧 / Modbus RTU / Modbus ASCII 解析、自定义解码脚本（跨包拼帧解析与加载失败提示）、协议组帧发送（自定义帧、Modbus RTU 03/06/16、Modbus ASCII、参数校验、HEX 原始字节发送）、XMODEM/YMODEM 协议引擎（CRC16 标准向量、33KB XMODEM 含块号回绕回环、YMODEM 文件名/大小回环）、数据绘图协议引擎（FireWater 文本 CSV 解析、JustFloat 二进制浮点解析、RawData 原始字节、通道显示隐藏、帧时间戳单调、绘图 CSV 导出）、串口与主题配置持久化、旧主题标识兼容、端口枚举、打开/关闭、文本收发、字节计数（含换行）、HEX 发送与显示、定时发送、文件发送、GBK 中文回环、清空日志。

真机文件传输测试（需已烧录带 `yrx/xrx/ytx/xtx` 命令的测试固件并接好 USB-TTL）：

```powershell
qt\build\serial_selftest.exe COM6 --xfer
```

依次验证 YMODEM 发送（PC→STM32，1500 字节 + 固件 CRC16 回显比对）、YMODEM 接收（STM32→PC，700 字节内容比对）、XMODEM 发送（1500→1536 字节填充 + CRC16 比对）、XMODEM 接收（700→768 字节 + 0x1A 填充校验），4 项全过输出 `XFER TEST OK`。

真机逻辑分析仪进阶测试（需逻辑分析仪连接 D0-D7 且测试固件运行，约 15 秒）：

```text
qt\build\serial_selftest.exe COM99 --logic
```

验证 SPI 模式 0 真机解码（D1/D2/D3 解出 `0x9F 0x12 0x34`）与软件预触发（D0 上升沿、50% 预触发、50 ms 窗口，输出 `LOGIC HW TEST OK`）。

真机数据绘图测试（需测试固件支持 `fw/jf/stop` 命令）：

```powershell
qt\build\serial_selftest.exe COM6 --plot
```

依次验证 FireWater（3 通道文本流，帧数/通道数/最新值范围）、JustFloat（3 通道二进制流，帧数/通道数/最新值范围）、RawData（只计原始字节不产生帧），3 项全过输出 `PLOT TEST OK`。自测开始前会备份 `HKCU\Software\LBView\LBView`，结束后原样恢复，不会改写你的配置；未插 USB-TTL 时串口相关项会失败，其余项仍可正常验证。

## 命令行无头模式（lbview-cli.exe）

构建后在 `qt\build\lbview-cli.exe`，不启动界面，复用同一套串口 / 协议 / 文件传输核心代码，适合脚本与自动化：

```text
# 列出串口
qt\build\lbview-cli.exe ports

# 监视串口 1 秒（原始字节输出到标准输出，同时存文件）
qt\build\lbview-cli.exe monitor COM6 --baud 115200 --ms 1000 --out rx.bin

# HEX 输出 + 打开后先发送文本（默认追加 \r\n，可用 --no-newline 关闭）
qt\build\lbview-cli.exe monitor COM6 --ms 800 --hex --send "AT+GMR"

# 用自定义解码脚本实时解析并打印帧；或用内置协议（custom / rtu / ascii）
qt\build\lbview-cli.exe monitor COM6 --ms 3000 --script examples\protocol\sensor_line.js
qt\build\lbview-cli.exe monitor COM6 --ms 1000 --format rtu --raw

# 离线解析文件
qt\build\lbview-cli.exe decode --script examples\protocol\sensor_line.js --file data.bin
qt\build\lbview-cli.exe decode --format custom --header "AA 55" --tail "55 AA" --length-pos 2 --length-bytes 1 --crc 2 --file frame.bin

# XMODEM / YMODEM 发送与接收（--pre 可先发送命令进入设备接收模式，--timeout 整体超时）
qt\build\lbview-cli.exe ymodem-send COM6 --file app.bin --pre yrx
qt\build\lbview-cli.exe ymodem-recv COM6 --out app.bin --pre ytx
qt\build\lbview-cli.exe xmodem-send COM6 --file app.bin --baud 115200

# 逻辑分析仪：实时采集（优先 WinUSB 直连，无直连时回退 sigrok-cli）+ 解码（D0 接 UART 115200 8N1），并保存原始采样
qt\build\lbview-cli.exe logic --capture --rate 1000000 --ms 200 --mask 01 --out cap.bin --decode D0=uart:115200:8N1:utf8
# 离线解码采样文件，输出 JSON；可同时配置多通道/多协议（D1=i2c、D2=i2c、D3=spi:0 ...）
qt\build\lbview-cli.exe logic --file cap.bin --rate 1000000 --decode D0=uart:115200:8N1 --json

# SystemView 离线解析：.lbsv 会话或原始事件流（--demo 解析内置演示流），--events 输出事件列表
qt\build\lbview-cli.exe sv --file trace.lbsv
qt\build\lbview-cli.exe sv --demo --events --limit 20

# 读取 RTT 会话文件，导出文本或 JSON（可按通道过滤）
qt\build\lbview-cli.exe rtt --file session.lbrtt --out session.txt
qt\build\lbview-cli.exe rtt --file session.lbrtt --channel 0 --format json
```

`logic --decode` 规格格式为 `D<0-7>=<格式>[:参数...]`：`uart:<波特率>:<帧格式>:<utf8|gbk|hex>`、`modbus:<波特率>:<帧格式>`、`can:<波特率>`、`lin:<波特率>`、`hdlc:<波特率>`、`spi:<模式0-3>`、`i2s:<16|24|32>:<std|left>`、`i2c` / `smbus`（按出现顺序分配 SDA/SCL）、`jtag`（TCK/TMS/TDI/TDO 顺序）、`swd`（CLK/IO 顺序）、`onewire`、`dmx`、`midi`。采样率需为预设档位（20k/50k/100k/200k/500k/1M/2M/4M/8M/12M/16M/24M），CLI 的配置不会写回界面设置。

通用串口选项：`--baud`、`--databits`、`--stopbits`、`--parity none|even|odd`、`--flow none|hardware`。退出码：0 成功、1 参数/打开串口错误、2 超时或传输失败。标准输出只放数据/解析帧，统计与进度走标准错误，可直接重定向。

## 环境与构建

- Qt 6.8.3（`D:\Qt\6.8.3\mingw_64`）+ MinGW 13.1（`D:\Qt\Tools\mingw1310_64`）+ Qt Creator（`D:\Qt\Tools\QtCreator`）+ Qt SerialPort 模块
- CMake / Ninja（沿用 `D:\Clion\STM32CubeCLT_1.18.0` 自带）
- Qt Creator 打开 `D:\Keil5\MDK\LBView\qt\CMakeLists.txt`，套件选 Qt 6.8.3 MinGW 64-bit

```powershell
$env:Path = "D:\Qt\6.8.3\mingw_64\bin;D:\Qt\Tools\mingw1310_64\bin;$env:Path"
cd D:\Keil5\MDK\LBView\qt
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=D:/Qt/6.8.3/mingw_64 -DCMAKE_CXX_COMPILER=D:/Qt/Tools/mingw1310_64/bin/g++.exe
cmake --build build
windeployqt --release --qmldir . build\LBViewQt.exe
```

## 备注

- Qt 版空载工作集内存约 134 MB
- 旧 Electron 版源码保留在 git 历史与 `electron-legacy` 标签中

## 打包发布

便携版压缩包 `LBView-1.2.0-win64.zip` 下载地址：[GitHub Releases](https://github.com/LiuBang68/LBView/releases/latest) ｜ [Gitee `release/` 目录](https://gitee.com/Liu-Bang68/LBView/tree/main/release)（同目录附 `.sha256` 校验文件）。解压后的目录包含：

- `LBViewQt.exe` / `启动 LBView.cmd`：启动图形界面（`启动 LBView.cmd` 等价于 `LBViewQt.exe`）
- `lbview-cli.exe` / `run-cli.cmd <命令> [选项]`：命令行工具
- `serial_selftest.exe`：离线/回环自测（用法见上文）
- `tools/sigrok-firmware/`（fx2lafw 固件，WinUSB 直连第一次连接设备时自动上传，约 200 KB 含 COPYING 许可证）、`examples/`、Qt 运行库与 QML 模块、`README.md`

> 自 v1.1.0 起逻辑分析仪改为 WinUSB 直连，Git 仓库与便携包均不再包含 45 MB 的 `tools/sigrok-cli`（需要兜底时可自行把 `sigrok-cli.exe` 放到该目录）。压缩包因此从约 73 MB 缩小到约 46 MB，且不再依赖外部进程。

本地打包步骤（生成 `dist\LBView\` 与 `dist\LBView-1.2.0-win64.zip`）：

```powershell
windeployqt --release --qmldir D:\Keil5\MDK\LBView\qt --compiler-runtime --no-translations dist\LBView\LBViewQt.exe
windeployqt --release --compiler-runtime --no-translations dist\LBView\lbview-cli.exe
```

## 后续计划

1. 逻辑分析仪：多次触发/触发计数、更精细的触发条件（多通道与/或、脉宽触发）、更多解码器
2. 串口原始数据录制与离线回放、协议解码结果导出
3. 可选：Inno Setup 安装包（当前提供便携 zip）
