#include "app/services/recordings_library.h"

#include "app/services/session_recording.h"
#include "core/services/session_diagnostics.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace drishti {

namespace {

QString absoluteCleanPath(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

} // namespace

QString RecordingRow::startedText() const
{
    return startedUtc.isValid() ? startedUtc.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")) : QString();
}

QString RecordingRow::sizeText() const
{
    return SessionDiagnostics::formatBytes(sizeBytes);
}

QString RecordingRow::detailText() const
{
    const QString started = startedText();
    const QString size = sizeText();
    if (hostName.trimmed().isEmpty()) {
        return QStringLiteral("%1 \u00B7 %2").arg(started, size);
    }
    return QStringLiteral("%1 \u00B7 %2 \u00B7 %3").arg(hostName.trimmed(), started, size);
}

RecordingsLibrary::RecordingsLibrary(const QString &directoryPath)
    : m_directoryPath(directoryPath.trimmed().isEmpty() ? SessionRecordingConstants::defaultRecordingsDirectory()
                                                        : directoryPath.trimmed())
{
}

RecordingListResult RecordingsLibrary::list(int limit) const
{
    RecordingListResult result;
    const QFileInfo directoryInfo(m_directoryPath);
    if (!directoryInfo.exists()) {
        return result;
    }
    if (!directoryInfo.isDir() || !directoryInfo.isReadable()) {
        result.ok = false;
        result.errorMessage = QStringLiteral("Could not read the recordings folder.");
        return result;
    }

    const QDir directory(m_directoryPath);
    const QFileInfoList entries = directory.entryInfoList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
    const QString extension = QString::fromLatin1(SessionRecordingConstants::kFileExtension);
    QList<RecordingRow> allRows;
    for (const QFileInfo &entry : entries) {
        if (!entry.fileName().endsWith(extension, Qt::CaseInsensitive)) {
            continue;
        }
        SessionRecordingSummary summary;
        if (!SessionRecordingFile::tryReadSummary(entry.absoluteFilePath(), summary)) {
            continue;
        }
        RecordingRow row;
        row.filePath = summary.filePath;
        row.fileName = summary.fileName;
        row.hostName = summary.hostName;
        row.startedUtc = summary.startedUtc;
        row.sizeBytes = summary.sizeBytes;
        allRows.append(row);
    }

    std::sort(allRows.begin(), allRows.end(), [](const RecordingRow &a, const RecordingRow &b) {
        if (a.startedUtc != b.startedUtc) {
            return a.startedUtc > b.startedUtc;
        }
        return a.fileName.compare(b.fileName, Qt::CaseInsensitive) > 0;
    });

    result.totalCount = allRows.size();
    const int take = qBound(0, limit, allRows.size());
    for (int i = 0; i < take; ++i) {
        result.rows.append(allRows.at(i));
    }
    return result;
}

bool RecordingsLibrary::isInsideDirectory(const QString &directoryPath, const QString &filePath)
{
    if (directoryPath.trimmed().isEmpty() || filePath.trimmed().isEmpty()) {
        return false;
    }
    const QString root = absoluteCleanPath(directoryPath);
    const QString target = absoluteCleanPath(filePath);
    const QString prefix = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
    return target.size() > prefix.size() && target.startsWith(prefix, Qt::CaseSensitive);
}

bool RecordingsLibrary::deleteRecording(const QString &filePath, QString *errorMessage) const
{
    const auto fail = [errorMessage]() {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Could not delete the recording.");
        }
        return false;
    };
    if (filePath.trimmed().isEmpty()) {
        return fail();
    }
    const QString target = absoluteCleanPath(filePath);
    const QString extension = QString::fromLatin1(SessionRecordingConstants::kFileExtension);
    if (!isInsideDirectory(m_directoryPath, target)
        || !target.endsWith(extension, Qt::CaseInsensitive)
        || !QFileInfo(target).isFile()) {
        return fail();
    }
    if (!QFile::remove(target)) {
        return fail();
    }
    return true;
}

bool RecordingsLibrary::ensureDirectory(QString *errorMessage) const
{
    if (QDir().mkpath(m_directoryPath)) {
        return true;
    }
    if (errorMessage) {
        *errorMessage = QStringLiteral("Could not open the recordings folder.");
    }
    return false;
}

} // namespace drishti
