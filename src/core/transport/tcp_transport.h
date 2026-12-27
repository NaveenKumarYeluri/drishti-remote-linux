#pragma once

#include "core/transport/transport.h"

#include <QAbstractSocket>
#include <QByteArray>

class QTcpSocket;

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

    /// Wraps an already-connected socket (e.g. from QTcpServer::incomingConnection).
    static TcpTransport *fromConnectedSocket(QTcpSocket *socket, QObject *parent = nullptr);
    /// Starts an asynchronous connection. Emits connected() or closed(reason).
    static TcpTransport *connectToHost(const QString &host, int port, QObject *parent = nullptr);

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

private:
    explicit TcpTransport(QTcpSocket *socket, QObject *parent);
    bool sendFrame(quint8 kind, const QByteArray &payload);
    void failClosed(const QString &reason);
    void processBuffer();

    QTcpSocket *m_socket = nullptr;
    QByteArray m_buffer;
    bool m_open = false;
    bool m_closedEmitted = false;
};

} // namespace drishti
