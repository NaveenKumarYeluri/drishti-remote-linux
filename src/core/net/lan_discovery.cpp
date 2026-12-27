#include "core/net/lan_discovery.h"

#include <QHostAddress>
#include <algorithm>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QTimer>
#include <QUdpSocket>

namespace drishti {

namespace {

const QHostAddress kMulticastGroup(QStringLiteral("239.255.47.82"));

bool bindShared(QUdpSocket &socket, int port)
{
    return socket.bind(QHostAddress::AnyIPv4, static_cast<quint16>(port),
                       QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
}

} // namespace

// ---- LanDiscoveryAnnouncer ----

LanDiscoveryAnnouncer::LanDiscoveryAnnouncer(const QString &deviceId, const QString &name, int directPort,
                                             const QString &version, const QString &platform, int udpPort,
                                             QObject *parent)
    : QObject(parent)
    , m_deviceId(deviceId.trimmed())
    , m_name(name.trimmed().isEmpty() ? QStringLiteral("Linux PC") : name.trimmed())
    , m_directPort(directPort)
    , m_version(version)
    , m_platform(platform)
    , m_udpPort(udpPort)
{
}

void LanDiscoveryAnnouncer::start()
{
    if (m_running) {
        return;
    }
    m_socket = new QUdpSocket(this);
    if (!bindShared(*m_socket, m_udpPort)) {
        delete m_socket;
        m_socket = nullptr;
        return;
    }
    m_socket->setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);
    m_socket->joinMulticastGroup(kMulticastGroup);
    m_timer = new QTimer(this);
    m_timer->setInterval(LanDiscoveryProtocol::kAnnounceIntervalMs);
    connect(m_timer, &QTimer::timeout, this, &LanDiscoveryAnnouncer::announce);
    m_running = true;
    announce();
    m_timer->start();
}

void LanDiscoveryAnnouncer::stop()
{
    if (!m_running) {
        return;
    }
    m_running = false;
    if (m_timer) {
        m_timer->stop();
        m_timer->deleteLater();
        m_timer = nullptr;
    }
    if (m_socket) {
        m_socket->close();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
}

QStringList LanDiscoveryAnnouncer::broadcastTargets(int port)
{
    QStringList targets;
    targets.append(QStringLiteral("%1:%2").arg(kMulticastGroup.toString()).arg(port));
    targets.append(QStringLiteral("255.255.255.255:%1").arg(port));
    targets.append(QStringLiteral("127.0.0.1:%1").arg(port));
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &nic : interfaces) {
        const auto flags = nic.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : nic.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol) {
                continue;
            }
            const QHostAddress broadcast = entry.broadcast();
            if (!broadcast.isNull() && broadcast != QHostAddress::AnyIPv4) {
                const QString target = QStringLiteral("%1:%2").arg(broadcast.toString()).arg(port);
                if (!targets.contains(target)) {
                    targets.append(target);
                }
            }
        }
    }
    return targets;
}

void LanDiscoveryAnnouncer::announce()
{
    if (!m_socket || m_deviceId.isEmpty()) {
        return;
    }
    QJsonObject packet;
    packet[QStringLiteral("magic")] = QString::fromLatin1(LanDiscoveryProtocol::kMagic);
    packet[QStringLiteral("deviceId")] = m_deviceId;
    packet[QStringLiteral("name")] = m_name;
    packet[QStringLiteral("platform")] = m_platform;
    packet[QStringLiteral("version")] = m_version;
    packet[QStringLiteral("directPort")] = m_directPort;
    const QByteArray payload = QJsonDocument(packet).toJson(QJsonDocument::Compact);

    const QStringList targets = broadcastTargets(m_udpPort);
    for (const QString &target : targets) {
        const int colon = target.lastIndexOf(QLatin1Char(':'));
        const QHostAddress address(target.left(colon));
        const quint16 port = static_cast<quint16>(target.mid(colon + 1).toUInt());
        m_socket->writeDatagram(payload, address, port);
    }
}

// ---- LanDiscoveryListener ----

LanDiscoveryListener::LanDiscoveryListener(const QString &excludeDeviceId, int udpPort, QObject *parent)
    : QObject(parent)
    , m_excludeDeviceId(excludeDeviceId.trimmed())
    , m_udpPort(udpPort)
{
}

void LanDiscoveryListener::start()
{
    if (m_running) {
        return;
    }
    m_socket = new QUdpSocket(this);
    if (!bindShared(*m_socket, m_udpPort)) {
        delete m_socket;
        m_socket = nullptr;
        return;
    }
    m_socket->setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);
    m_socket->joinMulticastGroup(kMulticastGroup);
    connect(m_socket, &QUdpSocket::readyRead, this, &LanDiscoveryListener::onReadyRead);
    m_running = true;
}

void LanDiscoveryListener::stop()
{
    if (!m_running) {
        return;
    }
    m_running = false;
    if (m_socket) {
        m_socket->close();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
}

void LanDiscoveryListener::onReadyRead()
{
    while (m_socket && m_socket->hasPendingDatagrams()) {
        QByteArray buffer;
        buffer.resize(static_cast<qsizetype>(m_socket->pendingDatagramSize()));
        QHostAddress sender;
        quint16 senderPort = 0;
        const qint64 read = m_socket->readDatagram(buffer.data(), buffer.size(), &sender, &senderPort);
        if (read <= 0) {
            continue;
        }
        buffer.truncate(static_cast<qsizetype>(read));
        handleDatagram(buffer, sender);
    }
}

void LanDiscoveryListener::handleDatagram(const QByteArray &buffer, const QHostAddress &address)
{
    if (buffer.isEmpty() || buffer.size() > 4096) {
        return;
    }
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(buffer, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return;
    }
    const QJsonObject packet = doc.object();
    if (packet.value(QStringLiteral("magic")).toString() != QLatin1String(LanDiscoveryProtocol::kMagic)) {
        return;
    }

    QString deviceId = packet.value(QStringLiteral("deviceId")).toString().trimmed();
    const int directPort = packet.value(QStringLiteral("directPort")).toInt();
    if (deviceId.size() < 3 || deviceId.size() > 32 || directPort < 1 || directPort > 65535) {
        return;
    }
    if (!m_excludeDeviceId.isEmpty() && deviceId == m_excludeDeviceId) {
        return;
    }

    QString name = packet.value(QStringLiteral("name")).toString().trimmed();
    if (name.isEmpty()) {
        name = QStringLiteral("Linux PC");
    }
    if (name.size() > 64) {
        name = name.left(64);
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    DiscoveredDevice device;
    device.deviceId = deviceId;
    device.name = name;
    device.platform = packet.value(QStringLiteral("platform")).toString().trimmed();
    if (device.platform.isEmpty()) {
        device.platform = QStringLiteral("linux");
    }
    device.version = packet.value(QStringLiteral("version")).toString().trimmed();
    if (device.version.isEmpty()) {
        device.version = QStringLiteral("0.1.0");
    }
    device.directPort = directPort;
    device.address = address;
    device.lastSeenUtc = now;

    auto existing = m_devices.constFind(deviceId);
    if (existing != m_devices.constEnd() && address.isLoopback() && !existing->address.isLoopback()
        && existing->lastSeenUtc > now.addSecs(-4)) {
        DiscoveredDevice kept = *existing;
        kept.lastSeenUtc = now;
        m_devices.insert(deviceId, kept);
    } else {
        m_devices.insert(deviceId, device);
    }
    emit devicesChanged();
}

QList<DiscoveredDevice> LanDiscoveryListener::devices(int maxAgeMs)
{
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addMSecs(-maxAgeMs);
    for (auto it = m_devices.begin(); it != m_devices.end();) {
        if (it.value().lastSeenUtc < cutoff) {
            it = m_devices.erase(it);
        } else {
            ++it;
        }
    }
    QList<DiscoveredDevice> result = m_devices.values();
    std::sort(result.begin(), result.end(), [](const DiscoveredDevice &a, const DiscoveredDevice &b) {
        if (a.lastSeenUtc != b.lastSeenUtc) {
            return a.lastSeenUtc > b.lastSeenUtc;
        }
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return result;
}

} // namespace drishti
