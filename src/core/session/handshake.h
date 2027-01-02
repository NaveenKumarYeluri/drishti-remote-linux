#pragma once

#include "core/crypto/srp.h"
#include "core/session/secure_session.h"
#include "core/transport/transport.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <functional>
#include <memory>

class QTimer;
class QJsonObject;

namespace drishti {

struct HostAuthOptions {
    QString identity = Srp::kDefaultIdentity;
    bool allowAttended = true;
    bool allowUnattended = false;
    SrpVerifier unattendedVerifier;
    std::function<QString()> oneTimeCodeProvider;
    bool forceViewOnly = false;
};

struct AuthContext {
    QString controllerName;
    QString authMode;
    TransportKind transportKind = TransportKind::DirectTcp;
    bool isUnattended = false;
    bool viewOnly = false;
    bool controllerSupportsAdpcmAudio = false;
};

struct HostHandshakeResult {
    bool success = false;
    std::shared_ptr<SecureSession> session;
    QString errorCode;
    QString errorMessage;
    QString authMode = QStringLiteral("code");
    QString controllerName = QStringLiteral("Controller");
    bool isUnattended = false;
    bool viewOnly = false;
    bool controllerSupportsAdpcmAudio = false;
};

struct ControllerHandshakeResult {
    bool success = false;
    std::shared_ptr<SecureSession> session;
    QString errorCode;
    QString errorMessage;
    bool viewOnly = false;
};

namespace HandshakeErrors {
constexpr const char *kInvalidRequest = "invalid_request";
constexpr const char *kVersionUnsupported = "version_unsupported";
constexpr const char *kConnectionsDisabled = "connections_disabled";
constexpr const char *kUnattendedDisabled = "unattended_disabled";
constexpr const char *kAuthFailed = "auth_failed";
constexpr const char *kRejected = "rejected";
constexpr const char *kApprovalTimeout = "approval_timeout";
constexpr const char *kTimeout = "timeout";
constexpr const char *kProtocolError = "protocol_error";
constexpr const char *kConnectionClosed = "connection_closed";
constexpr const char *kMissingCredentials = "missing_credentials";

QString toUserMessage(const QString &code);
} // namespace HandshakeErrors

/// SRP-6a handshake state machine over any text-capable transport (direct TCP or relay).
/// The same sequence is used by host and controller:
/// hello -> challenge -> proof -> ok -> (encrypted) accepted/rejected.
class SessionHandshake : public QObject {
    Q_OBJECT

public:
    static constexpr int kProtocolVersion = 1;
    static constexpr int kDefaultHandshakeTimeoutMs = 20000;
    static constexpr int kDefaultApprovalTimeoutMs = 90000;

    using ApproveCallback = std::function<void(const AuthContext &context, std::function<void(bool)> decision)>;

    static SessionHandshake *acceptAsHost(Transport *transport, const HostAuthOptions &options,
                                          ApproveCallback approve, int handshakeTimeoutMs = kDefaultHandshakeTimeoutMs,
                                          int approvalTimeoutMs = kDefaultApprovalTimeoutMs,
                                          QObject *parent = nullptr);
    static SessionHandshake *connectAsController(Transport *transport, const QString &secret,
                                                 const QString &authMode, const QString &controllerName,
                                                 bool viewOnly = false,
                                                 int handshakeTimeoutMs = kDefaultHandshakeTimeoutMs,
                                                 int approvalTimeoutMs = kDefaultApprovalTimeoutMs,
                                                 bool supportsAdpcmAudio = true,
                                                 QObject *parent = nullptr);

signals:
    void hostFinished(const HostHandshakeResult &result);
    void controllerFinished(const ControllerHandshakeResult &result);

private slots:
    void onFrameReceived(const TransportFrame &frame);
    void onTransportClosed(const QString &reason);
    void onTimerTimeout();

private:
    enum class Role { Host, Controller };
    enum class State {
        HostWaitHello,
        HostWaitProof,
        HostWaitApproval,
        ControllerWaitChallenge,
        ControllerWaitOk,
        ControllerWaitApproval,
        Done,
    };

    SessionHandshake(Role role, Transport *transport, int handshakeTimeoutMs, QObject *parent);

    void startHost(const HostAuthOptions &options, ApproveCallback approve, int approvalTimeoutMs);
    void startController(const QString &secret, const QString &authMode, const QString &controllerName,
                         bool viewOnly, bool supportsAdpcmAudio, int approvalTimeoutMs);

    void handleHostText(const QByteArray &utf8);
    void handleControllerText(const QByteArray &utf8);
    void finishHost(const HostHandshakeResult &result);
    void finishController(const ControllerHandshakeResult &result);
    void failHost(const QString &code, const QString &message = {});
    void failController(const QString &code, const QString &message = {});
    void sendJson(const QJsonObject &obj);
    void sendWireError(const QString &code, const QString &message);
    void enterApprovalWait(int approvalTimeoutMs);
    void onControllerSessionPacket(const SessionPacket &packet);
    void onControllerSessionClosed(const QString &reason);

    Role m_role;
    State m_state = State::Done;
    QPointer<Transport> m_transport;
    QTimer *m_timer = nullptr;
    int m_handshakeTimeoutMs;
    int m_approvalTimeoutMs;

    // Host state
    HostAuthOptions m_options;
    ApproveCallback m_approve;
    std::unique_ptr<SrpHostSession> m_hostSrp;
    AuthContext m_context;
    bool m_approvalWait = false;

    // Controller state
    QString m_secret;
    QString m_authMode;
    QString m_controllerName;
    bool m_requestedViewOnly = false;
    bool m_supportsAdpcmAudio = true;
    std::unique_ptr<SrpClientSession> m_clientSrp;
    std::shared_ptr<SecureSession> m_session;
};

} // namespace drishti

Q_DECLARE_METATYPE(drishti::HostHandshakeResult)
Q_DECLARE_METATYPE(drishti::ControllerHandshakeResult)
