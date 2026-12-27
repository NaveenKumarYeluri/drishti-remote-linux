#pragma once

#include <QByteArray>
#include <QString>

namespace drishti {

/// Signal message type names used on the relay WebSocket control channel (JSON text frames).
struct SignalTypes {
    // Host <-> server
    static constexpr const char *kRegister = "register";
    static constexpr const char *kRegistered = "registered";
    static constexpr const char *kRegisterFailed = "register_failed";
    static constexpr const char *kIncoming = "incoming";
    static constexpr const char *kPeerLeft = "peer_left";

    // Controller <-> server
    static constexpr const char *kConnect = "connect";
    static constexpr const char *kSessionCreated = "session_created";
    static constexpr const char *kConnectFailed = "connect_failed";

    // Session <-> server
    static constexpr const char *kRelay = "relay";
    static constexpr const char *kCloseSession = "close_session";

    // Common
    static constexpr const char *kError = "error";
    static constexpr const char *kInfo = "info";

    // Roles / failure codes
    static constexpr const char *kFromController = "controller";
    static constexpr const char *kFromHost = "host";
    static constexpr const char *kErrOffline = "offline";
    static constexpr const char *kErrIdTaken = "id_taken";
    static constexpr const char *kErrHostBusy = "host_busy";
    static constexpr const char *kErrHostUnreachable = "host_unreachable";
    static constexpr const char *kErrForbidden = "forbidden";
    static constexpr const char *kErrInvalidRequest = "invalid_request";
    static constexpr const char *kErrSessionNotFound = "session_not_found";
    static constexpr const char *kErrRateLimited = "rate_limited";
    static constexpr const char *kErrServerBusy = "server_busy";
    static constexpr const char *kErrRelayPaused = "relay_paused";
    static constexpr const char *kErrInvalidMessage = "invalid_message";
    static constexpr const char *kErrMessageTooLarge = "message_too_large";
};

/// Flat signaling envelope shared by the relay server and RelayClient.
struct SignalMessage {
    QString type;
    QString deviceId;
    QString name;
    QString platform;
    QString version;
    QString targetId;
    QString requestId;
    QString controllerName;
    QString sessionId;
    QString hostName;
    QString data;
    QString from;
    QString reason;
    QString code;
    QString message;
    QString serverName;
    int protocolVersion = 0;
    int onlineHosts = 0;
    int activeSessions = 0;
    bool supportsP2P = false;
    bool p2p = false;
    int udpPort = 0;

    QByteArray serialize() const;
    static SignalMessage deserialize(const QByteArray &utf8);
};

struct RelayFraming {
    static constexpr int kSessionIdLength = 16;

    static QByteArray wrap(const QByteArray &sessionId, const QByteArray &payload);
    static bool unwrap(const QByteArray &frame, QByteArray &sessionId, QByteArray &payload);
};

} // namespace drishti
