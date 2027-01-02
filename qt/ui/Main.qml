import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LBView.Widgets 1.0

Window {
    id: window
    readonly property var pal: themeManager.colors
    property var cur: serialManager.currentSession
    property string currentTab: "serial"
    // 协议页“组帧发送”预览结果
    property string framePreview: ""
    property string frameWireHex: ""
    property bool framePreviewOk: false
    // 日志高亮规则（编辑中的副本：[{text, color}]）
    property var logHighlights: []
    // 波形区仅在 FireWater(0) / JustFloat(1) 显示；RawData(2) 即普通串口助手（收起波形）
    readonly property bool plotVisible: window.cur && window.cur.plotEngine
                                        ? window.cur.plotEngine.protocol !== 2 : false
    // 从 RawData 点「展开波形区」时恢复的绘图引擎（0 FireWater / 1 JustFloat）
    property int lastPlotProtocol: 0
    property var baudRates: [9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600]
    property var dataBitsList: [5, 6, 7, 8]
    property int sidebarWidth: 296
    property int sendAreaHeight: 150
    property int plotAreaHeight: serialManager.plotAreaHeight()
    property int svTimelineHeight: 200
    property int svTasksHeight: 240
    property int svEventsHeight: 280
    property int logicDecodedWidth: 320

    // ===== 页面按需加载 =====
    // 首次访问某标签页时才实例化该页及其侧栏（Loader sourceComponent），
    // 加载后常驻，切换标签页不会重建；降低启动内存与首屏时间。
    property bool serialLoaded: false
    property bool protocolLoaded: false
    property bool rttLoaded: false
    property bool freertosLoaded: false
    property bool logicLoaded: false
    readonly property var sbSerial: sbSerialLoader.item
    readonly property var sbProtocol: sbProtocolLoader.item
    readonly property var sbRtt: sbRttLoader.item
    readonly property var sbFreertos: sbFreertosLoader.item
    readonly property var sbLogic: sbLogicLoader.item
    readonly property var pgSerial: pgSerialLoader.item
    readonly property var pgProtocol: pgProtocolLoader.item
    readonly property var pgRtt: pgRttLoader.item
    readonly property var pgFreertos: pgFreertosLoader.item
    readonly property var pgLogic: pgLogicLoader.item

    function ensurePage(tab) {
        if (tab === "serial") window.serialLoaded = true
        else if (tab === "protocol") window.protocolLoaded = true
        else if (tab === "rtt") window.rttLoaded = true
        else if (tab === "freertos") window.freertosLoaded = true
        else if (tab === "logic") window.logicLoaded = true
    }
    property bool resizingSidebar: false
    property bool resizingLogicDecoded: false
    property bool resizingSend: false
    property bool resizingPlot: false
    property bool resizingSvTimeline: false
    property bool resizingSvTasks: false

    width: 1440
    height: 900
    minimumWidth: 1180
    minimumHeight: 720
    visible: false
    color: "transparent"
    title: "LBView 嵌入式调试助手"
    flags: Qt.Window | Qt.FramelessWindowHint

    function chipBg(tone) {
        if (tone === "header" || tone === "addr") return pal.accentSoft
        if (tone === "length") return pal.redSoftBg
        if (tone === "data" || tone === "func" || tone === "crc") return pal.greenSoftBg
        if (tone === "error") return pal.redSoftBg
        if (tone === "tail") return pal.purpleSoftBg
        return pal.bgBar2
    }

    function chipFg(tone) {
        if (tone === "header" || tone === "addr") return pal.accentText
        if (tone === "length" || tone === "error") return pal.redSoftText
        if (tone === "data" || tone === "func" || tone === "crc") return pal.greenSoftText
        if (tone === "tail") return pal.purpleText
        return pal.textSub
    }

    // 标题栏连接状态：跟随当前所在页面，而不是始终反映串口
    readonly property string pageSubtitle: {
        if (currentTab === "protocol") return "协议解析"
        if (currentTab === "rtt") return "RTT 工作台"
        if (currentTab === "freertos") return "FreeRTOS 监控"
        if (currentTab === "logic") return "逻辑分析仪"
        return "串口工作台"
    }

    readonly property var headerState: {
        if (currentTab === "rtt") {
            if (rttManager.connected)
                return { on: true, busy: false, text: "RTT 已连接" }
            if (rttManager.offline)
                return { on: false, busy: false, text: "RTT 离线会话" }
            return { on: false, busy: rttManager.connecting, text: rttManager.connecting ? "RTT 连接中…" : "RTT 未连接" }
        }
        if (currentTab === "freertos") {
            if (freeRtosManager.connected)
                return { on: true, busy: false, text: "SystemView 已连接" }
            if (freeRtosManager.offline)
                return { on: false, busy: false, text: "SystemView 离线会话" }
            return { on: false, busy: freeRtosManager.connecting, text: freeRtosManager.connecting ? "SystemView 连接中…" : "SystemView 未连接" }
        }
        if (currentTab === "logic") {
            if (logicManager.capturing)
                return { on: true, busy: false, text: logicManager.continuous ? "连续采集中" : "采集中" }
            if (logicManager.scanning)
                return { on: false, busy: true, text: "正在扫描分析仪…" }
            return { on: logicManager.deviceFound, busy: false, text: logicManager.deviceFound ? "分析仪已就绪" : "未检测到分析仪" }
        }
        // 串口页 / 协议页：跟随当前串口会话
        if (cur && cur.isOpen)
            return { on: true, busy: false, text: "串口已连接 · " + cur.portName }
        return { on: false, busy: false, text: "串口未连接" }
    }

    function levelColor(level) {
        if (level === 3) return pal.red
        if (level === 2) return pal.amber
        if (level === 1) return pal.accentText
        if (level === 4) return pal.textMuted
        if (level === 5) return pal.textSub
        if (level === 6) return pal.green
        return pal.textLog
    }

    function svKindColor(kind) {
        if (kind === "run") return pal.accent
        if (kind === "ready") return pal.green
        if (kind === "warn") return pal.amber
        if (kind === "isr") return pal.red
        if (kind === "idle") return pal.textMuted
        return pal.textSub
    }

    function fmtMs(ms) {
        if (!isFinite(ms)) return "0 ms"
        if (ms >= 1000) return (ms / 1000).toFixed(2) + " s"
        if (ms >= 1) return ms.toFixed(2) + " ms"
        return (ms * 1000).toFixed(1) + " µs"
    }

    function syncRttConfig() {
        var sb = window.sbRtt
        if (!sb)
            return
        sb.c_rttChipCombo.currentIndex = rttManager.chipIndex
        if (!sb.c_rttDeviceInput.activeFocus) sb.c_rttDeviceInput.text = rttManager.device
        sb.c_rttInterfaceCombo.currentIndex = rttManager.interfaceName === "jtag" ? 1 : 0
        if (!sb.c_rttSpeedInput.activeFocus) sb.c_rttSpeedInput.text = String(rttManager.speed)
        sb.c_rttEncodingCombo.currentIndex = rttManager.encoding
        sb.c_rttAutoCheck.checked = rttManager.autoDetect
        sb.c_rttTimestampCheck.checked = rttManager.showTimestamp
        sb.c_rttAutoScrollCheck.checked = rttManager.autoScroll
        if (!sb.c_rttSearchStartInput.activeFocus) sb.c_rttSearchStartInput.text = rttManager.searchStart
        if (!sb.c_rttSearchSizeInput.activeFocus) sb.c_rttSearchSizeInput.text = rttManager.searchSize
        if (!sb.c_rttDllInput.activeFocus) sb.c_rttDllInput.text = rttManager.dllPath
    }

    function syncSvConfig() {
        var sb = window.sbFreertos
        if (!sb)
            return
        sb.c_svChipCombo.currentIndex = freeRtosManager.chipIndex
        if (!sb.c_svDeviceInput.activeFocus) sb.c_svDeviceInput.text = freeRtosManager.device
        sb.c_svInterfaceCombo.currentIndex = freeRtosManager.interfaceName === "jtag" ? 1 : 0
        if (!sb.c_svSpeedInput.activeFocus) sb.c_svSpeedInput.text = String(freeRtosManager.speed)
        if (!sb.c_svCpuFreqInput.activeFocus) sb.c_svCpuFreqInput.text = String(freeRtosManager.cpuFreq)
        if (!sb.c_svChannelInput.activeFocus) sb.c_svChannelInput.text = String(freeRtosManager.svChannel)
        if (!sb.c_svSearchStartInput.activeFocus) sb.c_svSearchStartInput.text = freeRtosManager.searchStart
        if (!sb.c_svSearchSizeInput.activeFocus) sb.c_svSearchSizeInput.text = freeRtosManager.searchSize
        if (!sb.c_svDllInput.activeFocus) sb.c_svDllInput.text = freeRtosManager.dllPath
        sb.c_svAutoScrollCheck.checked = freeRtosManager.autoScroll
        sb.c_svFollowCheck.checked = freeRtosManager.follow
    }

    function syncLogicConfig() {
        var sb = window.sbLogic
        if (sb) {
            sb.c_logicRateCombo.currentIndex = logicManager.sampleRateIndex
            sb.c_logicTimeCombo.currentIndex = logicManager.captureTimeIndex
            sb.c_logicTrigChCombo.currentIndex = Math.max(0, logicManager.triggerChannel)
            sb.c_logicTrigEdgeCombo.currentIndex = logicManager.triggerEdge
            sb.c_logicTrigPreCombo.currentIndex = logicManager.triggerPreIndex
        }
        var pg = window.pgLogic
        if (pg) {
            pg.c_logicUartBaudCombo.currentIndex = logicManager.uartBaudIndex
            pg.c_logicUartEncCombo.currentIndex = logicManager.uartEncoding
            pg.c_logicUartFmtCombo.currentIndex = logicManager.uartFormatIndex
            pg.c_logicModbusBaudCombo.currentIndex = logicManager.uartBaudIndex
            pg.c_logicModbusFmtCombo.currentIndex = logicManager.uartFormatIndex
            pg.c_logicCanBaudCombo.currentIndex = logicManager.canBaudIndex
            pg.c_logicLinBaudCombo.currentIndex = logicManager.uartBaudIndex
            pg.c_logicHdlcBaudCombo.currentIndex = logicManager.uartBaudIndex
            pg.c_logicI2sWordCombo.currentIndex = logicManager.i2sWordIndex
            pg.c_logicI2sFormatCombo.currentIndex = logicManager.i2sFormatIndex
            pg.c_logicSpiModeCombo.currentIndex = logicManager.spiMode
        }
    }

    // 判断某通道当前解码角色（channelBadges 随角色/配置变化，用作 QML 依赖）
    function isChannelRole(ch, role) {
        var dep = logicManager.channelBadges.length
        return dep >= 0 && logicManager.channelRole(ch) === role
    }

    // 判断某通道当前解码格式：none / uart / i2c / spi / onewire / modbus / can / lin / i2s / jtag / swd / dmx / smbus / hdlc / midi
    function isChannelFormat(ch, fmt) {
        var dep = logicManager.channelBadges.length
        if (dep < 0 || ch < 0)
            return false
        var f = logicManager.channelFormat(ch)
        if (fmt === "none")
            return f === ""
        return f === fmt
    }

    function openLogicChannelMenu(channel, px, py) {
        var pg = window.pgLogic
        if (!pg)
            return
        var pop = pg.c_logicChannelPopup
        pop.channel = channel
        pop.x = px + 2
        pop.y = py + 2
        pop.open()
        pop.adjustPosition()
        Qt.callLater(pop.adjustPosition)
    }

    // 任务详情表列布局：随面板宽度按比例分配（宽屏时铺满整行）
    function svTaskCols(totalW) {
        var avail = Math.max(520, totalW) - 28
        var c = {}
        c.nameW = Math.round(avail * 0.24)
        c.stateW = Math.round(avail * 0.09)
        c.prioW = Math.round(avail * 0.08)
        c.stackW = Math.round(avail * 0.13)
        c.actW = Math.round(avail * 0.10)
        c.execW = Math.round(avail * 0.125)
        c.cpuW = avail - c.nameW - c.stateW - c.prioW - c.stackW - c.actW - c.execW
        var x = 14
        c.nameX = x; x += c.nameW
        c.stateX = x; x += c.stateW
        c.prioX = x; x += c.prioW
        c.stackX = x; x += c.stackW
        c.actX = x; x += c.actW
        c.execX = x; x += c.execW
        c.cpuX = x
        return c
    }

    // 事件列表列布局：同上
    function svEventCols(totalW) {
        var avail = Math.max(560, totalW) - 28
        var c = {}
        c.idxW = Math.max(36, Math.round(avail * 0.055))
        c.timeW = Math.max(74, Math.round(avail * 0.105))
        c.ctxW = Math.max(96, Math.round(avail * 0.15))
        c.evtW = Math.max(100, Math.round(avail * 0.16))
        c.resW = Math.max(84, Math.round(avail * 0.13))
        c.detailW = avail - c.idxW - c.timeW - c.ctxW - c.evtW - c.resW
        if (c.detailW < 100) c.detailW = 100
        var x = 14
        c.idxX = x; x += c.idxW
        c.timeX = x; x += c.timeW
        c.ctxX = x; x += c.ctxW
        c.evtX = x; x += c.evtW
        c.resX = x; x += c.resW
        c.detailX = x
        return c
    }

    function syncAll() {
        var s = serialManager.currentSession
        if (!s) return

        var sb = window.sbSerial
        if (sb) {
            var ports = serialManager.ports || []
            var pidx = -1
            for (var i = 0; i < ports.length; i++) {
                if (ports[i].name === s.portName) {
                    pidx = i
                    break
                }
            }
            sb.c_portCombo.currentIndex = pidx
            sb.c_baudCombo.currentIndex = baudRates.indexOf(s.baudRate)
            sb.c_dataBitsCombo.currentIndex = dataBitsList.indexOf(s.dataBits)
            sb.c_stopBitsCombo.currentIndex = s.stopBits
            sb.c_parityCombo.currentIndex = s.parity
            sb.c_flowCombo.currentIndex = s.flowControl
            sb.c_encodingCombo.currentIndex = s.encoding
            sb.c_hexDisplayCheck.checked = s.hexDisplay
            sb.c_timestampCheck.checked = s.showTimestamp
            sb.c_autoScrollCheck.checked = s.autoScroll
            sb.c_timedIntervalInput.text = String(s.timedInterval)
        }

        var sp = window.sbProtocol
        if (sp && s.protocolParser) {
            sp.c_protocolFormatCombo.currentIndex = s.protocolParser.format
            sp.c_headerInput.text = s.protocolParser.headerHex
            sp.c_tailInput.text = s.protocolParser.tailHex
            sp.c_lengthPosInput.text = String(s.protocolParser.lengthPos)
            sp.c_lengthBytesInput.text = String(s.protocolParser.lengthBytes)
            sp.c_crcCombo.currentIndex = s.protocolParser.crcType
            sp.c_protocolScriptInput.text = s.protocolParser.scriptPath
        }

        var pg = window.pgSerial
        if (pg) {
            pg.c_hexSendCheck.checked = s.hexSend
            pg.c_newlineCheck.checked = s.appendNewline
            pg.c_historyCombo.currentIndex = 0
            pg.c_logList.positionViewAtEnd()
            if (s.logModel) {
                pg.c_logFilterField.text = s.logModel.filterText
                pg.c_logFilterDirCombo.currentIndex = s.logModel.filterDir >= 0 ? s.logModel.filterDir + 1 : 0
            }
        }

        var pp = window.pgProtocol
        if (pp)
            pp.c_protocolList.positionViewAtEnd()

        window.syncHighlightRules()
        window.syncPlotProtocolCombo()
        window.refreshFramePreview()
    }

    // 协议引擎悬停说明（内容精简：数据格式 + 固件端代码示例）
    function plotEngineTip(protocol) {
        if (protocol === 1) {
            return {
                title: "JustFloat（二进制浮点）",
                format: 'N 个小端 float32（每通道 4 字节，最多 16 通道）\n+ 4 字节帧尾 00 00 80 7F',
                code: 'float v[3] = {1.1f, 3.2f, -0.6f};\nconst uint32_t tail = 0x7F800000; // 00 00 80 7F\nuart_send((uint8_t *)v, sizeof(v));\nuart_send((uint8_t *)&tail, 4);',
                note: '整帧按二进制发送，不要夹字符串或换行；1.1f = CD CC 8C 3F；STM32 为小端，直接发内存即可。'
            }
        }
        if (protocol === 2) {
            return {
                title: "RawData（串口助手）",
                format: '任意字节，不解析协议，仅统计收到的字节数（不画波形）',
                code: '// 等同普通串口助手，正常收发即可\nuart_send((const uint8_t *)"hello", 5);',
                note: '选择 RawData 时波形区不显示；需要看曲线请在引擎里改选 FireWater 或 JustFloat。'
            }
        }
        return {
            title: "FireWater（文本 CSV）",
            format: '"<前缀>:ch0,ch1,ch2,...,chn\\n"\n或\n"ch0,ch1,ch2,...,chn\\n"',
            code: '// 周期打印一行，通道值用逗号分隔，末尾带换行\nprintf("samples:1.1,3.2,-0.6,-0.9\\n");\n// 或\nprintf("1.1,3.2,-0.6,-0.9\\n");',
            note: '末尾必须有 \\n 才会成帧（很多新用户会漏掉）；冒号前的前缀任意、会被忽略；最多 16 个通道。'
        }
    }

    function syncPlotProtocolCombo() {
        var s = window.cur
        var sb = window.sbSerial
        if (s && s.plotEngine && sb)
            sb.c_plotProtocolCombo.currentIndex = s.plotEngine.protocol
    }

    function selectPlotEngine(index) {
        var s = window.cur
        if (!s || !s.plotEngine)
            return
        if (index >= 0 && index <= 1)
            window.lastPlotProtocol = index
        if (s.plotEngine.protocol !== index)
            s.plotEngine.protocol = index
        if (index <= 1 && window.pgSerial)
            window.pgSerial.c_plotView.resetView()
    }

    // 收起波形区 = 切到 RawData 串口助手（记住之前的绘图引擎，便于一键展开）
    function collapsePlotArea() {
        var s = window.cur
        if (!s || !s.plotEngine)
            return
        if (s.plotEngine.protocol <= 1)
            window.lastPlotProtocol = s.plotEngine.protocol
        s.plotEngine.protocol = 2
        if (window.sbSerial)
            window.sbSerial.c_plotProtocolCombo.currentIndex = 2
    }

    function expandPlotArea() {
        var s = window.cur
        if (!s || !s.plotEngine)
            return
        var target = window.lastPlotProtocol === 1 ? 1 : 0
        s.plotEngine.protocol = target
        if (window.sbSerial)
            window.sbSerial.c_plotProtocolCombo.currentIndex = target
        if (window.pgSerial)
            window.pgSerial.c_plotView.resetView()
    }

    // 在下拉列表悬停某个引擎项时，在列表右侧显示该引擎的说明（列表收起后提示自动消失）
    function showPlotHelp(index) {
        if (index < 0 || index > 2)
            return
        var sb = window.sbSerial
        if (!sb)
            return
        plotHelpPopup.protocolIndex = index
        var pp = sb.c_plotProtocolCombo.popup
        var px = pp.x + pp.width + 8
        if (px + plotHelpPopup.width > window.width - 8)
            px = Math.max(8, pp.x - plotHelpPopup.width - 8)
        plotHelpPopup.x = px
        plotHelpPopup.y = Math.max(8, pp.y)
        if (!plotHelpPopup.visible)
            plotHelpPopup.open()
        plotHelpPopup.y = Math.max(8, Math.min(plotHelpPopup.y, window.height - plotHelpPopup.height - 8))
    }

    // ===== 日志高亮规则编辑 =====
    function syncHighlightRules() {
        var src = (window.cur && window.cur.logModel) ? window.cur.logModel.highlightRules : []
        var out = []
        for (var i = 0; i < src.length; i++)
            out.push({ text: String(src[i].text || ""), color: String(src[i].color || "#FBBF24") })
        window.logHighlights = out
    }

    function applyHighlightRules() {
        if (!window.cur || !window.cur.logModel)
            return
        var out = []
        for (var i = 0; i < window.logHighlights.length; i++) {
            var r = window.logHighlights[i]
            if (r && r.text && r.text.length > 0)
                out.push({ text: r.text, color: r.color || "#FBBF24" })
        }
        window.cur.logModel.highlightRules = out
    }

    function updateHighlightText(index, text) {
        if (index < 0 || index >= window.logHighlights.length)
            return
        if (window.logHighlights[index].text === text)
            return
        window.logHighlights[index].text = text
        window.applyHighlightRules()
    }

    function setHighlightColor(index, color) {
        if (index < 0 || index >= window.logHighlights.length)
            return
        var arr = window.logHighlights.slice()
        arr[index] = { text: arr[index].text, color: color }
        window.logHighlights = arr
        window.applyHighlightRules()
    }

    function addHighlightRule() {
        var palette = ["#F87171", "#FBBF24", "#34D399", "#60A5FA", "#C084FC"]
        var arr = window.logHighlights.slice()
        arr.push({ text: "", color: palette[arr.length % palette.length] })
        window.logHighlights = arr
    }

    function removeHighlightRule(index) {
        if (index < 0 || index >= window.logHighlights.length)
            return
        var arr = window.logHighlights.slice()
        arr.splice(index, 1)
        window.logHighlights = arr
        window.applyHighlightRules()
    }

    // 解析组帧输入的数字（十进制或 0x 十六进制）
    function frameNumber(text) {
        var t = String(text).trim()
        if (t === "")
            return NaN
        return /^0x/i.test(t) ? parseInt(t, 16) : parseInt(t, 10)
    }

    function urlToLocalPath(url) {
        var s = String(url)
        if (s.indexOf("file:///") === 0) s = s.substring(8)
        else if (s.indexOf("file://") === 0) s = s.substring(7)
        return decodeURIComponent(s)
    }

    // 按当前协议格式与输入框内容生成帧预览
    function refreshFramePreview() {
        var s = window.cur
        if (!s || !s.protocolParser) {
            window.framePreview = ""
            window.frameWireHex = ""
            window.framePreviewOk = false
            return
        }
        var pg = window.pgProtocol
        if (!pg)
            return // 协议页尚未加载：onLoaded 时会再刷新
        var p = s.protocolParser
        if (p.format === 3) {
            window.framePreview = ""
            window.frameWireHex = ""
            window.framePreviewOk = false
            return
        }
        var res
        if (p.format === 0) {
            res = p.buildCustomFrame(pg.c_framePayloadInput.text)
        } else {
            var funcs = [3, 4, 6, 16]
            var fc = funcs[Math.max(0, Math.min(3, pg.c_frameFuncCombo.currentIndex))]
            res = p.buildModbusFrame(window.frameNumber(pg.c_frameSlaveInput.text),
                                     fc,
                                     window.frameNumber(pg.c_frameStartInput.text),
                                     window.frameNumber(pg.c_frameQtyInput.text),
                                     pg.c_frameValuesInput.text)
        }
        window.framePreviewOk = !!res && res.ok === true
        window.frameWireHex = window.framePreviewOk ? res.wireHex : ""
        window.framePreview = window.framePreviewOk ? res.preview : (res && res.error ? res.error : "")
    }

    function toggleMaximize() {
        window.visibility = (window.visibility === Window.Maximized ? Window.Windowed : Window.Maximized)
    }

    function openThemePopup() {
        var p = themeButton.mapToItem(window.contentItem, 0, themeButton.height + 6)
        themePopup.x = Math.max(8, Math.min(p.x, window.width - themePopup.width - 12))
        themePopup.y = p.y
        themePopup.open()
    }

    Connections {
        target: serialManager
        function onCurrentIndexChanged() { window.syncAll() }
        function onPortsChanged() { window.syncAll() }
    }

    Connections {
        target: window.cur && window.cur.protocolParser ? window.cur.protocolParser : null
        function onConfigChanged() { window.refreshFramePreview() }
    }

    Connections {
        target: window.cur && window.cur.plotEngine ? window.cur.plotEngine : null
        function onConfigChanged() { window.syncPlotProtocolCombo() }
    }

    // 协议引擎下拉列表项悬停：显示该项对应的说明卡片；离开项时稍作延迟以平滑切换
    Connections {
        target: window.sbSerial ? window.sbSerial.c_plotProtocolCombo : null
        function onHoveredItemIndexChanged() {
            var combo = window.sbSerial ? window.sbSerial.c_plotProtocolCombo : null
            if (!combo)
                return
            var idx = combo.hoveredItemIndex
            if (idx >= 0) {
                plotHelpCloseTimer.stop()
                window.showPlotHelp(idx)
            } else {
                plotHelpCloseTimer.restart()
            }
        }
    }

    Connections {
        target: window.sbSerial ? window.sbSerial.c_plotProtocolCombo.popup : null
        function onVisibleChanged() {
            var combo = window.sbSerial ? window.sbSerial.c_plotProtocolCombo : null
            if (combo && !combo.popup.visible) {
                plotHelpCloseTimer.stop()
                plotHelpPopup.close()
                combo.hoveredItemIndex = -1
            }
        }
    }

    Timer {
        id: plotHelpCloseTimer
        interval: 80
        onTriggered: {
            var combo = window.sbSerial ? window.sbSerial.c_plotProtocolCombo : null
            if (!combo || !combo.popup.visible || combo.hoveredItemIndex < 0)
                plotHelpPopup.close()
        }
    }

    Component.onCompleted: {
        window.sidebarWidth = serialManager.sidebarWidth()
        window.sendAreaHeight = serialManager.sendAreaHeight()
        window.svTimelineHeight = serialManager.freertosTimelineHeight()
        window.svTasksHeight = serialManager.freertosTasksHeight()
        window.svEventsHeight = serialManager.freertosEventsHeight()
        window.logicDecodedWidth = logicManager.decodedWidth
        var ws = serialManager.windowState()
        var availW = Screen.desktopAvailableWidth
        var availH = Screen.desktopAvailableHeight
        if (ws.width >= 1180) window.width = Math.min(ws.width, availW)
        if (ws.height >= 720) window.height = Math.min(ws.height, availH)
        if (ws.x >= 0 && ws.y >= 0) {
            window.x = Math.min(ws.x, Math.max(0, availW - window.width))
            window.y = Math.min(ws.y, Math.max(0, availH - window.height))
        } else {
            window.x = Math.max(0, Math.round((availW - window.width) / 2))
            window.y = Math.max(0, Math.round((availH - window.height) / 2))
        }
        if (ws.maximized) window.visibility = Window.Maximized
        window.visible = true
        // 等外部参数（--tab 等）设置完 currentTab 后再实例化首屏页面
        Qt.callLater(function() { window.ensurePage(window.currentTab) })
    }

    onCurrentTabChanged: {
        window.ensurePage(currentTab)
        if (currentTab === "freertos" || currentTab === "rtt")
            Qt.callLater(function() { window.applyTabEnter() })
    }

    // 进入标签页后的页面内动作（页面刚由 Loader 实例化时延后一轮执行，确保 item 已就绪）
    function applyTabEnter() {
        if (currentTab === "freertos") {
            if (window.pgFreertos) {
                window.pgFreertos.c_timelineCanvas.requestPaint()
                if (freeRtosManager.autoScroll)
                    window.pgFreertos.c_svEventsList.positionViewAtEnd()
            }
        } else if (currentTab === "rtt" && rttManager.autoScroll) {
            if (window.pgRtt)
                window.pgRtt.c_rttList.positionViewAtEnd()
        }
    }

    onClosing: serialManager.saveWindowState(window.x, window.y, window.width, window.height, window.visibility === Window.Maximized)

    FileDialog {
        id: sendFileDialog
        title: "选择要发送的文件"
        fileMode: FileDialog.OpenFile
        onAccepted: if (window.cur) window.cur.sendFile(selectedFile)
    }

    FileDialog {
        id: saveLogDialog
        title: "保存接收数据"
        fileMode: FileDialog.SaveFile
        onAccepted: if (window.cur) window.cur.saveLog(selectedFile)
    }

    FileDialog {
        id: protocolScriptDialog
        title: "选择解码脚本"
        fileMode: FileDialog.OpenFile
        nameFilters: ["JavaScript 脚本 (*.js)", "所有文件 (*)"]
        onAccepted: {
            if (window.cur && window.cur.protocolParser)
                window.cur.protocolParser.loadScript(window.urlToLocalPath(selectedFile))
        }
    }

    FileDialog {
        id: plotExportDialog
        title: "导出绘图数据 CSV"
        fileMode: FileDialog.SaveFile
        nameFilters: ["CSV 文件 (*.csv)", "所有文件 (*)"]
        onAccepted: if (window.cur && window.cur.plotEngine) window.cur.plotEngine.exportCsv(selectedFile)
    }

    FileDialog {
        id: rttSaveDialog
        title: "保存 RTT 日志"
        fileMode: FileDialog.SaveFile
        nameFilters: ["日志文件 (*.log *.txt)", "所有文件 (*)"]
        onAccepted: rttManager.saveLog(selectedFile)
    }

    FileDialog {
        id: rttSessionSaveDialog
        title: "保存 RTT 会话"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "lbrtt"
        nameFilters: ["RTT 会话 (*.lbrtt)", "所有文件 (*)"]
        onAccepted: rttManager.saveSession(selectedFile)
    }

    FileDialog {
        id: rttSessionOpenDialog
        title: "打开 RTT 会话（离线）"
        fileMode: FileDialog.OpenFile
        nameFilters: ["RTT 会话 (*.lbrtt)", "所有文件 (*)"]
        onAccepted: rttManager.openSession(selectedFile)
    }

    FileDialog {
        id: svSessionSaveDialog
        title: "保存 SystemView 会话"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "lbsv"
        nameFilters: ["SystemView 会话 (*.lbsv)", "所有文件 (*)"]
        onAccepted: freeRtosManager.saveSession(selectedFile)
    }

    FileDialog {
        id: svSessionOpenDialog
        title: "打开 SystemView 会话（离线）"
        fileMode: FileDialog.OpenFile
        nameFilters: ["SystemView 会话 (*.lbsv)", "所有文件 (*)"]
        onAccepted: freeRtosManager.openSession(selectedFile)
    }

    FileDialog {
        id: xferSendDialog
        title: "选择要传输的文件"
        fileMode: FileDialog.OpenFile
        onAccepted: if (window.cur) window.cur.xmodemSend(selectedFile, transferProtoCombo.currentIndex)
    }

    FileDialog {
        id: xferSaveDialog
        title: "选择接收文件的保存位置"
        fileMode: FileDialog.SaveFile
        onAccepted: if (window.cur) window.cur.xmodemReceive(transferProtoCombo.currentIndex, selectedFile)
    }

    // XMODEM / YMODEM 文件传输面板
    Popup {
        id: transferPopup
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 460
        padding: 0
        modal: false
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            color: window.pal.bgCard
            border.color: window.pal.borderLight
            border.width: 1
            radius: 10
        }
        contentItem: ColumnLayout {
            spacing: 0

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 38
                color: "transparent"
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: window.pal.borderSoft }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 10
                    spacing: 8
                    Rectangle { width: 3; height: 12; radius: 1.5; color: window.pal.accent }
                    Text {
                        Layout.fillWidth: true
                        text: "文件传输 · XMODEM / YMODEM"
                        color: window.pal.textMain
                        font.family: "Microsoft YaHei UI"
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    Text {
                        text: "\uE711"
                        color: window.pal.textSub
                        font.family: "Segoe MDL2 Assets"
                        font.pixelSize: 10
                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -6
                            cursorShape: Qt.PointingHandCursor
                            onClicked: transferPopup.close()
                        }
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.topMargin: 12
                Layout.bottomMargin: 14
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        text: "协议"
                        color: window.pal.textMuted
                        font.family: "Microsoft YaHei UI"
                        font.pixelSize: 11
                    }
                    AppComboBox {
                        id: transferProtoCombo
                        Layout.fillWidth: true
                        Layout.preferredHeight: 32
                        model: ["XMODEM（128 字节块）", "YMODEM（1K 块 + 文件名/大小）"]
                        enabled: !(window.cur && window.cur.transferActive)
                    }
                }

                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: window.pal.textMuted
                    font.family: "Microsoft YaHei UI"
                    font.pixelSize: 10
                    lineHeight: 1.3
                    text: "发送：等待设备/引导程序先发起握手（发送 C 或 NAK）；接收：由本软件自动发起握手。传输期间串口日志暂停记录，可随时取消。"
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    AppButton {
                        label: "发送文件…"
                        variant: "primary"
                        fontSize: 12
                        Layout.fillWidth: true
                        enabled: window.cur && window.cur.isOpen && !window.cur.transferActive
                        onClicked: xferSendDialog.open()
                    }
                    AppButton {
                        label: "接收文件…"
                        variant: "ghost"
                        fontSize: 12
                        Layout.fillWidth: true
                        Layout.preferredHeight: 38
                        enabled: window.cur && window.cur.isOpen && !window.cur.transferActive
                        onClicked: xferSaveDialog.open()
                    }
                }

                Rectangle {
                    visible: window.cur && (window.cur.transferActive || window.cur.transferStatus !== "")
                    Layout.fillWidth: true
                    Layout.preferredHeight: 74
                    radius: 8
                    color: window.pal.bgLog
                    border.width: 1
                    border.color: window.pal.borderSoft

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        anchors.topMargin: 9
                        anchors.bottomMargin: 9
                        spacing: 6

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                text: window.cur ? window.cur.transferTitle : ""
                                color: window.pal.textMain
                                font.family: "Microsoft YaHei UI"
                                font.pixelSize: 11
                                elide: Text.ElideRight
                            }
                            Text {
                                visible: window.cur && window.cur.transferActive && window.cur.transferKnown
                                text: window.cur ? (Math.round(window.cur.transferProgress * 100) + "%") : ""
                                color: window.pal.accentText
                                font.family: "Consolas"
                                font.pixelSize: 11
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 6
                            radius: 3
                            color: window.pal.bgBar2
                            Rectangle {
                                height: parent.height
                                radius: 3
                                width: parent.width * Math.max(0, Math.min(1, window.cur ? window.cur.transferProgress : 0))
                                color: window.pal.accent
                                visible: width > 1
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                text: window.cur ? window.cur.transferStatus : ""
                                color: window.pal.textSub
                                font.family: "Microsoft YaHei UI"
                                font.pixelSize: 10
                                elide: Text.ElideRight
                            }
                            AppButton {
                                visible: window.cur && window.cur.transferActive
                                label: "取消"
                                fontSize: 10
                                implicitHeight: 24
                                onClicked: if (window.cur) window.cur.cancelTransfer()
                            }
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: svExportDialog
        title: "导出任务统计 CSV"
        fileMode: FileDialog.SaveFile
        nameFilters: ["CSV 文件 (*.csv)", "所有文件 (*)"]
        onAccepted: freeRtosManager.saveCsv(selectedFile)
    }

    Connections {
        target: rttManager
        function onConfigChanged() { window.syncRttConfig() }
    }

    Connections {
        target: freeRtosManager
        function onConfigChanged() { window.syncSvConfig() }
        function onDataUpdated() {
            var pg = window.pgFreertos
            if (!pg)
                return
            pg.c_timelineCanvas.requestPaint()
            if (freeRtosManager.autoScroll)
                pg.c_svEventsList.positionViewAtEnd()
        }
    }

    Connections {
        target: freeRtosManager.eventModel
        function onTrimmed(count) {
            var pg = window.pgFreertos
            if (!pg)
                return
            if (!freeRtosManager.autoScroll && pg.c_svEventsList.contentY > 0) {
                Qt.callLater(function() {
                    var p = window.pgFreertos
                    if (p)
                        p.c_svEventsList.contentY = Math.max(0, p.c_svEventsList.contentY - count * 28)
                })
            }
        }
    }

    FileDialog {
        id: logicExportDialog
        title: "导出解码数据 CSV"
        fileMode: FileDialog.SaveFile
        nameFilters: ["CSV 文件 (*.csv)", "所有文件 (*)"]
        onAccepted: logicManager.exportCsv(selectedFile)
    }

    Connections {
        target: logicManager
        function onConfigChanged() { window.syncLogicConfig() }
    }

    Connections {
        target: themeManager
        function onThemeChanged() {
            if (window.pgFreertos)
                window.pgFreertos.c_timelineCanvas.requestPaint()
        }
    }

    component SectionTitle: RowLayout {
        id: sectionRoot
        property string label: ""
        spacing: 8
        Layout.fillWidth: true
        Rectangle {
            Layout.preferredWidth: 3
            Layout.preferredHeight: 14
            radius: 1.5
            color: themeManager.colors.accent
            Layout.alignment: Qt.AlignVCenter
        }
        Text {
            text: sectionRoot.label
            color: themeManager.colors.textMain
            font.family: "Microsoft YaHei UI"
            font.pixelSize: 13
            font.weight: Font.DemiBold
            Layout.alignment: Qt.AlignVCenter
        }
        Item { Layout.fillWidth: true }
    }

    component FieldLabel: Text {
        color: themeManager.colors.textSub
        font.family: "Microsoft YaHei UI"
        font.pixelSize: 11
    }

    component Divider: Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        color: themeManager.colors.borderSoft
        Layout.topMargin: 10
        Layout.bottomMargin: 12
    }

    component ResizeArea: MouseArea {
        property int edges: 0
        hoverEnabled: true
        onPressed: window.startSystemResize(edges)
    }

    // 逻辑分析仪右键菜单里的按钮/开关芯片
    component LogicMenuButton: Rectangle {
        id: mb
        property string label: ""
        property bool active: false
        signal clicked()
        Layout.fillWidth: true
        Layout.preferredHeight: 28
        radius: 6
        color: active ? window.pal.accentSoft : (mbHover.hovered ? window.pal.ghostHoverBg : window.pal.bgInput)
        border.width: 1
        border.color: active ? window.pal.accentBorder : window.pal.borderMain
        HoverHandler { id: mbHover }
        Text {
            anchors.centerIn: parent
            leftPadding: 4
            rightPadding: 4
            text: mb.label
            color: mb.active ? window.pal.accentText : window.pal.textSub
            font.family: "Microsoft YaHei UI"
            font.pixelSize: 11
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: mb.clicked()
        }
    }

    component MainTab: Item {
        id: tabRoot
        property string label: ""
        property string tabId: ""
        readonly property bool active: window.currentTab === tabId
        Layout.preferredWidth: labelText.implicitWidth + 36
        Layout.fillHeight: true
        HoverHandler { id: tabHover }

        Text {
            id: labelText
            anchors.centerIn: parent
            text: tabRoot.label
            color: tabRoot.active ? window.pal.accent : (tabHover.hovered ? window.pal.textMain : window.pal.textSub)
            font.family: "Microsoft YaHei UI"
            font.pixelSize: 13
            font.weight: tabRoot.active ? Font.DemiBold : Font.Normal
        }
        Rectangle {
            visible: tabRoot.active
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            width: labelText.implicitWidth + 12
            height: 2
            radius: 1
            color: window.pal.accent
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: window.currentTab = tabRoot.tabId
        }
    }

    // ===== 圆角窗口外框 =====
    Rectangle {
        id: rootFrame
        readonly property real frameRadius: window.visibility === Window.Maximized ? 0 : 14
        anchors.fill: parent
        radius: frameRadius
        color: pal.bgApp
        clip: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // ===== 标题栏 =====
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 46
                color: pal.bgTitle
                topLeftRadius: rootFrame.frameRadius
                topRightRadius: rootFrame.frameRadius

                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 1
                    color: pal.borderSoft
                }

                MouseArea {
                    anchors.fill: parent
                    onPressed: window.startSystemMove()
                    onDoubleClicked: window.toggleMaximize()
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 8
                    spacing: 0

                    Image {
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        source: "qrc:/app.png"
                        sourceSize.width: 64
                        sourceSize.height: 64
                        smooth: true
                        fillMode: Image.PreserveAspectFit
                    }
                    Text {
                        text: "LBView"
                        color: pal.textMain
                        font.family: "Segoe UI"
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        Layout.leftMargin: 10
                    }
                    Rectangle {
                        width: 1
                        height: 14
                        color: pal.borderLight
                        Layout.leftMargin: 12
                        Layout.rightMargin: 12
                    }
                    Text {
                        text: "嵌入式调试助手"
                        color: pal.textSub
                        font.family: "Microsoft YaHei UI"
                        font.pixelSize: 12
                    }
                    Text {
                        text: "v" + appVersion
                        color: pal.textMuted
                        font.family: "Consolas"
                        font.pixelSize: 10
                        Layout.leftMargin: 8
                        Layout.alignment: Qt.AlignVCenter
                    }
                    Item { Layout.fillWidth: true }

                    Rectangle {
                        id: headerStatusPill
                        readonly property var st: window.headerState
                        readonly property real pillWidth: headerStatusRow.implicitWidth + 24
                        // 位于 RowLayout 中：用 implicitWidth + Layout.preferredWidth 交给布局分配宽度，
                        // 直接绑定 width 会被布局覆盖并导致与右侧按钮重叠
                        implicitWidth: pillWidth
                        implicitHeight: 26
                        Layout.preferredWidth: pillWidth
                        Layout.preferredHeight: 26
                        Layout.alignment: Qt.AlignVCenter
                        radius: 13
                        color: st.on ? pal.greenSoftBg : (st.busy ? pal.bgCard : pal.redSoftBg)
                        border.width: 1
                        border.color: st.on ? pal.greenSoftBorder : (st.busy ? pal.borderMain : pal.redSoftBorder)
                        Row {
                            id: headerStatusRow
                            anchors.centerIn: parent
                            spacing: 6
                            Rectangle {
                                width: 7
                                height: 7
                                radius: 3.5
                                anchors.verticalCenter: parent.verticalCenter
                                color: headerStatusPill.st.on ? pal.green : (headerStatusPill.st.busy ? pal.amber : pal.red)
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: headerStatusPill.st.text
                                color: headerStatusPill.st.on ? pal.greenSoftText : (headerStatusPill.st.busy ? pal.amber : pal.redSoftText)
                                font.family: "Microsoft YaHei UI"
                                font.pixelSize: 12
                            }
                        }
                    }
                    AppButton {
                        id: themeButton
                        variant: "icon"
                        glyph: "\uE706"
                        Layout.leftMargin: 2
                        onClicked: window.openThemePopup()
                    }
                    Rectangle {
                        width: 1
                        height: 18
                        color: pal.borderMain
                        Layout.leftMargin: 8
                        Layout.rightMargin: 8
                    }
                    AppButton {
                        variant: "win"
                        glyph: "\uE921"
                        onClicked: window.visibility = Window.Minimized
                    }
                    AppButton {
                        variant: "win"
                        glyph: window.visibility === Window.Maximized ? "\uE923" : "\uE922"
                        onClicked: window.toggleMaximize()
                    }
                    AppButton {
                        variant: "win"
                        glyph: "\uE8BB"
                        objectName: "closeBtn"
                        onClicked: Qt.quit()
                    }
                }
            }

            // ===== 主体 =====
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // ===== 左侧配置栏 =====
                Rectangle {
                    Layout.preferredWidth: window.sidebarWidth
                    Layout.fillHeight: true
                    color: pal.bgPanel

                    // 串口配置面板
                    Loader {
                        id: sbSerialLoader
                        anchors.fill: parent
                        visible: window.currentTab === "serial"
                        active: window.serialLoaded
                        sourceComponent: Component {
                            ScrollView {
                                property alias c_plotProtocolCombo: plotProtocolCombo
                                property alias c_portCombo: portCombo
                                property alias c_baudCombo: baudCombo
                                property alias c_dataBitsCombo: dataBitsCombo
                                property alias c_stopBitsCombo: stopBitsCombo
                                property alias c_parityCombo: parityCombo
                                property alias c_flowCombo: flowCombo
                                property alias c_encodingCombo: encodingCombo
                                property alias c_hexDisplayCheck: hexDisplayCheck
                                property alias c_timestampCheck: timestampCheck
                                property alias c_autoScrollCheck: autoScrollCheck
                                property alias c_timedIntervalInput: timedIntervalInput
                                id: leftScroll
                                anchors.fill: parent
                                visible: window.currentTab === "serial"
                                clip: true
                                contentWidth: availableWidth
                                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                                ScrollBar.vertical: ScrollBar {
                                    policy: ScrollBar.AsNeeded
                                    contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                }

                                ColumnLayout {
                                    width: leftScroll.availableWidth - 32
                                    x: 16
                                    y: 14
                                    spacing: 0

                                    SectionTitle { label: "数据引擎"; Layout.bottomMargin: 10 }
                                    RowLayout {
                                        id: engineSelectRow
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 10
                                        spacing: 8

                                        FieldLabel { text: "协议引擎"; Layout.preferredWidth: 56 }
                                        AppComboBox {
                                            id: plotProtocolCombo
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            model: ["FireWater（文本 CSV）", "JustFloat（二进制浮点）", "RawData（串口助手）"]
                                            currentIndex: 2
                                            onActivated: (index) => window.selectPlotEngine(index)
                                        }
                                    }
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 1
                                        Layout.bottomMargin: 12
                                        color: pal.borderSoft
                                    }

                                    SectionTitle { label: "串口配置"; Layout.bottomMargin: 10 }

                                    FieldLabel { text: "串口"; Layout.bottomMargin: 5 }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        spacing: 6
                                        Item {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            AppComboBox {
                                                id: portCombo
                                                anchors.fill: parent
                                                model: serialManager.ports
                                                textRole: "displayName"
                                                enabled: window.cur ? !window.cur.isOpen : false
                                                onActivated: (index) => {
                                                    if (window.cur && index >= 0 && index < serialManager.ports.length)
                                                        window.cur.portName = serialManager.ports[index].name
                                                }
                                            }
                                            Text {
                                                visible: serialManager.ports.length === 0
                                                anchors.left: parent.left
                                                anchors.leftMargin: 12
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "未检测到串口"
                                                color: pal.textMuted
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 12
                                            }
                                        }
                                        AppButton {
                                            variant: "icon"
                                            glyph: "\uE72C"
                                            implicitWidth: 34
                                            implicitHeight: 34
                                            enabled: window.cur ? !window.cur.isOpen : false
                                            onClicked: serialManager.refreshPorts()
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        spacing: 10
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "波特率"; Layout.bottomMargin: 5 }
                                            AppComboBox {
                                                id: baudCombo
                                                Layout.fillWidth: true
                                                model: ["9600", "19200", "38400", "57600", "115200", "230400", "460800", "921600"]
                                                enabled: window.cur ? !window.cur.isOpen : false
                                                onActivated: (index) => {
                                                    if (window.cur) window.cur.baudRate = window.baudRates[index]
                                                }
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "数据位"; Layout.bottomMargin: 5 }
                                            AppComboBox {
                                                id: dataBitsCombo
                                                Layout.fillWidth: true
                                                model: ["5", "6", "7", "8"]
                                                enabled: window.cur ? !window.cur.isOpen : false
                                                onActivated: (index) => {
                                                    if (window.cur) window.cur.dataBits = window.dataBitsList[index]
                                                }
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        spacing: 10
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "停止位"; Layout.bottomMargin: 5 }
                                            AppComboBox {
                                                id: stopBitsCombo
                                                Layout.fillWidth: true
                                                model: ["1", "1.5", "2"]
                                                enabled: window.cur ? !window.cur.isOpen : false
                                                onActivated: (index) => {
                                                    if (window.cur) window.cur.stopBits = index
                                                }
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "校验位"; Layout.bottomMargin: 5 }
                                            AppComboBox {
                                                id: parityCombo
                                                Layout.fillWidth: true
                                                model: ["None", "Even", "Odd"]
                                                enabled: window.cur ? !window.cur.isOpen : false
                                                onActivated: (index) => {
                                                    if (window.cur) window.cur.parity = index
                                                }
                                            }
                                        }
                                    }

                                    FieldLabel { text: "流控"; Layout.bottomMargin: 5 }
                                    AppComboBox {
                                        id: flowCombo
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 12
                                        model: ["None", "Hardware (RTS/CTS)"]
                                        enabled: window.cur ? !window.cur.isOpen : false
                                        onActivated: (index) => {
                                            if (window.cur) window.cur.flowControl = index
                                        }
                                    }

                                    AppButton {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 38
                                        variant: window.cur && window.cur.isOpen ? "danger" : "success"
                                        label: window.cur && window.cur.isOpen ? "关闭串口" : "打开串口"
                                        fontSize: 13
                                        onClicked: {
                                            if (!window.cur) return
                                            if (window.cur.isOpen) window.cur.closePort()
                                            else window.cur.openPort()
                                        }
                                    }

                                    // 状态卡片
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.topMargin: 10
                                        Layout.preferredHeight: 80
                                        radius: 9
                                        color: pal.bgCard2
                                        border.width: 1
                                        border.color: pal.borderMain

                                        ColumnLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 11
                                            anchors.rightMargin: 11
                                            anchors.topMargin: 8
                                            anchors.bottomMargin: 8
                                            spacing: 0

                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 7
                                                Rectangle {
                                                    width: 8
                                                    height: 8
                                                    radius: 4
                                                    color: window.cur && window.cur.isOpen ? pal.green : pal.red
                                                }
                                                Text {
                                                    text: window.cur && window.cur.isOpen ? "已连接" : "未连接"
                                                    color: window.cur && window.cur.isOpen ? pal.greenSoftText : pal.redSoftText
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 12
                                                    font.weight: Font.DemiBold
                                                }
                                                Item { Layout.fillWidth: true }
                                                Text {
                                                    text: window.cur && window.cur.portName ? window.cur.portName : "—"
                                                    color: pal.textSub
                                                    font.family: "Consolas"
                                                    font.pixelSize: 11
                                                }
                                            }
                                            Text {
                                                Layout.topMargin: 6
                                                Layout.fillWidth: true
                                                text: window.cur
                                                      ? (window.cur.portName ? window.cur.portName + " · " : "") + window.cur.configSummary + " · " + (window.cur.encoding === 1 ? "GBK" : "UTF-8")
                                                      : "未选择设备"
                                                color: pal.textMuted
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                                elide: Text.ElideRight
                                            }
                                            RowLayout {
                                                Layout.topMargin: 6
                                                Layout.fillWidth: true
                                                Text {
                                                    text: "RX " + (window.cur ? window.cur.rxRateText : "0 B/s")
                                                    color: pal.rxText
                                                    font.family: "Consolas"
                                                    font.pixelSize: 11
                                                }
                                                Item { Layout.fillWidth: true }
                                                Text {
                                                    text: "TX " + (window.cur ? window.cur.txRateText : "0 B/s")
                                                    color: pal.txText
                                                    font.family: "Consolas"
                                                    font.pixelSize: 11
                                                }
                                            }
                                        }
                                    }

                                    Divider {}

                                    SectionTitle { label: "显示选项"; Layout.bottomMargin: 8 }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 12
                                        AppCheckBox {
                                            id: hexDisplayCheck
                                            text: "HEX 显示"
                                            onToggled: if (window.cur) window.cur.hexDisplay = checked
                                        }
                                        AppCheckBox {
                                            id: timestampCheck
                                            text: "时间戳"
                                            onToggled: if (window.cur) window.cur.showTimestamp = checked
                                        }
                                        AppCheckBox {
                                            id: autoScrollCheck
                                            text: "自动滚动"
                                            onToggled: if (window.cur) window.cur.autoScroll = checked
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.topMargin: 8
                                        spacing: 10
                                        FieldLabel { text: "编码" }
                                        Item { Layout.fillWidth: true }
                                        AppComboBox {
                                            id: encodingCombo
                                            Layout.preferredWidth: 140
                                            Layout.preferredHeight: 32
                                            model: ["UTF-8", "GB2312 / GBK"]
                                            onActivated: (index) => {
                                                if (window.cur) window.cur.encoding = index
                                            }
                                        }
                                    }

                                    Divider {}

                                    SectionTitle { label: "定时发送"; Layout.bottomMargin: 8 }

                                    FieldLabel { text: "间隔 (ms)"; Layout.bottomMargin: 5 }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 12
                                        spacing: 8
                                        AppTextField {
                                            id: timedIntervalInput
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            onEditingFinished: {
                                                if (window.cur) window.cur.timedInterval = parseInt(text) || 1000
                                            }
                                        }
                                        AppButton {
                                            variant: "softGreen"
                                            label: "启动"
                                            implicitWidth: 62
                                            implicitHeight: 34
                                            enabled: window.cur ? (window.cur.isOpen && !window.cur.timedActive) : false
                                            onClicked: if (window.cur && window.pgSerial) window.cur.startTimedSend(window.pgSerial.c_txInput.text)
                                        }
                                        AppButton {
                                            label: "停止"
                                            implicitWidth: 62
                                            implicitHeight: 34
                                            enabled: window.cur ? window.cur.timedActive : false
                                            onClicked: if (window.cur) window.cur.stopTimedSend()
                                        }
                                    }

                                    Divider { Layout.topMargin: 0 }

                                    SectionTitle { label: "预设指令"; Layout.bottomMargin: 8 }

                                    Repeater {
                                        model: serialManager.presets
                                        delegate: Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 30
                                            Layout.bottomMargin: 5
                                            radius: 8
                                            color: window.pal.bgCard2
                                            border.width: 1
                                            border.color: window.pal.borderMain

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 10
                                                anchors.rightMargin: 8
                                                spacing: 0
                                                Text {
                                                    text: modelData.name
                                                    color: window.pal.accentText
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 12
                                                    font.weight: Font.DemiBold
                                                    Layout.preferredWidth: 62
                                                }
                                                Text {
                                                    text: modelData.value
                                                    color: window.pal.textSub
                                                    font.family: "Consolas"
                                                    font.pixelSize: 11
                                                    Layout.fillWidth: true
                                                    elide: Text.ElideRight
                                                }
                                                Text {
                                                    text: "\uE768"
                                                    color: window.pal.green
                                                    font.family: "Segoe MDL2 Assets"
                                                    font.pixelSize: 10
                                                    Layout.rightMargin: 12
                                                    MouseArea {
                                                        anchors.fill: parent
                                                        anchors.margins: -5
                                                        onClicked: serialManager.sendPreset(index)
                                                    }
                                                }
                                                Text {
                                                    text: "\uE74D"
                                                    color: window.pal.textMuted
                                                    font.family: "Segoe MDL2 Assets"
                                                    font.pixelSize: 10
                                                    MouseArea {
                                                        anchors.fill: parent
                                                        anchors.margins: -5
                                                        onClicked: serialManager.removePreset(index)
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.topMargin: 2
                                        Layout.bottomMargin: 16
                                        spacing: 6
                                        AppTextField {
                                            id: presetNameInput
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            placeholderText: "名称"
                                            font.pixelSize: 12
                                        }
                                        AppTextField {
                                            id: presetValueInput
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            placeholderText: "指令"
                                            font.pixelSize: 12
                                        }
                                        AppButton {
                                            variant: "primary"
                                            label: "+"
                                            implicitWidth: 34
                                            implicitHeight: 34
                                            fontSize: 16
                                            onClicked: {
                                                serialManager.addPreset(presetNameInput.text, presetValueInput.text)
                                                presetNameInput.text = ""
                                                presetValueInput.text = ""
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        onLoaded: Qt.callLater(function() { window.syncAll() })
                    }

                    // 协议解析配置面板
                    Loader {
                        id: sbProtocolLoader
                        anchors.fill: parent
                        visible: window.currentTab === "protocol"
                        active: window.protocolLoaded
                        sourceComponent: Component {
                            ScrollView {
                                property alias c_protocolFormatCombo: protocolFormatCombo
                                property alias c_headerInput: headerInput
                                property alias c_tailInput: tailInput
                                property alias c_lengthPosInput: lengthPosInput
                                property alias c_lengthBytesInput: lengthBytesInput
                                property alias c_crcCombo: crcCombo
                                property alias c_protocolScriptInput: protocolScriptInput
                                id: protocolScroll
                                anchors.fill: parent
                                visible: window.currentTab === "protocol"
                                clip: true
                                contentWidth: availableWidth
                                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                                ScrollBar.vertical: ScrollBar {
                                    policy: ScrollBar.AsNeeded
                                    contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                }

                                ColumnLayout {
                                    width: protocolScroll.availableWidth - 32
                                    x: 16
                                    y: 14
                                    spacing: 0

                                    SectionTitle { label: "协议配置"; Layout.bottomMargin: 10 }

                                    FieldLabel { text: "帧格式"; Layout.bottomMargin: 5 }
                                    AppComboBox {
                                        id: protocolFormatCombo
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 10
                                        model: ["自定义帧", "Modbus RTU", "Modbus ASCII", "自定义脚本"]
                                        onActivated: (index) => {
                                            if (window.cur && window.cur.protocolParser)
                                                window.cur.protocolParser.format = index
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 0
                                        visible: window.cur && window.cur.protocolParser ? window.cur.protocolParser.format === 3 : false

                                        FieldLabel { text: "脚本文件 (.js)"; Layout.bottomMargin: 5 }
                                        RowLayout {
                                            Layout.fillWidth: true
                                            Layout.bottomMargin: 8
                                            spacing: 6
                                            AppTextField {
                                                id: protocolScriptInput
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 34
                                                font.family: "Consolas"
                                                font.pixelSize: 11
                                                placeholderText: "选择或输入 .js 脚本路径..."
                                                text: window.cur && window.cur.protocolParser ? window.cur.protocolParser.scriptPath : ""
                                                onEditingFinished: {
                                                    if (window.cur && window.cur.protocolParser && window.cur.protocolParser.scriptPath !== text)
                                                        window.cur.protocolParser.loadScript(text)
                                                }
                                                onAccepted: {
                                                    if (window.cur && window.cur.protocolParser)
                                                        window.cur.protocolParser.loadScript(text)
                                                }
                                            }
                                            AppButton {
                                                label: "选择…"
                                                implicitWidth: 74
                                                onClicked: protocolScriptDialog.open()
                                            }
                                        }
                                        RowLayout {
                                            Layout.fillWidth: true
                                            Layout.bottomMargin: 8
                                            spacing: 8
                                            AppButton {
                                                label: "重新加载"
                                                implicitWidth: 86
                                                onClicked: {
                                                    if (window.cur && window.cur.protocolParser)
                                                        window.cur.protocolParser.reloadScript()
                                                }
                                            }
                                            Text {
                                                id: protocolScriptStatusText
                                                Layout.fillWidth: true
                                                wrapMode: Text.Wrap
                                                text: window.cur && window.cur.protocolParser ? window.cur.protocolParser.scriptStatus : ""
                                                color: text.indexOf("已加载") === 0 ? pal.green
                                                     : (text.indexOf("未选择") === 0 ? pal.textMuted : pal.red)
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                                lineHeight: 1.3
                                            }
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 0
                                        visible: window.cur && window.cur.protocolParser ? window.cur.protocolParser.format === 0 : true

                                        FieldLabel { text: "帧头 (HEX)"; Layout.bottomMargin: 5 }
                                        AppTextField {
                                            id: headerInput
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            Layout.bottomMargin: 8
                                            font.family: "Consolas"
                                            onEditingFinished: {
                                                if (window.cur && window.cur.protocolParser)
                                                    window.cur.protocolParser.headerHex = text
                                            }
                                        }

                                        FieldLabel { text: "帧尾 (HEX)"; Layout.bottomMargin: 5 }
                                        AppTextField {
                                            id: tailInput
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            Layout.bottomMargin: 8
                                            font.family: "Consolas"
                                            onEditingFinished: {
                                                if (window.cur && window.cur.protocolParser)
                                                    window.cur.protocolParser.tailHex = text
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            Layout.bottomMargin: 8
                                            spacing: 10
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 0
                                                FieldLabel { text: "长度位置"; Layout.bottomMargin: 5 }
                                                AppTextField {
                                                    id: lengthPosInput
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 34
                                                    validator: IntValidator { bottom: 0; top: 64 }
                                                    onEditingFinished: {
                                                        if (window.cur && window.cur.protocolParser)
                                                            window.cur.protocolParser.lengthPos = parseInt(text) || 0
                                                    }
                                                }
                                            }
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 0
                                                FieldLabel { text: "长度字节数"; Layout.bottomMargin: 5 }
                                                AppTextField {
                                                    id: lengthBytesInput
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 34
                                                    validator: IntValidator { bottom: 1; top: 4 }
                                                    onEditingFinished: {
                                                        if (window.cur && window.cur.protocolParser)
                                                            window.cur.protocolParser.lengthBytes = parseInt(text) || 1
                                                    }
                                                }
                                            }
                                        }

                                        FieldLabel { text: "CRC 校验"; Layout.bottomMargin: 5 }
                                        AppComboBox {
                                            id: crcCombo
                                            Layout.fillWidth: true
                                            Layout.bottomMargin: 10
                                            model: ["None", "CRC-8", "CRC-16", "CRC-32"]
                                            onActivated: (index) => {
                                                if (window.cur && window.cur.protocolParser)
                                                    window.cur.protocolParser.crcType = index
                                            }
                                        }
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 10
                                        wrapMode: Text.Wrap
                                        color: pal.textMuted
                                        font.family: "Microsoft YaHei UI"
                                        font.pixelSize: 11
                                        lineHeight: 1.35
                                        text: {
                                            var f = window.cur && window.cur.protocolParser ? window.cur.protocolParser.format : 0
                                            if (f === 0)
                                                return "长度字段表示数据区字节数，偏移从帧头起算；CRC 覆盖帧头到数据区末尾，CRC-16/32 按小端存放。"
                                            if (f === 1)
                                                return "Modbus RTU：按空闲间隔分帧，自动校验 CRC-16（小端）。"
                                            if (f === 2)
                                                return "Modbus ASCII：以 ':' 开头、CRLF 结尾，自动校验 LRC。"
                                            return "自定义脚本需定义 function decode(bytes)（bytes 为 0–255 数组），返回帧对象或数组：{ summary, rawHex?, ok?, fields:[{ label, value, tone }] }；可选 init() 与 flush()。助手对象 lb 提供 hex / bytes / crc8 / crc16 / crc32 / lrc / u16be / u16le / u32be / u32le。示例见 examples/protocol/sensor_line.js。"
                                        }
                                    }

                                    AppButton {
                                        Layout.fillWidth: true
                                        variant: "primary"
                                        label: "应用配置"
                                        fontSize: 12
                                        onClicked: {
                                            if (window.cur && window.cur.protocolParser)
                                                window.cur.protocolParser.clearBuffer()
                                        }
                                    }
                                }
                            }
                        }
                        onLoaded: Qt.callLater(function() { window.syncAll() })
                    }

                    // RTT 配置面板
                    Loader {
                        id: sbRttLoader
                        anchors.fill: parent
                        visible: window.currentTab === "rtt"
                        active: window.rttLoaded
                        sourceComponent: Component {
                            ScrollView {
                                property alias c_rttChipCombo: rttChipCombo
                                property alias c_rttDeviceInput: rttDeviceInput
                                property alias c_rttInterfaceCombo: rttInterfaceCombo
                                property alias c_rttSpeedInput: rttSpeedInput
                                property alias c_rttEncodingCombo: rttEncodingCombo
                                property alias c_rttAutoCheck: rttAutoCheck
                                property alias c_rttTimestampCheck: rttTimestampCheck
                                property alias c_rttAutoScrollCheck: rttAutoScrollCheck
                                property alias c_rttSearchStartInput: rttSearchStartInput
                                property alias c_rttSearchSizeInput: rttSearchSizeInput
                                property alias c_rttDllInput: rttDllInput
                                id: rttScroll
                                anchors.fill: parent
                                visible: window.currentTab === "rtt"
                                clip: true
                                contentWidth: availableWidth
                                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                                ScrollBar.vertical: ScrollBar {
                                    policy: ScrollBar.AsNeeded
                                    contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                }

                                ColumnLayout {
                                    width: rttScroll.availableWidth - 32
                                    x: 16
                                    y: 14
                                    spacing: 0

                                    SectionTitle { label: "RTT 配置"; Layout.bottomMargin: 10 }

                                    FieldLabel { text: "目标芯片"; Layout.bottomMargin: 5 }
                                    AppComboBox {
                                        id: rttChipCombo
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 34
                                        Layout.bottomMargin: 8
                                        model: rttManager.chips
                                        textRole: "name"
                                        enabled: !rttManager.connected && !rttManager.connecting
                                        onActivated: (index) => { rttManager.selectChip(index) }
                                    }

                                    FieldLabel { text: "J-Link 型号"; Layout.bottomMargin: 5 }
                                    AppTextField {
                                        id: rttDeviceInput
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        text: rttManager.device
                                        placeholderText: "STM32F103C8"
                                        enabled: !rttManager.connected && !rttManager.connecting
                                        onEditingFinished: rttManager.device = text
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        spacing: 10
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "调试接口"; Layout.bottomMargin: 5 }
                                            AppComboBox {
                                                id: rttInterfaceCombo
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 34
                                                model: ["SWD", "JTAG"]
                                                enabled: !rttManager.connected && !rttManager.connecting
                                                onActivated: (index) => { rttManager.interfaceName = index === 0 ? "swd" : "jtag" }
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "速度 (kHz)"; Layout.bottomMargin: 5 }
                                            AppTextField {
                                                id: rttSpeedInput
                                                Layout.fillWidth: true
                                                text: String(rttManager.speed)
                                                enabled: !rttManager.connected && !rttManager.connecting
                                                onEditingFinished: rttManager.speed = parseInt(text) || 4000
                                            }
                                        }
                                    }

                                    FieldLabel { text: "RTT 通道"; Layout.bottomMargin: 4 }
                                    AppCheckBox {
                                        id: rttAutoCheck
                                        text: "自动检测活跃通道"
                                        enabled: !rttManager.connected && !rttManager.connecting
                                        onToggled: rttManager.autoDetect = checked
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        Layout.topMargin: 6
                                        Layout.bottomMargin: 8
                                        spacing: 4
                                        Repeater {
                                            model: [0, 1, 2, 3, 4, 5, 6, 7]
                                            delegate: Rectangle {
                                                width: 26
                                                height: 26
                                                radius: 6
                                                readonly property bool sel: rttManager.selectedChannels.indexOf(modelData) >= 0
                                                readonly property bool active: sel && !rttManager.autoDetect
                                                color: active ? pal.accentSoft : pal.bgInput
                                                border.width: 1
                                                border.color: active ? pal.accentBorder : pal.borderMain
                                                opacity: rttManager.autoDetect || rttManager.connected ? 0.45 : 1
                                                Text {
                                                    anchors.centerIn: parent
                                                    text: modelData
                                                    color: active ? pal.accentText : pal.textSub
                                                    font.family: "Consolas"
                                                    font.pixelSize: 12
                                                }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    enabled: !rttManager.autoDetect && !rttManager.connected && !rttManager.connecting
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: rttManager.toggleChannel(modelData)
                                                }
                                            }
                                        }
                                    }

                                    FieldLabel { text: "编码"; Layout.bottomMargin: 5 }
                                    AppComboBox {
                                        id: rttEncodingCombo
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 34
                                        Layout.bottomMargin: 8
                                        model: ["UTF-8", "GB2312 / GBK"]
                                        onActivated: (index) => { rttManager.encoding = index }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        spacing: 10
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "搜索起始地址"; Layout.bottomMargin: 5 }
                                            AppTextField {
                                                id: rttSearchStartInput
                                                Layout.fillWidth: true
                                                text: rttManager.searchStart
                                                placeholderText: "自动"
                                                onEditingFinished: rttManager.searchStart = text
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "搜索大小"; Layout.bottomMargin: 5 }
                                            AppTextField {
                                                id: rttSearchSizeInput
                                                Layout.fillWidth: true
                                                text: rttManager.searchSize
                                                placeholderText: "自动"
                                                onEditingFinished: rttManager.searchSize = text
                                            }
                                        }
                                    }

                                    FieldLabel { text: "J-Link DLL (64 位)"; Layout.bottomMargin: 5 }
                                    AppTextField {
                                        id: rttDllInput
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        text: rttManager.dllPath
                                        placeholderText: "JLink_x64.dll 完整路径"
                                        enabled: !rttManager.connected && !rttManager.connecting
                                        onEditingFinished: rttManager.dllPath = text
                                    }

                                    AppButton {
                                        Layout.fillWidth: true
                                        variant: rttManager.connected ? "danger" : "primary"
                                        label: rttManager.connected ? "断开 RTT" : (rttManager.connecting ? "正在连接..." : "连接 RTT")
                                        fontSize: 13
                                        enabled: !rttManager.connecting
                                        onClicked: rttManager.toggle()
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.topMargin: 10
                                        spacing: 7
                                        Rectangle {
                                            width: 7
                                            height: 7
                                            radius: 3.5
                                            color: rttManager.connected ? pal.green : (rttManager.connecting ? pal.amber : pal.red)
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: rttManager.statusText
                                            color: pal.textSub
                                            font.family: "Microsoft YaHei UI"
                                            font.pixelSize: 11
                                            wrapMode: Text.Wrap
                                        }
                                    }

                                    Divider { }

                                    SectionTitle { label: "显示选项"; Layout.bottomMargin: 8 }
                                    AppCheckBox {
                                        id: rttTimestampCheck
                                        text: "时间戳"
                                        Layout.bottomMargin: 4
                                        onToggled: rttManager.showTimestamp = checked
                                    }
                                    AppCheckBox {
                                        id: rttAutoScrollCheck
                                        text: "自动滚动"
                                        onToggled: rttManager.autoScroll = checked
                                    }
                                }
                            }
                        }
                        onLoaded: Qt.callLater(function() { window.syncRttConfig() })
                    }

                    // FreeRTOS 配置面板
                    Loader {
                        id: sbFreertosLoader
                        anchors.fill: parent
                        visible: window.currentTab === "freertos"
                        active: window.freertosLoaded
                        sourceComponent: Component {
                            ScrollView {
                                property alias c_svChipCombo: svChipCombo
                                property alias c_svDeviceInput: svDeviceInput
                                property alias c_svInterfaceCombo: svInterfaceCombo
                                property alias c_svSpeedInput: svSpeedInput
                                property alias c_svCpuFreqInput: svCpuFreqInput
                                property alias c_svChannelInput: svChannelInput
                                property alias c_svSearchStartInput: svSearchStartInput
                                property alias c_svSearchSizeInput: svSearchSizeInput
                                property alias c_svDllInput: svDllInput
                                property alias c_svAutoScrollCheck: svAutoScrollCheck
                                property alias c_svFollowCheck: svFollowCheck
                                id: freertosScroll
                                anchors.fill: parent
                                visible: window.currentTab === "freertos"
                                clip: true
                                contentWidth: availableWidth
                                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                                ScrollBar.vertical: ScrollBar {
                                    policy: ScrollBar.AsNeeded
                                    contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                }

                                ColumnLayout {
                                    width: freertosScroll.availableWidth - 32
                                    x: 16
                                    y: 14
                                    spacing: 0

                                    SectionTitle { label: "FreeRTOS 调试"; Layout.bottomMargin: 10 }

                                    FieldLabel { text: "目标芯片"; Layout.bottomMargin: 5 }
                                    AppComboBox {
                                        id: svChipCombo
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 34
                                        Layout.bottomMargin: 8
                                        model: freeRtosManager.chips
                                        textRole: "name"
                                        enabled: !freeRtosManager.connected && !freeRtosManager.connecting
                                        onActivated: (index) => { freeRtosManager.selectChip(index) }
                                    }

                                    FieldLabel { text: "J-Link 型号"; Layout.bottomMargin: 5 }
                                    AppTextField {
                                        id: svDeviceInput
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        text: freeRtosManager.device
                                        placeholderText: "STM32F103C8"
                                        enabled: !freeRtosManager.connected && !freeRtosManager.connecting
                                        onEditingFinished: freeRtosManager.device = text
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        spacing: 10
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "调试接口"; Layout.bottomMargin: 5 }
                                            AppComboBox {
                                                id: svInterfaceCombo
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 34
                                                model: ["SWD", "JTAG"]
                                                enabled: !freeRtosManager.connected && !freeRtosManager.connecting
                                                onActivated: (index) => { freeRtosManager.interfaceName = index === 0 ? "swd" : "jtag" }
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "速度 (kHz)"; Layout.bottomMargin: 5 }
                                            AppTextField {
                                                id: svSpeedInput
                                                Layout.fillWidth: true
                                                text: String(freeRtosManager.speed)
                                                enabled: !freeRtosManager.connected && !freeRtosManager.connecting
                                                onEditingFinished: freeRtosManager.speed = parseInt(text) || 4000
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        spacing: 10
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "CPU 频率 (Hz)"; Layout.bottomMargin: 5 }
                                            AppTextField {
                                                id: svCpuFreqInput
                                                Layout.fillWidth: true
                                                text: String(freeRtosManager.cpuFreq)
                                                enabled: !freeRtosManager.connected && !freeRtosManager.connecting
                                                onEditingFinished: freeRtosManager.cpuFreq = parseFloat(text) || 72000000
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.preferredWidth: 92
                                            spacing: 0
                                            FieldLabel { text: "RTT 通道"; Layout.bottomMargin: 5 }
                                            AppTextField {
                                                id: svChannelInput
                                                Layout.fillWidth: true
                                                text: String(freeRtosManager.svChannel)
                                                enabled: !freeRtosManager.connected && !freeRtosManager.connecting
                                                onEditingFinished: freeRtosManager.svChannel = parseInt(text) || 1
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        spacing: 10
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "RTT 搜索起始地址"; Layout.bottomMargin: 5 }
                                            AppTextField {
                                                id: svSearchStartInput
                                                Layout.fillWidth: true
                                                text: freeRtosManager.searchStart
                                                placeholderText: "0x20000000"
                                                onEditingFinished: freeRtosManager.searchStart = text
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            FieldLabel { text: "搜索大小"; Layout.bottomMargin: 5 }
                                            AppTextField {
                                                id: svSearchSizeInput
                                                Layout.fillWidth: true
                                                text: freeRtosManager.searchSize
                                                placeholderText: "0x5000"
                                                onEditingFinished: freeRtosManager.searchSize = text
                                            }
                                        }
                                    }

                                    FieldLabel { text: "J-Link DLL (64 位)"; Layout.bottomMargin: 5 }
                                    AppTextField {
                                        id: svDllInput
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        text: freeRtosManager.dllPath
                                        placeholderText: "JLink_x64.dll 完整路径"
                                        enabled: !freeRtosManager.connected && !freeRtosManager.connecting
                                        onEditingFinished: freeRtosManager.dllPath = text
                                    }

                                    AppButton {
                                        Layout.fillWidth: true
                                        variant: freeRtosManager.connected ? "danger" : "primary"
                                        label: freeRtosManager.connected ? "断开 J-Link" : (freeRtosManager.connecting ? "正在连接..." : "连接 J-Link")
                                        fontSize: 13
                                        enabled: !freeRtosManager.connecting
                                        onClicked: freeRtosManager.toggle()
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.topMargin: 10
                                        spacing: 7
                                        Rectangle {
                                            width: 7
                                            height: 7
                                            radius: 3.5
                                            color: freeRtosManager.connected ? pal.green : (freeRtosManager.connecting ? pal.amber : pal.red)
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: freeRtosManager.statusText
                                            color: pal.textSub
                                            font.family: "Microsoft YaHei UI"
                                            font.pixelSize: 11
                                            wrapMode: Text.Wrap
                                        }
                                    }

                                    Divider { }

                                    SectionTitle { label: "显示选项"; Layout.bottomMargin: 8 }
                                    AppCheckBox {
                                        id: svAutoScrollCheck
                                        text: "事件列表自动滚动"
                                        Layout.bottomMargin: 4
                                        onToggled: freeRtosManager.autoScroll = checked
                                    }
                                    AppCheckBox {
                                        id: svFollowCheck
                                        text: "时间轴自动跟随最新数据"
                                        onToggled: freeRtosManager.follow = checked
                                    }
                                }
                            }
                        }
                        onLoaded: Qt.callLater(function() { window.syncSvConfig(); window.applyTabEnter() })
                    }

                    // 逻辑分析仪配置面板
                    Loader {
                        id: sbLogicLoader
                        anchors.fill: parent
                        visible: window.currentTab === "logic"
                        active: window.logicLoaded
                        sourceComponent: Component {
                            ScrollView {
                                property alias c_logicRateCombo: logicRateCombo
                                property alias c_logicTimeCombo: logicTimeCombo
                                property alias c_logicTrigChCombo: logicTrigChCombo
                                property alias c_logicTrigEdgeCombo: logicTrigEdgeCombo
                                property alias c_logicTrigPreCombo: logicTrigPreCombo
                                id: logicScroll
                                anchors.fill: parent
                                visible: window.currentTab === "logic"
                                clip: true
                                contentWidth: availableWidth
                                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                                ScrollBar.vertical: ScrollBar {
                                    policy: ScrollBar.AsNeeded
                                    contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                }

                                ColumnLayout {
                                    width: logicScroll.availableWidth - 32
                                    x: 16
                                    y: 14
                                    spacing: 0

                                    SectionTitle { label: "逻辑分析仪"; Layout.bottomMargin: 10 }

                                    FieldLabel { text: "设备状态"; Layout.bottomMargin: 5 }
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        implicitHeight: devText.implicitHeight + 16
                                        radius: 8
                                        color: pal.bgInput
                                        border.width: 1
                                        border.color: logicManager.deviceFound ? pal.greenSoftBorder : pal.borderMain
                                        Text {
                                            id: devText
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            anchors.leftMargin: 8
                                            anchors.rightMargin: 8
                                            text: logicManager.deviceText
                                            color: logicManager.deviceFound ? pal.greenSoftText : pal.textSub
                                            font.family: "Microsoft YaHei UI"
                                            font.pixelSize: 11
                                            wrapMode: Text.WrapAnywhere
                                            elide: Text.ElideRight
                                            maximumLineCount: 2
                                        }
                                    }
                                    AppButton {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 6
                                        label: logicManager.scanning ? "正在扫描..." : "扫描设备"
                                        enabled: !logicManager.scanning && !logicManager.capturing
                                        onClicked: logicManager.scan()
                                    }

                                    Divider { }

                                    FieldLabel { text: "显示通道"; Layout.bottomMargin: 5 }
                                    GridLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 10
                                        columns: 4
                                        columnSpacing: 6
                                        rowSpacing: 6
                                        Repeater {
                                            model: [0, 1, 2, 3, 4, 5, 6, 7]
                                            delegate: Rectangle {
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 28
                                                radius: 6
                                                readonly property bool on: (logicManager.channelMask & (1 << modelData)) !== 0
                                                color: on ? pal.accentSoft : pal.bgInput
                                                border.width: 1
                                                border.color: on ? pal.accentBorder : pal.borderMain
                                                Text {
                                                    anchors.centerIn: parent
                                                    text: "D" + modelData
                                                    color: parent.on ? pal.accentText : pal.textSub
                                                    font.family: "Consolas"
                                                    font.pixelSize: 12
                                                }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: logicManager.toggleChannel(modelData)
                                                }
                                            }
                                        }
                                    }

                                    FieldLabel { text: "采样率"; Layout.bottomMargin: 5 }
                                    AppComboBox {
                                        id: logicRateCombo
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 34
                                        Layout.bottomMargin: 8
                                        model: logicManager.sampleRateLabels
                                        enabled: !logicManager.capturing
                                        onActivated: (index) => { logicManager.sampleRateIndex = index }
                                    }

                                    FieldLabel { text: "采集模式"; Layout.bottomMargin: 6 }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        spacing: 6
                                        Repeater {
                                            model: [
                                                { label: "采样时间", mode: 0 },
                                                { label: "连续采集", mode: 1 },
                                                { label: "触发采样", mode: 2 }
                                            ]
                                            delegate: Rectangle {
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 30
                                                radius: 6
                                                readonly property bool on: logicManager.sampleMode === modelData.mode
                                                color: on ? pal.accentSoft : pal.bgInput
                                                border.width: 1
                                                border.color: on ? pal.accentBorder : pal.borderMain
                                                opacity: (!logicManager.capturing || on) ? 1.0 : 0.55
                                                Text {
                                                    anchors.centerIn: parent
                                                    text: modelData.label
                                                    color: parent.on ? pal.accentText : pal.textSub
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    cursorShape: Qt.PointingHandCursor
                                                    enabled: !logicManager.capturing
                                                    onClicked: logicManager.sampleMode = modelData.mode
                                                }
                                            }
                                        }
                                    }

                                    // 采样时间模式：只需选择采集时长
                                    ColumnLayout {
                                        visible: logicManager.sampleMode === 0
                                        Layout.fillWidth: true
                                        spacing: 0
                                        FieldLabel { text: "采集时间"; Layout.bottomMargin: 5 }
                                        AppComboBox {
                                            id: logicTimeCombo
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            Layout.bottomMargin: 8
                                            model: logicManager.captureTimeLabels
                                            enabled: !logicManager.capturing
                                            onActivated: (index) => { logicManager.captureTimeIndex = index }
                                        }
                                    }

                                    // 触发采样模式：只需选择触发通道与触发边沿/电平
                                    ColumnLayout {
                                        visible: logicManager.sampleMode === 2
                                        Layout.fillWidth: true
                                        spacing: 0
                                        FieldLabel { text: "触发通道"; Layout.bottomMargin: 5 }
                                        AppComboBox {
                                            id: logicTrigChCombo
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            Layout.bottomMargin: 8
                                            model: ["D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7"]
                                            enabled: !logicManager.capturing
                                            onActivated: (index) => { logicManager.triggerChannel = index }
                                        }
                                        FieldLabel { text: "触发边沿"; Layout.bottomMargin: 5 }
                                        AppComboBox {
                                            id: logicTrigEdgeCombo
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            Layout.bottomMargin: 8
                                            model: ["↑ 上升沿", "↓ 下降沿"]
                                            enabled: !logicManager.capturing
                                            onActivated: (index) => { logicManager.triggerEdge = index }
                                        }
                                        FieldLabel { text: "触发位置（预触发）"; Layout.bottomMargin: 5 }
                                        AppComboBox {
                                            id: logicTrigPreCombo
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 34
                                            Layout.bottomMargin: 8
                                            model: logicManager.triggerPreLabels
                                            enabled: !logicManager.capturing
                                            onActivated: (index) => { logicManager.triggerPreIndex = index }
                                        }
                                    }

                                    AppButton {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 8
                                        variant: logicManager.capturing ? "danger" : "primary"
                                        label: logicManager.capturing ? "停止采集"
                                               : (logicManager.sampleMode === 1 ? "开始连续采集"
                                                  : (logicManager.sampleMode === 2 ? "开始触发采集" : "启动采集"))
                                        enabled: !logicManager.scanning
                                        onClicked: logicManager.startCapture()
                                    }

                                }
                            }
                        }
                        onLoaded: Qt.callLater(function() { window.syncLogicConfig() })
                    }
                }

                // 左侧栏宽度拖拽条
                Item {
                    id: sidebarResizer
                    Layout.preferredWidth: 6
                    Layout.fillHeight: true
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        width: window.resizingSidebar || sidebarDrag.containsMouse ? 2 : 1
                        color: window.resizingSidebar || sidebarDrag.containsMouse ? pal.accent : pal.borderSoft
                    }
                    MouseArea {
                        id: sidebarDrag
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.SplitHCursor
                        property real startContentX: 0
                        property real startWidth: 0
                        onPressed: (mouse) => {
                            startContentX = mapToItem(window.contentItem, mouse.x, mouse.y).x
                            startWidth = window.sidebarWidth
                            window.resizingSidebar = true
                        }
                        onPositionChanged: (mouse) => {
                            if (!pressed) return
                            var curX = mapToItem(window.contentItem, mouse.x, mouse.y).x
                            window.sidebarWidth = Math.round(Math.max(220, Math.min(520, startWidth + (curX - startContentX))))
                        }
                        onReleased: {
                            window.resizingSidebar = false
                            serialManager.saveUiSizes(window.sidebarWidth, window.sendAreaHeight, window.svTimelineHeight, window.svTasksHeight, window.svEventsHeight)
                        }
                        onCanceled: window.resizingSidebar = false
                    }
                }

                // ===== 中间工作区 =====
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    // 主标签页
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 44
                        color: pal.bgTitle

                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: 1
                            color: pal.borderSoft
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 16
                            spacing: 6

                            MainTab { label: "接收区"; tabId: "serial" }
                            MainTab { label: "协议解析"; tabId: "protocol" }
                            MainTab { label: "RTT 打印"; tabId: "rtt" }
                            MainTab { label: "FreeRTOS"; tabId: "freertos" }
                            MainTab { label: "逻辑分析仪"; tabId: "logic" }

                            Item { Layout.fillWidth: true }
                            RowLayout {
                                spacing: 6
                                Rectangle {
                                    width: 6
                                    height: 6
                                    radius: 3
                                    color: pal.green
                                }
                                Text {
                                    text: window.pageSubtitle
                                    color: pal.textMuted
                                    font.family: "Microsoft YaHei UI"
                                    font.pixelSize: 11
                                }
                            }
                        }
                    }

                    // 页面容器
                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        // ===== 串口页 =====
                        Loader {
                            id: pgSerialLoader
                            anchors.fill: parent
                            visible: window.currentTab === "serial"
                            active: window.serialLoaded
                            sourceComponent: Component {
                                ColumnLayout {
                                    property alias c_plotView: plotView
                                    property alias c_hexSendCheck: hexSendCheck
                                    property alias c_newlineCheck: newlineCheck
                                    property alias c_historyCombo: historyCombo
                                    property alias c_logList: logList
                                    property alias c_logFilterField: logFilterField
                                    property alias c_logFilterDirCombo: logFilterDirCombo
                                    property alias c_txInput: txInput
                                    anchors.fill: parent
                                    visible: window.currentTab === "serial"
                                    spacing: 0

                                    // 串口实例标签
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 38
                                        color: pal.bgBar2

                                        Rectangle {
                                            anchors.bottom: parent.bottom
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 12
                                            anchors.rightMargin: 12
                                            spacing: 6

                                            Repeater {
                                                model: serialManager.sessions
                                                delegate: Rectangle {
                                                    Layout.preferredWidth: 136
                                                    Layout.preferredHeight: 28
                                                    Layout.alignment: Qt.AlignVCenter
                                                    radius: 8
                                                    color: index === serialManager.currentIndex ? window.pal.accentSoft : "transparent"
                                                    border.width: index === serialManager.currentIndex ? 1 : 0
                                                    border.color: window.pal.accentBorder

                                                    MouseArea {
                                                        anchors.fill: parent
                                                        onClicked: serialManager.selectSession(index)
                                                    }

                                                    RowLayout {
                                                        anchors.fill: parent
                                                        anchors.leftMargin: 10
                                                        anchors.rightMargin: 8
                                                        spacing: 7
                                                        Rectangle {
                                                            width: 6
                                                            height: 6
                                                            radius: 3
                                                            color: modelData.isOpen ? window.pal.green : (index === serialManager.currentIndex ? window.pal.textSub : window.pal.textMuted)
                                                        }
                                                        Text {
                                                            text: modelData.name + (modelData.portName ? " (" + modelData.portName + ")" : "")
                                                            color: index === serialManager.currentIndex ? window.pal.textMain : window.pal.textSub
                                                            font.family: "Microsoft YaHei UI"
                                                            font.pixelSize: 12
                                                            Layout.fillWidth: true
                                                            elide: Text.ElideRight
                                                        }
                                                        Text {
                                                            visible: serialManager.sessions.length > 1
                                                            text: "\uE8BB"
                                                            color: index === serialManager.currentIndex ? window.pal.textSub : window.pal.textMuted
                                                            font.family: "Segoe MDL2 Assets"
                                                            font.pixelSize: 8
                                                            MouseArea {
                                                                anchors.fill: parent
                                                                anchors.margins: -5
                                                                onClicked: serialManager.removeSession(index)
                                                            }
                                                        }
                                                    }
                                                }
                                            }

                                            AppButton {
                                                label: "+"
                                                fontSize: 14
                                                implicitWidth: 28
                                                implicitHeight: 26
                                                Layout.alignment: Qt.AlignVCenter
                                                onClicked: serialManager.addSession()
                                            }
                                            Item { Layout.fillWidth: true }
                                        }
                                    }

                                    // ===== 数据绘图区（上方波形、下方原始日志，随串口数据同步刷新） =====
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 34
                                        visible: window.plotVisible
                                        color: pal.bgBar

                                        Rectangle {
                                            anchors.bottom: parent.bottom
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 12
                                            spacing: 8
                                            Text {
                                                text: {
                                                    var pe = window.cur ? window.cur.plotEngine : null
                                                    if (!pe)
                                                        return "数据绘图"
                                                    if (pe.protocol === 2)
                                                        return "数据绘图 · RawData · 已接收 " + pe.rawBytes + " 字节"
                                                    return "数据绘图 · " + pe.protocolName + " · " + pe.frameCount + " 帧 · " + pe.channelCount + " 通道" + (pe.paused ? " · 已暂停" : "")
                                                }
                                                color: pal.textSub
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                            Item { Layout.fillWidth: true }
                                            AppButton {
                                                glyph: "\uE70E"
                                                label: "收起"
                                                onClicked: window.collapsePlotArea()
                                            }
                                            AppButton {
                                                label: window.cur && window.cur.plotEngine && window.cur.plotEngine.paused ? "继续" : "暂停"
                                                enabled: window.cur && window.cur.plotEngine !== null
                                                onClicked: {
                                                    if (window.cur && window.cur.plotEngine)
                                                        window.cur.plotEngine.paused = !window.cur.plotEngine.paused
                                                }
                                            }
                                            AppButton {
                                                label: "自适应"
                                                enabled: window.cur && window.cur.plotEngine !== null
                                                onClicked: plotView.resetView()
                                            }
                                            AppButton {
                                                label: "清空波形"
                                                enabled: window.cur && window.cur.plotEngine !== null
                                                onClicked: {
                                                    if (window.cur && window.cur.plotEngine)
                                                        window.cur.plotEngine.clear()
                                                }
                                            }
                                            AppButton {
                                                label: "导出 CSV"
                                                enabled: window.cur && window.cur.plotEngine && window.cur.plotEngine.frameCount > 0
                                                onClicked: plotExportDialog.open()
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: false
                                        Layout.preferredHeight: window.plotAreaHeight
                                        Layout.maximumHeight: window.plotAreaHeight
                                        visible: window.plotVisible
                                        spacing: 0

                                        // 波形区
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            color: pal.bgLog
                                            clip: true

                                            PlotView {
                                                id: plotView
                                                anchors.fill: parent
                                                anchors.margins: 4
                                                engine: window.cur ? window.cur.plotEngine : null
                                                colors: pal
                                            }

                                            Text {
                                                anchors.centerIn: parent
                                                horizontalAlignment: Text.AlignHCenter
                                                visible: {
                                                    if (!window.cur || !window.cur.plotEngine)
                                                        return true
                                                    var pe = window.cur.plotEngine
                                                    if (pe.protocol === 2)
                                                        return true
                                                    return pe.frameCount === 0
                                                }
                                                text: {
                                                    if (!window.cur || !window.cur.plotEngine)
                                                        return ""
                                                    var pe = window.cur.plotEngine
                                                    if (pe.protocol === 2)
                                                        return "RawData 原始数据模式\n不做协议解析（等同串口助手），已接收 " + pe.rawBytes + " 字节\n在左侧切换为 FireWater / JustFloat 可绘制波形"
                                                    if (!window.cur.isOpen)
                                                        return "请在左侧打开串口，然后由设备发送 " + pe.protocolName + " 数据帧"
                                                    if (pe.paused)
                                                        return "已暂停接收绘图数据，点击右上角「继续」恢复"
                                                    if (pe.protocol === 1)
                                                        return "等待 JustFloat 数据帧…\n每帧 = N 个小端 float32 + 帧尾 00 00 80 7F"
                                                    return "等待 FireWater 数据帧…\n每帧形如 \"通道名: v0,v1,v2\\n\" 或 \"v0,v1,v2\\n\"（逗号分隔、换行结尾）"
                                                }
                                                color: pal.textMuted
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 13
                                                lineHeight: 1.45
                                            }
                                        }

                                        // 通道图例（点击隐藏/显示对应曲线）
                                        Rectangle {
                                            Layout.preferredWidth: 190
                                            Layout.fillHeight: true
                                            color: pal.bgPanel

                                            Rectangle {
                                                anchors.left: parent.left
                                                anchors.top: parent.top
                                                anchors.bottom: parent.bottom
                                                width: 1
                                                color: pal.borderSoft
                                            }

                                            ColumnLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 12
                                                anchors.rightMargin: 8
                                                anchors.topMargin: 8
                                                anchors.bottomMargin: 8
                                                spacing: 5

                                                Text {
                                                    text: "通道"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 1
                                                    color: pal.borderSoft
                                                }
                                                ListView {
                                                    Layout.fillWidth: true
                                                    Layout.fillHeight: true
                                                    clip: true
                                                    spacing: 2
                                                    model: window.cur && window.cur.plotEngine ? window.cur.plotEngine.channels : []
                                                    boundsBehavior: Flickable.StopAtBounds
                                                    ScrollBar.vertical: ScrollBar {
                                                        policy: ScrollBar.AsNeeded
                                                        contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                                    }
                                                    delegate: Rectangle {
                                                        width: ListView.view ? ListView.view.width : 170
                                                        height: 24
                                                        radius: 5
                                                        color: chanHover.hovered ? pal.ghostHoverBg : "transparent"
                                                        opacity: modelData.visible ? 1.0 : 0.42
                                                        HoverHandler { id: chanHover }
                                                        RowLayout {
                                                            anchors.fill: parent
                                                            anchors.leftMargin: 4
                                                            anchors.rightMargin: 4
                                                            spacing: 7
                                                            Rectangle { width: 8; height: 8; radius: 4; color: modelData.color }
                                                            Text {
                                                                text: modelData.name
                                                                color: pal.textMain
                                                                font.family: "Consolas"
                                                                font.pixelSize: 11
                                                                Layout.preferredWidth: 34
                                                            }
                                                            Text {
                                                                Layout.fillWidth: true
                                                                horizontalAlignment: Text.AlignRight
                                                                text: modelData.hasValue ? modelData.value.toFixed(3) : "—"
                                                                color: pal.textSub
                                                                font.family: "Consolas"
                                                                font.pixelSize: 11
                                                                elide: Text.ElideRight
                                                            }
                                                        }
                                                        MouseArea {
                                                            anchors.fill: parent
                                                            cursorShape: Qt.PointingHandCursor
                                                            onClicked: {
                                                                if (window.cur && window.cur.plotEngine)
                                                                    window.cur.plotEngine.toggleChannel(modelData.index)
                                                            }
                                                        }
                                                    }
                                                }
                                                Text {
                                                    visible: !window.cur || !window.cur.plotEngine || window.cur.plotEngine.channelCount === 0
                                                    Layout.fillWidth: true
                                                    wrapMode: Text.Wrap
                                                    text: "暂无通道\n收到数据后按列显示，点击可隐藏/显示对应曲线"
                                                    color: pal.textFaint
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 10
                                                    lineHeight: 1.35
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    wrapMode: Text.Wrap
                                                    text: "滚轮缩放 · 拖动平移 · 双击自适应\n悬停显示采样点数值"
                                                    color: pal.textFaint
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 10
                                                    lineHeight: 1.35
                                                }
                                            }
                                        }
                                    }

                                    // 波形 / 日志高度分隔条
                                    Item {
                                        id: plotResizer
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 6
                                        visible: window.plotVisible
                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            height: window.resizingPlot || plotDrag.containsMouse ? 2 : 1
                                            color: window.resizingPlot || plotDrag.containsMouse ? pal.accent : pal.borderMain
                                        }
                                        Rectangle {
                                            visible: window.resizingPlot || plotDrag.containsMouse
                                            anchors.centerIn: parent
                                            width: 36
                                            height: 3
                                            radius: 1.5
                                            color: pal.accent
                                        }
                                        MouseArea {
                                            id: plotDrag
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.SplitVCursor
                                            property real startContentY: 0
                                            property real startHeight: 0
                                            onPressed: (mouse) => {
                                                startContentY = mapToItem(window.contentItem, mouse.x, mouse.y).y
                                                startHeight = window.plotAreaHeight
                                                window.resizingPlot = true
                                            }
                                            onPositionChanged: (mouse) => {
                                                if (!pressed) return
                                                var curY = mapToItem(window.contentItem, mouse.x, mouse.y).y
                                                window.plotAreaHeight = Math.round(Math.max(150, Math.min(640, startHeight + (curY - startContentY))))
                                            }
                                            onReleased: {
                                                window.resizingPlot = false
                                                serialManager.savePlotHeight(window.plotAreaHeight)
                                            }
                                            onCanceled: window.resizingPlot = false
                                        }
                                    }

                                    // 日志工具栏
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 34
                                        color: pal.bgBar

                                        Rectangle {
                                            anchors.bottom: parent.bottom
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 12
                                            spacing: 6
                                            Rectangle {
                                                width: 6
                                                height: 6
                                                radius: 3
                                                color: window.cur && window.cur.isOpen ? pal.green : pal.red
                                            }
                                            Text {
                                                text: window.cur && window.cur.isOpen
                                                      ? window.cur.portName + " · 已连接 · " + window.cur.configSummary
                                                      : "未连接 · 选择串口后点击打开"
                                                color: pal.textSub
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                            Item { Layout.fillWidth: true }
                                            AppButton {
                                                visible: window.cur && !window.plotVisible
                                                glyph: "\uE70D"
                                                label: "展开波形区"
                                                onClicked: window.expandPlotArea()
                                            }
                                            AppButton {
                                                label: "文件传输"
                                                onClicked: transferPopup.open()
                                            }
                                            AppButton {
                                                label: "清空"
                                                onClicked: if (window.cur) window.cur.clearLog()
                                            }
                                            AppButton {
                                                glyph: "\uE74E"
                                                label: "保存数据"
                                                onClicked: saveLogDialog.open()
                                            }
                                        }
                                    }

                                    // 日志过滤与高亮栏
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 42
                                        color: pal.bgBar

                                        Rectangle {
                                            anchors.top: parent.top
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 12
                                            spacing: 8

                                            Text {
                                                text: "\uE71C"
                                                font.family: "Segoe MDL2 Assets"
                                                font.pixelSize: 12
                                                color: pal.textMuted
                                            }
                                            AppTextField {
                                                id: logFilterField
                                                Layout.preferredWidth: 240
                                                Layout.preferredHeight: 28
                                                implicitHeight: 28
                                                placeholderText: "过滤日志（关键字，不区分大小写）"
                                                onTextChanged: {
                                                    if (window.cur && window.cur.logModel
                                                            && window.cur.logModel.filterText !== text)
                                                        window.cur.logModel.filterText = text
                                                }
                                            }
                                            AppComboBox {
                                                id: logFilterDirCombo
                                                Layout.preferredWidth: 96
                                                Layout.preferredHeight: 28
                                                implicitHeight: 28
                                                model: ["全部", "RX", "TX", "SYS", "ERR"]
                                                onActivated: (index) => {
                                                    if (window.cur && window.cur.logModel)
                                                        window.cur.logModel.filterDir = index - 1
                                                }
                                            }
                                            AppButton {
                                                label: "清除过滤"
                                                visible: logFilterField.text.length > 0 || logFilterDirCombo.currentIndex > 0
                                                onClicked: {
                                                    logFilterField.text = ""
                                                    logFilterDirCombo.currentIndex = 0
                                                    if (window.cur && window.cur.logModel)
                                                        window.cur.logModel.filterDir = -1
                                                }
                                            }
                                            Item { Layout.fillWidth: true }
                                            AppButton {
                                                glyph: "\uE790"
                                                label: "高亮规则"
                                                onClicked: highlightPopup.open()
                                            }
                                        }
                                    }

                                    // 日志内容
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        color: pal.bgLog

                                        ListView {
                                            id: logList
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 10
                                            anchors.topMargin: 12
                                            anchors.bottomMargin: 6
                                            clip: true
                                            spacing: 4
                                            model: window.cur ? window.cur.logModel : null
                                            boundsBehavior: Flickable.StopAtBounds
                                            ScrollBar.vertical: ScrollBar {
                                                policy: ScrollBar.AsNeeded
                                                contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                            }
                                            onCountChanged: {
                                                if (window.cur && window.cur.autoScroll)
                                                    positionViewAtEnd()
                                            }

                                            delegate: Item {
                                                width: logList.width
                                                height: Math.max(24, contentText.implicitHeight + 5)

                                                Rectangle {
                                                    width: 36
                                                    height: 20
                                                    radius: 5
                                                    anchors.left: parent.left
                                                    anchors.top: parent.top
                                                    color: model.dirType === 0 ? window.pal.rxBg
                                                         : (model.dirType === 1 ? window.pal.txBg
                                                         : (model.dirType === 2 ? window.pal.purpleSoftBg : window.pal.errBg))
                                                    Text {
                                                        anchors.centerIn: parent
                                                        text: model.direction
                                                        color: model.dirType === 0 ? window.pal.rxText
                                                             : (model.dirType === 1 ? window.pal.txText
                                                             : (model.dirType === 2 ? window.pal.purpleText : window.pal.errText))
                                                        font.family: "Segoe UI"
                                                        font.pixelSize: 10
                                                        font.weight: Font.DemiBold
                                                    }
                                                }
                                                Text {
                                                    x: 46
                                                    y: 2
                                                    visible: window.cur ? window.cur.showTimestamp : true
                                                    text: model.time
                                                    color: window.pal.textFaint
                                                    font.family: "Consolas"
                                                    font.pixelSize: 11
                                                }
                                                Text {
                                                    id: contentText
                                                    x: (window.cur && !window.cur.showTimestamp) ? 46 : 138
                                                    y: 0
                                                    width: parent.width - x
                                                    text: (model.richText && model.richText.length > 0) ? model.richText : model.text
                                                    textFormat: (model.richText && model.richText.length > 0) ? Text.RichText : Text.PlainText
                                                    color: model.dirType === 3 ? window.pal.errText : window.pal.textLog
                                                    font.family: "Consolas"
                                                    font.pixelSize: 13
                                                    wrapMode: Text.Wrap
                                                    lineHeight: 1.35
                                                }
                                            }
                                        }

                                        Text {
                                            anchors.centerIn: parent
                                            visible: logList.count === 0
                                            text: (window.cur && window.cur.logModel && window.cur.logModel.totalCount > 0)
                                                  ? "没有匹配过滤条件的日志"
                                                  : "打开串口后，接收的数据会显示在这里"
                                            color: pal.textMuted
                                            font.family: "Microsoft YaHei UI"
                                            font.pixelSize: 13
                                        }
                                    }

                                    // 日志底栏
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 30
                                        color: pal.bgBar

                                        Rectangle {
                                            anchors.top: parent.top
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 16
                                            spacing: 16
                                            Text {
                                                text: "RX"
                                                color: pal.textMuted
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                            Text {
                                                text: (window.cur ? window.cur.rxBytes : 0) + " bytes"
                                                color: pal.rxText
                                                font.family: "Consolas"
                                                font.pixelSize: 11
                                            }
                                            Text {
                                                text: "TX"
                                                color: pal.textMuted
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                            Text {
                                                text: (window.cur ? window.cur.txBytes : 0) + " bytes"
                                                color: pal.txText
                                                font.family: "Consolas"
                                                font.pixelSize: 11
                                            }
                                            Item { Layout.fillWidth: true }
                                            Text {
                                                text: (window.cur && window.cur.encoding === 1 ? "GBK" : "UTF-8") + " · " + (window.cur && window.cur.autoScroll ? "自动滚动" : "手动滚动")
                                                color: pal.textMuted
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                        }
                                    }

                                    // 发送区高度拖拽条
                                    Item {
                                        id: sendResizer
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 6
                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            height: window.resizingSend || sendDrag.containsMouse ? 2 : 1
                                            color: window.resizingSend || sendDrag.containsMouse ? pal.accent : pal.borderMain
                                        }
                                        Rectangle {
                                            visible: window.resizingSend || sendDrag.containsMouse
                                            anchors.centerIn: parent
                                            width: 36
                                            height: 3
                                            radius: 1.5
                                            color: pal.accent
                                        }
                                        MouseArea {
                                            id: sendDrag
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.SplitVCursor
                                            property real startContentY: 0
                                            property real startHeight: 0
                                            onPressed: (mouse) => {
                                                startContentY = mapToItem(window.contentItem, mouse.x, mouse.y).y
                                                startHeight = window.sendAreaHeight
                                                window.resizingSend = true
                                            }
                                            onPositionChanged: (mouse) => {
                                                if (!pressed) return
                                                var curY = mapToItem(window.contentItem, mouse.x, mouse.y).y
                                                window.sendAreaHeight = Math.round(Math.max(130, Math.min(400, startHeight - (curY - startContentY))))
                                            }
                                            onReleased: {
                                                window.resizingSend = false
                                                serialManager.saveUiSizes(window.sidebarWidth, window.sendAreaHeight, window.svTimelineHeight, window.svTasksHeight, window.svEventsHeight)
                                            }
                                            onCanceled: window.resizingSend = false
                                        }
                                    }

                                    // 发送区
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: window.sendAreaHeight
                                        color: pal.bgSend

                                        Rectangle {
                                            anchors.top: parent.top
                                            width: parent.width
                                            height: 1
                                            color: pal.borderMain
                                        }

                                        ColumnLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 14
                                            anchors.rightMargin: 14
                                            anchors.topMargin: 10
                                            anchors.bottomMargin: 12
                                            spacing: 8

                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 16
                                                AppCheckBox {
                                                    id: hexSendCheck
                                                    text: "HEX 发送"
                                                    onToggled: if (window.cur) window.cur.hexSend = checked
                                                }
                                                AppCheckBox {
                                                    id: newlineCheck
                                                    text: "追加换行"
                                                    onToggled: if (window.cur) window.cur.appendNewline = checked
                                                }
                                                Item { Layout.fillWidth: true }
                                                AppButton {
                                                    label: "发送文件"
                                                    onClicked: sendFileDialog.open()
                                                }
                                                AppButton {
                                                    label: "清空"
                                                    onClicked: if (window.cur) window.cur.clearLog()
                                                }
                                            }

                                            RowLayout {
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true
                                                spacing: 10

                                                TextArea {
                                                    id: txInput
                                                    Layout.fillWidth: true
                                                    Layout.fillHeight: true
                                                    placeholderText: "输入发送内容，Ctrl+Enter 发送..."
                                                    placeholderTextColor: pal.placeholder
                                                    color: pal.textMain
                                                    selectionColor: pal.accent
                                                    selectedTextColor: pal.onAccent
                                                    font.family: "Consolas"
                                                    font.pixelSize: 13
                                                    wrapMode: TextEdit.Wrap
                                                    leftPadding: 11
                                                    rightPadding: 11
                                                    topPadding: 8
                                                    bottomPadding: 8
                                                    Keys.onPressed: (event) => {
                                                        if (event.key === Qt.Key_Return && (event.modifiers & Qt.ControlModifier)) {
                                                            if (window.cur) window.cur.sendText(txInput.text)
                                                            event.accepted = true
                                                        }
                                                    }
                                                    background: Rectangle {
                                                        color: pal.bgInput
                                                        border.width: 1
                                                        border.color: txInput.activeFocus ? pal.borderHover : pal.borderMain
                                                        radius: 9
                                                    }
                                                }
                                                AppButton {
                                                    Layout.preferredWidth: 108
                                                    Layout.fillHeight: true
                                                    variant: "primary"
                                                    glyph: "\uE724"
                                                    label: "发送"
                                                    fontSize: 14
                                                    onClicked: if (window.cur) window.cur.sendText(txInput.text)
                                                }
                                            }

                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 10
                                                Text {
                                                    text: "发送历史"
                                                    color: pal.textSub
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                AppComboBox {
                                                    id: historyCombo
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 30
                                                    model: ["选择历史记录"].concat(serialManager.history)
                                                    onActivated: (index) => {
                                                        if (index > 0) {
                                                            txInput.text = serialManager.history[index - 1]
                                                            historyCombo.currentIndex = 0
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                            onLoaded: Qt.callLater(function() { window.syncAll() })
                        }

                        // ===== 协议解析页 =====
                        Loader {
                            id: pgProtocolLoader
                            anchors.fill: parent
                            visible: window.currentTab === "protocol"
                            active: window.protocolLoaded
                            sourceComponent: Component {
                                ColumnLayout {
                                    property alias c_protocolList: protocolList
                                    property alias c_framePayloadInput: framePayloadInput
                                    property alias c_frameFuncCombo: frameFuncCombo
                                    property alias c_frameSlaveInput: frameSlaveInput
                                    property alias c_frameStartInput: frameStartInput
                                    property alias c_frameQtyInput: frameQtyInput
                                    property alias c_frameValuesInput: frameValuesInput
                                    anchors.fill: parent
                                    visible: window.currentTab === "protocol"
                                    spacing: 0

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 38
                                        color: pal.bgBar

                                        Rectangle {
                                            anchors.bottom: parent.bottom
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 12
                                            spacing: 8
                                            Rectangle {
                                                width: 6
                                                height: 6
                                                radius: 3
                                                color: window.cur && window.cur.isOpen ? pal.green : pal.red
                                            }
                                            Text {
                                                text: "协议解析 · " + (window.cur && window.cur.protocolParser ? window.cur.protocolParser.formatName : "自定义帧")
                                                color: pal.textSub
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                            Text {
                                                text: "已解析 " + (window.cur && window.cur.protocolParser ? window.cur.protocolParser.model.count : 0) + " 帧"
                                                color: pal.textMuted
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                            Item { Layout.fillWidth: true }
                                            AppButton {
                                                label: "清空"
                                                onClicked: if (window.cur && window.cur.protocolParser) window.cur.protocolParser.clear()
                                            }
                                        }
                                    }

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        color: pal.bgLog

                                        ListView {
                                            id: protocolList
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 16
                                            anchors.topMargin: 12
                                            anchors.bottomMargin: 12
                                            clip: true
                                            spacing: 8
                                            model: window.cur && window.cur.protocolParser ? window.cur.protocolParser.model : null
                                            boundsBehavior: Flickable.StopAtBounds
                                            ScrollBar.vertical: ScrollBar {
                                                policy: ScrollBar.AsNeeded
                                                contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                            }
                                            onCountChanged: positionViewAtEnd()

                                            delegate: Rectangle {
                                                property var frameFields: model.fields
                                                width: protocolList.width
                                                height: frameCol.implicitHeight + 20
                                                radius: 8
                                                color: window.pal.bgCard
                                                border.width: 1
                                                border.color: model.valid ? window.pal.borderSoft : window.pal.redSoftBorder

                                                ColumnLayout {
                                                    id: frameCol
                                                    anchors.left: parent.left
                                                    anchors.right: parent.right
                                                    anchors.top: parent.top
                                                    anchors.leftMargin: 12
                                                    anchors.rightMargin: 12
                                                    anchors.topMargin: 10
                                                    spacing: 7

                                                    RowLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 8
                                                        Text {
                                                            text: model.time
                                                            color: window.pal.textFaint
                                                            font.family: "Consolas"
                                                            font.pixelSize: 11
                                                        }
                                                        Rectangle {
                                                            height: 18
                                                            width: validText.implicitWidth + 12
                                                            radius: 4
                                                            color: model.valid ? window.pal.greenSoftBg : window.pal.redSoftBg
                                                            border.width: 1
                                                            border.color: model.valid ? window.pal.greenSoftBorder : window.pal.redSoftBorder
                                                            Text {
                                                                id: validText
                                                                anchors.centerIn: parent
                                                                text: model.valid ? "校验通过" : "校验失败"
                                                                color: model.valid ? window.pal.greenSoftText : window.pal.redSoftText
                                                                font.family: "Microsoft YaHei UI"
                                                                font.pixelSize: 10
                                                            }
                                                        }
                                                        Text {
                                                            text: model.summary
                                                            color: window.pal.textMain
                                                            font.family: "Microsoft YaHei UI"
                                                            font.pixelSize: 12
                                                            Layout.fillWidth: true
                                                            elide: Text.ElideRight
                                                        }
                                                        Text {
                                                            text: model.rawHex
                                                            color: window.pal.textMuted
                                                            font.family: "Consolas"
                                                            font.pixelSize: 11
                                                            Layout.maximumWidth: 340
                                                            elide: Text.ElideRight
                                                        }
                                                    }

                                                    Flow {
                                                        Layout.fillWidth: true
                                                        spacing: 6
                                                        Repeater {
                                                            model: frameFields
                                                            delegate: Rectangle {
                                                                height: 22
                                                                radius: 5
                                                                color: window.chipBg(modelData.tone)
                                                                implicitWidth: chipText.implicitWidth + 14
                                                                width: implicitWidth
                                                                Text {
                                                                    id: chipText
                                                                    anchors.centerIn: parent
                                                                    text: modelData.label + " " + modelData.hex
                                                                    color: window.chipFg(modelData.tone)
                                                                    font.family: "Consolas"
                                                                    font.pixelSize: 11
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        Text {
                                            anchors.centerIn: parent
                                            visible: protocolList.count === 0
                                            text: "接收数据后，解析出的帧会显示在这里"
                                            color: pal.textMuted
                                            font.family: "Microsoft YaHei UI"
                                            font.pixelSize: 13
                                        }
                                    }

                                    // 组帧发送：按当前协议格式构造帧并直接经串口发出
                                    Rectangle {
                                        id: protocolSendBar
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 84
                                        color: pal.bgSend

                                        visible: pformat !== 3
                                        readonly property int pformat: window.cur && window.cur.protocolParser ? window.cur.protocolParser.format : 0
                                        readonly property bool isModbus: pformat === 1 || pformat === 2
                                        readonly property bool isReadFunc: isModbus && frameFuncCombo.currentIndex <= 1
                                        readonly property bool isWriteFunc: isModbus && frameFuncCombo.currentIndex >= 2

                                        Rectangle {
                                            anchors.top: parent.top
                                            width: parent.width
                                            height: 1
                                            color: pal.borderMain
                                        }

                                        ColumnLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 14
                                            anchors.rightMargin: 14
                                            anchors.topMargin: 9
                                            anchors.bottomMargin: 8
                                            spacing: 8

                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 8

                                                Text {
                                                    text: "组帧发送"
                                                    color: pal.accentText
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 12
                                                    font.weight: Font.DemiBold
                                                }
                                                Rectangle { width: 1; height: 16; color: pal.borderSoft }

                                                // 自定义帧：数据 HEX
                                                Text {
                                                    visible: !protocolSendBar.isModbus
                                                    text: "数据 (HEX)"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                AppTextField {
                                                    id: framePayloadInput
                                                    visible: !protocolSendBar.isModbus
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 32
                                                    font.family: "Consolas"
                                                    text: "01 02 03"
                                                    placeholderText: "例如 01 02 0A FF"
                                                    onTextChanged: window.refreshFramePreview()
                                                }

                                                // Modbus：从站 / 功能码 / 起始地址 / 数量 / 写入值
                                                Text {
                                                    visible: protocolSendBar.isModbus
                                                    text: "从站"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                AppTextField {
                                                    id: frameSlaveInput
                                                    visible: protocolSendBar.isModbus
                                                    Layout.preferredWidth: 52
                                                    Layout.preferredHeight: 32
                                                    font.family: "Consolas"
                                                    text: "1"
                                                    onTextChanged: window.refreshFramePreview()
                                                }
                                                Text {
                                                    visible: protocolSendBar.isModbus
                                                    text: "功能码"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                AppComboBox {
                                                    id: frameFuncCombo
                                                    visible: protocolSendBar.isModbus
                                                    Layout.preferredWidth: 176
                                                    Layout.preferredHeight: 32
                                                    model: ["03 读保持寄存器", "04 读输入寄存器", "06 写单个寄存器", "10 写多个寄存器"]
                                                    onActivated: (index) => { window.refreshFramePreview() }
                                                }
                                                Text {
                                                    visible: protocolSendBar.isModbus
                                                    text: "起始地址"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                AppTextField {
                                                    id: frameStartInput
                                                    visible: protocolSendBar.isModbus
                                                    Layout.preferredWidth: 88
                                                    Layout.preferredHeight: 32
                                                    font.family: "Consolas"
                                                    text: "0x0000"
                                                    placeholderText: "0x0000 / 0"
                                                    onTextChanged: window.refreshFramePreview()
                                                }
                                                Text {
                                                    visible: protocolSendBar.isReadFunc
                                                    text: "数量"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                AppTextField {
                                                    id: frameQtyInput
                                                    visible: protocolSendBar.isReadFunc
                                                    Layout.preferredWidth: 52
                                                    Layout.preferredHeight: 32
                                                    font.family: "Consolas"
                                                    text: "4"
                                                    onTextChanged: window.refreshFramePreview()
                                                }
                                                Text {
                                                    visible: protocolSendBar.isWriteFunc
                                                    text: "写入值"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                AppTextField {
                                                    id: frameValuesInput
                                                    visible: protocolSendBar.isWriteFunc
                                                    Layout.fillWidth: true
                                                    Layout.minimumWidth: 110
                                                    Layout.preferredHeight: 32
                                                    font.family: "Consolas"
                                                    text: "0x1234"
                                                    placeholderText: "0x1234 或 0x1111, 0x2222"
                                                    onTextChanged: window.refreshFramePreview()
                                                }
                                                Item {
                                                    Layout.fillWidth: true
                                                    visible: protocolSendBar.isModbus && protocolSendBar.isReadFunc
                                                }
                                                AppButton {
                                                    label: "发送帧"
                                                    variant: "primary"
                                                    fontSize: 12
                                                    enabled: window.framePreviewOk && window.cur && window.cur.isOpen
                                                    onClicked: {
                                                        if (window.cur && window.framePreviewOk && window.frameWireHex !== "")
                                                            window.cur.sendHexBytes(window.frameWireHex)
                                                    }
                                                }
                                            }

                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 8
                                                Text {
                                                    text: "帧预览"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    text: window.framePreview !== "" ? window.framePreview : "—"
                                                    color: window.framePreviewOk ? pal.textMain : pal.red
                                                    font.family: window.framePreviewOk ? "Consolas" : "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                    elide: Text.ElideRight
                                                }
                                                Text {
                                                    visible: window.cur && !window.cur.isOpen
                                                    text: "串口未打开"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                            onLoaded: Qt.callLater(function() { window.syncAll() })
                        }

                        // ===== RTT 打印页 =====
                        Loader {
                            id: pgRttLoader
                            anchors.fill: parent
                            visible: window.currentTab === "rtt"
                            active: window.rttLoaded
                            sourceComponent: Component {
                                ColumnLayout {
                                    property alias c_rttList: rttList
                                    anchors.fill: parent
                                    visible: window.currentTab === "rtt"
                                    spacing: 0

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 38
                                        color: pal.bgBar

                                        Rectangle {
                                            anchors.bottom: parent.bottom
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 12
                                            spacing: 8
                                            Rectangle {
                                                width: 6
                                                height: 6
                                                radius: 3
                                                color: rttManager.connected ? pal.green : (rttManager.connecting ? pal.amber : pal.red)
                                            }
                                            Text {
                                                Layout.fillWidth: true
                                                text: rttManager.statusText
                                                color: pal.textSub
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                                elide: Text.ElideRight
                                            }
                                            AppButton {
                                                visible: rttManager.connected
                                                label: rttManager.paused ? "继续" : "暂停"
                                                onClicked: rttManager.paused = !rttManager.paused
                                            }
                                            AppButton {
                                                label: "保存日志"
                                                onClicked: rttSaveDialog.open()
                                            }
                                            AppButton {
                                                label: "保存会话"
                                                onClicked: rttSessionSaveDialog.open()
                                            }
                                            AppButton {
                                                label: "打开会话"
                                                onClicked: rttSessionOpenDialog.open()
                                            }
                                            AppButton {
                                                label: "清空"
                                                onClicked: rttManager.clear()
                                            }
                                        }
                                    }

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 36
                                        visible: rttManager.channels.length > 0
                                        color: pal.bgBar2

                                        Rectangle {
                                            anchors.bottom: parent.bottom
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 12
                                            anchors.rightMargin: 14
                                            spacing: 4
                                            Repeater {
                                                model: [-1].concat(rttManager.channels)
                                                delegate: Rectangle {
                                                    Layout.preferredHeight: 26
                                                    Layout.alignment: Qt.AlignVCenter
                                                    Layout.preferredWidth: tabLabel.implicitWidth + 26
                                                    radius: 6
                                                    readonly property bool active: rttManager.activeChannel === modelData
                                                    color: active ? pal.accentSoft : (rttTabHover.hovered ? pal.ghostHoverBg : "transparent")
                                                    HoverHandler { id: rttTabHover }
                                                    Text {
                                                        id: tabLabel
                                                        anchors.centerIn: parent
                                                        text: modelData < 0 ? "全部" : "CH" + modelData
                                                        color: active ? pal.accentText : pal.textSub
                                                        font.family: "Consolas"
                                                        font.pixelSize: 12
                                                    }
                                                    MouseArea {
                                                        anchors.fill: parent
                                                        cursorShape: Qt.PointingHandCursor
                                                        onClicked: rttManager.setActiveChannel(modelData)
                                                    }
                                                }
                                            }
                                            Item { Layout.fillWidth: true }
                                            Text {
                                                text: rttManager.logModel.count + " 行"
                                                color: pal.textMuted
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                        }
                                    }

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        color: pal.bgLog

                                        ListView {
                                            id: rttList
                                            anchors.fill: parent
                                            anchors.leftMargin: 14
                                            anchors.rightMargin: 14
                                            anchors.topMargin: 8
                                            anchors.bottomMargin: 8
                                            clip: true
                                            spacing: 1
                                            model: rttManager.logModel
                                            boundsBehavior: Flickable.StopAtBounds
                                            ScrollBar.vertical: ScrollBar {
                                                policy: ScrollBar.AsNeeded
                                                contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                            }
                                            onCountChanged: if (rttManager.autoScroll && !rttManager.paused) positionViewAtEnd()

                                            delegate: Rectangle {
                                                width: rttList.width
                                                height: rttRow.implicitHeight + 6
                                                color: "transparent"

                                                RowLayout {
                                                    id: rttRow
                                                    anchors.left: parent.left
                                                    anchors.right: parent.right
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    spacing: 10

                                                    Text {
                                                        visible: rttManager.showTimestamp
                                                        text: model.time
                                                        color: window.pal.textFaint
                                                        font.family: "Consolas"
                                                        font.pixelSize: 11
                                                        Layout.alignment: Qt.AlignTop
                                                    }
                                                    Rectangle {
                                                        visible: rttManager.activeChannel < 0
                                                        Layout.alignment: Qt.AlignTop
                                                        Layout.preferredHeight: 18
                                                        Layout.preferredWidth: tagText.implicitWidth + 12
                                                        radius: 4
                                                        color: model.channel >= 0 ? window.pal.accentSoft : (model.channel === -2 ? window.pal.greenSoftBg : window.pal.bgBar2)
                                                        border.width: 1
                                                        border.color: model.channel >= 0 ? window.pal.accentBorder : (model.channel === -2 ? window.pal.greenSoftBorder : window.pal.borderSoft)
                                                        Text {
                                                            id: tagText
                                                            anchors.centerIn: parent
                                                            text: model.tag
                                                            color: model.channel >= 0 ? window.pal.accentText : (model.channel === -2 ? window.pal.greenSoftText : window.pal.textSub)
                                                            font.family: "Consolas"
                                                            font.pixelSize: 10
                                                        }
                                                    }
                                                    Text {
                                                        Layout.fillWidth: true
                                                        text: (model.richText && model.richText.length > 0) ? model.richText : model.text
                                                        color: window.levelColor(model.level)
                                                        font.family: "Consolas"
                                                        font.pixelSize: 12
                                                        wrapMode: Text.Wrap
                                                        textFormat: (model.richText && model.richText.length > 0) ? Text.RichText : Text.PlainText
                                                    }
                                                }
                                            }
                                        }

                                        Text {
                                            anchors.centerIn: parent
                                            visible: rttManager.logModel.count === 0
                                            text: rttManager.connected ? "等待 RTT 输出..." : "点击左侧「连接 RTT」开始接收，或运行 --demo 查看示例"
                                            color: pal.textMuted
                                            font.family: "Microsoft YaHei UI"
                                            font.pixelSize: 13
                                        }
                                    }

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 56
                                        color: pal.bgSend

                                        Rectangle {
                                            anchors.top: parent.top
                                            width: parent.width
                                            height: 1
                                            color: pal.borderMain
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 14
                                            anchors.rightMargin: 14
                                            spacing: 10
                                            AppTextField {
                                                id: rttSendInput
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 34
                                                placeholderText: "向 RTT 下行通道发送..."
                                                onAccepted: {
                                                    rttManager.write(text, rttNewlineCheck.checked)
                                                    text = ""
                                                }
                                            }
                                            AppCheckBox {
                                                id: rttNewlineCheck
                                                text: "追加换行"
                                                checked: true
                                            }
                                            AppButton {
                                                variant: "primary"
                                                label: "发送"
                                                glyph: "\uE724"
                                                onClicked: {
                                                    rttManager.write(rttSendInput.text, rttNewlineCheck.checked)
                                                    rttSendInput.text = ""
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                            onLoaded: Qt.callLater(function() { window.applyTabEnter() })
                        }

                        // ===== FreeRTOS / SystemView 页 =====
                        // 窗口较矮时可整页上下滚动（同左侧配置栏）；窗口够高时内容自动撑满
                        Loader {
                            id: pgFreertosLoader
                            anchors.fill: parent
                            visible: window.currentTab === "freertos"
                            active: window.freertosLoaded
                            sourceComponent: Component {
                                ScrollView {
                                    property alias c_svEventsList: svEventsList
                                    property alias c_timelineCanvas: timelineCanvas
                                    id: freeScroll
                                    anchors.fill: parent
                                    visible: window.currentTab === "freertos"
                                    clip: true
                                    contentWidth: availableWidth
                                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                                    ScrollBar.vertical: ScrollBar {
                                        policy: ScrollBar.AsNeeded
                                        contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                    }

                                    ColumnLayout {
                                        width: freeScroll.availableWidth
                                        height: Math.max(freeScroll.availableHeight, implicitHeight)
                                        spacing: 0

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 38
                                        color: pal.bgBar

                                        Rectangle {
                                            anchors.bottom: parent.bottom
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 12
                                            spacing: 12
                                            Rectangle {
                                                width: 6
                                                height: 6
                                                radius: 3
                                                color: freeRtosManager.connected ? pal.green : (freeRtosManager.connecting ? pal.amber : pal.red)
                                            }
                                            Text {
                                                Layout.fillWidth: true
                                                text: freeRtosManager.statusText
                                                color: pal.textSub
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                                elide: Text.ElideRight
                                            }
                                            Text {
                                                text: "任务 " + freeRtosManager.taskCount
                                                color: pal.textSub
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                            Text {
                                                text: "切换 " + freeRtosManager.switchCount
                                                color: pal.textSub
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                            Text {
                                                text: "事件 " + freeRtosManager.eventTotal
                                                color: pal.textSub
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                            }
                                            Text {
                                                text: "运行 " + window.fmtMs(freeRtosManager.runTimeMs)
                                                color: pal.textSub
                                                font.family: "Consolas"
                                                font.pixelSize: 11
                                            }
                                            AppButton {
                                                visible: freeRtosManager.connected
                                                label: freeRtosManager.paused ? "继续" : "暂停"
                                                onClicked: freeRtosManager.paused = !freeRtosManager.paused
                                            }
                                            AppButton {
                                                label: "保存会话"
                                                onClicked: svSessionSaveDialog.open()
                                            }
                                            AppButton {
                                                label: "打开会话"
                                                onClicked: svSessionOpenDialog.open()
                                            }
                                            AppButton {
                                                label: "导出 CSV"
                                                onClicked: svExportDialog.open()
                                            }
                                            AppButton {
                                                label: "清空"
                                                onClicked: freeRtosManager.clear()
                                            }
                                        }
                                    }

                                    // 时间轴
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: window.svTimelineHeight
                                        color: pal.bgLog

                                        Item {
                                            id: timelineHeader
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            height: 32

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 16
                                                anchors.rightMargin: 16
                                                spacing: 8
                                                Rectangle { width: 3; height: 13; radius: 1.5; color: pal.accent }
                                                Text {
                                                    text: "时间轴"
                                                    color: pal.textMain
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 12
                                                    font.weight: Font.DemiBold
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    text: (freeRtosManager.follow ? "跟随最新 · 窗口 " : "历史视图 · 窗口 ")
                                                          + window.fmtMs(Math.max(1, freeRtosManager.viewEndMs - freeRtosManager.viewStartMs))
                                                          + " · 非空闲 CPU " + freeRtosManager.cpuLoad.toFixed(1) + "%"
                                                          + (freeRtosManager.sysDesc.length > 0 ? " · " + freeRtosManager.sysDesc : "")
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                    elide: Text.ElideRight
                                                }
                                                Text {
                                                    text: "滚轮缩放 · 拖动平移 · 双击复位"
                                                    color: pal.textFaint
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                            }
                                        }

                                        Canvas {
                                            id: timelineCanvas
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: timelineHeader.bottom
                                            anchors.bottom: parent.bottom
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 16
                                            anchors.bottomMargin: 10
                                            renderStrategy: Canvas.Cooperative
                                            onPaint: {
                                                var ctx = getContext("2d")
                                                ctx.clearRect(0, 0, width, height)
                                                var pal = window.pal
                                                var rows = freeRtosManager.timelineRows
                                                var vs = freeRtosManager.viewStartMs
                                                var ve = freeRtosManager.viewEndMs
                                                var span = Math.max(1, ve - vs)
                                                var labelW = 96
                                                var top = 4
                                                var bottomPad = 18
                                                var plotW = width - labelW
                                                var plotH = height - top - bottomPad
                                                if (plotW <= 10 || plotH <= 10)
                                                    return

                                                ctx.lineWidth = 1
                                                ctx.strokeStyle = pal.borderSoft
                                                for (var g = 0; g <= 4; g++) {
                                                    var gx = labelW + plotW * g / 4
                                                    ctx.beginPath()
                                                    ctx.moveTo(gx, top)
                                                    ctx.lineTo(gx, top + plotH)
                                                    ctx.stroke()
                                                }
                                                ctx.fillStyle = pal.textFaint
                                                ctx.font = "10px Consolas"
                                                for (var g2 = 0; g2 <= 4; g2++) {
                                                    var tms = vs + span * g2 / 4
                                                    var tx = labelW + plotW * g2 / 4
                                                    var label = tms.toFixed(0) + " ms"
                                                    if (g2 === 0) tx += 2
                                                    else if (g2 === 4) tx -= 44
                                                    else tx -= 18
                                                    ctx.fillText(label, tx, height - 4)
                                                }

                                                if (rows.length === 0) {
                                                    ctx.fillStyle = pal.textMuted
                                                    ctx.font = "12px 'Microsoft YaHei UI'"
                                                    ctx.fillText("等待 SystemView 数据... 点击左侧「连接 J-Link」开始采集，或运行 --demo 查看示例", labelW + 6, top + plotH / 2)
                                                    return
                                                }

                                                var rowH = Math.min(26, plotH / rows.length)
                                                var barH = Math.max(6, rowH - 6)
                                                for (var r = 0; r < rows.length; r++) {
                                                    var row = rows[r]
                                                    var y = top + r * rowH
                                                    ctx.fillStyle = row.isIdle ? pal.textMuted : pal.textSub
                                                    ctx.font = "11px 'Microsoft YaHei UI'"
                                                    var nm = String(row.name)
                                                    if (nm.length > 11) nm = nm.substring(0, 10) + "…"
                                                    ctx.fillText(nm, 0, y + rowH * 0.7)

                                                    ctx.fillStyle = pal.bgCard2
                                                    ctx.fillRect(labelW, y + 2, plotW, barH)

                                                    var segs = row.segments
                                                    ctx.fillStyle = row.color
                                                    for (var s = 0; s < segs.length; s++) {
                                                        var sg = segs[s]
                                                        var x0 = labelW + (sg.startMs - vs) / span * plotW
                                                        var x1 = labelW + (sg.endMs - vs) / span * plotW
                                                        var w = Math.max(1.5, x1 - x0)
                                                        ctx.fillRect(x0, y + 2, w, barH)
                                                    }
                                                }
                                            }
                                        }

                                        MouseArea {
                                            id: timelineMouse
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: timelineHeader.bottom
                                            anchors.bottom: parent.bottom
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 16
                                            anchors.bottomMargin: 10
                                            hoverEnabled: true
                                            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                            property real pressX: 0
                                            property real pressStartMs: 0
                                            property real pressSpanMs: 1
                                            onPressed: (mouse) => {
                                                pressX = mouse.x
                                                pressStartMs = freeRtosManager.viewStartMs
                                                pressSpanMs = Math.max(1, freeRtosManager.viewEndMs - freeRtosManager.viewStartMs)
                                            }
                                            onPositionChanged: (mouse) => {
                                                if (!pressed) return
                                                var plotW = Math.max(20, width - 96)
                                                var dx = mouse.x - pressX
                                                freeRtosManager.panTimeline(pressStartMs - dx * pressSpanMs / plotW)
                                            }
                                            onWheel: (wheel) => {
                                                var plotW = Math.max(20, width - 96)
                                                var frac = Math.max(0, Math.min(1, (wheel.x - 96) / plotW))
                                                freeRtosManager.zoomTimeline(wheel.angleDelta.y > 0 ? 0.8 : 1.25, frac)
                                            }
                                            onDoubleClicked: freeRtosManager.resetTimelineView()
                                        }
                                    }

                                    // 时间轴 / 任务详情 分隔条
                                    Item {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 6
                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            height: window.resizingSvTimeline || svResize1Drag.containsMouse ? 2 : 1
                                            color: window.resizingSvTimeline || svResize1Drag.containsMouse ? pal.accent : pal.borderMain
                                        }
                                        MouseArea {
                                            id: svResize1Drag
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.SplitVCursor
                                            property real startContentY: 0
                                            property real startTimeline: 0
                                            property real startTasks: 0
                                            onPressed: (mouse) => {
                                                startContentY = mapToItem(window.contentItem, mouse.x, mouse.y).y
                                                startTimeline = window.svTimelineHeight
                                                startTasks = window.svTasksHeight
                                                window.resizingSvTimeline = true
                                            }
                                            onPositionChanged: (mouse) => {
                                                if (!pressed) return
                                                var curY = mapToItem(window.contentItem, mouse.x, mouse.y).y
                                                var delta = curY - startContentY
                                                var nt = Math.round(Math.max(120, Math.min(420, startTimeline + delta)))
                                                var applied = nt - startTimeline
                                                window.svTimelineHeight = nt
                                                window.svTasksHeight = Math.round(Math.max(140, Math.min(480, startTasks - applied)))
                                            }
                                            onReleased: {
                                                window.resizingSvTimeline = false
                                                serialManager.saveUiSizes(window.sidebarWidth, window.sendAreaHeight, window.svTimelineHeight, window.svTasksHeight, window.svEventsHeight)
                                            }
                                            onCanceled: window.resizingSvTimeline = false
                                        }
                                    }

                                    // 任务详情
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: window.svTasksHeight
                                        color: pal.bgCard

                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            height: 32
                                            color: pal.bgBar2

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 16
                                                anchors.rightMargin: 16
                                                spacing: 8
                                                Rectangle { width: 3; height: 13; radius: 1.5; color: pal.accent }
                                                Text {
                                                    text: "任务详情"
                                                    color: pal.textMain
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 12
                                                    font.weight: Font.DemiBold
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    text: "任务数 " + freeRtosManager.taskCount + " · CPU 占用按最近 300 ms 窗口统计"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                    elide: Text.ElideRight
                                                }
                                            }
                                        }

                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.topMargin: 32
                                            height: 28
                                            color: pal.bgBar

                                            Item {
                                                id: svTaskHeader
                                                anchors.fill: parent
                                                readonly property var cols: window.svTaskCols(svTasksList.width)
                                                Text { x: svTaskHeader.cols.nameX; width: svTaskHeader.cols.nameW; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignHCenter; text: "名称"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svTaskHeader.cols.stateX; width: svTaskHeader.cols.stateW; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignHCenter; text: "状态"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svTaskHeader.cols.prioX; width: svTaskHeader.cols.prioW; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignHCenter; text: "优先级"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svTaskHeader.cols.stackX; width: svTaskHeader.cols.stackW; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignHCenter; text: "剩余 / 总栈"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svTaskHeader.cols.actX; width: svTaskHeader.cols.actW; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignHCenter; text: "激活次数"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svTaskHeader.cols.execX; width: svTaskHeader.cols.execW; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignHCenter; text: "总运行时间"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svTaskHeader.cols.cpuX; width: svTaskHeader.cols.cpuW; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignHCenter; text: "CPU 占用 (最近窗口)"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                            }
                                        }

                                        ListView {
                                            id: svTasksList
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.topMargin: 60
                                            anchors.bottom: parent.bottom
                                            clip: true
                                            model: freeRtosManager.tasks
                                            boundsBehavior: Flickable.StopAtBounds
                                            ScrollBar.vertical: ScrollBar {
                                                policy: ScrollBar.AsNeeded
                                                contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                            }

                                            delegate: Rectangle {
                                                id: svTaskRow
                                                width: svTasksList.width
                                                height: 30
                                                readonly property var cols: window.svTaskCols(width)
                                                color: svTaskHover.hovered ? window.pal.bgBar2 : "transparent"
                                                HoverHandler { id: svTaskHover }
                                                Rectangle {
                                                    anchors.bottom: parent.bottom
                                                    width: parent.width
                                                    height: 1
                                                    color: window.pal.borderSoft
                                                    opacity: 0.55
                                                }
                                                Item {
                                                    anchors.fill: parent

                                                    Item {
                                                        id: svNameCell
                                                        x: svTaskRow.cols.nameX
                                                        width: svTaskRow.cols.nameW
                                                        height: parent.height
                                                        Row {
                                                            anchors.centerIn: parent
                                                            spacing: 7
                                                            Rectangle {
                                                                width: 8
                                                                height: 8
                                                                radius: 4
                                                                anchors.verticalCenter: parent.verticalCenter
                                                                color: modelData.color
                                                            }
                                                            Text {
                                                                width: Math.min(implicitWidth, Math.max(30, svNameCell.width - 24))
                                                                anchors.verticalCenter: parent.verticalCenter
                                                                text: modelData.name
                                                                color: modelData.isIdle ? window.pal.textMuted : window.pal.textMain
                                                                font.family: "Microsoft YaHei UI"
                                                                font.pixelSize: 12
                                                                elide: Text.ElideRight
                                                            }
                                                        }
                                                    }
                                                    Text {
                                                        x: svTaskRow.cols.stateX
                                                        width: svTaskRow.cols.stateW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        horizontalAlignment: Text.AlignHCenter
                                                        text: modelData.stateText
                                                        color: modelData.state === "running" ? window.pal.green : (modelData.state === "blocked" ? window.pal.amber : window.pal.textSub)
                                                        font.family: "Microsoft YaHei UI"
                                                        font.pixelSize: 11
                                                    }
                                                    Text {
                                                        x: svTaskRow.cols.prioX
                                                        width: svTaskRow.cols.prioW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        horizontalAlignment: Text.AlignHCenter
                                                        text: modelData.prio
                                                        color: window.pal.textSub
                                                        font.family: "Consolas"
                                                        font.pixelSize: 11
                                                    }
                                                    Text {
                                                        x: svTaskRow.cols.stackX
                                                        width: svTaskRow.cols.stackW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        horizontalAlignment: Text.AlignHCenter
                                                        text: modelData.hasStack ? (modelData.stackRemain + " / " + modelData.stackTotal) : "—"
                                                        color: window.pal.textSub
                                                        font.family: "Consolas"
                                                        font.pixelSize: 11
                                                    }
                                                    Text {
                                                        x: svTaskRow.cols.actX
                                                        width: svTaskRow.cols.actW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        horizontalAlignment: Text.AlignHCenter
                                                        text: String(modelData.activations)
                                                        color: window.pal.textSub
                                                        font.family: "Consolas"
                                                        font.pixelSize: 11
                                                    }
                                                    Text {
                                                        x: svTaskRow.cols.execX
                                                        width: svTaskRow.cols.execW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        horizontalAlignment: Text.AlignHCenter
                                                        text: window.fmtMs(modelData.execMs)
                                                        color: window.pal.textSub
                                                        font.family: "Consolas"
                                                        font.pixelSize: 11
                                                    }
                                                    Item {
                                                        id: svCpuCell
                                                        x: svTaskRow.cols.cpuX
                                                        width: svTaskRow.cols.cpuW
                                                        height: parent.height
                                                        Row {
                                                            anchors.centerIn: parent
                                                            spacing: 8
                                                            Rectangle {
                                                                width: Math.max(48, Math.min(120, svCpuCell.width - 86))
                                                                height: 6
                                                                radius: 3
                                                                anchors.verticalCenter: parent.verticalCenter
                                                                color: window.pal.borderSoft
                                                                Rectangle {
                                                                    width: Math.max(0, Math.min(1, modelData.cpu / 100)) * parent.width
                                                                    height: parent.height
                                                                    radius: 3
                                                                    color: modelData.isIdle ? window.pal.textMuted : window.pal.accent
                                                                }
                                                            }
                                                            Text {
                                                                anchors.verticalCenter: parent.verticalCenter
                                                                text: modelData.cpu.toFixed(1) + "%"
                                                                color: window.pal.textSub
                                                                font.family: "Consolas"
                                                                font.pixelSize: 11
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        Text {
                                            anchors.centerIn: parent
                                            visible: svTasksList.count === 0
                                            text: "暂无任务数据"
                                            color: pal.textMuted
                                            font.family: "Microsoft YaHei UI"
                                            font.pixelSize: 12
                                        }
                                    }

                                    // 任务详情 / 事件列表 分隔条
                                    Item {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 6
                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            height: window.resizingSvTasks || svResize2Drag.containsMouse ? 2 : 1
                                            color: window.resizingSvTasks || svResize2Drag.containsMouse ? pal.accent : pal.borderMain
                                        }
                                        MouseArea {
                                            id: svResize2Drag
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.SplitVCursor
                                            property real startContentY: 0
                                            property real startTasks: 0
                                            onPressed: (mouse) => {
                                                startContentY = mapToItem(window.contentItem, mouse.x, mouse.y).y
                                                startTasks = window.svTasksHeight
                                                window.resizingSvTasks = true
                                            }
                                            onPositionChanged: (mouse) => {
                                                if (!pressed) return
                                                var curY = mapToItem(window.contentItem, mouse.x, mouse.y).y
                                                var delta = curY - startContentY
                                                window.svTasksHeight = Math.round(Math.max(140, Math.min(480, startTasks + delta)))
                                            }
                                            onReleased: {
                                                window.resizingSvTasks = false
                                                serialManager.saveUiSizes(window.sidebarWidth, window.sendAreaHeight, window.svTimelineHeight, window.svTasksHeight, window.svEventsHeight)
                                            }
                                            onCanceled: window.resizingSvTasks = false
                                        }
                                    }

                                    // 事件列表
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        Layout.minimumHeight: window.svEventsHeight
                                        Layout.preferredHeight: window.svEventsHeight
                                        color: pal.bgLog

                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            height: 32
                                            color: pal.bgBar2

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 16
                                                anchors.rightMargin: 16
                                                spacing: 8
                                                Rectangle { width: 3; height: 13; radius: 1.5; color: pal.accent }
                                                Text {
                                                    text: "事件列表"
                                                    color: pal.textMain
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 12
                                                    font.weight: Font.DemiBold
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    text: "最近 " + svEventsList.count + " 条 / 共 " + freeRtosManager.eventTotal + " 条"
                                                    color: pal.textMuted
                                                    font.family: "Microsoft YaHei UI"
                                                    font.pixelSize: 11
                                                }
                                            }
                                        }

                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.topMargin: 32
                                            height: 28
                                            color: pal.bgBar

                                            Item {
                                                id: svEventHeader
                                                anchors.fill: parent
                                                readonly property var cols: window.svEventCols(svEventsList.width)
                                                Text { x: svEventHeader.cols.idxX; width: svEventHeader.cols.idxW; anchors.verticalCenter: parent.verticalCenter; text: "#"; color: pal.textMuted; font.family: "Consolas"; font.pixelSize: 11 }
                                                Text { x: svEventHeader.cols.timeX; width: svEventHeader.cols.timeW; anchors.verticalCenter: parent.verticalCenter; text: "时间"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svEventHeader.cols.ctxX; width: svEventHeader.cols.ctxW; anchors.verticalCenter: parent.verticalCenter; text: "上下文"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svEventHeader.cols.evtX; width: svEventHeader.cols.evtW; anchors.verticalCenter: parent.verticalCenter; text: "事件"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svEventHeader.cols.resX; width: svEventHeader.cols.resW; anchors.verticalCenter: parent.verticalCenter; text: "资源"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                Text { x: svEventHeader.cols.detailX; width: svEventHeader.cols.detailW; anchors.verticalCenter: parent.verticalCenter; text: "详情"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                            }
                                        }

                                        ListView {
                                            id: svEventsList
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.topMargin: 60
                                            anchors.bottom: parent.bottom
                                            clip: true
                                            model: freeRtosManager.eventModel
                                            boundsBehavior: Flickable.StopAtBounds
                                            ScrollBar.vertical: ScrollBar {
                                                policy: ScrollBar.AsNeeded
                                                contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                            }

                                            delegate: Rectangle {
                                                id: svEventRow
                                                width: svEventsList.width
                                                height: 28
                                                readonly property var cols: window.svEventCols(width)
                                                color: index % 2 === 0 ? "transparent" : window.pal.bgBar2
                                                Item {
                                                    anchors.fill: parent
                                                    Text {
                                                        x: svEventRow.cols.idxX
                                                        width: svEventRow.cols.idxW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: String(model.eventIndex)
                                                        color: window.pal.textFaint
                                                        font.family: "Consolas"
                                                        font.pixelSize: 11
                                                    }
                                                    Text {
                                                        x: svEventRow.cols.timeX
                                                        width: svEventRow.cols.timeW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: window.fmtMs(model.timeMs)
                                                        color: window.pal.textSub
                                                        font.family: "Consolas"
                                                        font.pixelSize: 11
                                                    }
                                                    Text {
                                                        x: svEventRow.cols.ctxX
                                                        width: svEventRow.cols.ctxW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: model.context
                                                        color: window.pal.textMain
                                                        font.family: "Microsoft YaHei UI"
                                                        font.pixelSize: 11
                                                        elide: Text.ElideRight
                                                    }
                                                    Row {
                                                        x: svEventRow.cols.evtX
                                                        width: svEventRow.cols.evtW
                                                        height: parent.height
                                                        spacing: 6
                                                        Rectangle {
                                                            width: 6
                                                            height: 6
                                                            radius: 3
                                                            anchors.verticalCenter: parent.verticalCenter
                                                            color: window.svKindColor(model.kind)
                                                        }
                                                        Text {
                                                            width: Math.max(20, parent.width - 12)
                                                            anchors.verticalCenter: parent.verticalCenter
                                                            text: model.event
                                                            color: window.pal.textSub
                                                            font.family: "Microsoft YaHei UI"
                                                            font.pixelSize: 11
                                                            elide: Text.ElideRight
                                                        }
                                                    }
                                                    Text {
                                                        x: svEventRow.cols.resX
                                                        width: svEventRow.cols.resW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: model.resource
                                                        color: window.pal.textSub
                                                        font.family: "Microsoft YaHei UI"
                                                        font.pixelSize: 11
                                                        elide: Text.ElideRight
                                                    }
                                                    Text {
                                                        x: svEventRow.cols.detailX
                                                        width: svEventRow.cols.detailW
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: model.detail
                                                        color: window.pal.textMuted
                                                        font.family: "Microsoft YaHei UI"
                                                        font.pixelSize: 11
                                                        elide: Text.ElideRight
                                                    }
                                                }
                                            }
                                        }

                                        Text {
                                            anchors.centerIn: parent
                                            visible: svEventsList.count === 0
                                            text: "暂无事件"
                                            color: pal.textMuted
                                            font.family: "Microsoft YaHei UI"
                                            font.pixelSize: 12
                                        }
                                    }
                                    }
                                }
                            }
                            onLoaded: Qt.callLater(function() { window.applyTabEnter() })
                        }

                        // ===== 逻辑分析仪页 =====
                        Loader {
                            id: pgLogicLoader
                            anchors.fill: parent
                            visible: window.currentTab === "logic"
                            active: window.logicLoaded
                            sourceComponent: Component {
                                ColumnLayout {
                                    property alias c_logicChannelPopup: logicChannelPopup
                                    property alias c_logicUartBaudCombo: logicUartBaudCombo
                                    property alias c_logicUartEncCombo: logicUartEncCombo
                                    property alias c_logicUartFmtCombo: logicUartFmtCombo
                                    property alias c_logicModbusBaudCombo: logicModbusBaudCombo
                                    property alias c_logicModbusFmtCombo: logicModbusFmtCombo
                                    property alias c_logicCanBaudCombo: logicCanBaudCombo
                                    property alias c_logicLinBaudCombo: logicLinBaudCombo
                                    property alias c_logicHdlcBaudCombo: logicHdlcBaudCombo
                                    property alias c_logicI2sWordCombo: logicI2sWordCombo
                                    property alias c_logicI2sFormatCombo: logicI2sFormatCombo
                                    property alias c_logicSpiModeCombo: logicSpiModeCombo
                                    anchors.fill: parent
                                    visible: window.currentTab === "logic"
                                    spacing: 0

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 38
                                        color: pal.bgBar

                                        Rectangle {
                                            anchors.bottom: parent.bottom
                                            width: parent.width
                                            height: 1
                                            color: pal.borderSoft
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 12
                                            spacing: 8
                                            Rectangle {
                                                width: 6
                                                height: 6
                                                radius: 3
                                                color: logicManager.capturing ? pal.amber : (logicManager.deviceFound ? pal.green : pal.red)
                                            }
                                            Text {
                                                Layout.fillWidth: true
                                                text: logicManager.statusText
                                                color: pal.textSub
                                                font.family: "Microsoft YaHei UI"
                                                font.pixelSize: 11
                                                elide: Text.ElideRight
                                            }
                                            Text {
                                                visible: logicManager.sampleCount > 0
                                                text: logicManager.sampleCount + " 样本"
                                                color: pal.textMuted
                                                font.family: "Consolas"
                                                font.pixelSize: 11
                                            }
                                            AppButton {
                                                label: "自适应"
                                                onClicked: logicWave.fitRows()
                                            }
                                            AppButton {
                                                label: "添加标线"
                                                enabled: logicManager.sampleCount > 0
                                                onClicked: {
                                                    if (logicWave.placingMarkers) logicWave.cancelPlacement()
                                                    else logicWave.addMarkers()
                                                }
                                            }
                                            AppButton {
                                                label: "清空"
                                                enabled: !logicManager.capturing
                                                onClicked: logicManager.clear()
                                            }
                                            AppButton {
                                                label: "导出 CSV"
                                                onClicked: logicExportDialog.open()
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        spacing: 0

                                        // 波形区
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            color: pal.bgLog
                                            clip: true

                                            LogicWaveItem {
                                                id: logicWave
                                                anchors.fill: parent
                                                logic: logicManager
                                                colors: pal
                                                onChannelMenuRequested: (channel, px, py) => window.openLogicChannelMenu(channel, px, py)
                                            }

                                            Shortcut {
                                                sequences: ["Esc"]
                                                enabled: logicWave.placingMarkers
                                                onActivated: logicWave.cancelPlacement()
                                            }

                                            // Logic 风格测量信息卡：指标 / 可编辑注释 / 颜色 / 删除
                                            Repeater {
                                                model: logicWave.measurements
                                                delegate: Item {
                                                    id: measureCard
                                                    readonly property var meas: modelData
                                                    visible: meas.expanded === true
                                                    x: meas.cardX
                                                    y: meas.cardY
                                                    width: meas.cardW
                                                    height: meas.cardH
                                                    z: 20

                                                    Rectangle {
                                                        anchors.fill: parent
                                                        radius: 8
                                                        color: pal.bgCard
                                                        border.width: 1
                                                        border.color: pal.borderLight
                                                        MouseArea { anchors.fill: parent }
                                                    }

                                                    ColumnLayout {
                                                        anchors.fill: parent
                                                        anchors.leftMargin: 12
                                                        anchors.rightMargin: 10
                                                        anchors.topMargin: 9
                                                        anchors.bottomMargin: 8
                                                        spacing: 5

                                                        GridLayout {
                                                            Layout.fillWidth: true
                                                            columns: 4
                                                            columnSpacing: 8
                                                            rowSpacing: 2

                                                            Text { text: "ΔT"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: measureCard.meas.dtText; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: "占空比"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: measureCard.meas.dutyText; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }

                                                            Text { textFormat: Text.RichText; text: "N<sub>rising</sub>"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: "" + measureCard.meas.nRising; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { textFormat: Text.RichText; text: "N<sub>falling</sub>"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: "" + measureCard.meas.nFalling; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }

                                                            Text { textFormat: Text.RichText; text: "f<sub>max</sub>"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: measureCard.meas.fMax; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { textFormat: Text.RichText; text: "f<sub>min</sub>"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: measureCard.meas.fMin; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }

                                                            Text { textFormat: Text.RichText; text: "T<sub>std</sub>"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: measureCard.meas.tStd; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { textFormat: Text.RichText; text: "f<sub>mean</sub>"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: measureCard.meas.fMean; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }

                                                            Text { text: "脉宽 min"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: measureCard.meas.pwMinText; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: "脉宽 max"; color: pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.preferredWidth: 58; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                            Text { text: measureCard.meas.pwMaxText; color: pal.textMain; font.family: "Consolas"; font.pixelSize: 11; Layout.preferredWidth: 92; Layout.preferredHeight: 18; verticalAlignment: Text.AlignVCenter }
                                                        }

                                                        AppTextField {
                                                            Layout.fillWidth: true
                                                            Layout.preferredHeight: 26
                                                            font.pixelSize: 10
                                                            leftPadding: 8
                                                            rightPadding: 8
                                                            placeholderText: "Comment here"
                                                            text: measureCard.meas.comment
                                                            onEditingFinished: logicWave.setMarkerComment(measureCard.meas.index, text)
                                                        }

                                                        RowLayout {
                                                            Layout.fillWidth: true
                                                            spacing: 5
                                                            Repeater {
                                                                model: ["#EC4899", "#10B981", "#3B82F6", "#EF4444", "#8B5CF6"]
                                                                delegate: Rectangle {
                                                                    width: 16
                                                                    height: 16
                                                                    radius: 4
                                                                    color: modelData
                                                                    border.width: measureCard.meas.colorIndex === index ? 2 : 0
                                                                    border.color: pal.textMain
                                                                    Text {
                                                                        anchors.centerIn: parent
                                                                        visible: measureCard.meas.colorIndex === index
                                                                        text: "\uE73E"
                                                                        color: pal.textMain
                                                                        font.family: "Segoe MDL2 Assets"
                                                                        font.pixelSize: 8
                                                                    }
                                                                    MouseArea {
                                                                        anchors.fill: parent
                                                                        cursorShape: Qt.PointingHandCursor
                                                                        onClicked: logicWave.setMarkerColor(measureCard.meas.index, index)
                                                                    }
                                                                }
                                                            }
                                                            Item { Layout.fillWidth: true }
                                                            Rectangle {
                                                                width: 22
                                                                height: 22
                                                                radius: 4
                                                                color: trashHover.hovered ? pal.redSoftBg : "transparent"
                                                                HoverHandler { id: trashHover }
                                                                Text {
                                                                    anchors.centerIn: parent
                                                                    text: "\uE74D"
                                                                    color: trashHover.hovered ? pal.red : pal.textSub
                                                                    font.family: "Segoe MDL2 Assets"
                                                                    font.pixelSize: 12
                                                                }
                                                                MouseArea {
                                                                    anchors.fill: parent
                                                                    cursorShape: Qt.PointingHandCursor
                                                                    onClicked: logicWave.removeMarkerSet(measureCard.meas.index)
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }

                                            Rectangle {
                                                visible: logicManager.capturing
                                                anchors.right: zoomPill.left
                                                anchors.rightMargin: 8
                                                anchors.bottom: parent.bottom
                                                anchors.bottomMargin: 10
                                                height: 24
                                                radius: 6
                                                color: pal.bgCard
                                                border.width: 1
                                                border.color: pal.borderMain
                                                Text {
                                                    anchors.centerIn: parent
                                                    leftPadding: 10
                                                    rightPadding: 10
                                                    text: "已采集 " + logicManager.durationMs.toFixed(1) + " ms"
                                                    color: pal.textSub
                                                    font.family: "Consolas"
                                                    font.pixelSize: 11
                                                }
                                            }

                                            // 波形区右下角浮动缩放控件（放大 / 自适应 / 缩小）
                                            Rectangle {
                                                id: zoomPill
                                                visible: logicManager.sampleCount > 0
                                                anchors.right: parent.right
                                                anchors.bottom: parent.bottom
                                                anchors.margins: 10
                                                height: 28
                                                width: zoomRow.implicitWidth + 10
                                                radius: 8
                                                color: pal.bgCard
                                                border.width: 1
                                                border.color: pal.borderMain

                                                Row {
                                                    id: zoomRow
                                                    anchors.centerIn: parent
                                                    spacing: 2
                                                    Repeater {
                                                        model: [ { t: "−", tip: "缩小" }, { t: "适应", tip: "自适应显示" }, { t: "＋", tip: "放大" } ]
                                                        delegate: Rectangle {
                                                            width: modelData.t.length > 1 ? 42 : 28
                                                            height: 22
                                                            radius: 5
                                                            color: zmHover.hovered ? window.pal.ghostHoverBg : "transparent"
                                                            HoverHandler { id: zmHover }
                                                            Text {
                                                                anchors.centerIn: parent
                                                                text: modelData.t
                                                                color: window.pal.textSub
                                                                font.family: "Microsoft YaHei UI"
                                                                font.pixelSize: 11
                                                            }
                                                            MouseArea {
                                                                anchors.fill: parent
                                                                cursorShape: Qt.PointingHandCursor
                                                                onClicked: {
                                                                    if (index === 0) logicWave.zoomOut()
                                                                    else if (index === 1) logicWave.zoomFit()
                                                                    else logicWave.zoomIn()
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }

                                            // 波形区右键菜单：通道设置（触发 / 解码）或背景视图菜单
                                            Popup {
                                                id: logicChannelPopup
                                                property int channel: -1
                                                width: 292
                                                padding: 0
                                                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                                                function adjustPosition() {
                                                    x = Math.max(8, Math.min(x, logicWave.width - width - 8))
                                                    y = Math.max(8, Math.min(y, logicWave.height - height - 8))
                                                }
                                                background: Rectangle {
                                                    color: window.pal.bgCard
                                                    border.color: window.pal.borderLight
                                                    border.width: 1
                                                    radius: 10
                                                }
                                                contentItem: ColumnLayout {
                                                    spacing: 0

                                                    Rectangle {
                                                        Layout.fillWidth: true
                                                        Layout.preferredHeight: 34
                                                        color: "transparent"
                                                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: window.pal.borderSoft }
                                                        RowLayout {
                                                            anchors.fill: parent
                                                            anchors.leftMargin: 14
                                                            anchors.rightMargin: 14
                                                            spacing: 6
                                                            Rectangle { width: 3; height: 12; radius: 1.5; color: window.pal.accent }
                                                            Text {
                                                                Layout.fillWidth: true
                                                                text: logicChannelPopup.channel >= 0 ? ("D" + logicChannelPopup.channel + " 通道设置") : "波形视图"
                                                                color: window.pal.textMain
                                                                font.family: "Microsoft YaHei UI"
                                                                font.pixelSize: 12
                                                                font.weight: Font.DemiBold
                                                            }
                                                            Text {
                                                                visible: logicChannelPopup.channel >= 0
                                                                text: "解码"
                                                                color: window.pal.textFaint
                                                                font.family: "Microsoft YaHei UI"
                                                                font.pixelSize: 10
                                                            }
                                                        }
                                                    }

                                                    // ===== 通道菜单内容：先选解码格式，再设置对应参数 =====
                                                    ColumnLayout {
                                                        visible: logicChannelPopup.channel >= 0
                                                        Layout.fillWidth: true
                                                        spacing: 0

                                                        Text { Layout.leftMargin: 14; Layout.topMargin: 10; text: "解码格式"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11 }
                                                        AppComboBox {
                                                            id: logicDecodeFormatCombo
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 6
                                                            Layout.preferredHeight: 30
                                                            model: ["无", "UART", "I2C", "SPI", "1-Wire", "Modbus RTU", "CAN", "LIN", "I2S", "JTAG", "SWD", "DMX512", "SMBus", "HDLC/PPP", "MIDI"]
                                                            currentIndex: {
                                                                var dep = logicManager.channelBadges.length
                                                                if (dep <= 0 || logicChannelPopup.channel < 0)
                                                                    return 0
                                                                var f = logicManager.channelFormat(logicChannelPopup.channel)
                                                                var names = ["none", "uart", "i2c", "spi", "onewire", "modbus", "can", "lin", "i2s", "jtag", "swd", "dmx", "smbus", "hdlc", "midi"]
                                                                return Math.max(0, names.indexOf(f))
                                                            }
                                                            onActivated: (index) => {
                                                                var fmts = ["none", "uart", "i2c", "spi", "onewire", "modbus", "can", "lin", "i2s", "jtag", "swd", "dmx", "smbus", "hdlc", "midi"]
                                                                logicManager.setDecodeFormat(logicChannelPopup.channel, fmts[index])
                                                            }
                                                        }

                                                        // UART 设置
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "uart")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "UART：本通道作为 RX，按下方波特率与格式解码"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "波特率"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicUartBaudCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.baudLabels
                                                                    onActivated: (index) => { logicManager.uartBaudIndex = index }
                                                                }
                                                            }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "帧格式"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicUartFmtCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.uartFormatLabels
                                                                    currentIndex: logicManager.uartFormatIndex
                                                                    onActivated: (index) => { logicManager.uartFormatIndex = index }
                                                                }
                                                            }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "字符编码"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicUartEncCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: ["文本 · UTF-8", "文本 · GBK", "HEX"]
                                                                    onActivated: (index) => { logicManager.uartEncoding = index }
                                                                }
                                                            }
                                                        }

                                                        // Modbus RTU 设置（单通道，作为 UART RX 再按静默分帧 + CRC16 解析）
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "modbus")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "Modbus RTU：本通道作为总线 RX，按 3.5 字符静默分帧并校验 CRC-16"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "波特率"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicModbusBaudCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.baudLabels
                                                                    onActivated: (index) => { logicManager.uartBaudIndex = index }
                                                                }
                                                            }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "帧格式"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicModbusFmtCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.uartFormatLabels
                                                                    onActivated: (index) => { logicManager.uartFormatIndex = index }
                                                                }
                                                            }
                                                        }

                                                        // LIN 设置（单通道，接 LIN 收发器逻辑电平）
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "lin")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "LIN：本通道接 LIN 收发器逻辑电平（空闲高），以 Break（低 ≥11 位）分帧，校验 0x55 同步字节与 PID，自动识别经典/增强校验和；固定 8N1"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "波特率"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicLinBaudCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.baudLabels
                                                                    onActivated: (index) => { logicManager.uartBaudIndex = index }
                                                                }
                                                            }
                                                        }

                                                        // CAN 设置（单通道，接 CAN 收发器 RX/TX 逻辑电平）
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "can")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "CAN 2.0：本通道接 CAN 收发器的逻辑电平输出（空闲隐性高），自动去位填充并校验 CRC-15；采样率建议 ≥ 8 倍波特率"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "波特率"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicCanBaudCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.canBaudLabels
                                                                    onActivated: (index) => { logicManager.canBaudIndex = index }
                                                                }
                                                            }
                                                        }

                                                        // I2S 设置（WS / BCLK / SD 三线音频总线）
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "i2s")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "I2S：选择本通道承担的信号角色（WS 声道选择 / BCLK 位时钟 / SD 数据），在 BCLK 上升沿采样"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "通道角色"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicI2sRoleCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: ["WS", "BCLK", "SD"]
                                                                    currentIndex: logicManager.i2sWs === logicChannelPopup.channel ? 0
                                                                                : (logicManager.i2sBclk === logicChannelPopup.channel ? 1 : 2)
                                                                    onActivated: (index) => {
                                                                        var roles = ["i2s-ws", "i2s-bclk", "i2s-sd"]
                                                                        logicManager.setChannelRole(logicChannelPopup.channel, roles[index])
                                                                    }
                                                                }
                                                            }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "位宽"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicI2sWordCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.i2sWordLabels
                                                                    onActivated: (index) => { logicManager.i2sWordIndex = index }
                                                                }
                                                            }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "格式"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicI2sFormatCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.i2sFormatLabels
                                                                    onActivated: (index) => { logicManager.i2sFormatIndex = index }
                                                                }
                                                            }
                                                        }

                                                        // JTAG 设置（TCK / TMS / TDI / TDO）
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "jtag")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "JTAG：选择本通道承担的信号角色（TCK 时钟 / TMS 模式 / TDI / TDO），按 TAP 状态机解析 IR/DR 移位"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "通道角色"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicJtagRoleCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: ["TCK", "TMS", "TDI", "TDO"]
                                                                    currentIndex: logicManager.jtagTck === logicChannelPopup.channel ? 0
                                                                                : (logicManager.jtagTms === logicChannelPopup.channel ? 1
                                                                                : (logicManager.jtagTdi === logicChannelPopup.channel ? 2 : 3))
                                                                    onActivated: (index) => {
                                                                        var roles = ["jtag-tck", "jtag-tms", "jtag-tdi", "jtag-tdo"]
                                                                        logicManager.setChannelRole(logicChannelPopup.channel, roles[index])
                                                                    }
                                                                }
                                                            }
                                                        }

                                                        // SWD 设置（SWCLK / SWDIO）
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "swd")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "SWD：选择本通道承担的角色（SWCLK / SWDIO），按请求包 + ACK + 32 位数据解析调试读写"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "通道角色"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicSwdRoleCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: ["CLK", "IO"]
                                                                    currentIndex: logicManager.swdClk === logicChannelPopup.channel ? 0 : 1
                                                                    onActivated: (index) => {
                                                                        logicManager.setChannelRole(logicChannelPopup.channel, index === 0 ? "swd-clk" : "swd-io")
                                                                    }
                                                                }
                                                            }
                                                        }

                                                        // DMX512 设置
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "dmx")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "DMX512：本通道接 DMX 收发器逻辑电平（固定 250 kbps），以 ≥80 us Break 分帧，解析起始码与最多 512 个时隙；采样率建议 ≥1 MHz"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                        }

                                                        // SMBus 设置（SDA / SCL）
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "smbus")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "SMBus：与 I2C 相同的两线时序，按事务汇总地址/读写/数据并校验 PEC（CRC-8）"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "通道角色"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicSmbusRoleCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: ["SDA", "SCL"]
                                                                    currentIndex: logicManager.smbusScl === logicChannelPopup.channel ? 1 : 0
                                                                    onActivated: (index) => {
                                                                        logicManager.setChannelRole(logicChannelPopup.channel, index === 1 ? "smbus-scl" : "smbus-sda")
                                                                    }
                                                                }
                                                            }
                                                        }

                                                        // HDLC / PPP 设置
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "hdlc")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "HDLC / PPP：本通道作为串口 RX，8N1 采样后按 0x7E 定界、0x7D 转义，校验 CRC-16/X.25（PPP FCS）"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "波特率"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicHdlcBaudCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.baudLabels
                                                                    onActivated: (index) => { logicManager.uartBaudIndex = index }
                                                                }
                                                            }
                                                        }

                                                        // MIDI 设置
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "midi")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "MIDI：本通道接 MIDI 接收电路逻辑电平（固定 31250 bps 8N1），解析 Note On/Off、CC、Program Change、Pitch Bend 等消息"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                        }

                                                        // 1-Wire 设置（单线，无需其它参数）
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "onewire")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "1-Wire：本通道作为 DQ 数据线，按标准速率解码 Reset / Presence 与读写时隙"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                                                        }

                                                        // I2C 设置：选择该通道承担的角色
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "i2c")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "I2C：设置本通道承担的信号角色"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "通道角色"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicI2cRoleCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: ["SDA", "SCL"]
                                                                    currentIndex: logicManager.i2cScl === logicChannelPopup.channel ? 1 : 0
                                                                    onActivated: (index) => { logicManager.setChannelRole(logicChannelPopup.channel, index === 1 ? "i2c-scl" : "i2c-sda") }
                                                                }
                                                            }
                                                        }

                                                        // SPI 设置：选择该通道承担的角色
                                                        ColumnLayout {
                                                            visible: window.isChannelFormat(logicChannelPopup.channel, "spi")
                                                            Layout.fillWidth: true
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 10
                                                            spacing: 6
                                                            Text { text: "SPI：设置本通道承担的信号角色"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 10; Layout.fillWidth: true }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "通道角色"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicSpiRoleCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: ["CLK", "MOSI", "MISO", "CS"]
                                                                    currentIndex: logicManager.spiClk === logicChannelPopup.channel ? 0
                                                                                : (logicManager.spiMosi === logicChannelPopup.channel ? 1
                                                                                : (logicManager.spiMiso === logicChannelPopup.channel ? 2
                                                                                : (logicManager.spiCs === logicChannelPopup.channel ? 3 : 0)))
                                                                    onActivated: (index) => {
                                                                        var roles = ["spi-clk", "spi-mosi", "spi-miso", "spi-cs"]
                                                                        logicManager.setChannelRole(logicChannelPopup.channel, roles[index])
                                                                    }
                                                                }
                                                            }
                                                            RowLayout {
                                                                spacing: 6
                                                                Text { text: "SPI 模式"; color: window.pal.textMuted; font.family: "Microsoft YaHei UI"; font.pixelSize: 11; Layout.preferredWidth: 52 }
                                                                AppComboBox {
                                                                    id: logicSpiModeCombo
                                                                    Layout.fillWidth: true
                                                                    Layout.preferredHeight: 30
                                                                    model: logicManager.spiModeLabels
                                                                    onActivated: (index) => { logicManager.spiMode = index }
                                                                }
                                                            }
                                                        }

                                                        Rectangle {
                                                            Layout.fillWidth: true
                                                            Layout.topMargin: 6
                                                            Layout.preferredHeight: 1
                                                            color: window.pal.borderSoft
                                                        }
                                                        LogicMenuButton {
                                                            Layout.leftMargin: 14
                                                            Layout.rightMargin: 14
                                                            Layout.topMargin: 8
                                                            Layout.bottomMargin: 10
                                                            label: "添加本通道测量标线（点两下）"
                                                            onClicked: {
                                                                logicWave.addMarkersForChannel(logicChannelPopup.channel)
                                                                logicChannelPopup.close()
                                                            }
                                                        }
                                                    }

                                                    // ===== 背景菜单内容 =====
                                                    ColumnLayout {
                                                        visible: logicChannelPopup.channel < 0
                                                        Layout.fillWidth: true
                                                        Layout.leftMargin: 10
                                                        Layout.rightMargin: 10
                                                        Layout.topMargin: 10
                                                        Layout.bottomMargin: 10
                                                        spacing: 6
                                                        LogicMenuButton { label: "自适应显示（全部波形）"; onClicked: { logicWave.zoomFit(); logicChannelPopup.close() } }
                                                        LogicMenuButton { label: "通道铺满波形区（自适应行高）"; onClicked: { logicWave.fitRows(); logicChannelPopup.close() } }
                                                        LogicMenuButton { label: "放大"; onClicked: logicWave.zoomIn() }
                                                        LogicMenuButton { label: "缩小"; onClicked: logicWave.zoomOut() }
                                                        LogicMenuButton {
                                                            visible: logicManager.sampleCount > 0
                                                            label: "添加测量标线"
                                                            onClicked: {
                                                                logicWave.addMarkers()
                                                                logicChannelPopup.close()
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        // 波形区 / 解码面板 分隔条
                                        Item {
                                            Layout.preferredWidth: 6
                                            Layout.fillHeight: true
                                            Rectangle {
                                                anchors.horizontalCenter: parent.horizontalCenter
                                                anchors.top: parent.top
                                                anchors.bottom: parent.bottom
                                                width: window.resizingLogicDecoded || logicDecDrag.containsMouse ? 2 : 1
                                                color: window.resizingLogicDecoded || logicDecDrag.containsMouse ? pal.accent : pal.borderSoft
                                            }
                                            MouseArea {
                                                id: logicDecDrag
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                cursorShape: Qt.SplitHCursor
                                                property real startContentX: 0
                                                property real startWidth: 0
                                                onPressed: (mouse) => {
                                                    startContentX = mapToItem(window.contentItem, mouse.x, mouse.y).x
                                                    startWidth = window.logicDecodedWidth
                                                    window.resizingLogicDecoded = true
                                                }
                                                onPositionChanged: (mouse) => {
                                                    if (!pressed) return
                                                    var curX = mapToItem(window.contentItem, mouse.x, mouse.y).x
                                                    window.logicDecodedWidth = Math.round(Math.max(240, Math.min(560, startWidth - (curX - startContentX))))
                                                }
                                                onReleased: {
                                                    window.resizingLogicDecoded = false
                                                    logicManager.decodedWidth = window.logicDecodedWidth
                                                }
                                                onCanceled: window.resizingLogicDecoded = false
                                            }
                                        }

                                        // 协议解析数据面板
                                        Rectangle {
                                            Layout.preferredWidth: window.logicDecodedWidth
                                            Layout.fillHeight: true
                                            color: pal.bgPanel

                                            ColumnLayout {
                                                anchors.fill: parent
                                                spacing: 0

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 36
                                                    color: pal.bgBar2

                                                    Rectangle {
                                                        anchors.bottom: parent.bottom
                                                        width: parent.width
                                                        height: 1
                                                        color: pal.borderSoft
                                                    }

                                                    RowLayout {
                                                        anchors.fill: parent
                                                        anchors.leftMargin: 12
                                                        anchors.rightMargin: 10
                                                        spacing: 8
                                                        Text {
                                                            text: "协议解析数据"
                                                            color: pal.textMain
                                                            font.family: "Microsoft YaHei UI"
                                                            font.pixelSize: 12
                                                            font.weight: Font.DemiBold
                                                        }
                                                        Item { Layout.fillWidth: true }
                                                        Text {
                                                            text: logicManager.decodedCount + " 条"
                                                            color: pal.textMuted
                                                            font.family: "Microsoft YaHei UI"
                                                            font.pixelSize: 11
                                                        }
                                                    }
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 40
                                                    color: pal.bgBar2

                                                    AppTextField {
                                                        id: logicSearchInput
                                                        anchors.fill: parent
                                                        anchors.margins: 6
                                                        placeholderText: "搜索解析数据..."
                                                        onTextChanged: logicManager.setSearch(text)
                                                    }
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 26
                                                    color: pal.bgBar

                                                    Rectangle {
                                                        anchors.bottom: parent.bottom
                                                        width: parent.width
                                                        height: 1
                                                        color: pal.borderSoft
                                                    }

                                                    RowLayout {
                                                        anchors.fill: parent
                                                        anchors.leftMargin: 10
                                                        anchors.rightMargin: 10
                                                        spacing: 0
                                                        Text {
                                                            Layout.preferredWidth: 46
                                                            text: "通道"
                                                            color: pal.textMuted
                                                            font.family: "Microsoft YaHei UI"
                                                            font.pixelSize: 10
                                                        }
                                                        Text {
                                                            Layout.preferredWidth: 78
                                                            text: "时间 (ms)"
                                                            color: pal.textMuted
                                                            font.family: "Microsoft YaHei UI"
                                                            font.pixelSize: 10
                                                        }
                                                        Text {
                                                            Layout.preferredWidth: 62
                                                            text: "宽度 (µs)"
                                                            color: pal.textMuted
                                                            font.family: "Microsoft YaHei UI"
                                                            font.pixelSize: 10
                                                        }
                                                        Text {
                                                            Layout.fillWidth: true
                                                            text: "数据"
                                                            color: pal.textMuted
                                                            font.family: "Microsoft YaHei UI"
                                                            font.pixelSize: 10
                                                        }
                                                    }
                                                }

                                                Item {
                                                    Layout.fillWidth: true
                                                    Layout.fillHeight: true

                                                    ListView {
                                                        id: logicDecodedList
                                                        anchors.fill: parent
                                                        clip: true
                                                        model: logicManager.decodedModel
                                                        delegate: Rectangle {
                                                            width: logicDecodedList.width
                                                            height: 26
                                                            color: decHover.hovered ? pal.ghostHoverBg : (index % 2 === 1 ? pal.bgCard2 : "transparent")
                                                            HoverHandler { id: decHover }

                                                            RowLayout {
                                                                anchors.fill: parent
                                                                anchors.leftMargin: 10
                                                                anchors.rightMargin: 10
                                                                spacing: 0
                                                                Text {
                                                                    Layout.preferredWidth: 46
                                                                    text: model.label
                                                                    color: pal.accentText
                                                                    font.family: "Consolas"
                                                                    font.pixelSize: 11
                                                                    font.weight: Font.DemiBold
                                                                }
                                                                Text {
                                                                    Layout.preferredWidth: 78
                                                                    text: model.timeMs
                                                                    color: pal.textSub
                                                                    font.family: "Consolas"
                                                                    font.pixelSize: 11
                                                                }
                                                                Text {
                                                                    Layout.preferredWidth: 62
                                                                    text: model.widthUs
                                                                    color: pal.textMuted
                                                                    font.family: "Consolas"
                                                                    font.pixelSize: 11
                                                                }
                                                                Text {
                                                                    Layout.fillWidth: true
                                                                    text: model.data
                                                                    color: pal.textMain
                                                                    font.family: "Consolas"
                                                                    font.pixelSize: 11
                                                                    elide: Text.ElideRight
                                                                }
                                                            }
                                                            MouseArea {
                                                                anchors.fill: parent
                                                                cursorShape: Qt.PointingHandCursor
                                                                onClicked: logicWave.ensureSampleVisible(model.startSample)
                                                            }
                                                        }
                                                        ScrollBar.vertical: ScrollBar {
                                                            policy: ScrollBar.AsNeeded
                                                            contentItem: Rectangle { implicitWidth: 6; radius: 3; color: pal.scrollThumb }
                                                        }
                                                    }

                                                    Text {
                                                        anchors.centerIn: parent
                                                        visible: logicManager.decodedCount === 0
                                                        text: (logicManager.uartChannel < 0 && logicManager.i2cSda < 0 && logicManager.spiClk < 0)
                                                              ? "未启用协议解码\n在左侧选择 UART / I2C / SPI 通道"
                                                              : "暂无解析数据"
                                                        horizontalAlignment: Text.AlignHCenter
                                                        color: pal.textMuted
                                                        font.family: "Microsoft YaHei UI"
                                                        font.pixelSize: 12
                                                        lineHeight: 1.4
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                            onLoaded: Qt.callLater(function() { window.syncLogicConfig() })
                        }
                    }
                }
            }

            // ===== 底部状态栏 =====
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 26
                color: pal.bgBar
                bottomLeftRadius: rootFrame.frameRadius
                bottomRightRadius: rootFrame.frameRadius

                Rectangle {
                    anchors.top: parent.top
                    width: parent.width
                    height: 1
                    color: pal.borderSoft
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    spacing: 12
                    Text {
                        text: "就绪"
                        color: pal.textMuted
                        font.family: "Microsoft YaHei UI"
                        font.pixelSize: 11
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: window.cur && window.cur.encoding === 1 ? "GBK" : "UTF-8"
                        color: pal.textMuted
                        font.family: "Microsoft YaHei UI"
                        font.pixelSize: 11
                    }
                    Text {
                        text: window.cur ? window.cur.configSummary : "115200 8N1"
                        color: pal.textMuted
                        font.family: "Consolas"
                        font.pixelSize: 11
                    }
                    RowLayout {
                        spacing: 5
                        Rectangle {
                            width: 5
                            height: 5
                            radius: 2.5
                            color: window.cur && window.cur.isOpen ? pal.green : pal.red
                        }
                        Text {
                            text: window.cur && window.cur.isOpen
                                  ? window.cur.portName + " 已连接"
                                  : (window.cur && window.cur.portName ? window.cur.portName + " 未连接" : "未选择串口")
                            color: window.cur && window.cur.isOpen ? pal.greenSoftText : pal.textSub
                            font.family: "Microsoft YaHei UI"
                            font.pixelSize: 11
                        }
                    }
                }
            }
        }
    }

    // 圆角描边覆盖层
    Rectangle {
        anchors.fill: parent
        radius: rootFrame.frameRadius
        color: "transparent"
        border.width: 1
        border.color: pal.borderMain
        z: 100
    }

    // ===== 窗口边缘缩放热区 =====
    Item {
        anchors.fill: parent
        visible: window.visibility !== Window.Maximized
        z: 120

        ResizeArea {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: 10
            anchors.bottomMargin: 10
            width: 4
            edges: Qt.LeftEdge
            cursorShape: Qt.SizeHorCursor
        }
        ResizeArea {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: 10
            anchors.bottomMargin: 10
            width: 4
            edges: Qt.RightEdge
            cursorShape: Qt.SizeHorCursor
        }
        ResizeArea {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            height: 4
            edges: Qt.TopEdge
            cursorShape: Qt.SizeVerCursor
        }
        ResizeArea {
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            height: 4
            edges: Qt.BottomEdge
            cursorShape: Qt.SizeVerCursor
        }
        ResizeArea {
            anchors.left: parent.left
            anchors.top: parent.top
            width: 10
            height: 10
            edges: Qt.LeftEdge | Qt.TopEdge
            cursorShape: Qt.SizeFDiagCursor
        }
        ResizeArea {
            anchors.right: parent.right
            anchors.top: parent.top
            width: 10
            height: 10
            edges: Qt.RightEdge | Qt.TopEdge
            cursorShape: Qt.SizeBDiagCursor
        }
        ResizeArea {
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            width: 10
            height: 10
            edges: Qt.LeftEdge | Qt.BottomEdge
            cursorShape: Qt.SizeBDiagCursor
        }
        ResizeArea {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            width: 10
            height: 10
            edges: Qt.RightEdge | Qt.BottomEdge
            cursorShape: Qt.SizeFDiagCursor
        }
    }

    // ===== 协议引擎悬停说明（VOFA 风格：数据格式 + 固件端代码示例） =====
    Popup {
        id: plotHelpPopup
        parent: Overlay.overlay
        width: 430
        padding: 0
        modal: false
        focus: false
        closePolicy: Popup.NoAutoClose
        // 当前悬停的下拉项对应的引擎（0 FireWater / 1 JustFloat / 2 RawData）
        property int protocolIndex: 2
        readonly property var tip: window.plotEngineTip(plotHelpPopup.protocolIndex)

        background: Rectangle {
            color: window.pal.bgCard
            border.color: window.pal.borderLight
            border.width: 1
            radius: 10
        }

        contentItem: ColumnLayout {
            spacing: 6

            Text {
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                Layout.topMargin: 12
                text: plotHelpPopup.tip.title
                color: window.pal.textMain
                font.family: "Microsoft YaHei UI"
                font.pixelSize: 13
                font.weight: Font.DemiBold
            }
            Text {
                Layout.leftMargin: 14
                text: "数据格式"
                color: window.pal.textMuted
                font.family: "Microsoft YaHei UI"
                font.pixelSize: 10
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                implicitHeight: tipFormatText.implicitHeight + 14
                radius: 6
                color: window.pal.bgInput
                border.width: 1
                border.color: window.pal.borderSoft

                Text {
                    id: tipFormatText
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 7
                    text: plotHelpPopup.tip.format
                    color: window.pal.accentText
                    font.family: "Consolas"
                    font.pixelSize: 11
                    lineHeight: 1.35
                    wrapMode: Text.WrapAnywhere
                }
            }
            Text {
                Layout.leftMargin: 14
                Layout.topMargin: 2
                text: "固件代码示例（C）"
                color: window.pal.textMuted
                font.family: "Microsoft YaHei UI"
                font.pixelSize: 10
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                implicitHeight: tipCodeText.implicitHeight + 14
                radius: 6
                color: window.pal.bgInput
                border.width: 1
                border.color: window.pal.borderSoft

                Text {
                    id: tipCodeText
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 7
                    text: plotHelpPopup.tip.code
                    color: window.pal.textMain
                    font.family: "Consolas"
                    font.pixelSize: 11
                    lineHeight: 1.35
                    wrapMode: Text.WrapAnywhere
                }
            }
            Text {
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                Layout.bottomMargin: 12
                Layout.topMargin: 2
                text: plotHelpPopup.tip.note
                color: window.pal.textSub
                font.family: "Microsoft YaHei UI"
                font.pixelSize: 11
                lineHeight: 1.4
                wrapMode: Text.Wrap
            }
        }
    }

    // ===== 日志高亮规则弹窗 =====
    Popup {
        id: highlightPopup
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 480
        padding: 0
        modal: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        background: Rectangle {
            color: window.pal.bgCard
            border.color: window.pal.borderLight
            border.width: 1
            radius: 10
        }

        contentItem: ColumnLayout {
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                Layout.leftMargin: 16
                Layout.rightMargin: 10
                spacing: 8
                Text {
                    text: "日志高亮规则"
                    color: window.pal.textMain
                    font.family: "Microsoft YaHei UI"
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                }
                Item { Layout.fillWidth: true }
                AppButton {
                    variant: "win"
                    objectName: "closeBtn"
                    glyph: "\uE711"
                    onClicked: highlightPopup.close()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: window.pal.borderSoft
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.topMargin: 10
                Layout.bottomMargin: 12
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: "输入关键字并在右侧点一个颜色，日志里匹配的文字会立刻按该颜色加粗显示（不区分大小写，随当前会话保存）。例如：点「添加规则」→ 输入 ERROR → 点红色圆点。"
                    wrapMode: Text.Wrap
                    color: window.pal.textSub
                    font.family: "Microsoft YaHei UI"
                    font.pixelSize: 11
                    lineHeight: 1.4
                }

                Repeater {
                    model: window.logHighlights
                    delegate: RowLayout {
                        id: hlRuleRow
                        property int ruleIndex: index
                        property var ruleData: modelData
                        Layout.fillWidth: true
                        spacing: 8

                        AppTextField {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 28
                            implicitHeight: 28
                            placeholderText: "关键字，如 ERROR"
                            text: hlRuleRow.ruleData.text
                            onTextChanged: {
                                if (hlRuleRow.ruleData && hlRuleRow.ruleData.text !== text)
                                    window.updateHighlightText(hlRuleRow.ruleIndex, text)
                            }
                        }

                        Repeater {
                            model: ["#F87171", "#FBBF24", "#34D399", "#60A5FA", "#C084FC"]
                            delegate: Rectangle {
                                width: 20
                                height: 20
                                radius: 10
                                color: modelData
                                border.width: (hlRuleRow.ruleData.color === modelData) ? 2 : 0
                                border.color: window.pal.textMain

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: window.setHighlightColor(hlRuleRow.ruleIndex, modelData)
                                }
                            }
                        }

                        AppButton {
                            variant: "icon"
                            glyph: "\uE74D"
                            onClicked: window.removeHighlightRule(hlRuleRow.ruleIndex)
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    AppButton {
                        glyph: "\uE710"
                        label: "添加规则"
                        onClicked: window.addHighlightRule()
                    }
                    Item { Layout.fillWidth: true }
                    AppButton {
                        label: "完成"
                        onClicked: highlightPopup.close()
                    }
                }
            }
        }
    }

    // ===== 主题选择弹窗 =====
    Popup {
        id: themePopup
        width: 236
        padding: 6
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        background: Rectangle {
            color: window.pal.bgCard
            border.color: window.pal.borderLight
            border.width: 1
            radius: 10
        }

        contentItem: ColumnLayout {
            spacing: 2

            Text {
                text: "界面主题"
                color: window.pal.textMuted
                font.family: "Microsoft YaHei UI"
                font.pixelSize: 11
                Layout.leftMargin: 8
                Layout.topMargin: 4
                Layout.bottomMargin: 4
            }

            Repeater {
                model: themeManager.themes
                delegate: Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 40
                    radius: 7
                    color: themeManager.currentTheme === modelData.id ? window.pal.accentSoft : (themeRowHover.hovered ? window.pal.ghostHoverBg : "transparent")
                    HoverHandler { id: themeRowHover }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 10
                        spacing: 9

                        Rectangle {
                            width: 24
                            height: 24
                            radius: 12
                            color: modelData.bg
                            border.width: 1
                            border.color: window.pal.borderLight
                            Rectangle {
                                width: 9
                                height: 9
                                radius: 4.5
                                color: modelData.accent
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.rightMargin: -2
                                anchors.bottomMargin: -2
                                border.width: 1
                                border.color: modelData.bg
                            }
                        }
                        Text {
                            text: modelData.name
                            color: window.pal.textMain
                            font.family: "Microsoft YaHei UI"
                            font.pixelSize: 12
                            Layout.fillWidth: true
                        }
                        Text {
                            visible: themeManager.currentTheme === modelData.id
                            text: "\uE73E"
                            color: window.pal.accent
                            font.family: "Segoe MDL2 Assets"
                            font.pixelSize: 10
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            themeManager.currentTheme = modelData.id
                            themePopup.close()
                        }
                    }
                }
            }
        }
    }
}
