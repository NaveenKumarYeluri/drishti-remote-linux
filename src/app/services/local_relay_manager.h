#pragma once

#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>

namespace drishti {

class RelayControlClient;

struct LocalRelayOptions {
    QString binaryPath;
    QString appDir;
    QString stateDir;
    QString relayUrl = QStringLiteral("ws://127.0.0.1:47800");
    QString controlToken;
    /// Optional relay listen overrides (used by tests and non-default loopback ports).
    QString listenUrls;
    int udpPort = 0;
};

/// Launches and controls the bundled/app-local DrishtiRelay server process.
/// The control token is generated per process and only sent to a loopback URL.
class LocalRelayManager : public QObject {
    Q_OBJECT

public:
    explicit LocalRelayManager(QObject *parent = nullptr);
    explicit LocalRelayManager(const LocalRelayOptions &options, QObject *parent = nullptr);
    ~LocalRelayManager() override;

    static QString resolveRelayBinary(const QString &appDir);
    static QString generateControlToken();

    QString binaryPath() const { return m_binaryPath; }
    QString relayUrl() const { return m_relayUrl; }
    QString logFilePath() const;
    QString errorLogFilePath() const;
    QString pidFilePath() const;

    bool isRunning() const;
    bool isStarting() const { return m_starting; }
    bool isStopping() const { return m_stopping; }
    bool isPaused() const { return m_paused; }
    QString lastError() const { return m_lastError; }

    bool start();
    void pause();
    void resume();
    void stop();
    /// Blocks until the child process exits or is killed; used during app shutdown.
    void shutdownNow();

signals:
    void stateChanged();
    void controlFinished(const QString &action, bool ok, const QString &message);

private:
    void initialize(const LocalRelayOptions &options);
    void sendControl(const QString &action);
    void scheduleStopFallback();
    void writePidFile(qint64 pid);
    void removePidFile();
    void setError(const QString &message);
    void handleStarted();
    void handleError(QProcess::ProcessError error);
    void handleFinished(int exitCode, QProcess::ExitStatus status);
    void handleControlFinished(const QString &action, bool ok, const QString &message);

    QString m_appDir;
    QString m_stateDir;
    QString m_binaryPath;
    QString m_relayUrl;
    QString m_listenUrls;
    int m_udpPort = 0;
    QString m_token;
    qint64 m_writtenPid = 0;

    QProcess *m_process = nullptr;
    RelayControlClient *m_controlClient = nullptr;
    bool m_running = false;
    bool m_starting = false;
    bool m_paused = false;
    bool m_stopping = false;
    QString m_lastError;
};

} // namespace drishti
