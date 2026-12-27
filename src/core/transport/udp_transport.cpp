#include "core/transport/udp_transport.h"

#include <QDateTime>
#include <QUdpSocket>
#include <QtEndian>
#include <cstring>

namespace drishti {

namespace {

constexpr int kHeaderSize = 16;
constexpr int kDataHeaderSize = 28;
constexpr int kAckSize = 36;
constexpr int kFragmentOverhead = kDataHeaderSize - kHeaderSize; // seq+msg+fragIndex+fragCount = 12
constexpr int kMaxFragmentPayload = UdpTransport::kMaxDatagramBytes - kDataHeaderSize; // 1172
constexpr int kMaxFragmentsPerMessage =
    (Transport::kMaxFrameBytes + kMaxFragmentPayload - 1) / kMaxFragmentPayload;
constexpr quint8 kPacketData = 1;
constexpr quint8 kPacketAck = 2;
constexpr quint8 kPacketBye = 3;
constexpr quint8 kPacketKeepAlive = 4;
constexpr quint8 kFlagBinary = 1;

void writeHeader(QByteArray &packet, quint8 type, quint8 flags, quint64 token)
{
    packet[0] = 'D';
    packet[1] = 'R';
    packet[2] = 'U';
    packet[3] = '1';
    packet[4] = static_cast<char>(type);
    packet[5] = static_cast<char>(flags);
    packet[6] = 0;
    packet[7] = 0;
    qToBigEndian<quint64>(token, reinterpret_cast<uchar *>(packet.data() + 8));
}

QByteArray buildControlPacket(quint8 type, quint64 token)
{
    QByteArray packet(kHeaderSize, '\0');
    writeHeader(packet, type, 0, token);
    return packet;
}

} // namespace

UdpTransport::UdpTransport(QUdpSocket *boundSocket, const QHostAddress &remoteAddress, quint16 remotePort,
                           quint64 sessionToken, QObject *parent)
    : Transport(parent)
    , m_socket(boundSocket)
    , m_remoteAddress(remoteAddress)
    , m_remotePort(remotePort)
    , m_token(sessionToken)
{
    if (m_socket) {
        m_socket->setParent(this);
        connect(m_socket, &QUdpSocket::readyRead, this, &UdpTransport::onReadyRead);
        if (m_socket->hasPendingDatagrams()) {
            QMetaObject::invokeMethod(this, &UdpTransport::onReadyRead, Qt::QueuedConnection);
        }
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_lastReceiveAt = now;
    m_keepAliveDue = now + kKeepAliveIntervalMs;
    m_tick = new QTimer(this);
    m_tick->setInterval(10);
    connect(m_tick, &QTimer::timeout, this, &UdpTransport::onTick);
    m_tick->start();
}

QByteArray UdpTransport::buildDataPacket(quint64 token, quint32 seq, quint32 messageId, quint16 fragmentIndex,
                                         quint16 fragmentCount, bool binary, const QByteArray &payload)
{
    QByteArray packet(kDataHeaderSize + payload.size(), '\0');
    writeHeader(packet, kPacketData, binary ? kFlagBinary : 0, token);
    qToBigEndian<quint32>(seq, reinterpret_cast<uchar *>(packet.data() + 16));
    qToBigEndian<quint32>(messageId, reinterpret_cast<uchar *>(packet.data() + 20));
    qToBigEndian<quint16>(fragmentIndex, reinterpret_cast<uchar *>(packet.data() + 24));
    qToBigEndian<quint16>(fragmentCount, reinterpret_cast<uchar *>(packet.data() + 26));
    std::memcpy(packet.data() + kDataHeaderSize, payload.constData(), static_cast<size_t>(payload.size()));
    return packet;
}

QByteArray UdpTransport::buildAckPacket(quint64 token, quint32 ackSeq, quint64 sackLow, quint64 sackHigh)
{
    QByteArray packet(kAckSize, '\0');
    writeHeader(packet, kPacketAck, 0, token);
    qToBigEndian<quint32>(ackSeq, reinterpret_cast<uchar *>(packet.data() + 16));
    qToBigEndian<quint64>(sackLow, reinterpret_cast<uchar *>(packet.data() + 20));
    qToBigEndian<quint64>(sackHigh, reinterpret_cast<uchar *>(packet.data() + 28));
    return packet;
}

void UdpTransport::sendDatagram(const QByteArray &datagram)
{
    if (!m_socket || m_closed) {
        return;
    }
    m_socket->writeDatagram(datagram, m_remoteAddress, m_remotePort);
}

bool UdpTransport::sendText(const QString &text)
{
    if (m_closed || !m_socket) {
        return false;
    }
    const QByteArray payload = text.toUtf8();
    if (payload.size() > kMaxFrameBytes || m_outgoing.size() >= 64) {
        return false;
    }
    m_outgoing.enqueue(OutgoingMessage {false, payload});
    scheduleTransmission();
    return true;
}

bool UdpTransport::sendBinary(const QByteArray &data)
{
    if (m_closed || !m_socket) {
        return false;
    }
    if (data.size() > kMaxFrameBytes || m_outgoing.size() >= 64) {
        return false;
    }
    m_outgoing.enqueue(OutgoingMessage {true, data});
    scheduleTransmission();
    return true;
}

void UdpTransport::scheduleTransmission()
{
    if (m_tick && !m_tick->isActive()) {
        m_tick->start();
    }
    onTick();
}

void UdpTransport::onTick()
{
    if (m_closed || !m_socket) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastReceiveAt > kIdleTimeoutMs) {
        fail(QStringLiteral("connection_lost"));
        return;
    }

    // Retransmit expired fragments.
    for (InFlightFragment &fragment : m_inFlight) {
        if (fragment.nextRetryAt <= now) {
            const int shift = qMin(fragment.retries, 4);
            const int delay = qMin(kMaxRetransmitMs, kInitialRetransmitMs * (1 << shift));
            fragment.retries++;
            fragment.nextRetryAt = now + delay;
            sendDatagram(fragment.datagram);
        }
    }

    // Fill the in-flight window from the outgoing queue.
    while (m_inFlight.size() < kMaxInFlightFragments) {
        if (!m_hasCurrent) {
            if (m_outgoing.isEmpty()) {
                break;
            }
            m_current = m_outgoing.dequeue();
            m_hasCurrent = true;
            m_currentFragmentIndex = 0;
            m_currentFragmentCount = static_cast<quint16>(
                m_current.payload.isEmpty()
                    ? 1
                    : (m_current.payload.size() + kMaxFragmentPayload - 1) / kMaxFragmentPayload);
            m_currentMessageId = m_nextMessageId++;
        }

        const int offset = m_currentFragmentIndex * kMaxFragmentPayload;
        const int remaining = m_current.payload.size() - offset;
        const int length = m_current.payload.isEmpty()
            ? 0
            : qBound(0, qMin(kMaxFragmentPayload, remaining), m_current.payload.size());
        const QByteArray fragmentPayload =
            m_current.payload.isEmpty() ? QByteArray() : m_current.payload.mid(offset, length);
        const quint32 seq = m_nextSeq++;
        const QByteArray datagram = buildDataPacket(m_token, seq, m_currentMessageId, m_currentFragmentIndex,
                                                    m_currentFragmentCount, m_current.binary, fragmentPayload);
        InFlightFragment fragment;
        fragment.seq = seq;
        fragment.datagram = datagram;
        fragment.nextRetryAt = now + kInitialRetransmitMs;
        m_inFlight.append(fragment);
        sendDatagram(datagram);

        m_currentFragmentIndex++;
        if (m_currentFragmentIndex >= m_currentFragmentCount) {
            m_hasCurrent = false;
        }
    }

    if (now >= m_keepAliveDue) {
        sendDatagram(buildControlPacket(kPacketKeepAlive, m_token));
        m_keepAliveDue = now + kKeepAliveIntervalMs;
    }
}

void UdpTransport::onReadyRead()
{
    if (!m_socket) {
        return;
    }
    while (m_socket->hasPendingDatagrams()) {
        QByteArray buffer;
        buffer.resize(static_cast<qsizetype>(m_socket->pendingDatagramSize()));
        QHostAddress source;
        quint16 sourcePort = 0;
        const qint64 read = m_socket->readDatagram(buffer.data(), buffer.size(), &source, &sourcePort);
        if (read <= 0) {
            continue;
        }
        buffer.truncate(static_cast<qsizetype>(read));
        handleDatagram(buffer, source, sourcePort);
    }
}

void UdpTransport::handleDatagram(const QByteArray &data, const QHostAddress &source, quint16 sourcePort)
{
    if (data.size() < kHeaderSize || data[0] != 'D' || data[1] != 'R' || data[2] != 'U' || data[3] != '1') {
        return;
    }
    const quint64 token = qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(data.constData() + 8));
    if (token != m_token) {
        return;
    }
    if (source != m_remoteAddress || sourcePort != m_remotePort) {
        return;
    }
    m_lastReceiveAt = QDateTime::currentMSecsSinceEpoch();

    const quint8 type = static_cast<quint8>(data.at(4));
    const quint8 flags = static_cast<quint8>(data.at(5));
    switch (type) {
    case kPacketData:
        handleData(flags, data.mid(kHeaderSize));
        break;
    case kPacketAck:
        if (data.size() == kAckSize) {
            handleAck(data.mid(kHeaderSize));
        }
        break;
    case kPacketKeepAlive:
        break;
    case kPacketBye:
        if (data.size() == kHeaderSize && !m_closed) {
            m_closed = true;
            if (m_tick) {
                m_tick->stop();
            }
            if (m_socket) {
                m_socket->close();
            }
            if (!m_closedEmitted) {
                m_closedEmitted = true;
                emit closed(QStringLiteral("peer_closed"));
            }
        }
        break;
    default:
        break;
    }
}

void UdpTransport::handleData(quint8 flags, const QByteArray &body)
{
    if (body.size() < (kDataHeaderSize - kHeaderSize)) {
        return;
    }
    const quint32 seq = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(body.constData()));
    const quint32 messageId = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(body.constData() + 4));
    const quint16 fragmentIndex = qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(body.constData() + 8));
    const quint16 fragmentCount = qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(body.constData() + 10));
    const QByteArray payload = body.mid(kDataHeaderSize - kHeaderSize);
    if (payload.size() > kMaxFragmentPayload || fragmentCount == 0
        || fragmentCount > kMaxFragmentsPerMessage || fragmentIndex >= fragmentCount) {
        return;
    }
    const bool binary = (flags & kFlagBinary) != 0;

    bool shouldAck = true;
    if (messageId < m_nextDeliverMessageId) {
        // Fragments of already-delivered messages are acknowledged so the sender stops retransmitting.
        sendAck();
        return;
    }
    const quint32 messageAhead = messageId - m_nextDeliverMessageId;
    if (messageAhead >= static_cast<quint32>(kMaxAheadMessages)) {
        return;
    }
    const auto existing = m_assemblies.constFind(messageId);
    if (existing != m_assemblies.constEnd()
        && (existing->fragmentCount != fragmentCount || existing->binary != binary)) {
        return;
    }
    if (m_bufferedBytes + payload.size() > kMaxBufferedBytes) {
        return;
    }

    bool duplicateSeq = false;
    if (seq < m_receiveNextSeq) {
        duplicateSeq = true;
    } else {
        const quint32 ahead = seq - m_receiveNextSeq;
        if (ahead > 512) {
            return;
        }
        if (m_receivedOutOfOrder.contains(seq)) {
            duplicateSeq = true;
        } else {
            m_receivedOutOfOrder.insert(seq);
            while (m_receivedOutOfOrder.remove(m_receiveNextSeq)) {
                m_receiveNextSeq++;
            }
        }
    }
    if (shouldAck) {
        sendAck();
    }
    if (duplicateSeq) {
        return;
    }
    storeFragment(messageId, fragmentIndex, fragmentCount, binary, payload);
}

void UdpTransport::storeFragment(quint32 messageId, quint16 fragmentIndex, quint16 fragmentCount, bool binary,
                                 const QByteArray &payload)
{
    auto it = m_assemblies.find(messageId);
    if (it == m_assemblies.end()) {
        MessageAssembly assembly;
        assembly.fragmentCount = fragmentCount;
        assembly.binary = binary;
        it = m_assemblies.insert(messageId, assembly);
    }
    if (it->parts.contains(fragmentIndex)) {
        return;
    }
    it->parts.insert(fragmentIndex, payload);
    it->received++;
    it->totalBytes += payload.size();
    m_bufferedBytes += payload.size();
    if (it->received < it->fragmentCount) {
        return;
    }

    QByteArray data;
    data.reserve(static_cast<qsizetype>(it->totalBytes));
    for (quint16 i = 0; i < it->fragmentCount; ++i) {
        data.append(it->parts.value(i));
    }
    m_assemblies.erase(it);
    CompletedMessage completed;
    completed.binary = binary;
    completed.data = data;
    m_completedMessages.insert(messageId, completed);

    while (m_completedMessages.contains(m_nextDeliverMessageId)) {
        const CompletedMessage message = m_completedMessages.take(m_nextDeliverMessageId);
        m_bufferedBytes -= message.data.size();
        if (m_bufferedBytes < 0) {
            m_bufferedBytes = 0;
        }
        m_nextDeliverMessageId++;
        if (message.binary) {
            emit frameReceived(TransportFrame::makeBinary(message.data));
        } else {
            emit frameReceived(TransportFrame::makeText(QString::fromUtf8(message.data)));
        }
        if (m_closed) {
            return;
        }
    }
}

void UdpTransport::computeAck(quint32 &ackSeq, quint64 &sackLow, quint64 &sackHigh) const
{
    ackSeq = m_receiveNextSeq;
    sackLow = 0;
    sackHigh = 0;
    for (const quint32 seq : m_receivedOutOfOrder) {
        const quint32 delta = seq - ackSeq;
        if (delta < 64) {
            sackLow |= (1ULL << delta);
        } else if (delta < 128) {
            sackHigh |= (1ULL << (delta - 64));
        }
    }
}

void UdpTransport::sendAck()
{
    quint32 ackSeq = 0;
    quint64 sackLow = 0;
    quint64 sackHigh = 0;
    computeAck(ackSeq, sackLow, sackHigh);
    sendDatagram(buildAckPacket(m_token, ackSeq, sackLow, sackHigh));
}

void UdpTransport::handleAck(const QByteArray &body)
{
    const quint32 ackSeq = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(body.constData()));
    const quint64 sackLow = qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(body.constData() + 4));
    const quint64 sackHigh = qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(body.constData() + 12));
    for (qsizetype i = m_inFlight.size() - 1; i >= 0; --i) {
        const quint32 seq = m_inFlight.at(i).seq;
        bool acked = seq < ackSeq;
        if (!acked) {
            const quint32 delta = seq - ackSeq;
            if (delta < 64) {
                acked = ((sackLow >> delta) & 1ULL) != 0;
            } else if (delta < 128) {
                acked = ((sackHigh >> (delta - 64)) & 1ULL) != 0;
            }
        }
        if (acked) {
            m_inFlight.removeAt(i);
        }
    }
    scheduleTransmission();
}

void UdpTransport::fail(const QString &reason)
{
    if (m_closed) {
        return;
    }
    m_closed = true;
    if (m_tick) {
        m_tick->stop();
    }
    if (m_socket) {
        m_socket->close();
    }
    if (!m_closedEmitted) {
        m_closedEmitted = true;
        emit closed(reason);
    }
}

void UdpTransport::close(const QString &reason)
{
    if (m_closed) {
        return;
    }
    if (m_socket) {
        // Notify the peer of the graceful close; the peer also has an idle timeout.
        m_socket->writeDatagram(buildControlPacket(kPacketBye, m_token), m_remoteAddress, m_remotePort);
    }
    fail(reason);
}

} // namespace drishti
