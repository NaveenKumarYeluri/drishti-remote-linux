#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
#include <QNetworkReply>

namespace drishti {

/// Sends one loopback-only lifecycle command (pause, resume, shutdown) to a local relay.
/// The control token is never sent to non-loopback addresses.
class RelayControlClient : public QObject {
    Q_OBJECT

public:
    RelayControlClient(const QUrl &controlUrl, const QString &token, QObject *parent = nullptr);
    ~RelayControlClient() override;

    static bool isLoopbackUrl(const QUrl &url);
    static QString buildEndpointUrl(const QUrl &relayUrl);

    bool isBusy() const { return m_reply != nullptr; }
    bool send(const QString &action);
    void cancel();

signals:
    void finished(const QString &action, bool ok, const QString &message);

private:
    QUrl m_controlUrl;
    QString m_token;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;
};

} // namespace drishti
