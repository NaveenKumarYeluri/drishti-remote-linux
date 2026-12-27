#include "core/storage/settings_store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

namespace drishti {

SettingsStore::SettingsStore(const QString &directoryPath)
    : m_directoryPath(directoryPath.isEmpty() ? defaultConfigDirectory() : directoryPath)
{
}

QString SettingsStore::defaultConfigDirectory()
{
    QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (base.isEmpty()) {
        const QString home = qEnvironmentVariable("HOME");
        if (!home.isEmpty()) {
            base = QDir(home).filePath(QStringLiteral(".config"));
        } else {
            base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        }
    }
    return QDir(base).filePath(QStringLiteral("drishti-remote"));
}

QString SettingsStore::filePath() const
{
    return QDir(m_directoryPath).filePath(QStringLiteral("settings.json"));
}

bool SettingsStore::parseFile(const QString &filePath, AppSettings &out)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray data = file.readAll();
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    out = AppSettings::fromJson(doc.object());
    return true;
}

void SettingsStore::backupCorrupt()
{
    const QString path = filePath();
    if (!QFile::exists(path)) {
        return;
    }
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddHHmmss"));
    const QString backup = QDir(m_directoryPath).filePath(
        QStringLiteral("settings.corrupt.%1.json").arg(stamp));
    QFile::copy(path, backup);
}

bool SettingsStore::saveLocked(const AppSettings &settings)
{
    QDir dir(m_directoryPath);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return false;
    }
    const QByteArray json = QJsonDocument(settings.toJson()).toJson(QJsonDocument::Indented);
    const QString tempPath = filePath() + QStringLiteral(".tmp");
    {
        QFile temp(tempPath);
        if (!temp.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return false;
        }
        if (temp.write(json) != json.size() || !temp.flush()) {
            temp.close();
            QFile::remove(tempPath);
            return false;
        }
    }
    QFile::remove(filePath());
    if (!QFile::rename(tempPath, filePath())) {
        QFile::remove(tempPath);
        return false;
    }
    return true;
}

bool SettingsStore::save(const AppSettings &settings)
{
    AppSettings normalized = settings;
    normalized.normalize();
    return saveLocked(normalized);
}

AppSettings SettingsStore::load()
{
    const QString path = filePath();
    if (!QFile::exists(path)) {
        AppSettings fresh = AppSettings::createDefault();
        fresh.normalize();
        saveLocked(fresh);
        return fresh;
    }

    AppSettings loaded;
    if (parseFile(path, loaded)) {
        loaded.normalize();
        return loaded;
    }

    backupCorrupt();
    AppSettings fresh = AppSettings::createDefault();
    fresh.normalize();
    saveLocked(fresh);
    return fresh;
}

} // namespace drishti
