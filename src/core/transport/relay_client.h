#pragma once

#include "core/transport/transport.h"

#include <QByteArray>
#include <QHash>
#include <QPointer>
#include <QString>
#include <QUrl>

class QWebSocket;
class QTimer;

namespace drishti {

class RelayClient;

enum class RelayClientRole { Host, Controller };

QUrl normalizeRelayEndpoint(const QString &input, RelayClientRole role, bool *ok = nullptr);

/// One relayed session multiplexed over a RelayClient WebSocket.
class RelaySessionTransport : public Transport {
    Q_OBJECT

public:
    RelaySessionTransport(RelayClient *client, const QString &sessionIdHex,
                          bool isHostSide, const QString &controllerName, const QString &hostName,
                          bool supportsP2P, int udpReflectorPort);

    TransportKind kind() const override { return TransportKind::Relay; }
    bool isOpen() const override { return m_open; }
    bool sendText(const QString &text) override;
    bool sendBinary(const QByteArray &data) override;
    void close(const QString &reason = QStringLiteral("closed")) override;

    const QByteArray &sessionIdBytes() const { return m_sessionIdBytes; }
    const QString &sessionId() const { return m_sessionIdHex; }
    bool isHostSide() const { return m_isHostSide; }
    const QString &controllerName() const { return m_controllerName; }
    const QString &hostName() const { return m_hostName; }
    bool supportsP2P() const { return m_supportsP2P; }
    int udpReflectorPort() const { return m_udpReflectorPort; }

    void deliverText(const QString &text);
    void deliverBinary(const QByteArray &data);
    void completeFromPeer(const QString &reason);

private:
    friend class RelayClient;
    void completeLocally(const QString &reason);

    RelayClient *m_client = nullptr;
    QByteArray m_sessionIdBytes;
    QString m_sessionIdHex;
    bool m_isHostSide = false;
    QString m_controllerName;
    QString m_hostName;
    bool m_supportsP2P = false;
    int m_udpReflectorPort = 0;
    bool m_open = true;
};

/// Persistent WebSocket client for the Drishti relay. Host role registers a device ID
/// and receives incoming sessions; controller role opens one relayed session per request.
class RelayClient : public QObject {
    Q_OBJECT

public:
    RelayClient(const QString &relayUrl, RelayClientRole role, const QString &deviceId = QString(),
                const QString &name = QString(), const QString &platform = QStringLiteral("linux"),
                const QString &version = QStringLiteral(DRISHTI_VERSION), bool supportsP2P = false,
                const QString &proxyUrl = QString(), QObject *parent = nullptr);
    ~RelayClient() override;

    RelayClientRole role() const { return m_role; }
    bool isConnected() const;
    QString lastError() const { return m_lastError; }

    void connectAndRegister();
    void connectController();
    void openSession(const QString &targetId, const QString &controllerName, bool supportsP2P);
    void disconnectFromRelay(const QString &reason = QStringLiteral("closed"));

    // Internal transport callbacks.
    bool sendRelayText(const QString &sessionIdHex, const QString &text);
    bool sendRelayBinary(const QString &sessionIdHex, const QByteArray &data);
    void closeRelaySession(const QString &sessionIdHex, const QString &reason);
    void removeSession(const QString &sessionIdHex);

signals:
    void registered();
    void registrationFailed(const QString &code, const QString &message);
    void connected();
    void sessionOpened(drishti::RelaySessionTransport *transport);
    void sessionCreated(drishti::RelaySessionTransport *transport);
    void connectFailed(const QString &code, const QString &message);
    void connectionClosed(const QString &reason);

private slots:
    void onConnected();
    void onDisconnected();
    void onTextMessageReceived(const QString &message);
    void onBinaryMessageReceived(const QByteArray &message);
    void onError();

private:
    void sendSignal(const struct SignalMessage &message);
    void handleText(const QByteArray &utf8);
    void failAll(const QString &reason);
    void handleSessionMessage(const QString &sessionIdHex, bool isBinary, const QByteArray &payload);

    QUrl m_url;
    RelayClientRole m_role;
    QString m_deviceId;
    QString m_name;
    QString m_platform;
    QString m_version;
    bool m_supportsP2P = false;
    bool m_invalidProxy = false;
    QWebSocket *m_socket = nullptr;
    QTimer *m_timeout = nullptr;
    QHash<QString, QPointer<RelaySessionTransport>> m_sessions;
    QString m_pendingRequestId;
    bool m_connected = false;
    bool m_completed = false;
    QString m_lastError;
};

} // namespace drishti
