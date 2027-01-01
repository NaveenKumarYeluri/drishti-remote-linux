#include "app/services/relay_control_client.h"

#include "core/protocol/rules.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

namespace drishti {

namespace {

constexpr int kControlTimeoutMs = 2000;

} // namespace

RelayControlClient::RelayControlClient(const QUrl &controlUrl, const QString &token, QObject *parent)
    : QObject(parent)
    , m_controlUrl(controlUrl)
    , m_token(token)
    , m_nam(new QNetworkAccessManager(this))
{
}

RelayControlClient::~RelayControlClient()
{
    cancel();
}

bool RelayControlClient::isLoopbackUrl(const QUrl &url)
{
    if (!url.isValid() || url.scheme().compare(QStringLiteral("http"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    if (!url.userInfo().isEmpty() || url.hasQuery() || !url.fragment().isEmpty()) {
        return false;
    }
    if (url.path() != QString::fromLatin1(RelayControl::kPath)) {
        return false;
    }
    const QString host = url.host().trimmed().toLower();
    return host == QStringLiteral("127.0.0.1") || host == QStringLiteral("localhost")
           || host == QStringLiteral("::1");
}

QString RelayControlClient::buildEndpointUrl(const QUrl &relayUrl)
{
    QUrl control = relayUrl;
    // The loopback lifecycle endpoint is always plain HTTP on the local process.
    control.setScheme(QStringLiteral("http"));
    const QString host = control.host().trimmed().toLower();
    if (host != QStringLiteral("127.0.0.1") && host != QStringLiteral("localhost")
        && host != QStringLiteral("::1")) {
        // The lifecycle endpoint is strictly local; never target another host with the token.
        control.setHost(QStringLiteral("127.0.0.1"));
    }
    if (control.port() <= 0) {
        control.setPort(47800);
    }
    control.setPath(QString::fromLatin1(RelayControl::kPath));
    control.setQuery(QString());
    control.setFragment(QString());
    control.setUserInfo(QString());
    return control.toString();
}

bool RelayControlClient::send(const QString &action)
{
    if (m_reply) {
        return false;
    }
    if (!isLoopbackUrl(m_controlUrl)) {
        emit finished(action, false, QStringLiteral("The local relay control URL must use loopback HTTP."));
        return false;
    }
    const QString trimmedAction = action.trimmed().toLower();
    if (trimmedAction.isEmpty() || trimmedAction.size() > 32) {
        emit finished(action, false, QStringLiteral("The relay control action is not valid."));
        return false;
    }

    QNetworkRequest request(m_controlUrl);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader(QByteArray(RelayControl::kTokenHeader), m_token.toUtf8());
    request.setRawHeader("User-Agent", "DrishtiRemote-LocalRelay");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);

    QJsonObject body;
    body[QStringLiteral("action")] = trimmedAction;
    QNetworkReply *reply = m_nam->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_reply = reply;

    QTimer::singleShot(kControlTimeoutMs, reply, [reply]() {
        if (reply && reply->isRunning()) {
            reply->setProperty("drishtiTimeout", true);
            reply->abort();
        }
    });

    connect(reply, &QNetworkReply::finished, this, [this, reply, trimmedAction]() {
        const bool timedOut = reply->property("drishtiTimeout").toBool();
        const QVariant statusValue = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        const int status = statusValue.isValid() ? statusValue.toInt() : 0;
        const QByteArray responseBody = reply->readAll();
        const QNetworkReply::NetworkError networkError = reply->error();
        const QString networkErrorText = reply->errorString();
        if (m_reply == reply) {
            m_reply = nullptr;
        }
        reply->deleteLater();

        bool ok = false;
        QString message;
        if (timedOut) {
            message = QStringLiteral("The local relay server did not respond in time.");
        } else if (status == 200) {
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(responseBody, &parseError);
            if (parseError.error == QJsonParseError::NoError && document.isObject()) {
                ok = true;
            } else {
                message = QStringLiteral("The local relay server returned an unexpected response.");
            }
        } else if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            message = QStringLiteral("The local relay server returned an unexpected redirect.");
        } else if (status == 401) {
            message = QStringLiteral("The local relay server rejected the control token.");
        } else if (status == 403) {
            message = QStringLiteral("The local relay server refused the control request.");
        } else if (status == 0 && networkError != QNetworkReply::NoError) {
            message = QStringLiteral("Could not reach the local relay server: %1").arg(networkErrorText);
        } else {
            message = QStringLiteral("The local relay server returned HTTP %1.").arg(status);
        }
        emit finished(trimmedAction, ok, message);
    });
    return true;
}

void RelayControlClient::cancel()
{
    if (m_reply) {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

} // namespace drishti
