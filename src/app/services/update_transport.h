#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

class QFile;
class QNetworkAccessManager;
#include <QNetworkReply>

namespace drishti {

/// Async transport used by UpdateService. Tests inject a fake transport; production
/// uses QtUpdateTransport, which only talks HTTPS to the allow-listed GitHub hosts.
class UpdateTransport : public QObject {
    Q_OBJECT

public:
    explicit UpdateTransport(QObject *parent = nullptr);
    ~UpdateTransport() override = default;

    virtual void fetchJson(const QUrl &url) = 0;
    virtual void fetchText(const QUrl &url) = 0;
    virtual void download(const QUrl &url, const QString &destinationPath) = 0;
    virtual void cancel() = 0;

signals:
    void jsonFetched(bool ok, const QByteArray &body, const QString &error);
    void textFetched(bool ok, const QByteArray &body, const QString &error);
    void downloadProgress(qint64 received, qint64 totalBytes);
    void downloadCompleted(bool ok, const QString &error);
};

class QtUpdateTransport : public UpdateTransport {
    Q_OBJECT

public:
    explicit QtUpdateTransport(const QString &userAgent, QObject *parent = nullptr);
    ~QtUpdateTransport() override;

    void fetchJson(const QUrl &url) override;
    void fetchText(const QUrl &url) override;
    void download(const QUrl &url, const QString &destinationPath) override;
    void cancel() override;

private:
    enum class Mode { None, Json, Text, Download };

    void begin(Mode mode, const QUrl &url, const QString &destinationPath);
    void issueRequest();
    void handleReadyRead();
    void handleFinished();
    void failAndAbort(const QString &message);
    void clearState();

    static bool isApiUrlAllowed(const QUrl &url);
    static bool isRequestUrlAllowed(const QUrl &url, bool allowApi);

    QString m_userAgent;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;
    Mode m_mode = Mode::None;
    QUrl m_url;
    QString m_destinationPath;
    QFile *m_file = nullptr;
    QByteArray m_buffer;
    qint64 m_received = 0;
    qint64 m_totalBytes = -1;
    int m_redirects = 0;
    bool m_failed = false;
    QString m_failure;
};

} // namespace drishti
