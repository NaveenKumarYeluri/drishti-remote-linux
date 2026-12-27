#include "relay_udp_reflector.h"

#include "core/protocol/rules.h"

#include <QHostAddress>
#include <QUdpSocket>

namespace drishti {

RelayUdpReflector::RelayUdpReflector(QObject *parent)
    : QObject(parent)
{
}

RelayUdpReflector::~RelayUdpReflector()
{
    if (m_socket) {
        m_socket->close();
        m_socket->deleteLater();
    }
}

bool RelayUdpReflector::bind(quint16 port)
{
    if (m_socket) {
        return true;
    }
    m_socket = new QUdpSocket(this);
    if (!m_socket->bind(QHostAddress::AnyIPv4, port)) {
        m_socket->deleteLater();
        m_socket = nullptr;
        return false;
    }
    m_port = m_socket->localPort();
    connect(m_socket, &QUdpSocket::readyRead, this, &RelayUdpReflector::onReadyRead);
    return true;
}

void RelayUdpReflector::onReadyRead()
{
    if (!m_socket) {
        return;
    }
    while (m_socket->hasPendingDatagrams()) {
        QByteArray buffer(static_cast<qsizetype>(m_socket->pendingDatagramSize()), '\0');
        QHostAddress sender;
        quint16 senderPort = 0;
        const qint64 read = m_socket->readDatagram(buffer.data(), buffer.size(), &sender, &senderPort);
        if (read <= 0) {
            continue;
        }
        buffer.truncate(static_cast<qsizetype>(read));
        QByteArray nonce;
        if (!UdpReflection::parseRequest(buffer, nonce)) {
            continue;
        }
        bool ok = false;
        const quint32 ipv4 = sender.toIPv4Address(&ok);
        if (!ok) {
            continue;
        }
        const QByteArray response = UdpReflection::buildResponse(nonce, ipv4, senderPort);
        m_socket->writeDatagram(response, sender, senderPort);
    }
}

} // namespace drishti
