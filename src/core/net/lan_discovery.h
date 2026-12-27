#pragma once

#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QStringList>

class QUdpSocket;
class QTimer;

namespace drishti {

struct DiscoveredDevice {
    QString deviceId;
    QString name;
    QString platform = QStringLiteral("linux");
    QString version = QStringLiteral("0.1.0");
    int directPort = 0;
    QHostAddress address = QHostAddress(QHostAddress::LocalHost);
    QDateTime lastSeenUtc;

    QString endpointText() const { return QStringLiteral("%1:%2").arg(address.toString()).arg(directPort); }
};

struct LanDiscoveryProtocol {
    static constexpr int kDefaultUdpPort = 47825;
    static constexpr const char *kMagic = "DRISHTI_DISCOVERY_V1";
    static constexpr int kAnnounceIntervalMs = 2000;
    static constexpr int kDefaultMaxAgeMs = 12000;
};

/// Periodically announces this device over UDP multicast, broadcast and loopback.
class LanDiscoveryAnnouncer : public QObject {
    Q_OBJECT

public:
    LanDiscoveryAnnouncer(const QString &deviceId, const QString &name, int directPort,
                          const QString &version = QStringLiteral("0.1.0"),
                          const QString &platform = QStringLiteral("linux"),
                          int udpPort = LanDiscoveryProtocol::kDefaultUdpPort, QObject *parent = nullptr);

    bool isRunning() const { return m_running; }
    void start();
    void stop();

private:
    void announce();
    static QStringList broadcastTargets(int port);

    QString m_deviceId;
    QString m_name;
    int m_directPort;
    QString m_version;
    QString m_platform;
    int m_udpPort;
    QUdpSocket *m_socket = nullptr;
    QTimer *m_timer = nullptr;
    bool m_running = false;
};

/// Listens for LAN discovery announcements and tracks recently seen devices.
class LanDiscoveryListener : public QObject {
    Q_OBJECT

public:
    explicit LanDiscoveryListener(const QString &excludeDeviceId = QString(),
                                  int udpPort = LanDiscoveryProtocol::kDefaultUdpPort, QObject *parent = nullptr);

    bool isRunning() const { return m_running; }
    void start();
    void stop();
    QList<DiscoveredDevice> devices(int maxAgeMs = LanDiscoveryProtocol::kDefaultMaxAgeMs);

signals:
    void devicesChanged();

private slots:
    void onReadyRead();

private:
    void handleDatagram(const QByteArray &buffer, const QHostAddress &address);

    QString m_excludeDeviceId;
    int m_udpPort;
    QUdpSocket *m_socket = nullptr;
    bool m_running = false;
    QHash<QString, DiscoveredDevice> m_devices;
};

} // namespace drishti
