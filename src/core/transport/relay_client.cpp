#include "core/transport/relay_client.h"

#include "core/protocol/guid.h"
#include "core/protocol/signaling.h"
#include "core/transport/proxy_rules.h"

#include <QTimer>
#include <QUrlQuery>
#include <QWebSocket>
#include <QWebSocketProtocol>

namespace drishti {

namespace {

constexpr int kRegisterTimeoutMs = 15000;
constexpr int kConnectTimeoutMs = 20000;

} // namespace

QUrl normalizeRelayEndpoint(const QString &input, RelayClientRole role, bool *ok)
{
    if (ok) {
        *ok = false;
    }
    QString value = input.trimmed();
    if (value.isEmpty()) {
        value = QStringLiteral("ws://127.0.0.1:47800");
    }
    bool hasScheme = value.contains(QStringLiteral("://"));
    if (!hasScheme) {
        value.prepend(QStringLiteral("ws://"));
    }
    QUrl url(value, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty()) {
        return {};
    }
    const QString scheme = url.scheme().toLower();
    if (scheme == QStringLiteral("http")) {
        url.setScheme(QStringLiteral("ws"));
    } else if (scheme == QStringLiteral("https")) {
        url.setScheme(QStringLiteral("wss"));
    } else if (scheme != QStringLiteral("ws") && scheme != QStringLiteral("wss")) {
        return {};
    }
    url.setQuery(QString());
    url.setFragment(QString());
    QString path = url.path();
    while (path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    for (const QString &suffix : {QStringLiteral("/ws/host"), QStringLiteral("/ws/control")}) {
        if (path.endsWith(suffix, Qt::CaseInsensitive)) {
            path.chop(suffix.size());
            break;
        }
    }
    path += role == RelayClientRole::Host ? QStringLiteral("/ws/host") : QStringLiteral("/ws/control");
    url.setPath(path);
    if (ok) {
        *ok = true;
    }
    return url;
}

// ---- RelaySessionTransport ----

RelaySessionTransport::RelaySessionTransport(RelayClient *client, const QString &sessionIdHex,
                                             bool isHostSide, const QString &controllerName,
                                             const QString &hostName, bool supportsP2P,
                                             int udpReflectorPort)
    : Transport(client)
    , m_client(client)
    , m_sessionIdBytes(guidToWireBytes(sessionIdHex))
    , m_sessionIdHex(guidKey(sessionIdHex))
    , m_isHostSide(isHostSide)
    , m_controllerName(controllerName)
    , m_hostName(hostName)
    , m_supportsP2P(supportsP2P)
    , m_udpReflectorPort(udpReflectorPort)
{
}

bool RelaySessionTransport::sendText(const QString &text)
{
    if (!m_open || !m_client) {
        return false;
    }
    return m_client->sendRelayText(m_sessionIdHex, text);
}

bool RelaySessionTransport::sendBinary(const QByteArray &data)
{
    if (!m_open || !m_client) {
        return false;
    }
    return m_client->sendRelayBinary(m_sessionIdHex, data);
}

void RelaySessionTransport::close(const QString &reason)
{
    if (!m_open) {
        return;
    }
    m_open = false;
    if (m_client) {
        m_client->closeRelaySession(m_sessionIdHex, reason);
    }
    emit closed(reason);
}

void RelaySessionTransport::deliverText(const QString &text)
{
    if (m_open) {
        emit frameReceived(TransportFrame::makeText(text));
    }
}

void RelaySessionTransport::deliverBinary(const QByteArray &data)
{
    if (m_open) {
        emit frameReceived(TransportFrame::makeBinary(data));
    }
}

void RelaySessionTransport::completeFromPeer(const QString &reason)
{
    if (!m_open) {
        return;
    }
    m_open = false;
    emit closed(reason);
}

void RelaySessionTransport::completeLocally(const QString &reason)
{
    if (!m_open) {
        return;
    }
    m_open = false;
    emit closed(reason);
}

// ---- RelayClient ----

RelayClient::RelayClient(const QString &relayUrl, RelayClientRole role, const QString &deviceId,
                         const QString &name, const QString &platform, const QString &version,
                         bool supportsP2P, const QString &proxyUrl, QObject *parent)
    : QObject(parent)
    , m_role(role)
    , m_deviceId(deviceId.trimmed())
    , m_name(name.trimmed().isEmpty() ? QStringLiteral("Linux PC") : name.trimmed())
    , m_platform(platform.trimmed().isEmpty() ? QStringLiteral("linux") : platform.trimmed())
    , m_version(version.trimmed().isEmpty() ? QStringLiteral("0.1.0") : version.trimmed())
    , m_supportsP2P(supportsP2P)
{
    bool ok = false;
    m_url = normalizeRelayEndpoint(relayUrl, role, &ok);
    if (!ok) {
        m_lastError = QStringLiteral("Invalid relay URL.");
    }
    QString normalizedProxy;
    if (!normalizeProxyUrl(proxyUrl, &normalizedProxy)) {
        m_invalidProxy = true;
        m_lastError = QStringLiteral("Invalid proxy URL.");
    }
    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    m_socket->setProxy(createRelayProxy(normalizedProxy));
    m_timeout = new QTimer(this);
    m_timeout->setSingleShot(true);
    connect(m_socket, &QWebSocket::connected, this, &RelayClient::onConnected);
    connect(m_socket, &QWebSocket::disconnected, this, &RelayClient::onDisconnected);
    connect(m_socket, &QWebSocket::textMessageReceived, this, &RelayClient::onTextMessageReceived);
    connect(m_socket, &QWebSocket::binaryMessageReceived, this, &RelayClient::onBinaryMessageReceived);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(m_socket, &QWebSocket::errorOccurred, this, &RelayClient::onError);
#else
    connect(m_socket, qOverload<QAbstractSocket::SocketError>(&QWebSocket::error), this, &RelayClient::onError);
#endif
    connect(m_timeout, &QTimer::timeout, this, [this]() {
        const QString code = m_role == RelayClientRole::Host ? QStringLiteral("timeout") : QStringLiteral("timeout");
        if (m_role == RelayClientRole::Host) {
            emit registrationFailed(code, QStringLiteral("The relay server did not respond in time."));
        } else {
            emit connectFailed(code, QStringLiteral("The relay server did not respond in time."));
        }
    });
}

RelayClient::~RelayClient()
{
    disconnectFromRelay(QStringLiteral("disposed"));
}

bool RelayClient::isConnected() const
{
    return m_connected && !m_completed && m_socket
        && m_socket->state() == QAbstractSocket::ConnectedState;
}

void RelayClient::connectAndRegister()
{
    if (m_role != RelayClientRole::Host) {
        return;
    }
    if (m_invalidProxy) {
        emit registrationFailed(QStringLiteral("invalid_request"), QStringLiteral("Invalid proxy URL."));
        return;
    }
    if (!m_url.isValid()) {
        emit registrationFailed(QStringLiteral("invalid_request"), QStringLiteral("Invalid relay URL."));
        return;
    }
    m_socket->open(m_url);
}

void RelayClient::connectController()
{
    if (m_role != RelayClientRole::Controller) {
        return;
    }
    if (m_invalidProxy) {
        emit connectFailed(QStringLiteral("invalid_request"), QStringLiteral("Invalid proxy URL."));
        return;
    }
    if (!m_url.isValid()) {
        emit connectFailed(QStringLiteral("invalid_request"), QStringLiteral("Invalid relay URL."));
        return;
    }
    m_socket->open(m_url);
}

void RelayClient::openSession(const QString &targetId, const QString &controllerName, bool supportsP2P)
{
    if (m_role != RelayClientRole::Controller || !isConnected()) {
        emit connectFailed(QStringLiteral("relay_unreachable"), QStringLiteral("Not connected to the relay server."));
        return;
    }
    if (targetId.trimmed().isEmpty()) {
        emit connectFailed(QStringLiteral("invalid_request"), QStringLiteral("Target device ID is required."));
        return;
    }
    m_pendingRequestId = newGuid();
    SignalMessage msg;
    msg.type = QString::fromLatin1(SignalTypes::kConnect);
    msg.requestId = m_pendingRequestId;
    msg.targetId = targetId.trimmed();
    msg.controllerName = controllerName.trimmed().isEmpty() ? QStringLiteral("Controller") : controllerName.trimmed();
    msg.supportsP2P = supportsP2P;
    sendSignal(msg);
    m_timeout->start(kConnectTimeoutMs);
}

void RelayClient::onConnected()
{
    m_connected = true;
    m_completed = false;
    emit connected();
    if (m_role == RelayClientRole::Host) {
        SignalMessage msg;
        msg.type = QString::fromLatin1(SignalTypes::kRegister);
        msg.deviceId = m_deviceId;
        msg.name = m_name;
        msg.platform = m_platform;
        msg.version = m_version;
        msg.supportsP2P = m_supportsP2P;
        sendSignal(msg);
        m_timeout->start(kRegisterTimeoutMs);
    }
}

void RelayClient::onDisconnected()
{
    m_timeout->stop();
    failAll(QStringLiteral("connection_closed"));
}

void RelayClient::onError()
{
    const QString reason = m_connected ? QStringLiteral("connection_closed") : QStringLiteral("relay_unreachable");
    if (!m_connected) {
        m_timeout->stop();
        if (m_role == RelayClientRole::Host) {
            emit registrationFailed(reason, m_socket->errorString());
        } else {
            emit connectFailed(reason, QLatin1String("Could not connect to the relay server."));
        }
    }
    failAll(reason);
}

void RelayClient::onTextMessageReceived(const QString &message)
{
    handleText(message.toUtf8());
}

void RelayClient::onBinaryMessageReceived(const QByteArray &message)
{
    QByteArray sessionIdBytes;
    QByteArray payload;
    if (!RelayFraming::unwrap(message, sessionIdBytes, payload)) {
        return;
    }
    const QString key = guidKey(guidFromWireBytes(sessionIdBytes));
    if (key.isEmpty()) {
        return;
    }
    handleSessionMessage(key, true, payload);
}

void RelayClient::handleSessionMessage(const QString &sessionIdHex, bool isBinary, const QByteArray &payload)
{
    auto it = m_sessions.find(sessionIdHex);
    if (it == m_sessions.end() || !it.value()) {
        return;
    }
    if (isBinary) {
        it.value()->deliverBinary(payload);
    } else {
        it.value()->deliverText(QString::fromUtf8(payload));
    }
}

void RelayClient::handleText(const QByteArray &utf8)
{
    const SignalMessage msg = SignalMessage::deserialize(utf8);
    if (msg.type.isEmpty()) {
        return;
    }
    if (msg.type == QLatin1String(SignalTypes::kRegistered)) {
        m_timeout->stop();
        emit registered();
    } else if (msg.type == QLatin1String(SignalTypes::kRegisterFailed)) {
        m_timeout->stop();
        const QString code = msg.code.isEmpty() ? QStringLiteral("invalid_request") : msg.code;
        emit registrationFailed(code, msg.message);
    } else if (msg.type == QLatin1String(SignalTypes::kError)) {
        m_timeout->stop();
        const QString code = msg.code.isEmpty() ? QStringLiteral("error") : msg.code;
        if (m_role == RelayClientRole::Host) {
            emit registrationFailed(code, msg.message);
        } else {
            emit connectFailed(code, msg.message);
        }
    } else if (msg.type == QLatin1String(SignalTypes::kSessionCreated)) {
        m_timeout->stop();
        const QString idHex = guidKey(msg.sessionId);
        if (idHex.isEmpty()) {
            emit connectFailed(QStringLiteral("protocol_error"), QStringLiteral("Invalid session ID from relay."));
            return;
        }
        auto *transport = new RelaySessionTransport(
            this, idHex, false, QString(), msg.hostName.isEmpty() ? QStringLiteral("Remote PC") : msg.hostName,
            msg.p2p, msg.udpPort);
        m_sessions.insert(idHex, transport);
        emit sessionCreated(transport);
    } else if (msg.type == QLatin1String(SignalTypes::kConnectFailed)) {
        m_timeout->stop();
        const QString code = msg.code.isEmpty() ? QStringLiteral("connect_failed") : msg.code;
        emit connectFailed(code, msg.message);
    } else if (msg.type == QLatin1String(SignalTypes::kIncoming)) {
        if (m_role != RelayClientRole::Host) {
            return;
        }
        const QString idHex = guidKey(msg.sessionId);
        if (idHex.isEmpty() || m_sessions.contains(idHex)) {
            return;
        }
        auto *transport = new RelaySessionTransport(
            this, idHex, true,
            msg.controllerName.isEmpty() ? QStringLiteral("Controller") : msg.controllerName, m_name,
            msg.p2p, msg.udpPort);
        m_sessions.insert(idHex, transport);
        emit sessionOpened(transport);
    } else if (msg.type == QLatin1String(SignalTypes::kRelay)) {
        const QString idHex = guidKey(msg.sessionId);
        const QByteArray raw = QByteArray::fromBase64(msg.data.toLatin1());
        handleSessionMessage(idHex, false, raw);
    } else if (msg.type == QLatin1String(SignalTypes::kPeerLeft)) {
        const QString idHex = guidKey(msg.sessionId);
        auto it = m_sessions.find(idHex);
        if (it != m_sessions.end()) {
            QPointer<RelaySessionTransport> transport = it.value();
            m_sessions.erase(it);
            if (transport) {
                transport->completeFromPeer(QStringLiteral("peer_left"));
            }
        }
    }
}

void RelayClient::sendSignal(const SignalMessage &message)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    m_socket->sendTextMessage(QString::fromUtf8(message.serialize()));
}

bool RelayClient::sendRelayText(const QString &sessionIdHex, const QString &text)
{
    if (!isConnected()) {
        return false;
    }
    SignalMessage msg;
    msg.type = QString::fromLatin1(SignalTypes::kRelay);
    msg.sessionId = guidKey(sessionIdHex);
    msg.data = QString::fromLatin1(text.toUtf8().toBase64());
    sendSignal(msg);
    return true;
}

bool RelayClient::sendRelayBinary(const QString &sessionIdHex, const QByteArray &data)
{
    if (!isConnected()) {
        return false;
    }
    const QByteArray wireId = guidToWireBytes(sessionIdHex);
    if (wireId.size() != RelayFraming::kSessionIdLength) {
        return false;
    }
    const QByteArray frame = RelayFraming::wrap(wireId, data);
    m_socket->sendBinaryMessage(frame);
    return true;
}

void RelayClient::closeRelaySession(const QString &sessionIdHex, const QString &reason)
{
    const QString key = guidKey(sessionIdHex);
    auto it = m_sessions.find(key);
    if (it != m_sessions.end()) {
        QPointer<RelaySessionTransport> transport = it.value();
        m_sessions.erase(it);
        if (transport) {
            transport->completeLocally(QStringLiteral("closed"));
        }
    }
    if (isConnected()) {
        SignalMessage msg;
        msg.type = QString::fromLatin1(SignalTypes::kCloseSession);
        msg.sessionId = key;
        msg.reason = reason;
        sendSignal(msg);
    }
}

void RelayClient::removeSession(const QString &sessionIdHex)
{
    m_sessions.remove(guidKey(sessionIdHex));
}

void RelayClient::disconnectFromRelay(const QString &reason)
{
    m_timeout->stop();
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->close(QWebSocketProtocol::CloseCodeNormal, QStringLiteral("bye"));
    }
    failAll(reason);
}

void RelayClient::failAll(const QString &reason)
{
    if (m_completed) {
        return;
    }
    m_completed = true;
    m_connected = false;
    m_lastError = reason;
    const auto transports = m_sessions;
    m_sessions.clear();
    for (const auto &transport : transports) {
        if (transport) {
            transport->completeFromPeer(reason);
        }
    }
    emit connectionClosed(reason);
}

} // namespace drishti
