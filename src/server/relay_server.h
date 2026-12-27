#pragma once

#include "relay_hub.h"

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QTcpServer>

class QTcpSocket;
class QWebSocketServer;

namespace drishti {

class RelayUdpReflector;

/// Single-port relay server: HTTP status/landing/control endpoints plus WebSocket endpoints
/// /ws/host and /ws/control on the same TCP port, with an optional UDP reflection socket.
class RelayServer : public QObject {
    Q_OBJECT

public:
    explicit RelayServer(const QHostAddress &bindAddress = QHostAddress::Any,
                         quint16 port = 47800, const QString &controlToken = QString(),
                         int udpPort = 0, QObject *parent = nullptr);
    ~RelayServer() override;

    bool listen();
    void close();
    bool isListening() const { return m_tcpServer && m_tcpServer->isListening(); }
    quint16 port() const;
    int udpReflectorPort() const;
    QStringList urls() const;
    RelayHub *hub() const { return m_hub; }
    int requestCount() const { return m_requestCount; }

signals:
    void shutdownRequested();

private slots:
    void onNewConnection();
    void onHostWebSocket();
    void onControlWebSocket();

private:
    void onSocketReadyRead(QTcpSocket *socket);
    void onSocketDisconnected(QTcpSocket *socket);
    void dispatchHttp(QTcpSocket *socket, const QString &method, const QString &target,
                      const QHash<QString, QString> &headers, const QByteArray &body);
    void writeResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                       const QByteArray &body, const QByteArray &extraHeaders = QByteArray());
    void handleControl(QTcpSocket *socket, const QHash<QString, QString> &headers,
                       const QByteArray &body);
    void handoffWebSocket(QTcpSocket *socket, bool hostRole);
    static QByteArray httpStatusText(int status);
    static bool fixedTimeEquals(const QByteArray &a, const QByteArray &b);

    QHostAddress m_bindAddress;
    quint16 m_requestedPort = 47800;
    QString m_controlToken;
    int m_udpPortOverride = 0;
    QTcpServer *m_tcpServer = nullptr;
    QWebSocketServer *m_hostWsServer = nullptr;
    QWebSocketServer *m_controlWsServer = nullptr;
    RelayHub *m_hub = nullptr;
    RelayUdpReflector *m_reflector = nullptr;
    int m_requestCount = 0;
};

} // namespace drishti
