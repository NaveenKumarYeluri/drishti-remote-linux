#include "relay_hub.h"

#include "core/protocol/guid.h"
#include "core/protocol/signaling.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QWebSocket>
#include <QWebSocketProtocol>

namespace drishti {

namespace {

constexpr int kProtocolVersion = 1;

bool isValidDeviceId(const QString &deviceId)
{
    if (deviceId.size() != 9) {
        return false;
    }
    for (const QChar ch : deviceId) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
            return false;
        }
    }
    return true;
}

QString sanitize(const QString &value, const QString &fallback, int maxLength)
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty()) {
        return fallback.isEmpty() ? QString() : fallback.left(maxLength);
    }
    return trimmed.left(maxLength);
}

void tell(QWebSocket *socket, const QByteArray &json)
{
    if (socket && socket->state() == QAbstractSocket::ConnectedState) {
        socket->sendTextMessage(QString::fromUtf8(json));
    }
}

void tellMsg(QWebSocket *socket, const SignalMessage &message)
{
    tell(socket, message.serialize());
}

void tellError(QWebSocket *socket, const QString &code, const QString &message)
{
    SignalMessage err;
    err.type = QString::fromLatin1(SignalTypes::kError);
    err.code = code;
    err.message = message;
    tellMsg(socket, err);
}

} // namespace

RelayHub::RelayHub(QObject *parent)
    : QObject(parent)
{
}

RelayHub::~RelayHub()
{
    const auto hosts = m_hosts;
    m_hosts.clear();
    for (HostConn *host : hosts) {
        delete host;
    }
    const auto controllers = m_controllers;
    m_controllers.clear();
    for (ControllerConn *controller : controllers) {
        delete controller;
    }
}

void RelayHub::attachHost(QWebSocket *socket)
{
    if (!socket) {
        return;
    }
    socket->setParent(this);
    connect(socket, &QWebSocket::textMessageReceived, this, [this, socket](const QString &text) {
        onHostText(socket, text);
    });
    connect(socket, &QWebSocket::binaryMessageReceived, this,
            [this, socket](const QByteArray &data) { onHostBinary(socket, data); });
    connect(socket, &QWebSocket::disconnected, this, [this, socket]() { onHostDisconnected(socket); });
}

void RelayHub::attachController(QWebSocket *socket)
{
    if (!socket) {
        return;
    }
    socket->setParent(this);
    auto *conn = new ControllerConn;
    conn->socket = socket;
    m_controllers.insert(socket, conn);
    connect(socket, &QWebSocket::textMessageReceived, this, [this, socket](const QString &text) {
        onControllerText(socket, text);
    });
    connect(socket, &QWebSocket::binaryMessageReceived, this,
            [this, socket](const QByteArray &data) { onControllerBinary(socket, data); });
    connect(socket, &QWebSocket::disconnected, this, [this, socket]() { onControllerDisconnected(socket); });
}

RelayHub::HostConn *RelayHub::hostForSocket(QWebSocket *socket) const
{
    for (HostConn *host : m_hosts) {
        if (host->socket == socket) {
            return host;
        }
    }
    return nullptr;
}

RelayHub::ControllerConn *RelayHub::controllerForSocket(QWebSocket *socket) const
{
    return m_controllers.value(socket, nullptr);
}

bool RelayHub::trySessionKey(const QString &sessionId, QString &key)
{
    key = guidKey(sessionId);
    return !key.isEmpty();
}

void RelayHub::onHostText(QWebSocket *socket, const QString &text)
{
    if (!socket) {
        return;
    }
    if (text.size() * 2 > kMaxWebSocketMessageBytes * 3) {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrMessageTooLarge),
                  QStringLiteral("Message exceeds the maximum size."));
        socket->close(QWebSocketProtocol::CloseCodeTooMuchData, QStringLiteral("message_too_large"));
        return;
    }
    HostConn *host = hostForSocket(socket);
    if (!host) {
        bool keepOpen = false;
        handleHostRegister(socket, text, keepOpen);
        return;
    }
    const SignalMessage message = SignalMessage::deserialize(text.toUtf8());
    if (message.type.isEmpty()) {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrInvalidMessage),
                  QStringLiteral("Malformed JSON message"));
        return;
    }
    if (message.type == QLatin1String(SignalTypes::kRelay)) {
        handleHostRelay(host, message);
    } else if (message.type == QLatin1String(SignalTypes::kCloseSession)) {
        QString key;
        if (trySessionKey(message.sessionId, key) && host->sessions.contains(key)) {
            closeSession(key, sanitize(message.reason, QStringLiteral("host_closed"), 64), socket);
        }
    } else {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrInvalidMessage),
                  QStringLiteral("Unsupported message type '%1'.").arg(message.type));
    }
}

void RelayHub::handleHostRegister(QWebSocket *socket, const QString &text, bool &keepOpen)
{
    keepOpen = false;
    const SignalMessage registerMsg = SignalMessage::deserialize(text.toUtf8());
    if (registerMsg.type != QLatin1String(SignalTypes::kRegister)) {
        SignalMessage err;
        err.type = QString::fromLatin1(SignalTypes::kError);
        err.code = QString::fromLatin1(SignalTypes::kErrInvalidMessage);
        err.message = QStringLiteral("Expected a register message.");
        tell(socket, err.serialize());
        socket->close(QWebSocketProtocol::CloseCodePolicyViolated, QStringLiteral("Expected a register message."));
        return;
    }
    const QString deviceId = registerMsg.deviceId.trimmed();
    if (!isValidDeviceId(deviceId)) {
        SignalMessage failed;
        failed.type = QString::fromLatin1(SignalTypes::kRegisterFailed);
        failed.code = QString::fromLatin1(SignalTypes::kErrInvalidRequest);
        failed.message = QStringLiteral("Device ID must be exactly 9 digits.");
        failed.deviceId = deviceId;
        tell(socket, failed.serialize());
        socket->close(QWebSocketProtocol::CloseCodePolicyViolated, failed.message);
        return;
    }
    if (m_paused) {
        SignalMessage failed;
        failed.type = QString::fromLatin1(SignalTypes::kRegisterFailed);
        failed.code = QString::fromLatin1(SignalTypes::kErrRelayPaused);
        failed.message = QStringLiteral("The relay server is paused. Try again shortly.");
        failed.deviceId = deviceId;
        tell(socket, failed.serialize());
        socket->close(QWebSocketProtocol::CloseCodeNormal, QStringLiteral("paused"));
        return;
    }
    if (m_hosts.contains(deviceId)) {
        SignalMessage failed;
        failed.type = QString::fromLatin1(SignalTypes::kRegisterFailed);
        failed.code = QString::fromLatin1(SignalTypes::kErrIdTaken);
        failed.message = QStringLiteral("That device ID is already online. Generate a new ID and try again.");
        failed.deviceId = deviceId;
        tell(socket, failed.serialize());
        socket->close(QWebSocketProtocol::CloseCodeNormal, QStringLiteral("id_taken"));
        return;
    }
    auto *host = new HostConn;
    host->deviceId = deviceId;
    host->name = sanitize(registerMsg.name, QStringLiteral("Linux PC"), 64);
    host->platform = sanitize(registerMsg.platform, QStringLiteral("linux"), 32);
    host->version = sanitize(registerMsg.version, QStringLiteral("0.0.0"), 32);
    host->supportsP2P = registerMsg.supportsP2P;
    host->socket = socket;
    m_hosts.insert(deviceId, host);

    SignalMessage registered;
    registered.type = QString::fromLatin1(SignalTypes::kRegistered);
    registered.deviceId = deviceId;
    registered.serverName = QStringLiteral("Drishti Relay");
    registered.protocolVersion = kProtocolVersion;
    if (m_udpReflectorPort > 0) {
        registered.udpPort = m_udpReflectorPort;
    }
    tellMsg(socket, registered);
    keepOpen = true;
}

void RelayHub::onHostBinary(QWebSocket *socket, const QByteArray &data)
{
    HostConn *host = hostForSocket(socket);
    if (!host) {
        return;
    }
    QByteArray sidBytes;
    QByteArray payload;
    if (!RelayFraming::unwrap(data, sidBytes, payload)) {
        return;
    }
    const QString key = guidKey(guidFromWireBytes(sidBytes));
    if (key.isEmpty() || !host->sessions.contains(key)) {
        return;
    }
    const auto it = m_sessions.constFind(key);
    if (it == m_sessions.constEnd() || !it->controllerSocket) {
        return;
    }
    it->controllerSocket->sendBinaryMessage(data);
}

void RelayHub::removeHost(HostConn *host)
{
    if (!host) {
        return;
    }
    m_hosts.remove(host->deviceId);
    const QList<QString> sessionIds = host->sessions.values();
    for (const QString &sessionId : sessionIds) {
        closeSession(sessionId, QStringLiteral("host_disconnected"), host->socket);
    }
    delete host;
}

void RelayHub::onHostDisconnected(QWebSocket *socket)
{
    HostConn *host = hostForSocket(socket);
    if (host) {
        removeHost(host);
    }
    if (socket && socket->parent() == this) {
        socket->deleteLater();
    }
}

void RelayHub::onControllerText(QWebSocket *socket, const QString &text)
{
    if (!socket) {
        return;
    }
    if (text.size() > kMaxWebSocketMessageBytes) {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrMessageTooLarge),
                  QStringLiteral("Message exceeds the maximum size."));
        socket->close(QWebSocketProtocol::CloseCodeTooMuchData, QStringLiteral("message_too_large"));
        return;
    }
    const SignalMessage message = SignalMessage::deserialize(text.toUtf8());
    if (message.type.isEmpty()) {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrInvalidMessage),
                  QStringLiteral("Malformed JSON message."));
        return;
    }
    handleControllerMessage(socket, text);
}

void RelayHub::handleControllerMessage(QWebSocket *socket, const QString &text)
{
    ControllerConn *controller = controllerForSocket(socket);
    if (!controller) {
        return;
    }
    const SignalMessage message = SignalMessage::deserialize(text.toUtf8());
    if (message.type == QLatin1String(SignalTypes::kConnect)) {
        handleConnect(controller, message);
    } else if (message.type == QLatin1String(SignalTypes::kRelay)) {
        handleControllerRelay(controller, message);
    } else if (message.type == QLatin1String(SignalTypes::kCloseSession)) {
        handleCloseSession(socket, &controller->sessions, message);
    } else {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrInvalidMessage),
                  QStringLiteral("Unsupported message type '%1'.").arg(message.type));
    }
}

void RelayHub::handleConnect(ControllerConn *controller, const SignalMessage &message)
{
    QWebSocket *socket = controller->socket;
    const QString requestId = sanitize(message.requestId, QString(), 64);
    const QString targetId = message.targetId.trimmed();
    auto sendConnectFailed = [&](const QString &code, const QString &msg) {
        SignalMessage failed;
        failed.type = QString::fromLatin1(SignalTypes::kConnectFailed);
        failed.requestId = requestId;
        failed.code = code;
        failed.message = msg;
        if (socket) {
            tellMsg(socket, failed);
        }
    };

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    controller->connects.enqueue(now);
    while (!controller->connects.isEmpty() && now - controller->connects.head() > 60000) {
        controller->connects.dequeue();
    }
    if (controller->connects.size() > kMaxPendingConnectsPerMinute) {
        sendConnectFailed(QString::fromLatin1(SignalTypes::kErrRateLimited),
                          QStringLiteral("Too many connection attempts. Wait a minute and try again."));
        return;
    }
    if (!isValidDeviceId(targetId)) {
        sendConnectFailed(QString::fromLatin1(SignalTypes::kErrInvalidRequest),
                          QStringLiteral("Remote ID must be exactly 9 digits."));
        return;
    }
    if (m_paused) {
        sendConnectFailed(QString::fromLatin1(SignalTypes::kErrRelayPaused),
                          QStringLiteral("The relay server is paused. Try again shortly."));
        return;
    }
    HostConn *host = m_hosts.value(targetId, nullptr);
    if (!host || !host->socket) {
        sendConnectFailed(QString::fromLatin1(SignalTypes::kErrOffline),
                          QStringLiteral("That device is offline or does not exist on this relay."));
        return;
    }
    if (host->sessions.size() >= kMaxSessionsPerHost) {
        sendConnectFailed(QString::fromLatin1(SignalTypes::kErrHostBusy),
                          QStringLiteral("The remote device already has the maximum number of active sessions."));
        return;
    }
    const QString sessionId = guidKey(newGuid());
    if (sessionId.isEmpty() || m_sessions.contains(sessionId)) {
        sendConnectFailed(QString::fromLatin1(SignalTypes::kErrServerBusy),
                          QStringLiteral("Could not allocate a session. Try again."));
        return;
    }
    const QString controllerName = sanitize(message.controllerName, QStringLiteral("Controller"), 64);
    Session session;
    session.id = sessionId;
    session.hostDeviceId = targetId;
    session.hostSocket = host->socket;
    session.controllerSocket = socket;
    session.controllerName = controllerName;
    m_sessions.insert(sessionId, session);
    host->sessions.insert(sessionId);
    controller->sessions.insert(sessionId);

    const bool p2p = m_udpReflectorPort > 0 && host->supportsP2P && message.supportsP2P;
    SignalMessage incoming;
    incoming.type = QString::fromLatin1(SignalTypes::kIncoming);
    incoming.sessionId = sessionId;
    incoming.controllerName = controllerName;
    incoming.p2p = p2p;
    if (m_udpReflectorPort > 0) {
        incoming.udpPort = m_udpReflectorPort;
    }
    if (!host->socket || host->socket->state() != QAbstractSocket::ConnectedState) {
        host->sessions.remove(sessionId);
        controller->sessions.remove(sessionId);
        m_sessions.remove(sessionId);
        sendConnectFailed(QString::fromLatin1(SignalTypes::kErrHostUnreachable),
                          QStringLiteral("The remote device could not be reached."));
        return;
    }
    tellMsg(host->socket, incoming);
    if (host->sessions.size() > kMaxSessionsPerHost) {
        host->sessions.remove(sessionId);
        controller->sessions.remove(sessionId);
        m_sessions.remove(sessionId);
        sendConnectFailed(QString::fromLatin1(SignalTypes::kErrHostUnreachable),
                          QStringLiteral("The remote device could not be reached."));
        return;
    }

    SignalMessage created;
    created.type = QString::fromLatin1(SignalTypes::kSessionCreated);
    created.requestId = requestId;
    created.sessionId = sessionId;
    created.hostName = host->name;
    created.p2p = p2p;
    if (m_udpReflectorPort > 0) {
        created.udpPort = m_udpReflectorPort;
    }
    if (socket) {
        tellMsg(socket, created);
    }
}

void RelayHub::handleHostRelay(HostConn *host, const SignalMessage &message)
{
    QWebSocket *socket = host->socket;
    QString key;
    if (!trySessionKey(message.sessionId, key) || !host->sessions.contains(key)
        || !m_sessions.contains(key)) {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrSessionNotFound),
                  QStringLiteral("Unknown or unauthorized session."));
        return;
    }
    if (message.data.size() > kMaxTextRelayCharacters) {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrMessageTooLarge),
                  QStringLiteral("Relay payload is too large."));
        return;
    }
    const Session session = m_sessions.value(key);
    SignalMessage relay;
    relay.type = QString::fromLatin1(SignalTypes::kRelay);
    relay.sessionId = key;
    relay.from = QString::fromLatin1(SignalTypes::kFromHost);
    relay.data = message.data;
    tellMsg(session.controllerSocket, relay);
}

void RelayHub::handleControllerRelay(ControllerConn *controller, const SignalMessage &message)
{
    QWebSocket *socket = controller->socket;
    QString key;
    if (!trySessionKey(message.sessionId, key) || !controller->sessions.contains(key)
        || !m_sessions.contains(key)) {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrForbidden),
                  QStringLiteral("Unknown or unauthorized session."));
        return;
    }
    if (message.data.size() > kMaxTextRelayCharacters) {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrMessageTooLarge),
                  QStringLiteral("Relay payload is too large."));
        return;
    }
    const Session session = m_sessions.value(key);
    SignalMessage relay;
    relay.type = QString::fromLatin1(SignalTypes::kRelay);
    relay.sessionId = key;
    relay.from = QString::fromLatin1(SignalTypes::kFromController);
    relay.data = message.data;
    tellMsg(session.hostSocket, relay);
}

void RelayHub::onControllerBinary(QWebSocket *socket, const QByteArray &data)
{
    ControllerConn *controller = controllerForSocket(socket);
    if (!controller) {
        return;
    }
    QByteArray sidBytes;
    QByteArray payload;
    if (!RelayFraming::unwrap(data, sidBytes, payload)) {
        return;
    }
    const QString key = guidKey(guidFromWireBytes(sidBytes));
    if (key.isEmpty() || !controller->sessions.contains(key) || !m_sessions.contains(key)) {
        return;
    }
    const Session session = m_sessions.value(key);
    if (session.hostSocket) {
        session.hostSocket->sendBinaryMessage(data);
    }
}

void RelayHub::handleCloseSession(QWebSocket *socket, QSet<QString> *owned, const SignalMessage &message)
{
    QString key;
    if (trySessionKey(message.sessionId, key) && owned->contains(key)) {
        closeSession(key, sanitize(message.reason, QStringLiteral("closed_by_peer"), 64), socket);
    } else {
        sendError(socket, QString::fromLatin1(SignalTypes::kErrForbidden),
                  QStringLiteral("Unknown or unauthorized session."));
    }
}

void RelayHub::closeSession(const QString &sessionId, const QString &reason, QWebSocket *initiator)
{
    const QString key = guidKey(sessionId);
    auto it = m_sessions.find(key);
    if (it == m_sessions.end()) {
        return;
    }
    const Session session = it.value();
    m_sessions.erase(it);
    if (HostConn *host = m_hosts.value(session.hostDeviceId, nullptr)) {
        host->sessions.remove(key);
    }
    if (ControllerConn *controller = controllerForSocket(session.controllerSocket)) {
        controller->sessions.remove(key);
    }
    QWebSocket *other = initiator == session.hostSocket.data() ? session.controllerSocket.data()
                                                                : session.hostSocket.data();
    SignalMessage left;
    left.type = QString::fromLatin1(SignalTypes::kPeerLeft);
    left.sessionId = key;
    left.reason = reason;
    if (other) {
        tellMsg(other, left);
    }
}

void RelayHub::onControllerDisconnected(QWebSocket *socket)
{
    if (!socket) {
        return;
    }
    ControllerConn *controller = m_controllers.take(socket);
    if (!controller) {
        return;
    }
    const QList<QString> sessionIds = controller->sessions.values();
    controller->sessions.clear();
    for (const QString &sessionId : sessionIds) {
        closeSession(sessionId, QStringLiteral("controller_disconnected"), socket);
    }
    delete controller;
    socket->deleteLater();
}

void RelayHub::sendText(QWebSocket *socket, const SignalMessage &message)
{
    tellMsg(socket, message);
}

void RelayHub::sendJson(QWebSocket *socket, const QByteArray &json)
{
    tell(socket, json);
}

void RelayHub::sendError(QWebSocket *socket, const QString &code, const QString &message)
{
    tellError(socket, code, message);
}

void RelayHub::sendAndClose(QWebSocket *socket, const QByteArray &json)
{
    tell(socket, json);
    if (socket) {
        socket->close(QWebSocketProtocol::CloseCodePolicyViolated, QStringLiteral("rejected"));
    }
}

} // namespace drishti
