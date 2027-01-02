#include "core/transport/proxy_rules.h"

#include <QUrl>

namespace drishti {

bool normalizeProxyUrl(const QString &input, QString *normalized)
{
    if (normalized) {
        normalized->clear();
    }
    const QString trimmed = input.trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }
    if (trimmed.size() > kMaxProxyUrlLength) {
        return false;
    }
    for (const QChar ch : trimmed) {
        if (ch.unicode() <= 0x20 || ch.unicode() == 0x7f) {
            return false;
        }
    }

    QString value = trimmed;
    if (!value.contains(QStringLiteral("://"))) {
        value.prepend(QStringLiteral("http://"));
    }
    const QUrl url(value, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty()) {
        return false;
    }
    const QString scheme = url.scheme().toLower();
    if (scheme != QStringLiteral("http") && scheme != QStringLiteral("https")) {
        return false;
    }
    if (!url.userInfo().isEmpty()) {
        return false;
    }
    const QString path = url.path();
    if (!path.isEmpty() && path != QStringLiteral("/")) {
        return false;
    }
    if (url.hasQuery() || url.hasFragment()) {
        return false;
    }
    const int port = url.port(-1);
    if (port != -1 && (port < 1 || port > 65535)) {
        return false;
    }

    QString host = url.host();
    if (host.contains(QLatin1Char(':')) && !host.startsWith(QLatin1Char('['))) {
        host = QStringLiteral("[%1]").arg(host);
    }
    QString result = scheme + QStringLiteral("://") + host;
    if (port > 0) {
        result += QStringLiteral(":") + QString::number(port);
    }
    if (normalized) {
        *normalized = result;
    }
    return true;
}

QNetworkProxy createRelayProxy(const QString &proxyUrl)
{
    QString normalized;
    if (!normalizeProxyUrl(proxyUrl, &normalized) || normalized.isEmpty()) {
        return QNetworkProxy(QNetworkProxy::NoProxy);
    }
    const QUrl url(normalized, QUrl::StrictMode);
    const int defaultPort = url.scheme() == QStringLiteral("https") ? 443 : 80;
    const int port = url.port(defaultPort);
    if (port < 1 || port > 65535) {
        return QNetworkProxy(QNetworkProxy::NoProxy);
    }
    QString host = url.host();
    if (host.startsWith(QLatin1Char('[')) && host.endsWith(QLatin1Char(']'))) {
        host = host.mid(1, host.size() - 2);
    }
    return QNetworkProxy(QNetworkProxy::HttpProxy, host, static_cast<quint16>(port));
}

} // namespace drishti
