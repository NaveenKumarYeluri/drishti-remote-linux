#pragma once

#include <QString>
#include <QStringList>
#include <QUrl>

namespace drishti {

/// Parsing and formatting helpers for user-entered direct addresses and relay URLs.
class EndpointParser {
public:
    /// Parses "host", "host:port", "[ipv6]:port", "tcp://host:port" or "drishti://host:port".
    static bool tryParseDirectAddress(const QString &input, int defaultPort, QString &host, int &port);
    /// Normalizes ws://, wss://, http:// (-> ws://) and https:// (-> wss://). Missing scheme defaults to ws://.
    static bool tryNormalizeRelayUrl(const QString &input, QUrl &url);
    /// Local IPv4 addresses other LAN devices can use to reach this PC (loopback/link-local excluded).
    static QStringList localIPv4Addresses();
    /// Local IPv6 global-unicast and unique-local addresses reachable by other devices.
    static QStringList localIPv6Addresses();
    /// Formats addresses as "ip:port" or "[ipv6]:port"; private IPv4 first, then public IPv4,
    /// unique-local IPv6, and global IPv6. Invalid, loopback, and link-local entries are dropped.
    static QStringList formatDirectEndpoints(const QStringList &addresses, int port);
};

} // namespace drishti
