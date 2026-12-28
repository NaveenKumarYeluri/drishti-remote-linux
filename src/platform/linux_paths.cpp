#include "linux_paths.h"

#include <QDir>
#include <QStandardPaths>

namespace drishti {

QString LinuxPaths::configDir()
{
    const QString xdg = qgetenv("XDG_CONFIG_HOME");
    if (!xdg.isEmpty()) {
        return xdg + QStringLiteral("/drishti-remote");
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
}

QString LinuxPaths::stateDir()
{
    const QString xdg = qgetenv("XDG_STATE_HOME");
    if (!xdg.isEmpty()) {
        return xdg + QStringLiteral("/drishti-remote");
    }
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    return home + QStringLiteral("/.local/state/drishti-remote");
}

QString LinuxPaths::shareDir()
{
    const QString xdg = qgetenv("XDG_DATA_HOME");
    if (!xdg.isEmpty()) {
        return xdg + QStringLiteral("/drishti-remote");
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
}

QString LinuxPaths::logsDir()
{
    return stateDir() + QStringLiteral("/logs");
}

QString LinuxPaths::updatesDir()
{
    return shareDir() + QStringLiteral("/updates");
}

QString LinuxPaths::recordingsDir()
{
    const QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (!videos.isEmpty()) {
        return videos + QStringLiteral("/DrishtiRemote/Recordings");
    }
    return QStandardPaths::writableLocation(QStandardPaths::HomeLocation) + QStringLiteral("/Videos/DrishtiRemote/Recordings");
}

QString LinuxPaths::downloadsDir()
{
    const QString dl = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (!dl.isEmpty()) {
        return dl + QStringLiteral("/DrishtiRemote");
    }
    return QStandardPaths::writableLocation(QStandardPaths::HomeLocation) + QStringLiteral("/Downloads/DrishtiRemote");
}

QString LinuxPaths::settingsFilePath()
{
    return configDir() + QStringLiteral("/settings.json");
}

QString LinuxPaths::logFilePath()
{
    return logsDir() + QStringLiteral("/drishti.log");
}

QString LinuxPaths::autostartFilePath()
{
    const QString xdgConfig = qgetenv("XDG_CONFIG_HOME");
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    const QString base = xdgConfig.isEmpty() ? (home + QStringLiteral("/.config")) : xdgConfig;
    return base + QStringLiteral("/autostart/drishti-remote.desktop");
}

void LinuxPaths::ensureDirectories()
{
    QDir().mkpath(configDir());
    QDir().mkpath(stateDir());
    QDir().mkpath(shareDir());
    QDir().mkpath(logsDir());
    QDir().mkpath(updatesDir());
    QDir().mkpath(recordingsDir());
    QDir().mkpath(downloadsDir());
    QDir().mkpath(QFileInfo(autostartFilePath()).absolutePath());
}

} // namespace drishti
