#include "core/transport/tcp_transport.h"

#include <QHostAddress>
#include <QTcpSocket>
#include <QtEndian>

namespace drishti {

TcpTransport::TcpTransport(QTcpSocket *socket, QObject *parent)
    : Transport(parent)
    , m_socket(socket)
{
    m_socket->setParent(this);
    connect(m_socket, &QTcpSocket::connected, this, &TcpTransport::onConnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &TcpTransport::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, &TcpTransport::onDisconnected);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &TcpTransport::onSocketError);
}

TcpTransport *TcpTransport::fromConnectedSocket(QTcpSocket *socket, QObject *parent)
{
    if (!socket) {
        return nullptr;
    }
    auto *transport = new TcpTransport(socket, parent);
    socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    transport->m_open = true;
    if (socket->bytesAvailable() > 0) {
        QMetaObject::invokeMethod(transport, &TcpTransport::onReadyRead, Qt::QueuedConnection);
    }
    return transport;
}

TcpTransport *TcpTransport::connectToHost(const QString &host, int port, QObject *parent)
{
    auto *socket = new QTcpSocket();
    auto *transport = new TcpTransport(socket, parent);
    socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    socket->connectToHost(host.trimmed(), static_cast<quint16>(port));
    return transport;
}

bool TcpTransport::isOpen() const
{
    return m_open && m_socket && m_socket->state() == QAbstractSocket::ConnectedState;
}

void TcpTransport::onConnected()
{
    if (m_closedEmitted) {
        return;
    }
    m_open = true;
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    emit connected();
    if (m_socket->bytesAvailable() > 0) {
        onReadyRead();
    }
}

bool TcpTransport::sendFrame(quint8 kind, const QByteArray &payload)
{
    if (!isOpen() || payload.size() > kMaxFrameBytes) {
        return false;
    }
    QByteArray header(kHeaderSize, '\0');
    header[0] = static_cast<char>(kind);
    qToBigEndian<quint32>(static_cast<quint32>(payload.size()), reinterpret_cast<uchar *>(header.data() + 1));
    const qint64 writtenHeader = m_socket->write(header);
    const qint64 writtenPayload = payload.isEmpty() ? 0 : m_socket->write(payload);
    m_socket->flush();
    return writtenHeader == header.size() && writtenPayload == payload.size();
}

bool TcpTransport::sendText(const QString &text)
{
    return sendFrame(kFrameKindText, text.toUtf8());
}

bool TcpTransport::sendBinary(const QByteArray &data)
{
    return sendFrame(kFrameKindBinary, data);
}

void TcpTransport::onReadyRead()
{
    if (!m_socket) {
        return;
    }
    m_buffer.append(m_socket->readAll());
    processBuffer();
}

void TcpTransport::processBuffer()
{
    while (m_buffer.size() >= kHeaderSize) {
        const quint8 kind = static_cast<quint8>(m_buffer.at(0));
        const quint32 length =
            qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(m_buffer.constData() + 1));
        if (kind != kFrameKindText && kind != kFrameKindBinary) {
            failClosed(QStringLiteral("protocol_error"));
            return;
        }
        if (length > static_cast<quint32>(kMaxFrameBytes)) {
            failClosed(QStringLiteral("message_too_large"));
            return;
        }
        const qsizetype total = kHeaderSize + static_cast<qsizetype>(length);
        if (m_buffer.size() < total) {
            return;
        }
        const QByteArray payload = m_buffer.mid(kHeaderSize, static_cast<qsizetype>(length));
        m_buffer.remove(0, total);
        if (kind == kFrameKindText) {
            emit frameReceived(TransportFrame::makeText(QString::fromUtf8(payload)));
        } else {
            emit frameReceived(TransportFrame::makeBinary(payload));
        }
        if (!m_open) {
            return;
        }
    }
}

void TcpTransport::onDisconnected()
{
    failClosed(QStringLiteral("connection_closed"));
}

void TcpTransport::onSocketError(QAbstractSocket::SocketError error)
{
    if (error == QAbstractSocket::RemoteHostClosedError) {
        failClosed(QStringLiteral("connection_closed"));
    } else if (!m_open || m_socket->state() != QAbstractSocket::ConnectedState) {
        failClosed(QStringLiteral("connection_failed"));
    } else {
        failClosed(QStringLiteral("connection_lost"));
    }
}

void TcpTransport::failClosed(const QString &reason)
{
    m_open = false;
    if (m_closedEmitted) {
        return;
    }
    m_closedEmitted = true;
    emit closed(reason);
}

void TcpTransport::close(const QString &reason)
{
    m_open = false;
    if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState) {
        // Graceful close flushes already queued frames (e.g. handshake error / rejected).
        m_socket->disconnectFromHost();
    }
    if (!m_closedEmitted) {
        m_closedEmitted = true;
        emit closed(reason);
    }
}

} // namespace drishti
