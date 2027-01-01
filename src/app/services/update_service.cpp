#include "app/services/update_service.h"

#include "app/services/app_log.h"
#include "app/services/update_archive.h"
#include "app/services/update_stager.h"
#include "app/services/update_transport.h"
#include "core/storage/app_settings.h"
#include "platform/linux_paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace drishti {

UpdateService::UpdateService(QObject *parent)
    : QObject(parent)
{
    const QString version = QCoreApplication::applicationVersion().trimmed().isEmpty()
        ? QStringLiteral("0.0.0")
        : QCoreApplication::applicationVersion().trimmed();
    const QString applicationDir = QCoreApplication::applicationDirPath();
    const QString appDir = resolveApplicationDirectory(applicationDir);
    const bool appImage = isAppImageEnvironment(QString::fromLocal8Bit(qgetenv("APPIMAGE")), applicationDir);
    initialize(new QtUpdateTransport(QStringLiteral("DrishtiRemote-Linux/%1").arg(version), this),
               true, version, LinuxPaths::updatesDir(), appDir, appImage);
}

UpdateService::UpdateService(UpdateTransport *transport, const QString &currentVersion,
                             const QString &updatesDirectory, const QString &appDirectory,
                             bool appImageRuntime, QObject *parent)
    : QObject(parent)
{
    const bool owns = transport == nullptr;
    if (owns) {
        transport = new QtUpdateTransport(QStringLiteral("DrishtiRemote-Linux/%1").arg(currentVersion), this);
    }
    initialize(transport, owns, currentVersion, updatesDirectory, appDirectory, appImageRuntime);
}

void UpdateService::initialize(UpdateTransport *transport, bool ownsTransport,
                               const QString &currentVersion, const QString &updatesDirectory,
                               const QString &appDirectory, bool appImageRuntime)
{
    m_transport = transport;
    m_ownsTransport = ownsTransport;
    m_currentVersion = currentVersion.trimmed();
    m_updatesDirectory = QDir::cleanPath(QFileInfo(updatesDirectory).absoluteFilePath());
    m_appDirectory = QDir::cleanPath(QFileInfo(appDirectory).absoluteFilePath());
    m_appImage = appImageRuntime;
    connect(m_transport, &UpdateTransport::jsonFetched, this, &UpdateService::onJsonFetched);
    connect(m_transport, &UpdateTransport::textFetched, this, &UpdateService::onTextFetched);
    connect(m_transport, &UpdateTransport::downloadProgress, this, &UpdateService::onDownloadProgress);
    connect(m_transport, &UpdateTransport::downloadCompleted, this, &UpdateService::onDownloadCompleted);
}

UpdateService::~UpdateService()
{
    if (m_transport) {
        m_transport->cancel();
        if (m_ownsTransport) {
            delete m_transport;
        }
    }
}

QString UpdateService::userAgent() const
{
    return QStringLiteral("DrishtiRemote-Linux/%1").arg(m_currentVersion);
}

int UpdateService::downloadPercent() const
{
    if (m_totalBytes <= 0) {
        return m_received > 0 ? -1 : 0;
    }
    return static_cast<int>(qBound<qint64>(qint64(0), (m_received * 100) / m_totalBytes, qint64(100)));
}

bool UpdateService::isDownloadingOrInstalling() const
{
    return m_phase == Phase::Checking || m_phase == Phase::Downloading || m_phase == Phase::Installing;
}

bool UpdateService::isStagedReady() const
{
    if (!m_release.valid) {
        return false;
    }
    const QString dir = UpdateStager::versionDirectory(m_updatesDirectory, m_release.versionText());
    QString stagedVersion;
    return !dir.isEmpty() && UpdateStager::isStagedReady(dir, &stagedVersion)
           && stagedVersion == m_release.versionText();
}

void UpdateService::setState(Phase phase, const QString &status, const QString &error)
{
    m_phase = phase;
    m_statusText = status;
    m_error = error;
    emit stateChanged();
}

void UpdateService::cleanupVersionDirectory()
{
    if (!m_versionDirectory.isEmpty() && QDir(m_versionDirectory).exists()) {
        QDir(m_versionDirectory).removeRecursively();
    }
    m_expectedSha256.clear();
    m_awaitingChecksum = false;
    m_downloadingArchive = false;
    m_received = 0;
    m_totalBytes = -1;
}

bool UpdateService::checkForUpdates(bool includePrereleases)
{
    if (m_phase == Phase::Checking || m_phase == Phase::Downloading || m_phase == Phase::Installing) {
        return false;
    }
    m_includePrereleases = includePrereleases;
    m_release = UpdateRelease();
    m_error.clear();
    setState(Phase::Checking, QStringLiteral("Checking for updates..."));
    AppLog::info(QStringLiteral("update"), QStringLiteral("Checking for updates"));
    const QUrl apiUrl(QString::fromLatin1(UpdateManifest::kReleasesApiUrl));
    m_transport->fetchJson(apiUrl);
    return true;
}

void UpdateService::onJsonFetched(bool ok, const QByteArray &body, const QString &error)
{
    if (m_phase != Phase::Checking) {
        return;
    }
    if (!ok) {
        const QString message = error.isEmpty() ? QStringLiteral("Could not check for updates.") : error;
        setState(Phase::Error, message, message);
        AppLog::warn(QStringLiteral("update"), QStringLiteral("Update check failed"));
        emit errorOccurred(message);
        emit checkFinished(false);
        return;
    }
    const UpdateCheckResult result = UpdateManifest::selectLatest(body, m_currentVersion, m_includePrereleases);
    if (!result.ok) {
        const QString message = result.errorMessage.isEmpty()
            ? QStringLiteral("Could not check for updates.")
            : result.errorMessage;
        setState(Phase::Error, message, message);
        AppLog::warn(QStringLiteral("update"), QStringLiteral("Update check returned invalid data"));
        emit errorOccurred(message);
        emit checkFinished(false);
        return;
    }
    if (!result.updateAvailable) {
        m_release = UpdateRelease();
        setState(Phase::UpToDate, QStringLiteral("Drishti Remote is up to date."));
        emit checkFinished(false);
        return;
    }
    m_release = result.release;
    setState(Phase::UpdateAvailable,
             QStringLiteral("Version %1 is available.").arg(m_release.versionText()));
    AppLog::info(QStringLiteral("update"),
                 QStringLiteral("Update available: version %1").arg(m_release.versionText()));
    emit checkFinished(true);
}

bool UpdateService::downloadUpdate()
{
    if (m_phase == Phase::Checking || m_phase == Phase::Downloading || m_phase == Phase::Installing) {
        return false;
    }
    if (!m_release.valid) {
        const QString message = QStringLiteral("Check for updates first.");
        setState(m_phase == Phase::ReadyToInstall ? Phase::ReadyToInstall : Phase::Error, message, message);
        emit errorOccurred(message);
        emit downloadFinished(false);
        return false;
    }
    const QString versionText = m_release.versionText();
    m_versionDirectory = UpdateStager::versionDirectory(m_updatesDirectory, versionText);
    if (m_versionDirectory.isEmpty()) {
        failDownload(QStringLiteral("The update version is not valid."));
        return false;
    }
    QString stagedVersion;
    if (UpdateStager::isStagedReady(m_versionDirectory, &stagedVersion) && stagedVersion == versionText) {
        setState(Phase::ReadyToInstall, readyToInstallStatus(versionText));
        emit downloadFinished(true);
        return true;
    }

    if (QDir(m_versionDirectory).exists() && !QDir(m_versionDirectory).removeRecursively()) {
        failDownload(QStringLiteral("Could not clear the previous update staging folder."));
        return false;
    }
    if (!QDir().mkpath(m_versionDirectory)) {
        failDownload(QStringLiteral("Could not create the update staging folder."));
        return false;
    }
    m_expectedSha256.clear();
    m_awaitingChecksum = true;
    m_downloadingArchive = false;
    m_received = 0;
    m_totalBytes = -1;
    setState(Phase::Downloading, QStringLiteral("Fetching update checksum..."));
    AppLog::info(QStringLiteral("update"),
                 QStringLiteral("Downloading update %1").arg(versionText));
    m_transport->fetchText(QUrl(m_release.checksumUrl));
    return true;
}

void UpdateService::onTextFetched(bool ok, const QByteArray &body, const QString &error)
{
    if (m_phase != Phase::Downloading || !m_awaitingChecksum) {
        return;
    }
    m_awaitingChecksum = false;
    if (!ok) {
        failDownload(error.isEmpty() ? QStringLiteral("Could not download the update checksum.") : error);
        return;
    }
    QString checksumError;
    const QString checksum = UpdateStager::parseChecksum(body, &checksumError);
    if (checksum.isEmpty()) {
        failDownload(checksumError.isEmpty() ? QStringLiteral("The update checksum file is invalid.") : checksumError);
        return;
    }
    m_expectedSha256 = checksum;
    m_downloadingArchive = true;
    m_received = 0;
    m_totalBytes = -1;
    m_statusText = QStringLiteral("Downloading Drishti Remote %1...").arg(m_release.versionText());
    emit stateChanged();
    emit downloadProgressChanged(0, -1);
    const QString partial = UpdateStager::partialArchivePath(m_versionDirectory);
    QFile::remove(partial);
    m_transport->download(QUrl(m_release.tarballUrl), partial);
}

void UpdateService::onDownloadProgress(qint64 received, qint64 totalBytes)
{
    if (m_phase != Phase::Downloading || !m_downloadingArchive) {
        return;
    }
    m_received = qMax<qint64>(0, received);
    m_totalBytes = totalBytes;
    emit downloadProgressChanged(m_received, m_totalBytes);
}

void UpdateService::failDownload(const QString &message)
{
    cleanupVersionDirectory();
    AppLog::warn(QStringLiteral("update"), QStringLiteral("Update download failed"));
    setState(Phase::Error, message, message);
    emit errorOccurred(message);
    emit downloadFinished(false);
}

void UpdateService::onDownloadCompleted(bool ok, const QString &error)
{
    if (m_phase != Phase::Downloading || !m_downloadingArchive) {
        return;
    }
    m_downloadingArchive = false;
    if (!ok) {
        failDownload(error.isEmpty() ? QStringLiteral("The update download failed.") : error);
        return;
    }
    const QString partial = UpdateStager::partialArchivePath(m_versionDirectory);
    QString verifyError;
    if (!UpdateStager::verifySha256File(partial, m_expectedSha256, &verifyError)) {
        QFile::remove(partial);
        failDownload(verifyError.isEmpty() ? QStringLiteral("The downloaded update failed SHA-256 verification.")
                                           : verifyError);
        return;
    }

    const QString archive = UpdateStager::finalArchivePath(m_versionDirectory);
    QFile::remove(archive);
    if (!QFile::rename(partial, archive)) {
        failDownload(QStringLiteral("Could not finalize the downloaded update."));
        return;
    }
    const QString payload = UpdateStager::payloadPath(m_versionDirectory);
    if (QDir(payload).exists()) {
        QDir(payload).removeRecursively();
    }
    m_statusText = QStringLiteral("Extracting update...");
    emit stateChanged();
    QString extractError;
    if (!UpdateArchive::extractTarGz(archive, payload, &extractError)) {
        failDownload(extractError.isEmpty() ? QStringLiteral("Could not extract the update archive.") : extractError);
        return;
    }
    if (UpdateStager::findPayloadRoot(payload).isEmpty()) {
        failDownload(QStringLiteral("The update archive does not contain DrishtiRemote."));
        return;
    }
    QString markerError;
    if (!UpdateStager::writeReadyMarker(m_versionDirectory, m_release.versionText(), m_expectedSha256,
                                        &markerError)) {
        failDownload(markerError.isEmpty() ? QStringLiteral("Could not write the update ready marker.") : markerError);
        return;
    }
    m_received = m_totalBytes > 0 ? m_totalBytes : m_received;
    UpdateStager::pruneStagedUpdates(m_updatesDirectory, m_release.versionText());
    AppLog::info(QStringLiteral("update"),
                 QStringLiteral("Update %1 verified and staged").arg(m_release.versionText()));
    setState(Phase::ReadyToInstall, readyToInstallStatus(m_release.versionText()));
    emit downloadProgressChanged(m_received, m_totalBytes);
    emit downloadFinished(true);
}

bool UpdateService::restartAndInstall(QString *errorMessage)
{
    if (m_phase == Phase::Installing) {
        const QString message = QStringLiteral("The update is already installing.");
        if (errorMessage) {
            *errorMessage = message;
        }
        return false;
    }
    if (!m_release.valid) {
        const QString message = QStringLiteral("No downloaded update is ready to install.");
        if (errorMessage) {
            *errorMessage = message;
        }
        return false;
    }
    const QString versionText = m_release.versionText();
    const QString versionDir = UpdateStager::versionDirectory(m_updatesDirectory, versionText);
    QString stagedVersion;
    if (versionDir.isEmpty()
        || !UpdateStager::isStagedReady(versionDir, &stagedVersion)
        || stagedVersion != versionText) {
        const QString message = QStringLiteral("No downloaded update is ready to install.");
        if (errorMessage) {
            *errorMessage = message;
        }
        return false;
    }
    if (m_appImage) {
        const QString message = QStringLiteral(
            "Drishti Remote is running from an AppImage. Download the new AppImage from GitHub Releases and replace this file manually.");
        if (errorMessage) {
            *errorMessage = message;
        }
        setState(Phase::Error, message, message);
        AppLog::warn(QStringLiteral("update"),
                     QStringLiteral("In-app installation is not available for AppImage builds"));
        emit errorOccurred(message);
        return false;
    }
    QString launchError;
    if (!UpdateStager::launchApplyScript(versionDir, m_appDirectory, QCoreApplication::applicationPid(),
                                         &launchError)) {
        const QString message = launchError.isEmpty() ? QStringLiteral("Could not start the update helper.")
                                                      : launchError;
        if (errorMessage) {
            *errorMessage = message;
        }
        setState(Phase::Error, message, message);
        AppLog::warn(QStringLiteral("update"), QStringLiteral("Could not launch update helper"));
        emit errorOccurred(message);
        return false;
    }
    AppLog::info(QStringLiteral("update"),
                 QStringLiteral("Restarting to install version %1").arg(versionText));
    setState(Phase::Installing,
             QStringLiteral("Restarting to install version %1...").arg(versionText));
    emit installLaunched();
    return true;
}

void UpdateService::cancel()
{
    if (m_phase != Phase::Checking && m_phase != Phase::Downloading) {
        return;
    }
    m_transport->cancel();
    if (m_phase == Phase::Downloading) {
        cleanupVersionDirectory();
    }
    m_release = UpdateRelease();
    setState(Phase::Idle, QString());
}

bool UpdateService::shouldAutoCheck(const QDateTime &lastCheckUtc, const QString &frequency,
                                    int customDays, const QDateTime &nowUtc)
{
    if (!lastCheckUtc.isValid()) {
        return true;
    }
    const QDateTime now = nowUtc.isValid() ? nowUtc.toUTC() : QDateTime::currentDateTimeUtc();
    const qint64 elapsed = lastCheckUtc.toUTC().secsTo(now);
    if (elapsed < 0) {
        return false;
    }
    int days = 7;
    if (frequency == QLatin1String(AppSettings::kUpdateFrequencyDaily)) {
        days = 1;
    } else if (frequency == QLatin1String(AppSettings::kUpdateFrequencyMonthly)) {
        days = 30;
    } else if (frequency == QLatin1String(AppSettings::kUpdateFrequencyCustomDays)) {
        days = qBound(1, customDays, 365);
    }
    return elapsed >= static_cast<qint64>(days) * 86400;
}

QString UpdateService::resolveApplicationDirectory(const QString &applicationDirectory)
{
    QDir dir(applicationDirectory);
    const QString clean = QDir::cleanPath(dir.absolutePath());
    if (dir.dirName() != QStringLiteral("bin")) {
        return clean;
    }
    QDir parent(dir.absoluteFilePath(QStringLiteral("..")));
    if (!parent.exists()) {
        return clean;
    }
    if (parent.exists(QStringLiteral("relay/DrishtiRelay"))
        || parent.exists(QStringLiteral("bin/DrishtiRemote"))
        || parent.exists(QStringLiteral("share/applications"))) {
        return QDir::cleanPath(parent.absolutePath());
    }
    return clean;
}

bool UpdateService::isAppImageEnvironment(const QString &appImageEnv, const QString &applicationDirectory)
{
    if (!appImageEnv.trimmed().isEmpty()) {
        return true;
    }
    const QString clean = QDir::cleanPath(applicationDirectory);
    if (clean.startsWith(QStringLiteral("/tmp/.mount_"))
        || clean.startsWith(QStringLiteral("/tmp/appimage_extracted_"))
        || clean.startsWith(QStringLiteral("/var/tmp/.mount_"))) {
        return true;
    }
    return clean.startsWith(QStringLiteral("/run/user/"))
        && (clean.contains(QStringLiteral("/appimage"), Qt::CaseInsensitive)
            || clean.contains(QStringLiteral("/.mount_")));
}

QString UpdateService::readyToInstallStatus(const QString &versionText) const
{
    if (m_appImage) {
        return QStringLiteral(
                   "Version %1 downloaded. AppImage builds update manually: download the new AppImage from GitHub Releases and replace this file.")
            .arg(versionText);
    }
    return QStringLiteral("Version %1 is ready to install. Restart to finish.").arg(versionText);
}

} // namespace drishti
