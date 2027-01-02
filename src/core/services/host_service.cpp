#include "core/services/host_service.h"

#include <utility>

#include "core/crypto/one_time_code.h"
#include "core/net/lan_discovery.h"
#include "core/platform/abstractions.h"
#include "core/protocol/guid.h"
#include "core/services/host_options.h"
#include "core/session/handshake.h"
#include "core/transport/p2p_negotiator.h"
#include "core/transport/relay_client.h"
#include "core/transport/tcp_transport.h"

#include <QDateTime>
#include <QMetaMethod>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

namespace drishti {

HostService::HostService(const HostOptions &options, QObject *parent)
    : QObject(parent)
    , m_options(options)
{
    if (m_options.deviceId.isEmpty()) {
        // Derive a stable 9-digit ID from the local host name when the caller omitted one.
        quint64 hash = 1469598103934665603ULL;
        for (const QChar ch : m_options.displayName) {
            hash ^= ch.unicode();
            hash *= 1099511628211ULL;
        }
        QString id = QString::number(100000000ULL + (hash % 900000000ULL));
        m_options.deviceId = id;
    }
    if (!m_options.hasUnattendedVerifier && m_options.unattendedVerifier.isValid()) {
        m_options.hasUnattendedVerifier = true;
    }
    m_codeTimer = new QTimer(this);
    connect(m_codeTimer, &QTimer::timeout, this, &HostService::onCodeRotation);
    m_relayRetryTimer = new QTimer(this);
    m_relayRetryTimer->setSingleShot(true);
    connect(m_relayRetryTimer, &QTimer::timeout, this, &HostService::onRelayReconnect);
    m_lanPollTimer = new QTimer(this);
    m_lanPollTimer->setInterval(3000);
    connect(m_lanPollTimer, &QTimer::timeout, this, &HostService::updateLanDevices);
}

HostService::~HostService()
{
    stop();
}

void HostService::updateOptions(const HostOptions &options)
{
    const bool wasRunning = m_running;
    const bool transportChanged = options.directPort != m_options.directPort
        || options.listenAddress != m_options.listenAddress
        || options.relayUrl != m_options.relayUrl
        || options.proxyUrl != m_options.proxyUrl
        || options.enableRelay != m_options.enableRelay
        || options.enableDirectListener != m_options.enableDirectListener
        || options.enableLanDiscovery != m_options.enableLanDiscovery
        || options.enableP2P != m_options.enableP2P
        || options.allowIncoming != m_options.allowIncoming
        || options.shareAudio != m_options.shareAudio
        || options.displayName != m_options.displayName
        || options.forceViewOnly != m_options.forceViewOnly;
    const bool autoAcceptChanged = options.autoAcceptFiles != m_options.autoAcceptFiles;
    m_options = options;
    if (!m_options.hasUnattendedVerifier && m_options.unattendedVerifier.isValid()) {
        m_options.hasUnattendedVerifier = true;
    }
    if (wasRunning && transportChanged) {
        stop();
        start();
        return;
    }
    if (autoAcceptChanged) {
        const auto runners = m_runners;
        for (HostSessionRunner *runner : runners) {
            if (runner) {
                runner->setAutoAcceptFiles(m_options.autoAcceptFiles);
            }
        }
    }
    if (wasRunning) {
        emit statusChanged();
    }
}

HostStatus HostService::status() const
{
    HostStatus s;
    s.running = m_running;
    s.acceptingConnections = m_running && m_options.allowIncoming;
    s.deviceId = m_options.deviceId;
    s.displayName = m_options.displayName;
    s.directListening = m_tcpServer && m_tcpServer->isListening();
    s.directPort = s.directListening ? m_tcpServer->serverPort() : m_options.directPort;
    if (!s.directListening && m_options.enableDirectListener && m_tcpServer) {
        s.directError = m_tcpServer->errorString();
    }
    s.relayState = !m_running || !m_options.enableRelay ? QStringLiteral("Disabled")
        : m_relayRegistered ? QStringLiteral("Connected") : QStringLiteral("Connecting");
    s.relayMessage = m_relay && m_relay->isConnected() ? QString() : QString();
    s.lanDiscoveryActive = m_lanListener && m_lanListener->isRunning();
    s.lanDevices = m_lanDevices;
    s.securityCode = OneTimeCode::format(m_securityCode);
    s.securityCodeExpiresAtUtc = m_codeExpiryUtc;
    s.sessions = m_active.values();
    return s;
}

QList<ConsentPrompt *> HostService::pendingPrompts() const
{
    QList<ConsentPrompt *> result;
    for (const QPointer<ConsentPrompt> &p : m_prompts) {
        if (p && !p->isCompleted()) {
            result.append(p.data());
        }
    }
    return result;
}

HostSessionRunner *HostService::sessionRunner(const QString &sessionId) const
{
    return m_runners.value(sessionId, nullptr);
}

void HostService::ensureDiscovery()
{
    if (!m_options.enableLanDiscovery || !m_options.allowIncoming) {
        return;
    }
    if (!m_lanListener) {
        m_lanListener = new LanDiscoveryListener(m_options.deviceId, m_options.lanDiscoveryPort, this);
        connect(m_lanListener, &LanDiscoveryListener::devicesChanged, this, &HostService::updateLanDevices);
    }
    if (!m_lanListener->isRunning()) {
        m_lanListener->start();
    }
    if (!m_lanListener->isRunning()) {
        return;
    }
    if (m_options.enableDirectListener) {
        if (!m_announcer) {
            m_announcer = new LanDiscoveryAnnouncer(m_options.deviceId, m_options.displayName,
                                                    m_options.directPort, m_options.version,
                                                    m_options.platform, m_options.lanDiscoveryPort, this);
        }
        if (!m_announcer->isRunning()) {
            m_announcer->start();
        }
    }
    if (!m_lanPollTimer->isActive()) {
        m_lanPollTimer->start();
    }
    updateLanDevices();
}

void HostService::stopDiscovery()
{
    if (m_lanPollTimer) {
        m_lanPollTimer->stop();
    }
    if (m_lanListener) {
        m_lanListener->stop();
        m_lanListener->deleteLater();
        m_lanListener = nullptr;
    }
    if (m_announcer) {
        m_announcer->stop();
        m_announcer->deleteLater();
        m_announcer = nullptr;
    }
    m_lanDevices.clear();
}

void HostService::updateLanDevices()
{
    QList<DiscoveredDevice> devices;
    if (m_running && m_lanListener && m_lanListener->isRunning()) {
        devices = m_lanListener->devices();
    }
    bool changed = devices.size() != m_lanDevices.size();
    if (!changed) {
        for (int i = 0; i < devices.size(); ++i) {
            const DiscoveredDevice &a = devices.at(i);
            const DiscoveredDevice &b = m_lanDevices.at(i);
            if (a.deviceId != b.deviceId || a.name != b.name || a.platform != b.platform
                || a.version != b.version || a.directPort != b.directPort || a.address != b.address) {
                changed = true;
                break;
            }
        }
    }
    m_lanDevices = devices;
    if (changed) {
        emit statusChanged();
    }
}

void HostService::start()
{
    if (m_running) {
        return;
    }
    m_running = true;
    rotateCode();
    m_codeTimer->start(m_options.codeRotationIntervalMs);

    if (m_options.enableDirectListener) {
        const QHostAddress requested(m_options.listenAddress);
        const bool wildcard = requested.isNull() || requested == QHostAddress::AnyIPv4
            || requested == QHostAddress::AnyIPv6;
        const quint16 requestedPort = static_cast<quint16>(m_options.directPort);
        auto createServer = [this]() {
            auto *server = new QTcpServer(this);
            connect(server, &QTcpServer::newConnection, this, &HostService::onDirectNewConnection);
            return server;
        };
        if (!wildcard) {
            m_tcpServer = createServer();
            m_tcpServer->listen(requested, requestedPort);
        } else {
            // Prefer an IPv6 wildcard listener and pair it with an IPv4 listener on the same
            // port so direct connections work over either address family.
            QTcpServer *v6 = createServer();
            if (v6->listen(QHostAddress::AnyIPv6, requestedPort)) {
                m_tcpServer = v6;
                const quint16 actualPort = v6->serverPort();
                m_tcpServerV4 = createServer();
                if (!m_tcpServerV4->listen(QHostAddress::AnyIPv4, actualPort)) {
                    // Some platforms enable dual-stack on the IPv6 socket; the IPv4 bind then
                    // conflicts with it. Keep the working IPv6 listener in that case.
                    m_tcpServerV4->deleteLater();
                    m_tcpServerV4 = nullptr;
                }
            } else {
                v6->deleteLater();
                QTcpServer *v4 = createServer();
                v4->listen(QHostAddress::AnyIPv4, requestedPort);
                m_tcpServer = v4;
            }
        }
    }
    ensureDiscovery();
    if (m_options.enableRelay && m_options.allowIncoming) {
        setupRelay();
    }
    emit statusChanged();
}

void HostService::stop()
{
    if (!m_running) {
        return;
    }
    m_running = false;
    m_relayStopping = true;
    m_codeTimer->stop();
    m_relayRetryTimer->stop();
    if (m_tcpServer) {
        m_tcpServer->close();
        m_tcpServer->deleteLater();
        m_tcpServer = nullptr;
    }
    if (m_tcpServerV4) {
        m_tcpServerV4->close();
        m_tcpServerV4->deleteLater();
        m_tcpServerV4 = nullptr;
    }
    stopDiscovery();
    teardownRelay();
    const auto prompts = m_prompts;
    m_prompts.clear();
    for (const QPointer<ConsentPrompt> &p : prompts) {
        if (p && !p->isCompleted()) {
            p->deny();
        }
    }
    const auto pending = std::exchange(m_pendingTransports, {});
    for (const auto &transport : pending) {
        if (transport && transport->isOpen()) {
            transport->close(QStringLiteral("hosting_stopped"));
        }
    }
    const QStringList ids = m_runners.keys();
    for (const QString &id : ids) {
        if (HostSessionRunner *runner = m_runners.value(id)) {
            runner->close();
        }
    }
    m_relayStopping = false;
    emit statusChanged();
}

void HostService::setupRelay()
{
    if (m_relay) {
        return;
    }
    m_relayStopping = false;
    m_relay = new RelayClient(m_options.relayUrl, RelayClientRole::Host, m_options.deviceId,
                              m_options.displayName, m_options.platform, m_options.version,
                              m_options.enableP2P, m_options.proxyUrl, this);
    connect(m_relay, &RelayClient::registered, this, &HostService::onRelayRegistered);
    connect(m_relay, &RelayClient::registrationFailed, this, &HostService::onRelayRegistrationFailed);
    connect(m_relay, &RelayClient::connectionClosed, this, &HostService::onRelayConnectionClosed);
    connect(m_relay, &RelayClient::sessionOpened, this, &HostService::onRelaySessionCreated);
    m_relay->connectAndRegister();
    emit statusChanged();
}

void HostService::teardownRelay()
{
    m_relayRegistered = false;
    if (m_relay) {
        m_relay->disconnect(this);
        m_relay->disconnectFromRelay(QStringLiteral("shutdown"));
        m_relay->deleteLater();
        m_relay = nullptr;
    }
}

void HostService::scheduleRelayReconnect(int delayMs)
{
    if (!m_running || !m_options.enableRelay || !m_options.allowIncoming || m_relayStopping) {
        return;
    }
    m_relayRetryTimer->start(delayMs);
}

void HostService::rotateCode()
{
    m_securityCode = OneTimeCode::generate();
    m_codeExpiryUtc = QDateTime::currentDateTimeUtc().addMSecs(m_options.codeRotationIntervalMs);
    emit codeChanged(OneTimeCode::format(m_securityCode));
}

void HostService::onCodeRotation()
{
    rotateCode();
    emit statusChanged();
}

void HostService::onDirectNewConnection()
{
    const auto drain = [this](QTcpServer *server) {
        if (!server) {
            return;
        }
        while (QTcpSocket *socket = server->nextPendingConnection()) {
            if (!m_options.allowIncoming) {
                socket->disconnectFromHost();
                socket->deleteLater();
                continue;
            }
            TcpTransport *transport = TcpTransport::fromConnectedSocket(socket, this);
            if (!transport) {
                socket->deleteLater();
                continue;
            }
            handleIncomingTransport(transport);
        }
    };
    drain(m_tcpServer);
    drain(m_tcpServerV4);
}

void HostService::handleIncomingTransport(Transport *transport, const QString &relayName)
{
    Q_UNUSED(relayName);
    if (!m_running || !m_options.allowIncoming) {
        transport->close(QStringLiteral("connections_disabled"));
        return;
    }
    // Attempt P2P upgrade before the SRP handshake when using a relay session.
    if (auto *relay = qobject_cast<RelaySessionTransport *>(transport)) {
        if (m_options.enableP2P && relay->supportsP2P() && relay->udpReflectorPort() > 0) {
            auto *negotiator = new P2PNegotiator(relay, true, QUrl(m_options.relayUrl),
                                                 relay->udpReflectorPort(), m_options.p2pTimeoutMs, this);
            const QString hint = relay->controllerName();
            QPointer<HostService> self(this);
            connect(negotiator, &P2PNegotiator::finished, this,
                    [self, hint](bool, Transport *result) {
                        if (!self || !result) {
                            return;
                        }
                        self->beginHandshake(result, hint);
                    });
            negotiator->start();
            return;
        }
    }
    beginHandshake(transport, QString());
}

void HostService::beginHandshake(Transport *transport, const QString &controllerHint)
{
    Q_UNUSED(controllerHint);
    if (!m_running || !transport->isOpen()) {
        return;
    }
    m_pendingTransports.append(transport);
    connect(transport, &QObject::destroyed, this, [this] {
        m_pendingTransports.removeAll(nullptr);
    });
    HostAuthOptions auth;
    auth.identity = Srp::kDefaultIdentity;
    auth.allowAttended = m_options.allowAttended;
    auth.forceViewOnly = m_options.forceViewOnly;
    auth.allowUnattended = m_options.hasUnattendedVerifier && m_options.unattendedVerifier.isValid();
    auth.unattendedVerifier = m_options.unattendedVerifier;
    auth.oneTimeCodeProvider = [this]() { return m_securityCode; };

    QPointer<HostService> self(this);
    QPointer<Transport> transportPtr(transport);
    auto approve = [self](const AuthContext &context, std::function<void(bool)> decision) {
        if (!self) {
            decision(false);
            return;
        }
        self->handleApproval(context, std::move(decision));
    };
    emit statusChanged();
    SessionHandshake *handshake = SessionHandshake::acceptAsHost(
        transport, auth, approve, SessionHandshake::kDefaultHandshakeTimeoutMs,
        m_options.approvalTimeoutMs, this);
    m_handshakes.append(handshake);
    connect(handshake, &SessionHandshake::hostFinished, this,
            [self, handshake, transportPtr](const HostHandshakeResult &result) {
                if (!self) {
                    return;
                }
                self->m_handshakes.removeAll(handshake);
                self->m_pendingTransports.removeAll(transportPtr);
                if (!self->m_running || !result.success || !result.session || !transportPtr
                    || !transportPtr->isOpen()) {
                    if (transportPtr && transportPtr->isOpen()) {
                        transportPtr->close(result.errorCode.isEmpty() ? QStringLiteral("handshake_failed")
                                                                       : result.errorCode);
                    }
                    emit self->statusChanged();
                    return;
                }
                const QString sessionId = result.session->transport()
                    ? guidKey(newGuid())
                    : QString();
                TransportKind kind = result.session->transportKind();
                self->startRunner(result, kind, sessionId);
            });
    connect(handshake, &QObject::destroyed, this, [self, handshake]() {
        if (self) {
            self->m_handshakes.removeAll(handshake);
        }
    });
}

void HostService::startRunner(const HostHandshakeResult &result, TransportKind kind, const QString &sessionId)
{
    if (!result.session || !result.session->transport()) {
        return;
    }
    HostSessionContext ctx;
    ctx.sessionId = sessionId;
    ctx.controllerName = result.controllerName;
    ctx.authMode = result.authMode;
    ctx.transportKind = kind;
    ctx.isUnattended = result.isUnattended;
    ctx.viewOnly = result.viewOnly;
    ctx.controllerSupportsAdpcmAudio = result.controllerSupportsAdpcmAudio;

    std::unique_ptr<IAudioCapture> audioCapture;
    if (m_options.shareAudio && m_options.audioCaptureFactory) {
        try {
            audioCapture.reset(m_options.audioCaptureFactory());
        } catch (...) {
            audioCapture.reset();
        }
    }
    auto *runner = new HostSessionRunner(ctx, result.session, m_options, std::move(audioCapture), this);
    m_runners.insert(sessionId, runner);

    ActiveHostSession active;
    active.id = sessionId;
    active.controllerName = result.controllerName;
    active.authMode = result.authMode;
    active.transportKind = kind;
    active.connectedAtUtc = QDateTime::currentDateTimeUtc();
    active.viewOnly = result.viewOnly;
    m_active.insert(sessionId, active);

    connect(runner, &HostSessionRunner::closed, this,
            [this](const QString &id, const QString &reason) {
                HostSessionRunner *r = m_runners.take(id);
                m_active.remove(id);
                if (r) {
                    r->deleteLater();
                }
                emit sessionRemoved(id, reason);
                emit statusChanged();
            });
    connect(runner, &HostSessionRunner::chatMessageReceived, this,
            [this](const QString &id, const QString &text) {
                emit sessionChatMessage(id, text);
            });
    connect(runner, &HostSessionRunner::unreadChatCountChanged, this,
            [this](const QString &id, int count) {
                if (m_active.contains(id)) {
                    m_active[id].unreadChatCount = count;
                }
                emit sessionUnreadChanged(id, count);
            });
    connect(runner, &HostSessionRunner::fileReceived, this, &HostService::sessionFileReceived);
    connect(runner, &HostSessionRunner::fileProgress, this, &HostService::sessionFileProgress);
    connect(runner, &HostSessionRunner::hostFileSendProgress, this,
            &HostService::sessionHostFileSendProgress);
    connect(runner, &HostSessionRunner::hostFileSendFinished, this,
            &HostService::sessionHostFileSendFinished);
    connect(runner, &HostSessionRunner::fileOfferRequested, this,
            [this](HostFileOfferPrompt *prompt) {
                if (!prompt) {
                    return;
                }
                if (!isSignalConnected(QMetaMethod::fromSignal(&HostService::fileOfferRequested))) {
                    prompt->decline();
                    return;
                }
                emit fileOfferRequested(prompt);
            });
    connect(runner, &HostSessionRunner::notice, this, &HostService::sessionNotice);

    emit sessionAdded(active);
    runner->start();
    emit statusChanged();
}

void HostService::onRelayRegistered()
{
    m_relayRegistered = true;
    m_relayRetryDelayMs = 2000;
    emit statusChanged();
}

void HostService::onRelayRegistrationFailed(const QString &code, const QString &message)
{
    Q_UNUSED(code);
    Q_UNUSED(message);
    emit statusChanged();
}

void HostService::onRelayConnectionClosed(const QString &reason)
{
    Q_UNUSED(reason);
    m_relayRegistered = false;
    if (!m_relay) {
        return;
    }
    RelayClient *old = m_relay;
    m_relay = nullptr;
    old->deleteLater();
    if (m_running && !m_relayStopping && m_options.allowIncoming) {
        scheduleRelayReconnect(m_relayRetryDelayMs);
        m_relayRetryDelayMs = qMin(30000, m_relayRetryDelayMs * 2);
    }
    emit statusChanged();
}

void HostService::onRelayReconnect()
{
    if (!m_running || m_relay || !m_options.enableRelay || !m_options.allowIncoming) {
        return;
    }
    setupRelay();
}

void HostService::onRelaySessionCreated(RelaySessionTransport *transport)
{
    if (!transport) {
        return;
    }
    transport->setParent(this);
    if (!m_options.allowIncoming) {
        transport->close(QStringLiteral("connections_disabled"));
        transport->deleteLater();
        return;
    }
    handleIncomingTransport(transport, transport->controllerName());
}

void HostService::handleApproval(const AuthContext &context, std::function<void(bool)> decision)
{
    auto *prompt = new ConsentPrompt(context,
                                     QDateTime::currentDateTimeUtc().addMSecs(m_options.approvalTimeoutMs),
                                     this);
    auto decisionPtr = std::make_shared<std::function<void(bool)>>(std::move(decision));
    connect(prompt, &ConsentPrompt::decided, this,
            [this, prompt, decisionPtr](bool allowed) {
                if (*decisionPtr) {
                    (*decisionPtr)(allowed);
                }
                emit consentResolved(prompt);
                m_prompts.removeAll(prompt);
                prompt->deleteLater();
            });
    m_prompts.append(prompt);
    emit consentRequested(prompt);
}

void HostService::onPromptDecided(bool allowed)
{
    Q_UNUSED(allowed);
}

bool HostService::sendChat(const QString &sessionId, const QString &raw, QString *error)
{
    HostSessionRunner *runner = m_runners.value(sessionId, nullptr);
    if (!runner) {
        if (error) {
            *error = QStringLiteral("The session is no longer active.");
        }
        return false;
    }
    return runner->sendChat(raw, error);
}

QList<HostChatMessage> HostService::chatHistory(const QString &sessionId) const
{
    HostSessionRunner *runner = m_runners.value(sessionId, nullptr);
    return runner ? runner->chatHistory() : QList<HostChatMessage>{};
}

void HostService::markChatRead(const QString &sessionId)
{
    if (HostSessionRunner *runner = m_runners.value(sessionId, nullptr)) {
        runner->markChatRead();
    }
}

bool HostService::sendFile(const QString &sessionId, const QString &filePath, QString *error)
{
    HostSessionRunner *runner = m_runners.value(sessionId, nullptr);
    if (!runner) {
        if (error) {
            *error = QStringLiteral("The session is no longer active.");
        }
        return false;
    }
    return runner->sendFile(filePath, error);
}

bool HostService::setFileSendPaused(const QString &sessionId, bool paused)
{
    HostSessionRunner *runner = m_runners.value(sessionId, nullptr);
    return runner && runner->setFileSendPaused(paused);
}

bool HostService::isFileSendPaused(const QString &sessionId) const
{
    HostSessionRunner *runner = m_runners.value(sessionId, nullptr);
    return runner && runner->isFileSendPaused();
}

bool HostService::cancelFileSend(const QString &sessionId, QString *error)
{
    HostSessionRunner *runner = m_runners.value(sessionId, nullptr);
    if (!runner) {
        if (error) {
            *error = QStringLiteral("The session is no longer active.");
        }
        return false;
    }
    return runner->cancelFileSend(error);
}

void HostService::closeSession(const QString &sessionId)
{
    if (HostSessionRunner *runner = m_runners.value(sessionId, nullptr)) {
        runner->close();
    }
}

} // namespace drishti
