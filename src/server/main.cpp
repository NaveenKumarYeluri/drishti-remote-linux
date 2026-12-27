#include "relay_server.h"
#include "relay_udp_reflector.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QHostAddress>
#include <QTextStream>
#include <QUrl>

using namespace drishti;

namespace {

struct ListenEndpoint {
    QHostAddress address = QHostAddress::Any;
    quint16 port = 47800;
};

QList<ListenEndpoint> parseUrls(const QString &urls)
{
    QList<ListenEndpoint> result;
    for (const QString &raw : urls.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const QString trimmed = raw.trimmed();
        QUrl url(trimmed.contains(QStringLiteral("://")) ? trimmed : QStringLiteral("http://") + trimmed);
        if (!url.isValid() || url.port() <= 0) {
            continue;
        }
        QHostAddress addr;
        const QString host = url.host();
        if (host.isEmpty() || host == QStringLiteral("*") || host == QStringLiteral("0.0.0.0")
            || host == QStringLiteral("+")) {
            addr = QHostAddress::Any;
        } else if (!addr.setAddress(host)) {
            addr = QHostAddress::Any;
        }
        result.append({addr, static_cast<quint16>(url.port())});
    }
    if (result.isEmpty()) {
        result.append({QHostAddress::Any, 47800});
    }
    return result;
}

int resolveUdpPort(const QString &overridePort, quint16 httpPort)
{
    if (!overridePort.trimmed().isEmpty()) {
        bool ok = false;
        const int parsed = overridePort.trimmed().toInt(&ok);
        return ok ? parsed : 0;
    }
    return httpPort;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DrishtiRelay"));
    app.setApplicationVersion(QStringLiteral(DRISHTI_VERSION));
    app.setOrganizationName(QStringLiteral("Drishti"));

    const QString urlsEnv = qEnvironmentVariable("DRISHTI_URLS", QStringLiteral("http://0.0.0.0:47800"));
    const QList<ListenEndpoint> endpoints = parseUrls(urlsEnv);
    const QString controlToken = qEnvironmentVariable("DRISHTI_CONTROL_TOKEN");
    const QString udpOverride = qEnvironmentVariable("DRISHTI_UDP_PORT");
    const ListenEndpoint primary = endpoints.first();
    const int udpPort = resolveUdpPort(udpOverride, primary.port);

    RelayServer server(primary.address, primary.port, controlToken, udpPort);
    if (!server.listen()) {
        QTextStream(stderr) << "Failed to listen on " << primary.address.toString() << ":"
                            << primary.port << "\n";
        return 1;
    }
    QObject::connect(&server, &RelayServer::shutdownRequested, &app, &QCoreApplication::quit);
    QTextStream(stdout) << "Drishti Relay " << DRISHTI_VERSION << " listening on " << server.urls().join(QStringLiteral(", "))
                        << "\n";
    if (server.udpReflectorPort() > 0) {
        QTextStream(stdout) << "UDP reflection listening on 0.0.0.0:" << server.udpReflectorPort()
                            << " (P2P hole punching)\n";
    } else {
        QTextStream(stdout) << "UDP reflection disabled; relay-only mode\n";
    }
    QTextStream(stdout).flush();
    return app.exec();
}
