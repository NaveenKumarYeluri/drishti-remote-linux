#include "core/session/handshake.h"

#include "core/crypto/one_time_code.h"
#include "core/protocol/packets.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <cmath>
#include <limits>

namespace drishti {

namespace {

QString sanitizeName(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        return QStringLiteral("Controller");
    }
    return trimmed.left(64);
}

bool parseJsonObject(const QByteArray &utf8, QJsonObject &out)
{
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(utf8, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    out = doc.object();
    return true;
}

/// Mirrors GetInt in the Windows edition: only whole JSON numbers in the Int32 range are accepted.
bool parseJsonInt(const QJsonValue &value, int &out)
{
    if (!value.isDouble()) {
        return false;
    }
    const double number = value.toDouble();
    if (number != std::trunc(number) || number < std::numeric_limits<int>::min()
        || number > std::numeric_limits<int>::max()) {
        return false;
    }
    out = static_cast<int>(number);
    return true;
}

QStringList parseSupportedKdfs(const QJsonValue &value)
{
    QStringList result;
    if (!value.isArray()) {
        return result;
    }
    const QJsonArray items = value.toArray();
    for (const QJsonValue &item : items) {
        if (!item.isString()) {
            continue;
        }
        const QString text = item.toString();
        if (!text.trimmed().isEmpty() && !result.contains(text)) {
            result.append(text);
        }
    }
    return result;
}

} // namespace

namespace HandshakeErrors {

QString toUserMessage(const QString &code)
{
    if (code == QLatin1String(kAuthFailed)) {
        return QStringLiteral("The security code or password is incorrect.");
    }
    if (code == QLatin1String(kRejected)) {
        return QStringLiteral("The remote user denied the connection request.");
    }
    if (code == QLatin1String(kApprovalTimeout)) {
        return QStringLiteral("The remote user did not respond to the connection request in time.");
    }
    if (code == QLatin1String(kConnectionsDisabled)) {
        return QStringLiteral("The remote device is not accepting connections right now.");
    }
    if (code == QLatin1String(kUnattendedDisabled)) {
        return QStringLiteral("Unattended access is not enabled on the remote device. Use its one-time code instead.");
    }
    if (code == QLatin1String(kTimeout)) {
        return QStringLiteral("The connection timed out. Check the address and network, then try again.");
    }
    if (code == QLatin1String(kConnectionClosed)) {
        return QStringLiteral("The connection was closed before the session could start.");
    }
    if (code == QLatin1String(kMissingCredentials)) {
        return QStringLiteral("Enter the security code or password.");
    }
    if (code == QLatin1String(kVersionUnsupported)) {
        return QStringLiteral("The remote device is running an incompatible protocol version.");
    }
    if (code == QLatin1String(kProtocolError)) {
        return QStringLiteral("The remote device sent an unexpected response.");
    }
    return QStringLiteral("The connection could not be established.");
}

} // namespace HandshakeErrors

SessionHandshake::SessionHandshake(Role role, Transport *transport, int handshakeTimeoutMs, QObject *parent)
    : QObject(parent)
    , m_role(role)
    , m_transport(transport)
    , m_handshakeTimeoutMs(handshakeTimeoutMs)
{
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, &SessionHandshake::onTimerTimeout);
}

SessionHandshake *SessionHandshake::acceptAsHost(Transport *transport, const HostAuthOptions &options,
                                                 ApproveCallback approve, int handshakeTimeoutMs,
                                                 int approvalTimeoutMs, QObject *parent)
{
    auto *handshake = new SessionHandshake(Role::Host, transport, handshakeTimeoutMs, parent);
    handshake->startHost(options, std::move(approve), approvalTimeoutMs);
    return handshake;
}

SessionHandshake *SessionHandshake::connectAsController(Transport *transport, const QString &secret,
                                                        const QString &authMode, const QString &controllerName,
                                                        bool viewOnly, int handshakeTimeoutMs,
                                                        int approvalTimeoutMs, bool supportsAdpcmAudio,
                                                        QObject *parent)
{
    auto *handshake = new SessionHandshake(Role::Controller, transport, handshakeTimeoutMs, parent);
    handshake->startController(secret, authMode, controllerName, viewOnly, supportsAdpcmAudio,
                               approvalTimeoutMs);
    return handshake;
}

void SessionHandshake::startHost(const HostAuthOptions &options, ApproveCallback approve, int approvalTimeoutMs)
{
    m_options = options;
    m_approve = std::move(approve);
    m_approvalTimeoutMs = approvalTimeoutMs;
    m_state = State::HostWaitHello;
    m_timer->start(m_handshakeTimeoutMs);
    if (m_transport) {
        connect(m_transport, &Transport::frameReceived, this, &SessionHandshake::onFrameReceived);
        connect(m_transport, &Transport::closed, this, &SessionHandshake::onTransportClosed);
    }
}

void SessionHandshake::startController(const QString &secret, const QString &authMode,
                                       const QString &controllerName, bool viewOnly, bool supportsAdpcmAudio,
                                       int approvalTimeoutMs)
{
    m_approvalTimeoutMs = approvalTimeoutMs;
    m_authMode = authMode;
    m_controllerName = sanitizeName(controllerName);
    m_requestedViewOnly = viewOnly;
    m_supportsAdpcmAudio = supportsAdpcmAudio;
    m_secret = authMode == QLatin1String(ControlTypes::kAuthCode) ? OneTimeCode::normalize(secret) : secret;

    if (m_authMode != QLatin1String(ControlTypes::kAuthCode)
        && m_authMode != QLatin1String(ControlTypes::kAuthPassword)) {
        QTimer::singleShot(0, this, [this]() {
            finishController(ControllerHandshakeResult {false, nullptr, QStringLiteral("invalid_request"),
                HandshakeErrors::toUserMessage(QStringLiteral("invalid_request")), false});
        });
        return;
    }
    if (m_secret.isEmpty()) {
        QTimer::singleShot(0, this, [this]() {
            finishController(ControllerHandshakeResult {false, nullptr,
                QString::fromLatin1(HandshakeErrors::kMissingCredentials),
                HandshakeErrors::toUserMessage(QString::fromLatin1(HandshakeErrors::kMissingCredentials)), false});
        });
        return;
    }

    m_state = State::ControllerWaitChallenge;
    m_timer->start(m_handshakeTimeoutMs);
    if (m_transport) {
        connect(m_transport, &Transport::frameReceived, this, &SessionHandshake::onFrameReceived);
        connect(m_transport, &Transport::closed, this, &SessionHandshake::onTransportClosed);
        QJsonObject hello;
        hello[QStringLiteral("t")] = QStringLiteral("hello");
        hello[QStringLiteral("v")] = kProtocolVersion;
        hello[QStringLiteral("auth")] = m_authMode;
        hello[QStringLiteral("name")] = m_controllerName;
        hello[QStringLiteral("viewOnly")] = m_requestedViewOnly;
        if (m_supportsAdpcmAudio) {
            hello[QStringLiteral("supportsAdpcmAudio")] = true;
        }
        QJsonArray supportedKdfs;
        for (const QString &kdf : Srp::supportedKdfs()) {
            supportedKdfs.append(kdf);
        }
        hello[QStringLiteral("supportedKdfs")] = supportedKdfs;
        sendJson(hello);
    }
}

void SessionHandshake::sendJson(const QJsonObject &obj)
{
    if (m_transport && m_transport->isOpen()) {
        m_transport->sendText(QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)));
    }
}

void SessionHandshake::sendWireError(const QString &code, const QString &message)
{
    QJsonObject obj;
    obj[QStringLiteral("t")] = QStringLiteral("error");
    obj[QStringLiteral("code")] = code;
    obj[QStringLiteral("message")] = message.isEmpty() ? HandshakeErrors::toUserMessage(code) : message;
    sendJson(obj);
}

void SessionHandshake::onFrameReceived(const TransportFrame &frame)
{
    if (frame.kind != TransportFrame::Kind::Text) {
        return;
    }
    const QByteArray utf8 = frame.text.toUtf8();
    if (m_role == Role::Host) {
        handleHostText(utf8);
    } else {
        handleControllerText(utf8);
    }
}

void SessionHandshake::handleHostText(const QByteArray &utf8)
{
    QJsonObject obj;
    if (!parseJsonObject(utf8, obj)) {
        sendWireError(QString::fromLatin1(HandshakeErrors::kInvalidRequest), QStringLiteral("Malformed JSON."));
        failHost(QString::fromLatin1(HandshakeErrors::kInvalidRequest));
        return;
    }
    const QString t = obj.value(QStringLiteral("t")).toString();

    if (m_state == State::HostWaitHello) {
        if (t != QLatin1String("hello")) {
            sendWireError(QString::fromLatin1(HandshakeErrors::kInvalidRequest), QStringLiteral("Expected hello."));
            failHost(QString::fromLatin1(HandshakeErrors::kInvalidRequest));
            return;
        }
        if (obj.value(QStringLiteral("v")).toInt(-1) != kProtocolVersion) {
            sendWireError(QString::fromLatin1(HandshakeErrors::kVersionUnsupported),
                          QStringLiteral("Unsupported protocol version."));
            failHost(QString::fromLatin1(HandshakeErrors::kVersionUnsupported));
            return;
        }
        const QString controllerName = sanitizeName(obj.value(QStringLiteral("name")).toString());
        const bool requestedViewOnly = obj.value(QStringLiteral("viewOnly")).toBool(false);
        const bool supportsAdpcmAudio = obj.value(QStringLiteral("supportsAdpcmAudio")).toBool(false);
        const QStringList supportedKdfs = parseSupportedKdfs(obj.value(QStringLiteral("supportedKdfs")));
        const QString auth = obj.value(QStringLiteral("auth")).toString();
        if (auth != QLatin1String(ControlTypes::kAuthCode)
            && auth != QLatin1String(ControlTypes::kAuthPassword)) {
            sendWireError(QString::fromLatin1(HandshakeErrors::kInvalidRequest),
                          QStringLiteral("Unknown authentication mode."));
            failHost(QString::fromLatin1(HandshakeErrors::kInvalidRequest));
            return;
        }

        const bool isUnattended = auth == QLatin1String(ControlTypes::kAuthPassword);
        m_context = AuthContext {controllerName, auth, m_transport ? m_transport->kind() : TransportKind::DirectTcp,
                                 isUnattended, requestedViewOnly || m_options.forceViewOnly,
                                 supportsAdpcmAudio};

        SrpVerifier verifier;
        if (isUnattended) {
            if (!m_options.allowUnattended || !m_options.unattendedVerifier.isValid()) {
                sendWireError(QString::fromLatin1(HandshakeErrors::kUnattendedDisabled),
                              QStringLiteral("Unattended access is not enabled."));
                failHost(QString::fromLatin1(HandshakeErrors::kUnattendedDisabled));
                return;
            }
            verifier = m_options.unattendedVerifier;
            if (verifier.isPbkdf2()
                && !supportedKdfs.contains(QString::fromLatin1(Srp::kKdfPbkdf2Sha256V1))) {
                const QString code = QString::fromLatin1(HandshakeErrors::kVersionUnsupported);
                const QString message
                    = QStringLiteral("Please update your client to connect with this host's unattended password.");
                sendWireError(code, message);
                failHost(code, message);
                return;
            }
        } else {
            if (!m_options.allowAttended || !m_options.oneTimeCodeProvider) {
                sendWireError(QString::fromLatin1(HandshakeErrors::kConnectionsDisabled),
                              QStringLiteral("Attended connections are disabled."));
                failHost(QString::fromLatin1(HandshakeErrors::kConnectionsDisabled));
                return;
            }
            const QString code = OneTimeCode::normalize(m_options.oneTimeCodeProvider());
            if (code.isEmpty()) {
                sendWireError(QString::fromLatin1(HandshakeErrors::kConnectionsDisabled),
                              QStringLiteral("No one-time code is available."));
                failHost(QString::fromLatin1(HandshakeErrors::kConnectionsDisabled));
                return;
            }
            verifier = Srp::createVerifier(m_options.identity, code);
        }

        try {
            m_hostSrp = std::make_unique<SrpHostSession>(verifier);
        } catch (...) {
            sendWireError(QString::fromLatin1(HandshakeErrors::kConnectionsDisabled),
                          QStringLiteral("Host credentials are invalid."));
            failHost(QString::fromLatin1(HandshakeErrors::kConnectionsDisabled));
            return;
        }

        QJsonObject challenge;
        challenge[QStringLiteral("t")] = QStringLiteral("challenge");
        challenge[QStringLiteral("salt")] = QString::fromLatin1(m_hostSrp->salt().toBase64());
        challenge[QStringLiteral("b")] = QString::fromLatin1(m_hostSrp->b().toBase64());
        if (verifier.isPbkdf2()) {
            challenge[QStringLiteral("kdf")] = verifier.kdf;
            challenge[QStringLiteral("kdfIterations")] = verifier.kdfIterations;
        }
        sendJson(challenge);
        m_state = State::HostWaitProof;
        m_timer->start(m_handshakeTimeoutMs);
        return;
    }

    if (m_state == State::HostWaitProof) {
        if (t != QLatin1String("proof")) {
            sendWireError(QString::fromLatin1(HandshakeErrors::kInvalidRequest), QStringLiteral("Expected proof."));
            failHost(QString::fromLatin1(HandshakeErrors::kInvalidRequest));
            return;
        }
        const QByteArray aBytes = QByteArray::fromBase64(obj.value(QStringLiteral("a")).toString().toLatin1());
        const QByteArray m1 = QByteArray::fromBase64(obj.value(QStringLiteral("m1")).toString().toLatin1());
        if (!m_hostSrp || !m_hostSrp->verifyClientProof(aBytes, m1)) {
            sendWireError(QString::fromLatin1(HandshakeErrors::kAuthFailed), QStringLiteral("Authentication failed."));
            failHost(QString::fromLatin1(HandshakeErrors::kAuthFailed));
            return;
        }

        QJsonObject ok;
        ok[QStringLiteral("t")] = QStringLiteral("ok");
        ok[QStringLiteral("m2")] = QString::fromLatin1(m_hostSrp->hostEvidence().toBase64());
        sendJson(ok);

        QByteArray c2hKey;
        QByteArray h2cKey;
        Srp::deriveSessionKeys(m_hostSrp->sessionKey(), c2hKey, h2cKey);
        if (m_transport) {
            disconnect(m_transport, nullptr, this, nullptr);
        }
        auto session = std::make_shared<SecureSession>(m_transport, SecureChannel::hostChannel(c2hKey, h2cKey));

        if (m_context.isUnattended) {
            session->sendControl(ControlMessage {.type = QStringLiteral("accepted"), .viewOnly = m_context.viewOnly});
            HostHandshakeResult result;
            result.success = true;
            result.session = session;
            result.authMode = m_context.authMode;
            result.controllerName = m_context.controllerName;
            result.isUnattended = true;
            result.viewOnly = m_context.viewOnly;
            result.controllerSupportsAdpcmAudio = m_context.controllerSupportsAdpcmAudio;
            finishHost(result);
            return;
        }

        // Wait for the host user's approval.
        m_session = session;
        m_state = State::HostWaitApproval;
        m_timer->start(m_approvalTimeoutMs);
        QPointer<SessionHandshake> self(this);
        if (!m_approve) {
            onTimerTimeout();
            return;
        }
        m_approve(m_context, [self, session](bool allowed) {
            if (!self || self->m_state != State::HostWaitApproval) {
                return;
            }
            self->m_timer->stop();
            if (allowed) {
                session->sendControl(ControlMessage {.type = QStringLiteral("accepted"), .viewOnly = self->m_context.viewOnly});
                HostHandshakeResult result;
                result.success = true;
                result.session = session;
                result.authMode = self->m_context.authMode;
                result.controllerName = self->m_context.controllerName;
                result.isUnattended = false;
                result.viewOnly = self->m_context.viewOnly;
                result.controllerSupportsAdpcmAudio = self->m_context.controllerSupportsAdpcmAudio;
                self->finishHost(result);
            } else {
                const QString code = QString::fromLatin1(HandshakeErrors::kRejected);
                session->sendControl(ControlMessage {.type = QStringLiteral("rejected"), .reason = code});
                HostHandshakeResult result;
                result.errorCode = code;
                result.errorMessage = HandshakeErrors::toUserMessage(code);
                result.authMode = self->m_context.authMode;
                result.controllerName = self->m_context.controllerName;
                result.viewOnly = self->m_context.viewOnly;
                QTimer::singleShot(100, session.get(), [session]() { session->abort(QStringLiteral("rejected")); });
                self->finishHost(result);
            }
        });
        return;
    }
}

void SessionHandshake::onControllerSessionPacket(const SessionPacket &packet)
{
    if (m_role != Role::Controller || m_state != State::ControllerWaitApproval) {
        return;
    }
    if (packet.type != SessionPacket::Type::Control) {
        return;
    }
    const ControlMessage &msg = packet.controlMessage;
    if (msg.type == QLatin1String(ControlTypes::kAccepted)) {
        ControllerHandshakeResult result;
        result.success = true;
        result.session = m_session;
        result.viewOnly = msg.viewOnly;
        finishController(result);
    } else if (msg.type == QLatin1String(ControlTypes::kRejected)) {
        const QString code = msg.reason.isEmpty() ? QString::fromLatin1(HandshakeErrors::kRejected) : msg.reason;
        ControllerHandshakeResult result;
        result.errorCode = code;
        result.errorMessage = HandshakeErrors::toUserMessage(code);
        if (m_session) {
            disconnect(m_session.get(), nullptr, this, nullptr);
            m_session->abort(QStringLiteral("rejected"));
            m_session.reset();
        }
        finishController(result);
    }
}

void SessionHandshake::onControllerSessionClosed(const QString &reason)
{
    Q_UNUSED(reason);
    if (m_role != Role::Controller || m_state != State::ControllerWaitApproval || m_state == State::Done) {
        return;
    }
    failController(QString::fromLatin1(HandshakeErrors::kConnectionClosed));
}

void SessionHandshake::handleControllerText(const QByteArray &utf8)
{
    QJsonObject obj;
    if (!parseJsonObject(utf8, obj)) {
        failController(QString::fromLatin1(HandshakeErrors::kProtocolError));
        return;
    }
    const QString t = obj.value(QStringLiteral("t")).toString();

    if (t == QLatin1String("error")) {
        const QString code = obj.value(QStringLiteral("code")).toString();
        const QString message = obj.value(QStringLiteral("message")).toString();
        const QString effectiveCode = code.isEmpty() ? QString::fromLatin1(HandshakeErrors::kProtocolError) : code;
        ControllerHandshakeResult result;
        result.errorCode = effectiveCode;
        result.errorMessage = message.isEmpty() ? HandshakeErrors::toUserMessage(effectiveCode) : message;
        finishController(result);
        return;
    }

    if (m_state == State::ControllerWaitChallenge) {
        if (t != QLatin1String("challenge")) {
            failController(QString::fromLatin1(HandshakeErrors::kProtocolError));
            return;
        }
        const QByteArray salt = QByteArray::fromBase64(obj.value(QStringLiteral("salt")).toString().toLatin1());
        const QByteArray bBytes = QByteArray::fromBase64(obj.value(QStringLiteral("b")).toString().toLatin1());
        if (salt.isEmpty() || bBytes.isEmpty()) {
            failController(QString::fromLatin1(HandshakeErrors::kProtocolError));
            return;
        }
        const QString rawKdf = obj.value(QStringLiteral("kdf")).toString();
        const QString challengeKdf
            = rawKdf.isEmpty() ? QString::fromLatin1(Srp::kKdfSha256V1) : rawKdf;
        int kdfIterations = 0;
        int parsedIterations = 0;
        if (parseJsonInt(obj.value(QStringLiteral("kdfIterations")), parsedIterations)) {
            kdfIterations = parsedIterations;
        }
        if (challengeKdf == QLatin1String(Srp::kKdfPbkdf2Sha256V1)
            && (kdfIterations < Srp::kMinPbkdf2Iterations || kdfIterations > Srp::kMaxPbkdf2Iterations)) {
            failController(QString::fromLatin1(HandshakeErrors::kProtocolError));
            return;
        }
        try {
            m_clientSrp = std::make_unique<SrpClientSession>(Srp::kDefaultIdentity, m_secret);
            if (!m_clientSrp->computeProof(salt, bBytes, challengeKdf, kdfIterations)) {
                failController(QString::fromLatin1(HandshakeErrors::kProtocolError));
                return;
            }
        } catch (...) {
            failController(QString::fromLatin1(HandshakeErrors::kProtocolError));
            return;
        }
        QJsonObject proof;
        proof[QStringLiteral("t")] = QStringLiteral("proof");
        proof[QStringLiteral("a")] = QString::fromLatin1(m_clientSrp->a().toBase64());
        proof[QStringLiteral("m1")] = QString::fromLatin1(m_clientSrp->clientEvidence().toBase64());
        sendJson(proof);
        m_state = State::ControllerWaitOk;
        m_timer->start(m_handshakeTimeoutMs);
        return;
    }

    if (m_state == State::ControllerWaitOk) {
        if (t != QLatin1String("ok")) {
            failController(QString::fromLatin1(HandshakeErrors::kAuthFailed));
            return;
        }
        const QByteArray m2 = QByteArray::fromBase64(obj.value(QStringLiteral("m2")).toString().toLatin1());
        if (!m_clientSrp || !m_clientSrp->verifyHostProof(m2)) {
            failController(QString::fromLatin1(HandshakeErrors::kAuthFailed));
            return;
        }
        QByteArray c2hKey;
        QByteArray h2cKey;
        Srp::deriveSessionKeys(m_clientSrp->sessionKey(), c2hKey, h2cKey);
        if (m_transport) {
            disconnect(m_transport, nullptr, this, nullptr);
        }
        m_session = std::make_shared<SecureSession>(m_transport, SecureChannel::controllerChannel(c2hKey, h2cKey));
        connect(m_session.get(), &SecureSession::packetReceived, this, &SessionHandshake::onControllerSessionPacket);
        connect(m_session.get(), &SecureSession::closed, this, &SessionHandshake::onControllerSessionClosed);
        m_state = State::ControllerWaitApproval;
        m_timer->start(m_approvalTimeoutMs);
        return;
    }
}

void SessionHandshake::onTimerTimeout()
{
    if (m_state == State::Done) {
        return;
    }
    if (m_role == Role::Host) {
        if (m_state == State::HostWaitApproval) {
            HostHandshakeResult result;
            result.errorCode = QString::fromLatin1(HandshakeErrors::kApprovalTimeout);
            result.errorMessage = HandshakeErrors::toUserMessage(result.errorCode);
            result.authMode = m_context.authMode;
            result.controllerName = m_context.controllerName;
            result.viewOnly = m_context.viewOnly;
            if (m_session) {
                m_session->sendControl(ControlMessage {.type = QStringLiteral("rejected"), .reason = result.errorCode});
                QPointer<SecureSession> session = m_session.get();
                QTimer::singleShot(100, this, [session]() {
                    if (session) {
                        session->abort(QStringLiteral("approval_timeout"));
                    }
                });
            }
            failHost(result.errorCode, result.errorMessage);
            return;
        }
        sendWireError(QString::fromLatin1(HandshakeErrors::kTimeout), HandshakeErrors::toUserMessage(QString::fromLatin1(HandshakeErrors::kTimeout)));
        failHost(QString::fromLatin1(HandshakeErrors::kTimeout));
    } else {
        if (m_state == State::ControllerWaitApproval) {
            if (m_session) {
                disconnect(m_session.get(), nullptr, this, nullptr);
                m_session->abort(QStringLiteral("approval_timeout"));
                m_session.reset();
            }
            failController(QString::fromLatin1(HandshakeErrors::kApprovalTimeout));
        } else {
            failController(QString::fromLatin1(HandshakeErrors::kTimeout));
        }
    }
}

void SessionHandshake::onTransportClosed(const QString &reason)
{
    Q_UNUSED(reason);
    if (m_state == State::Done) {
        return;
    }
    if (m_role == Role::Host) {
        failHost(QString::fromLatin1(HandshakeErrors::kConnectionClosed));
    } else {
        failController(QString::fromLatin1(HandshakeErrors::kConnectionClosed));
    }
}

void SessionHandshake::failHost(const QString &code, const QString &message)
{
    if (m_state == State::Done) {
        return;
    }
    HostHandshakeResult result;
    result.success = false;
    result.errorCode = code;
    result.errorMessage = message.isEmpty() ? HandshakeErrors::toUserMessage(code) : message;
    result.authMode = m_context.authMode;
    result.controllerName = m_context.controllerName;
    result.viewOnly = m_context.viewOnly;
    if (m_transport) {
        disconnect(m_transport, nullptr, this, nullptr);
        m_transport->close(code);
    }
    finishHost(result);
}

void SessionHandshake::failController(const QString &code, const QString &message)
{
    if (m_state == State::Done) {
        return;
    }
    ControllerHandshakeResult result;
    result.success = false;
    result.errorCode = code;
    result.errorMessage = message.isEmpty() ? HandshakeErrors::toUserMessage(code) : message;
    if (m_transport) {
        disconnect(m_transport, nullptr, this, nullptr);
        m_transport->close(code);
    }
    finishController(result);
}

void SessionHandshake::finishHost(const HostHandshakeResult &result)
{
    if (m_state == State::Done) {
        return;
    }
    m_state = State::Done;
    m_timer->stop();
    if (m_transport) {
        disconnect(m_transport, nullptr, this, nullptr);
    }
    emit hostFinished(result);
    deleteLater();
}

void SessionHandshake::finishController(const ControllerHandshakeResult &result)
{
    if (m_state == State::Done) {
        return;
    }
    m_state = State::Done;
    m_timer->stop();
    if (m_transport) {
        disconnect(m_transport, nullptr, this, nullptr);
    }
    if (m_session) {
        disconnect(m_session.get(), nullptr, this, nullptr);
    }
    emit controllerFinished(result);
    deleteLater();
}

} // namespace drishti
