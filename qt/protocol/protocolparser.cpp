#include "protocolparser.h"

#include <QVariantMap>
#include <QRegularExpression>
#include <QJSEngine>
#include <QFile>
#include <QFileInfo>

namespace {

QString hexByte(int value)
{
    return QStringLiteral("0x") + QStringLiteral("%1").arg(value, 2, 16, QLatin1Char('0')).toUpper();
}

// 解析宽松 HEX（允许空格 / 逗号 / 分号 / 0x 前缀），失败时给出中文原因
bool parseLooseHex(const QString &text, QByteArray *out, QString *error)
{
    QString s = text;
    s.remove(QRegularExpression(QStringLiteral("0[xX]")));
    s.remove(QRegularExpression(QStringLiteral("[\\s,;:_-]")));
    if (!QRegularExpression(QStringLiteral("^[0-9a-fA-F]*$")).match(s).hasMatch()) {
        *error = QStringLiteral("HEX 数据包含非法字符");
        return false;
    }
    if (s.size() % 2 != 0) {
        *error = QStringLiteral("HEX 位数必须为偶数");
        return false;
    }
    *out = QByteArray::fromHex(s.toLatin1());
    return true;
}

// 解析整数（支持十进制与 0x 十六进制）
bool parseNumberToken(const QString &token, int *value)
{
    QString t = token.trimmed();
    if (t.isEmpty())
        return false;
    bool ok = false;
    int v = 0;
    if (t.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive))
        v = t.mid(2).toInt(&ok, 16);
    else
        v = t.toInt(&ok, 10);
    if (!ok)
        return false;
    *value = v;
    return true;
}

QVariantMap frameResult(bool ok, const QByteArray &wire, const QString &preview,
                        int bytes, const QString &error)
{
    QVariantMap m;
    m.insert(QStringLiteral("ok"), ok);
    m.insert(QStringLiteral("wireHex"), ok ? ProtocolParser::hexString(wire) : QString());
    m.insert(QStringLiteral("preview"), ok ? preview : QString());
    m.insert(QStringLiteral("bytes"), ok ? bytes : 0);
    m.insert(QStringLiteral("error"), ok ? QString() : error);
    return m;
}

} // namespace

ProtocolParser::ProtocolParser(QObject *parent)
    : QObject(parent)
{
}

ProtocolParser::~ProtocolParser()
{
    teardownScript();
}

void ProtocolParser::teardownScript()
{
    if (m_js) {
        delete m_js;
        m_js = nullptr;
    }
    m_scriptDecode = QJSValue();
    m_scriptReady = false;
}

void ProtocolParser::setScriptStatus(const QString &status)
{
    if (m_scriptStatus == status)
        return;
    m_scriptStatus = status;
    emit scriptStatusChanged();
}

void ProtocolParser::setScriptPath(const QString &path)
{
    if (m_scriptPath == path)
        return;
    m_scriptPath = path;
    if (m_format == 3)
        reloadScript();
    emit configChanged();
}

bool ProtocolParser::loadScript(const QString &path)
{
    m_scriptPath = path;
    emit configChanged();
    reloadScript();
    return m_scriptReady;
}

void ProtocolParser::reloadScript()
{
    teardownScript();
    if (m_scriptPath.trimmed().isEmpty()) {
        setScriptStatus(QStringLiteral("未选择脚本"));
        return;
    }
    QFile file(m_scriptPath);
    if (!file.open(QIODevice::ReadOnly)) {
        setScriptStatus(QStringLiteral("无法打开脚本：%1").arg(QFileInfo(m_scriptPath).fileName()));
        return;
    }
    const QString source = QString::fromUtf8(file.readAll());
    file.close();

    QJSEngine *js = new QJSEngine();
    static const char *kHelpers = R"JS(
var lb = {
  hex: function(b){ var s=[]; for (var i=0;i<b.length;i++){ var h=(b[i]&255).toString(16).toUpperCase(); s.push(h.length<2?'0'+h:h); } return s.join(' '); },
  bytes: function(str){ var out=[]; var s=String(str).replace(/0x/ig,'').replace(/[^0-9a-fA-F]/g,''); for (var i=0;i+1<s.length;i+=2) out.push(parseInt(s.substr(i,2),16)); return out; },
  crc8: function(b){ var c=0; for (var i=0;i<b.length;i++){ c^=(b[i]&255); for (var k=0;k<8;k++) c=(c&128)?(((c<<1)^7)&255):((c<<1)&255); } return c&255; },
  crc16: function(b){ var c=0xFFFF; for (var i=0;i<b.length;i++){ c^=(b[i]&255); for (var k=0;k<8;k++) c=(c&1)?((c>>1)^0xA001):(c>>1); } return c&0xFFFF; },
  crc32: function(b){ var c=0xFFFFFFFF; for (var i=0;i<b.length;i++){ c^=(b[i]&255); for (var k=0;k<8;k++) c=(c&1)?((c>>>1)^0xEDB88320):(c>>>1); } return (c^0xFFFFFFFF)>>>0; },
  lrc: function(b){ var s=0; for (var i=0;i<b.length;i++) s=(s+(b[i]&255))&255; return ((~s)+1)&255; },
  u16be: function(b,o){ return ((b[o]&255)<<8)|(b[o+1]&255); },
  u16le: function(b,o){ return (b[o]&255)|((b[o+1]&255)<<8); },
  u32be: function(b,o){ return ((b[o]&255)*16777216)+((b[o+1]&255)<<16)+((b[o+2]&255)<<8)+(b[o+3]&255); },
  u32le: function(b,o){ return (b[o]&255)+((b[o+1]&255)<<8)+((b[o+2]&255)<<16)+((b[o+3]&255)*16777216); }
};
)JS";
    const QJSValue helperRes = js->evaluate(QString::fromLatin1(kHelpers), QStringLiteral("lb_helpers.js"));
    const QJSValue helperObj = js->globalObject().property(QStringLiteral("lb"));
    if (helperRes.isError() || !helperObj.isObject()) {
        setScriptStatus(QStringLiteral("脚本助手初始化失败：%1").arg(helperRes.toString()));
        delete js;
        return;
    }

    const QJSValue res = js->evaluate(source, m_scriptPath);
    if (res.isError()) {
        setScriptStatus(QStringLiteral("脚本错误：%1").arg(res.toString()));
        delete js;
        return;
    }
    const QJSValue initFn = js->globalObject().property(QStringLiteral("init"));
    if (initFn.isCallable()) {
        const QJSValue ir = initFn.call();
        if (ir.isError()) {
            setScriptStatus(QStringLiteral("init() 错误：%1").arg(ir.toString()));
            delete js;
            return;
        }
    }
    const QJSValue decodeFn = js->globalObject().property(QStringLiteral("decode"));
    if (!decodeFn.isCallable()) {
        setScriptStatus(QStringLiteral("脚本缺少 decode(bytes) 函数"));
        delete js;
        return;
    }
    m_js = js;
    m_scriptDecode = decodeFn;
    m_scriptReady = true;
    setScriptStatus(QStringLiteral("已加载：%1").arg(QFileInfo(m_scriptPath).fileName()));
}

void ProtocolParser::processScript(const QByteArray &data)
{
    if (!m_scriptReady || !m_js || !m_scriptDecode.isCallable())
        return;
    QJSValue arr = m_js->newArray(uint(data.size()));
    for (int i = 0; i < data.size(); ++i)
        arr.setProperty(uint(i), int(static_cast<quint8>(data.at(i))));
    QJSValueList args;
    args.append(arr);
    const QJSValue ret = m_scriptDecode.call(args);
    if (ret.isError()) {
        QString msg = ret.toString();
        if (msg.size() > 240)
            msg = msg.left(240) + QStringLiteral("…");
        setScriptStatus(QStringLiteral("decode() 错误：%1").arg(msg));
        return;
    }
    handleScriptResult(ret);
}

void ProtocolParser::handleScriptResult(const QJSValue &ret)
{
    auto emitOne = [this](const QJSValue &v) {
        if (v.isNull() || v.isUndefined())
            return;
        if (v.isString()) {
            m_model.appendFrame(QString(), v.toString(), true, QVariantList());
            return;
        }
        if (!v.isObject())
            return;
        const QString summary = v.property(QStringLiteral("summary")).toString();
        const QString rawHex = v.property(QStringLiteral("rawHex")).toString();
        bool valid = true;
        if (!v.property(QStringLiteral("ok")).isUndefined())
            valid = v.property(QStringLiteral("ok")).toBool();
        else if (!v.property(QStringLiteral("valid")).isUndefined())
            valid = v.property(QStringLiteral("valid")).toBool();
        QVariantList fields;
        const QJSValue fv = v.property(QStringLiteral("fields"));
        if (fv.isArray()) {
            const int n = fv.property(QStringLiteral("length")).toInt();
            for (int i = 0; i < n; ++i) {
                const QJSValue fo = fv.property(uint(i));
                if (!fo.isObject())
                    continue;
                QVariantMap f;
                f.insert(QStringLiteral("label"), fo.property(QStringLiteral("label")).toString());
                QString val;
                if (!fo.property(QStringLiteral("value")).isUndefined())
                    val = fo.property(QStringLiteral("value")).toString();
                else if (!fo.property(QStringLiteral("hex")).isUndefined())
                    val = fo.property(QStringLiteral("hex")).toString();
                f.insert(QStringLiteral("hex"), val);
                QString tone = fo.property(QStringLiteral("tone")).toString();
                if (tone.isEmpty())
                    tone = QStringLiteral("data");
                f.insert(QStringLiteral("tone"), tone);
                fields.append(f);
            }
        }
        m_model.appendFrame(rawHex, summary.isEmpty() ? QStringLiteral("脚本帧") : summary, valid, fields);
    };

    if (ret.isArray()) {
        const int n = ret.property(QStringLiteral("length")).toInt();
        for (int i = 0; i < n; ++i)
            emitOne(ret.property(uint(i)));
    } else {
        emitOne(ret);
    }
}

QString ProtocolParser::hexString(const QByteArray &bytes)
{
    QString out;
    out.reserve(bytes.size() * 3);
    for (int i = 0; i < bytes.size(); ++i) {
        if (i > 0) out += QLatin1Char(' ');
        out += QStringLiteral("%1").arg(static_cast<quint8>(bytes.at(i)), 2, 16, QLatin1Char('0')).toUpper();
    }
    return out;
}

QByteArray ProtocolParser::parseHex(const QString &text)
{
    QString hex = text;
    hex.remove(QRegularExpression(QStringLiteral("[^0-9a-fA-F]")));
    if (hex.size() % 2 != 0)
        hex.chop(1);
    return QByteArray::fromHex(hex.toLatin1());
}

QByteArray ProtocolParser::computeCrc(const QByteArray &data, int crcType)
{
    if (crcType == 1) {
        quint8 crc = 0;
        for (const char c : data) {
            crc ^= static_cast<quint8>(c);
            for (int i = 0; i < 8; ++i)
                crc = (crc & 0x80) ? static_cast<quint8>((crc << 1) ^ 0x07) : static_cast<quint8>(crc << 1);
        }
        return QByteArray(1, static_cast<char>(crc));
    }

    if (crcType == 2) {
        quint16 crc = 0xFFFF;
        for (const char c : data) {
            crc ^= static_cast<quint8>(c);
            for (int i = 0; i < 8; ++i)
                crc = (crc & 1) ? static_cast<quint16>((crc >> 1) ^ 0xA001) : static_cast<quint16>(crc >> 1);
        }
        QByteArray out;
        out.append(static_cast<char>(crc & 0xFF));
        out.append(static_cast<char>((crc >> 8) & 0xFF));
        return out;
    }

    if (crcType == 3) {
        quint32 crc = 0xFFFFFFFF;
        for (const char c : data) {
            crc ^= static_cast<quint8>(c);
            for (int i = 0; i < 8; ++i)
                crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
        crc ^= 0xFFFFFFFF;
        QByteArray out;
        for (int i = 0; i < 4; ++i)
            out.append(static_cast<char>((crc >> (8 * i)) & 0xFF));
        return out;
    }

    return {};
}

QVariantMap ProtocolParser::makeField(const QString &label, const QByteArray &bytes, const QString &tone)
{
    QVariantMap map;
    map.insert(QStringLiteral("label"), label);
    map.insert(QStringLiteral("hex"), hexString(bytes));
    map.insert(QStringLiteral("tone"), tone);
    return map;
}

void ProtocolParser::setFormat(int value)
{
    value = qBound(0, value, 3);
    if (m_format == value)
        return;
    m_format = value;
    m_buffer.clear();
    if (m_format == 3 && !m_scriptPath.isEmpty() && !m_scriptReady)
        reloadScript();
    emit configChanged();
}

void ProtocolParser::setHeaderHex(const QString &value)
{
    if (m_headerHex == value)
        return;
    m_headerHex = value;
    m_buffer.clear();
    emit configChanged();
}

void ProtocolParser::setTailHex(const QString &value)
{
    if (m_tailHex == value)
        return;
    m_tailHex = value;
    m_buffer.clear();
    emit configChanged();
}

void ProtocolParser::setLengthPos(int value)
{
    value = qBound(0, value, 64);
    if (m_lengthPos == value)
        return;
    m_lengthPos = value;
    m_buffer.clear();
    emit configChanged();
}

void ProtocolParser::setLengthBytes(int value)
{
    value = qBound(1, value, 4);
    if (m_lengthBytes == value)
        return;
    m_lengthBytes = value;
    m_buffer.clear();
    emit configChanged();
}

void ProtocolParser::setCrcType(int value)
{
    value = qBound(0, value, 3);
    if (m_crcType == value)
        return;
    m_crcType = value;
    m_buffer.clear();
    emit configChanged();
}

QString ProtocolParser::formatName() const
{
    switch (m_format) {
    case 1: return QStringLiteral("Modbus RTU");
    case 2: return QStringLiteral("Modbus ASCII");
    case 3: return QStringLiteral("自定义脚本");
    default: return QStringLiteral("自定义帧");
    }
}

void ProtocolParser::feed(const QByteArray &data)
{
    if (data.isEmpty())
        return;
    if (m_format == 3) {
        processScript(data);
        return;
    }
    m_buffer += data;
    if (m_buffer.size() > 65536)
        m_buffer = m_buffer.right(65536);

    if (m_format == 0)
        processCustom();
    else if (m_format == 1)
        processRtu(false);
    else
        processAscii(false);
}

void ProtocolParser::flush()
{
    if (m_format == 0) {
        processCustom();
    } else if (m_format == 1) {
        processRtu(true);
    } else if (m_format == 2) {
        processAscii(true);
    } else if (m_scriptReady && m_js) {
        const QJSValue fl = m_js->globalObject().property(QStringLiteral("flush"));
        if (fl.isCallable()) {
            const QJSValue ret = fl.call();
            if (ret.isError())
                setScriptStatus(QStringLiteral("flush() 错误：%1").arg(ret.toString()));
            else
                handleScriptResult(ret);
        }
    }
}

void ProtocolParser::clear()
{
    m_buffer.clear();
    m_model.clear();
}

void ProtocolParser::clearBuffer()
{
    m_buffer.clear();
}

void ProtocolParser::addFrame(const QByteArray &frame, const QString &summary, bool valid,
                              const QVariantList &fields)
{
    m_model.appendFrame(hexString(frame), summary, valid, fields);
}

void ProtocolParser::processCustom()
{
    const QByteArray header = parseHex(m_headerHex);
    const QByteArray tail = parseHex(m_tailHex);
    const int crcLen = m_crcType == 1 ? 1 : (m_crcType == 2 ? 2 : (m_crcType == 3 ? 4 : 0));
    const int lenPos = qMax(0, m_lengthPos);
    const int lenBytes = qBound(1, m_lengthBytes, 4);

    for (;;) {
        if (!header.isEmpty()) {
            const int pos = m_buffer.indexOf(header);
            if (pos < 0) {
                if (m_buffer.size() >= header.size())
                    m_buffer = m_buffer.right(header.size() - 1);
                break;
            }
            if (pos > 0)
                m_buffer.remove(0, pos);
        }

        if (m_buffer.size() < lenPos + lenBytes)
            break;

        quint32 payloadLen = 0;
        for (int i = 0; i < lenBytes; ++i)
            payloadLen = (payloadLen << 8) | static_cast<quint8>(m_buffer.at(lenPos + i));

        if (payloadLen > 65535) {
            m_buffer.remove(0, 1);
            continue;
        }

        const int payloadStart = lenPos + lenBytes;
        const int total = payloadStart + static_cast<int>(payloadLen) + crcLen + tail.size();
        if (total <= 0 || total > 131072) {
            m_buffer.remove(0, 1);
            continue;
        }
        if (m_buffer.size() < total)
            break;

        const QByteArray frame = m_buffer.left(total);
        if (!tail.isEmpty() && !frame.endsWith(tail)) {
            m_buffer.remove(0, 1);
            continue;
        }

        bool crcOk = true;
        if (crcLen > 0) {
            const QByteArray covered = frame.left(payloadStart + static_cast<int>(payloadLen));
            const QByteArray expected = frame.mid(payloadStart + static_cast<int>(payloadLen), crcLen);
            crcOk = (computeCrc(covered, m_crcType) == expected);
        }

        QVariantList fields;
        if (!header.isEmpty())
            fields.append(makeField(QStringLiteral("帧头"), header, QStringLiteral("header")));
        fields.append(makeField(QStringLiteral("长度"), frame.mid(lenPos, lenBytes), QStringLiteral("length")));
        if (payloadLen > 0)
            fields.append(makeField(QStringLiteral("数据"), frame.mid(payloadStart, static_cast<int>(payloadLen)), QStringLiteral("data")));
        if (crcLen > 0) {
            fields.append(makeField(crcOk ? QStringLiteral("CRC OK") : QStringLiteral("CRC ERR"),
                                    frame.mid(payloadStart + static_cast<int>(payloadLen), crcLen),
                                    crcOk ? QStringLiteral("crc") : QStringLiteral("error")));
        }
        if (!tail.isEmpty())
            fields.append(makeField(QStringLiteral("帧尾"), tail, QStringLiteral("tail")));

        QString summary = QStringLiteral("%1 · 长度 %2").arg(formatName()).arg(payloadLen);
        if (crcLen > 0)
            summary += crcOk ? QStringLiteral(" · CRC 校验通过") : QStringLiteral(" · CRC 校验失败");
        else
            summary += QStringLiteral(" · 无 CRC");

        addFrame(frame, summary, crcOk, fields);
        m_buffer.remove(0, total);
    }
}

void ProtocolParser::processRtu(bool flush)
{
    if (m_buffer.isEmpty())
        return;

    auto crcValid = [](const QByteArray &frame) {
        return frame.size() >= 4 && computeCrc(frame.left(frame.size() - 2), 2) == frame.right(2);
    };

    for (;;) {
        int frameLen = -1;
        const int maxScan = qMin(m_buffer.size(), 256);
        for (int len = 4; len <= maxScan; ++len) {
            if (crcValid(m_buffer.left(len))) {
                frameLen = len;
                break;
            }
        }

        if (frameLen > 0) {
            const QByteArray frame = m_buffer.left(frameLen);
            m_buffer.remove(0, frameLen);
            const int addr = static_cast<quint8>(frame.at(0));
            const int func = static_cast<quint8>(frame.at(1));
            const QByteArray data = frame.mid(2, frame.size() - 4);

            QVariantList fields;
            fields.append(makeField(QStringLiteral("地址"), frame.left(1), QStringLiteral("addr")));
            fields.append(makeField(QStringLiteral("功能码"), frame.mid(1, 1), QStringLiteral("func")));
            fields.append(makeField(QStringLiteral("数据"), data, QStringLiteral("data")));
            fields.append(makeField(QStringLiteral("CRC OK"), frame.right(2), QStringLiteral("crc")));

            const QString summary = QStringLiteral("Modbus RTU · 从站 %1 · 功能码 %2 · 数据 %3 字节 · CRC 校验通过")
                .arg(hexByte(addr)).arg(hexByte(func)).arg(data.size());
            addFrame(frame, summary, true, fields);
            continue;
        }

        if (!flush)
            break;

        if (m_buffer.size() >= 4) {
            const QByteArray frame = m_buffer;
            m_buffer.clear();
            const int addr = static_cast<quint8>(frame.at(0));
            const int func = static_cast<quint8>(frame.at(1));
            const QByteArray data = frame.mid(2, frame.size() - 4);

            QVariantList fields;
            fields.append(makeField(QStringLiteral("地址"), frame.left(1), QStringLiteral("addr")));
            fields.append(makeField(QStringLiteral("功能码"), frame.mid(1, 1), QStringLiteral("func")));
            fields.append(makeField(QStringLiteral("数据"), data, QStringLiteral("data")));
            fields.append(makeField(QStringLiteral("CRC ERR"), frame.right(2), QStringLiteral("error")));

            const QString summary = QStringLiteral("Modbus RTU · 从站 %1 · 功能码 %2 · CRC 校验失败")
                .arg(hexByte(addr)).arg(hexByte(func));
            addFrame(frame, summary, false, fields);
        } else {
            m_buffer.clear();
        }
        break;
    }
}

void ProtocolParser::processAscii(bool flush)
{
    Q_UNUSED(flush);
    for (;;) {
        const int colon = m_buffer.indexOf(':');
        if (colon < 0) {
            if (m_buffer.size() > 1)
                m_buffer = m_buffer.right(1);
            break;
        }
        if (colon > 0)
            m_buffer.remove(0, colon);

        const int nl = m_buffer.indexOf('\n');
        if (nl < 0)
            break;

        QByteArray line = m_buffer.left(nl);
        m_buffer.remove(0, nl + 1);
        if (line.endsWith('\r'))
            line.chop(1);

        const QByteArray hexPart = line.mid(1);
        QString hex = QString::fromLatin1(hexPart);
        hex.remove(QRegularExpression(QStringLiteral("[^0-9a-fA-F]")));
        if (hex.size() < 6 || hex.size() % 2 != 0)
            continue;

        const QByteArray bytes = QByteArray::fromHex(hex.toLatin1());
        const quint8 lrcStored = static_cast<quint8>(bytes.at(bytes.size() - 1));
        quint8 sum = 0;
        for (int i = 0; i < bytes.size() - 1; ++i)
            sum = static_cast<quint8>(sum + static_cast<quint8>(bytes.at(i)));
        const quint8 lrcCalc = static_cast<quint8>(static_cast<quint8>(~sum) + 1);
        const bool ok = (lrcCalc == lrcStored);

        const int addr = static_cast<quint8>(bytes.at(0));
        const int func = static_cast<quint8>(bytes.at(1));
        const QByteArray data = bytes.mid(2, bytes.size() - 3);

        QVariantList fields;
        fields.append(makeField(QStringLiteral("地址"), bytes.left(1), QStringLiteral("addr")));
        fields.append(makeField(QStringLiteral("功能码"), bytes.mid(1, 1), QStringLiteral("func")));
        fields.append(makeField(QStringLiteral("数据"), data, QStringLiteral("data")));
        fields.append(makeField(ok ? QStringLiteral("LRC OK") : QStringLiteral("LRC ERR"), bytes.right(1),
                                ok ? QStringLiteral("crc") : QStringLiteral("error")));

        const QString summary = QStringLiteral("Modbus ASCII · 从站 %1 · 功能码 %2 · 数据 %3 字节 · LRC %4")
            .arg(hexByte(addr)).arg(hexByte(func)).arg(data.size())
            .arg(ok ? QStringLiteral("校验通过") : QStringLiteral("校验失败"));

        m_model.appendFrame(QStringLiteral(":") + QString::fromLatin1(hexPart), summary, ok, fields);
    }
}

// ===================== 组帧发送 =====================

QVariantMap ProtocolParser::buildCustomFrame(const QString &payloadHex) const
{
    QByteArray header;
    QByteArray tail;
    QString err;
    if (!parseLooseHex(m_headerHex, &header, &err))
        return frameResult(false, {}, {}, 0, QStringLiteral("帧头：") + err);
    if (!parseLooseHex(m_tailHex, &tail, &err))
        return frameResult(false, {}, {}, 0, QStringLiteral("帧尾：") + err);
    QByteArray payload;
    if (!parseLooseHex(payloadHex, &payload, &err))
        return frameResult(false, {}, {}, 0, err);

    const int lenPos = qMax(0, m_lengthPos);
    const int lenBytes = qBound(1, m_lengthBytes, 4);
    if (header.size() > lenPos)
        return frameResult(false, {}, {}, 0, QStringLiteral("长度字段位置(%1)不能小于帧头长度(%2)").arg(lenPos).arg(header.size()));
    if (lenBytes < 4) {
        const quint32 limit = (1u << (8 * lenBytes)) - 1u;
        if (static_cast<quint32>(payload.size()) > limit)
            return frameResult(false, {}, {}, 0, QStringLiteral("数据长度超出 %1 字节长度字段范围").arg(lenBytes));
    }

    QByteArray frame = header;
    while (frame.size() < lenPos)
        frame.append('\0');
    const quint32 plen = static_cast<quint32>(payload.size());
    for (int i = lenBytes - 1; i >= 0; --i)
        frame.append(static_cast<char>((plen >> (8 * i)) & 0xFFu));
    frame += payload;
    if (m_crcType != 0)
        frame += computeCrc(frame, m_crcType);
    frame += tail;

    if (frame.isEmpty())
        return frameResult(false, {}, {}, 0, QStringLiteral("帧内容为空"));
    const QString hex = hexString(frame);
    return frameResult(true, frame, hex, frame.size(), {});
}

QVariantMap ProtocolParser::buildModbusFrame(int slave, int func, int startAddr, int quantity,
                                             const QString &valuesText) const
{
    if (slave < 1 || slave > 247)
        return frameResult(false, {}, {}, 0, QStringLiteral("从站地址范围 1–247"));
    if (func != 3 && func != 4 && func != 6 && func != 16)
        return frameResult(false, {}, {}, 0, QStringLiteral("不支持的功能码（支持 03/04/06/16）"));
    if (startAddr < 0 || startAddr > 0xFFFF)
        return frameResult(false, {}, {}, 0, QStringLiteral("起始地址范围 0–65535"));

    QVector<int> values;
    const QString trimmed = valuesText.trimmed();
    if (!trimmed.isEmpty()) {
        const QStringList tokens = trimmed.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
        for (const QString &tok : tokens) {
            int v = 0;
            if (!parseNumberToken(tok, &v))
                return frameResult(false, {}, {}, 0, QStringLiteral("写入值“%1”格式无效").arg(tok));
            if (v < 0 || v > 0xFFFF)
                return frameResult(false, {}, {}, 0, QStringLiteral("写入值“%1”超出 0–65535").arg(tok));
            values.append(v);
        }
    }

    auto appendBe16 = [](QByteArray &b, int v) {
        b.append(static_cast<char>((v >> 8) & 0xFF));
        b.append(static_cast<char>(v & 0xFF));
    };

    QByteArray pdu;
    pdu.append(static_cast<char>(slave));
    pdu.append(static_cast<char>(func));
    if (func == 3 || func == 4) {
        if (quantity < 1 || quantity > 125)
            return frameResult(false, {}, {}, 0, QStringLiteral("读取数量范围 1–125"));
        appendBe16(pdu, startAddr);
        appendBe16(pdu, quantity);
    } else if (func == 6) {
        if (values.size() != 1)
            return frameResult(false, {}, {}, 0, QStringLiteral("写单个寄存器需要且只能填写 1 个值"));
        appendBe16(pdu, startAddr);
        appendBe16(pdu, values.at(0));
    } else {
        if (values.isEmpty() || values.size() > 123)
            return frameResult(false, {}, {}, 0, QStringLiteral("写多个寄存器需要 1–123 个值"));
        appendBe16(pdu, startAddr);
        appendBe16(pdu, values.size());
        pdu.append(static_cast<char>(values.size() * 2));
        for (int v : values)
            appendBe16(pdu, v);
    }

    if (m_format == 2) {
        // Modbus ASCII：':' + 大写 HEX + LRC + CRLF
        quint8 sum = 0;
        for (const char c : pdu)
            sum = static_cast<quint8>(sum + static_cast<quint8>(c));
        const quint8 lrc = static_cast<quint8>(static_cast<quint8>(~sum) + 1);
        QByteArray hex = pdu.toHex().toUpper();
        hex.append(QStringLiteral("%1").arg(lrc, 2, 16, QLatin1Char('0')).toUpper().toLatin1());
        const QByteArray ascii = QByteArrayLiteral(":") + hex + QByteArrayLiteral("\r\n");
        QByteArray shown = QByteArrayLiteral(":") + hex + QByteArrayLiteral("\\r\\n");
        return frameResult(true, ascii, QString::fromLatin1(shown), ascii.size(), {});
    }

    // Modbus RTU：CRC-16（小端）
    const QByteArray frame = pdu + computeCrc(pdu, 2);
    const QString hex = hexString(frame);
    return frameResult(true, frame, hex, frame.size(), {});
}
