#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QDir>
#include <QFile>
#include <QSerialPortInfo>
#include <QTextStream>
#include <QSettings>
#include <QColor>
#include <functional>
#include "../serial/serialsession.h"
#include "../protocol/protocolparser.h"
#include "../serial/xmodemtransfer.h"
#include "../plot/plotengine.h"
#include <cstring>
#include "../serial/serialmanager.h"
#include "../ui/thememanager.h"
#include "../rtt/systemviewparser.h"
#include "../rtt/rttlogmodel.h"
#include "../rtt/jlinkapi.h"
#include "../logic/logicmanager.h"
#include "../logic/logicmeasure.h"
#include "../serial/ansi.h"
#include "../rtt/rttmanager.h"
#include "../rtt/freertosmanager.h"

static bool waitFor(const std::function<bool()> &cond, int timeoutMs = 1500)
{
    QElapsedTimer timer;
    timer.start();
    while (!cond() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return cond();
}

static void svU32(QByteArray &out, quint32 value)
{
    while (value >= 0x80) {
        out.append(static_cast<char>((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out.append(static_cast<char>(value));
}

static void svString(QByteArray &out, const QByteArray &text)
{
    out.append(static_cast<char>(text.size()));
    out.append(text);
}

static QStringList rowsByDir(SerialLogModel *model, int dir)
{
    QStringList out;
    for (int i = 0; i < model->rowCount(); ++i) {
        const QModelIndex idx = model->index(i);
        if (model->data(idx, SerialLogModel::DirTypeRole).toInt() == dir)
            out.append(model->data(idx, SerialLogModel::TextRole).toString());
    }
    return out;
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QString portName = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("COM6");

    int failed = 0;
    auto check = [&failed](const QString &name, bool ok, const QString &detail = QString()) {
        if (ok) {
            QTextStream(stdout) << "[PASS] " << name << "\n";
        } else {
            ++failed;
            QTextStream(stdout) << "[FAIL] " << name << (detail.isEmpty() ? QString() : " -> " + detail) << "\n";
        }
    };

    // 真机数据绘图测试（需要已烧录支持 fw / jf / stop 命令的测试固件）
    if (argc > 2 && QString::fromLocal8Bit(argv[2]) == QStringLiteral("--plot")) {
        SerialSession x(QStringLiteral("plot"));
        x.setPortName(portName);
        x.setBaudRate(115200);
        x.setFlowControl(0);
        x.setHexSend(false);
        x.setAppendNewline(true);
        x.openPort();
        if (!x.isOpen()) {
            QTextStream(stdout) << "[FAIL] 打开 " << portName << "\n";
            return 1;
        }
        PlotEngine *pe = x.plotEngine();
        auto pump = [](int ms) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
                QThread::msleep(2);
            }
        };
        pe->setProtocol(PlotEngine::FireWater);
        pe->clear();
        pump(500);

        // FireWater：fw 命令 → 固件 50Hz 输出 wave:v0,v1,v2\n
        x.sendText(QStringLiteral("fw"));
        waitFor([&] { return pe->frameCount() >= 25; }, 4000);
        pump(250);
        const int fwFrames = pe->frameCount();
        const int fwCh = pe->channelCount();
        const float v0 = pe->valueAt(fwFrames - 1, 0);
        const float v1 = pe->valueAt(fwFrames - 1, 1);
        const float v2 = pe->valueAt(fwFrames - 1, 2);
        const bool fwOk = fwFrames >= 25 && fwCh == 3
                && v0 > 22.0f && v0 < 28.0f && v1 > 43.0f && v1 < 61.0f && v2 > 3.2f && v2 < 3.4f;
        check(QStringLiteral("真机 FireWater 数据绘图"), fwOk,
              QStringLiteral("frames=%1 ch=%2 last=%3,%4,%5").arg(fwFrames).arg(fwCh)
                  .arg(v0, 0, 'f', 2).arg(v1, 0, 'f', 2).arg(v2, 0, 'f', 3));

        // 停流并切到 JustFloat：先用 RawData 吞掉命令回显与日志噪声，再切到 JustFloat 从干净帧流开始解析
        x.sendText(QStringLiteral("stop"));
        pump(300);
        pe->setProtocol(PlotEngine::RawData);
        x.sendText(QStringLiteral("jf"));
        pump(450);
        const int noiseBytes = pe->rawBytes();
        pe->setProtocol(PlotEngine::JustFloat);
        waitFor([&] { return pe->frameCount() >= 20; }, 4000);
        pump(200);
        const int jfFrames = pe->frameCount();
        const int jfCh = pe->channelCount();
        const float j0 = pe->valueAt(jfFrames - 1, 0);
        const float j1 = pe->valueAt(jfFrames - 1, 1);
        const float j2 = pe->valueAt(jfFrames - 1, 2);
        const bool jfOk = noiseBytes > 0 && jfFrames >= 20 && jfCh == 3
                && j0 > 22.0f && j0 < 28.0f && j1 > 43.0f && j1 < 61.0f && j2 > 3.2f && j2 < 3.4f;
        check(QStringLiteral("真机 JustFloat 数据绘图"), jfOk,
              QStringLiteral("frames=%1 ch=%2 last=%3,%4,%5 raw=%6").arg(jfFrames).arg(jfCh)
                  .arg(j0, 0, 'f', 2).arg(j1, 0, 'f', 2).arg(j2, 0, 'f', 3).arg(noiseBytes));

        // RawData：只计数原始字节，不产生帧
        x.sendText(QStringLiteral("stop"));
        pump(350);
        pe->setProtocol(PlotEngine::RawData);
        waitFor([&] { return pe->rawBytes() >= 40; }, 2500);
        const bool rawOk = pe->frameCount() == 0 && pe->channelCount() == 0 && pe->rawBytes() >= 40;
        check(QStringLiteral("真机 RawData 原始字节计数"), rawOk,
              QStringLiteral("bytes=%1 frames=%2").arg(pe->rawBytes()).arg(pe->frameCount()));

        x.closePort();
        QTextStream(stdout) << (failed ? "PLOT TEST FAILED\n" : "PLOT TEST OK\n");
        return failed ? 1 : 0;
    }

    // 真机逻辑分析仪进阶测试（需要逻辑分析仪连接 D0-D7 且测试固件运行）
    if (argc > 2 && QString::fromLocal8Bit(argv[2]) == QStringLiteral("--logic")) {
        LogicManager logic;
        logic.scan();
        waitFor([&] { return !logic.scanning() && logic.deviceFound(); }, 5000);
        if (!logic.deviceFound()) {
            QTextStream(stdout) << "[FAIL] 未检测到逻辑分析仪\n";
            return 1;
        }

        // 1) SPI 模式 0 真机解码：固件每 100 ms 输出 0x9F 0x12 0x34（CS=D1, SCK=D2, MOSI=D3）
        logic.setSampleRateIndex(6);  // 1 MHz
        logic.setCaptureTimeIndex(2); // 100 ms
        logic.setSampleMode(0);
        logic.setSpiCs(1);
        logic.setSpiClk(2);
        logic.setSpiMosi(3);
        logic.setSpiMiso(-1);
        logic.setSpiMode(0);
        logic.startCapture();
        waitFor([&] { return !logic.capturing(); }, 6000);
        QString spiText;
        for (const QVariant &v : logic.decoded()) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("protocol")).toString() == QStringLiteral("SPI"))
                spiText += m.value(QStringLiteral("data")).toString() + QStringLiteral("|");
        }
        check(QStringLiteral("真机 SPI 模式 0 解码"),
              logic.sampleCount() > 50000 && spiText.contains(QStringLiteral("M:0x9F"))
                  && spiText.contains(QStringLiteral("M:0x12")) && spiText.contains(QStringLiteral("M:4 S:")),
              QStringLiteral("samples=%1 spi=%2").arg(logic.sampleCount()).arg(spiText.left(90)));

        // 2) 软件预触发：D0 上升沿触发、50% 预触发、50 ms 窗口
        logic.setSpiCs(-1);
        logic.setSpiClk(-1);
        logic.setSpiMosi(-1);
        logic.setUartChannel(0);
        logic.setUartEncoding(0);
        logic.setUartFormatIndex(0);
        logic.setSampleMode(2);
        logic.setTriggerChannel(0);
        logic.setTriggerEdge(0);
        logic.setTriggerPreIndex(2); // 50%
        logic.setCaptureTimeIndex(1); // 50 ms
        logic.startCapture();
        waitFor([&] { return !logic.capturing(); }, 9000);
        const bool trigOk = logic.statusText().contains(QStringLiteral("触发采集完成"))
                && logic.sampleCount() >= 48000 && logic.sampleCount() <= 52000;
        check(QStringLiteral("真机触发采样（50% 预触发）"), trigOk,
              QStringLiteral("samples=%1 status=%2").arg(logic.sampleCount()).arg(logic.statusText()));

        logic.setSampleMode(0);
        logic.setTriggerChannel(-1);
        logic.setUartChannel(-1);
        QTextStream(stdout) << (failed ? "LOGIC HW TEST FAILED\n" : "LOGIC HW TEST OK\n");
        return failed ? 1 : 0;
    }

    // 真机 XMODEM / YMODEM 文件传输测试（需要已烧录带 yrx/xrx/ytx/xtx 命令的测试固件）
    if (argc > 2 && QString::fromLocal8Bit(argv[2]) == QStringLiteral("--xfer")) {
        SerialSession x(QStringLiteral("xfer"));
        x.setPortName(portName);
        x.setBaudRate(115200);
        x.setDataBits(8);
        x.setStopBits(0);
        x.setParity(0);
        x.setFlowControl(0);
        x.setHexSend(false);
        x.setAppendNewline(true);
        x.openPort();
        if (!x.isOpen()) {
            QTextStream(stdout) << "[FAIL] 打开 " << portName << "\n";
            return 1;
        }
        QThread::msleep(500);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        auto logText = [&]() {
            QString t;
            for (int i = 0; i < x.logModel()->count(); ++i)
                t += x.logModel()->data(x.logModel()->index(i), SerialLogModel::TextRole).toString() + QLatin1Char('\n');
            return t;
        };
        auto waitDone = [&](int ms) {
            return waitFor([&] { return !x.transferActive(); }, ms);
        };
        auto waitLogContains = [&](const QString &needle, int ms) {
            return waitFor([&] { return logText().contains(needle); }, ms);
        };
        auto crcHex = [](const QByteArray &data) {
            const QByteArray c = XmodemTransfer::crc16Xmodem(data);
            const quint16 v = quint16((quint8(c[0]) << 8) | quint8(c[1]));
            return QStringLiteral("%1").arg(v, 4, 16, QLatin1Char('0')).toUpper();
        };

        QByteArray payload(1500, 0);
        for (int i = 0; i < payload.size(); ++i)
            payload[i] = static_cast<char>((i * 37 + 11) & 0xFF);
        const QString tmpPath = QDir::tempPath() + QStringLiteral("/lbview_xfer_test.bin");
        {
            QFile f(tmpPath);
            f.open(QIODevice::WriteOnly | QIODevice::Truncate);
            f.write(payload);
        }
        const QUrl tmpUrl = QUrl::fromLocalFile(tmpPath);

        QByteArray expect700(700, 0);
        for (int i = 0; i < 700; ++i)
            expect700[i] = static_cast<char>((i * 7 + 3) & 0xFF);

        // 1) YMODEM 发送（PC → STM32，固件命令 yrx）
        x.sendText(QStringLiteral("yrx"));
        x.xmodemSend(tmpUrl, 1);
        const bool ySendDone = waitDone(12000);
        const bool ySendOk = ySendDone && x.transferStatus().contains(QStringLiteral("传输完成"))
                && waitLogContains(QStringLiteral("YMODEM RX OK name=lbview_xfer_test.bin size=1500 crc16=") + crcHex(payload), 2000);
        check(QStringLiteral("YMODEM 真机发送（PC→STM32）"), ySendOk,
              QStringLiteral("status=%1 crc=%2 log=%3").arg(x.transferStatus(), crcHex(payload), logText().right(200)));
        QThread::msleep(350);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        // 2) YMODEM 接收（STM32 命令 ytx → PC）
        const QString recvPath = QDir::tempPath() + QStringLiteral("/lbview_xfer_recv_y.bin");
        QFile::remove(recvPath);
        x.sendText(QStringLiteral("ytx"));
        x.xmodemReceive(1, QUrl::fromLocalFile(recvPath));
        const bool yRecvDone = waitDone(12000);
        QByteArray gotY;
        {
            QFile f(recvPath);
            if (f.open(QIODevice::ReadOnly))
                gotY = f.readAll();
        }
        check(QStringLiteral("YMODEM 真机接收（STM32→PC）"),
              yRecvDone && x.transferStatus().contains(QStringLiteral("传输完成")) && gotY == expect700,
              QStringLiteral("status=%1 size=%2").arg(x.transferStatus()).arg(gotY.size()));
        QThread::msleep(350);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        // 3) XMODEM 发送（PC → STM32，固件命令 xrx）：1500 字节 → 12 块 1536 字节（0x1A 填充）
        QByteArray padded = payload;
        while (padded.size() % 128)
            padded.append(static_cast<char>(0x1A));
        x.clearLog();
        x.sendText(QStringLiteral("xrx"));
        x.xmodemSend(tmpUrl, 0);
        const bool xSendDone = waitDone(12000);
        const bool xSendOk = xSendDone && x.transferStatus().contains(QStringLiteral("传输完成"))
                && waitLogContains(QStringLiteral("XMODEM RX OK name=xmodem size=1536 crc16=") + crcHex(padded), 2000);
        check(QStringLiteral("XMODEM 真机发送（PC→STM32）"), xSendOk,
              QStringLiteral("status=%1 crc=%2 log=%3").arg(x.transferStatus(), crcHex(padded), logText().right(200)));
        QThread::msleep(350);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        // 4) XMODEM 接收（STM32 命令 xtx → PC）：700 字节 + 0x1A 填充到 768
        const QString recvXPath = QDir::tempPath() + QStringLiteral("/lbview_xfer_recv_x.bin");
        QFile::remove(recvXPath);
        x.sendText(QStringLiteral("xtx"));
        x.xmodemReceive(0, QUrl::fromLocalFile(recvXPath));
        const bool xRecvDone = waitDone(12000);
        QByteArray gotX;
        {
            QFile f(recvXPath);
            if (f.open(QIODevice::ReadOnly))
                gotX = f.readAll();
        }
        bool padOk = gotX.size() == 768 && gotX.left(700) == expect700;
        for (int i = 700; padOk && i < gotX.size(); ++i)
            padOk = (static_cast<quint8>(gotX.at(i)) == 0x1A);
        check(QStringLiteral("XMODEM 真机接收（STM32→PC）"),
              xRecvDone && x.transferStatus().contains(QStringLiteral("传输完成")) && padOk,
              QStringLiteral("status=%1 size=%2").arg(x.transferStatus()).arg(gotX.size()));

        x.closePort();
        QFile::remove(tmpPath);
        QFile::remove(recvPath);
        QFile::remove(recvXPath);
        QTextStream(stdout) << (failed ? "XFER TEST FAILED\n" : "XFER TEST OK\n");
        return failed ? 1 : 0;
    }

    // 0.2 RTT 日志模型与 SystemView 解析测试
    {
        RttLogModel log;
        log.append(0, QStringLiteral("boot"), 0);
        log.append(1, QStringLiteral("[ERROR] fail"), 3);
        log.append(0, QStringLiteral("hello"), 0);
        check(QStringLiteral("RTT 日志追加"), log.rowCount() == 3, QString::number(log.rowCount()));
        log.setFilterChannel(1);
        check(QStringLiteral("RTT 通道过滤"), log.rowCount() == 1
              && log.data(log.index(0), RttLogModel::TextRole).toString() == QStringLiteral("[ERROR] fail"),
              QString::number(log.rowCount()));
        log.setFilterChannel(-1);
        log.clear();
        check(QStringLiteral("RTT 日志清空"), log.rowCount() == 0);
    }
    {
        SystemViewParser parser(72000000);
        QByteArray stream;
        // TASK_INFO: id=2 prio=3 name=Sensor_Task
        stream.append(static_cast<char>(9));
        svU32(stream, 2);
        svU32(stream, 3);
        svString(stream, QByteArrayLiteral("Sensor_Task"));
        svU32(stream, 72000); // +1ms
        // STACK_INFO: id=2 base=0x20001200 size=192 usage=168
        stream.append(static_cast<char>(21));
        svU32(stream, 2);
        svU32(stream, 0x20001200);
        svU32(stream, 192);
        svU32(stream, 168);
        svU32(stream, 72000); // +1ms
        // TASK_START_EXEC id=2
        stream.append(static_cast<char>(4));
        svU32(stream, 2);
        svU32(stream, 0);
        // TASK_STOP_EXEC, +10ms
        stream.append(static_cast<char>(5));
        svU32(stream, 720000);
        // IDLE at same time, +5ms then TRACE_STOP
        stream.append(static_cast<char>(17));
        svU32(stream, 0);
        stream.append(static_cast<char>(11));
        svU32(stream, 360000);
        parser.feed(stream);
        const auto &tasks = parser.tasks();
        const auto task = tasks.value(2);
        const bool ok = tasks.contains(2)
            && task.name == QStringLiteral("Sensor_Task")
            && task.prio == 3
            && task.hasStack
            && task.stackSize == 192
            && task.stackUsage == 168
            && task.execTime == 720000
            && parser.segments().size() >= 1
            && parser.totalEventCount() >= 4;
        check(QStringLiteral("SystemView 解析任务/栈/运行片段"), ok,
              QStringLiteral("name=%1 prio=%2 stack=%3 exec=%4 segs=%5 events=%6")
                  .arg(task.name).arg(task.prio).arg(task.hasStack).arg(task.execTime)
                  .arg(parser.segments().size()).arg(parser.totalEventCount()));
    }

    {
        SystemViewParser demoParser(72000000);
        const QByteArray demo = buildDemoSystemViewStream(72000000);
        for (int i = 0; i < demo.size(); i += 48)
            demoParser.feed(demo.mid(i, 48));
        const auto tasks = demoParser.tasks();
        bool named = false;
        for (const auto &t : tasks) {
            if (t.id == 2 && t.name == QStringLiteral("Sensor_Task") && t.prio == 3 && t.hasStack)
                named = true;
        }
        check(QStringLiteral("SystemView 演示事件流"), named && tasks.size() >= 6 && demoParser.segments().size() > 50,
              QStringLiteral("tasks=%1 segs=%2 events=%3").arg(tasks.size()).arg(demoParser.segments().size()).arg(demoParser.totalEventCount()));
    }


    {
        // 主机连接前 RTT 缓冲可能残留旧会话事件；TRACE_START 必须丢弃它们并重开统计
        SystemViewParser parser(72000000);
        QByteArray stream;
        stream.append(static_cast<char>(6)); // TASK_START_READY id=4712 (旧会话)
        svU32(stream, 4712);
        svU32(stream, 360000);
        stream.append(static_cast<char>(4)); // TASK_START_EXEC id=4712
        svU32(stream, 4712);
        svU32(stream, 666);
        stream.append(static_cast<char>(17)); // IDLE
        svU32(stream, 1096);
        parser.feed(stream);
        const bool sawStale = parser.totalEventCount() == 3;

        QByteArray fresh;
        fresh.append(QByteArray(10, '\0')); // 同步零字节
        fresh.append(static_cast<char>(10)); // TRACE_START
        svU32(fresh, 0);
        fresh.append(static_cast<char>(9)); // TASK_INFO id=4712 name=ADCTask prio=24
        svU32(fresh, 4712);
        svU32(fresh, 24);
        svString(fresh, QByteArrayLiteral("ADCTask"));
        svU32(fresh, 0);
        fresh.append(static_cast<char>(4)); // TASK_START_EXEC +10ms
        svU32(fresh, 4712);
        svU32(fresh, 72000 * 10);
        fresh.append(static_cast<char>(17)); // IDLE +1ms
        svU32(fresh, 72000);
        parser.feed(fresh);

        const auto &tasks = parser.tasks();
        const auto task = tasks.value(4712);
        bool staleInEvents = false;
        for (const auto &ev : parser.events()) {
            if (ev.context.contains(QStringLiteral("Task4712")) || ev.resource.contains(QStringLiteral("Task4712")))
                staleInEvents = true;
        }
        const bool ok = sawStale && tasks.size() == 2 && tasks.value(-1).name == QStringLiteral("Idle")
            && task.name == QStringLiteral("ADCTask") && task.prio == 24
            && task.execTime == 72000
            && parser.totalEventCount() == 4
            && parser.events().size() == 4
            && parser.events().first().event == QStringLiteral("开始采集")
            && parser.events().first().timestamp == parser.timestampBase()
            && !staleInEvents;
        check(QStringLiteral("SystemView 会话切换丢弃旧事件"), ok,
              QStringLiteral("tasks=%1 name=%2 events=%3 stale=%4 exec=%5")
                  .arg(tasks.size()).arg(task.name).arg(parser.totalEventCount())
                  .arg(staleInEvents).arg(task.execTime));
    }

    {
        // 任务事件先到、TASK_INFO 后到时，历史事件里的任务名和优先级要回填
        SystemViewParser parser(72000000);
        QByteArray stream;
        stream.append(static_cast<char>(10)); // TRACE_START
        svU32(stream, 0);
        stream.append(static_cast<char>(4)); // TASK_START_EXEC id=7 (+5ms)
        svU32(stream, 7);
        svU32(stream, 72000 * 5);
        stream.append(static_cast<char>(9)); // TASK_INFO id=7 prio=3 name=Sensor_Task
        svU32(stream, 7);
        svU32(stream, 3);
        svString(stream, QByteArrayLiteral("Sensor_Task"));
        svU32(stream, 1000);
        parser.feed(stream);
        bool backfilled = false;
        for (const auto &ev : parser.events()) {
            if (ev.event == QStringLiteral("开始运行")
                && ev.context == QStringLiteral("Sensor_Task")
                && ev.resource == QStringLiteral("Sensor_Task")
                && ev.detail == QStringLiteral("优先级 3"))
                backfilled = true;
        }
        check(QStringLiteral("SystemView 任务名回填"), backfilled && parser.tasks().value(7).name == QStringLiteral("Sensor_Task"));
    }

    {
        // SYSDESC 是逗号分隔的 key=value：N=应用名、D=设备、O=OS、I#n=中断名
        SystemViewParser parser(72000000);
        QByteArray stream;
        stream.append(static_cast<char>(10)); // TRACE_START
        svU32(stream, 0);
        stream.append(static_cast<char>(14)); // SYSDESC
        svString(stream, QByteArrayLiteral("N=STM32F103 FreeRTOS Debug,D=STM32F103C8 Cortex-M3,O=FreeRTOS"));
        svU32(stream, 100);
        stream.append(static_cast<char>(14)); // SYSDESC
        svString(stream, QByteArrayLiteral("I#15=SysTick"));
        svU32(stream, 100);
        stream.append(static_cast<char>(2)); // ISR_ENTER 15
        svU32(stream, 15);
        svU32(stream, 72000);
        stream.append(static_cast<char>(3)); // ISR_EXIT
        svU32(stream, 360);
        parser.feed(stream);
        bool isrEnterNamed = false, isrExitNamed = false;
        for (const auto &ev : parser.events()) {
            if (ev.event == QStringLiteral("进入中断") && ev.context == QStringLiteral("SysTick") && ev.resource == QStringLiteral("#15"))
                isrEnterNamed = true;
            if (ev.event == QStringLiteral("退出中断") && ev.context == QStringLiteral("SysTick"))
                isrExitNamed = true;
        }
        bool segNamed = false;
        for (const auto &seg : parser.segments()) {
            if (seg.kind == QStringLiteral("isr") && seg.name == QStringLiteral("SysTick"))
                segNamed = true;
        }
        check(QStringLiteral("SystemView 系统描述与中断名"), parser.sysDesc() == QStringLiteral("STM32F103 FreeRTOS Debug")
              && parser.isrName(15) == QStringLiteral("SysTick") && isrEnterNamed && isrExitNamed && segNamed,
              QStringLiteral("sysDesc=%1 isr=%2 enter=%3 exit=%4 seg=%5").arg(parser.sysDesc(), parser.isrName(15))
                  .arg(isrEnterNamed).arg(isrExitNamed).arg(segNamed));
        // 非 key=value 形式描述保持原样显示（演示数据依赖此行为）
        SystemViewParser plainParser(72000000);
        QByteArray plain;
        plain.append(static_cast<char>(10)); svU32(plain, 0);
        plain.append(static_cast<char>(14)); svString(plain, QByteArrayLiteral("FreeRTOS V10.4.6 STM32F103C8T6")); svU32(plain, 100);
        plainParser.feed(plain);
        check(QStringLiteral("SystemView 自由文本系统描述"), plainParser.sysDesc() == QStringLiteral("FreeRTOS V10.4.6 STM32F103C8T6"), plainParser.sysDesc());
    }

    // 备份用户设置，测试结束后原样恢复，避免自测改写真实配置
    {
        const QString dll = defaultJLinkX64Path();
        JLinkApi api;
        QString loadError;
        const bool loaded = !dll.isEmpty() && api.load(dll, &loadError);
        check(QStringLiteral("JLink_x64.dll 加载与导出函数"), loaded,
              dll.isEmpty() ? QStringLiteral("未找到 JLink_x64.dll") : loadError);
        if (loaded)
            QTextStream(stdout) << "[INFO] J-Link USB present = " << (isJLinkPresent() ? "yes" : "no") << "\n";
        api.unload();
    }

    QSettings userSettings(QStringLiteral("LBView"), QStringLiteral("LBView"));
    const QStringList savedKeys = userSettings.allKeys();
    QVariantMap savedValues;
    for (const QString &key : savedKeys)
        savedValues.insert(key, userSettings.value(key));
    auto restoreUserSettings = [&]() {
        userSettings.clear();
        for (auto it = savedValues.cbegin(); it != savedValues.cend(); ++it)
            userSettings.setValue(it.key(), it.value());
        userSettings.sync();
    };

    // 0.3 逻辑分析仪解码测试（演示波形，不依赖硬件）
    {
        qputenv("LBVIEW_NO_AUTOSCAN", "1");
        LogicManager logic;
        logic.loadDemoData();
        QString text;
        const QVariantList rows = logic.decoded();
        for (const QVariant &v : rows)
            text += v.toMap().value(QStringLiteral("data")).toString();
        check(QStringLiteral("逻辑分析仪 UART 解码"),
              logic.sampleCount() == 200000 && logic.decodedCount() > 100
                  && text.contains(QStringLiteral("LBView UART #5")),
              QStringLiteral("samples=%1 rows=%2").arg(logic.sampleCount()).arg(logic.decodedCount()));
        QString owText;
        for (const QVariant &v : rows) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("protocol")).toString() == QStringLiteral("1-Wire"))
                owText += m.value(QStringLiteral("data")).toString() + QStringLiteral("|");
        }
        check(QStringLiteral("逻辑分析仪 1-Wire 解码"),
              owText == QStringLiteral("R|P|0xCC|0x44|"), owText.left(100));
        logic.setSearch(QStringLiteral("#"));
        const int filtered = logic.decodedCount();
        logic.setSearch(QString());
        check(QStringLiteral("逻辑分析仪解码搜索"), filtered == 5, QString::number(filtered));
        logic.setUartEncoding(2);
        const QString firstHex = logic.decoded().value(0).toMap().value(QStringLiteral("data")).toString();
        check(QStringLiteral("逻辑分析仪 HEX 格式"), firstHex == QStringLiteral("0x4C"), firstHex);
        logic.setUartChannel(-1);
        logic.setUartEncoding(0);
        logic.setI2cSda(4);
        logic.setI2cScl(5);
        QString i2cText;
        for (const QVariant &v : logic.decoded())
            i2cText += v.toMap().value(QStringLiteral("data")).toString() + QStringLiteral("|");
        check(QStringLiteral("逻辑分析仪 I2C 解码"),
              i2cText.contains(QStringLiteral("0xA0 (A)")) && i2cText.contains(QStringLiteral("0x12 (A)"))
                  && i2cText.contains(QStringLiteral("0x34 (A)")) && i2cText.contains(QStringLiteral("S|"))
                  && i2cText.contains(QStringLiteral("P|")),
              i2cText.left(80));
        logic.setI2cSda(-1);
        logic.setI2cScl(-1);

        // UART 帧格式：D7 演示 7E1，仅选择 7E1 时才能解出文本
        auto gatherUart = [&logic]() {
            QString t;
            for (const QVariant &v : logic.decoded()) {
                const QVariantMap m = v.toMap();
                if (m.value(QStringLiteral("protocol")).toString() == QStringLiteral("UART"))
                    t += m.value(QStringLiteral("data")).toString();
            }
            return t;
        };
        logic.setUartChannel(7);
        logic.setUartFormatIndex(4); // 7E1
        const QString fmt7e1 = gatherUart();
        logic.setUartFormatIndex(1); // 8E1 不匹配
        const QString fmt8e1 = gatherUart();
        check(QStringLiteral("逻辑分析仪 UART 帧格式（7E1/8E1）"),
              fmt7e1.contains(QStringLiteral("LBView 7E1 OK"))
                  && !fmt8e1.contains(QStringLiteral("LBView 7E1 OK")),
              QStringLiteral("7E1=%1 8E1=%2").arg(fmt7e1.left(30), fmt8e1.left(30)));
        logic.setUartFormatIndex(0);
        logic.setUartChannel(-1);

        // Modbus RTU 解码：演示数据 D0 末尾有一帧读保持寄存器请求
        logic.setDecodeFormat(0, QStringLiteral("modbus"));
        QString mbText;
        for (const QVariant &v : logic.decoded()) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("protocol")).toString() == QStringLiteral("Modbus"))
                mbText += m.value(QStringLiteral("data")).toString() + QStringLiteral("|");
        }
        check(QStringLiteral("逻辑分析仪 Modbus RTU 解码"),
              mbText.contains(QStringLiteral("从站 0x01"))
                  && mbText.contains(QStringLiteral("读保持寄存器"))
                  && mbText.contains(QStringLiteral("CRC OK")),
              mbText.left(120));
        logic.setDecodeFormat(0, QStringLiteral("none"));

        // CAN 解码：演示数据 D3 有一帧标准帧 ID 0x123 数据 12 34（125 kbps）
        logic.setCanBaudIndex(0);
        logic.setDecodeFormat(3, QStringLiteral("can"));
        QString canText;
        for (const QVariant &v : logic.decoded()) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("protocol")).toString() == QStringLiteral("CAN"))
                canText += m.value(QStringLiteral("data")).toString() + QStringLiteral("|");
        }
        check(QStringLiteral("逻辑分析仪 CAN 解码"),
              canText.contains(QStringLiteral("CAN 标准帧 0x123"))
                  && canText.contains(QStringLiteral("12 34")) && canText.contains(QStringLiteral("CRC OK")),
              canText.left(120));
        logic.setDecodeFormat(3, QStringLiteral("none"));
        logic.setCanBaudIndex(2);

        // LIN 解码：演示数据 D1 有一帧 ID 0x12 数据 11 22 33 44（19200 bps，增强校验）
        logic.setUartBaudIndex(1); // 19200
        logic.setDecodeFormat(1, QStringLiteral("lin"));
        QString linText;
        for (const QVariant &v : logic.decoded()) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("protocol")).toString() == QStringLiteral("LIN"))
                linText += m.value(QStringLiteral("data")).toString() + QStringLiteral("|");
        }
        check(QStringLiteral("逻辑分析仪 LIN 解码"),
              linText.contains(QStringLiteral("ID 0x12"))
                  && linText.contains(QStringLiteral("11 22 33 44"))
                  && linText.contains(QStringLiteral("校验 OK（增强）")),
              linText.left(120));
        logic.setDecodeFormat(1, QStringLiteral("none"));
        logic.setUartBaudIndex(4);

        // SPI 模式与触发位置配置
        logic.setSpiMode(3);
        const bool spiModeOk = logic.spiMode() == 3 && logic.spiModeLabels().size() == 4;
        logic.setSpiMode(0);
        logic.setTriggerPreIndex(3);
        const bool trigPreOk = logic.triggerPreIndex() == 3 && logic.triggerPreLabels().size() == 4;
        logic.setTriggerPreIndex(2);
        check(QStringLiteral("逻辑分析仪 SPI 模式与预触发配置"), spiModeOk && trigPreOk,
              QStringLiteral("spi=%1 pre=%2").arg(spiModeOk).arg(trigPreOk));
        // 以下为多协议解码的合成波形自测（I2S / JTAG / SWD / DMX512 / SMBus / HDLC-PPP / MIDI）
        {
            LogicManager lm;
            lm.setSampleRateIndex(6); // 1 MHz
            auto setBits = [](QByteArray &buf, int ch, int start, int len, int level) {
                const int a = qMax(0, start);
                const int b = qMin(buf.size(), start + len);
                for (int i = a; i < b; ++i) {
                    quint8 v = static_cast<quint8>(buf.at(i));
                    if (level) v |= quint8(1u << ch);
                    else v &= quint8(~(1u << ch));
                    buf[i] = static_cast<char>(v);
                }
            };
            auto clearRoles = [&lm]() {
                for (int c = 0; c < 8; ++c)
                    lm.setChannelRole(c, QStringLiteral("none"));
            };
            auto protoText = [&lm](const QString &proto) {
                QString t;
                for (const QVariant &v : lm.decoded()) {
                    const QVariantMap m = v.toMap();
                    if (m.value(QStringLiteral("protocol")).toString() == proto)
                        t += m.value(QStringLiteral("data")).toString() + QStringLiteral("|");
                }
                return t;
            };

            // I2S：标准 I2S 16 位，左声道 0x1234，右声道 0xFFFF
            {
                QByteArray b(600, 0);
                setBits(b, 0, 0, 10, 1);
                setBits(b, 0, 10, 140, 0);
                setBits(b, 0, 150, 450, 1);
                for (int rise = 16; rise < 300; rise += 8)
                    setBits(b, 1, rise, 4, 1);
                for (int i = 0; i < 16; ++i) {
                    if ((0x1234 >> (15 - i)) & 1)
                        setBits(b, 2, 24 + 8 * i - 2, 6, 1);
                    if ((0xFFFF >> (15 - i)) & 1)
                        setBits(b, 2, 160 + 8 * i - 2, 6, 1);
                }
                clearRoles();
                lm.setDecodeFormat(0, QStringLiteral("i2s"));
                lm.setDecodeFormat(1, QStringLiteral("i2s"));
                lm.setDecodeFormat(2, QStringLiteral("i2s"));
                lm.setI2sWordIndex(0);
                lm.setI2sFormatIndex(0);
                lm.loadRawData(b);
                const QString t = protoText(QStringLiteral("I2S"));
                check(QStringLiteral("逻辑分析仪 I2S 解码"),
                      t.contains(QStringLiteral("L 0x1234 (4660)")) && t.contains(QStringLiteral("R 0xFFFF (-1)")),
                      t.left(120));
            }

            // JTAG：移位 IR 4 位 0x5，移位 DR 8 位 TDI=0xA5 TDO=0x3C
            {
                QByteArray b(3000, 0);
                int pos = 20;
                auto jc = [&](int tms, int tdi, int tdo) {
                    setBits(b, 1, pos - 4, 8, tms);
                    setBits(b, 2, pos - 4, 8, tdi);
                    setBits(b, 3, pos - 4, 8, tdo);
                    setBits(b, 0, pos, 4, 1);
                    pos += 8;
                };
                jc(1, 0, 0);
                jc(0, 0, 0); // RTI
                jc(1, 0, 0); // SelDR
                jc(1, 0, 0); // SelIR
                jc(0, 0, 0); // CapIR
                jc(0, 0, 0); // ShiftIR
                jc(0, 1, 0);
                jc(0, 0, 0);
                jc(0, 1, 0);
                jc(1, 0, 0); // exit + emit IR
                jc(1, 0, 0); // UpdateIR
                jc(0, 0, 0); // RTI
                jc(1, 0, 0); // SelDR
                jc(0, 0, 0); // CapDR
                jc(0, 0, 0); // ShiftDR
                const int tdiBits[8] = {1, 0, 1, 0, 0, 1, 0, 1};
                const int tdoBits[8] = {0, 0, 1, 1, 1, 1, 0, 0};
                for (int i = 0; i < 8; ++i)
                    jc(i == 7 ? 1 : 0, tdiBits[i], tdoBits[i]);
                clearRoles();
                lm.setDecodeFormat(0, QStringLiteral("jtag"));
                lm.setDecodeFormat(1, QStringLiteral("jtag"));
                lm.setDecodeFormat(2, QStringLiteral("jtag"));
                lm.setDecodeFormat(3, QStringLiteral("jtag"));
                lm.loadRawData(b);
                const QString t = protoText(QStringLiteral("JTAG"));
                check(QStringLiteral("逻辑分析仪 JTAG 解码"),
                      t.contains(QStringLiteral("IR 0x5 (4 位)")) && t.contains(QStringLiteral("DR TDI=0xA5 TDO=0x3C (8 位)")),
                      t.left(120));
            }

            // SWD：DP 读，ACK OK，数据 0x12345678
            {
                QByteArray b(2000, 0);
                QVector<int> bits;
                bits << 1 << 0 << 1 << 0 << 1 << 0 << 0 << 1; // 请求
                bits << 1;                                       // turnaround
                bits << 1 << 0 << 0;                             // ACK=OK
                bits << 1;                                       // 读 turnaround
                for (int k = 0; k < 32; ++k)
                    bits << int((0x12345678u >> k) & 1u);
                bits << 1; // 偶校验位（数据 13 个 1）
                int pos = 40;
                for (int bit : bits) {
                    setBits(b, 1, pos - 2, 6, bit);
                    setBits(b, 0, pos, 4, 1);
                    pos += 8;
                }
                clearRoles();
                lm.setDecodeFormat(0, QStringLiteral("swd"));
                lm.setDecodeFormat(1, QStringLiteral("swd"));
                lm.loadRawData(b);
                const QString t = protoText(QStringLiteral("SWD"));
                check(QStringLiteral("逻辑分析仪 SWD 解码"),
                      t.contains(QStringLiteral("SWD 读 DP A[3:2]=2 · OK · 0x12345678")), t.left(120));
            }

            // DMX512：250 kbps，起始码 0x00，2 个时隙 0x11 0x22
            {
                QByteArray b(3000, static_cast<char>(0xFF));
                setBits(b, 0, 100, 100, 0); // Break 100us
                int p = 215;
                auto dmxByte = [&](int v) {
                    setBits(b, 0, p, 4, 0);
                    for (int i = 0; i < 8; ++i) {
                        if (((v >> i) & 1) == 0)
                            setBits(b, 0, p + (1 + i) * 4, 4, 0);
                    }
                    p += 40;
                };
                dmxByte(0x00);
                dmxByte(0x11);
                dmxByte(0x22);
                clearRoles();
                lm.setDecodeFormat(0, QStringLiteral("dmx"));
                lm.loadRawData(b);
                const QString t = protoText(QStringLiteral("DMX512"));
                check(QStringLiteral("逻辑分析仪 DMX512 解码"),
                      t.contains(QStringLiteral("起始码 0x00")) && t.contains(QStringLiteral("2 槽"))
                          && t.contains(QStringLiteral("11 22")),
                      t.left(120));
            }

            // SMBus：写 0x50，数据 0x11，带 PEC
            {
                QByteArray b(4000, 0);
                int pos = 0;
                auto seg = [&](int sda, int scl, int len) {
                    setBits(b, 0, pos, len, sda);
                    setBits(b, 1, pos, len, scl);
                    pos += len;
                };
                seg(1, 1, 50);
                seg(0, 1, 10); // START
                auto smbByte = [&](int v) {
                    for (int i = 7; i >= 0; --i) {
                        const int bit = (v >> i) & 1;
                        seg(bit, 0, 8);
                        seg(bit, 1, 8);
                    }
                    seg(0, 0, 8); // ACK
                    seg(0, 1, 8);
                };
                auto crc8 = [](quint8 v, quint8 crc) {
                    crc ^= v;
                    for (int i = 0; i < 8; ++i)
                        crc = (crc & 0x80) ? quint8((crc << 1) ^ 0x07) : quint8(crc << 1);
                    return crc;
                };
                const quint8 pec = crc8(0x11, crc8(0xA0, 0));
                smbByte(0xA0);
                smbByte(0x11);
                smbByte(pec);
                seg(0, 0, 8);
                seg(0, 1, 8);
                seg(1, 1, 20); // STOP
                clearRoles();
                lm.setDecodeFormat(0, QStringLiteral("smbus"));
                lm.setDecodeFormat(1, QStringLiteral("smbus"));
                lm.loadRawData(b);
                const QString t = protoText(QStringLiteral("SMBus"));
                check(QStringLiteral("逻辑分析仪 SMBus 解码"),
                      t.contains(QStringLiteral("写 0x50")) && t.contains(QStringLiteral("PEC OK")),
                      t.left(120));
            }

            // HDLC / PPP：0x7E 定界 + PPP FCS（协议 0x0021 IPv4）
            {
                QByteArray b(20000, static_cast<char>(0xFF));
                double pos = 100.0;
                const double bitDur = 1e6 / 57600.0;
                auto putByte = [&](int v) {
                    const int s = qRound(pos);
                    const int bl = qRound(bitDur);
                    setBits(b, 2, s, bl, 0);
                    for (int i = 0; i < 8; ++i) {
                        if (((v >> i) & 1) == 0)
                            setBits(b, 2, s + qRound((1.0 + i) * bitDur), bl, 0);
                    }
                    pos += 10.0 * bitDur;
                };
                QVector<int> frame = {0xFF, 0x03, 0x00, 0x21, 'A', 'B'};
                quint16 crc = 0xFFFF;
                for (int v : frame) {
                    crc ^= quint8(v);
                    for (int k = 0; k < 8; ++k)
                        crc = (crc & 1) ? quint16((crc >> 1) ^ 0x8408) : quint16(crc >> 1);
                }
                const quint16 fcs = quint16(crc ^ 0xFFFF);
                putByte(0x7E);
                for (int v : frame) putByte(v);
                putByte(fcs & 0xFF);
                putByte((fcs >> 8) & 0xFF);
                putByte(0x7E);
                clearRoles();
                lm.setUartBaudIndex(3); // 57600
                lm.setDecodeFormat(2, QStringLiteral("hdlc"));
                lm.loadRawData(b);
                const QString t = protoText(QStringLiteral("HDLC/PPP"));
                check(QStringLiteral("逻辑分析仪 HDLC/PPP 解码"),
                      t.contains(QStringLiteral("PPP 协议 0x0021 (IPv4)")) && t.contains(QStringLiteral("FCS OK")),
                      t.left(120));
            }

            // MIDI：Note On ch1 60 力度 100、Note Off ch1 60
            {
                QByteArray b(3000, static_cast<char>(0xFF));
                double pos = 100.0;
                const double bitDur = 32.0; // 1MHz / 31250
                auto midiByte = [&](int v) {
                    const int s = qRound(pos);
                    const int bl = qRound(bitDur);
                    setBits(b, 3, s, bl, 0);
                    for (int i = 0; i < 8; ++i) {
                        if (((v >> i) & 1) == 0)
                            setBits(b, 3, s + qRound((1.0 + i) * bitDur), bl, 0);
                    }
                    pos += 10.0 * bitDur;
                };
                midiByte(0x90); midiByte(0x3C); midiByte(0x64);
                midiByte(0x80); midiByte(0x3C); midiByte(0x00);
                clearRoles();
                lm.setDecodeFormat(3, QStringLiteral("midi"));
                lm.loadRawData(b);
                const QString t = protoText(QStringLiteral("MIDI"));
                check(QStringLiteral("逻辑分析仪 MIDI 解码"),
                      t.contains(QStringLiteral("Note On ch1 音 60 力度 100"))
                          && t.contains(QStringLiteral("Note Off ch1 音 60")),
                      t.left(120));
            }
            clearRoles();
            lm.setUartBaudIndex(4);
        }
        qunsetenv("LBVIEW_NO_AUTOSCAN");
    }

    // 0. 协议解析测试（不依赖串口硬件）
    {
        ProtocolParser parser;
        parser.setFormat(0);
        parser.setHeaderHex(QStringLiteral("AA 55"));
        parser.setTailHex(QStringLiteral("55 AA"));
        parser.setLengthPos(2);
        parser.setLengthBytes(1);
        parser.setCrcType(2);

        const QByteArray covered = QByteArray::fromHex("AA550301002C");
        const QByteArray frame = covered + ProtocolParser::computeCrc(covered, 2) + QByteArray::fromHex("55AA");
        parser.feed(frame);
        check(QStringLiteral("自定义帧解析"),
              parser.model()->count() == 1
                  && parser.model()->data(parser.model()->index(0), ProtocolLogModel::ValidRole).toBool());

        QByteArray badCrc = ProtocolParser::computeCrc(covered, 2);
        badCrc[0] = static_cast<char>(badCrc.at(0) ^ 0xFF);
        parser.feed(covered + badCrc + QByteArray::fromHex("55AA"));
        check(QStringLiteral("自定义帧 CRC 错误"),
              parser.model()->count() == 2
                  && !parser.model()->data(parser.model()->index(1), ProtocolLogModel::ValidRole).toBool());

        parser.clear();
        parser.setFormat(1);
        QByteArray rtu = QByteArray::fromHex("010304002A001E");
        rtu += ProtocolParser::computeCrc(rtu, 2);
        parser.feed(rtu);
        parser.flush();
        check(QStringLiteral("Modbus RTU 解析"),
              parser.model()->count() == 1
                  && parser.model()->data(parser.model()->index(0), ProtocolLogModel::ValidRole).toBool());

        parser.clear();
        parser.setFormat(2);
        const QByteArray payload = QByteArray::fromHex("010304002A001E");
        quint8 sum = 0;
        for (const char c : payload)
            sum = static_cast<quint8>(sum + static_cast<quint8>(c));
        const quint8 lrc = static_cast<quint8>(static_cast<quint8>(~sum) + 1);
        const QByteArray asciiFrame = ":" + payload.toHex().toUpper()
            + QStringLiteral("%1").arg(lrc, 2, 16, QLatin1Char('0')).toUpper().toLatin1() + "\r\n";
        parser.feed(asciiFrame);
        check(QStringLiteral("Modbus ASCII 解析"),
              parser.model()->count() == 1
                  && parser.model()->data(parser.model()->index(0), ProtocolLogModel::ValidRole).toBool());

        // 自定义解码脚本（协议插件）：逐行解析文本，跨包拼帧
        parser.clear();
        parser.setFormat(3);
        const QString scriptPath = QDir::tempPath() + QStringLiteral("/lbview_script_test.js");
        {
            QFile sf(scriptPath);
            if (sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                sf.write("var buf=\"\";\n"
                         "function hx(s){var a=[];for(var j=0;j<s.length;j++)a.push(s.charCodeAt(j));return lb.hex(a);}\n"
                         "function decode(bytes){\n"
                         "  for(var i=0;i<bytes.length;i++) buf+=String.fromCharCode(bytes[i]);\n"
                         "  var out=[]; var p;\n"
                         "  while((p=buf.indexOf('\\n'))>=0){\n"
                         "    var line=buf.slice(0,p); buf=buf.slice(p+1);\n"
                         "    if(line) out.push({ summary:'帧 '+line, rawHex:hx(line), fields:[{label:'A', value:line, tone:'data'}] });\n"
                         "  }\n"
                         "  return out;\n"
                         "}\n");
            }
        }
        const bool scriptLoaded = parser.loadScript(scriptPath);
        parser.feed("ab,1\nc");
        const int c1 = parser.model()->count();
        parser.feed(",2\n");
        const int c2 = parser.model()->count();
        const QString summary2 = c2 >= 2 ? parser.model()->data(parser.model()->index(1), ProtocolLogModel::SummaryRole).toString() : QString();
        const QString raw2 = c2 >= 2 ? parser.model()->data(parser.model()->index(1), ProtocolLogModel::RawRole).toString() : QString();
        const bool fieldsOk = c2 >= 2 && parser.model()->data(parser.model()->index(1), ProtocolLogModel::FieldsRole).toList().size() == 1;
        parser.setFormat(0);
        parser.setScriptPath(QString());
        QFile::remove(scriptPath);
        check(QStringLiteral("自定义解码脚本解析"),
              scriptLoaded && c1 == 1 && c2 == 2 && summary2 == QStringLiteral("帧 c,2")
                  && raw2 == QStringLiteral("63 2C 32") && fieldsOk,
              QStringLiteral("loaded=%1 c1=%2 c2=%3 summary=%4 raw=%5 status=%6").arg(scriptLoaded).arg(c1).arg(c2).arg(summary2, raw2, parser.scriptStatus()));
        const bool badScript = parser.loadScript(QDir::tempPath() + QStringLiteral("/lbview_no_such_script.js"));
        parser.setScriptPath(QString());
        check(QStringLiteral("自定义脚本加载失败提示"),
              !badScript && parser.scriptStatus().contains(QStringLiteral("无法打开")),
              parser.scriptStatus());
    }

    // 0.4 协议组帧发送测试（自定义帧 / Modbus RTU 03·06·16 / Modbus ASCII / HEX 原始发送）
    {
        ProtocolParser builder;
        builder.setFormat(0);
        builder.setHeaderHex(QStringLiteral("AA 55"));
        builder.setTailHex(QStringLiteral("55 AA"));
        builder.setLengthPos(2);
        builder.setLengthBytes(1);
        builder.setCrcType(2);
        const QVariantMap custom = builder.buildCustomFrame(QStringLiteral("03 01 00"));
        const QByteArray customBytes = QByteArray::fromHex(custom.value(QStringLiteral("wireHex")).toString().remove(QLatin1Char(' ')).toLatin1());
        builder.clear();
        builder.feed(customBytes);
        builder.flush();
        check(QStringLiteral("自定义帧组帧发送"),
              custom.value(QStringLiteral("ok")).toBool() && customBytes.size() == 10
                  && builder.model()->count() == 1
                  && builder.model()->data(builder.model()->index(0), ProtocolLogModel::ValidRole).toBool(),
              custom.value(QStringLiteral("preview")).toString());

        const QVariantMap bad = builder.buildCustomFrame(QStringLiteral("ABC"));
        check(QStringLiteral("自定义帧组帧校验"),
              !bad.value(QStringLiteral("ok")).toBool() && !bad.value(QStringLiteral("error")).toString().isEmpty(),
              bad.value(QStringLiteral("error")).toString());

        ProtocolParser rtu;
        rtu.setFormat(1);
        const QVariantMap r03 = rtu.buildModbusFrame(1, 3, 0, 10, QString());
        check(QStringLiteral("Modbus RTU 组帧（03 读寄存器）"),
              r03.value(QStringLiteral("ok")).toBool()
                  && r03.value(QStringLiteral("preview")).toString() == QStringLiteral("01 03 00 00 00 0A C5 CD"),
              r03.value(QStringLiteral("preview")).toString());
        rtu.clear();
        rtu.feed(QByteArray::fromHex(r03.value(QStringLiteral("wireHex")).toString().remove(QLatin1Char(' ')).toLatin1()));
        rtu.flush();
        check(QStringLiteral("Modbus RTU 组帧回环解析"),
              rtu.model()->count() == 1
                  && rtu.model()->data(rtu.model()->index(0), ProtocolLogModel::ValidRole).toBool());

        rtu.clear();
        const QVariantMap r06 = rtu.buildModbusFrame(1, 6, 1, 0, QStringLiteral("0x1234"));
        rtu.feed(QByteArray::fromHex(r06.value(QStringLiteral("wireHex")).toString().remove(QLatin1Char(' ')).toLatin1()));
        rtu.flush();
        const QVariantMap r16 = rtu.buildModbusFrame(1, 16, 0, 0, QStringLiteral("0x1111, 0x2222"));
        rtu.feed(QByteArray::fromHex(r16.value(QStringLiteral("wireHex")).toString().remove(QLatin1Char(' ')).toLatin1()));
        rtu.flush();
        check(QStringLiteral("Modbus RTU 写寄存器组帧（06/16）"),
              r06.value(QStringLiteral("ok")).toBool() && r16.value(QStringLiteral("ok")).toBool()
                  && r06.value(QStringLiteral("bytes")).toInt() == 8
                  && r16.value(QStringLiteral("bytes")).toInt() == 13
                  && rtu.model()->count() == 2,
              QStringLiteral("06=%1 | 16=%2 | rows=%3").arg(r06.value(QStringLiteral("preview")).toString(),
                                                            r16.value(QStringLiteral("preview")).toString()).arg(rtu.model()->count()));

        ProtocolParser asc;
        asc.setFormat(2);
        const QVariantMap ra = asc.buildModbusFrame(1, 6, 1, 0, QStringLiteral("0x1234"));
        asc.clear();
        asc.feed(QByteArray::fromHex(ra.value(QStringLiteral("wireHex")).toString().remove(QLatin1Char(' ')).toLatin1()));
        asc.flush();
        check(QStringLiteral("Modbus ASCII 组帧"),
              ra.value(QStringLiteral("ok")).toBool()
                  && ra.value(QStringLiteral("preview")).toString().startsWith(QStringLiteral(":"))
                  && ra.value(QStringLiteral("preview")).toString().endsWith(QStringLiteral("\\r\\n"))
                  && asc.model()->count() == 1
                  && asc.model()->data(asc.model()->index(0), ProtocolLogModel::ValidRole).toBool(),
              ra.value(QStringLiteral("preview")).toString());

        const QVariantMap invalid = rtu.buildModbusFrame(0, 3, 0, 0, QString());
        check(QStringLiteral("Modbus 组帧参数校验"),
              !invalid.value(QStringLiteral("ok")).toBool() && !invalid.value(QStringLiteral("error")).toString().isEmpty(),
              invalid.value(QStringLiteral("error")).toString());

        SerialSession demoSession(QStringLiteral("demo"));
        demoSession.loadDemoData();
        const int rowsBefore = demoSession.logModel()->count();
        const qint64 txBefore = demoSession.txBytes();
        demoSession.sendHexBytes(QStringLiteral("AA 55 03 BB"));
        check(QStringLiteral("HEX 原始字节发送（演示模式）"),
              demoSession.txBytes() == txBefore + 4 && demoSession.logModel()->count() == rowsBefore + 1
                  && demoSession.logModel()->data(demoSession.logModel()->index(rowsBefore), SerialLogModel::TextRole).toString() == QStringLiteral("AA 55 03 BB"),
              demoSession.logModel()->data(demoSession.logModel()->index(rowsBefore), SerialLogModel::TextRole).toString());
    }

    // 0.45 XMODEM / YMODEM 传输引擎测试（发送端与接收端内存直连，含块号回绕）
    {
        check(QStringLiteral("XMODEM CRC16 标准向量"),
              XmodemTransfer::crc16Xmodem(QByteArrayLiteral("123456789")) == QByteArray::fromHex("31C3"),
              QString::fromLatin1(XmodemTransfer::crc16Xmodem(QByteArrayLiteral("123456789")).toHex()));

        auto makeSample = [](int size) {
            QByteArray d(size, 0);
            for (int i = 0; i < size; ++i)
                d[i] = static_cast<char>((i * 37 + 11) & 0xFF);
            return d;
        };

        auto runPair = [](XmodemTransfer::Protocol proto, const QByteArray &data, const QString &name,
                          QByteArray *recvData, QString *recvName, bool *ok) {
            XmodemTransfer sender;
            XmodemTransfer receiver;
            bool sDone = false, rDone = false, sOk = false, rOk = false;
            QObject::connect(&sender, &XmodemTransfer::finished, [&](bool good, const QString &) { sDone = true; sOk = good; });
            QObject::connect(&receiver, &XmodemTransfer::finished, [&](bool good, const QString &) { rDone = true; rOk = good; });
            receiver.startReceive(proto);
            sender.startSend(data, name, proto);
            QByteArray toSender = receiver.pollTimeout();
            QByteArray toReceiver;
            int guard = 0;
            while (!sDone || !rDone) {
                if (guard++ > 5000)
                    break;
                bool moved = false;
                if (!toSender.isEmpty()) {
                    QByteArray out;
                    sender.feed(toSender, &out);
                    toReceiver += out;
                    toSender.clear();
                    moved = true;
                }
                if (!toReceiver.isEmpty()) {
                    QByteArray out;
                    receiver.feed(toReceiver, &out);
                    toSender += out;
                    toReceiver.clear();
                    moved = true;
                }
                if (!moved) {
                    const QByteArray a = sender.pollTimeout();
                    if (!a.isEmpty()) { toReceiver += a; moved = true; }
                    const QByteArray b = receiver.pollTimeout();
                    if (!b.isEmpty()) { toSender += b; moved = true; }
                    if (!moved)
                        break;
                }
            }
            *recvData = receiver.receivedData();
            *recvName = receiver.receivedName();
            *ok = sOk && rOk && sDone && rDone;
        };

        QByteArray rx;
        QString rxName;
        bool ok = false;

        // XMODEM：33000 字节 → 258 块，覆盖块号 255→0 回绕；接收端保留 0x1A 填充
        const QByteArray xdata = makeSample(33000);
        runPair(XmodemTransfer::Xmodem, xdata, QStringLiteral("x.bin"), &rx, &rxName, &ok);
        const int xExpected = ((xdata.size() + 127) / 128) * 128;
        check(QStringLiteral("XMODEM 发送/接收回环（含块号回绕）"),
              ok && rx.size() == xExpected && rx.left(xdata.size()) == xdata,
              QStringLiteral("ok=%1 size=%2 expected=%3").arg(ok).arg(rx.size()).arg(xExpected));

        // YMODEM：2500 字节，1K 块 + 文件名/大小头块，接收端按大小裁剪
        const QByteArray ydata = makeSample(2500);
        runPair(XmodemTransfer::Ymodem, ydata, QStringLiteral("firmware.bin"), &rx, &rxName, &ok);
        check(QStringLiteral("YMODEM 发送/接收回环"),
              ok && rx == ydata && rxName == QStringLiteral("firmware.bin"),
              QStringLiteral("ok=%1 size=%2 name=%3").arg(ok).arg(rx.size()).arg(rxName));
    }

    // 0.46 数据绘图协议引擎测试（FireWater / JustFloat / RawData）
    {
        PlotEngine plot;
        plot.setProtocol(PlotEngine::FireWater);
        plot.feed(QByteArrayLiteral("d:1.5,2.5\n1,2,3\r\nbad\n"));
        plot.feed(QByteArrayLiteral("p:4,5")); // 半帧
        plot.feed(QByteArrayLiteral(",6\n"));
        check(QStringLiteral("FireWater 文本 CSV 解析"),
              plot.frameCount() == 3 && plot.channelCount() == 3
                  && qAbs(plot.valueAt(0, 0) - 1.5f) < 1e-5f
                  && qAbs(plot.valueAt(1, 2) - 3.0f) < 1e-5f
                  && qAbs(plot.valueAt(2, 1) - 5.0f) < 1e-5f
                  && plot.xAt(0) == 0.0 && plot.xAt(2) == 2.0,
              QStringLiteral("frames=%1 ch=%2").arg(plot.frameCount()).arg(plot.channelCount()));

        auto appendLeFloat = [](QByteArray &b, float f) {
            quint32 u = 0;
            std::memcpy(&u, &f, 4);
            for (int i = 0; i < 4; ++i)
                b.append(static_cast<char>((u >> (8 * i)) & 0xFF));
        };
        auto tail = QByteArray::fromHex("0000807F");
        QByteArray f1;
        appendLeFloat(f1, 1.25f);
        appendLeFloat(f1, -2.5f);
        f1 += tail;
        QByteArray f2;
        appendLeFloat(f2, 10.0f);
        appendLeFloat(f2, 20.0f);
        appendLeFloat(f2, 30.0f);
        f2 += tail;

        plot.setProtocol(PlotEngine::JustFloat);
        plot.feed(f1.left(6)); // 半帧
        plot.feed(f1.mid(6) + f2);
        check(QStringLiteral("JustFloat 二进制浮点解析"),
              plot.frameCount() == 2 && plot.channelCount() == 3
                  && qAbs(plot.valueAt(0, 0) - 1.25f) < 1e-5f
                  && qAbs(plot.valueAt(0, 1) + 2.5f) < 1e-5f
                  && qAbs(plot.valueAt(1, 2) - 30.0f) < 1e-5f
                  && plot.xAt(1) == 1.0,
              QStringLiteral("frames=%1 ch=%2").arg(plot.frameCount()).arg(plot.channelCount()));

        plot.setProtocol(PlotEngine::RawData);
        plot.feed(QByteArray(100, 'A'));
        check(QStringLiteral("RawData 原始字节模式"),
              plot.frameCount() == 0 && plot.channelCount() == 0 && plot.rawBytes() == 100,
              QStringLiteral("frames=%1 bytes=%2").arg(plot.frameCount()).arg(plot.rawBytes()));

        plot.setProtocol(PlotEngine::FireWater);
        plot.feed(QByteArrayLiteral("a:1,2,3\n"));
        plot.setChannelVisible(1, false);
        const QVariantList chs = plot.channels();
        const bool visOk = plot.channelCount() == 3 && chs.size() == 3
                && !plot.channelVisible(1) && plot.channelVisible(0)
                && !chs.at(1).toMap().value(QStringLiteral("visible")).toBool();
        plot.toggleChannel(1);
        check(QStringLiteral("通道显示/隐藏切换"), visOk && plot.channelVisible(1),
              QStringLiteral("count=%1").arg(plot.channelCount()));

        plot.feed(QByteArrayLiteral("c:7,8,9\n"));
        const double ta = plot.timeMsAt(plot.frameCount() - 2);
        const double tb = plot.timeMsAt(plot.frameCount() - 1);
        check(QStringLiteral("绘图帧时间戳单调递增"),
              plot.frameCount() >= 2 && tb >= ta && plot.latestTimeMs() == tb,
              QStringLiteral("t0=%1 t1=%2").arg(ta).arg(tb));

        const QString csvPath = QDir::tempPath() + QStringLiteral("/lbview_plot_test.csv");
        plot.feed(QByteArrayLiteral("b:4,5,6\n"));
        const bool csvOk = plot.exportCsv(QUrl::fromLocalFile(csvPath));
        QString csv;
        {
            QFile f(csvPath);
            if (f.open(QIODevice::ReadOnly))
                csv = QString::fromUtf8(f.readAll());
        }
        QFile::remove(csvPath);
        check(QStringLiteral("绘图 CSV 导出"),
              csvOk && csv.startsWith(QStringLiteral("sample,CH0,CH1,CH2"))
                  && csv.contains(QStringLiteral("2,4,5,6")),
              csv.left(80).replace(QLatin1Char('\n'), QLatin1Char('|')));
    }

    // ===== 跳变表位并行构建优化 =====
    {
        LogicManager lm;
        lm.setPersistConfig(false);
        lm.setSampleRateIndex(6);
        QByteArray small(4097, 0);
        quint32 seed = 0x12345678u;
        for (int i = 0; i < small.size(); ++i) {
            seed = seed * 1664525u + 1013904223u;
            small[i] = static_cast<char>(seed >> 24);
        }
        lm.loadRawData(small);
        bool same = true;
        for (int ch = 0; ch < 8; ++ch) {
            QVector<quint32> ref;
            bool prev = ((static_cast<quint8>(small.at(0)) >> ch) & 1) != 0;
            const bool init = prev;
            for (int i = 1; i < small.size(); ++i) {
                const bool cur = ((static_cast<quint8>(small.at(i)) >> ch) & 1) != 0;
                if (cur != prev)
                    ref.append(static_cast<quint32>(i));
                prev = cur;
            }
            if (lm.initialBit(ch) != init || lm.edges(ch) != ref)
                same = false;
        }
        check(QStringLiteral("跳变表：位并行构建与逐样本结果一致"), same,
              QStringLiteral("edges=%1").arg(lm.edges(0).size()));

        QByteArray big(4 * 1024 * 1024, 0);
        for (int i = 0; i < big.size(); ++i)
            big[i] = static_cast<char>(i & 0xFF);
        QElapsedTimer t;
        t.start();
        lm.loadRawData(big);
        const qint64 elapsedMs = t.elapsed();
        QTextStream(stdout) << "  [BENCH] 4MB 样本构建跳变表+解码: " << elapsedMs << " ms\n";
        check(QStringLiteral("跳变表：4MB 样本载入（构建跳变表+解码）耗时"),
              elapsedMs < 400 && lm.sampleCount() == quint64(big.size())
                  && lm.edges(0).size() == big.size() - 1,
              QStringLiteral("%1 ms，e0=%2 e7=%3").arg(elapsedMs).arg(lm.edges(0).size()).arg(lm.edges(7).size()));
    }

    // ===== 解码结果模型（LogicDecodeModel）增量同步 =====
    {
        LogicDecodeModel model;
        auto mk = [](int i) {
            LogicDecodeModel::Row r;
            r.protocol = QStringLiteral("UART");
            r.label = QStringLiteral("D0");
            r.data = QStringLiteral("0x%1").arg(i, 2, 16, QLatin1Char('0')).toUpper().replace(QStringLiteral("0X"), QStringLiteral("0x"));
            r.startSample = i * 100;
            r.endSample = i * 100 + 80;
            return r;
        };
        int insertCount = 0, removeCount = 0, resetCount = 0;
        int lastInsFirst = -1, lastInsLast = -1;
        int lastRemFirst = -1, lastRemLast = -1;
        QObject::connect(&model, &QAbstractItemModel::rowsInserted, [&](const QModelIndex &, int f, int l) {
            ++insertCount;
            lastInsFirst = f;
            lastInsLast = l;
        });
        QObject::connect(&model, &QAbstractItemModel::rowsRemoved, [&](const QModelIndex &, int f, int l) {
            ++removeCount;
            lastRemFirst = f;
            lastRemLast = l;
        });
        QObject::connect(&model, &QAbstractItemModel::modelReset, [&] { ++resetCount; });

        QVector<LogicDecodeModel::Row> rows;
        for (int i = 0; i < 10; ++i)
            rows.append(mk(i));
        model.syncFrom(rows, 1000000.0);
        const QVariant time1 = model.data(model.index(1), LogicDecodeModel::TimeMsRole);
        const QVariant width1 = model.data(model.index(1), LogicDecodeModel::WidthUsRole);
        check(QStringLiteral("解码模型：首次填充与角色格式"),
              model.rowCount() == 10 && insertCount == 1 && removeCount == 0 && resetCount == 0
                  && time1.toString() == QStringLiteral("0.100")
                  && width1.toString() == QStringLiteral("80.0")
                  && model.data(model.index(1), LogicDecodeModel::DataRole).toString() == QStringLiteral("0x01")
                  && model.data(model.index(1), LogicDecodeModel::ProtocolRole).toString() == QStringLiteral("UART")
                  && model.data(model.index(1), LogicDecodeModel::StartSampleRole).toULongLong() == 100
                  && model.data(model.index(1), LogicDecodeModel::EndSampleRole).toULongLong() == 180,
              QStringLiteral("rows=%1 ins=%2 time=%3 width=%4")
                  .arg(model.rowCount()).arg(insertCount).arg(time1.toString(), width1.toString()));

        // 尾部追加：只通知新增行
        for (int i = 10; i < 12; ++i)
            rows.append(mk(i));
        model.syncFrom(rows, 1000000.0);
        check(QStringLiteral("解码模型：尾部追加只插入新行"),
              model.rowCount() == 12 && insertCount == 2 && removeCount == 0 && resetCount == 0
                  && lastInsFirst == 10 && lastInsLast == 11,
              QStringLiteral("rows=%1 ins=%2 [%3,%4]")
                  .arg(model.rowCount()).arg(insertCount).arg(lastInsFirst).arg(lastInsLast));

        // 相同内容重复同步：不发任何通知
        model.syncFrom(rows, 1000000.0);
        check(QStringLiteral("解码模型：相同内容同步无通知"),
              insertCount == 2 && removeCount == 0 && resetCount == 0, QStringLiteral("ins=%1").arg(insertCount));

        // 超过上限后滚动淘汰：头部删除 + 尾部插入，保持中间不动
        QVector<LogicDecodeModel::Row> rolled;
        for (int i = 4; i < 14; ++i)
            rolled.append(mk(i));
        model.syncFrom(rolled, 1000000.0);
        bool contentOk = model.rowCount() == 10;
        for (int i = 0; i < model.rowCount() && contentOk; ++i) {
            if (model.data(model.index(i), LogicDecodeModel::DataRole).toString() != rolled.at(i).data)
                contentOk = false;
        }
        check(QStringLiteral("解码模型：滚动窗口只删头部与追加尾部"),
              contentOk && removeCount == 1 && lastRemFirst == 0 && lastRemLast == 3
                  && insertCount == 3 && lastInsFirst == 8 && lastInsLast == 9 && resetCount == 0,
              QStringLiteral("rem=%1 [%2,%3] ins=%4 [%5,%6]")
                  .arg(removeCount).arg(lastRemFirst).arg(lastRemLast)
                  .arg(insertCount).arg(lastInsFirst).arg(lastInsLast));

        // 采样率变化：已保留行的时间/宽度按新采样率重算
        model.syncFrom(rolled, 2000000.0);
        check(QStringLiteral("解码模型：采样率变化后重算时间宽度"),
              model.data(model.index(0), LogicDecodeModel::TimeMsRole).toString() == QStringLiteral("0.200")
                  && model.data(model.index(0), LogicDecodeModel::WidthUsRole).toString() == QStringLiteral("40.0")
                  && model.rowCount() == 10,
              model.data(model.index(0), LogicDecodeModel::TimeMsRole).toString() + QStringLiteral(" ms / ")
                  + model.data(model.index(0), LogicDecodeModel::WidthUsRole).toString() + QStringLiteral(" us"));

        // toVariantList 保持旧 decoded() 的键集合
        const QVariantList list = model.toVariantList();
        const QVariantMap firstMap = list.isEmpty() ? QVariantMap() : list.first().toMap();
        check(QStringLiteral("解码模型：toVariantList 键与旧 decoded() 一致"),
              list.size() == 10
                  && firstMap.value(QStringLiteral("protocol")).toString() == QStringLiteral("UART")
                  && firstMap.value(QStringLiteral("label")).toString() == QStringLiteral("D0")
                  && firstMap.value(QStringLiteral("timeMs")).toString() == QStringLiteral("0.200")
                  && firstMap.value(QStringLiteral("widthUs")).toString() == QStringLiteral("40.0")
                  && firstMap.value(QStringLiteral("data")).toString() == QStringLiteral("0x04")
                  && firstMap.contains(QStringLiteral("startSample"))
                  && firstMap.contains(QStringLiteral("endSample")),
              QStringLiteral("size=%1 keys=%2").arg(list.size()).arg(firstMap.keys().join(QLatin1Char(','))));
    }

    // ===== 预触发滚动裁剪：边沿表前移与重新载入后缀一致 =====
    {
        QByteArray buf(3000, 0);
        quint32 seed = 0xACE12345u;
        for (int i = 0; i < buf.size(); ++i) {
            seed = seed * 1664525u + 1013904223u;
            buf[i] = static_cast<char>(seed >> 24);
        }
        const int drop = 1234;
        LogicManager full;
        full.setPersistConfig(false);
        full.loadRawData(buf);
        full.trimFrontSamples(drop);
        LogicManager suffix;
        suffix.setPersistConfig(false);
        suffix.loadRawData(buf.mid(drop));
        bool same = full.sampleCount() == suffix.sampleCount();
        for (int ch = 0; ch < 8 && same; ++ch) {
            if (full.initialBit(ch) != suffix.initialBit(ch) || full.edges(ch) != suffix.edges(ch))
                same = false;
        }
        // 丢弃到空、丢弃 0、越界等边界
        full.trimFrontSamples(0);
        const bool zeroOk = full.sampleCount() == quint64(buf.size() - drop);
        full.trimFrontSamples(999999);
        const bool emptyOk = full.sampleCount() == 0 && full.edges(0).isEmpty()
                && full.initialBit(0) == false;
        check(QStringLiteral("预触发裁剪：边沿表前移与重新扫描后缀一致"),
              same && zeroOk && emptyOk,
              QStringLiteral("same=%1 zero=%2 empty=%3").arg(same).arg(zeroOk).arg(emptyOk));
    }

    // ===== 串口日志模型：时间缓存 / HEX 缓存 / 过滤 =====
    {
        SerialLogModel m;
        m.appendRow(0, QByteArray::fromHex("AA5501"), QStringLiteral("xx"));
        m.appendRow(1, QByteArray::fromHex("0F"), QStringLiteral("yy"));
        m.appendRow(2, QByteArray(), QStringLiteral("sys line"));
        const QString t0 = m.data(m.index(0), SerialLogModel::TimeRole).toString();
        const bool timeOk = t0.size() == 12 && t0.at(2) == QLatin1Char(':') && t0.at(8) == QLatin1Char('.');
        m.setHexMode(true);
        const bool hexOk = m.data(m.index(0), SerialLogModel::TextRole).toString() == QStringLiteral("AA 55 01")
                && m.data(m.index(1), SerialLogModel::TextRole).toString() == QStringLiteral("0F")
                && m.data(m.index(2), SerialLogModel::TextRole).toString() == QStringLiteral("sys line")
                && m.data(m.index(2), SerialLogModel::RichTextRole).toString().isEmpty();
        m.setFilterText(QStringLiteral("55 01"));
        const bool filterHexOk = m.count() == 1 && m.totalCount() == 3;
        m.setFilterText(QStringLiteral("sys"));
        const int filterTextCount = m.count();
        m.setFilterText(QString());
        m.setHexMode(false);
        const bool backOk = m.count() == 3 && m.data(m.index(0), SerialLogModel::TextRole).toString() == QStringLiteral("xx")
                && m.data(m.index(1), SerialLogModel::TextRole).toString() == QStringLiteral("yy");
        m.setFilterText(QStringLiteral("yy"));
        const int filterPlainCount = m.count();
        m.setFilterText(QString());
        // redecodeRx 后 HEX 缓存仍对应原始字节（raw 未变）
        m.setHexMode(true);
        m.redecodeRx([](const QByteArray &raw) { return QString::fromLatin1(raw.toHex(' ').toUpper()); });
        const bool redecodeOk = m.data(m.index(0), SerialLogModel::TextRole).toString() == QStringLiteral("AA 55 01");
        check(QStringLiteral("日志模型：时间/HEX 缓存与过滤"),
              timeOk && hexOk && filterHexOk && filterTextCount == 1 && backOk
                  && filterPlainCount == 1 && redecodeOk,
              QStringLiteral("time=%1 hex=%2 fh=%3 ft=%4 back=%5 fp=%6 rd=%7")
                  .arg(timeOk).arg(hexOk).arg(filterHexOk).arg(filterTextCount).arg(backOk)
                  .arg(filterPlainCount).arg(redecodeOk));
    }

    // ===== 串口日志模型批量追加：整批一次行插入通知 =====
    {
        SerialLogModel m;
        int inserts = 0, removes = 0, counts = 0;
        QObject::connect(&m, &QAbstractItemModel::rowsInserted, [&](const QModelIndex &, int, int) { ++inserts; });
        QObject::connect(&m, &QAbstractItemModel::rowsRemoved, [&](const QModelIndex &, int, int) { ++removes; });
        QObject::connect(&m, &SerialLogModel::countChanged, [&] { ++counts; });
        m.setFilterText(QStringLiteral("keep"));
        const int countsBefore = counts;
        QVector<SerialLogModel::PendingRow> batch;
        for (int i = 0; i < 6; ++i) {
            SerialLogModel::PendingRow p;
            p.dir = 0;
            p.raw = QByteArray::number(i);
            p.text = (i % 2 == 0) ? QStringLiteral("keep-%1").arg(i) : QStringLiteral("drop-%1").arg(i);
            batch.append(p);
        }
        m.appendRows(batch);
        const bool firstOk = m.count() == 3 && m.totalCount() == 6 && inserts == 1 && removes == 0
                && counts == countsBefore + 1
                && m.data(m.index(2), SerialLogModel::TextRole).toString() == QStringLiteral("keep-4");
        // 大批量触发溢出淘汰：整批仍只发一次插入通知
        m.setFilterText(QString());
        QVector<SerialLogModel::PendingRow> big;
        big.reserve(5000);
        for (int i = 0; i < 5000; ++i) {
            SerialLogModel::PendingRow p;
            p.dir = 0;
            p.text = QStringLiteral("big-%1").arg(i);
            big.append(p);
        }
        const int insBefore = inserts;
        m.appendRows(big);
        const bool bigOk = m.totalCount() == 5000 && m.count() == 5000 && inserts == insBefore + 1
                && removes >= 1
                && m.data(m.index(0), SerialLogModel::TextRole).toString() == QStringLiteral("big-0")
                && m.data(m.index(4999), SerialLogModel::TextRole).toString() == QStringLiteral("big-4999");
        check(QStringLiteral("日志模型：批量追加整批一次插入通知（含过滤与溢出）"), firstOk && bigOk,
              QStringLiteral("first=%1 big=%2 total=%3 vis=%4 ins=%5 rem=%6")
                  .arg(firstOk).arg(bigOk).arg(m.totalCount()).arg(m.count()).arg(inserts).arg(removes));
    }

    // ===== RTT 日志模型批量追加：整批一次行插入通知（含通道过滤） =====
    {
        RttLogModel m;
        int inserts = 0, counts = 0;
        QObject::connect(&m, &QAbstractItemModel::rowsInserted, [&](const QModelIndex &, int, int) { ++inserts; });
        QObject::connect(&m, &RttLogModel::countChanged, [&] { ++counts; });
        QVector<RttLogModel::PendingRow> b;
        for (int i = 0; i < 4; ++i) {
            RttLogModel::PendingRow p;
            p.channel = i % 2;
            p.time = QStringLiteral("12:00:0%1.000").arg(i);
            p.text = QStringLiteral("[INFO] line %1").arg(i);
            p.level = 1;
            b.append(p);
        }
        m.appendRows(b);
        const bool allOk = m.count() == 4 && m.totalCount() == 4 && inserts == 1 && counts == 1;
        m.setFilterChannel(1);
        QVector<RttLogModel::PendingRow> b2;
        for (int i = 0; i < 3; ++i) {
            RttLogModel::PendingRow p;
            p.channel = (i == 1) ? 0 : 1;
            p.time = QStringLiteral("12:00:1%1.000").arg(i);
            p.text = QStringLiteral("line %1").arg(i);
            b2.append(p);
        }
        const int insBefore = inserts, cntBefore = counts;
        m.appendRows(b2);
        const bool filterOk = m.count() == 4 && m.totalCount() == 7 && inserts == insBefore + 1
                && counts == cntBefore + 1
                && m.data(m.index(2), RttLogModel::TextRole).toString() == QStringLiteral("line 0")
                && m.data(m.index(3), RttLogModel::TextRole).toString() == QStringLiteral("line 2");
        QVector<RttLogModel::PendingRow> b3;
        RttLogModel::PendingRow miss;
        miss.channel = 0;
        miss.text = QStringLiteral("other");
        b3.append(miss);
        m.appendRows(b3);
        const bool missOk = m.count() == 4 && m.totalCount() == 8 && inserts == insBefore + 1 && counts == cntBefore + 1;
        check(QStringLiteral("RTT 日志模型：批量追加整批一次插入通知（含通道过滤）"), allOk && filterOk && missOk,
              QStringLiteral("all=%1 filter=%2 miss=%3 total=%4 vis=%5 ins=%6")
                  .arg(allOk).arg(filterOk).arg(missOk).arg(m.totalCount()).arg(m.count()).arg(inserts));
    }

    // ===== 串口日志溢出：成批淘汰旧行使用增量删除通知 =====
    {
        SerialLogModel m;
        int inserts = 0, removes = 0, resets = 0;
        QObject::connect(&m, &QAbstractItemModel::rowsInserted, [&](const QModelIndex &, int, int) { ++inserts; });
        QObject::connect(&m, &QAbstractItemModel::rowsRemoved, [&](const QModelIndex &, int, int) { ++removes; });
        QObject::connect(&m, &QAbstractItemModel::modelReset, [&] { ++resets; });
        const int total = 5300;
        for (int i = 0; i < total; ++i)
            m.appendRow(0, QByteArray(), QStringLiteral("line-%1").arg(i));
        const QString firstText = m.data(m.index(0), SerialLogModel::TextRole).toString();
        const QString lastText = m.data(m.index(m.count() - 1), SerialLogModel::TextRole).toString();
        check(QStringLiteral("日志模型：溢出成批淘汰旧行使用增量删除通知"),
              m.count() == 4300 && resets == 0 && removes == 1 && inserts == total
                  && firstText == QStringLiteral("line-1000") && lastText == QStringLiteral("line-5299"),
              QStringLiteral("count=%1 resets=%2 removes=%3 inserts=%4 first=%5 last=%6")
                  .arg(m.count()).arg(resets).arg(removes).arg(inserts).arg(firstText, lastText));
    }

    // ===== 长连续采集保留条目上限：超出后丢弃最旧条目并保持有序与最新结果 =====
    {
        auto configure = [](LogicManager &lm) {
            lm.setSampleRateIndex(6);
            lm.setSampleMode(0);
            lm.setUartChannel(0);
            lm.setUartBaudIndex(4);
            lm.setUartEncoding(0);
            lm.setUartFormatIndex(0);
            lm.setModbusChannel(-1);
            lm.setCanChannel(-1);
            lm.setLinChannel(-1);
            lm.setI2sWs(-1);
            lm.setI2sBclk(-1);
            lm.setI2sSd(-1);
            lm.setJtagTck(-1);
            lm.setJtagTms(-1);
            lm.setSwdClk(-1);
            lm.setSwdIo(-1);
            lm.setDmxChannel(-1);
            lm.setHdlcChannel(-1);
            lm.setMidiChannel(-1);
            lm.setSmbusSda(-1);
            lm.setSmbusScl(-1);
            lm.setOneWireChannel(-1);
            lm.setI2cSda(-1);
            lm.setI2cScl(-1);
            lm.setSpiClk(-1);
            lm.setSpiMosi(-1);
            lm.setSpiMiso(-1);
        };
        // 20KB 波形 ≈ 230 个 UART 字节（115200 @ 1MHz）
        QByteArray buf(20000, static_cast<char>(0xFF));
        {
            const double bitDur = 1e6 / 115200.0;
            double pos = 20.0;
            const QByteArray text = QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789").toLatin1();
            int k = 0;
            while (pos + 10.0 * bitDur < buf.size()) {
                const int v = static_cast<quint8>(text.at(k % text.size()));
                ++k;
                const int start = qRound(pos);
                const int bl = qMax(1, qRound(bitDur));
                auto setB = [&](int s, int len, int level) {
                    for (int i = qMax(0, s); i < qMin(buf.size(), s + len); ++i) {
                        quint8 cur = static_cast<quint8>(buf.at(i));
                        if (level) cur |= 1u;
                        else cur &= quint8(~1u);
                        buf[i] = static_cast<char>(cur);
                    }
                };
                setB(start, bl, 0);
                for (int b = 0; b < 8; ++b)
                    setB(start + qRound((1.0 + b) * bitDur), bl, (v >> b) & 1);
                setB(start + qRound(9.0 * bitDur), bl, 1);
                pos += 10.0 * bitDur;
            }
        }
        LogicManager full;
        full.setPersistConfig(false);
        configure(full);
        full.loadRawData(buf);
        const int fullCount = full.items().size();

        LogicManager lm;
        lm.setPersistConfig(false);
        configure(lm);
        lm.setRetainedItemLimit(50);
        for (int p = 0; p < buf.size(); p += 4096)
            lm.appendSamplesIncremental(buf.mid(p, qMin(4096, buf.size() - p)), false);
        lm.appendSamplesIncremental(QByteArray(), true);
        const auto &items = lm.items();
        bool ordered = true;
        for (int i = 1; i < items.size(); ++i) {
            if (items.at(i).startSample < items.at(i - 1).startSample)
                ordered = false;
        }
        const bool lastSame = !items.isEmpty() && !full.items().isEmpty()
            && items.last().startSample == full.items().last().startSample
            && items.last().endSample == full.items().last().endSample
            && items.last().text == full.items().last().text;
        check(QStringLiteral("连续采集解码条目上限：超出后丢弃最旧条目并保留最新结果"),
              fullCount > 150 && items.size() > 0 && items.size() <= 50 && ordered && lastSame,
              QStringLiteral("full=%1 retained=%2 ordered=%3 lastSame=%4")
                  .arg(fullCount).arg(items.size()).arg(ordered).arg(lastSame));
    }

    // ===== 存储回收：清空后释放采样/跳变表/条目容量，再次载入解码结果一致 =====
    {
        LogicManager lm;
        lm.setPersistConfig(false);
        lm.setSampleRateIndex(6);
        lm.setSampleMode(0);
        lm.setUartChannel(0);
        lm.setUartBaudIndex(4);
        lm.setUartEncoding(0);
        lm.setUartFormatIndex(0);
        lm.setModbusChannel(-1);
        lm.setCanChannel(-1);
        lm.setLinChannel(-1);
        lm.setI2sWs(-1);
        lm.setI2sBclk(-1);
        lm.setI2sSd(-1);
        lm.setJtagTck(-1);
        lm.setJtagTms(-1);
        lm.setSwdClk(-1);
        lm.setSwdIo(-1);
        lm.setDmxChannel(-1);
        lm.setHdlcChannel(-1);
        lm.setMidiChannel(-1);
        lm.setSmbusSda(-1);
        lm.setSmbusScl(-1);
        lm.setOneWireChannel(-1);
        lm.setI2cSda(-1);
        lm.setI2cScl(-1);
        lm.setSpiClk(-1);
        lm.setSpiMosi(-1);
        lm.setSpiMiso(-1);

        // 20KB UART 波形（115200 @ 1MHz）
        QByteArray small(20000, static_cast<char>(0xFF));
        {
            const double bitDur = 1e6 / 115200.0;
            double pos = 20.0;
            const QByteArray text = QStringLiteral("LBView-COMPACT-0123456789").toLatin1();
            int k = 0;
            while (pos + 10.0 * bitDur < small.size()) {
                const int v = static_cast<quint8>(text.at(k % text.size()));
                ++k;
                const int start = qRound(pos);
                const int bl = qMax(1, qRound(bitDur));
                auto setB = [&](int s, int len, int level) {
                    for (int i = qMax(0, s); i < qMin(small.size(), s + len); ++i) {
                        quint8 cur = static_cast<quint8>(small.at(i));
                        if (level) cur |= 1u;
                        else cur &= quint8(~1u);
                        small[i] = static_cast<char>(cur);
                    }
                };
                setB(start, bl, 0);
                for (int b = 0; b < 8; ++b)
                    setB(start + qRound((1.0 + b) * bitDur), bl, (v >> b) & 1);
                setB(start + qRound(9.0 * bitDur), bl, 1);
                pos += 10.0 * bitDur;
            }
        }
        LogicManager fresh;
        fresh.setPersistConfig(false);
        fresh.setSampleRateIndex(6);
        fresh.setSampleMode(0);
        fresh.setUartChannel(0);
        fresh.setUartBaudIndex(4);
        fresh.setUartEncoding(0);
        fresh.setUartFormatIndex(0);
        fresh.setModbusChannel(-1);
        fresh.setCanChannel(-1);
        fresh.setLinChannel(-1);
        fresh.setI2sWs(-1);
        fresh.setI2sBclk(-1);
        fresh.setI2sSd(-1);
        fresh.setJtagTck(-1);
        fresh.setJtagTms(-1);
        fresh.setSwdClk(-1);
        fresh.setSwdIo(-1);
        fresh.setDmxChannel(-1);
        fresh.setHdlcChannel(-1);
        fresh.setMidiChannel(-1);
        fresh.setSmbusSda(-1);
        fresh.setSmbusScl(-1);
        fresh.setOneWireChannel(-1);
        fresh.setI2cSda(-1);
        fresh.setI2cScl(-1);
        fresh.setSpiClk(-1);
        fresh.setSpiMosi(-1);
        fresh.setSpiMiso(-1);
        fresh.loadRawData(small);

        // 先塞入 2MB 缓冲（制造大容量），再清空并检查容量回收
        lm.loadRawData(QByteArray(2 * 1024 * 1024, static_cast<char>(0xFF)));
        const qint64 peak = lm.storageCapacityBytes();
        lm.clear();
        const qint64 afterClear = lm.storageCapacityBytes();
        lm.loadRawData(small);
        const auto &a = lm.items();
        const auto &b = fresh.items();
        bool same = a.size() == b.size() && !a.isEmpty();
        for (int i = 0; same && i < a.size(); ++i) {
            same = a.at(i).startSample == b.at(i).startSample
                && a.at(i).endSample == b.at(i).endSample
                && a.at(i).channel == b.at(i).channel
                && a.at(i).text == b.at(i).text;
        }
        check(QStringLiteral("存储回收：清空后释放缓冲容量且重新载入解码一致"),
              peak >= 2 * 1024 * 1024 && afterClear < 4096
                  && lm.sampleCount() == quint64(small.size()) && same,
              QStringLiteral("peak=%1 afterClear=%2 items=%3 same=%4")
                  .arg(peak).arg(afterClear).arg(a.size()).arg(same));
    }

    // ===== 增量解码回放对比：分块增量（flush 收尾）与一次性全量解码逐条一致 =====
    {
        auto setBits = [](QByteArray &buf, int ch, int start, int len, int level) {
            const int a = qMax(0, start);
            const int b = qMin(buf.size(), start + len);
            for (int i = a; i < b; ++i) {
                quint8 v = static_cast<quint8>(buf.at(i));
                if (level) v |= quint8(1u << ch);
                else v &= quint8(~(1u << ch));
                buf[i] = static_cast<char>(v);
            }
        };
        auto resetDecode = [](LogicManager &lm) {
            lm.setSampleRateIndex(6);
            lm.setSampleMode(0);
            lm.setUartChannel(-1);
            lm.setUartFormatIndex(0);
            lm.setUartEncoding(0);
            lm.setUartBaudIndex(4);
            lm.setModbusChannel(-1);
            lm.setCanChannel(-1);
            lm.setCanBaudIndex(2);
            lm.setLinChannel(-1);
            lm.setI2sWs(-1);
            lm.setI2sBclk(-1);
            lm.setI2sSd(-1);
            lm.setI2sWordIndex(0);
            lm.setI2sFormatIndex(0);
            lm.setJtagTck(-1);
            lm.setJtagTms(-1);
            lm.setJtagTdi(-1);
            lm.setJtagTdo(-1);
            lm.setSwdClk(-1);
            lm.setSwdIo(-1);
            lm.setDmxChannel(-1);
            lm.setHdlcChannel(-1);
            lm.setMidiChannel(-1);
            lm.setSmbusSda(-1);
            lm.setSmbusScl(-1);
            lm.setOneWireChannel(-1);
            lm.setI2cSda(-1);
            lm.setI2cScl(-1);
            lm.setSpiClk(-1);
            lm.setSpiMosi(-1);
            lm.setSpiMiso(-1);
            lm.setSpiCs(-1);
            lm.setSpiMode(0);
        };
        auto sameItem = [](const LogicManager::DecodedItem &a, const LogicManager::DecodedItem &b) {
            return a.protocol == b.protocol && a.label == b.label && a.channel == b.channel
                && a.kind == b.kind && a.startSample == b.startSample && a.endSample == b.endSample
                && a.value == b.value && a.text == b.text && a.valid == b.valid && a.order == b.order;
        };
        struct ReplayCase {
            QString name;
            QByteArray raw;
            int chunk = 64;
            QString mustContain;
            std::function<void(LogicManager &)> configure;
        };
        auto putUartByte = [&setBits](QByteArray &buf, int ch, double bitDur, double &pos, int value) {
            const int start = qRound(pos);
            const int bl = qMax(1, qRound(bitDur));
            setBits(buf, ch, start, bl, 0);
            for (int i = 0; i < 8; ++i)
                setBits(buf, ch, start + qRound((1.0 + i) * bitDur), bl, (value >> i) & 1);
            setBits(buf, ch, start + qRound(9.0 * bitDur), bl, 1);
            pos += 10.0 * bitDur;
        };
        const double sr = 1e6;
        QVector<ReplayCase> cases;

        // —— 演示数据（UART/Modbus/CAN/LIN/I2C/1-Wire/7E1）——
        QByteArray demoRaw;
        {
            LogicManager demo;
            demo.setPersistConfig(false);
            demo.loadDemoData();
            demoRaw = demo.rawData();
        }
        cases.append({QStringLiteral("演示数据：UART(8N1)+1-Wire（块 777）"), demoRaw, 777,
                      QStringLiteral("LBView UART #5"),
                      [&resetDecode](LogicManager &lm) {
                          resetDecode(lm);
                          lm.setUartChannel(0);
                          lm.setUartEncoding(0);
                          lm.setUartFormatIndex(0);
                          lm.setOneWireChannel(6);
                      }});
        cases.append({QStringLiteral("演示数据：Modbus+CAN+I2C+1-Wire（块 512）"), demoRaw, 512,
                      QStringLiteral("读保持寄存器"),
                      [&resetDecode](LogicManager &lm) {
                          resetDecode(lm);
                          lm.setModbusChannel(0);
                          lm.setCanChannel(3);
                          lm.setCanBaudIndex(0);
                          lm.setI2cSda(4);
                          lm.setI2cScl(5);
                          lm.setOneWireChannel(6);
                      }});
        cases.append({QStringLiteral("演示数据：LIN（块 333）"), demoRaw, 333,
                      QStringLiteral("ID 0x12"),
                      [&resetDecode](LogicManager &lm) {
                          resetDecode(lm);
                          lm.setUartBaudIndex(1); // 19200
                          lm.setLinChannel(1);
                      }});
        cases.append({QStringLiteral("演示数据：UART 7E1（块 251）"), demoRaw, 251,
                      QStringLiteral("LBView 7E1 OK"),
                      [&resetDecode](LogicManager &lm) {
                          resetDecode(lm);
                          lm.setUartChannel(7);
                          lm.setUartFormatIndex(4); // 7E1
                          lm.setUartEncoding(0);
                      }});

        // —— 串行混合缓冲（空闲高）：HDLC / DMX / SMBus / Modbus / 1-Wire / UART-UTF-8 / MIDI ——
        QByteArray bus(9000, static_cast<char>(0xFF));
        {
            const double bit57600 = sr / 57600.0;
            // D0: HDLC/PPP（57600）
            {
                double pos = 60.0;
                QVector<int> frame = {0xFF, 0x03, 0x00, 0x21, 'A', 'B'};
                quint16 crc = 0xFFFF;
                for (int v : frame) {
                    crc ^= quint8(v);
                    for (int k = 0; k < 8; ++k)
                        crc = (crc & 1) ? quint16((crc >> 1) ^ 0x8408) : quint16(crc >> 1);
                }
                const quint16 fcs = quint16(crc ^ 0xFFFF);
                putUartByte(bus, 0, bit57600, pos, 0x7E);
                for (int v : frame)
                    putUartByte(bus, 0, bit57600, pos, v);
                putUartByte(bus, 0, bit57600, pos, fcs & 0xFF);
                putUartByte(bus, 0, bit57600, pos, (fcs >> 8) & 0xFF);
                putUartByte(bus, 0, bit57600, pos, 0x7E);
            }
            // D1: DMX512（Break 100 + 起始码 0x00 + 时隙 0x11 0x22）
            {
                setBits(bus, 1, 100, 100, 0);
                int p = 215;
                auto dmxByte = [&](int v) {
                    setBits(bus, 1, p, 4, 0);
                    for (int i = 0; i < 8; ++i)
                        if (((v >> i) & 1) == 0)
                            setBits(bus, 1, p + (1 + i) * 4, 4, 0);
                    p += 40;
                };
                dmxByte(0x00);
                dmxByte(0x11);
                dmxByte(0x22);
            }
            // D2(SDA)/D3(SCL): SMBus 写 0x50 数据 0x11 带 PEC
            {
                int pos = 0;
                auto seg = [&](int sda, int scl, int len) {
                    setBits(bus, 2, pos, len, sda);
                    setBits(bus, 3, pos, len, scl);
                    pos += len;
                };
                seg(1, 1, 50);
                seg(0, 1, 10);
                auto smbByte = [&](int v) {
                    for (int i = 7; i >= 0; --i) {
                        const int bit = (v >> i) & 1;
                        seg(bit, 0, 8);
                        seg(bit, 1, 8);
                    }
                    seg(0, 0, 8);
                    seg(0, 1, 8);
                };
                auto crc8 = [](quint8 v, quint8 crc) {
                    crc ^= v;
                    for (int i = 0; i < 8; ++i)
                        crc = (crc & 0x80) ? quint8((crc << 1) ^ 0x07) : quint8(crc << 1);
                    return crc;
                };
                const quint8 pec = crc8(0x11, crc8(0xA0, 0));
                smbByte(0xA0);
                smbByte(0x11);
                smbByte(pec);
                seg(0, 0, 8);
                seg(0, 1, 8);
                seg(1, 1, 20);
            }
            // D4: Modbus RTU 读保持寄存器请求（57600）
            {
                double pos = 260.0;
                const QByteArray mb = QByteArray::fromHex("0103000000044409");
                for (char c : mb)
                    putUartByte(bus, 4, bit57600, pos, static_cast<quint8>(c));
            }
            // D5: 1-Wire（Reset/Presence + 0xCC + 0x44）
            {
                double pos = 1500.0;
                auto levelFor = [&](double durUs, int level) {
                    const int s = qMax(1, qRound(durUs));
                    setBits(bus, 5, qRound(pos), s, level);
                    pos += s;
                };
                levelFor(500.0, 0);
                levelFor(30.0, 1);
                levelFor(120.0, 0);
                levelFor(30.0, 1);
                auto slot = [&](int bit) {
                    const int lowS = qMax(1, qRound(bit ? 6.0 : 65.0));
                    const int slotS = qMax(lowS + 1, qRound(70.0));
                    setBits(bus, 5, qRound(pos), lowS, 0);
                    setBits(bus, 5, qRound(pos) + lowS, slotS - lowS, 1);
                    pos += slotS;
                };
                for (int v : {0xCC, 0x44})
                    for (int b = 0; b < 8; ++b)
                        slot((v >> b) & 1);
            }
            // D6: UART UTF-8 多字节（57600）
            {
                double pos = 200.0;
                const QByteArray utf8 = QStringLiteral("温度=26.5C\r\n").toUtf8();
                for (char c : utf8)
                    putUartByte(bus, 6, bit57600, pos, static_cast<quint8>(c));
            }
            // D7: MIDI（31250）
            {
                double pos = 100.0;
                auto midiByte = [&](int v) { putUartByte(bus, 7, 32.0, pos, v); };
                midiByte(0x90);
                midiByte(0x3C);
                midiByte(0x64);
                midiByte(0x80);
                midiByte(0x3C);
                midiByte(0x00);
            }
        }
        auto configureBus = [&resetDecode](LogicManager &lm) {
            resetDecode(lm);
            lm.setUartBaudIndex(3); // 57600
            lm.setHdlcChannel(0);
            lm.setDmxChannel(1);
            lm.setSmbusSda(2);
            lm.setSmbusScl(3);
            lm.setModbusChannel(4);
            lm.setOneWireChannel(5);
            lm.setUartChannel(6);
            lm.setUartEncoding(0);
            lm.setUartFormatIndex(0);
            lm.setMidiChannel(7);
        };
        cases.append({QStringLiteral("串行混合：HDLC/DMX/SMBus/Modbus/1-Wire/UART-UTF8/MIDI（块 37）"), bus, 37,
                      QStringLiteral("温度=26.5C"), configureBus});
        cases.append({QStringLiteral("串行混合：同上（块 1024）"), bus, 1024,
                      QStringLiteral("起始码 0x00"), configureBus});

        // —— 19200 混合（空闲高）：LIN×2 / UART-GBK / Modbus ——
        QByteArray bus2(12000, static_cast<char>(0xFF));
        {
            const double bit19200 = sr / 19200.0;
            auto linFrame = [&](double startPos, int pid, const QVector<int> &data, int checksum) {
                double pos = startPos;
                setBits(bus2, 1, qRound(pos), qRound(13.0 * bit19200), 0); // Break
                pos += 14.0 * bit19200;
                auto linByte = [&](int v) {
                    const int st = qRound(pos);
                    const int bl = qMax(1, qRound(bit19200));
                    setBits(bus2, 1, st, bl, 0);
                    for (int i = 0; i < 8; ++i)
                        setBits(bus2, 1, st + qRound((1.0 + i) * bit19200), bl, (v >> i) & 1);
                    setBits(bus2, 1, st + qRound(9.0 * bit19200), bl, 1);
                    pos += 10.0 * bit19200;
                };
                linByte(0x55);
                linByte(pid);
                for (int v : data)
                    linByte(v);
                linByte(checksum);
            };
            linFrame(400.0, 0x92, {0x11, 0x22, 0x33, 0x44}, 0xC3);
            linFrame(5000.0, 0xF4, {0xAA}, 0x55);
            {
                double pos = 300.0;
                const QByteArray gbk = QByteArray::fromHex("CEC2B6C86F6B0D0A"); // 温度ok\r\n
                for (char c : gbk)
                    putUartByte(bus2, 2, bit19200, pos, static_cast<quint8>(c));
            }
            {
                double pos = 500.0;
                const QByteArray mb = QByteArray::fromHex("0103000000044409");
                for (char c : mb)
                    putUartByte(bus2, 3, bit19200, pos, static_cast<quint8>(c));
            }
        }
        auto configureBus2 = [&resetDecode](LogicManager &lm) {
            resetDecode(lm);
            lm.setUartBaudIndex(1); // 19200
            lm.setLinChannel(1);
            lm.setUartChannel(2);
            lm.setUartEncoding(1); // GBK
            lm.setUartFormatIndex(0);
            lm.setModbusChannel(3);
        };
        cases.append({QStringLiteral("19200 混合：LIN×2/UART-GBK/Modbus（块 53）"), bus2, 53,
                      QStringLiteral("温度ok"), configureBus2});

        // —— 线协议 1（空闲低）：I2S(ch0/1/2) + JTAG(ch3/4/5/6) ——
        QByteArray wire(3000, 0);
        {
            setBits(wire, 0, 0, 10, 1);
            setBits(wire, 0, 10, 140, 0);
            setBits(wire, 0, 150, 450, 1);
            for (int rise = 16; rise < 300; rise += 8)
                setBits(wire, 1, rise, 4, 1);
            for (int i = 0; i < 16; ++i) {
                if ((0x1234 >> (15 - i)) & 1)
                    setBits(wire, 2, 24 + 8 * i - 2, 6, 1);
                if ((0xFFFF >> (15 - i)) & 1)
                    setBits(wire, 2, 160 + 8 * i - 2, 6, 1);
            }
            int pos = 20;
            auto jc = [&](int tms, int tdi, int tdo) {
                setBits(wire, 4, pos - 4, 8, tms);
                setBits(wire, 5, pos - 4, 8, tdi);
                setBits(wire, 6, pos - 4, 8, tdo);
                setBits(wire, 3, pos, 4, 1);
                pos += 8;
            };
            jc(1, 0, 0);
            jc(0, 0, 0);
            jc(1, 0, 0);
            jc(1, 0, 0);
            jc(0, 0, 0);
            jc(0, 0, 0);
            jc(0, 1, 0);
            jc(0, 0, 0);
            jc(0, 1, 0);
            jc(1, 0, 0);
            jc(1, 0, 0);
            jc(0, 0, 0);
            jc(1, 0, 0);
            jc(0, 0, 0);
            jc(0, 0, 0);
            const int tdiBits[8] = {1, 0, 1, 0, 0, 1, 0, 1};
            const int tdoBits[8] = {0, 0, 1, 1, 1, 1, 0, 0};
            for (int i = 0; i < 8; ++i)
                jc(i == 7 ? 1 : 0, tdiBits[i], tdoBits[i]);
        }
        auto configureWire = [&resetDecode](LogicManager &lm) {
            resetDecode(lm);
            lm.setI2sWs(0);
            lm.setI2sBclk(1);
            lm.setI2sSd(2);
            lm.setI2sWordIndex(0);
            lm.setI2sFormatIndex(0);
            lm.setJtagTck(3);
            lm.setJtagTms(4);
            lm.setJtagTdi(5);
            lm.setJtagTdo(6);
        };
        cases.append({QStringLiteral("I2S + JTAG（块 113）"), wire, 113,
                      QStringLiteral("L 0x1234 (4660)"), configureWire});

        // —— 线协议 2：SWD(ch0/1) + SPI(ch2/3/4/5) ——
        QByteArray wire2(2000, 0);
        {
            QVector<int> bits;
            bits << 1 << 0 << 1 << 0 << 1 << 0 << 0 << 1; // 请求
            bits << 1;                                     // turnaround
            bits << 1 << 0 << 0;                           // ACK=OK
            bits << 1;                                     // 读 turnaround
            for (int k = 0; k < 32; ++k)
                bits << int((0x12345678u >> k) & 1u);
            bits << 1; // 偶校验
            int pos = 40;
            for (int bit : bits) {
                setBits(wire2, 1, pos - 2, 6, bit);
                setBits(wire2, 0, pos, 4, 1);
                pos += 8;
            }
            setBits(wire2, 2, 0, 2000, 1); // CS 空闲高
            int p = 400;
            setBits(wire2, 2, p, 160, 0); // CS 低有效窗口
            auto spiByte = [&](int mosi, int miso) {
                for (int b = 7; b >= 0; --b) {
                    setBits(wire2, 4, p, 4, (mosi >> b) & 1);
                    setBits(wire2, 5, p, 4, (miso >> b) & 1);
                    setBits(wire2, 3, p, 4, 1);
                    p += 4;
                    setBits(wire2, 3, p, 4, 0);
                    p += 4;
                }
            };
            spiByte(0x9F, 0x3C);
            spiByte(0xA5, 0x5A);
        }
        auto configureWire2 = [&resetDecode](LogicManager &lm) {
            resetDecode(lm);
            lm.setSwdClk(0);
            lm.setSwdIo(1);
            lm.setSpiCs(2);
            lm.setSpiClk(3);
            lm.setSpiMosi(4);
            lm.setSpiMiso(5);
            lm.setSpiMode(0);
        };
        cases.append({QStringLiteral("SWD + SPI（块 67）"), wire2, 67,
                      QStringLiteral("M:0x9F"), configureWire2});

        auto runReplay = [&](const ReplayCase &rc, int chunk) -> bool {
            LogicManager full;
            full.setPersistConfig(false);
            rc.configure(full);
            full.loadRawData(rc.raw);
            const QVector<LogicManager::DecodedItem> expected = full.items();
            if (expected.isEmpty()) {
                QTextStream(stdout) << "    [DIFF] " << rc.name << " 全量解码无结果\n";
                return false;
            }
            if (!rc.mustContain.isEmpty()) {
                // 多条协议按起始采样点交错排序，因此按 (协议, 通道) 分组拼接后再匹配
                QHash<QString, QString> perStream;
                for (const LogicManager::DecodedItem &it : expected)
                    perStream[it.protocol + QLatin1Char('/') + it.label] += it.text;
                bool found = false;
                for (const QString &s : perStream) {
                    if (s.contains(rc.mustContain)) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    QTextStream(stdout) << "    [DIFF] " << rc.name << " 全量解码缺少期望内容 " << rc.mustContain << "\n";
                    return false;
                }
            }
            LogicManager inc;
            inc.setPersistConfig(false);
            rc.configure(inc);
            for (int pos = 0; pos < rc.raw.size(); pos += chunk) {
                const QByteArray part = rc.raw.mid(pos, qMin(chunk, rc.raw.size() - pos));
                inc.appendSamplesIncremental(part, false);
            }
            inc.appendSamplesIncremental(QByteArray(), true);
            const QVector<LogicManager::DecodedItem> &got = inc.items();
            if (got.size() != expected.size()) {
                QTextStream(stdout) << "    [DIFF] " << rc.name << " chunk=" << chunk
                                    << " 条数 got=" << got.size() << " expected=" << expected.size() << "\n";
                return false;
            }
            for (int i = 0; i < got.size(); ++i) {
                if (!sameItem(got.at(i), expected.at(i))) {
                    QTextStream(stdout) << "    [DIFF] " << rc.name << " chunk=" << chunk << " row=" << i
                                        << " got=[" << got.at(i).protocol << " " << got.at(i).startSample << ".."
                                        << got.at(i).endSample << " " << got.at(i).text << "] exp=["
                                        << expected.at(i).protocol << " " << expected.at(i).startSample << ".."
                                        << expected.at(i).endSample << " " << expected.at(i).text << "]\n";
                    return false;
                }
            }
            return true;
        };
        int replayPassed = 0;
        for (const ReplayCase &rc : cases) {
            if (runReplay(rc, rc.chunk))
                ++replayPassed;
        }
        check(QStringLiteral("增量解码回放：分块增量与全量解码逐条一致（覆盖 14 种解码格式）"),
              replayPassed == cases.size(),
              QStringLiteral("%1/%2 组通过").arg(replayPassed).arg(cases.size()));
    }

    // ===== 增量解码性能基准：长连续采集下分块增量刷新 =====
    {
        const double sr = 1e6;
        const int totalSamples = 2 * 1000 * 1000; // 2 s @ 1 MHz
        QByteArray buf(totalSamples, static_cast<char>(0xFF));
        {
            const double bitDur = sr / 115200.0;
            double pos = 100.0;
            int k = 0;
            const QByteArray text = QStringLiteral("sensor=0000 temp=26.5 hum=52.1 voltage=3.31 status=ok\r\n").toLatin1();
            while (pos + 10.0 * bitDur < totalSamples) {
                for (char c : text) {
                    const int start = qRound(pos);
                    const int bl = qMax(1, qRound(bitDur));
                    auto setB = [&](int s, int len, int level) {
                        for (int i = qMax(0, s); i < qMin(buf.size(), s + len); ++i) {
                            quint8 v = static_cast<quint8>(buf.at(i));
                            if (level) v |= 1u;
                            else v &= quint8(~1u);
                            buf[i] = static_cast<char>(v);
                        }
                    };
                    const int ch = (c == '0') ? char('0' + (k % 10)) : c;
                    setB(start, bl, 0);
                    for (int b = 0; b < 8; ++b)
                        setB(start + qRound((1.0 + b) * bitDur), bl, (quint8(ch) >> b) & 1);
                    setB(start + qRound(9.0 * bitDur), bl, 1);
                    pos += 10.0 * bitDur;
                }
                ++k;
            }
        }
        auto configure = [](LogicManager &lm) {
            lm.setSampleRateIndex(6);
            lm.setSampleMode(0);
            lm.setUartChannel(0);
            lm.setUartBaudIndex(4);
            lm.setUartEncoding(0);
            lm.setUartFormatIndex(0);
            lm.setModbusChannel(-1);
            lm.setOneWireChannel(-1);
            lm.setI2cSda(-1);
            lm.setI2cScl(-1);
        };
        LogicManager full;
        full.setPersistConfig(false);
        configure(full);
        QElapsedTimer tf;
        tf.start();
        full.loadRawData(buf);
        const qint64 fullMs = tf.elapsed();
        const int fullItems = full.items().size();

        LogicManager inc;
        inc.setPersistConfig(false);
        configure(inc);
        QElapsedTimer ti;
        ti.start();
        qint64 maxStepMs = 0;
        qint64 sumStepMs = 0;
        int steps = 0;
        for (int p = 0; p < buf.size(); p += 65536) {
            QElapsedTimer ts;
            ts.start();
            inc.appendSamplesIncremental(buf.mid(p, qMin(65536, buf.size() - p)), false);
            const qint64 step = ts.elapsed();
            maxStepMs = qMax(maxStepMs, step);
            sumStepMs += step;
            ++steps;
        }
        QElapsedTimer ts;
        ts.start();
        inc.appendSamplesIncremental(QByteArray(), true);
        const qint64 flushMs = ts.elapsed();
        const qint64 incMs = ti.elapsed();
        const bool same = inc.items().size() == fullItems && fullItems > 1000;
        QTextStream(stdout) << "  [BENCH] 2MB 连续 UART（" << fullItems << " 条）：全量解码=" << fullMs
                            << " ms；" << steps << " 块×64KB 分块增量合计=" << incMs << " ms（解码累计 " << sumStepMs
                            << " ms，最慢一块 " << maxStepMs << " ms，收尾 flush " << flushMs << " ms）\n";
        check(QStringLiteral("增量解码：2MB 连续采集分块增量结果与全量一致且单块刷新更快"),
              same && maxStepMs <= fullMs + 2,
              QStringLiteral("items=%1/%2 full=%3ms inc=%4ms maxStep=%5ms")
                  .arg(inc.items().size()).arg(fullItems).arg(fullMs).arg(incMs).arg(maxStepMs));
    }

    // ===== 悬停自动测量（logicmeasure）=====
    {
        const QVector<quint32> edges50 = {100, 300, 500, 700}; // 1MHz 下高 200us / 低 200us
        const WaveMeasure m1 = measureWaveAt(edges50, false, 1000, 1e6, 150.0);
        check(QStringLiteral("悬停测量：方波高电平"),
              m1.hasData && m1.hasEdges && m1.periodic && m1.levelHigh && m1.runClosed
                  && m1.runStart == 100 && m1.runEnd == 300 && m1.widthSamples == 200.0
                  && m1.elapsedSamples == 50.0 && m1.remainSamples == 150.0
                  && m1.periodSamples == 400.0 && m1.highSamples == 200.0
                  && qAbs(m1.nextCycleSamples - 350.0) < 1e-6,
              QStringLiteral("w=%1 p=%2 elapsed=%3 next=%4")
                  .arg(m1.widthSamples).arg(m1.periodSamples).arg(m1.elapsedSamples).arg(m1.nextCycleSamples));
        check(QStringLiteral("悬停测量：频率/时间格式化"),
              formatWaveFreq(1e6 / 400.0) == QStringLiteral("2.5 kHz")
                  && formatWaveTime(200.0 / 1e6) == QStringLiteral("200 µs")
                  && formatWaveFreq(1e6 / 300.0) == QStringLiteral("3.333 kHz")
                  && formatWaveTime(1.0 / 100.0) == QStringLiteral("10 ms"),
              formatWaveFreq(2500.0) + QStringLiteral(" / ") + formatWaveTime(200e-6));

        // 30% 占空比：高 300us、低 700us（1MHz 采样）
        const QVector<quint32> edges30 = {100, 400, 1100, 1400};
        const WaveMeasure hi = measureWaveAt(edges30, false, 2000, 1e6, 250.0);
        const WaveMeasure lo = measureWaveAt(edges30, false, 2000, 1e6, 800.0);
        check(QStringLiteral("悬停测量：30% 占空比高/低电平"),
              hi.periodic && hi.widthSamples == 300.0 && hi.periodSamples == 1000.0
                  && hi.highSamples == 300.0 && qAbs(hi.nextCycleSamples - 850.0) < 1e-6
                  && lo.periodic && lo.levelHigh == false && lo.widthSamples == 700.0
                  && lo.elapsedSamples == 400.0 && lo.remainSamples == 300.0
                  && lo.highSamples == 300.0 && qAbs(lo.nextCycleSamples - 600.0) < 1e-6,
              QStringLiteral("hi w=%1 p=%2 duty=%3 lo w=%4 p=%5 duty=%6")
                  .arg(hi.widthSamples).arg(hi.periodSamples).arg(hi.highSamples / hi.periodSamples)
                  .arg(lo.widthSamples).arg(lo.periodSamples).arg(lo.highSamples / lo.periodSamples));

        // 光标在第一个跳变沿之前：初始电平段从 0 开始，用第一个完整周期估算
        const WaveMeasure pre = measureWaveAt(edges50, false, 1000, 1e6, 50.0);
        check(QStringLiteral("悬停测量：首个边沿前"),
              pre.hasEdges && !pre.levelHigh && pre.runStart == 0 && pre.runEnd == 100
                  && pre.widthSamples == 100.0 && pre.periodic && pre.periodSamples == 400.0
                  && pre.highSamples == 200.0 && qAbs(pre.nextCycleSamples - 250.0) < 1e-6,
              QStringLiteral("w=%1 p=%2 next=%3").arg(pre.widthSamples).arg(pre.periodSamples).arg(pre.nextCycleSamples));

        const WaveMeasure flat = measureWaveAt(QVector<quint32>(), true, 500, 1e6, 100.0);
        check(QStringLiteral("悬停测量：恒定电平"),
              flat.hasData && !flat.hasEdges && !flat.periodic && flat.levelHigh
                  && flat.widthSamples == 500.0 && flat.runEnd == 500);
    }

    // ===== ANSI 转义解析 =====
    {
        const QString sample = QStringLiteral("\x1b[31mERROR\x1b[0m ok");
        check(QStringLiteral("ANSI：去控制序列"),
              AnsiText::stripAnsi(sample) == QStringLiteral("ERROR ok"),
              AnsiText::stripAnsi(sample));
        const QString html = AnsiText::toHtml(sample);
        check(QStringLiteral("ANSI：SGR 转 HTML 颜色"),
              html.contains(QStringLiteral("color:#F87171")) && html.contains(QStringLiteral(">ERROR</span>"))
                  && html.endsWith(QStringLiteral(" ok")),
              html);
        check(QStringLiteral("ANSI：普通文本不生成富文本"),
              AnsiText::toHtml(QStringLiteral("plain text")).isEmpty());
        const QString c256 = AnsiText::toHtml(QStringLiteral("\x1b[38;5;196mX\x1b[0m"));
        const QString ctrue = AnsiText::toHtml(QStringLiteral("\x1b[1;38;2;16;32;48mY\x1b[0m"));
        check(QStringLiteral("ANSI：256 色与真彩色"),
              c256.contains(QStringLiteral("#FF0000")) && c256.contains(QStringLiteral(">X</span>"))
                  && ctrue.contains(QStringLiteral("#102030")) && ctrue.contains(QStringLiteral("font-weight:700")),
              c256 + QStringLiteral(" | ") + ctrue);
        const QList<AnsiHighlight> rules = {{QStringLiteral("error"), QStringLiteral("#FBBF24")},
                                            {QStringLiteral("world"), QStringLiteral("#34D399")}};
        const QString hl = AnsiText::toHtml(QStringLiteral("hello error world"), rules);
        check(QStringLiteral("ANSI：高亮规则匹配"),
              hl.contains(QStringLiteral("color:#FBBF24")) && hl.contains(QStringLiteral(">error</span>"))
                  && hl.contains(QStringLiteral("color:#34D399")) && hl.contains(QStringLiteral(">world</span>")),
              hl);
        check(QStringLiteral("ANSI：高亮未命中不生成富文本"),
              AnsiText::toHtml(QStringLiteral("hello there"), rules).isEmpty());
        const QString ctrl = QStringLiteral("a\x1b[2Jb\x1b[1;1Hc\x1b]0;title\x07") + QStringLiteral("d");
        check(QStringLiteral("ANSI：忽略其他 CSI/OSC 序列"),
              AnsiText::stripAnsi(ctrl) == QStringLiteral("abcd"),
              AnsiText::stripAnsi(ctrl));
    }

    // ===== 串口日志：过滤 / 高亮 / 富文本角色 =====
    {
        SerialLogModel lm;
        lm.appendRow(0, QByteArray("abc"), QStringLiteral("abc"));
        lm.appendRow(0, QByteArray("err"), QStringLiteral("\x1b[31mERROR\x1b[0m boom"));
        lm.appendSystem(QStringLiteral("boot ok"));
        lm.appendRow(1, QByteArray("tx"), QStringLiteral("tx line"));
        check(QStringLiteral("日志模型：初始全量"), lm.rowCount() == 4 && lm.totalCount() == 4);

        lm.setFilterText(QStringLiteral("err"));
        const QModelIndex f0 = lm.index(0);
        check(QStringLiteral("日志模型：关键字过滤 + ANSI 富文本"),
              lm.rowCount() == 1 && lm.data(f0, SerialLogModel::TextRole).toString() == QStringLiteral("ERROR boom")
                  && lm.data(f0, SerialLogModel::RichTextRole).toString().contains(QStringLiteral("color:#F87171")),
              QStringLiteral("rows=%1 text=%2").arg(lm.rowCount()).arg(lm.data(f0, SerialLogModel::TextRole).toString()));

        lm.setFilterText(QString());
        lm.setFilterDir(2);
        check(QStringLiteral("日志模型：方向过滤 SYS"), lm.rowCount() == 1 && lm.totalCount() == 4);
        lm.setFilterDir(-1);

        lm.setHighlightRules(QVariantList{QVariantMap{{QStringLiteral("text"), QStringLiteral("boom")},
                                                      {QStringLiteral("color"), QStringLiteral("#00FF00")}}});
        const QString rich = lm.data(lm.index(1), SerialLogModel::RichTextRole).toString();
        check(QStringLiteral("日志模型：高亮规则"),
              lm.rowCount() == 4 && rich.contains(QStringLiteral("#00FF00")) && rich.contains(QStringLiteral(">boom</span>")),
              rich);

        lm.setHexMode(true);
        const QModelIndex h0 = lm.index(0);
        check(QStringLiteral("日志模型：HEX 模式无富文本"),
              lm.data(h0, SerialLogModel::TextRole).toString() == QStringLiteral("61 62 63")
                  && lm.data(h0, SerialLogModel::RichTextRole).toString().isEmpty());
        lm.setHexMode(false);

        lm.setFilterText(QStringLiteral("zzz"));
        check(QStringLiteral("日志模型：过滤无结果"), lm.rowCount() == 0 && lm.totalCount() == 4);
        lm.setFilterText(QString());
        check(QStringLiteral("日志模型：纯文本导出保留全部行（去除 ANSI）"),
              lm.toPlainText().contains(QStringLiteral("ERROR boom")) && !lm.toPlainText().contains(QChar(0x1B)));
    }

    // ===== RTT 会话保存 / 离线打开 =====
    {
        const QString path = QDir::tempPath() + QStringLiteral("/lbview_rtt_session_test.lbrtt");
        QFile::remove(path);
        int srcRows = 0;
        QString firstText;
        {
            RttManager rm;
            rm.loadDemoData();
            srcRows = rm.logModel()->allCount();
            firstText = rm.logModel()->allRow(0).text;
            rm.saveSession(QUrl::fromLocalFile(path));
        }
        {
            RttManager rm2;
            const bool opened = rm2.openSession(QUrl::fromLocalFile(path));
            const QString secondText = rm2.logModel()->allCount() > 1 ? rm2.logModel()->allRow(1).text : QString();
            check(QStringLiteral("RTT 会话保存与离线打开"),
                  opened && rm2.offline() && !rm2.connected() && srcRows > 5
                      && rm2.logModel()->allCount() == srcRows
                      && rm2.logModel()->allRow(0).text == firstText
                      && secondText.contains(QStringLiteral("System boot"))
                      && rm2.logModel()->allRow(0).channel == 0
                      && rm2.channels().size() == 2
                      && rm2.statusText().contains(QStringLiteral("离线会话")),
                  QStringLiteral("opened=%1 rows=%2/%3 status=%4")
                      .arg(opened).arg(rm2.logModel()->allCount()).arg(srcRows).arg(rm2.statusText()));
            rm2.write(QStringLiteral("hello"), true);
            check(QStringLiteral("RTT 离线会话禁止发送"),
                  rm2.logModel()->allRow(rm2.logModel()->allCount() - 1).text.contains(QStringLiteral("离线会话")),
                  rm2.logModel()->allRow(rm2.logModel()->allCount() - 1).text);
            rm2.clear();
            check(QStringLiteral("RTT 离线会话清空"), !rm2.offline() && rm2.logModel()->allCount() == 0);
        }
        {
            QFile bad(path);
            bad.open(QIODevice::WriteOnly | QIODevice::Truncate);
            bad.write("not a session");
            bad.close();
            RttManager rm3;
            check(QStringLiteral("RTT 会话格式错误提示"), !rm3.openSession(QUrl::fromLocalFile(path)));
        }
        QFile::remove(path);
    }

    // ===== SystemView 会话保存 / 离线打开 =====
    {
        const QString path = QDir::tempPath() + QStringLiteral("/lbview_sv_session_test.lbsv");
        QFile::remove(path);
        int srcEvents = 0, srcTasks = 0;
        QString srcDesc;
        {
            FreeRtosManager fm;
            fm.loadDemoData();
            srcEvents = fm.eventTotal();
            srcTasks = fm.taskCount();
            srcDesc = fm.sysDesc();
            fm.saveSession(QUrl::fromLocalFile(path));
        }
        {
            FreeRtosManager fm2;
            const bool opened = fm2.openSession(QUrl::fromLocalFile(path));
            check(QStringLiteral("SystemView 会话保存与离线打开"),
                  opened && fm2.offline() && !fm2.connected() && srcEvents > 100 && srcTasks >= 2
                      && fm2.eventTotal() == srcEvents && fm2.taskCount() == srcTasks
                      && fm2.sysDesc() == srcDesc && fm2.switchCount() > 0 && fm2.runTimeMs() > 10.0
                      && fm2.statusText().contains(QStringLiteral("离线会话")),
                  QStringLiteral("opened=%1 events=%2/%3 tasks=%4/%5 desc=%6")
                      .arg(opened).arg(fm2.eventTotal()).arg(srcEvents).arg(fm2.taskCount()).arg(srcTasks).arg(fm2.sysDesc()));
            check(QStringLiteral("SystemView 离线时间轴快照"),
                  !fm2.timelineRows().isEmpty() && !fm2.tasks().isEmpty() && fm2.cpuLoad() >= 0.0);
            fm2.clear();
            check(QStringLiteral("SystemView 离线会话清空"),
                  !fm2.offline() && fm2.eventTotal() == 0 && fm2.timelineRows().isEmpty());
        }
        {
            QFile bad(path);
            bad.open(QIODevice::WriteOnly | QIODevice::Truncate);
            bad.write("garbage");
            bad.close();
            FreeRtosManager fm3;
            check(QStringLiteral("SystemView 会话格式错误提示"), !fm3.openSession(QUrl::fromLocalFile(path)));
        }
        QFile::remove(path);
    }

    // 0.5 设置持久化测试（使用真实 QSettings 键 LBView/LBView，结束时恢复原值）
    {
        userSettings.remove(QStringLiteral("sessions"));
        userSettings.remove(QStringLiteral("currentSessionIndex"));
        userSettings.sync();
        {
            SerialManager manager;
            manager.currentSession()->setBaudRate(9600);
            manager.currentSession()->setHexDisplay(true);
            manager.currentSession()->protocolParser()->setFormat(1);
            manager.currentSession()->plotEngine()->setProtocol(PlotEngine::JustFloat);
            manager.addSession();
            manager.selectSession(0);
        }
        {
            SerialManager restored;
            const bool ok = restored.currentIndex() == 0
                && restored.sessions().size() == 2
                && restored.currentSession()->baudRate() == 9600
                && restored.currentSession()->hexDisplay()
                && restored.currentSession()->protocolParser()->format() == 1
                && restored.currentSession()->plotEngine()->protocol() == PlotEngine::JustFloat;
            check(QStringLiteral("串口配置持久化"), ok,
                  QStringLiteral("index=%1 sessions=%2 baud=%3")
                      .arg(restored.currentIndex()).arg(restored.sessions().size())
                      .arg(restored.currentSession() ? restored.currentSession()->baudRate() : -1));
            SerialSession freshSession(QStringLiteral("fresh"));
            check(QStringLiteral("新会话默认 RawData（串口助手、不显示波形区）"),
                  freshSession.plotEngine()->protocol() == PlotEngine::RawData,
                  QStringLiteral("default protocol=%1").arg(freshSession.plotEngine()->protocol()));
            // 旧版本保存的会话没有 plotProtocolSet 标记，升级后也应默认回到 RawData
            SerialSession oldSession(QStringLiteral("old"));
            oldSession.plotEngine()->setProtocol(PlotEngine::FireWater);
            QVariantMap oldMap = oldSession.toVariantMap();
            oldMap.remove(QStringLiteral("plotProtocolSet"));
            oldMap.insert(QStringLiteral("plotProtocol"), 0);
            oldSession.applyVariantMap(oldMap);
            check(QStringLiteral("旧会话升级默认 RawData（忽略旧 plotProtocol）"),
                  oldSession.plotEngine()->protocol() == PlotEngine::RawData,
                  QStringLiteral("protocol=%1").arg(oldSession.plotEngine()->protocol()));
        }
        userSettings.remove(QStringLiteral("sessions"));
        userSettings.remove(QStringLiteral("currentSessionIndex"));
        userSettings.sync();

        {
            ThemeManager theme;
            theme.setCurrentTheme(QStringLiteral("claude")); // 旧版本保存的主题标识
            check(QStringLiteral("旧主题标识兼容"), theme.currentTheme() == QStringLiteral("warm"), theme.currentTheme());
            theme.setCurrentTheme(QStringLiteral("warm"));
        }
        {
            ThemeManager restoredTheme;
            const bool ok = restoredTheme.currentTheme() == QStringLiteral("warm")
                && restoredTheme.colors().value(QStringLiteral("bgApp")).value<QColor>() == QColor(QStringLiteral("#F7F4ED"));
            check(QStringLiteral("主题持久化"), ok, restoredTheme.currentTheme());
        }
    }

    bool portFound = false;
    for (const QSerialPortInfo &info : QSerialPortInfo::availablePorts()) {
        if (info.portName() == portName)
            portFound = true;
    }
    check(QStringLiteral("枚举到 %1").arg(portName), portFound);

    SerialSession session(QStringLiteral("回环测试"));
    session.setPortName(portName);
    session.setBaudRate(115200);
    session.setDataBits(8);
    session.setStopBits(0);
    session.setParity(0);
    session.setFlowControl(0);
    session.openPort();
    check(QStringLiteral("打开 %1").arg(portName), session.isOpen(), QStringLiteral("打开失败"));
    if (!session.isOpen()) {
        restoreUserSettings();
        return 1;
    }

    SerialLogModel *model = session.logModel();

    // 1. 文本收发（TX/RX 短接回环）
    session.clearLog();
    session.sendText(QStringLiteral("AT+GMR"));
    waitFor([&] { return !rowsByDir(model, 0).isEmpty(); }, 1200);
    const QStringList rxText = rowsByDir(model, 0);
    const QStringList txText = rowsByDir(model, 1);
    check(QStringLiteral("文本发送 TX 记录"), txText.contains(QStringLiteral("AT+GMR")), txText.join("|"));
    check(QStringLiteral("文本回环 RX"), rxText.contains(QStringLiteral("AT+GMR")), rxText.join("|"));
    check(QStringLiteral("字节计数（含换行）"),
          session.rxBytes() == 8 && session.txBytes() == 8,
          QStringLiteral("rx=%1 tx=%2").arg(session.rxBytes()).arg(session.txBytes()));

    // 2. HEX 发送 + HEX 显示
    session.clearLog();
    session.setHexDisplay(true);
    session.setHexSend(true);
    session.sendText(QStringLiteral("AA 55 01 02"));
    waitFor([&] { return !rowsByDir(model, 0).isEmpty(); }, 1200);
    const QStringList hexRx = rowsByDir(model, 0);
    check(QStringLiteral("HEX 回环显示"), hexRx.contains(QStringLiteral("AA 55 01 02")), hexRx.join("|"));

    // 3. 定时发送
    session.clearLog();
    session.setHexDisplay(false);
    session.setHexSend(false);
    session.setAppendNewline(true);
    session.setTimedInterval(100);
    session.startTimedSend(QStringLiteral("PING"));
    const bool timedOk = waitFor([&] { return rowsByDir(model, 0).size() >= 3; }, 900);
    check(QStringLiteral("定时发送 100ms"), timedOk && session.timedActive(),
          QStringLiteral("rx rows=%1").arg(rowsByDir(model, 0).size()));
    session.stopTimedSend();
    check(QStringLiteral("停止定时发送"), !session.timedActive());

    // 4. 发送文件
    session.clearLog();
    const QString filePath = QDir::tempPath() + QStringLiteral("/lbview_loopback_test.txt");
    {
        QFile f(filePath);
        f.open(QIODevice::WriteOnly | QIODevice::Truncate);
        f.write("FILE-DATA-123");
    }
    session.sendFile(QUrl::fromLocalFile(filePath));
    waitFor([&] { return !rowsByDir(model, 0).isEmpty(); }, 1500);
    check(QStringLiteral("文件发送回环"), rowsByDir(model, 0).contains(QStringLiteral("FILE-DATA-123")),
          rowsByDir(model, 0).join("|"));
    QFile::remove(filePath);

    // 5. GBK 编码往返
    session.setEncoding(1);
    session.clearLog();
    session.sendText(QStringLiteral("你好"));
    waitFor([&] { return !rowsByDir(model, 0).isEmpty(); }, 1200);
    check(QStringLiteral("GBK 中文回环"), rowsByDir(model, 0).contains(QStringLiteral("你好")),
          rowsByDir(model, 0).join("|"));

    // 6. 清空与统计
    session.clearLog();
    check(QStringLiteral("清空日志"), model->rowCount() == 0 && session.rxBytes() == 0 && session.txBytes() == 0);

    session.closePort();
    check(QStringLiteral("关闭串口"), !session.isOpen());

    restoreUserSettings();
    QTextStream(stdout) << (failed == 0 ? "ALL TESTS PASSED\n" : QStringLiteral("%1 TEST(S) FAILED\n").arg(failed));
    return failed == 0 ? 0 : 1;
}
