#pragma once

#include <QObject>
#include <QSerialPort>
#include <QTimer>
#include <QUrl>
#include <QString>
#include <QByteArray>
#include <QVariantMap>
#include "seriallogmodel.h"
#include "../protocol/protocolparser.h"
#include "xmodemtransfer.h"
#include "../plot/plotengine.h"

class SerialSession : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(QString portName READ portName WRITE setPortName NOTIFY portNameChanged)
    Q_PROPERTY(bool isOpen READ isOpen NOTIFY isOpenChanged)
    Q_PROPERTY(int baudRate READ baudRate WRITE setBaudRate NOTIFY configChanged)
    Q_PROPERTY(int dataBits READ dataBits WRITE setDataBits NOTIFY configChanged)
    Q_PROPERTY(int stopBits READ stopBits WRITE setStopBits NOTIFY configChanged)
    Q_PROPERTY(int parity READ parity WRITE setParity NOTIFY configChanged)
    Q_PROPERTY(int flowControl READ flowControl WRITE setFlowControl NOTIFY configChanged)
    Q_PROPERTY(QString configSummary READ configSummary NOTIFY configChanged)
    Q_PROPERTY(SerialLogModel* logModel READ logModel CONSTANT)
    Q_PROPERTY(ProtocolParser* protocolParser READ protocolParser CONSTANT)
    Q_PROPERTY(PlotEngine* plotEngine READ plotEngine CONSTANT)
    Q_PROPERTY(bool hexDisplay READ hexDisplay WRITE setHexDisplay NOTIFY hexDisplayChanged)
    Q_PROPERTY(bool showTimestamp READ showTimestamp WRITE setShowTimestamp NOTIFY showTimestampChanged)
    Q_PROPERTY(bool autoScroll READ autoScroll WRITE setAutoScroll NOTIFY autoScrollChanged)
    Q_PROPERTY(int encoding READ encoding WRITE setEncoding NOTIFY encodingChanged)
    Q_PROPERTY(bool hexSend READ hexSend WRITE setHexSend NOTIFY sendOptionsChanged)
    Q_PROPERTY(bool appendNewline READ appendNewline WRITE setAppendNewline NOTIFY sendOptionsChanged)
    Q_PROPERTY(int timedInterval READ timedInterval WRITE setTimedInterval NOTIFY timedIntervalChanged)
    Q_PROPERTY(bool timedActive READ timedActive NOTIFY timedActiveChanged)
    Q_PROPERTY(qint64 rxBytes READ rxBytes NOTIFY statsChanged)
    Q_PROPERTY(qint64 txBytes READ txBytes NOTIFY statsChanged)
    Q_PROPERTY(QString rxRateText READ rxRateText NOTIFY statsChanged)
    Q_PROPERTY(QString txRateText READ txRateText NOTIFY statsChanged)
    // XMODEM / YMODEM 文件传输状态
    Q_PROPERTY(bool transferActive READ transferActive NOTIFY transferChanged)
    Q_PROPERTY(QString transferTitle READ transferTitle NOTIFY transferChanged)
    Q_PROPERTY(QString transferStatus READ transferStatus NOTIFY transferChanged)
    Q_PROPERTY(double transferProgress READ transferProgress NOTIFY transferChanged)
    Q_PROPERTY(bool transferKnown READ transferKnown NOTIFY transferChanged)

public:
    explicit SerialSession(const QString &name, QObject *parent = nullptr);
    ~SerialSession() override;

    QString name() const { return m_name; }
    QString portName() const { return m_portName; }
    void setPortName(const QString &name);
    bool isOpen() const;

    int baudRate() const { return m_baudRate; }
    void setBaudRate(int value);
    int dataBits() const { return m_dataBits; }
    void setDataBits(int value);
    int stopBits() const { return m_stopBits; }
    void setStopBits(int value);
    int parity() const { return m_parity; }
    void setParity(int value);
    int flowControl() const { return m_flowControl; }
    void setFlowControl(int value);
    QString configSummary() const;

    SerialLogModel *logModel() { return &m_model; }
    ProtocolParser *protocolParser() { return &m_protocol; }
    PlotEngine *plotEngine() { return &m_plot; }

    QVariantMap toVariantMap() const;
    void applyVariantMap(const QVariantMap &map);

    bool hexDisplay() const { return m_hexDisplay; }
    void setHexDisplay(bool value);
    bool showTimestamp() const { return m_showTimestamp; }
    void setShowTimestamp(bool value);
    bool autoScroll() const { return m_autoScroll; }
    void setAutoScroll(bool value);
    int encoding() const { return m_encoding; }
    void setEncoding(int value);
    bool hexSend() const { return m_hexSend; }
    void setHexSend(bool value);
    bool appendNewline() const { return m_appendNewline; }
    void setAppendNewline(bool value);
    int timedInterval() const { return m_timedInterval; }
    void setTimedInterval(int value);
    bool timedActive() const { return m_timedActive; }

    qint64 rxBytes() const { return m_rxBytes; }
    qint64 txBytes() const { return m_txBytes; }
    QString rxRateText() const;
    QString txRateText() const;
    bool transferActive() const { return m_xferActive; }
    QString transferTitle() const { return m_xferTitle; }
    QString transferStatus() const { return m_xferStatus; }
    double transferProgress() const { return m_xferProgress; }
    bool transferKnown() const { return m_xferKnown; }

    Q_INVOKABLE void openPort();
    Q_INVOKABLE void closePort();
    Q_INVOKABLE void sendText(const QString &text);
    // 按 HEX 字符串发送原始字节（自动忽略空格/分隔符，可用于协议组帧发送）
    Q_INVOKABLE void sendHexBytes(const QString &hex);
    Q_INVOKABLE void startTimedSend(const QString &text);
    Q_INVOKABLE void stopTimedSend();
    Q_INVOKABLE void sendFile(const QUrl &url);
    Q_INVOKABLE void saveLog(const QUrl &url);
    Q_INVOKABLE void clearLog();
    Q_INVOKABLE void loadDemoData();
    // XMODEM / YMODEM 文件传输：protocol 0 = XMODEM，1 = YMODEM
    Q_INVOKABLE void xmodemSend(const QUrl &url, int protocol);
    Q_INVOKABLE void xmodemReceive(int protocol, const QUrl &saveUrl);
    Q_INVOKABLE void cancelTransfer();

signals:
    void portNameChanged();
    void isOpenChanged();
    void configChanged();
    void hexDisplayChanged();
    void showTimestampChanged();
    void autoScrollChanged();
    void encodingChanged();
    void sendOptionsChanged();
    void timedIntervalChanged();
    void timedActiveChanged();
    void statsChanged();
    void textSent(const QString &text);
    void transferChanged();

private slots:
    void onReadyRead();
    void onFlushTimeout();
    void onRateTick();
    void onTimedTick();
    void onFileTick();
    void onSerialError(QSerialPort::SerialPortError error);
    void onTransferTick();
    void onTransferFinished(bool ok, const QString &message);

private:
    void processRxBuffer(bool flush);
    void appendRxLine(const QByteArray &raw);
    void writeText(const QString &text, bool recordHistory);
    void writeBytes(const QByteArray &bytes, const QString &displayText);
    void writeTransferBytes(const QByteArray &bytes);
    void updateTransferStatus();
    void appendError(const QString &text);
    void appendSystem(const QString &text);
    QString decodeBytes(const QByteArray &raw) const;
    QByteArray encodeText(const QString &text) const;
    static QString formatRate(double bps);

    QString m_name;
    QSerialPort *m_port = nullptr;
    SerialLogModel m_model;
    ProtocolParser m_protocol;
    PlotEngine m_plot;

    QString m_portName;
    int m_baudRate = 115200;
    int m_dataBits = 8;
    int m_stopBits = 0;      // 0: 1, 1: 1.5, 2: 2
    int m_parity = 0;        // 0: none, 1: even, 2: odd
    int m_flowControl = 0;   // 0: none, 1: hardware

    bool m_hexDisplay = false;
    bool m_showTimestamp = true;
    bool m_autoScroll = true;
    int m_encoding = 0;      // 0: UTF-8, 1: GBK/System

    bool m_hexSend = false;
    bool m_appendNewline = true;
    int m_timedInterval = 1000;
    bool m_timedActive = false;

    qint64 m_rxBytes = 0;
    qint64 m_txBytes = 0;
    qint64 m_prevRx = 0;
    qint64 m_prevTx = 0;
    double m_rxRate = 0;
    double m_txRate = 0;

    QByteArray m_rxRaw;
    QTimer m_flushTimer;
    QTimer m_rateTimer;
    QTimer m_timedTimer;
    QTimer m_fileTimer;

    QString m_timedText;
    QByteArray m_fileData;
    int m_fileOffset = 0;
    bool m_demo = false;

    // XMODEM / YMODEM 传输
    XmodemTransfer m_xfer;
    QTimer m_xferTimer;
    bool m_xferActive = false;
    QString m_xferTitle;
    QString m_xferStatus;
    QString m_xferDestPath;
    double m_xferProgress = 0.0;
    bool m_xferKnown = false;
    qint64 m_xferLastDone = -1;
};
