#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QString>

class QWebSocket;

namespace drishti {

/// In-memory rendezvous + relay hub. Hosts register a 9-digit device ID; controllers ask
/// to connect to an ID; the hub pairs them and forwards opaque end-to-end encrypted frames.
class RelayHub : public QObject {
    Q_OBJECT

public:
    static constexpr int kMaxSessionsPerHost = 8;
    static constexpr int kMaxWebSocketMessageBytes = 16 * 1024 * 1024;
    static constexpr int kMaxTextRelayCharacters = 2 * 1024 * 1024;
    static constexpr int kMaxPendingConnectsPerMinute = 30;

    explicit RelayHub(QObject *parent = nullptr);
    ~RelayHub() override;

    int onlineHosts() const { return m_hosts.size(); }
    int activeSessions() const { return m_sessions.size(); }
    bool isHostOnline(const QString &deviceId) const { return m_hosts.contains(deviceId); }
    bool isPaused() const { return m_paused; }
    void setPaused(bool paused) { m_paused = paused; }
    int udpReflectorPort() const { return m_udpReflectorPort; }
    void setUdpReflectorPort(int port) { m_udpReflectorPort = port; }

    void attachHost(QWebSocket *socket);
    void attachController(QWebSocket *socket);

private slots:
    void onHostText(QWebSocket *socket, const QString &text);
    void onHostBinary(QWebSocket *socket, const QByteArray &data);
    void onHostDisconnected(QWebSocket *socket);
    void onControllerText(QWebSocket *socket, const QString &text);
    void onControllerBinary(QWebSocket *socket, const QByteArray &data);
    void onControllerDisconnected(QWebSocket *socket);

private:
    struct HostConn {
        QString deviceId;
        QString name;
        QString platform;
        QString version;
        bool supportsP2P = false;
        QPointer<QWebSocket> socket;
        QSet<QString> sessions;
    };
    struct ControllerConn {
        QPointer<QWebSocket> socket;
        QSet<QString> sessions;
        QQueue<qint64> connects;
    };
    struct Session {
        QString id;
        QString hostDeviceId;
        QPointer<QWebSocket> hostSocket;
        QPointer<QWebSocket> controllerSocket;
        QString controllerName;
    };

    void handleHostRegister(QWebSocket *socket, const QString &text, bool &keepOpen);
    void handleControllerMessage(QWebSocket *socket, const QString &text);
    void handleConnect(ControllerConn *controller, const struct SignalMessage &message);
    void handleHostRelay(HostConn *host, const struct SignalMessage &message);
    void handleControllerRelay(ControllerConn *controller, const struct SignalMessage &message);
    void handleCloseSession(QWebSocket *socket, QSet<QString> *owned, const struct SignalMessage &message);
    void closeSession(const QString &sessionId, const QString &reason, QWebSocket *initiator);
    void sendText(QWebSocket *socket, const class SignalMessage &message);
    void sendJson(QWebSocket *socket, const QByteArray &json);
    void sendError(QWebSocket *socket, const QString &code, const QString &message);
    void sendAndClose(QWebSocket *socket, const QByteArray &json);
    void removeHost(HostConn *host);
    HostConn *hostForSocket(QWebSocket *socket) const;
    ControllerConn *controllerForSocket(QWebSocket *socket) const;
    static bool trySessionKey(const QString &sessionId, QString &key);

    QHash<QString, HostConn *> m_hosts;
    QHash<QWebSocket *, ControllerConn *> m_controllers;
    QHash<QString, Session> m_sessions;
    bool m_paused = false;
    int m_udpReflectorPort = 0;
};

} // namespace drishti
