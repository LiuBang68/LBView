// LBView 命令行无头模式（lbview-cli.exe）：不启动界面，复用核心串口/协议/传输代码。
#include <QCoreApplication>
#include <QTextStream>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QTimer>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QVariantMap>
#include <QVariantList>
#include <QStringConverter>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <csignal>
#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#endif

#include "serial/serialsession.h"
#include "protocol/protocolparser.h"
#include "logic/logicmanager.h"
#include "rtt/systemviewparser.h"

namespace {

volatile std::sig_atomic_t g_stop = 0;

void onSigInt(int)
{
    g_stop = 1;
}

QTextStream &outStream()
{
    static QTextStream s(stdout);
    static bool init = false;
    if (!init) {
        s.setEncoding(QStringConverter::Utf8);
        init = true;
    }
    return s;
}

QTextStream &errStream()
{
    static QTextStream s(stderr);
    static bool init = false;
    if (!init) {
        s.setEncoding(QStringConverter::Utf8);
        init = true;
    }
    return s;
}

void printHelp()
{
    outStream()
        << QStringLiteral(
               "LBView 命令行工具（lbview-cli）\n"
               "\n"
               "用法：lbview-cli <命令> [选项]\n"
               "\n"
               "命令：\n"
               "  ports                                  列出可用串口\n"
               "  monitor <端口> [选项]                  打开串口并输出接收数据（可同时发送）\n"
               "  decode [选项]                          离线解析文件（自定义帧 / Modbus / 脚本）\n"
               "  xmodem-send <端口> --file <文件>       发送文件（XMODEM）\n"
               "  xmodem-recv <端口> --out <文件>        接收文件（XMODEM）\n"
               "  ymodem-send <端口> --file <文件>       发送文件（YMODEM，含文件名/大小）\n"
               "  ymodem-recv <端口> --out <文件>        接收文件（YMODEM）\n"
               "  logic [选项]                           逻辑分析仪：采集或离线解码原始采样\n"
               "  sv --file <会话> [选项]                SystemView 离线解析（.lbsv 或原始事件流）\n"
               "  rtt --file <会话> [选项]               读取 RTT 会话文件（.lbrtt）并导出为文本/JSON\n"
               "  help / --help                          显示本帮助\n"
               "\n"
               "通用串口选项：\n"
               "  --baud <n>         波特率（默认 115200）\n"
               "  --databits <5-8>   数据位（默认 8）\n"
               "  --stopbits <1|1.5|2>  停止位（默认 1）\n"
               "  --parity none|even|odd 校验位（默认 none）\n"
               "  --flow none|hardware   流控（默认 none）\n"
               "\n"
               "monitor 选项：\n"
               "  --ms <毫秒>        接收时长（默认 2000；0 表示一直运行直到 Ctrl+C）\n"
               "  --hex              以 HEX 输出接收数据（默认原样输出文本/字节）\n"
               "  --raw              使用 --script/--format 时仍同时输出原始数据\n"
               "  --send <文本>      打开串口后发送的文本（UTF-8 编码，默认自动追加 \\r\\n）\n"
               "  --no-newline       --send 不追加换行\n"
               "  --send-file <文件> 打开串口后发送整个文件\n"
               "  --send-hex <HEX>   打开串口后发送的原始 HEX（如 \"AA 55 01\"）\n"
               "  --out <文件>       把接收到的原始字节保存到文件\n"
               "  --format <名称>    用内置协议解析并打印帧：custom / rtu / ascii\n"
               "  --script <文件.js> 用自定义解码脚本解析并打印帧\n"
               "\n"
               "decode 选项：\n"
               "  --file <输入文件>  待解析的二进制/文本文件\n"
               "  --script <文件.js> 用自定义解码脚本解析\n"
               "  --format <名称>    用内置协议解析：custom / rtu / ascii\n"
               "  --header <HEX> --tail <HEX> --length-pos <n> --length-bytes <n> --crc <0-3>\n"
               "                     自定义帧参数（配合 --format custom）\n"
               "\n"
               "文件传输选项：\n"
               "  --file <文件>      （发送）本地文件路径\n"
               "  --out <文件>       （接收）保存路径\n"
               "  --pre <文本>       开始传输前先发送的文本命令（如 \"yrx\"，自动换行）\n"
               "  --pre-delay <毫秒> 先发送命令后等待时间（默认 700）\n"
               "  --timeout <毫秒>   整体超时时间（默认 120000）\n"
               "\n"
               "logic 选项：\n"
               "  --file <采样文件>  离线解码：1 字节/样本的原始采样文件\n"
               "  --capture          实时采集（优先 WinUSB 直连，无直连设备时回退 sigrok-cli；与 --file 二选一，默认无 --file 即采集）\n"
               "  --rate <Hz>        采样率（20k–24M 中的档位，默认 1000000）\n"
               "  --ms <毫秒>        采集时间（默认 200）\n"
               "  --mask <HEX>       通道掩码（默认 FF，如 0F 只采 D0–D3）\n"
               "  --out <文件>       保存采集到的原始采样\n"
               "  --decode <规格>    解码配置，可多次指定：D0=uart:115200:8N1:utf8、D1=i2c、\n"
               "                     D2=spi:0、D0=modbus:115200:8N1、D3=can:500000、D4=lin:19200、\n"
               "                     D5=onewire、D6=dmx、D7=midi、D5=hdlc:115200、D0=i2s:16:std 等\n"
               "  --json             解码结果以 JSON 输出\n"
               "\n"
               "sv 选项：\n"
               "  --file <文件>      .lbsv 会话文件（含 CPU 频率头）或原始 SystemView 事件流\n"
               "  --demo             解析内置的 SystemView 演示事件流（无需文件）\n"
               "  --cpu-freq <Hz>    原始事件流使用的 CPU 频率（默认 72000000；.lbsv 优先用文件内频率）\n"
               "  --events           同时输出事件列表（文本模式）\n"
               "  --limit <n>        最多输出 n 条事件（默认 0 = 全部）\n"
               "  --json             以 JSON 输出任务/事件\n"
               "\n"
               "rtt 选项：\n"
               "  --file <文件>      RTT 会话文件（.lbrtt）\n"
               "  --channel <n>      只输出指定 RTT 通道\n"
               "  --format text|json 输出格式（默认 text）；--json 等价于 --format json\n"
               "  --out <文件>       写入文件（默认输出到标准输出）\n"
               "\n"
               "示例：\n"
               "  lbview-cli ports\n"
               "  lbview-cli monitor COM6 --baud 115200 --ms 1000\n"
               "  lbview-cli monitor COM6 --send \"hello\\r\\n\" --ms 800 --out rx.bin\n"
               "  lbview-cli monitor COM6 --format custom --hex --ms 1000\n"
               "  lbview-cli monitor COM6 --script examples\\protocol\\sensor_line.js --ms 2000\n"
               "  lbview-cli decode --script examples\\protocol\\sensor_line.js --file data.bin\n"
               "  lbview-cli ymodem-send COM6 --file app.bin --pre yrx\n"
               "  lbview-cli ymodem-recv COM6 --out app.bin --pre ytx\n"
               "  lbview-cli logic --capture --rate 1000000 --ms 200 --mask FF --out cap.bin --decode D0=uart:115200:8N1\n"
               "  lbview-cli logic --file cap.bin --rate 1000000 --decode D0=uart:115200:8N1 --json\n"
               "  lbview-cli sv --file demo.lbsv --json\n"
               "  lbview-cli rtt --file session.lbrtt --out session.txt\n"
               "\n"
               "退出码：0 成功；1 参数/打开串口错误；2 超时或传输失败。\n");
    outStream().flush();
}

bool hasFlag(const QStringList &args, const QString &name)
{
    return args.contains(name);
}

QString optValue(const QStringList &args, const QString &name, const QString &def = QString())
{
    const int i = args.indexOf(name);
    if (i >= 0 && i + 1 < args.size())
        return args.at(i + 1);
    return def;
}

bool hasOpt(const QStringList &args, const QString &name)
{
    return args.indexOf(name) >= 0;
}

int parseInt(const QString &s, int def)
{
    bool ok = false;
    const int v = s.trimmed().toInt(&ok);
    return ok ? v : def;
}

int parseFormatName(const QString &name)
{
    const QString n = name.trimmed().toLower();
    if (n == QLatin1String("rtu") || n == QLatin1String("modbus") || n == QLatin1String("modbus-rtu"))
        return 1;
    if (n == QLatin1String("ascii") || n == QLatin1String("modbus-ascii"))
        return 2;
    if (n == QLatin1String("script"))
        return 3;
    return 0;
}

QSerialPort::DataBits parseDataBits(int n)
{
    switch (n) {
    case 5: return QSerialPort::Data5;
    case 6: return QSerialPort::Data6;
    case 7: return QSerialPort::Data7;
    default: return QSerialPort::Data8;
    }
}

QSerialPort::StopBits parseStopBits(const QString &s)
{
    if (s == QLatin1String("1.5"))
        return QSerialPort::OneAndHalfStop;
    if (s == QLatin1String("2"))
        return QSerialPort::TwoStop;
    return QSerialPort::OneStop;
}

QSerialPort::Parity parseParity(const QString &s)
{
    const QString v = s.trimmed().toLower();
    if (v == QLatin1String("even"))
        return QSerialPort::EvenParity;
    if (v == QLatin1String("odd"))
        return QSerialPort::OddParity;
    return QSerialPort::NoParity;
}

QSerialPort::FlowControl parseFlow(const QString &s)
{
    const QString v = s.trimmed().toLower();
    if (v == QLatin1String("hardware") || v == QLatin1String("rtscts"))
        return QSerialPort::HardwareControl;
    return QSerialPort::NoFlowControl;
}

// 串口公共配置（用于 monitor 的 QSerialPort）
void applySerialParams(QSerialPort &port, const QStringList &args)
{
    port.setBaudRate(parseInt(optValue(args, QStringLiteral("--baud"), QStringLiteral("115200")), 115200));
    port.setDataBits(parseDataBits(parseInt(optValue(args, QStringLiteral("--databits"), QStringLiteral("8")), 8)));
    port.setStopBits(parseStopBits(optValue(args, QStringLiteral("--stopbits"), QStringLiteral("1"))));
    port.setParity(parseParity(optValue(args, QStringLiteral("--parity"), QStringLiteral("none"))));
    port.setFlowControl(parseFlow(optValue(args, QStringLiteral("--flow"), QStringLiteral("none"))));
}

QByteArray parseHexLoose(const QString &text)
{
    QString s = text;
    s.remove(QRegularExpression(QStringLiteral("0[xX]")));
    s.remove(QRegularExpression(QStringLiteral("[^0-9a-fA-F]")));
    if (s.size() % 2 != 0)
        s.chop(1);
    return QByteArray::fromHex(s.toLatin1());
}

void printFrameLine(const QModelIndex &idx)
{
    auto *model = idx.model();
    const QString time = model->data(idx, ProtocolLogModel::TimeRole).toString();
    const bool valid = model->data(idx, ProtocolLogModel::ValidRole).toBool();
    const QString summary = model->data(idx, ProtocolLogModel::SummaryRole).toString();
    const QString raw = model->data(idx, ProtocolLogModel::RawRole).toString();
    const QVariantList fields = model->data(idx, ProtocolLogModel::FieldsRole).toList();
    QString line = QStringLiteral("%1 [%2] %3")
                       .arg(time, valid ? QStringLiteral("OK") : QStringLiteral("ERR"), summary);
    if (!raw.isEmpty())
        line += QStringLiteral("  | %1").arg(raw);
    for (const QVariant &fv : fields) {
        const QVariantMap m = fv.toMap();
        line += QStringLiteral("  %1=%2").arg(m.value(QStringLiteral("label")).toString(),
                                                m.value(QStringLiteral("hex")).toString());
    }
    outStream() << line << Qt::endl;
}

// 把 ProtocolParser 新产生的帧立即打印到 stdout；返回当前已打印的行数
int printNewFrames(ProtocolParser &parser, int lastRow)
{
    auto *model = parser.model();
    const int n = model->rowCount();
    for (int r = lastRow; r < n; ++r)
        printFrameLine(model->index(r, 0));
    return n;
}

int cmdPorts()
{
    const auto ports = QSerialPortInfo::availablePorts();
    if (ports.isEmpty()) {
        outStream() << QStringLiteral("未检测到串口") << Qt::endl;
        return 0;
    }
    for (const QSerialPortInfo &info : ports) {
        QString line = info.portName();
        if (!info.description().isEmpty())
            line += QStringLiteral("  ") + info.description();
        if (!info.manufacturer().isEmpty())
            line += QStringLiteral("  [") + info.manufacturer() + QLatin1Char(']');
        if (info.hasVendorIdentifier() && info.hasProductIdentifier())
            line += QStringLiteral("  %1:%2")
                        .arg(info.vendorIdentifier(), 4, 16, QLatin1Char('0'))
                        .arg(info.productIdentifier(), 4, 16, QLatin1Char('0'))
                        .toUpper();
        outStream() << line << Qt::endl;
    }
    return 0;
}

int cmdMonitor(const QStringList &args, const QString &portName)
{
    if (portName.isEmpty() || portName.startsWith(QLatin1String("--"))) {
        errStream() << QStringLiteral("错误：monitor 需要指定串口名，例如 monitor COM6") << Qt::endl;
        return 1;
    }
    QSerialPort port;
    port.setPortName(portName);
    applySerialParams(port, args);

    const bool useHex = hasFlag(args, QStringLiteral("--hex"));
    const QString outPath = optValue(args, QStringLiteral("--out"));
    const QString scriptPath = optValue(args, QStringLiteral("--script"));
    const QString formatName = optValue(args, QStringLiteral("--format"));
    const bool hasParser = hasOpt(args, QStringLiteral("--script")) || hasOpt(args, QStringLiteral("--format"));
    const bool showRaw = !hasParser || hasFlag(args, QStringLiteral("--raw"));
    const int ms = parseInt(optValue(args, QStringLiteral("--ms"), QStringLiteral("2000")), 2000);
    const QString sendText = optValue(args, QStringLiteral("--send"));
    const bool hasSendText = args.indexOf(QStringLiteral("--send")) >= 0;
    const QString sendHex = optValue(args, QStringLiteral("--send-hex"));
    const bool hasSendHex = args.indexOf(QStringLiteral("--send-hex")) >= 0;
    const QString sendFile = optValue(args, QStringLiteral("--send-file"));
    const bool hasSendFile = args.indexOf(QStringLiteral("--send-file")) >= 0;

    ProtocolParser parser;
    if (hasOpt(args, QStringLiteral("--script"))) {
        parser.setFormat(3);
        if (!parser.loadScript(scriptPath)) {
            errStream() << QStringLiteral("加载脚本失败：") << parser.scriptStatus() << Qt::endl;
            return 1;
        }
    } else if (hasOpt(args, QStringLiteral("--format"))) {
        parser.setFormat(parseFormatName(formatName));
    }

    QFile outFile;
    if (!outPath.isEmpty()) {
        outFile.setFileName(outPath);
        if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            errStream() << QStringLiteral("无法写入文件：") << outPath << Qt::endl;
            return 1;
        }
    }
    QFile sendFileData;
    QByteArray fileBytes;
    if (hasSendFile) {
        sendFileData.setFileName(sendFile);
        if (!sendFileData.open(QIODevice::ReadOnly)) {
            errStream() << QStringLiteral("无法读取发送文件：") << sendFile << Qt::endl;
            return 1;
        }
        fileBytes = sendFileData.readAll();
    }

    if (!port.open(QIODevice::ReadWrite)) {
        errStream() << QStringLiteral("打开串口 %1 失败：%2").arg(portName, port.errorString()) << Qt::endl;
        return 1;
    }

    // 避免 Windows 文本模式改写 \r\n
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    int lastRow = 0;
    qint64 rx = 0, tx = 0;
    QElapsedTimer elapsed;
    elapsed.start();

    auto flushFrames = [&]() {
        if (lastRow != -1)
            lastRow = printNewFrames(parser, lastRow);
    };
    if (hasParser) {
        QObject::connect(parser.model(), &QAbstractItemModel::rowsInserted,
                         [&]() { flushFrames(); });
    }

    auto writeStdinData = [&](const QByteArray &data) {
        if (data.isEmpty())
            return;
        rx += data.size();
        if (outFile.isOpen()) {
            outFile.write(data);
            outFile.flush();
        }
        if (hasParser) {
            parser.feed(data);
            flushFrames();
        }
        if (showRaw) {
            if (useHex) {
                outStream() << ProtocolParser::hexString(data) << Qt::endl;
            } else {
                fwrite(data.constData(), 1, size_t(data.size()), stdout);
                fflush(stdout);
            }
        }
    };
    QObject::connect(&port, &QSerialPort::readyRead, [&]() {
        writeStdinData(port.readAll());
    });

    auto sendTextNow = [&](const QString &text, bool appendNewline) {
        if (text.isEmpty())
            return;
        QByteArray bytes = text.toUtf8();
        if (appendNewline)
            bytes += "\r\n";
        if (port.write(bytes) != bytes.size()) {
            errStream() << QStringLiteral("发送失败：") << port.errorString() << Qt::endl;
            return;
        }
        tx += bytes.size();
        port.flush();
    };

    // 打开后稍等再发送，避免设备刚打开未就绪
    const bool appendNewline = !hasFlag(args, QStringLiteral("--no-newline"));
    QTimer::singleShot(120, [&]() {
        if (hasSendText)
            sendTextNow(sendText, appendNewline);
        if (hasSendHex) {
            const QByteArray bytes = parseHexLoose(sendHex);
            if (!bytes.isEmpty()) {
                port.write(bytes);
                tx += bytes.size();
                port.flush();
            }
        }
        if (hasSendFile && !fileBytes.isEmpty()) {
            port.write(fileBytes);
            tx += fileBytes.size();
            port.flush();
        }
    });

    QEventLoop loop;
    if (ms > 0)
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    QTimer guard;
    QObject::connect(&guard, &QTimer::timeout, [&]() {
        if (g_stop)
            loop.quit();
    });
    guard.start(100);
    loop.exec();

    port.close();
    if (outFile.isOpen())
        outFile.close();
    if (hasParser) {
        parser.flush();
        flushFrames();
    }
    errStream() << QStringLiteral("接收 %1 字节，发送 %2 字节，用时 %3 ms")
                       .arg(rx).arg(tx).arg(elapsed.elapsed())
                << Qt::endl;
    return 0;
}

int cmdDecode(const QStringList &args)
{
    const QString filePath = optValue(args, QStringLiteral("--file"));
    if (filePath.isEmpty()) {
        errStream() << QStringLiteral("错误：decode 需要 --file <输入文件>") << Qt::endl;
        return 1;
    }
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        errStream() << QStringLiteral("无法读取文件：") << filePath << Qt::endl;
        return 1;
    }
    const QByteArray data = f.readAll();
    f.close();

    ProtocolParser parser;
    if (hasOpt(args, QStringLiteral("--script"))) {
        parser.setFormat(3);
        if (!parser.loadScript(optValue(args, QStringLiteral("--script")))) {
            errStream() << QStringLiteral("加载脚本失败：") << parser.scriptStatus() << Qt::endl;
            return 1;
        }
    } else if (hasOpt(args, QStringLiteral("--format"))) {
        const int fmt = parseFormatName(optValue(args, QStringLiteral("--format")));
        parser.setFormat(fmt);
        if (fmt == 0) {
            if (hasOpt(args, QStringLiteral("--header")))
                parser.setHeaderHex(optValue(args, QStringLiteral("--header")));
            if (hasOpt(args, QStringLiteral("--tail")))
                parser.setTailHex(optValue(args, QStringLiteral("--tail")));
            if (hasOpt(args, QStringLiteral("--length-pos")))
                parser.setLengthPos(parseInt(optValue(args, QStringLiteral("--length-pos")), 2));
            if (hasOpt(args, QStringLiteral("--length-bytes")))
                parser.setLengthBytes(parseInt(optValue(args, QStringLiteral("--length-bytes")), 1));
            if (hasOpt(args, QStringLiteral("--crc")))
                parser.setCrcType(parseInt(optValue(args, QStringLiteral("--crc")), 2));
        }
    } else {
        errStream() << QStringLiteral("错误：decode 需要 --script 或 --format") << Qt::endl;
        return 1;
    }

    parser.feed(data);
    parser.flush();
    const int count = parser.model()->rowCount();
    printNewFrames(parser, 0);
    errStream() << QStringLiteral("共解析 %1 帧（输入 %2 字节）").arg(count).arg(data.size()) << Qt::endl;
    return 0;
}

// 文件传输：protocol 0=XMODEM 1=YMODEM，send=true 发送否则接收
int cmdTransfer(const QStringList &args, const QString &portName, bool send, bool ymodem)
{
    if (portName.isEmpty() || portName.startsWith(QLatin1String("--"))) {
        errStream() << QStringLiteral("错误：需要指定串口名") << Qt::endl;
        return 1;
    }
    const QString path = send ? optValue(args, QStringLiteral("--file"))
                              : optValue(args, QStringLiteral("--out"));
    if (path.isEmpty()) {
        errStream() << (send ? QStringLiteral("错误：发送需要 --file <文件>")
                             : QStringLiteral("错误：接收需要 --out <文件>"))
                    << Qt::endl;
        return 1;
    }
    if (send) {
        const QFileInfo fi(path);
        if (!fi.exists() || !fi.isFile()) {
            errStream() << QStringLiteral("文件不存在：") << path << Qt::endl;
            return 1;
        }
        if (fi.size() == 0) {
            errStream() << QStringLiteral("文件为空：") << path << Qt::endl;
            return 1;
        }
    }

    SerialSession session(QStringLiteral("cli"));
    session.setPortName(portName);
    session.setBaudRate(parseInt(optValue(args, QStringLiteral("--baud"), QStringLiteral("115200")), 115200));
    session.setDataBits(parseInt(optValue(args, QStringLiteral("--databits"), QStringLiteral("8")), 8));
    const QString stopStr = optValue(args, QStringLiteral("--stopbits"), QStringLiteral("1"));
    session.setStopBits(stopStr == QLatin1String("2") ? 2 : (stopStr == QLatin1String("1.5") ? 1 : 0));
    const QString parStr = optValue(args, QStringLiteral("--parity"), QStringLiteral("none")).toLower();
    session.setParity(parStr == QLatin1String("even") ? 1 : (parStr == QLatin1String("odd") ? 2 : 0));
    const QString flowStr = optValue(args, QStringLiteral("--flow"), QStringLiteral("none")).toLower();
    session.setFlowControl(flowStr.startsWith(QLatin1String("hard")) ? 1 : 0);

    session.openPort();
    if (!session.isOpen()) {
        errStream() << QStringLiteral("打开串口 %1 失败").arg(portName) << Qt::endl;
        return 1;
    }

    const QString protoName = ymodem ? QStringLiteral("YMODEM") : QStringLiteral("XMODEM");
    errStream() << QStringLiteral("%1 %2 %3 · %4 · %5")
                       .arg(protoName,
                            send ? QStringLiteral("发送") : QStringLiteral("接收"),
                            QFileInfo(path).fileName(),
                            portName,
                            session.configSummary())
                << Qt::endl;

    QEventLoop loop;
    bool finished = false;
    bool ok = false;
    QString finalStatus;
    int lastPct = -1;

    QObject::connect(&session, &SerialSession::transferChanged, [&]() {
        if (!session.transferActive()) {
            if (!finished) {
                finished = true;
                finalStatus = session.transferStatus();
                ok = finalStatus.startsWith(QStringLiteral("传输完成"));
                loop.quit();
            }
            return;
        }
        const int pct = int(session.transferProgress() * 100.0);
        if (pct != lastPct) {
            lastPct = pct;
            errStream() << QStringLiteral("\r%1 %2%  %3")
                               .arg(protoName)
                               .arg(pct)
                               .arg(send ? QStringLiteral("发送中") : QStringLiteral("接收中"));
            errStream().flush();
        }
    });

    const int timeoutMs = parseInt(optValue(args, QStringLiteral("--timeout"), QStringLiteral("120000")), 120000);
    QTimer timeoutTimer;
    timeoutTimer.setSingleShot(true);
    QObject::connect(&timeoutTimer, &QTimer::timeout, [&]() {
        if (!finished) {
            finished = true;
            ok = false;
            finalStatus = QStringLiteral("超时（%1 ms）").arg(timeoutMs);
            session.cancelTransfer();
            loop.quit();
        }
    });
    timeoutTimer.start(timeoutMs > 0 ? timeoutMs : 120000);

    const int protocol = ymodem ? 1 : 0;
    const QByteArray preText = optValue(args, QStringLiteral("--pre")).toUtf8();
    const bool hasPre = hasOpt(args, QStringLiteral("--pre"));
    const int preDelay = parseInt(optValue(args, QStringLiteral("--pre-delay"), QStringLiteral("700")), 700);

    auto startTransfer = [&]() {
        if (send)
            session.xmodemSend(QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()), protocol);
        else
            session.xmodemReceive(protocol, QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()));
        if (!session.transferActive() && !finished) {
            finished = true;
            ok = false;
            finalStatus = session.transferStatus().isEmpty() ? QStringLiteral("未能启动传输")
                                                             : session.transferStatus();
            loop.quit();
        } else if (finished) {
            loop.quit();
        }
    };

    if (hasPre && !preText.isEmpty()) {
        QTimer::singleShot(120, [&]() {
            session.sendText(QString::fromUtf8(preText));
            QTimer::singleShot(preDelay, &loop, startTransfer);
        });
    } else {
        QTimer::singleShot(120, &loop, startTransfer);
    }

    loop.exec();

    if (!finalStatus.isEmpty())
        errStream() << Qt::endl << finalStatus << Qt::endl;
    else
        errStream() << Qt::endl;
    session.closePort();
    return ok ? 0 : 2;
}

// ===================== logic：采集 / 离线解码 =====================

bool applyLogicDecodeSpec(LogicManager &lm, const QString &spec, QString *err)
{
    const int eq = spec.indexOf(QLatin1Char('='));
    if (eq <= 0) {
        *err = QStringLiteral("解码规格应为 D0=uart:115200:8N1 形式：%1").arg(spec);
        return false;
    }
    const QString chText = spec.left(eq).trimmed().toUpper();
    bool ok = false;
    const int ch = chText.startsWith(QLatin1Char('D')) ? chText.mid(1).toInt(&ok) : -1;
    if (!ok || ch < 0 || ch > 7) {
        *err = QStringLiteral("通道名无效：%1").arg(spec.left(eq));
        return false;
    }
    const QStringList parts = spec.mid(eq + 1).split(QLatin1Char(':'));
    const QString fmt = parts.value(0).trimmed().toLower();
    auto arg = [&](int i, const QString &def = QString()) {
        return parts.size() > i && !parts.at(i).trimmed().isEmpty() ? parts.at(i).trimmed() : def;
    };
    auto applyBaud = [&](const QString &text) {
        const int baud = text.toInt(&ok);
        if (!ok || baud <= 0) {
            *err = QStringLiteral("波特率无效：%1").arg(text);
            return false;
        }
        if (!lm.setUartBaudRate(baud)) {
            *err = QStringLiteral("不支持的波特率：%1").arg(text);
            return false;
        }
        return true;
    };
    auto applyUartFrame = [&](const QString &text) {
        const QStringList frames = lm.uartFormatLabels();
        const int fi = frames.indexOf(text.toUpper());
        if (fi < 0) {
            *err = QStringLiteral("不支持的 UART 帧格式：%1").arg(text);
            return false;
        }
        lm.setUartFormatIndex(fi);
        return true;
    };

    if (fmt == QLatin1String("uart")) {
        lm.setDecodeFormat(ch, QStringLiteral("uart"));
        if (!applyBaud(arg(1, QStringLiteral("115200"))))
            return false;
        if (!applyUartFrame(arg(2, QStringLiteral("8N1"))))
            return false;
        const QString enc = arg(3, QStringLiteral("utf8")).toLower();
        lm.setUartEncoding(enc == QLatin1String("gbk") ? 1 : (enc == QLatin1String("hex") ? 2 : 0));
        return true;
    }
    if (fmt == QLatin1String("modbus")) {
        lm.setDecodeFormat(ch, QStringLiteral("modbus"));
        if (!applyBaud(arg(1, QStringLiteral("115200"))))
            return false;
        return applyUartFrame(arg(2, QStringLiteral("8N1")));
    }
    if (fmt == QLatin1String("can")) {
        lm.setDecodeFormat(ch, QStringLiteral("can"));
        const int baud = arg(1, QStringLiteral("500000")).toInt(&ok);
        if (!ok || baud <= 0 || !lm.setCanBaudRate(baud)) {
            *err = QStringLiteral("CAN 波特率无效：%1").arg(arg(1, QStringLiteral("500000")));
            return false;
        }
        return true;
    }
    if (fmt == QLatin1String("lin")) {
        lm.setDecodeFormat(ch, QStringLiteral("lin"));
        return applyBaud(arg(1, QStringLiteral("9600")));
    }
    if (fmt == QLatin1String("hdlc") || fmt == QLatin1String("ppp")) {
        lm.setDecodeFormat(ch, QStringLiteral("hdlc"));
        return applyBaud(arg(1, QStringLiteral("115200")));
    }
    static const QStringList singleFormats = {
        QStringLiteral("onewire"), QStringLiteral("dmx"), QStringLiteral("midi"),
        QStringLiteral("i2c"), QStringLiteral("spi"), QStringLiteral("i2s"), QStringLiteral("jtag"),
        QStringLiteral("swd"), QStringLiteral("smbus")
    };
    if (singleFormats.contains(fmt)) {
        lm.setDecodeFormat(ch, fmt);
        if (fmt == QLatin1String("spi") && parts.size() > 1) {
            const int mode = arg(1, QStringLiteral("0")).toInt(&ok);
            if (!ok || mode < 0 || mode > 3) {
                *err = QStringLiteral("SPI 模式应为 0–3：%1").arg(arg(1));
                return false;
            }
            lm.setSpiMode(mode);
        }
        if (fmt == QLatin1String("i2s")) {
            if (parts.size() > 1) {
                const int bits = arg(1, QStringLiteral("16")).toInt(&ok);
                if (!ok || (bits != 16 && bits != 24 && bits != 32)) {
                    *err = QStringLiteral("I2S 位宽应为 16/24/32：%1").arg(arg(1));
                    return false;
                }
                lm.setI2sWordIndex(bits == 32 ? 2 : (bits == 24 ? 1 : 0));
            }
            if (parts.size() > 2) {
                const QString f = arg(2, QStringLiteral("std")).toLower();
                if (f != QLatin1String("std") && f != QLatin1String("left")) {
                    *err = QStringLiteral("I2S 格式应为 std/left：%1").arg(arg(2));
                    return false;
                }
                lm.setI2sFormatIndex(f == QLatin1String("left") ? 1 : 0);
            }
        }
        return true;
    }
    *err = QStringLiteral("未知解码格式：%1").arg(fmt);
    return false;
}

int cmdLogic(const QStringList &args)
{
    const QString filePath = hasOpt(args, QStringLiteral("--file")) ? optValue(args, QStringLiteral("--file")) : QString();
    const bool capture = hasFlag(args, QStringLiteral("--capture")) || filePath.isEmpty();
    const bool json = hasFlag(args, QStringLiteral("--json"));
    const QString rateText = optValue(args, QStringLiteral("--rate"), QStringLiteral("1000000"));
    bool ok = false;
    const double rate = rateText.toDouble(&ok);
    if (!ok || rate <= 0.0) {
        errStream() << QStringLiteral("采样率无效：%1").arg(rateText) << Qt::endl;
        return 1;
    }

    // 命令行工具不自动扫描逻辑分析仪设备（避免与采集流程叠加）
    qputenv("LBVIEW_NO_AUTOSCAN", "1");
    LogicManager lm;
    lm.setPersistConfig(false);
    if (!lm.setSampleRateHz(rate)) {
        errStream() << QStringLiteral("不支持的采样率：%1（可用：20k/50k/100k/200k/500k/1M/2M/4M/8M/12M/16M/24M）").arg(rateText) << Qt::endl;
        return 1;
    }
    const QString maskText = optValue(args, QStringLiteral("--mask"), QStringLiteral("FF"));
    const int maskVal = maskText.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)
                            ? maskText.mid(2).toInt(&ok, 16)
                            : maskText.toInt(&ok, 16);
    if (!ok || maskVal <= 0 || maskVal > 0xFF) {
        errStream() << QStringLiteral("通道掩码无效：%1").arg(maskText) << Qt::endl;
        return 1;
    }
    lm.setChannelMask(maskVal);

    QStringList decodes;
    for (int i = 0; i + 1 < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--decode"))
            decodes << args.at(i + 1);
    }
    for (const QString &spec : decodes) {
        QString err;
        if (!applyLogicDecodeSpec(lm, spec, &err)) {
            errStream() << QStringLiteral("解码配置错误：") << err << Qt::endl;
            return 1;
        }
    }

    QByteArray data;
    if (capture) {
        const int ms = parseInt(optValue(args, QStringLiteral("--ms"), QStringLiteral("200")), 200);
        lm.setSampleMode(0);
        lm.setCaptureTimeMs(ms);
        QEventLoop loop;
        bool started = false;
        bool finished = false;
        QObject::connect(&lm, &LogicManager::stateChanged, [&]() {
            if (lm.capturing()) {
                started = true;
            } else if (started && !finished) {
                finished = true;
                loop.quit();
            }
        });
        QTimer guard;
        QObject::connect(&guard, &QTimer::timeout, [&]() {
            if (started && !lm.capturing() && !finished) {
                finished = true;
                loop.quit();
            }
        });
        guard.start(50);
        lm.startCapture();
        if (lm.capturing()) {
            started = true;
            loop.exec();
        }
        data = lm.rawData();
        if (data.isEmpty()) {
            errStream() << QStringLiteral("采集失败：") << lm.statusText() << Qt::endl;
            return 2;
        }
    } else {
        QFile f(filePath);
        if (!f.open(QIODevice::ReadOnly)) {
            errStream() << QStringLiteral("无法读取采样文件：") << filePath << Qt::endl;
            return 1;
        }
        data = f.readAll();
        f.close();
        if (data.isEmpty()) {
            errStream() << QStringLiteral("采样文件为空：") << filePath << Qt::endl;
            return 1;
        }
        lm.loadRawData(data);
    }

    const QString outPath = hasOpt(args, QStringLiteral("--out")) ? optValue(args, QStringLiteral("--out")) : QString();
    if (!outPath.isEmpty()) {
        QFile outFile(outPath);
        if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            errStream() << QStringLiteral("无法写入采样文件：") << outPath << Qt::endl;
            return 1;
        }
        outFile.write(data);
        outFile.close();
    }

    const QVariantList decoded = lm.decoded();
    if (json) {
        QJsonObject root;
        root.insert(QStringLiteral("rate"), lm.sampleRate());
        root.insert(QStringLiteral("samples"), static_cast<double>(lm.sampleCount()));
        root.insert(QStringLiteral("durationMs"), lm.durationMs());
        root.insert(QStringLiteral("mask"), maskVal);
        QJsonArray arr;
        for (const QVariant &v : decoded) {
            const QVariantMap m = v.toMap();
            QJsonObject o;
            o.insert(QStringLiteral("protocol"), m.value(QStringLiteral("protocol")).toString());
            o.insert(QStringLiteral("label"), m.value(QStringLiteral("label")).toString());
            o.insert(QStringLiteral("timeMs"), m.value(QStringLiteral("timeMs")).toString().toDouble());
            o.insert(QStringLiteral("widthUs"), m.value(QStringLiteral("widthUs")).toString().toDouble());
            o.insert(QStringLiteral("data"), m.value(QStringLiteral("data")).toString());
            o.insert(QStringLiteral("startSample"), static_cast<double>(m.value(QStringLiteral("startSample")).toULongLong()));
            o.insert(QStringLiteral("endSample"), static_cast<double>(m.value(QStringLiteral("endSample")).toULongLong()));
            arr.append(o);
        }
        root.insert(QStringLiteral("decoded"), arr);
        outStream() << QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
    } else {
        for (const QVariant &v : decoded) {
            const QVariantMap m = v.toMap();
            outStream() << QStringLiteral("%1 ms  %2  %3  %4")
                               .arg(m.value(QStringLiteral("timeMs")).toString())
                               .arg(m.value(QStringLiteral("label")).toString())
                               .arg(m.value(QStringLiteral("protocol")).toString())
                               .arg(m.value(QStringLiteral("data")).toString())
                        << Qt::endl;
        }
    }
    errStream() << QStringLiteral("解码 %1 条 · %2 样本 · %3 ms")
                       .arg(decoded.size())
                       .arg(data.size())
                       .arg(lm.durationMs(), 0, 'f', 2)
                << Qt::endl;
    return 0;
}

// ===================== sv：SystemView 离线解析 =====================

int cmdSv(const QStringList &args)
{
    const bool demo = hasFlag(args, QStringLiteral("--demo"));
    const QString filePath = hasOpt(args, QStringLiteral("--file")) ? optValue(args, QStringLiteral("--file")) : QString();
    if (filePath.isEmpty() && !demo) {
        errStream() << QStringLiteral("错误：sv 需要 --file <文件>（或 --demo 解析内置演示流）") << Qt::endl;
        return 1;
    }
    quint32 freq = static_cast<quint32>(optValue(args, QStringLiteral("--cpu-freq"), QStringLiteral("72000000")).toULongLong());
    if (freq < 1000)
        freq = 72000000;
    QByteArray raw;
    if (demo) {
        raw = buildDemoSystemViewStream(freq);
    } else {
        QFile f(filePath);
        if (!f.open(QIODevice::ReadOnly)) {
            errStream() << QStringLiteral("无法读取文件：") << filePath << Qt::endl;
            return 1;
        }
        const QByteArray all = f.readAll();
        f.close();
        if (all.isEmpty()) {
            errStream() << QStringLiteral("文件为空：") << filePath << Qt::endl;
            return 1;
        }
        raw = all;
        if (all.startsWith(QByteArrayLiteral("LBVIEWSV1 "))) {
            const int nl = all.indexOf('\n');
            if (nl < 0) {
                errStream() << QStringLiteral("会话文件格式无效（缺少头部换行）") << Qt::endl;
                return 1;
            }
            bool ok = false;
            const quint32 fileFreq = all.mid(10, nl - 10).trimmed().toUInt(&ok);
            if (ok && fileFreq >= 1000)
                freq = fileFreq;
            raw = all.mid(nl + 1);
        }
    }

    SystemViewParser parser(freq);
    for (int i = 0; i < raw.size(); i += 512)
        parser.feed(raw.mid(i, 512));

    const double msPerCycle = 1000.0 / static_cast<double>(freq);
    const quint64 base = parser.timestampBase();
    const quint64 last = parser.lastTimestamp();
    const double totalMs = last > base ? static_cast<double>(last - base) * msPerCycle : 0.0;
    const double totalCycles = last > base ? double(last - base) : 0.0;

    const bool wantEvents = hasFlag(args, QStringLiteral("--events")) || hasFlag(args, QStringLiteral("--json"));
    const bool json = hasFlag(args, QStringLiteral("--json"));
    const int limit = parseInt(optValue(args, QStringLiteral("--limit"), QStringLiteral("0")), 0);

    struct TaskOut {
        SystemViewParser::Task t;
        double cpu = 0.0;
        double execMs = 0.0;
    };
    QVector<TaskOut> tasks;
    const auto &taskMap = parser.tasks();
    for (auto it = taskMap.cbegin(); it != taskMap.cend(); ++it) {
        TaskOut o;
        o.t = it.value();
        o.execMs = static_cast<double>(o.t.execTime) * msPerCycle;
        o.cpu = totalCycles > 0.0 ? static_cast<double>(o.t.execTime) / totalCycles * 100.0 : 0.0;
        tasks.append(o);
    }
    std::sort(tasks.begin(), tasks.end(), [](const TaskOut &a, const TaskOut &b) {
        if (a.execMs != b.execMs)
            return a.execMs > b.execMs;
        return a.t.id < b.t.id;
    });

    QVector<const SystemViewParser::Event *> events;
    if (wantEvents) {
        for (const SystemViewParser::Event &ev : parser.events()) {
            if (limit > 0 && events.size() >= limit)
                break;
            events.append(&ev);
        }
    }

    if (json) {
        QJsonObject root;
        root.insert(QStringLiteral("cpuFreq"), static_cast<double>(freq));
        root.insert(QStringLiteral("sysDesc"), parser.sysDesc());
        root.insert(QStringLiteral("switchCount"), parser.switchCount());
        root.insert(QStringLiteral("eventTotal"), parser.totalEventCount());
        root.insert(QStringLiteral("durationMs"), totalMs);
        QJsonArray taskArr;
        for (const TaskOut &o : tasks) {
            QJsonObject t;
            t.insert(QStringLiteral("id"), o.t.id);
            t.insert(QStringLiteral("name"), o.t.name);
            t.insert(QStringLiteral("prio"), o.t.prio);
            t.insert(QStringLiteral("state"), o.t.state);
            t.insert(QStringLiteral("activations"), o.t.activations);
            t.insert(QStringLiteral("execMs"), o.execMs);
            t.insert(QStringLiteral("cpu"), o.cpu);
            t.insert(QStringLiteral("hasStack"), o.t.hasStack);
            t.insert(QStringLiteral("stackSize"), static_cast<double>(o.t.stackSize));
            t.insert(QStringLiteral("stackUsage"), static_cast<double>(o.t.stackUsage));
            taskArr.append(t);
        }
        root.insert(QStringLiteral("tasks"), taskArr);
        QJsonArray evArr;
        for (const SystemViewParser::Event *ev : events) {
            QJsonObject e;
            e.insert(QStringLiteral("index"), ev->index);
            e.insert(QStringLiteral("timeMs"), ev->timestamp >= base
                                                   ? static_cast<double>(ev->timestamp - base) * msPerCycle
                                                   : 0.0);
            e.insert(QStringLiteral("context"), ev->context);
            e.insert(QStringLiteral("event"), ev->event);
            e.insert(QStringLiteral("resource"), ev->resource);
            e.insert(QStringLiteral("detail"), ev->detail);
            e.insert(QStringLiteral("kind"), ev->kind);
            evArr.append(e);
        }
        root.insert(QStringLiteral("events"), evArr);
        outStream() << QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
    } else {
        outStream() << QStringLiteral("SystemView 会话：%1\n").arg(demo ? QStringLiteral("内置演示流") : QFileInfo(filePath).fileName());
        outStream() << QStringLiteral("  描述：%1\n").arg(parser.sysDesc().isEmpty() ? QStringLiteral("—") : parser.sysDesc());
        outStream() << QStringLiteral("  CPU 频率：%1 Hz\n").arg(freq);
        outStream() << QStringLiteral("  时长：%1 ms   任务：%2   切换：%3   事件：%4\n")
                           .arg(totalMs, 0, 'f', 3)
                           .arg(tasks.size())
                           .arg(parser.switchCount())
                           .arg(parser.totalEventCount());
        outStream() << QStringLiteral("  任务：\n");
        for (const TaskOut &o : tasks) {
            QString stack = QStringLiteral("—");
            if (o.t.hasStack) {
                stack = o.t.stackUsage > 0
                            ? QStringLiteral("%1 / %2").arg(o.t.stackUsage).arg(o.t.stackSize)
                            : QString::number(o.t.stackSize);
            }
            outStream() << QStringLiteral("    %1  优先级 %2  状态 %3  激活 %4  CPU %5%  运行 %6 ms  栈 %7\n")
                               .arg(o.t.name, -18)
                               .arg(o.t.prio >= 0 ? QString::number(o.t.prio) : QStringLiteral("-"), -3)
                               .arg(o.t.state, -10)
                               .arg(o.t.activations, 5)
                               .arg(o.cpu, 0, 'f', 2)
                               .arg(o.execMs, 0, 'f', 3)
                               .arg(stack);
        }
        if (wantEvents) {
            outStream() << QStringLiteral("  事件：\n");
            for (const SystemViewParser::Event *ev : events) {
                const double tms = ev->timestamp >= base ? static_cast<double>(ev->timestamp - base) * msPerCycle : 0.0;
                outStream() << QStringLiteral("    #%1  %2 ms  %3  %4  %5  %6\n")
                                   .arg(ev->index)
                                   .arg(tms, 0, 'f', 3)
                                   .arg(ev->context, ev->event, ev->resource, ev->detail);
            }
        }
    }
    return 0;
}

// ===================== rtt：RTT 会话导出 =====================

int cmdRtt(const QStringList &args)
{
    const QString filePath = hasOpt(args, QStringLiteral("--file")) ? optValue(args, QStringLiteral("--file")) : QString();
    if (filePath.isEmpty()) {
        errStream() << QStringLiteral("错误：rtt 需要 --file <会话文件.lbrtt>") << Qt::endl;
        return 1;
    }
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        errStream() << QStringLiteral("无法读取文件：") << filePath << Qt::endl;
        return 1;
    }
    QJsonParseError perr;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &perr);
    f.close();
    if (perr.error != QJsonParseError::NoError || !doc.isObject()
            || doc.object().value(QStringLiteral("format")).toString() != QLatin1String("LBView-RTT-Session")) {
        errStream() << QStringLiteral("会话文件格式无效：") << filePath << Qt::endl;
        return 1;
    }
    const QJsonObject root = doc.object();
    const QJsonArray rows = root.value(QStringLiteral("rows")).toArray();

    const bool hasChannel = hasOpt(args, QStringLiteral("--channel"));
    const int channelFilter = hasChannel ? optValue(args, QStringLiteral("--channel")).toInt() : -9999;
    const bool json = hasFlag(args, QStringLiteral("--json"))
                      || optValue(args, QStringLiteral("--format"), QStringLiteral("text")).toLower() == QLatin1String("json");

    auto tagFor = [](int c) {
        if (c >= 0)
            return QStringLiteral("CH%1").arg(c);
        if (c == -2)
            return QStringLiteral("TX");
        if (c == -1)
            return QStringLiteral("SYS");
        return QStringLiteral("LOG");
    };

    QString out;
    int shown = 0;
    if (json) {
        QJsonObject obj;
        obj.insert(QStringLiteral("format"), QStringLiteral("LBView-RTT-Session"));
        obj.insert(QStringLiteral("encoding"), root.value(QStringLiteral("encoding")).toInt());
        QJsonArray arr;
        for (const QJsonValue &v : rows) {
            const QJsonObject r = v.toObject();
            const int ch = r.value(QStringLiteral("c")).toInt(-1);
            if (hasChannel && ch != channelFilter)
                continue;
            QJsonObject o;
            o.insert(QStringLiteral("channel"), ch);
            o.insert(QStringLiteral("tag"), tagFor(ch));
            o.insert(QStringLiteral("time"), r.value(QStringLiteral("t")).toString());
            o.insert(QStringLiteral("level"), r.value(QStringLiteral("l")).toInt());
            o.insert(QStringLiteral("text"), r.value(QStringLiteral("x")).toString());
            arr.append(o);
            ++shown;
        }
        obj.insert(QStringLiteral("rows"), arr);
        out = QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    } else {
        for (const QJsonValue &v : rows) {
            const QJsonObject r = v.toObject();
            const int ch = r.value(QStringLiteral("c")).toInt(-1);
            if (hasChannel && ch != channelFilter)
                continue;
            out += QStringLiteral("[%1] [%2] %3\n")
                       .arg(r.value(QStringLiteral("t")).toString(), tagFor(ch),
                            r.value(QStringLiteral("x")).toString());
            ++shown;
        }
    }

    const QString outPath = hasOpt(args, QStringLiteral("--out")) ? optValue(args, QStringLiteral("--out")) : QString();
    if (!outPath.isEmpty()) {
        QFile of(outPath);
        if (!of.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            errStream() << QStringLiteral("无法写入文件：") << outPath << Qt::endl;
            return 1;
        }
        of.write(out.toUtf8());
        of.close();
    } else {
        outStream() << out;
    }
    errStream() << QStringLiteral("会话 %1：输出 %2 / 共 %3 行").arg(QFileInfo(filePath).fileName()).arg(shown).arg(rows.size()) << Qt::endl;
    return 0;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("lbview-cli"));
    app.setOrganizationName(QStringLiteral("LBView"));

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    std::signal(SIGINT, onSigInt);

    const QStringList args = app.arguments();
    if (args.size() < 2) {
        printHelp();
        return 1;
    }
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("help") || cmd == QLatin1String("--help") || cmd == QLatin1String("-h")) {
        printHelp();
        return 0;
    }
    if (cmd == QLatin1String("ports") || cmd == QLatin1String("list-ports")) {
        const int rc = cmdPorts();
        outStream().flush();
        return rc;
    }
    if (cmd == QLatin1String("monitor")) {
        const int rc = cmdMonitor(args, args.size() > 2 ? args.at(2) : QString());
        outStream().flush();
        errStream().flush();
        return rc;
    }
    if (cmd == QLatin1String("decode")) {
        const int rc = cmdDecode(args);
        outStream().flush();
        errStream().flush();
        return rc;
    }
    if (cmd == QLatin1String("xmodem-send") || cmd == QLatin1String("xmodem-recv")
            || cmd == QLatin1String("ymodem-send") || cmd == QLatin1String("ymodem-recv")) {
        const bool send = cmd.endsWith(QLatin1String("-send"));
        const bool ymodem = cmd.startsWith(QLatin1String("ymodem"));
        const int rc = cmdTransfer(args, args.size() > 2 ? args.at(2) : QString(), send, ymodem);
        outStream().flush();
        errStream().flush();
        return rc;
    }
    if (cmd == QLatin1String("logic")) {
        const int rc = cmdLogic(args);
        outStream().flush();
        errStream().flush();
        return rc;
    }
    if (cmd == QLatin1String("sv")) {
        const int rc = cmdSv(args);
        outStream().flush();
        errStream().flush();
        return rc;
    }
    if (cmd == QLatin1String("rtt")) {
        const int rc = cmdRtt(args);
        outStream().flush();
        errStream().flush();
        return rc;
    }

    errStream() << QStringLiteral("未知命令：") << cmd << Qt::endl;
    printHelp();
    return 1;
}
