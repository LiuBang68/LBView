#pragma once

#include <QObject>
#include <QByteArray>
#include <QString>
#include <QVector>

// XMODEM / YMODEM 文件传输协议引擎（纯逻辑，不依赖串口）。
// 使用方式：startSend / startReceive 启动后，把串口收到的字节交给 feed()，
// feed() / pollTimeout() 返回需要写回串口的字节；控制器负责定时调用 pollTimeout()。
// XMODEM：128 字节块（SOH），CRC16 或校验和；YMODEM：批传输，128 字节头块（文件名+大小）+ 1K 数据块（STX）。
class XmodemTransfer : public QObject
{
    Q_OBJECT

public:
    enum Protocol { Xmodem = 0, Ymodem = 1 };
    enum Direction { Send = 0, Receive = 1 };
    enum State { Idle, Active, Done, Failed };

    explicit XmodemTransfer(QObject *parent = nullptr);

    void startSend(const QByteArray &data, const QString &fileName, Protocol protocol);
    void startReceive(Protocol protocol);
    void reset();

    bool isActive() const { return m_state == Active; }
    State state() const { return m_state; }
    QString errorString() const { return m_error; }
    Direction direction() const { return m_direction; }
    Protocol protocol() const { return m_protocol; }
    qint64 transferred() const { return m_transferred; }
    qint64 total() const { return m_total; }
    QString receivedName() const { return m_recvName; }
    QByteArray receivedData() const { return m_recvData; }

    void feed(const QByteArray &in, QByteArray *out);
    QByteArray pollTimeout();

    // XMODEM CRC-16（多项式 0x1021，初值 0x0000），返回高字节在前的 2 字节
    static QByteArray crc16Xmodem(const QByteArray &data);
    // 组一个传输包：块号 + 反码 + 128/1024 字节数据 + CRC16（或单字节校验和）
    static QByteArray makePacket(int blockNumber, const QByteArray &payload, bool useCrc);

signals:
    void progressChanged(qint64 done, qint64 total);
    void finished(bool ok, const QString &message);

private:
    struct Block {
        int number = 0;
        QByteArray payload; // 128 或 1024 字节
        int dataBytes = 0;  // 计入进度的有效文件字节数
        bool header = false;
    };

    void fail(const QString &message);
    void finishOk(const QString &message);
    void emitProgress();

    void buildSendBlocks();
    void sendCurrentBlock(QByteArray *out);
    void sendEot(QByteArray *out);
    void onDataAcked(QByteArray *out);
    void handleSendFeed(quint8 c, QByteArray *out);
    void handleReceiveFeed(QByteArray *out);
    void processReceivePacket(const QByteArray &payload, int blockNumber, QByteArray *out);

    State m_state = Idle;
    Direction m_direction = Send;
    Protocol m_protocol = Xmodem;
    QString m_error;
    int m_idleTicks = 0;
    int m_retries = 0;
    int m_canCount = 0;
    qint64 m_transferred = 0;
    qint64 m_total = 0;

    // 发送端
    QByteArray m_sendData;
    QString m_fileName;
    QVector<Block> m_blocks;
    int m_blockIndex = 0;
    bool m_waitingStart = false;
    bool m_waitingAck = false;
    bool m_waitingEotAck = false;
    bool m_useCrc = true;

    // 接收端
    QByteArray m_pktBuf;
    QByteArray m_recvData;
    QString m_recvName;
    bool m_expectHeader = false;
    int m_expectedBlock = 1;
    bool m_promptNow = false;
};
