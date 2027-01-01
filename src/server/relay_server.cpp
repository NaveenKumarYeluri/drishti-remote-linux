#include "relay_server.h"

#include "core/protocol/rules.h"
#include "relay_udp_reflector.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QPointer>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QWebSocket>
#include <QWebSocketServer>

#ifndef DRISHTI_VERSION
#define DRISHTI_VERSION "0.1.0"
#endif

namespace drishti {

namespace {

constexpr int kMaxHeaderBytes = 32 * 1024;
constexpr int kMaxControlBodyBytes = 64 * 1024;

const char *kFaviconSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 64\">"
    "<defs><linearGradient id=\"g\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\">"
    "<stop offset=\"0\" stop-color=\"#6366f1\"/><stop offset=\"1\" stop-color=\"#0ea5e9\"/>"
    "</linearGradient></defs>"
    "<rect width=\"64\" height=\"64\" rx=\"16\" fill=\"url(#g)\"/>"
    "<path d=\"M12 32c7-11 14-16 20-16s13 5 20 16c-7 11-14 16-20 16s-13-5-20-16z\" "
    "fill=\"none\" stroke=\"#fff\" stroke-width=\"4\"/>"
    "<circle cx=\"32\" cy=\"32\" r=\"6\" fill=\"#fff\"/></svg>";

const char *kLandingHtml = R"HTML(<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>Drishti Relay</title>
  <link rel="icon" type="image/svg+xml" href="/favicon.svg">
  <style>
    :root { color-scheme: dark; }
    body { margin: 0; min-height: 100vh; display: grid; place-items: center; background: radial-gradient(1000px 600px at 20% 0%, #1e2a5e 0%, #090d1c 55%, #060912 100%); color: #eef2ff; font-family: system-ui, sans-serif; }
    main { max-width: 680px; padding: 48px 28px; }
    .brand { display: flex; align-items: center; gap: 12px; }
    .brand img { width: 38px; height: 38px; border-radius: 10px; }
    .badge { display: inline-flex; align-items: center; gap: 8px; font-size: 12px; letter-spacing: .14em; text-transform: uppercase; color: #7dd3fc; border: 1px solid #1e3a5f; border-radius: 999px; padding: 6px 12px; background: rgba(14, 116, 144, .12); }
    h1 { font-size: 44px; line-height: 1.05; margin: 24px 0 14px; letter-spacing: -0.03em; }
    h1 span { color: #8b8cff; }
    p { color: #9aa7c7; line-height: 1.65; font-size: 16px; }
    .grid { display: grid; grid-template-columns: repeat(3, 1fr); gap: 12px; margin: 28px 0; }
    .card { border: 1px solid #1f2a48; background: rgba(17, 24, 46, .72); border-radius: 14px; padding: 14px; }
    .card b { display: block; font-size: 20px; color: #f8fafc; }
    .card small { color: #7c8bab; }
    code { background: #10182e; border: 1px solid #243052; border-radius: 6px; padding: 2px 6px; color: #c7d2fe; }
    a { color: #7dd3fc; }
    footer { margin-top: 28px; color: #64748b; font-size: 13px; }
  </style>
</head>
<body>
  <main>
    <div class="brand">
      <img src="/favicon.svg" alt="">
      <div class="badge">Relay server</div>
    </div>
    <h1>Drishti <span>Relay</span></h1>
    <p>This is a self-hosted rendezvous and encrypted relay service for Drishti Remote. It introduces devices by ID and forwards end-to-end encrypted session packets. It never sees your screen, input, security codes, or passwords.</p>
    <div class="grid">
      <div class="card"><b>47800</b><small>WebSocket port (TCP)</small></div>
      <div class="card"><b>SRP + AES-GCM</b><small>End-to-end encryption</small></div>
      <div class="card"><b>v%VERSION%</b><small>Server version</small></div>
    </div>
    <p>Point the Drishti Remote app's <code>Relay URL</code> setting at this host (use <code>wss://</code> in production, behind a TLS reverse proxy). Health check: <a href="/healthz">/healthz</a> &middot; Info: <a href="/api/info">/api/info</a></p>
    <footer>Drishti Remote is free software under the GNU AGPL-3.0.</footer>
  </main>
</body>
</html>
)HTML";

QByteArray faviconIco()
{
    static const QByteArray png = QByteArray::fromBase64(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=");
    QByteArray ico;
    ico.append(QByteArray::fromHex("0000010001000101000001001800"));
    ico.append(static_cast<char>(png.size() & 0xff));
    ico.append(static_cast<char>((png.size() >> 8) & 0xff));
    ico.append(static_cast<char>((png.size() >> 16) & 0xff));
    ico.append(static_cast<char>((png.size() >> 24) & 0xff));
    ico.append(QByteArray::fromHex("16000000"));
    ico.append(png);
    return ico;
}

} // namespace

RelayServer::RelayServer(const QHostAddress &bindAddress, quint16 port, const QString &controlToken,
                         int udpPort, QObject *parent)
    : QObject(parent)
    , m_bindAddress(bindAddress)
    , m_requestedPort(port)
    , m_controlToken(controlToken)
    , m_udpPortOverride(udpPort)
{
}

RelayServer::~RelayServer()
{
    close();
}

bool RelayServer::listen()
{
    if (m_tcpServer) {
        return m_tcpServer->isListening();
    }
    m_hub = new RelayHub(this);
    m_tcpServer = new QTcpServer(this);
    if (!m_tcpServer->listen(m_bindAddress, m_requestedPort)) {
        m_tcpServer->deleteLater();
        m_tcpServer = nullptr;
        return false;
    }
    connect(m_tcpServer, &QTcpServer::newConnection, this, &RelayServer::onNewConnection);

    m_hostWsServer = new QWebSocketServer(QStringLiteral("Drishti Relay"), QWebSocketServer::NonSecureMode, this);
    m_controlWsServer = new QWebSocketServer(QStringLiteral("Drishti Relay"), QWebSocketServer::NonSecureMode, this);
    connect(m_hostWsServer, &QWebSocketServer::newConnection, this, &RelayServer::onHostWebSocket);
    connect(m_controlWsServer, &QWebSocketServer::newConnection, this, &RelayServer::onControlWebSocket);

    int reflectorPort = m_udpPortOverride > 0 ? m_udpPortOverride : static_cast<int>(m_tcpServer->serverPort());
    if (reflectorPort >= 1 && reflectorPort <= 65535) {
        m_reflector = new RelayUdpReflector(this);
        if (m_reflector->bind(static_cast<quint16>(reflectorPort))) {
            m_hub->setUdpReflectorPort(m_reflector->port());
        } else {
            m_reflector->deleteLater();
            m_reflector = nullptr;
            m_hub->setUdpReflectorPort(0);
        }
    }
    return true;
}

void RelayServer::close()
{
    if (m_tcpServer) {
        m_tcpServer->close();
        m_tcpServer->deleteLater();
        m_tcpServer = nullptr;
    }
    if (m_reflector) {
        m_reflector->deleteLater();
        m_reflector = nullptr;
    }
    if (m_hostWsServer) {
        m_hostWsServer->deleteLater();
        m_hostWsServer = nullptr;
    }
    if (m_controlWsServer) {
        m_controlWsServer->deleteLater();
        m_controlWsServer = nullptr;
    }
}

quint16 RelayServer::port() const
{
    return m_tcpServer ? m_tcpServer->serverPort() : 0;
}

int RelayServer::udpReflectorPort() const
{
    return m_hub ? m_hub->udpReflectorPort() : 0;
}

QStringList RelayServer::urls() const
{
    QStringList list;
    if (m_tcpServer && m_tcpServer->isListening()) {
        list.append(QStringLiteral("http://127.0.0.1:%1").arg(m_tcpServer->serverPort()));
    }
    return list;
}

void RelayServer::onNewConnection()
{
    while (QTcpSocket *socket = m_tcpServer->nextPendingConnection()) {
        socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { onSocketReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [socket]() {
            if (socket) {
                socket->deleteLater();
            }
        });
        if (socket->bytesAvailable() > 0) {
            onSocketReadyRead(socket);
        }
    }
}

void RelayServer::onSocketDisconnected(QTcpSocket *socket)
{
    if (socket) {
        socket->deleteLater();
    }
}

void RelayServer::onSocketReadyRead(QTcpSocket *socket)
{
    if (!socket || socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    const QByteArray peeked = socket->peek(kMaxHeaderBytes + 4);
    const int headerEnd = peeked.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        if (peeked.size() > kMaxHeaderBytes && socket->bytesAvailable() > kMaxHeaderBytes) {
            socket->readAll();
            writeResponse(socket, 431, "text/plain; charset=utf-8", "Request header too large.");
        }
        return;
    }
    if (headerEnd > kMaxHeaderBytes) {
        socket->readAll();
        writeResponse(socket, 431, "text/plain; charset=utf-8", "Request header too large.");
        return;
    }
    const QByteArray headerBlock = peeked.left(headerEnd);
    const QList<QByteArray> lines = headerBlock.split('\n');
    if (lines.isEmpty()) {
        socket->readAll();
        writeResponse(socket, 400, "text/plain; charset=utf-8", "Bad request.");
        return;
    }
    const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
    if (requestLine.size() < 2) {
        socket->readAll();
        writeResponse(socket, 400, "text/plain; charset=utf-8", "Bad request.");
        return;
    }
    const QString method = QString::fromLatin1(requestLine.at(0)).toUpper();
    const QString target = QString::fromUtf8(requestLine.at(1));
    QHash<QString, QString> headers;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines.at(i).trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0) {
            continue;
        }
        headers.insert(QString::fromLatin1(line.left(colon)).trimmed().toLower(),
                       QString::fromUtf8(line.mid(colon + 1)).trimmed());
    }
    const bool isWsUpgrade = headers.value(QStringLiteral("upgrade")).compare(QStringLiteral("websocket"),
                                                                             Qt::CaseInsensitive) == 0;
    if (isWsUpgrade) {
        // Hand off to QWebSocketServer immediately, in this same call stack, while the
        // handshake bytes are still unread in the socket. QWebSocketServer parses them
        // itself; deferring with a queued call lets the socket's read notifier consume
        // the request first and the upgrade never completes.
        QString path = target;
        const int query = path.indexOf(QLatin1Char('?'));
        if (query >= 0) {
            path = path.left(query);
        }
        if (path == QStringLiteral("/ws/host")) {
            handoffWebSocket(socket, true);
        } else if (path == QStringLiteral("/ws/control")) {
            handoffWebSocket(socket, false);
        } else {
            socket->readAll();
            writeResponse(socket, 404, "text/plain; charset=utf-8", "WebSocket endpoint not found.");
        }
        return;
    }
    int contentLength = 0;
    if (headers.contains(QStringLiteral("content-length"))) {
        bool ok = false;
        contentLength = headers.value(QStringLiteral("content-length")).toInt(&ok);
        if (!ok || contentLength < 0 || contentLength > kMaxControlBodyBytes) {
            socket->readAll();
            writeResponse(socket, 413, "text/plain; charset=utf-8", "Request body too large.");
            return;
        }
    }
    const int total = headerEnd + 4 + contentLength;
    if (socket->bytesAvailable() < total) {
        return;
    }
    const QByteArray all = socket->readAll();
    const QByteArray body = all.mid(headerEnd + 4, contentLength);
    dispatchHttp(socket, method, target, headers, body);
}

void RelayServer::dispatchHttp(QTcpSocket *socket, const QString &method, const QString &target,
                               const QHash<QString, QString> &headers, const QByteArray &body)
{
    Q_UNUSED(body);
    ++m_requestCount;
    QString path = target;
    const int query = path.indexOf(QLatin1Char('?'));
    if (query >= 0) {
        path = path.left(query);
    }
    if (method == QStringLiteral("GET") && path == QStringLiteral("/healthz")) {
        QJsonObject obj;
        obj[QStringLiteral("status")] = QStringLiteral("ok");
        obj[QStringLiteral("service")] = QStringLiteral("drishti-relay");
        obj[QStringLiteral("version")] = QStringLiteral(DRISHTI_VERSION);
        obj[QStringLiteral("paused")] = m_hub->isPaused();
        obj[QStringLiteral("onlineHosts")] = m_hub->onlineHosts();
        obj[QStringLiteral("activeSessions")] = m_hub->activeSessions();
        obj[QStringLiteral("udpPort")] = m_hub->udpReflectorPort() > 0
            ? QJsonValue(m_hub->udpReflectorPort())
            : QJsonValue(QJsonValue::Null);
        obj[QStringLiteral("timeUtc")] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        writeResponse(socket, 200, "application/json; charset=utf-8",
                      QJsonDocument(obj).toJson(QJsonDocument::Compact));
        return;
    }
    if (method == QStringLiteral("GET") && path == QStringLiteral("/api/info")) {
        QJsonObject obj;
        obj[QStringLiteral("type")] = QStringLiteral("info");
        obj[QStringLiteral("serverName")] = QStringLiteral("Drishti Relay");
        obj[QStringLiteral("version")] = QStringLiteral(DRISHTI_VERSION);
        obj[QStringLiteral("protocolVersion")] = 1;
        obj[QStringLiteral("onlineHosts")] = m_hub->onlineHosts();
        obj[QStringLiteral("activeSessions")] = m_hub->activeSessions();
        if (m_hub->udpReflectorPort() > 0) {
            obj[QStringLiteral("udpPort")] = m_hub->udpReflectorPort();
        }
        writeResponse(socket, 200, "application/json; charset=utf-8",
                      QJsonDocument(obj).toJson(QJsonDocument::Compact));
        return;
    }
    if (method == QStringLiteral("GET") && path == QStringLiteral("/favicon.svg")) {
        writeResponse(socket, 200, "image/svg+xml", QByteArray(kFaviconSvg));
        return;
    }
    if (method == QStringLiteral("GET") && path == QStringLiteral("/favicon.ico")) {
        writeResponse(socket, 200, "image/x-icon", faviconIco());
        return;
    }
    if (method == QStringLiteral("GET") && path == QStringLiteral("/")) {
        QByteArray landing(kLandingHtml);
        landing.replace("%VERSION%", DRISHTI_VERSION);
        writeResponse(socket, 200, "text/html; charset=utf-8", landing);
        return;
    }
    if (path == QLatin1String(RelayControl::kPath) && !m_controlToken.isEmpty()) {
        if (method != QStringLiteral("POST")) {
            writeResponse(socket, 405, "application/json", R"({"error":"method_not_allowed"})");
            return;
        }
        handleControl(socket, headers, body);
        return;
    }
    writeResponse(socket, 404, "text/plain; charset=utf-8", "Not found.");
}

void RelayServer::handleControl(QTcpSocket *socket, const QHash<QString, QString> &headers,
                                const QByteArray &bodyRaw)
{
    const QHostAddress remote = socket->peerAddress();
    bool isLoopback = remote.isLoopback();
    if (!isLoopback && remote.protocol() == QAbstractSocket::IPv6Protocol) {
        bool ok = false;
        const quint32 v4 = remote.toIPv4Address(&ok);
        if (ok) {
            isLoopback = QHostAddress(v4).isLoopback();
        }
    }
    if (!isLoopback) {
        writeResponse(socket, 403, "application/json", R"({"error":"forbidden"})");
        return;
    }
    const QByteArray provided = headers.value(QString::fromLatin1(RelayControl::kTokenHeader).toLower()).toUtf8();
    const QByteArray expected = m_controlToken.toUtf8();
    if (!fixedTimeEquals(provided, expected)) {
        writeResponse(socket, 401, "application/json", R"({"error":"unauthorized"})");
        return;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(bodyRaw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        writeResponse(socket, 400, "application/json", R"({"error":"invalid_json"})");
        return;
    }
    const QString action = doc.object().value(QStringLiteral("action")).toString().trimmed().toLower();
    if (action == QLatin1String(RelayControl::kActionPause)) {
        m_hub->setPaused(true);
        writeResponse(socket, 200, "application/json", R"({"status":"ok","paused":true})");
        return;
    }
    if (action == QLatin1String(RelayControl::kActionResume)) {
        m_hub->setPaused(false);
        writeResponse(socket, 200, "application/json", R"({"status":"ok","paused":false})");
        return;
    }
    if (action == QLatin1String(RelayControl::kActionShutdown)) {
        writeResponse(socket, 200, "application/json", R"({"status":"stopping"})");
        QTimer::singleShot(100, this, [this]() {
            emit shutdownRequested();
            QCoreApplication::quit();
        });
        return;
    }
    writeResponse(socket, 400, "application/json", R"({"error":"unknown_action"})");
}

void RelayServer::writeResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                                const QByteArray &body, const QByteArray &extraHeaders)
{
    if (!socket) {
        return;
    }
    QByteArray response;
    response += "HTTP/1.1 " + QByteArray::number(status) + " " + httpStatusText(status) + "\r\n";
    response += "Content-Type: " + contentType + "\r\n";
    response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    response += "Connection: close\r\n";
    response += "Cache-Control: no-store\r\n";
    response += extraHeaders;
    response += "\r\n";
    response += body;
    socket->write(response);
    socket->flush();
    socket->disconnectFromHost();
}

QByteArray RelayServer::httpStatusText(int status)
{
    switch (status) {
    case 200: return QByteArrayLiteral("OK");
    case 400: return QByteArrayLiteral("Bad Request");
    case 401: return QByteArrayLiteral("Unauthorized");
    case 403: return QByteArrayLiteral("Forbidden");
    case 404: return QByteArrayLiteral("Not Found");
    case 405: return QByteArrayLiteral("Method Not Allowed");
    case 413: return QByteArrayLiteral("Payload Too Large");
    case 431: return QByteArrayLiteral("Request Header Fields Too Large");
    default: return QByteArrayLiteral("Error");
    }
}

bool RelayServer::fixedTimeEquals(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    unsigned char diff = 0;
    for (int i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    }
    return diff == 0;
}

void RelayServer::handoffWebSocket(QTcpSocket *socket, bool hostRole)
{
    if (!socket) {
        return;
    }
    // The handshake request bytes are still unread in the socket; QWebSocketServer parses them itself.
    // Detach our own handlers first so our readyRead/disconnected lambdas no longer touch the socket,
    // then hand it over synchronously while the request bytes are still available.
    QObject::disconnect(socket, nullptr, this, nullptr);
    if (hostRole) {
        m_hostWsServer->handleConnection(socket);
    } else {
        m_controlWsServer->handleConnection(socket);
    }
}

void RelayServer::onHostWebSocket()
{
    while (m_hostWsServer && m_hostWsServer->hasPendingConnections()) {
        QWebSocket *socket = m_hostWsServer->nextPendingConnection();
        if (socket && m_hub) {
            m_hub->attachHost(socket);
        }
    }
}

void RelayServer::onControlWebSocket()
{
    while (m_controlWsServer && m_controlWsServer->hasPendingConnections()) {
        QWebSocket *socket = m_controlWsServer->nextPendingConnection();
        if (socket && m_hub) {
            m_hub->attachController(socket);
        }
    }
}

} // namespace drishti
