#pragma once

#include "core/transport/transport.h"

#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QQueue>
#include <QSet>
#include <QTimer>

class QUdpSocket;

namespace drishti {

/// Reliable, ordered, encrypted-payload-agnostic frame transport over a single UDP socket.
/// Implements DRU1: fragmentation, a 128-fragment sliding window with cumulative + selective ACKs,
/// retransmission, duplicate suppression, message-order delivery, keepalives and idle timeout.
class UdpTransport : public Transport {
    Q_OBJECT

public:
    static constexpr int kMaxDatagramBytes = 1200;
    static constexpr int kMaxInFlightFragments = 128;
    static constexpr int kMaxAheadMessages = 64;
    static constexpr int kMaxBufferedBytes = 32 * 1024 * 1024;
    static constexpr int kInitialRetransmitMs = 180;
    static constexpr int kMaxRetransmitMs = 1000;
    static constexpr int kKeepAliveIntervalMs = 5000;
    static constexpr int kIdleTimeoutMs = 30000;

    /// Wraps an existing bound QUdpSocket and takes ownership of it.
    UdpTransport(QUdpSocket *boundSocket, const QHostAddress &remoteAddress, quint16 remotePort,
                 quint64 sessionToken, QObject *parent = nullptr);

    TransportKind kind() const override { return TransportKind::DirectUdp; }
    bool isOpen() const override { return !m_closed && m_socket; }
    bool sendText(const QString &text) override;
    bool sendBinary(const QByteArray &data) override;
    void close(const QString &reason = QStringLiteral("closed")) override;

    const QHostAddress &remoteAddress() const { return m_remoteAddress; }
    quint16 remotePort() const { return m_remotePort; }

    // Exposed for protocol tests.
    static QByteArray buildDataPacket(quint64 token, quint32 seq, quint32 messageId, quint16 fragmentIndex,
                                      quint16 fragmentCount, bool binary, const QByteArray &payload);
    static QByteArray buildAckPacket(quint64 token, quint32 ackSeq, quint64 sackLow, quint64 sackHigh);

private slots:
    void onReadyRead();
    void onTick();

private:
    struct OutgoingMessage {
        bool binary = false;
        QByteArray payload;
    };
    struct InFlightFragment {
        quint32 seq = 0;
        QByteArray datagram;
        qint64 nextRetryAt = 0;
        int retries = 0;
    };
    struct MessageAssembly {
        quint16 fragmentCount = 0;
        bool binary = false;
        QHash<quint16, QByteArray> parts;
        int received = 0;
        qint64 totalBytes = 0;
    };
    struct CompletedMessage {
        bool binary = false;
        QByteArray data;
    };

    void handleDatagram(const QByteArray &data, const QHostAddress &source, quint16 sourcePort);
    void handleData(quint8 flags, const QByteArray &body);
    void handleAck(const QByteArray &body);
    void computeAck(quint32 &ackSeq, quint64 &sackLow, quint64 &sackHigh) const;
    void storeFragment(quint32 messageId, quint16 fragmentIndex, quint16 fragmentCount, bool binary,
                       const QByteArray &payload);
    void sendDatagram(const QByteArray &datagram);
    void sendAck();
    void scheduleTransmission();
    void fail(const QString &reason);

    QUdpSocket *m_socket = nullptr;
    QHostAddress m_remoteAddress;
    quint16 m_remotePort = 0;
    quint64 m_token = 0;
    QTimer *m_tick = nullptr;

    QQueue<OutgoingMessage> m_outgoing;
    QList<InFlightFragment> m_inFlight;
    bool m_hasCurrent = false;
    OutgoingMessage m_current;
    quint16 m_currentFragmentIndex = 0;
    quint16 m_currentFragmentCount = 0;
    quint32 m_currentMessageId = 0;
    quint32 m_nextMessageId = 0;
    quint32 m_nextSeq = 0;

    quint32 m_receiveNextSeq = 0;
    QSet<quint32> m_receivedOutOfOrder;
    quint32 m_nextDeliverMessageId = 0;
    QHash<quint32, MessageAssembly> m_assemblies;
    QHash<quint32, CompletedMessage> m_completedMessages;
    qint64 m_bufferedBytes = 0;

    qint64 m_lastReceiveAt = 0;
    qint64 m_keepAliveDue = 0;
    bool m_closed = false;
    bool m_closedEmitted = false;
};

} // namespace drishti
