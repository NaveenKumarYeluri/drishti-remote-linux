#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>

namespace drishti {

/// One structured, privacy-safe log entry before it is sanitized and formatted.
struct LogEntry {
    QDateTime timestampUtc = QDateTime::currentDateTimeUtc();
    QString level;
    QString category;
    QString message;
    QString exceptionType;
    QString exceptionMessage;
};

/// Appends sanitized single-line log entries to a size-rotated set of text files.
class RotatingLogWriter {
public:
    static constexpr qint64 kDefaultMaxFileBytes = 512 * 1024;
    static constexpr int kDefaultMaxFiles = 5;

    explicit RotatingLogWriter(const QString &directoryPath,
                               qint64 maxFileBytes = kDefaultMaxFileBytes,
                               int maxFiles = kDefaultMaxFiles);

    QString directoryPath() const { return m_directoryPath; }
    qint64 maxFileBytes() const { return m_maxFileBytes; }
    int maxFiles() const { return m_maxFiles; }
    QString activeFilePath() const;

    /// Existing files, active first, then drishti.1.log ... up to the retained limit.
    QStringList retainedFilePaths() const;

    static QString sanitizeField(const QString &value, int maxLength);
    static QString formatEntry(const LogEntry &entry);

    bool append(const LogEntry &entry);
    bool append(const QString &level, const QString &category, const QString &message,
                const QString &exceptionType = QString(), const QString &exceptionMessage = QString());

    /// Builds a combined text report with header and all currently retained files.
    bool buildReport(const QString &appVersion, QString *report, QString *errorMessage = nullptr) const;

private:
    bool rotateIfNeeded(qsizetype incomingBytes);

    QString m_directoryPath;
    qint64 m_maxFileBytes = kDefaultMaxFileBytes;
    int m_maxFiles = kDefaultMaxFiles;
};

} // namespace drishti
