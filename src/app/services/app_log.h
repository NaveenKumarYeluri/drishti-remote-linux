#pragma once

#include <QString>

namespace drishti {

/// Process-wide, privacy-safe application logging and diagnostic export.
/// Log calls never throw and never log secrets or user content by convention.
class AppLog {
public:
    static bool initialize(const QString &logsDirectory, const QString &appVersion);
    static void shutdown();
    static bool isInitialized();

    static QString logsDirectory();
    static QString activeLogPath();
    static QString appVersion();

    static void debug(const QString &category, const QString &message);
    static void info(const QString &category, const QString &message);
    static void warn(const QString &category, const QString &message);
    static void error(const QString &category, const QString &message);
    static void write(const QString &level, const QString &category, const QString &message,
                      const QString &exceptionType = QString(),
                      const QString &exceptionMessage = QString());

    /// Combined text report of retained logs with an export header.
    static QString buildReport();
    static bool exportReport(const QString &destinationPath, QString *errorMessage = nullptr);
};

} // namespace drishti
