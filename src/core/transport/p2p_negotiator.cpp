#include "core/transport/p2p_negotiator.h"

#include "core/net/endpoint_parser.h"
#include "core/protocol/rules.h"
#include "core/transport/udp_transport.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <cstring>

namespace drishti {

namespace {

const QString kPrefix = QStringLiteral("drishti-p2p:");

bool parseHex16(const QString &hex, QByteArray &out)
{
    const QString trimmed = hex.trimmed();
    if (trimmed.size() != 32) {
        return false;
    }
    const QByteArray bytes = QByteArray::fromHex(trimmed.toLatin1());
    if (bytes.size() != 16) {
        return false;
    }
    out = bytes;
    return true;
}

QByteArray randomBytes16()
{
    QByteArray bytes(16, '\0');
    auto *gen = QRandomGenerator::system();
    for (int i = 0; i < 16; i += 4) {
        const quint32 value = gen->generate();
        qToBigEndian<quint32>(value, reinterpret_cast<uchar *>(bytes.data() + i));
    }
    return bytes;
}

QByteArray probePacket(char opcode, quint64 token)
{
    QByteArray packet(13, '\0');
    std::memcpy(packet.data(), "DRP1", 4);
    packet[4] = opcode;
    qToBigEndian<quint64>(token, reinterpret_cast<uchar *>(packet.data() + 5));
    return packet;
}

QString formatEndpoint(const QHostAddress &address, quint16 port)
{
    if (address.protocol() == QAbstractSocket::IPv6Protocol) {
        return QStringLiteral("[%1]:%2").arg(address.toString()).arg(port);
    }
    return QStringLiteral("%1:%2").arg(address.toString()).arg(port);
}

bool parseCandidate(const QString &text, QHostAddress &address, quint16 &port)
{
    const QString trimmed = text.trimmed();
    QString hostPart;
    QString portPart;
    if (trimmed.startsWith(QLatin1Char('['))) {
        const int close = trimmed.indexOf(QLatin1Char(']'));
        if (close < 2 || close + 2 > trimmed.size() || trimmed.at(close + 1) != QLatin1Char(':')) {
            return false;
        }
        hostPart = trimmed.mid(1, close - 1);
        portPart = trimmed.mid(close + 2);
    } else {
        const int colon = trimmed.lastIndexOf(QLatin1Char(':'));
        if (colon <= 0) {
            return false;
        }
        hostPart = trimmed.left(colon);
        portPart = trimmed.mid(colon + 1);
    }
    if (!address.setAddress(hostPart)) {
        return false;
    }
    bool ok = false;
    const int parsedPort = portPart.toInt(&ok);
    if (!ok || parsedPort < 1 || parsedPort > 65535) {
        return false;
    }
    if (address.protocol() != QAbstractSocket::IPv4Protocol || address == QHostAddress::AnyIPv4
        || address == QHostAddress::Broadcast) {
        return false;
    }
    port = static_cast<quint16>(parsedPort);
    return true;
}

} // namespace

// ---- ReplayTransport ----

ReplayTransport::ReplayTransport(Transport *inner, const QList<TransportFrame> &pending, QObject *parent)
    : Transport(parent)
    , m_inner(inner)
    , m_pending(pending)
{
    if (m_inner) {
        m_inner->setParent(nullptr);
        connect(m_inner, &Transport::frameReceived, this, &ReplayTransport::onInnerFrame);
        connect(m_inner, &Transport::closed, this, &ReplayTransport::closed);
    }
}

void ReplayTransport::replayPending()
{
    if (m_replaying) {
        return;
    }
    m_replaying = true;
    const QList<TransportFrame> pending = std::move(m_pending);
    m_pending.clear();
    for (const TransportFrame &frame : pending) {
        emit frameReceived(frame);
    }
}

void ReplayTransport::onInnerFrame(const TransportFrame &frame)
{
    if (!m_replaying) {
        m_pending.append(frame);
        return;
    }
    emit frameReceived(frame);
}

void ReplayTransport::close(const QString &reason)
{
    if (m_inner) {
        m_inner->close(reason);
    }
}

// ---- P2PNegotiator ----

P2PNegotiator::P2PNegotiator(Transport *relay, bool isHost, const QUrl &relayUrl, int udpReflectorPort,
                             int timeoutMs, QObject *parent)
    : QObject(parent)
    , m_relay(relay)
    , m_isHost(isHost)
    , m_relayUrl(relayUrl)
    , m_udpReflectorPort(udpReflectorPort)
    , m_totalMs(qBound(150, timeoutMs, 15000))
{
}

P2PNegotiator::~P2PNegotiator()
{
    if (m_socket) {
        m_socket->close();
        delete m_socket;
        m_socket = nullptr;
    }
}

void P2PNegotiator::start()
{
    if (!m_relay || m_udpReflectorPort < 1 || m_udpReflectorPort > 65535) {
        QTimer::singleShot(0, this, &P2PNegotiator::fallback);
        return;
    }

    m_deadline = QDateTime::currentMSecsSinceEpoch() + m_totalMs;
    m_phase = Phase::Resolving;
    connect(m_relay, &Transport::frameReceived, this, &P2PNegotiator::onRelayFrame);
    connect(m_relay, &Transport::closed, this, &P2PNegotiator::onRelayClosed);

    m_socket = new QUdpSocket(this);
    if (!m_socket->bind(QHostAddress::AnyIPv4, 0)) {
        QTimer::singleShot(0, this, &P2PNegotiator::fallback);
        return;
    }
    connect(m_socket, &QUdpSocket::readyRead, this, &P2PNegotiator::onUdpReadyRead);

    QString host = m_relayUrl.host();
    if (host.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0) {
        host = QStringLiteral("127.0.0.1");
    }
    QHostAddress literal;
    if (literal.setAddress(host)) {
        if (literal.protocol() == QAbstractSocket::IPv4Protocol) {
            m_reflectorAddress = literal;
            beginReflectionOrOffer();
            m_tick = new QTimer(this);
            m_tick->setInterval(10);
            connect(m_tick, &QTimer::timeout, this, &P2PNegotiator::onTick);
            m_tick->start();
        } else {
            QTimer::singleShot(0, this, &P2PNegotiator::fallback);
        }
        return;
    }

    m_tick = new QTimer(this);
    m_tick->setInterval(10);
    connect(m_tick, &QTimer::timeout, this, &P2PNegotiator::onTick);
    m_tick->start();

    QPointer<P2PNegotiator> self(this);
    QHostInfo::lookupHost(m_relayUrl.host(), this, [self](const QHostInfo &info) {
        if (!self || self->m_phase != Phase::Resolving) {
            return;
        }
        for (const QHostAddress &address : info.addresses()) {
            QHostAddress candidate = address;
            if (candidate.protocol() == QAbstractSocket::IPv4Protocol) {
                self->m_reflectorAddress = candidate;
                self->beginReflectionOrOffer();
                return;
            }
        }
        self->fallback();
    });
}

void P2PNegotiator::beginReflectionOrOffer()
{
    if (m_phase != Phase::Resolving) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const int budget = qBound(80, static_cast<int>(m_totalMs * 0.25), 800);
    m_reflectEndAt = qMin(now + budget, m_deadline);
    m_nextReflectAt = 0;
    m_reflectNonce = randomBytes16();
    m_phase = Phase::Reflecting;
}

QStringList P2PNegotiator::buildCandidates() const
{
    QStringList result;
    auto add = [&result](const QHostAddress &address, quint16 port) {
        if (address.protocol() != QAbstractSocket::IPv4Protocol || address == QHostAddress::AnyIPv4
            || address == QHostAddress::Broadcast || port == 0
            || result.size() >= kMaxCandidates) {
            return;
        }
        const QString text = formatEndpoint(address, port);
        if (!result.contains(text)) {
            result.append(text);
        }
    };
    if (!m_publicAddress.isNull() && m_publicPort != 0) {
        add(m_publicAddress, m_publicPort);
    }
    if (m_socket) {
        const quint16 localPort = m_socket->localPort();
        for (const QString &local : EndpointParser::localIPv4Addresses()) {
            QHostAddress address;
            if (address.setAddress(local)) {
                add(address, localPort);
            }
        }
    }
    return result;
}

void P2PNegotiator::beginOffer()
{
    if (m_phase == Phase::OfferWait || m_phase == Phase::Done) {
        return;
    }
    m_ownNonce = randomBytes16();
    QList<QString> candidates;
    const QStringList built = buildCandidates();
    for (const QString &candidate : built) {
        candidates.append(candidate);
    }
    if (candidates.isEmpty()) {
        abortAndConfirm();
        return;
    }
    QJsonObject offer;
    offer[QStringLiteral("type")] = QStringLiteral("offer");
    offer[QStringLiteral("version")] = 1;
    offer[QStringLiteral("nonce")] = QString::fromLatin1(m_ownNonce.toHex().toUpper());
    offer[QStringLiteral("candidates")] = QJsonArray::fromStringList(candidates);
    m_phase = Phase::OfferWait;
    m_offerSent = true;
    sendP2P(offer);
    if (m_peerOfferReceived && m_phase == Phase::OfferWait) {
        // Peer offer already arrived while we were reflecting; retry processing it.
    }
}

void P2PNegotiator::sendP2P(const QJsonObject &obj)
{
    const QString json = QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    sendRelayMessage(kPrefix + json);
}

void P2PNegotiator::sendRelayMessage(const QString &text)
{
    if (m_relay && m_relay->isOpen()) {
        m_relay->sendText(text);
    }
}

void P2PNegotiator::onRelayFrame(const TransportFrame &frame)
{
    if (frame.kind == TransportFrame::Kind::Text && frame.text.startsWith(kPrefix)) {
        const QByteArray json = frame.text.mid(kPrefix.size()).toUtf8();
        const auto doc = QJsonDocument::fromJson(json);
        if (doc.isObject()) {
            handleP2PMessage(doc.object());
        }
        return;
    }
    m_buffered.append(frame);
}

void P2PNegotiator::handleP2PMessage(const QJsonObject &message)
{
    const QString type = message.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("abort")) {
        m_peerAbortReceived = true;
        if (m_phase == Phase::OfferWait || m_phase == Phase::Probing) {
            sendP2P(QJsonObject {{QStringLiteral("type"), QStringLiteral("abort")}});
            fallback();
        }
        return;
    }
    if (type == QStringLiteral("commit")) {
        m_peerCommitted = true;
        return;
    }
    if (type == QStringLiteral("offer")) {
        if (m_peerOfferReceived) {
            return;
        }
        m_peerOfferReceived = true;
        if (m_phase == Phase::OfferWait) {
            tryStartProbe(message);
        }
        return;
    }
}

void P2PNegotiator::tryStartProbe(const QJsonObject &offer)
{
    QByteArray peerNonce;
    if (offer.value(QStringLiteral("version")).toInt(1) != 1
        || !parseHex16(offer.value(QStringLiteral("nonce")).toString(), peerNonce)) {
        abortAndConfirm();
        return;
    }

    QList<QPair<QHostAddress, quint16>> endpoints;
    const QJsonArray candidates = offer.value(QStringLiteral("candidates")).toArray();
    for (const QJsonValue &value : candidates) {
        if (endpoints.size() >= kMaxCandidates) {
            break;
        }
        QHostAddress address;
        quint16 port = 0;
        if (!parseCandidate(value.toString(), address, port)) {
            continue;
        }
        bool duplicate = false;
        for (const auto &existing : endpoints) {
            if (existing.first == address && existing.second == port) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            endpoints.append({address, port});
        }
    }

    if (!m_socket || endpoints.isEmpty()) {
        abortAndConfirm();
        return;
    }

    const QByteArray hostNonce = m_isHost ? m_ownNonce : peerNonce;
    const QByteArray controllerNonce = m_isHost ? peerNonce : m_ownNonce;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArrayLiteral("drishti/p2p/v1"));
    hash.addData(hostNonce);
    hash.addData(controllerNonce);
    const QByteArray digest = hash.result();
    m_token = qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(digest.constData()));
    m_probePacket = probePacket('P', m_token);
    m_ackPacket = probePacket('A', m_token);
    m_peerEndpoints = endpoints;
    m_localReady = false;
    m_sentCommit = false;
    m_peerCommitted = false;
    m_committedAt = 0;
    m_nextProbeAt = 0;
    m_phase = Phase::Probing;
    onTick();
}

void P2PNegotiator::handleReflectionResponse(const QByteArray &data, const QHostAddress &source,
                                             quint16 port)
{
    Q_UNUSED(source);
    Q_UNUSED(port);
    quint32 ipv4 = 0;
    quint16 publicPort = 0;
    if (!UdpReflection::parseResponse(data, m_reflectNonce, ipv4, publicPort)) {
        return;
    }
    m_publicAddress = QHostAddress(ipv4);
    m_publicPort = publicPort;
    beginOffer();
}

void P2PNegotiator::handleProbeDatagram(const QByteArray &data, const QHostAddress &source, quint16 port)
{
    if (m_phase != Phase::Probing || data.size() != 13 || std::memcmp(data.constData(), "DRP1", 4) != 0) {
        return;
    }
    const quint64 token = qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(data.constData() + 5));
    if (token != m_token) {
        return;
    }
    const char opcode = data.at(4);
    if (opcode == 'P') {
        if (m_socket) {
            m_socket->writeDatagram(m_ackPacket, source, port);
        }
    } else if (opcode == 'A') {
        m_localReady = true;
        m_peerAddress = source;
        m_peerPort = port;
    }
}

void P2PNegotiator::onUdpReadyRead()
{
    if (!m_socket) {
        return;
    }
    while (m_socket->hasPendingDatagrams()) {
        QByteArray buffer;
        buffer.resize(static_cast<qsizetype>(m_socket->pendingDatagramSize()));
        QHostAddress source;
        quint16 port = 0;
        const qint64 read = m_socket->readDatagram(buffer.data(), buffer.size(), &source, &port);
        if (read <= 0) {
            continue;
        }
        buffer.truncate(static_cast<qsizetype>(read));
        if (m_phase == Phase::Reflecting) {
            handleReflectionResponse(buffer, source, port);
        } else if (m_phase == Phase::Probing) {
            handleProbeDatagram(buffer, source, port);
        }
    }
}

void P2PNegotiator::onTick()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    switch (m_phase) {
    case Phase::Resolving:
        if (now >= m_deadline) {
            fallback();
        }
        break;
    case Phase::Reflecting:
        if (now >= m_reflectEndAt) {
            beginOffer();
            break;
        }
        if (now >= m_nextReflectAt && m_socket) {
            m_nextReflectAt = now + 120;
            m_socket->writeDatagram(UdpReflection::buildRequest(m_reflectNonce), m_reflectorAddress,
                                    static_cast<quint16>(m_udpReflectorPort));
        }
        break;
    case Phase::OfferWait:
        if (now >= m_deadline) {
            abortAndConfirm();
        }
        break;
    case Phase::Probing: {
        if (now >= m_deadline) {
            abortAndConfirm();
            break;
        }
        if (m_localReady && !m_sentCommit) {
            sendP2P(QJsonObject {{QStringLiteral("type"), QStringLiteral("commit")}});
            m_sentCommit = true;
        }
        if (m_localReady && m_sentCommit && m_peerCommitted) {
            if (m_committedAt == 0) {
                m_committedAt = now;
            } else if (now - m_committedAt >= kSuccessGraceMs) {
                succeed(m_token, m_peerAddress, m_peerPort);
                break;
            }
        }
        if (now >= m_nextProbeAt && m_socket) {
            m_nextProbeAt = now + kProbeIntervalMs;
            for (const auto &endpoint : m_peerEndpoints) {
                m_socket->writeDatagram(m_probePacket, endpoint.first, endpoint.second);
            }
        }
        break;
    }
    case Phase::AbortConfirm:
        if (m_peerAbortReceived || now >= m_abortDeadline) {
            fallback();
        }
        break;
    case Phase::Idle:
    case Phase::Done:
        break;
    }
}

void P2PNegotiator::abortAndConfirm()
{
    if (m_phase == Phase::Done) {
        return;
    }
    sendP2P(QJsonObject {{QStringLiteral("type"), QStringLiteral("abort")}});
    m_phase = Phase::AbortConfirm;
    m_abortDeadline = QDateTime::currentMSecsSinceEpoch() + kAbortConfirmMs;
}

void P2PNegotiator::stop()
{
    if (m_tick) {
        m_tick->stop();
        m_tick->deleteLater();
        m_tick = nullptr;
    }
    if (m_relay) {
        disconnect(m_relay, nullptr, this, nullptr);
    }
}

void P2PNegotiator::succeed(quint64 token, const QHostAddress &peerAddress, quint16 peerPort)
{
    if (m_phase == Phase::Done) {
        return;
    }
    stop();
    m_phase = Phase::Done;
    QUdpSocket *socket = m_socket;
    m_socket = nullptr;
    if (socket) {
        disconnect(socket, nullptr, this, nullptr);
        socket->setParent(nullptr);
    }
    auto *transport = new UdpTransport(socket, peerAddress, peerPort, token);
    emit finished(true, transport);
    deleteLater();
}

void P2PNegotiator::fallback()
{
    if (m_phase == Phase::Done) {
        return;
    }
    stop();
    m_phase = Phase::Done;
    if (m_socket) {
        m_socket->close();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    Transport *relay = m_relay.data();
    if (!relay) {
        emit finished(false, nullptr);
        deleteLater();
        return;
    }
    if (m_buffered.isEmpty()) {
        // Re-parent back to no replay wrapper: connect signals are restored by the caller.
        emit finished(false, relay);
        deleteLater();
        return;
    }
    auto *wrapper = new ReplayTransport(relay, m_buffered);
    QTimer::singleShot(0, wrapper, &ReplayTransport::replayPending);
    emit finished(false, wrapper);
    deleteLater();
}

void P2PNegotiator::onRelayClosed(const QString &reason)
{
    Q_UNUSED(reason);
    if (m_phase == Phase::Done) {
        return;
    }
    stop();
    m_phase = Phase::Done;
    if (m_socket) {
        m_socket->close();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    emit finished(false, m_relay.data());
    deleteLater();
}

} // namespace drishti
