#include "app/services/local_relay_manager.h"

#include "app/services/app_log.h"
#include "app/services/relay_control_client.h"
#include "core/protocol/rules.h"
#include "platform/linux_paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QRandomGenerator>
#include <QTimer>

namespace drishti {

LocalRelayManager::LocalRelayManager(QObject *parent)
    : LocalRelayManager(LocalRelayOptions(), parent)
{
}

LocalRelayManager::LocalRelayManager(const LocalRelayOptions &options, QObject *parent)
    : QObject(parent)
{
    initialize(options);
}

void LocalRelayManager::initialize(const LocalRelayOptions &options)
{
    m_appDir = options.appDir.trimmed();
    if (m_appDir.isEmpty()) {
        m_appDir = QCoreApplication::applicationDirPath();
    }
    m_stateDir = options.stateDir.trimmed();
    if (m_stateDir.isEmpty()) {
        m_stateDir = LinuxPaths::stateDir();
    }
    m_binaryPath = options.binaryPath.trimmed();
    if (m_binaryPath.isEmpty()) {
        m_binaryPath = resolveRelayBinary(m_appDir);
    }
    m_token = options.controlToken.trimmed();
    if (m_token.isEmpty()) {
        m_token = generateControlToken();
    }
    m_listenUrls = options.listenUrls.trimmed();
    m_udpPort = options.udpPort;
    m_relayUrl = options.relayUrl.trimmed();
    if (m_relayUrl.isEmpty()) {
        m_relayUrl = QStringLiteral("ws://127.0.0.1:47800");
    }
    const QUrl endpoint(RelayControlClient::buildEndpointUrl(QUrl(m_relayUrl)));
    m_controlClient = new RelayControlClient(endpoint, m_token, this);
    connect(m_controlClient, &RelayControlClient::finished,
            this, &LocalRelayManager::handleControlFinished);
}

LocalRelayManager::~LocalRelayManager()
{
    shutdownNow();
}

QString LocalRelayManager::resolveRelayBinary(const QString &appDir)
{
    if (appDir.trimmed().isEmpty()) {
        return QString();
    }
    const QDir dir(appDir);
    const QStringList candidates = {
        dir.filePath(QStringLiteral("../relay/DrishtiRelay")),
        dir.filePath(QStringLiteral("relay/DrishtiRelay")),
        dir.filePath(QStringLiteral("../server/DrishtiRelay")),
        dir.filePath(QStringLiteral("DrishtiRelay")),
    };
    for (const QString &candidate : candidates) {
        const QFileInfo info(candidate);
        if (info.exists() && info.isFile() && info.isExecutable()) {
            return QDir::cleanPath(info.absoluteFilePath());
        }
    }
    return QString();
}

QString LocalRelayManager::generateControlToken()
{
    QString token;
    token.reserve(64);
    for (int i = 0; i < 8; ++i) {
        token += QStringLiteral("%1").arg(QRandomGenerator::system()->generate(), 8, 16, QLatin1Char('0'));
    }
    return token;
}

QString LocalRelayManager::logFilePath() const
{
    return QDir(m_stateDir).filePath(QStringLiteral("relay.log"));
}

QString LocalRelayManager::errorLogFilePath() const
{
    return QDir(m_stateDir).filePath(QStringLiteral("relay.err.log"));
}

QString LocalRelayManager::pidFilePath() const
{
    return QDir(m_stateDir).filePath(QStringLiteral("relay.pid"));
}

bool LocalRelayManager::isRunning() const
{
    return m_running && m_process && m_process->state() != QProcess::NotRunning;
}

void LocalRelayManager::setError(const QString &message)
{
    m_lastError = message;
}

void LocalRelayManager::writePidFile(qint64 pid)
{
    if (pid <= 0) {
        return;
    }
    QDir().mkpath(m_stateDir);
    QFile file(pidFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    const QByteArray data = QByteArray::number(pid) + '\n';
    if (file.write(data) == data.size()) {
        m_writtenPid = pid;
    }
}

void LocalRelayManager::removePidFile()
{
    if (m_writtenPid <= 0) {
        return;
    }
    QFile file(pidFilePath());
    if (file.open(QIODevice::ReadOnly)) {
        bool ok = false;
        const qint64 onDisk = QString::fromLatin1(file.readAll()).trimmed().toLongLong(&ok);
        if (ok && onDisk == m_writtenPid) {
            file.close();
            QFile::remove(pidFilePath());
        }
    }
    m_writtenPid = 0;
}

bool LocalRelayManager::start()
{
    if (m_running || m_starting || (m_process && m_process->state() != QProcess::NotRunning)) {
        return false;
    }
    if (m_process) {
        m_process->deleteLater();
        m_process = nullptr;
    }
    if (m_binaryPath.isEmpty()) {
        m_binaryPath = resolveRelayBinary(m_appDir);
    }
    if (m_binaryPath.isEmpty()) {
        setError(QStringLiteral("The local relay server binary was not found. Build DrishtiRelay or use the release bundle."));
        AppLog::warn(QStringLiteral("relay"), QStringLiteral("Local relay start failed: binary not found"));
        emit stateChanged();
        return false;
    }
    const QFileInfo binaryInfo(m_binaryPath);
    if (!binaryInfo.exists() || !binaryInfo.isFile() || !binaryInfo.isExecutable()) {
        setError(QStringLiteral("The local relay server binary is missing or not executable."));
        AppLog::warn(QStringLiteral("relay"), QStringLiteral("Local relay start failed: binary missing or not executable"));
        emit stateChanged();
        return false;
    }
    if (!QDir().mkpath(m_stateDir)) {
        setError(QStringLiteral("Could not create the relay state folder."));
        AppLog::warn(QStringLiteral("relay"), QStringLiteral("Local relay start failed: state folder unavailable"));
        emit stateChanged();
        return false;
    }

    m_process = new QProcess(this);
    m_process->setProgram(m_binaryPath);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QString::fromLatin1(RelayControl::kTokenEnvVar), m_token);
    if (!m_listenUrls.isEmpty()) {
        environment.insert(QStringLiteral("DRISHTI_URLS"), m_listenUrls);
    }
    if (m_udpPort > 0) {
        environment.insert(QStringLiteral("DRISHTI_UDP_PORT"), QString::number(m_udpPort));
    }
    m_process->setProcessEnvironment(environment);
    m_process->setStandardOutputFile(logFilePath(), QIODevice::Append);
    m_process->setStandardErrorFile(errorLogFilePath(), QIODevice::Append);

    connect(m_process, &QProcess::started, this, &LocalRelayManager::handleStarted);
    connect(m_process, &QProcess::errorOccurred, this, &LocalRelayManager::handleError);
    connect(m_process, &QProcess::finished, this, &LocalRelayManager::handleFinished);

    m_lastError.clear();
    m_running = false;
    m_starting = true;
    m_paused = false;
    m_stopping = false;
    m_process->start();
    emit stateChanged();
    return true;
}

void LocalRelayManager::handleStarted()
{
    if (!m_process) {
        return;
    }
    m_starting = false;
    m_running = true;
    m_paused = false;
    m_lastError.clear();
    writePidFile(m_process->processId());
    AppLog::info(QStringLiteral("relay"),
                 QStringLiteral("Local relay started (PID %1)").arg(m_process->processId()));
    emit stateChanged();
}

void LocalRelayManager::handleError(QProcess::ProcessError error)
{
    if (!m_process) {
        return;
    }
    if (error != QProcess::FailedToStart) {
        return;
    }
    m_starting = false;
    m_running = false;
    m_stopping = false;
    m_paused = false;
    const QString reason = m_process->errorString();
    setError(QStringLiteral("The local relay server could not start: %1").arg(reason));
    AppLog::warn(QStringLiteral("relay"), QStringLiteral("Local relay failed to start: %1").arg(reason));
    QProcess *process = m_process;
    m_process = nullptr;
    process->deleteLater();
    emit stateChanged();
}

void LocalRelayManager::handleFinished(int exitCode, QProcess::ExitStatus status)
{
    QProcess *process = qobject_cast<QProcess *>(sender());
    if (!process || process != m_process) {
        if (process) {
            process->deleteLater();
        }
        return;
    }
    removePidFile();
    const bool wasStopping = m_stopping;
    m_stopping = false;
    m_running = false;
    m_starting = false;
    m_paused = false;
    if (!wasStopping && m_lastError.isEmpty()) {
        if (status == QProcess::CrashExit) {
            setError(QStringLiteral("The local relay server stopped unexpectedly. Check relay.err.log."));
            AppLog::warn(QStringLiteral("relay"), QStringLiteral("Local relay stopped unexpectedly"));
        } else {
            setError(QStringLiteral("The local relay server exited (code %1). Check relay.err.log.").arg(exitCode));
            AppLog::warn(QStringLiteral("relay"),
                         QStringLiteral("Local relay exited unexpectedly with code %1").arg(exitCode));
        }
    } else if (wasStopping) {
        AppLog::info(QStringLiteral("relay"), QStringLiteral("Local relay stopped"));
    }
    m_process = nullptr;
    process->deleteLater();
    emit stateChanged();
}

void LocalRelayManager::sendControl(const QString &action)
{
    if (!isRunning()) {
        emit controlFinished(action, false, QStringLiteral("The local relay server is not running."));
        return;
    }
    if (m_controlClient->isBusy()) {
        emit controlFinished(action, false, QStringLiteral("A relay control request is already in progress."));
        return;
    }
    m_controlClient->send(action);
}

void LocalRelayManager::handleControlFinished(const QString &action, bool ok, const QString &message)
{
    if (ok) {
        if (action == QLatin1String(RelayControl::kActionPause)) {
            m_paused = true;
        } else if (action == QLatin1String(RelayControl::kActionResume)) {
            m_paused = false;
        }
        m_lastError.clear();
        AppLog::info(QStringLiteral("relay"), QStringLiteral("Local relay control '%1' accepted").arg(action));
    } else {
        if (!m_stopping) {
            setError(message);
        }
        AppLog::warn(QStringLiteral("relay"),
                     QStringLiteral("Local relay control '%1' failed").arg(action));
    }
    emit controlFinished(action, ok, message);
    emit stateChanged();
}

void LocalRelayManager::scheduleStopFallback()
{
    QPointer<QProcess> process = m_process;
    QTimer::singleShot(1500, this, [this, process]() {
        if (process && process == m_process && process->state() != QProcess::NotRunning) {
            process->terminate();
        }
    });
    QTimer::singleShot(2600, this, [this, process]() {
        if (process && process == m_process && process->state() != QProcess::NotRunning) {
            process->kill();
        }
    });
}

void LocalRelayManager::pause()
{
    if (!isRunning()) {
        emit controlFinished(QString::fromLatin1(RelayControl::kActionPause), false,
                             QStringLiteral("The local relay server is not running."));
        return;
    }
    if (m_paused) {
        return;
    }
    sendControl(QString::fromLatin1(RelayControl::kActionPause));
}

void LocalRelayManager::resume()
{
    if (!isRunning()) {
        emit controlFinished(QString::fromLatin1(RelayControl::kActionResume), false,
                             QStringLiteral("The local relay server is not running."));
        return;
    }
    if (!m_paused) {
        return;
    }
    sendControl(QString::fromLatin1(RelayControl::kActionResume));
}

void LocalRelayManager::stop()
{
    if (!m_process) {
        return;
    }
    if (m_stopping) {
        return;
    }
    m_stopping = true;
    m_paused = false;
    if (m_running) {
        sendControl(QString::fromLatin1(RelayControl::kActionShutdown));
    } else if (m_process->state() != QProcess::NotRunning) {
        m_process->terminate();
    }
    scheduleStopFallback();
    emit stateChanged();
}

void LocalRelayManager::shutdownNow()
{
    if (m_controlClient) {
        m_controlClient->cancel();
    }
    if (m_process) {
        m_stopping = true;
        if (m_process->state() != QProcess::NotRunning) {
            m_process->terminate();
            if (!m_process->waitForFinished(1200)) {
                m_process->kill();
                m_process->waitForFinished(500);
            }
        }
        removePidFile();
        delete m_process;
        m_process = nullptr;
    }
    m_running = false;
    m_starting = false;
    m_paused = false;
    m_stopping = false;
}

} // namespace drishti
