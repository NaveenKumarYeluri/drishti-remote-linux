#pragma once

#include "core/services/host_options.h"
#include "core/services/host_session_runner.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <memory>

class QTcpServer;
class QTimer;

namespace drishti {

class LanDiscoveryAnnouncer;
class LanDiscoveryListener;
class RelayClient;
class RelaySessionTransport;
class SessionHandshake;

/// Host engine: direct TCP listener, LAN discovery announcements, relay registration loop,
/// rotating one-time code, consent prompts, and per-session runners.
class HostService : public QObject {
    Q_OBJECT

public:
    explicit HostService(const HostOptions &options, QObject *parent = nullptr);
    ~HostService() override;

    void start();
    void stop();
    bool isRunning() const { return m_running; }

    void updateOptions(const HostOptions &options);
    HostStatus status() const;
    QString securityCode() const { return m_securityCode; }
    QList<ConsentPrompt *> pendingPrompts() const;
    HostSessionRunner *sessionRunner(const QString &sessionId) const;

    bool sendChat(const QString &sessionId, const QString &raw, QString *error = nullptr);
    QList<HostChatMessage> chatHistory(const QString &sessionId) const;
    void markChatRead(const QString &sessionId);
    bool sendFile(const QString &sessionId, const QString &filePath, QString *error = nullptr);
    bool setFileSendPaused(const QString &sessionId, bool paused);
    bool isFileSendPaused(const QString &sessionId) const;
    bool cancelFileSend(const QString &sessionId, QString *error = nullptr);
    void closeSession(const QString &sessionId);

signals:
    void statusChanged();
    void codeChanged(const QString &formattedCode);
    void consentRequested(drishti::ConsentPrompt *prompt);
    void consentResolved(drishti::ConsentPrompt *prompt);
    /// Emitted when a controller offers a regular file and the host must accept or decline.
    /// No connected handler declines the offer automatically.
    void fileOfferRequested(drishti::HostFileOfferPrompt *prompt);
    void sessionAdded(const drishti::ActiveHostSession &session);
    void sessionRemoved(const QString &sessionId, const QString &reason);
    void sessionChatMessage(const QString &sessionId, const QString &text);
    void sessionUnreadChanged(const QString &sessionId, int count);
    void sessionFileReceived(const QString &sessionId, const QString &path);
    void sessionFileProgress(const QString &sessionId, const QString &transferId, qint64 bytes, qint64 total);
    void sessionHostFileSendProgress(const QString &sessionId, const QString &transferId, qint64 bytes,
                                     qint64 total);
    void sessionHostFileSendFinished(const QString &sessionId, const QString &name, bool ok,
                                     const QString &message);
    void sessionNotice(const QString &sessionId, const QString &message);

private slots:
    void onDirectNewConnection();
    void onRelayRegistered();
    void onRelayRegistrationFailed(const QString &code, const QString &message);
    void onRelayConnectionClosed(const QString &reason);
    void onRelaySessionCreated(drishti::RelaySessionTransport *transport);
    void onCodeRotation();
    void onRelayReconnect();
    void onPromptDecided(bool allowed);

private:
    void rotateCode();
    void setupRelay();
    void teardownRelay();
    void scheduleRelayReconnect(int delayMs);
    void handleIncomingTransport(Transport *transport, const QString &relayName = QString());
    void beginHandshake(Transport *transport, const QString &controllerHint);
    void startRunner(const HostHandshakeResult &result, TransportKind kind, const QString &sessionId);
    void ensureDiscovery();
    void stopDiscovery();
    void updateLanDevices();
    void handleApproval(const AuthContext &context, std::function<void(bool)> decision);

    HostOptions m_options;
    bool m_running = false;
    QString m_securityCode;
    QDateTime m_codeExpiryUtc;

    QTcpServer *m_tcpServer = nullptr;
    QTcpServer *m_tcpServerV4 = nullptr;
    LanDiscoveryAnnouncer *m_announcer = nullptr;
    LanDiscoveryListener *m_lanListener = nullptr;
    QTimer *m_lanPollTimer = nullptr;
    QList<DiscoveredDevice> m_lanDevices;
    RelayClient *m_relay = nullptr;
    QTimer *m_codeTimer = nullptr;
    QTimer *m_relayRetryTimer = nullptr;
    int m_relayRetryDelayMs = 2000;
    bool m_relayStopping = false;
    bool m_relayRegistered = false;

    QHash<QString, HostSessionRunner *> m_runners;
    QHash<QString, ActiveHostSession> m_active;
    QList<QPointer<ConsentPrompt>> m_prompts;
    QList<QPointer<SessionHandshake>> m_handshakes;
    QList<QPointer<Transport>> m_pendingTransports;
};

} // namespace drishti
