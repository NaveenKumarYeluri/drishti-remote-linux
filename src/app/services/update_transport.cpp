#include "app/services/update_transport.h"

#include "app/services/update_manifest.h"
#include "app/services/update_stager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

namespace drishti {

namespace {

constexpr int kMaxRedirects = 5;
constexpr qint64 kMaxMetadataBytes = 2 * 1024 * 1024;

} // namespace

UpdateTransport::UpdateTransport(QObject *parent)
    : QObject(parent)
{
}

QtUpdateTransport::QtUpdateTransport(const QString &userAgent, QObject *parent)
    : UpdateTransport(parent)
    , m_userAgent(userAgent)
    , m_nam(new QNetworkAccessManager(this))
{
}

QtUpdateTransport::~QtUpdateTransport()
{
    cancel();
}

bool QtUpdateTransport::isApiUrlAllowed(const QUrl &url)
{
    if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0
        || url.host().compare(QStringLiteral("api.github.com"), Qt::CaseInsensitive) != 0
        || !url.userInfo().isEmpty() || (url.port() > 0 && url.port() != 443)) {
        return false;
    }
    if (url.path() != QStringLiteral("/repos/NaveenKumarYeluri/drishti-remote-linux/releases")) {
        return false;
    }
    return url.query().isEmpty() || url.query() == QStringLiteral("per_page=20");
}

bool QtUpdateTransport::isRequestUrlAllowed(const QUrl &url, bool allowApi)
{
    if (allowApi && isApiUrlAllowed(url)) {
        return true;
    }
    return UpdateManifest::isAllowedReleaseUrl(url);
}

void QtUpdateTransport::fetchJson(const QUrl &url)
{
    begin(Mode::Json, url, QString());
}

void QtUpdateTransport::fetchText(const QUrl &url)
{
    begin(Mode::Text, url, QString());
}

void QtUpdateTransport::download(const QUrl &url, const QString &destinationPath)
{
    begin(Mode::Download, url, destinationPath);
}

void QtUpdateTransport::begin(Mode mode, const QUrl &url, const QString &destinationPath)
{
    cancel();
    m_mode = mode;
    m_url = url;
    m_destinationPath = destinationPath;
    m_buffer.clear();
    m_received = 0;
    m_totalBytes = -1;
    m_redirects = 0;
    m_failed = false;
    m_failure.clear();

    if (!isRequestUrlAllowed(url, mode == Mode::Json)) {
        m_mode = Mode::None;
        if (mode == Mode::Json) {
            emit jsonFetched(false, QByteArray(), QStringLiteral("The update request was blocked because the URL is not trusted."));
        } else if (mode == Mode::Text) {
            emit textFetched(false, QByteArray(), QStringLiteral("The update request was blocked because the URL is not trusted."));
        } else if (mode == Mode::Download) {
            emit downloadCompleted(false, QStringLiteral("The update request was blocked because the URL is not trusted."));
        }
        return;
    }
    if (mode == Mode::Download) {
        const QFileInfo destinationInfo(destinationPath);
        if (destinationPath.trimmed().isEmpty() || destinationInfo.isSymLink()) {
            m_mode = Mode::None;
            emit downloadCompleted(false, QStringLiteral("The update download path is not valid."));
            return;
        }
        if (!QDir().mkpath(destinationInfo.absolutePath())) {
            m_mode = Mode::None;
            emit downloadCompleted(false, QStringLiteral("Could not create the update staging folder."));
            return;
        }
        QFile::remove(destinationPath);
        m_file = new QFile(destinationPath, this);
    }
    issueRequest();
}

void QtUpdateTransport::issueRequest()
{
    QNetworkRequest request(m_url);
    request.setRawHeader("User-Agent", m_userAgent.toUtf8());
    request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    if (m_mode == Mode::Json) {
        request.setRawHeader("Accept", "application/vnd.github+json");
    } else if (m_mode == Mode::Text) {
        request.setRawHeader("Accept", "text/plain, */*");
    } else {
        request.setRawHeader("Accept", "application/octet-stream");
    }
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(30000);

    QNetworkReply *reply = m_nam->get(request);
    m_reply = reply;
    connect(reply, &QNetworkReply::readyRead, this, &QtUpdateTransport::handleReadyRead);
    connect(reply, &QNetworkReply::finished, this, &QtUpdateTransport::handleFinished);
}

void QtUpdateTransport::handleReadyRead()
{
    QNetworkReply *reply = m_reply;
    if (!reply || m_failed) {
        if (reply) {
            (void)reply->readAll();
        }
        return;
    }
    const QVariant statusValue = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
    const int status = statusValue.isValid() ? statusValue.toInt() : 0;
    if (status != 200) {
        (void)reply->readAll();
        return;
    }
    const QByteArray chunk = reply->readAll();
    if (chunk.isEmpty()) {
        return;
    }
    if (m_mode == Mode::Download) {
        if (!m_file) {
            failAndAbort(QStringLiteral("The update download could not be written."));
            return;
        }
        if (!m_file->isOpen()) {
            QFile::remove(m_destinationPath);
            if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                failAndAbort(QStringLiteral("Could not open the update download for writing."));
                return;
            }
        }
        if (m_received + chunk.size() > UpdateStager::kMaxDownloadBytes) {
            failAndAbort(QStringLiteral("The update download is too large."));
            return;
        }
        if (m_file->write(chunk) != chunk.size()) {
            failAndAbort(QStringLiteral("Could not write the downloaded update."));
            return;
        }
        m_received += chunk.size();
        emit downloadProgress(m_received, m_totalBytes);
        return;
    }
    if (m_received + chunk.size() > kMaxMetadataBytes) {
        failAndAbort(QStringLiteral("The update server response is too large."));
        return;
    }
    m_buffer.append(chunk);
    m_received += chunk.size();
}

void QtUpdateTransport::failAndAbort(const QString &message)
{
    if (!m_failed) {
        m_failed = true;
        m_failure = message;
    }
    if (m_reply && m_reply->isRunning()) {
        m_reply->abort();
    } else if (m_reply) {
        // Already finished; handleFinished will see m_failed.
    }
}

void QtUpdateTransport::handleFinished()
{
    QNetworkReply *reply = m_reply;
    if (!reply) {
        return;
    }
    m_reply = nullptr;

    const QVariant statusValue = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
    const int status = statusValue.isValid() ? statusValue.toInt() : 0;
    const QVariant contentLengthValue = reply->header(QNetworkRequest::ContentLengthHeader);
    if (contentLengthValue.isValid() && m_totalBytes < 0) {
        m_totalBytes = contentLengthValue.toLongLong();
    }

    if (!m_failed && status == 200 && reply->bytesAvailable() > 0) {
        const QByteArray rest = reply->readAll();
        if (!rest.isEmpty()) {
            if (m_mode == Mode::Download) {
                if (!m_file) {
                    failAndAbort(QStringLiteral("The update download could not be written."));
                } else {
                    if (!m_file->isOpen()) {
                        QFile::remove(m_destinationPath);
                        if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                            failAndAbort(QStringLiteral("Could not open the update download for writing."));
                        }
                    }
                    if (!m_failed) {
                        if (m_received + rest.size() > UpdateStager::kMaxDownloadBytes) {
                            failAndAbort(QStringLiteral("The update download is too large."));
                        } else if (m_file->write(rest) != rest.size()) {
                            failAndAbort(QStringLiteral("Could not write the downloaded update."));
                        } else {
                            m_received += rest.size();
                            emit downloadProgress(m_received, m_totalBytes);
                        }
                    }
                }
            } else if (m_received + rest.size() > kMaxMetadataBytes) {
                failAndAbort(QStringLiteral("The update server response is too large."));
            } else {
                m_buffer.append(rest);
                m_received += rest.size();
            }
        }
    }

    if (m_failed) {
        const QString error = m_failure;
        const Mode mode = m_mode;
        reply->deleteLater();
        clearState();
        if (mode == Mode::Json) {
            emit jsonFetched(false, QByteArray(), error);
        } else if (mode == Mode::Text) {
            emit textFetched(false, QByteArray(), error);
        } else if (mode == Mode::Download) {
            emit downloadCompleted(false, error);
        }
        return;
    }

    if (status >= 300 && status <= 399) {
        QUrl location = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (location.isEmpty()) {
            location = QUrl(QString::fromLatin1(reply->rawHeader("Location")));
        }
        const QUrl target = m_url.resolved(location);
        reply->deleteLater();
        if (location.isEmpty() || !isRequestUrlAllowed(target, m_mode == Mode::Json)) {
            const Mode mode = m_mode;
            clearState();
            if (mode == Mode::Json) {
                emit jsonFetched(false, QByteArray(),
                                 QStringLiteral("The update server redirected to an untrusted location."));
            } else if (mode == Mode::Text) {
                emit textFetched(false, QByteArray(),
                                 QStringLiteral("The update server redirected to an untrusted location."));
            } else if (mode == Mode::Download) {
                emit downloadCompleted(false,
                                       QStringLiteral("The update server redirected to an untrusted location."));
            }
            return;
        }
        if (++m_redirects > kMaxRedirects) {
            const Mode mode = m_mode;
            clearState();
            if (mode == Mode::Json) {
                emit jsonFetched(false, QByteArray(), QStringLiteral("The update server redirected too many times."));
            } else if (mode == Mode::Text) {
                emit textFetched(false, QByteArray(), QStringLiteral("The update server redirected too many times."));
            } else if (mode == Mode::Download) {
                emit downloadCompleted(false, QStringLiteral("The update server redirected too many times."));
            }
            return;
        }
        m_url = target;
        m_received = 0;
        m_totalBytes = -1;
        m_buffer.clear();
        issueRequest();
        return;
    }

    const QNetworkReply::NetworkError networkError = reply->error();
    const QString networkErrorText = reply->errorString();
    reply->deleteLater();

    QString error;
    if (status != 200) {
        if (status == 0 && networkError != QNetworkReply::NoError) {
            error = QStringLiteral("The update request failed: %1").arg(networkErrorText);
        } else if (status > 0) {
            error = QStringLiteral("The update server returned HTTP %1.").arg(status);
        } else {
            error = QStringLiteral("The update request failed.");
        }
    } else if (networkError != QNetworkReply::NoError) {
        error = QStringLiteral("The update request failed: %1").arg(networkErrorText);
    }

    if (error.isEmpty() && m_mode == Mode::Download) {
        if (!m_file) {
            error = QStringLiteral("The update download could not be written.");
        } else {
            if (!m_file->isOpen()) {
                QFile::remove(m_destinationPath);
                if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    error = QStringLiteral("Could not open the update download for writing.");
                }
            }
            if (error.isEmpty()) {
                m_file->flush();
                const bool closeOk = m_file->flush() && m_file->error() == QFileDevice::NoError;
                m_file->close();
                if (!closeOk) {
                    error = QStringLiteral("Could not write the downloaded update.");
                }
            }
        }
    }

    const Mode mode = m_mode;
    const QByteArray body = m_buffer;
    clearState();
    if (mode == Mode::Json) {
        emit jsonFetched(error.isEmpty(), body, error);
    } else if (mode == Mode::Text) {
        emit textFetched(error.isEmpty(), body, error);
    } else if (mode == Mode::Download) {
        emit downloadCompleted(error.isEmpty(), error);
    }
}

void QtUpdateTransport::clearState()
{
    if (m_file) {
        if (m_file->isOpen()) {
            m_file->close();
        }
        m_file->deleteLater();
        m_file = nullptr;
    }
    m_mode = Mode::None;
    m_reply = nullptr;
    m_buffer.clear();
    m_received = 0;
    m_totalBytes = -1;
    m_redirects = 0;
    m_failed = false;
    m_failure.clear();
    m_url = QUrl();
    m_destinationPath.clear();
}

void QtUpdateTransport::cancel()
{
    if (m_reply) {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    clearState();
}

} // namespace drishti
