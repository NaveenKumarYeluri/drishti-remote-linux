#pragma once

#include "core/transport/transport.h"

#include <QAbstractSocket>
#include <QByteArray>
#include <QHostAddress>
#include <QList>

class QTcpSocket;
class QTimer;

namespace drishti {

/// Length-prefixed TCP transport for direct/LAN sessions.
/// Frame layout: [kind:1][length:uint32 big-endian][payload].
class TcpTransport : public Transport {
    Q_OBJECT

public:
    static constexpr int kDefaultPort = 47821;
    static constexpr quint8 kFrameKindText = 1;
    static constexpr quint8 kFrameKindBinary = 2;
    static constexpr int kHeaderSize = 5;
    static constexpr int kHappyEyeballsStaggerMs = 250;

    /// Wraps an already-connected socket (e.g. from QTcpServer::incomingConnection).
    static TcpTransport *fromConnectedSocket(QTcpSocket *socket, QObject *parent = nullptr);
    /// Starts an asynchronous connection, racing resolved IPv6/IPv4 addresses with a happy-eyeballs
    /// stagger. Emits connected() or closed(reason).
    static TcpTransport *connectToHost(const QString &host, int port, QObject *parent = nullptr);
    /// Connects directly to a list of resolved addresses, starting each next attempt after staggerMs
    /// (or immediately after a failure). Exposed for testing the happy-eyeballs path.
    static TcpTransport *connectToAddresses(const QList<QHostAddress> &addresses, int port,
                                            int staggerMs = kHappyEyeballsStaggerMs,
                                            QObject *parent = nullptr);

    TransportKind kind() const override { return TransportKind::DirectTcp; }
    bool isOpen() const override;
    bool sendText(const QString &text) override;
    bool sendBinary(const QByteArray &data) override;
    void close(const QString &reason = QStringLiteral("closed")) override;

signals:
    void connected();

private slots:
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void onSocketError(QAbstractSocket::SocketError error);
    void startNextAttempt();

private:
    explicit TcpTransport(QTcpSocket *socket, QObject *parent);
    bool sendFrame(quint8 kind, const QByteArray &payload);
    void startConnecting(const QList<QHostAddress> &addresses, quint16 port, int staggerMs);
    void handleAttemptConnected(QTcpSocket *socket);
    void handleAttemptFailed(QTcpSocket *socket);
    void cancelPendingAttempts();
    void failClosed(const QString &reason);
    void processBuffer();

    QTcpSocket *m_socket = nullptr;
    QList<QTcpSocket *> m_attempts;
    QList<QHostAddress> m_addresses;
    QTimer *m_staggerTimer = nullptr;
    quint16 m_connectPort = 0;
    int m_nextAddressIndex = 0;
    bool m_connecting = false;
    QByteArray m_buffer;
    bool m_open = false;
    bool m_closedEmitted = false;
};

} // namespace drishti
