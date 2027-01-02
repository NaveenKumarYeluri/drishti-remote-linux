#include "core/transport/tcp_transport.h"

#include <QHostAddress>
#include <QHostInfo>
#include <QPointer>
#include <QTcpSocket>
#include <QTimer>
#include <QtEndian>

namespace drishti {

TcpTransport::TcpTransport(QTcpSocket *socket, QObject *parent)
    : Transport(parent)
    , m_socket(socket)
{
    if (!m_socket) {
        return;
    }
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

TcpTransport *TcpTransport::connectToAddresses(const QList<QHostAddress> &addresses, int port, int staggerMs,
                                               QObject *parent)
{
    auto *transport = new TcpTransport(nullptr, parent);
    QList<QHostAddress> usable;
    for (const QHostAddress &address : addresses) {
        if (!address.isNull()) {
            usable.append(address);
        }
    }
    if (usable.isEmpty() || port < 1 || port > 65535) {
        QTimer::singleShot(0, transport, [transport]() { transport->failClosed(QStringLiteral("connection_failed")); });
        return transport;
    }
    transport->startConnecting(usable, static_cast<quint16>(port), staggerMs);
    return transport;
}

TcpTransport *TcpTransport::connectToHost(const QString &host, int port, QObject *parent)
{
    QString trimmed = host.trimmed();
    if (trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']'))) {
        trimmed = trimmed.mid(1, trimmed.size() - 2);
    }
    if (trimmed.isEmpty() || port < 1 || port > 65535) {
        auto *transport = new TcpTransport(nullptr, parent);
        QTimer::singleShot(0, transport, [transport]() { transport->failClosed(QStringLiteral("connection_failed")); });
        return transport;
    }

    QHostAddress literal;
    if (literal.setAddress(trimmed)) {
        return connectToAddresses({literal}, port, kHappyEyeballsStaggerMs, parent);
    }

    auto *transport = new TcpTransport(nullptr, parent);
    QPointer<TcpTransport> guard(transport);
    QHostInfo::lookupHost(trimmed, transport, [guard, port](const QHostInfo &info) {
        if (!guard || guard->m_closedEmitted) {
            return;
        }
        if (info.error() != QHostInfo::NoError || info.addresses().isEmpty()) {
            QTimer::singleShot(0, guard.data(),
                               [guard]() {
                                   if (guard) {
                                       guard->failClosed(QStringLiteral("connection_failed"));
                                   }
                               });
            return;
        }
        guard->startConnecting(info.addresses(), static_cast<quint16>(port), kHappyEyeballsStaggerMs);
    });
    return transport;
}

void TcpTransport::startConnecting(const QList<QHostAddress> &addresses, quint16 port, int staggerMs)
{
    m_connecting = true;
    m_addresses = addresses;
    m_connectPort = port;
    m_nextAddressIndex = 0;
    if (!m_staggerTimer) {
        m_staggerTimer = new QTimer(this);
        m_staggerTimer->setSingleShot(true);
        connect(m_staggerTimer, &QTimer::timeout, this, &TcpTransport::startNextAttempt);
    }
    m_staggerTimer->setInterval(qMax(0, staggerMs));
    startNextAttempt();
}

void TcpTransport::startNextAttempt()
{
    if (!m_connecting || m_socket) {
        return;
    }
    if (m_nextAddressIndex >= m_addresses.size()) {
        if (m_staggerTimer) {
            m_staggerTimer->stop();
        }
        if (m_attempts.isEmpty()) {
            m_connecting = false;
            failClosed(QStringLiteral("connection_failed"));
        }
        return;
    }

    const QHostAddress address = m_addresses.at(m_nextAddressIndex++);
    auto *socket = new QTcpSocket(this);
    m_attempts.append(socket);
    connect(socket, &QTcpSocket::connected, this, [this, socket]() { handleAttemptConnected(socket); });
    connect(socket, &QTcpSocket::errorOccurred, this,
            [this, socket](QAbstractSocket::SocketError) { handleAttemptFailed(socket); });
    socket->connectToHost(address, m_connectPort);

    if (m_staggerTimer) {
        if (m_nextAddressIndex < m_addresses.size()) {
            m_staggerTimer->start();
        } else {
            m_staggerTimer->stop();
        }
    }
}

void TcpTransport::handleAttemptConnected(QTcpSocket *socket)
{
    if (!m_connecting || m_socket) {
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
        return;
    }
    m_connecting = false;
    if (m_staggerTimer) {
        m_staggerTimer->stop();
    }
    m_addresses.clear();
    const QList<QTcpSocket *> attempts = m_attempts;
    m_attempts.clear();
    for (QTcpSocket *other : attempts) {
        if (!other) {
            continue;
        }
        other->disconnect(this);
        if (other != socket) {
            other->abort();
            other->deleteLater();
        }
    }
    socket->disconnect(this);
    m_socket = socket;
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_socket, &QTcpSocket::readyRead, this, &TcpTransport::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, &TcpTransport::onDisconnected);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &TcpTransport::onSocketError);
    onConnected();
}

void TcpTransport::handleAttemptFailed(QTcpSocket *socket)
{
    if (!socket) {
        return;
    }
    m_attempts.removeAll(socket);
    socket->disconnect(this);
    socket->deleteLater();
    if (!m_connecting || m_socket) {
        return;
    }
    if (m_nextAddressIndex < m_addresses.size()) {
        if (m_staggerTimer) {
            m_staggerTimer->stop();
        }
        startNextAttempt();
        return;
    }
    if (m_attempts.isEmpty()) {
        if (m_staggerTimer) {
            m_staggerTimer->stop();
        }
        m_connecting = false;
        failClosed(QStringLiteral("connection_failed"));
    }
}

void TcpTransport::cancelPendingAttempts()
{
    m_connecting = false;
    if (m_staggerTimer) {
        m_staggerTimer->stop();
    }
    m_addresses.clear();
    const QList<QTcpSocket *> attempts = m_attempts;
    m_attempts.clear();
    for (QTcpSocket *socket : attempts) {
        if (!socket) {
            continue;
        }
        socket->disconnect(this);
        if (socket != m_socket) {
            socket->abort();
        }
        socket->deleteLater();
    }
}

bool TcpTransport::isOpen() const
{
    return m_open && m_socket && m_socket->state() == QAbstractSocket::ConnectedState;
}

void TcpTransport::onConnected()
{
    if (m_closedEmitted || !m_socket) {
        return;
    }
    m_open = true;
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    emit connected();
    if (m_socket && m_socket->bytesAvailable() > 0) {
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
    } else if (!m_open || !m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        failClosed(QStringLiteral("connection_failed"));
    } else {
        failClosed(QStringLiteral("connection_lost"));
    }
}

void TcpTransport::failClosed(const QString &reason)
{
    cancelPendingAttempts();
    m_open = false;
    if (m_closedEmitted) {
        return;
    }
    m_closedEmitted = true;
    emit closed(reason);
}

void TcpTransport::close(const QString &reason)
{
    cancelPendingAttempts();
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
