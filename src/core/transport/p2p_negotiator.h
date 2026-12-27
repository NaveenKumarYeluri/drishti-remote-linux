#pragma once

#include "core/transport/transport.h"

#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>

class QJsonObject;
#include <QUrl>

class QUdpSocket;
class QTimer;

namespace drishti {

/// Replays frames consumed during P2P negotiation back to the session before forwarding.
class ReplayTransport : public Transport {
    Q_OBJECT

public:
    ReplayTransport(Transport *inner, const QList<TransportFrame> &pending, QObject *parent = nullptr);

    TransportKind kind() const override { return m_inner ? m_inner->kind() : TransportKind::Relay; }
    bool isOpen() const override { return m_inner && m_inner->isOpen(); }
    bool sendText(const QString &text) override { return m_inner && m_inner->sendText(text); }
    bool sendBinary(const QByteArray &data) override { return m_inner && m_inner->sendBinary(data); }
    void close(const QString &reason = QStringLiteral("closed")) override;

    /// Emits buffered frames, then forwards subsequent frames directly.
    void replayPending();

private slots:
    void onInnerFrame(const TransportFrame &frame);

private:
    QPointer<Transport> m_inner;
    QList<TransportFrame> m_pending;
    bool m_replaying = false;
};

/// Attempts to upgrade a paired relay session to a direct UDP path using relay-mediated
/// candidate exchange and simultaneous UDP hole punching. Runs before the SRP handshake on the
/// relay text channel. Failures always fall back to the relay transport (possibly wrapped in a
/// ReplayTransport that preserves frames consumed during negotiation).
class P2PNegotiator : public QObject {
    Q_OBJECT

public:
    static constexpr int kProbeIntervalMs = 70;
    static constexpr int kAbortConfirmMs = 600;
    static constexpr int kSuccessGraceMs = 35;
    static constexpr int kMaxCandidates = 8;

    P2PNegotiator(Transport *relay, bool isHost, const QUrl &relayUrl, int udpReflectorPort,
                  int timeoutMs = 3000, QObject *parent = nullptr);
    ~P2PNegotiator() override;

    void start();

signals:
    /// upgraded=true: transport is a new UdpTransport (DirectUdp); false: transport is the relay
    /// transport (or a ReplayTransport wrapping it).
    void finished(bool upgraded, drishti::Transport *transport);

private slots:
    void onRelayFrame(const TransportFrame &frame);
    void onRelayClosed(const QString &reason);
    void onUdpReadyRead();
    void onTick();

private:
    enum class Phase { Idle, Resolving, Reflecting, OfferWait, Probing, AbortConfirm, Done };

    void beginReflectionOrOffer();
    void beginOffer();
    void tryStartProbe(const QJsonObject &offer);
    void handleP2PMessage(const QJsonObject &message);
    void handleProbeDatagram(const QByteArray &data, const QHostAddress &source, quint16 port);
    void handleReflectionResponse(const QByteArray &data, const QHostAddress &source, quint16 port);
    void sendRelayMessage(const QString &prefixAndJson);
    void sendP2P(const QJsonObject &obj);
    void abortAndConfirm();
    void succeed(quint64 token, const QHostAddress &peerAddress, quint16 peerPort);
    void fallback();
    QStringList buildCandidates() const;
    void stop();

    QPointer<Transport> m_relay;
    bool m_isHost = false;
    QUrl m_relayUrl;
    int m_udpReflectorPort = 0;
    int m_totalMs = 3000;

    Phase m_phase = Phase::Idle;
    QUdpSocket *m_socket = nullptr;
    QTimer *m_tick = nullptr;
    qint64 m_deadline = 0;
    QList<TransportFrame> m_buffered;

    // Reflection
    QHostAddress m_reflectorAddress;
    QByteArray m_reflectNonce;
    qint64 m_reflectEndAt = 0;
    qint64 m_nextReflectAt = 0;
    QHostAddress m_publicAddress;
    quint16 m_publicPort = 0;

    // Offer / probe
    QByteArray m_ownNonce;
    bool m_offerSent = false;
    bool m_peerOfferReceived = false;
    bool m_peerCommitted = false;
    bool m_localReady = false;
    bool m_sentCommit = false;
    qint64 m_committedAt = 0;
    qint64 m_nextProbeAt = 0;
    quint64 m_token = 0;
    QByteArray m_probePacket;
    QByteArray m_ackPacket;
    QList<QPair<QHostAddress, quint16>> m_peerEndpoints;
    QHostAddress m_peerAddress;
    quint16 m_peerPort = 0;

    // Abort
    bool m_peerAbortReceived = false;
    qint64 m_abortDeadline = 0;
};

} // namespace drishti
