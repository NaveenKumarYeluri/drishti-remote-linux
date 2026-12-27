#pragma once

#include "core/storage/app_settings.h"

#include <QString>

namespace drishti {

/// Loads and saves AppSettings atomically as indented JSON. Corrupt files are backed up.
class SettingsStore {
public:
    explicit SettingsStore(const QString &directoryPath = QString());

    QString directoryPath() const { return m_directoryPath; }
    QString filePath() const;

    static QString defaultConfigDirectory();
    static AppSettings createDefault() { return AppSettings::createDefault(); }

    AppSettings load();
    bool save(const AppSettings &settings);

    /// Strict load helper for tests/tools: returns false on corrupt JSON without touching the file.
    static bool parseFile(const QString &filePath, AppSettings &out);

private:
    bool saveLocked(const AppSettings &settings);
    void backupCorrupt();

    QString m_directoryPath;
};

} // namespace drishti
