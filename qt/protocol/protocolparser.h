#pragma once

#include <QObject>
#include <QByteArray>
#include <QString>
#include <QVariantMap>
#include <QJSValue>
#include "protocollogmodel.h"

class QJSEngine;

class ProtocolParser : public QObject
{
    Q_OBJECT

    Q_PROPERTY(int format READ format WRITE setFormat NOTIFY configChanged)
    Q_PROPERTY(QString headerHex READ headerHex WRITE setHeaderHex NOTIFY configChanged)
    Q_PROPERTY(QString tailHex READ tailHex WRITE setTailHex NOTIFY configChanged)
    Q_PROPERTY(int lengthPos READ lengthPos WRITE setLengthPos NOTIFY configChanged)
    Q_PROPERTY(int lengthBytes READ lengthBytes WRITE setLengthBytes NOTIFY configChanged)
    Q_PROPERTY(int crcType READ crcType WRITE setCrcType NOTIFY configChanged)
    Q_PROPERTY(QString formatName READ formatName NOTIFY configChanged)
    Q_PROPERTY(QString scriptPath READ scriptPath WRITE setScriptPath NOTIFY configChanged)
    Q_PROPERTY(QString scriptStatus READ scriptStatus NOTIFY scriptStatusChanged)
    Q_PROPERTY(ProtocolLogModel* model READ model CONSTANT)

public:
    explicit ProtocolParser(QObject *parent = nullptr);
    ~ProtocolParser() override;

    int format() const { return m_format; }
    void setFormat(int value);
    QString headerHex() const { return m_headerHex; }
    void setHeaderHex(const QString &value);
    QString tailHex() const { return m_tailHex; }
    void setTailHex(const QString &value);
    int lengthPos() const { return m_lengthPos; }
    void setLengthPos(int value);
    int lengthBytes() const { return m_lengthBytes; }
    void setLengthBytes(int value);
    int crcType() const { return m_crcType; }
    void setCrcType(int value);
    QString formatName() const;
    QString scriptPath() const { return m_scriptPath; }
    void setScriptPath(const QString &path);
    QString scriptStatus() const { return m_scriptStatus; }
    ProtocolLogModel *model() { return &m_model; }

    void feed(const QByteArray &data);
    void flush();
    Q_INVOKABLE void clear();
    // 自定义解码脚本（协议插件）：加载 .js 并立即生效；脚本需定义 decode(bytes)
    Q_INVOKABLE bool loadScript(const QString &path);
    Q_INVOKABLE void reloadScript();
    Q_INVOKABLE void clearBuffer();

    // 组帧发送：自定义帧按当前帧头/长度位置/长度字节数/CRC/帧尾配置生成完整帧。
    // 返回 { ok, wireHex（实际发送字节的 HEX）, preview（显示文本）, bytes（字节数）, error }。
    Q_INVOKABLE QVariantMap buildCustomFrame(const QString &payloadHex) const;
    // Modbus 组帧：func = 3/4（读保持/输入寄存器）、6（写单个）、16（写多个）；
    // 当前 format 为 Modbus ASCII 时生成 ':…CRLF'，否则生成 RTU + CRC16。
    Q_INVOKABLE QVariantMap buildModbusFrame(int slave, int func, int startAddr, int quantity,
                                             const QString &valuesText) const;

    static QByteArray computeCrc(const QByteArray &data, int crcType);
    static QString hexString(const QByteArray &bytes);

signals:
    void configChanged();
    void scriptStatusChanged();

private:
    void processCustom();
    void processRtu(bool flush);
    void processAscii(bool flush);
    void processScript(const QByteArray &data);
    void handleScriptResult(const QJSValue &ret);
    void teardownScript();
    void setScriptStatus(const QString &status);
    void addFrame(const QByteArray &frame, const QString &summary, bool valid,
                  const QVariantList &fields);
    static QVariantMap makeField(const QString &label, const QByteArray &bytes, const QString &tone);
    static QByteArray parseHex(const QString &text);

    int m_format = 0; // 0 custom, 1 modbus-rtu, 2 modbus-ascii
    QString m_headerHex = QStringLiteral("AA 55");
    QString m_tailHex = QStringLiteral("55 AA");
    int m_lengthPos = 2;
    int m_lengthBytes = 1;
    int m_crcType = 2; // 0 none, 1 crc8, 2 crc16, 3 crc32
    QByteArray m_buffer;
    ProtocolLogModel m_model;
    QJSEngine *m_js = nullptr;
    QJSValue m_scriptDecode;
    bool m_scriptReady = false;
    QString m_scriptPath;
    QString m_scriptStatus = QStringLiteral("未加载脚本");
};
