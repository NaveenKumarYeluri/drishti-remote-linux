#include "core/protocol/signaling.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace drishti {

// ---- SignalMessage ----

QByteArray SignalMessage::serialize() const
{
    QJsonObject obj;
    if (!type.isEmpty()) { obj[QStringLiteral("type")] = type; }
    if (!deviceId.isEmpty()) { obj[QStringLiteral("deviceId")] = deviceId; }
    if (!name.isEmpty()) { obj[QStringLiteral("name")] = name; }
    if (!platform.isEmpty()) { obj[QStringLiteral("platform")] = platform; }
    if (!version.isEmpty()) { obj[QStringLiteral("version")] = version; }
    if (!targetId.isEmpty()) { obj[QStringLiteral("targetId")] = targetId; }
    if (!requestId.isEmpty()) { obj[QStringLiteral("requestId")] = requestId; }
    if (!controllerName.isEmpty()) { obj[QStringLiteral("controllerName")] = controllerName; }
    if (!sessionId.isEmpty()) { obj[QStringLiteral("sessionId")] = sessionId; }
    if (!hostName.isEmpty()) { obj[QStringLiteral("hostName")] = hostName; }
    if (!data.isEmpty()) { obj[QStringLiteral("data")] = data; }
    if (!from.isEmpty()) { obj[QStringLiteral("from")] = from; }
    if (!reason.isEmpty()) { obj[QStringLiteral("reason")] = reason; }
    if (!code.isEmpty()) { obj[QStringLiteral("code")] = code; }
    if (!message.isEmpty()) { obj[QStringLiteral("message")] = message; }
    if (!serverName.isEmpty()) { obj[QStringLiteral("serverName")] = serverName; }
    if (protocolVersion > 0) { obj[QStringLiteral("protocolVersion")] = protocolVersion; }
    if (onlineHosts > 0) { obj[QStringLiteral("onlineHosts")] = onlineHosts; }
    if (activeSessions > 0) { obj[QStringLiteral("activeSessions")] = activeSessions; }
    if (supportsP2P) { obj[QStringLiteral("supportsP2P")] = supportsP2P; }
    if (p2p) { obj[QStringLiteral("p2p")] = p2p; }
    if (udpPort > 0) { obj[QStringLiteral("udpPort")] = udpPort; }

    QJsonDocument doc(obj);
    return doc.toJson(QJsonDocument::Compact);
}

SignalMessage SignalMessage::deserialize(const QByteArray &utf8)
{
    SignalMessage msg;
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(utf8, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return msg;
    }

    const auto obj = doc.object();
    auto s = [&](const QString &key) -> QString { return obj.value(key).toString(); };
    auto i = [&](const QString &key) -> int { return obj.value(key).toInt(); };
    auto b = [&](const QString &key) -> bool { return obj.value(key).toBool(); };

    msg.type = s(QStringLiteral("type"));
    msg.deviceId = s(QStringLiteral("deviceId"));
    msg.name = s(QStringLiteral("name"));
    msg.platform = s(QStringLiteral("platform"));
    msg.version = s(QStringLiteral("version"));
    msg.targetId = s(QStringLiteral("targetId"));
    msg.requestId = s(QStringLiteral("requestId"));
    msg.controllerName = s(QStringLiteral("controllerName"));
    msg.sessionId = s(QStringLiteral("sessionId"));
    msg.hostName = s(QStringLiteral("hostName"));
    msg.data = s(QStringLiteral("data"));
    msg.from = s(QStringLiteral("from"));
    msg.reason = s(QStringLiteral("reason"));
    msg.code = s(QStringLiteral("code"));
    msg.message = s(QStringLiteral("message"));
    msg.serverName = s(QStringLiteral("serverName"));
    msg.protocolVersion = i(QStringLiteral("protocolVersion"));
    msg.onlineHosts = i(QStringLiteral("onlineHosts"));
    msg.activeSessions = i(QStringLiteral("activeSessions"));
    msg.supportsP2P = b(QStringLiteral("supportsP2P"));
    msg.p2p = b(QStringLiteral("p2p"));
    msg.udpPort = i(QStringLiteral("udpPort"));

    return msg;
}

// ---- RelayFraming ----

QByteArray RelayFraming::wrap(const QByteArray &sessionId, const QByteArray &payload)
{
    QByteArray frame(kSessionIdLength + payload.size(), '\0');
    std::memcpy(frame.data(), sessionId.constData(), qMin(sessionId.size(), kSessionIdLength));
    std::memcpy(frame.data() + kSessionIdLength, payload.constData(), payload.size());
    return frame;
}

bool RelayFraming::unwrap(const QByteArray &frame, QByteArray &sessionId, QByteArray &payload)
{
    if (frame.size() < kSessionIdLength) {
        return false;
    }

    sessionId = QByteArray(frame.constData(), kSessionIdLength);
    payload = QByteArray(frame.constData() + kSessionIdLength, frame.size() - kSessionIdLength);
    return true;
}

} // namespace drishti
