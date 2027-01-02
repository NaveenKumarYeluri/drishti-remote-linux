#pragma once

#include <QNetworkProxy>
#include <QString>

namespace drishti {

/// Validation and normalization for the optional HTTP proxy used by relay WebSocket
/// connections. Only unauthenticated HTTP/HTTPS proxies are supported; an empty value means a
/// direct connection.
inline constexpr int kMaxProxyUrlLength = 512;

/// Accepts an empty value (direct connection) or an http:// / https:// proxy URL with an optional
/// port. A bare host[:port] defaults to http://. Credentials, paths, queries, and fragments are
/// rejected. On success `normalized` receives the canonical URL (empty for direct connections).
bool normalizeProxyUrl(const QString &input, QString *normalized = nullptr);

/// Builds an HTTP CONNECT proxy for RelayClient. Returns a NoProxy for empty or invalid values so
/// callers keep their direct connection behavior.
QNetworkProxy createRelayProxy(const QString &proxyUrl);

} // namespace drishti
