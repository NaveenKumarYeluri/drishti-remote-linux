#pragma once

#include "app/services/update_manifest.h"

#include <QDateTime>
#include <QObject>
#include <QString>

namespace drishti {

class UpdateTransport;

/// Checks GitHub releases, streams/validates/stages updates, and launches the detached installer.
class UpdateService : public QObject {
    Q_OBJECT

public:
    enum class Phase {
        Idle,
        Checking,
        UpToDate,
        UpdateAvailable,
        Downloading,
        ReadyToInstall,
        Installing,
        Error
    };
    Q_ENUM(Phase)

    explicit UpdateService(QObject *parent = nullptr);
    UpdateService(UpdateTransport *transport, const QString &currentVersion,
                  const QString &updatesDirectory, const QString &appDirectory,
                  bool appImageRuntime = false, QObject *parent = nullptr);
    ~UpdateService() override;

    Phase phase() const { return m_phase; }
    const UpdateRelease &release() const { return m_release; }
    bool hasUpdate() const { return m_release.valid; }
    QString statusText() const { return m_statusText; }
    QString errorMessage() const { return m_error; }
    QString currentVersion() const { return m_currentVersion; }
    QString updatesDirectory() const { return m_updatesDirectory; }
    QString appDirectory() const { return m_appDirectory; }
    QString userAgent() const;
    qint64 downloadReceived() const { return m_received; }
    qint64 downloadTotal() const { return m_totalBytes; }
    int downloadPercent() const;
    bool isDownloadingOrInstalling() const;
    bool isStagedReady() const;
    bool isAppImage() const { return m_appImage; }

    bool checkForUpdates(bool includePrereleases);
    bool downloadUpdate();
    bool restartAndInstall(QString *errorMessage = nullptr);
    void cancel();

    static bool shouldAutoCheck(const QDateTime &lastCheckUtc, const QString &frequency,
                                int customDays, const QDateTime &nowUtc);
    static QString resolveApplicationDirectory(const QString &applicationDirectory);
    static bool isAppImageEnvironment(const QString &appImageEnv, const QString &applicationDirectory);

signals:
    void stateChanged();
    void checkFinished(bool updateAvailable);
    void downloadProgressChanged(qint64 received, qint64 totalBytes);
    void downloadFinished(bool ok);
    void errorOccurred(const QString &message);
    void installLaunched();

private:
    void initialize(UpdateTransport *transport, bool ownsTransport, const QString &currentVersion,
                    const QString &updatesDirectory, const QString &appDirectory, bool appImageRuntime);
    void onJsonFetched(bool ok, const QByteArray &body, const QString &error);
    void onTextFetched(bool ok, const QByteArray &body, const QString &error);
    void onDownloadProgress(qint64 received, qint64 totalBytes);
    void onDownloadCompleted(bool ok, const QString &error);
    void failDownload(const QString &message);
    QString readyToInstallStatus(const QString &versionText) const;
    void setState(Phase phase, const QString &status, const QString &error = QString());
    void cleanupVersionDirectory();

    UpdateTransport *m_transport = nullptr;
    bool m_ownsTransport = false;
    QString m_currentVersion;
    QString m_updatesDirectory;
    QString m_appDirectory;
    bool m_appImage = false;

    Phase m_phase = Phase::Idle;
    UpdateRelease m_release;
    QString m_statusText;
    QString m_error;
    bool m_includePrereleases = false;
    bool m_awaitingChecksum = false;
    bool m_downloadingArchive = false;
    QString m_expectedSha256;
    QString m_versionDirectory;
    qint64 m_received = 0;
    qint64 m_totalBytes = -1;
};

} // namespace drishti
