#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

namespace drishti {

/// One valid recording shown on the Recordings page.
struct RecordingRow {
    QString filePath;
    QString fileName;
    QString hostName;
    QDateTime startedUtc;
    qint64 sizeBytes = 0;

    QString startedText() const;
    QString sizeText() const;
    QString detailText() const;
};

struct RecordingListResult {
    QList<RecordingRow> rows;
    int totalCount = 0;
    bool ok = true;
    QString errorMessage;
};

/// Lists and deletes .drishtirec recordings inside the local recordings folder.
class RecordingsLibrary {
public:
    explicit RecordingsLibrary(const QString &directoryPath = QString());

    QString directoryPath() const { return m_directoryPath; }

    /// Reads the folder (missing folder is an empty success) and returns up to `limit` newest recordings.
    RecordingListResult list(int limit) const;

    /// Deletes one recording strictly inside this library's folder; errors use the UI-facing message.
    bool deleteRecording(const QString &filePath, QString *errorMessage = nullptr) const;

    bool ensureDirectory(QString *errorMessage = nullptr) const;

    static bool isInsideDirectory(const QString &directoryPath, const QString &filePath);

private:
    QString m_directoryPath;
};

} // namespace drishti
