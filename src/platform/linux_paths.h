#pragma once

#include <QString>

namespace drishti {

class LinuxPaths {
public:
    static QString configDir();
    static QString stateDir();
    static QString shareDir();
    static QString logsDir();
    static QString updatesDir();
    static QString recordingsDir();
    static QString downloadsDir();
    static QString settingsFilePath();
    static QString logFilePath();
    static QString autostartFilePath();

    static void ensureDirectories();
};

} // namespace drishti
