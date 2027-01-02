#include "core/net/endpoint_parser.h"

#include <QHostAddress>
#include <algorithm>
#include <QNetworkInterface>
#include <QStringList>

namespace drishti {

namespace {

bool isIPv4LinkLocal(const QHostAddress &address)
{
    bool ok = false;
    const quint32 ip = address.toIPv4Address(&ok);
    return ok && ((ip >> 16) & 0xFFFFu) == 0xA9FEu; // 169.254.0.0/16
}

bool isPrivateIPv4(quint32 ip)
{
    const quint8 a = static_cast<quint8>((ip >> 24) & 0xFF);
    const quint8 b = static_cast<quint8>((ip >> 16) & 0xFF);
    return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168);
}

bool isUniqueLocalIPv6(const QHostAddress &address)
{
    if (address.protocol() != QAbstractSocket::IPv6Protocol) {
        return false;
    }
    const Q_IPV6ADDR bytes = address.toIPv6Address();
    return (static_cast<quint8>(bytes[0]) & 0xFEu) == 0xFCu; // fc00::/7
}

bool mapIPv4MappedIPv6(const QHostAddress &address, QHostAddress &mapped)
{
    if (address.protocol() != QAbstractSocket::IPv6Protocol) {
        return false;
    }
    const Q_IPV6ADDR bytes = address.toIPv6Address();
    for (int i = 0; i < 10; ++i) {
        if (static_cast<quint8>(bytes[i]) != 0) {
            return false;
        }
    }
    if (static_cast<quint8>(bytes[10]) != 0xFF || static_cast<quint8>(bytes[11]) != 0xFF) {
        return false;
    }
    const quint32 ipv4 = (static_cast<quint32>(static_cast<quint8>(bytes[12])) << 24)
        | (static_cast<quint32>(static_cast<quint8>(bytes[13])) << 16)
        | (static_cast<quint32>(static_cast<quint8>(bytes[14])) << 8)
        | static_cast<quint32>(static_cast<quint8>(bytes[15]));
    mapped = QHostAddress(ipv4);
    return true;
}

} // namespace

bool EndpointParser::tryParseDirectAddress(const QString &input, int defaultPort, QString &host, int &port)
{
    host.clear();
    port = defaultPort;
    QString value = input.trimmed();
    if (value.isEmpty()) {
        return false;
    }

    const int schemeIndex = value.indexOf(QStringLiteral("://"));
    if (schemeIndex >= 0) {
        const QString scheme = value.left(schemeIndex).toLower();
        if (scheme != QStringLiteral("tcp") && scheme != QStringLiteral("drishti")
            && scheme != QStringLiteral("drishti-direct")) {
            return false;
        }
        value = value.mid(schemeIndex + 3);
    }
    if (value.isEmpty()) {
        return false;
    }
    for (const QChar ch : value) {
        if (ch.isSpace()) {
            return false;
        }
    }

    QString hostPart;
    QString portPart;
    bool hasExplicitPort = false;
    if (value.startsWith(QLatin1Char('['))) {
        const int close = value.indexOf(QLatin1Char(']'));
        if (close < 2) {
            return false;
        }
        hostPart = value.mid(1, close - 1);
        const QString rest = value.mid(close + 1);
        if (!rest.isEmpty()) {
            if (!rest.startsWith(QLatin1Char(':'))) {
                return false;
            }
            hasExplicitPort = true;
            portPart = rest.mid(1);
        }
    } else {
        const int firstColon = value.indexOf(QLatin1Char(':'));
        const int lastColon = value.lastIndexOf(QLatin1Char(':'));
        if (firstColon >= 0 && firstColon == lastColon) {
            hostPart = value.left(firstColon);
            hasExplicitPort = true;
            portPart = value.mid(firstColon + 1);
        } else {
            // Bare IPv6 address with multiple colons uses the default port.
            hostPart = value;
        }
    }

    if (hostPart.isEmpty() || hostPart.size() > 253) {
        return false;
    }
    if (hasExplicitPort) {
        bool ok = false;
        const int parsed = portPart.toInt(&ok);
        if (!ok || parsed < 1 || parsed > 65535) {
            return false;
        }
        port = parsed;
    }
    host = hostPart;
    return true;
}

bool EndpointParser::tryNormalizeRelayUrl(const QString &input, QUrl &url)
{
    url = QUrl();
    const QString trimmed = input.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    QString value = trimmed;
    if (!value.contains(QStringLiteral("://"))) {
        value.prepend(QStringLiteral("ws://"));
    }
    QUrl parsed(value, QUrl::StrictMode);
    if (!parsed.isValid() || parsed.host().isEmpty()) {
        return false;
    }
    const QString scheme = parsed.scheme().toLower();
    if (scheme == QStringLiteral("http")) {
        parsed.setScheme(QStringLiteral("ws"));
    } else if (scheme == QStringLiteral("https")) {
        parsed.setScheme(QStringLiteral("wss"));
    } else if (scheme != QStringLiteral("ws") && scheme != QStringLiteral("wss")) {
        return false;
    }
    parsed.setQuery(QString());
    parsed.setFragment(QString());
    QString path = parsed.path();
    while (path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    parsed.setPath(path);
    url = parsed;
    return true;
}

QStringList EndpointParser::localIPv4Addresses()
{
    QStringList results;
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &nic : interfaces) {
        const auto flags = nic.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        const auto entries = nic.addressEntries();
        for (const QNetworkAddressEntry &entry : entries) {
            const QHostAddress address = entry.ip();
            if (address.protocol() != QAbstractSocket::IPv4Protocol || address.isLoopback()
                || address == QHostAddress::AnyIPv4 || isIPv4LinkLocal(address)) {
                continue;
            }
            const QString text = address.toString();
            if (!results.contains(text)) {
                results.append(text);
            }
        }
    }
    return results;
}

QStringList EndpointParser::localIPv6Addresses()
{
    QStringList results;
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &nic : interfaces) {
        const auto flags = nic.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        const auto entries = nic.addressEntries();
        for (const QNetworkAddressEntry &entry : entries) {
            const QHostAddress address = entry.ip();
            if (address.protocol() != QAbstractSocket::IPv6Protocol || address.isLoopback()
                || address == QHostAddress::AnyIPv6 || address.isMulticast() || address.isLinkLocal()
                || address.isSiteLocal()) {
                continue;
            }
            QHostAddress mapped;
            if (mapIPv4MappedIPv6(address, mapped)) {
                continue;
            }
            const QString text = address.toString();
            if (!results.contains(text)) {
                results.append(text);
            }
        }
    }
    return results;
}

QStringList EndpointParser::formatDirectEndpoints(const QStringList &addresses, int port)
{
    if (port < 1 || port > 65535) {
        return {};
    }
    QStringList seen;
    QList<QPair<int, QString>> results;
    for (const QString &raw : addresses) {
        const QString trimmed = raw.trimmed();
        QHostAddress address;
        if (trimmed.isEmpty() || !address.setAddress(trimmed)) {
            continue;
        }
        QHostAddress mapped;
        if (mapIPv4MappedIPv6(address, mapped)) {
            address = mapped;
        }
        int priority = 0;
        QString endpoint;
        if (address.protocol() == QAbstractSocket::IPv4Protocol) {
            if (address.isLoopback() || address == QHostAddress::AnyIPv4 || isIPv4LinkLocal(address)) {
                continue;
            }
            bool ok = false;
            const quint32 ip = address.toIPv4Address(&ok);
            priority = ok && isPrivateIPv4(ip) ? 0 : 1;
            endpoint = QStringLiteral("%1:%2").arg(address.toString()).arg(port);
        } else if (address.protocol() == QAbstractSocket::IPv6Protocol) {
            if (address.isLoopback() || address == QHostAddress::AnyIPv6 || address.isMulticast()
                || address.isLinkLocal() || address.isSiteLocal()) {
                continue;
            }
            priority = isUniqueLocalIPv6(address) ? 2 : 3;
            endpoint = QStringLiteral("[%1]:%2").arg(address.toString()).arg(port);
        } else {
            continue;
        }
        if (seen.contains(endpoint)) {
            continue;
        }
        seen.append(endpoint);
        results.append({priority, endpoint});
    }
    std::stable_sort(results.begin(), results.end(),
                     [](const auto &a, const auto &b) { return a.first < b.first; });
    QStringList ordered;
    ordered.reserve(results.size());
    for (const auto &item : results) {
        ordered.append(item.second);
    }
    return ordered;
}

} // namespace drishti
