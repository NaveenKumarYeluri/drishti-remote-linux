#include "core/protocol/guid.h"
#include "core/protocol/rules.h"
#include "core/protocol/signaling.h"
#include "core/platform/abstractions.h"
#include "core/services/controller_service.h"
#include "core/services/host_service.h"
#include "core/transport/relay_client.h"
#include "core/transport/transport.h"
#include "server/relay_server.h"

#include <QElapsedTimer>
#include <QBuffer>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QUdpSocket>
#include <memory>

using namespace drishti;

namespace {

class PreviewScreen : public IScreenCapture {
public:
    QList<DisplayInfo> displays() override
    {
        return {{.name = QStringLiteral("Preview Screen"), .width = 32, .height = 24, .primary = true}};
    }

    bool capture(const DisplayInfo &display, int quality, double, bool, CapturedScreen &out) override
    {
        QImage image(display.width, display.height, QImage::Format_RGB32);
        image.fill(Qt::blue);
        out.width = image.width();
        out.height = image.height();
        out.frameHash = 1;
        QBuffer buffer(&out.jpeg);
        return buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "JPEG", quality);
    }
};

struct HttpResult {
    int status = 0;
    QByteArray contentType;
    QByteArray body;
};

bool pumpUntil(const std::function<bool()> &predicate, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QTest::qWait(5);
    }
    return predicate();
}

HttpResult httpRequest(quint16 port, const QByteArray &method, const QByteArray &path,
                       const QByteArray &headers = QByteArray(), const QByteArray &body = QByteArray())
{
    QTcpSocket socket;
    socket.connectToHost(QStringLiteral("127.0.0.1"), port);
    if (!pumpUntil([&]() { return socket.state() == QAbstractSocket::ConnectedState; })) {
        return {};
    }
    QByteArray request = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\n";
    request += headers;
    if (!body.isEmpty()) {
        request += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    }
    request += "Connection: close\r\n\r\n";
    request += body;
    socket.write(request);
    socket.flush();
    QByteArray response;
    pumpUntil([&]() {
        response += socket.readAll();
        if (socket.state() == QAbstractSocket::UnconnectedState) {
            response += socket.readAll();
            return true;
        }
        return response.contains("\r\n\r\n")
               && response.size() >= response.indexOf("\r\n\r\n") + 4
                      + QByteArray::number(0).size() && socket.state() != QAbstractSocket::ConnectedState;
    }, 2000);
    response += socket.readAll();
    if (response.isEmpty()) {
        return {};
    }
    HttpResult result;
    const int headerEnd = response.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        return result;
    }
    const QList<QByteArray> lines = response.left(headerEnd).split('\n');
    if (!lines.isEmpty()) {
        const QList<QByteArray> statusParts = lines.first().trimmed().split(' ');
        if (statusParts.size() >= 2) {
            result.status = statusParts.at(1).toInt();
        }
    }
    int contentLength = -1;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines.at(i).trimmed();
        if (line.toLower().startsWith("content-type:")) {
            result.contentType = line.mid(line.indexOf(':') + 1).trimmed();
        } else if (line.toLower().startsWith("content-length:")) {
            contentLength = line.mid(line.indexOf(':') + 1).trimmed().toInt();
        }
    }
    result.body = response.mid(headerEnd + 4);
    if (contentLength >= 0 && result.body.size() < contentLength) {
        pumpUntil([&]() {
            result.body += socket.readAll();
            return result.body.size() >= contentLength
                   || socket.state() == QAbstractSocket::UnconnectedState;
        }, 2000);
        result.body = result.body.left(contentLength);
    }
    return result;
}


/// Minimal HTTP CONNECT proxy used to verify relay WebSocket proxy support.
class LocalHttpConnectProxy : public QObject {
public:
    explicit LocalHttpConnectProxy(QObject *parent = nullptr)
        : QObject(parent)
        , m_server(new QTcpServer(this))
    {
        connect(m_server, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *client = m_server->nextPendingConnection()) {
                handleClient(client);
            }
        });
        m_listening = m_server->listen(QHostAddress::LocalHost, 0);
    }

    bool isListening() const { return m_listening; }
    quint16 port() const { return m_server->serverPort(); }
    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(port()); }
    int tunnelCount() const { return m_tunnelCount; }

private:
    struct Tunnel {
        QTcpSocket *client = nullptr;
        QTcpSocket *upstream = nullptr;
        QByteArray header;
        QByteArray queued;
    };

    void handleClient(QTcpSocket *client)
    {
        auto tunnel = std::make_shared<Tunnel>();
        tunnel->client = client;
        connect(client, &QTcpSocket::readyRead, this, [this, tunnel]() {
            QTcpSocket *socket = tunnel->client;
            if (!socket) {
                return;
            }
            const QByteArray data = socket->readAll();
            if (tunnel->upstream) {
                if (tunnel->upstream->state() == QAbstractSocket::ConnectedState) {
                    tunnel->upstream->write(data);
                } else {
                    tunnel->queued += data;
                }
                return;
            }
            tunnel->header += data;
            const int end = tunnel->header.indexOf("\r\n\r\n");
            if (end < 0) {
                return;
            }
            const QList<QByteArray> lines = tunnel->header.left(end).split('\n');
            const QList<QByteArray> request = lines.value(0).trimmed().split(' ');
            if (request.size() < 2 || request.at(0).toUpper() != "CONNECT") {
                socket->write("HTTP/1.1 405 Method Not Allowed\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
                return;
            }
            const QByteArray target = request.at(1);
            const int colon = target.lastIndexOf(':');
            if (colon <= 0) {
                socket->disconnectFromHost();
                return;
            }
            QByteArray host = target.left(colon);
            if (host.startsWith('[') && host.endsWith(']')) {
                host = host.mid(1, host.size() - 2);
            }
            bool ok = false;
            const uint port = target.mid(colon + 1).toUInt(&ok);
            if (!ok || port < 1 || port > 65535) {
                socket->disconnectFromHost();
                return;
            }
            tunnel->queued = tunnel->header.mid(end + 4);
            tunnel->header.clear();

            auto *upstream = new QTcpSocket(this);
            tunnel->upstream = upstream;
            connect(upstream, &QTcpSocket::connected, this, [this, tunnel]() {
                ++m_tunnelCount;
                tunnel->client->write("HTTP/1.1 200 Connection Established\r\n\r\n");
                if (!tunnel->queued.isEmpty()) {
                    tunnel->upstream->write(tunnel->queued);
                    tunnel->queued.clear();
                }
            });
            connect(upstream, &QTcpSocket::readyRead, this, [tunnel]() {
                if (tunnel->client) {
                    tunnel->client->write(tunnel->upstream->readAll());
                }
            });
            connect(upstream, &QAbstractSocket::disconnected, this, [tunnel]() {
                if (tunnel->client) {
                    tunnel->client->disconnectFromHost();
                }
            });
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
            connect(upstream, &QAbstractSocket::errorOccurred, this,
                    [tunnel](QAbstractSocket::SocketError) {
#else
            connect(upstream, qOverload<QAbstractSocket::SocketError>(&QAbstractSocket::error),
                    this, [tunnel](QAbstractSocket::SocketError) {
#endif
                        if (tunnel->client) {
                            tunnel->client->disconnectFromHost();
                        }
                    });
            upstream->connectToHost(QString::fromLatin1(host), static_cast<quint16>(port));
        });
        connect(client, &QAbstractSocket::disconnected, this, [tunnel]() {
            if (tunnel->upstream) {
                tunnel->upstream->disconnectFromHost();
            }
        });
    }

    QTcpServer *m_server = nullptr;
    bool m_listening = false;
    int m_tunnelCount = 0;
};

} // namespace

class ServerTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        qRegisterMetaType<drishti::TransportFrame>("drishti::TransportFrame");
    }

    void httpEndpointsAndControl()
    {
        RelayServer server(QHostAddress::LocalHost, 0, QStringLiteral("sekret-token"));
        QVERIFY(server.listen());
        QVERIFY(server.port() > 0);
        const quint16 port = server.port();

        const HttpResult health = httpRequest(port, "GET", "/healthz");
        QCOMPARE(health.status, 200);
        QVERIFY(health.contentType.contains("application/json"));
        const QJsonObject healthJson = QJsonDocument::fromJson(health.body).object();
        QCOMPARE(healthJson.value(QStringLiteral("status")).toString(), QStringLiteral("ok"));
        QCOMPARE(healthJson.value(QStringLiteral("service")).toString(), QStringLiteral("drishti-relay"));
        QVERIFY(healthJson.contains(QStringLiteral("paused")));
        QCOMPARE(healthJson.value(QStringLiteral("onlineHosts")).toInt(), 0);
        QCOMPARE(healthJson.value(QStringLiteral("activeSessions")).toInt(), 0);
        QVERIFY(healthJson.value(QStringLiteral("timeUtc")).isString());
        QCOMPARE(healthJson.value(QStringLiteral("udpPort")).toInt(), static_cast<int>(server.udpReflectorPort()));
        QVERIFY(server.udpReflectorPort() > 0);

        const HttpResult info = httpRequest(port, "GET", "/api/info");
        QCOMPARE(info.status, 200);
        const QJsonObject infoJson = QJsonDocument::fromJson(info.body).object();
        QCOMPARE(infoJson.value(QStringLiteral("type")).toString(), QStringLiteral("info"));
        QCOMPARE(infoJson.value(QStringLiteral("serverName")).toString(), QStringLiteral("Drishti Relay"));
        QCOMPARE(infoJson.value(QStringLiteral("protocolVersion")).toInt(), 1);

        const HttpResult landing = httpRequest(port, "GET", "/");
        QCOMPARE(landing.status, 200);
        QVERIFY(landing.contentType.contains("text/html"));
        QVERIFY(landing.body.contains("Drishti"));
        QVERIFY(landing.body.contains(QByteArray("v") + DRISHTI_VERSION));
        QVERIFY(!landing.body.contains("%VERSION%"));

        const HttpResult svg = httpRequest(port, "GET", "/favicon.svg");
        QCOMPARE(svg.status, 200);
        QVERIFY(svg.body.contains("<svg"));

        const HttpResult ico = httpRequest(port, "GET", "/favicon.ico");
        QCOMPARE(ico.status, 200);
        QVERIFY(!ico.body.isEmpty());

        QCOMPARE(httpRequest(port, "GET", "/nope").status, 404);

        // Control endpoint auth and actions.
        QCOMPARE(httpRequest(port, "POST", "/internal/control", "X-Drishti-Control-Token: wrong\r\n",
                             R"({"action":"pause"})")
                     .status,
                 401);
        QCOMPARE(httpRequest(port, "POST", "/internal/control", "X-Drishti-Control-Token: sekret-token\r\n",
                             "{bad")
                     .status,
                 400);
        QCOMPARE(httpRequest(port, "POST", "/internal/control", "X-Drishti-Control-Token: sekret-token\r\n",
                             R"({"action":"explode"})")
                     .status,
                 400);
        const HttpResult pause = httpRequest(port, "POST", "/internal/control",
                                             "X-Drishti-Control-Token: sekret-token\r\n",
                                             R"({"action":"Pause"})");
        QCOMPARE(pause.status, 200);
        QVERIFY(QJsonDocument::fromJson(pause.body).object().value(QStringLiteral("paused")).toBool());
        QVERIFY(server.hub()->isPaused());
        const HttpResult resume = httpRequest(port, "POST", "/internal/control",
                                              "X-Drishti-Control-Token: sekret-token\r\n",
                                              R"({"action":"resume"})");
        QCOMPARE(resume.status, 200);
        QVERIFY(!server.hub()->isPaused());

        // Without a configured token the control route does not exist.
        RelayServer noToken(QHostAddress::LocalHost, 0, QString());
        QVERIFY(noToken.listen());
        QCOMPARE(httpRequest(noToken.port(), "POST", "/internal/control", QByteArray(), R"({"action":"pause"})")
                     .status,
                 404);
    }

    void udpReflectorEchoesAddress()
    {
        RelayServer server(QHostAddress::LocalHost, 0);
        QVERIFY(server.listen());
        QVERIFY(server.udpReflectorPort() > 0);
        QUdpSocket client;
        QVERIFY(client.bind(QHostAddress::LocalHost, 0));
        const QByteArray nonce = QByteArray::fromHex("00112233445566778899aabbccddeeff");
        QCOMPARE(client.writeDatagram(UdpReflection::buildRequest(nonce), QHostAddress::LocalHost,
                                      static_cast<quint16>(server.udpReflectorPort())),
                 20);
        QVERIFY(pumpUntil([&]() { return client.hasPendingDatagrams(); }, 2000));
        QByteArray response(64, '\0');
        QHostAddress from;
        quint16 fromPort = 0;
        const qint64 length = client.readDatagram(response.data(), response.size(), &from, &fromPort);
        QCOMPARE(length, static_cast<qint64>(UdpReflection::kResponseSize));
        response.truncate(static_cast<qsizetype>(length));
        quint32 ipv4 = 0;
        quint16 port = 0;
        QVERIFY(UdpReflection::parseResponse(response, nonce, ipv4, port));
        QCOMPARE(port, client.localPort());
        QCOMPARE(ipv4, static_cast<quint32>(0x7f000001));
    }

    void controllerReceivesViewOnlyVideoOverRelay()
    {
        RelayServer relay(QHostAddress::LocalHost, 0);
        QVERIFY(relay.listen());

        PreviewScreen screen;
        HostOptions options;
        options.deviceId = QStringLiteral("123456789");
        options.displayName = QStringLiteral("Meera-PC");
        options.relayUrl = QStringLiteral("ws://127.0.0.1:%1").arg(relay.port());
        options.enableDirectListener = false;
        options.enableLanDiscovery = false;
        options.enableP2P = false;
        options.forceViewOnly = true;
        options.screen = &screen;
        HostService host(options);
        host.start();
        QTRY_VERIFY_WITH_TIMEOUT(relay.hub()->isHostOnline(options.deviceId), 4000);

        ControllerOptions controllerOptions;
        controllerOptions.controllerName = QStringLiteral("Aarav-Laptop");
        controllerOptions.enableP2P = false;
        ControllerService controller(controllerOptions);
        QImage received;
        QSignalSpy failure(&controller, &ControllerService::failed);
        QSignalSpy consent(&host, &HostService::consentRequested);
        QSignalSpy hostChatSpy(&host, &HostService::sessionChatMessage);
        QSignalSpy controllerChatSpy(&controller, &ControllerService::chatMessageReceived);
        connect(&controller, &ControllerService::videoFrameReceived, &controller, [&received](const VideoFramePacket &frame) {
            received = QImage::fromData(frame.data, "JPEG");
        });
        // A controller requesting full access still gets a view-only session.
        controller.connectRelay(options.relayUrl, options.deviceId, host.securityCode(), QStringLiteral("code"), false);
        QTRY_COMPARE_WITH_TIMEOUT(consent.size(), 1, 4000);
        QVERIFY(received.isNull());
        QVERIFY(!controller.isConnected());
        const auto prompts = host.pendingPrompts();
        QCOMPARE(prompts.size(), 1);
        QVERIFY(prompts.first()->viewOnly());
        prompts.first()->allow();
        QTRY_VERIFY_WITH_TIMEOUT(!received.isNull() || !failure.isEmpty(), 4000);
        QVERIFY2(failure.isEmpty(), qPrintable(failure.value(0).value(1).toString()));
        QCOMPARE(consent.size(), 1);
        QCOMPARE(received.size(), QSize(32, 24));
        QVERIFY(controller.isViewOnly());
        QCOMPARE(controller.sessionInfo().hostName, options.displayName);
        QVERIFY(!controller.sendMouseMove(0.5, 0.5));
        QString chatError;
        QVERIFY2(controller.sendChat(QStringLiteral("Hello over relay"), &chatError), qPrintable(chatError));
        QTRY_COMPARE_WITH_TIMEOUT(hostChatSpy.count(), 1, 2000);
        QCOMPARE(hostChatSpy.at(0).at(1).toString(), QStringLiteral("Hello over relay"));
        host.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isConnected(), 4000);
        QTRY_COMPARE_WITH_TIMEOUT(relay.hub()->activeSessions(), 0, 4000);
    }

    void invalidProxyFailsBeforeConnecting()
    {
        RelayClient host(QStringLiteral("ws://127.0.0.1:47800"), RelayClientRole::Host,
                         QStringLiteral("123456789"), QStringLiteral("Meera-PC"),
                         QStringLiteral("linux"), QStringLiteral("0.1.0"), false,
                         QStringLiteral("ftp://bad"));
        QSignalSpy failed(&host, &RelayClient::registrationFailed);
        host.connectAndRegister();
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), QStringLiteral("invalid_request"));
        QCOMPARE(failed.at(0).at(1).toString(), QStringLiteral("Invalid proxy URL."));
        QVERIFY(!host.isConnected());

        RelayClient controller(QStringLiteral("ws://127.0.0.1:47800"), RelayClientRole::Controller,
                               QString(), QStringLiteral("Aarav-Laptop"), QStringLiteral("linux"),
                               QStringLiteral("0.1.0"), false,
                               QStringLiteral("http://proxy.example.com:8080/path"));
        QSignalSpy connectFailed(&controller, &RelayClient::connectFailed);
        controller.connectController();
        QCOMPARE(connectFailed.count(), 1);
        QCOMPARE(connectFailed.at(0).at(0).toString(), QStringLiteral("invalid_request"));
        QCOMPARE(connectFailed.at(0).at(1).toString(), QStringLiteral("Invalid proxy URL."));
    }

    void hostAndControllerConnectThroughHttpProxy()
    {
        RelayServer server(QHostAddress::LocalHost, 0);
        QVERIFY(server.listen());
        LocalHttpConnectProxy proxy;
        QVERIFY(proxy.isListening());
        const QString url = QStringLiteral("ws://127.0.0.1:%1").arg(server.port());
        const QString hostId = QStringLiteral("123456789");

        RelayClient host(url, RelayClientRole::Host, hostId, QStringLiteral("Meera-PC"),
                         QStringLiteral("linux"), QStringLiteral("0.1.0"), false, proxy.url());
        QSignalSpy hostRegistered(&host, &RelayClient::registered);
        QSignalSpy hostIncoming(&host, &RelayClient::sessionOpened);
        host.connectAndRegister();
        QTRY_COMPARE_WITH_TIMEOUT(hostRegistered.count(), 1, 4000);
        QVERIFY(host.isConnected());

        RelayClient controller(url, RelayClientRole::Controller, QString(),
                               QStringLiteral("Aarav-Laptop"), QStringLiteral("linux"),
                               QStringLiteral("0.1.0"), false, proxy.url());
        QSignalSpy controllerConnected(&controller, &RelayClient::connected);
        QSignalSpy controllerCreated(&controller, &RelayClient::sessionCreated);
        controller.connectController();
        QTRY_COMPARE_WITH_TIMEOUT(controllerConnected.count(), 1, 4000);
        controller.openSession(hostId, QStringLiteral("Aarav-Laptop"), false);
        QTRY_COMPARE_WITH_TIMEOUT(controllerCreated.count(), 1, 4000);
        QTRY_COMPARE_WITH_TIMEOUT(hostIncoming.count(), 1, 4000);
        QVERIFY2(proxy.tunnelCount() >= 2,
                 qPrintable(QStringLiteral("Expected both clients to use the proxy, got %1 tunnels")
                                .arg(proxy.tunnelCount())));

        RelaySessionTransport *controllerTransport = nullptr;
        for (const QVariant &arg : controllerCreated.at(0)) {
            if (arg.canConvert<RelaySessionTransport *>()) {
                controllerTransport = arg.value<RelaySessionTransport *>();
                break;
            }
        }
        RelaySessionTransport *hostTransport = nullptr;
        for (const QVariant &arg : hostIncoming.at(0)) {
            if (arg.canConvert<RelaySessionTransport *>()) {
                hostTransport = arg.value<RelaySessionTransport *>();
                break;
            }
        }
        QVERIFY(controllerTransport);
        QVERIFY(hostTransport);

        QSignalSpy hostFrames(hostTransport, &Transport::frameReceived);
        QVERIFY(controllerTransport->sendText(QStringLiteral("through-proxy")));
        QTRY_COMPARE_WITH_TIMEOUT(hostFrames.count(), 1, 4000);
        const TransportFrame frame = qvariant_cast<TransportFrame>(hostFrames.at(0).at(0));
        QCOMPARE(frame.kind, TransportFrame::Kind::Text);
        QCOMPARE(frame.text, QStringLiteral("through-proxy"));

        controllerTransport->close(QStringLiteral("done"));
        controller.disconnectFromRelay();
        host.disconnectFromRelay();
    }

    void hostServiceAndControllerUseConfiguredHttpProxy()
    {
        RelayServer relay(QHostAddress::LocalHost, 0);
        QVERIFY(relay.listen());
        LocalHttpConnectProxy proxy;
        QVERIFY(proxy.isListening());
        const QString relayUrl = QStringLiteral("ws://127.0.0.1:%1").arg(relay.port());

        PreviewScreen screen;
        HostOptions options;
        options.deviceId = QStringLiteral("987654321");
        options.displayName = QStringLiteral("Kabir-PC");
        options.relayUrl = relayUrl;
        options.proxyUrl = proxy.url();
        options.enableDirectListener = false;
        options.enableLanDiscovery = false;
        options.enableP2P = false;
        options.forceViewOnly = true;
        options.screen = &screen;
        HostService host(options);
        host.start();
        QTRY_VERIFY_WITH_TIMEOUT(relay.hub()->isHostOnline(options.deviceId), 4000);

        ControllerOptions controllerOptions;
        controllerOptions.controllerName = QStringLiteral("Ananya-Laptop");
        controllerOptions.proxyUrl = proxy.url();
        controllerOptions.enableP2P = false;
        ControllerService controller(controllerOptions);
        QSignalSpy consent(&host, &HostService::consentRequested);
        QSignalSpy connected(&controller, &ControllerService::connected);
        QSignalSpy failed(&controller, &ControllerService::failed);
        controller.connectRelay(options.relayUrl, options.deviceId, host.securityCode(),
                                QStringLiteral("code"), false);
        QTRY_COMPARE_WITH_TIMEOUT(consent.size(), 1, 4000);
        const auto prompts = host.pendingPrompts();
        QCOMPARE(prompts.size(), 1);
        prompts.first()->allow();
        QTRY_VERIFY_WITH_TIMEOUT(connected.size() == 1 || !failed.isEmpty(), 4000);
        QVERIFY2(failed.isEmpty(), qPrintable(failed.value(0).value(1).toString()));
        QCOMPARE(connected.size(), 1);
        QVERIFY(controller.isViewOnly());
        QVERIFY2(proxy.tunnelCount() >= 2,
                 qPrintable(QStringLiteral("Expected host and controller tunnels, got %1")
                                .arg(proxy.tunnelCount())));

        host.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isConnected(), 4000);
        QTRY_COMPARE_WITH_TIMEOUT(relay.hub()->activeSessions(), 0, 4000);
    }

    void webSocketRelayEndToEnd()
    {
        RelayServer server(QHostAddress::LocalHost, 0, QStringLiteral("tok"));
        QVERIFY(server.listen());
        const QString url = QStringLiteral("ws://127.0.0.1:%1").arg(server.port());
        QVERIFY(server.hub()->udpReflectorPort() > 0);

        // Invalid device ID.
        RelayClient badHost(url, RelayClientRole::Host, QStringLiteral("12345"), QStringLiteral("Bad"));
        QSignalSpy badFailed(&badHost, &RelayClient::registrationFailed);
        badHost.connectAndRegister();
        QTRY_VERIFY_WITH_TIMEOUT(badFailed.count() >= 1, 4000);
        QCOMPARE(badFailed.at(0).at(0).toString(), QStringLiteral("invalid_request"));

        // Host registration.
        RelayClient host(url, RelayClientRole::Host, QStringLiteral("123456789"), QStringLiteral("Meera-PC"),
                         QStringLiteral("linux"), QStringLiteral("0.1.0"), true);
        QSignalSpy hostRegistered(&host, &RelayClient::registered);
        host.connectAndRegister();
        QTRY_COMPARE_WITH_TIMEOUT(hostRegistered.count(), 1, 4000);
        QVERIFY(server.hub()->isHostOnline(QStringLiteral("123456789")));
        QCOMPARE(server.hub()->onlineHosts(), 1);

        // Duplicate ID rejected.
        RelayClient duplicate(url, RelayClientRole::Host, QStringLiteral("123456789"), QStringLiteral("Other"));
        QSignalSpy duplicateFailed(&duplicate, &RelayClient::registrationFailed);
        duplicate.connectAndRegister();
        QTRY_VERIFY_WITH_TIMEOUT(duplicateFailed.count() >= 1, 4000);
        QCOMPARE(duplicateFailed.at(0).at(0).toString(), QStringLiteral("id_taken"));

        // Controller connects to host.
        RelayClient controller(url, RelayClientRole::Controller, QString(), QStringLiteral("Aarav-Laptop"),
                               QStringLiteral("linux"), QStringLiteral("0.1.0"), true);
        QSignalSpy controllerConnected(&controller, &RelayClient::connected);
        QSignalSpy controllerCreated(&controller, &RelayClient::sessionCreated);
        QSignalSpy hostIncoming(&host, &RelayClient::sessionOpened);
        controller.connectController();
        QTRY_COMPARE_WITH_TIMEOUT(controllerConnected.count(), 1, 4000);
        controller.openSession(QStringLiteral("123456789"), QStringLiteral("Aarav-Laptop"), true);
        QTRY_COMPARE_WITH_TIMEOUT(controllerCreated.count(), 1, 4000);
        QTRY_COMPARE_WITH_TIMEOUT(hostIncoming.count(), 1, 4000);
        QCOMPARE(server.hub()->activeSessions(), 1);

        auto *controllerTransport = qobject_cast<RelaySessionTransport *>(controllerCreated.at(0).at(0).value<QObject *>());
        QVERIFY(controllerTransport || controllerCreated.at(0).at(0).canConvert<RelaySessionTransport *>());
        if (!controllerTransport) {
            controllerTransport = qvariant_cast<RelaySessionTransport *>(controllerCreated.at(0).at(0));
        }
        RelaySessionTransport *hostTransport = nullptr;
        for (const QVariant &arg : hostIncoming.at(0)) {
            if (arg.canConvert<RelaySessionTransport *>()) {
                hostTransport = arg.value<RelaySessionTransport *>();
                break;
            }
        }
        QVERIFY(controllerTransport);
        QVERIFY(hostTransport);
        QVERIFY(controllerTransport->supportsP2P());
        QVERIFY(hostTransport->supportsP2P());
        QCOMPARE(controllerTransport->udpReflectorPort(), server.udpReflectorPort());
        QCOMPARE(hostTransport->controllerName(), QStringLiteral("Aarav-Laptop"));
        QCOMPARE(controllerTransport->hostName(), QStringLiteral("Meera-PC"));

        QSignalSpy hostFrames(hostTransport, &Transport::frameReceived);
        QSignalSpy controllerFrames(controllerTransport, &Transport::frameReceived);
        QVERIFY(controllerTransport->sendText(QStringLiteral("hello host")));
        QVERIFY(controllerTransport->sendBinary(QByteArray::fromHex("00ff10")));
        QVERIFY(hostTransport->sendText(QStringLiteral("hello controller")));
        QVERIFY(hostTransport->sendBinary(QByteArray(2000, 'b')));
        QTRY_COMPARE_WITH_TIMEOUT(hostFrames.count(), 2, 4000);
        QTRY_COMPARE_WITH_TIMEOUT(controllerFrames.count(), 2, 4000);
        bool sawText = false;
        bool sawBinary = false;
        for (const QList<QVariant> &args : hostFrames) {
            const auto frame = qvariant_cast<TransportFrame>(args.at(0));
            if (frame.kind == TransportFrame::Kind::Text && frame.text == QStringLiteral("hello host")) {
                sawText = true;
            }
            if (frame.kind == TransportFrame::Kind::Binary && frame.binary == QByteArray::fromHex("00ff10")) {
                sawBinary = true;
            }
        }
        QVERIFY(sawText);
        QVERIFY(sawBinary);
        bool sawHostText = false;
        bool sawHostBinary = false;
        for (const QList<QVariant> &args : controllerFrames) {
            const auto frame = qvariant_cast<TransportFrame>(args.at(0));
            if (frame.kind == TransportFrame::Kind::Text && frame.text == QStringLiteral("hello controller")) {
                sawHostText = true;
            }
            if (frame.kind == TransportFrame::Kind::Binary && frame.binary == QByteArray(2000, 'b')) {
                sawHostBinary = true;
            }
        }
        QVERIFY(sawHostText);
        QVERIFY(sawHostBinary);

        // Closing the session notifies the peer.
        QSignalSpy hostClosed(hostTransport, &Transport::closed);
        controllerTransport->close(QStringLiteral("done"));
        QTRY_VERIFY_WITH_TIMEOUT(hostClosed.count() >= 1, 4000);
        QTRY_COMPARE_WITH_TIMEOUT(server.hub()->activeSessions(), 0, 4000);

        // Offline target fails.
        QSignalSpy controllerFailed(&controller, &RelayClient::connectFailed);
        controller.openSession(QStringLiteral("999999999"), QStringLiteral("Aarav-Laptop"), false);
        QTRY_VERIFY_WITH_TIMEOUT(controllerFailed.count() >= 1, 4000);
        QCOMPARE(controllerFailed.at(0).at(0).toString(), QStringLiteral("offline"));

        // Pause blocks new registrations.
        server.hub()->setPaused(true);
        RelayClient pausedHost(url, RelayClientRole::Host, QStringLiteral("555555555"), QStringLiteral("Paused"));
        QSignalSpy pausedFailed(&pausedHost, &RelayClient::registrationFailed);
        pausedHost.connectAndRegister();
        QTRY_VERIFY_WITH_TIMEOUT(pausedFailed.count() >= 1, 4000);
        QCOMPARE(pausedFailed.at(0).at(0).toString(), QStringLiteral("relay_paused"));
        server.hub()->setPaused(false);

        controller.disconnectFromRelay();
        host.disconnectFromRelay();
        QTRY_COMPARE_WITH_TIMEOUT(server.hub()->onlineHosts(), 0, 4000);
    }
};

QTEST_MAIN(ServerTest)
#include "tst_server.moc"
