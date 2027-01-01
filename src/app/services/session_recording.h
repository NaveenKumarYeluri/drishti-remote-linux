#pragma once

#include "core/protocol/packets.h"

#include <QByteArray>
#include <QDateTime>
#include <QElapsedTimer>
#include <QList>
#include <QString>

#include <functional>
#include <memory>

class QFile;

namespace drishti {

/// On-disk format for viewer session recordings (.drishtirec) and shared limits.
/// Wire-identical to the Windows edition's SessionRecordingConstants.
struct SessionRecordingConstants {
    static constexpr const char *kFileExtension = ".drishtirec";
    static constexpr const char *kPartialExtension = ".part";
    static constexpr int kFormatVersion = 1;
    static constexpr qint64 kMaxFrameBytes = 16LL * 1024 * 1024;
    static constexpr int kMaxMetadataBytes = 64 * 1024;
    static constexpr int kMaxFrames = 500000;
    static constexpr qint64 kMaxFileBytes = 4LL * 1024 * 1024 * 1024;
    static constexpr quint8 kRecordMetadata = 0;
    static constexpr quint8 kRecordFrame = 1;
    static constexpr quint8 kRecordFooter = 2;
    static constexpr char kMagic[8] = {'D', 'R', 'I', 'R', 'E', 'C', '0', '1'};

    /// Default recordings folder matching the Linux platform layer (XDG Videos when available).
    static QString defaultRecordingsDirectory();
};

/// Optional recorder caps; defaults match the format constants. Tests may lower them.
struct SessionRecorderLimits {
    qint64 maxFrameBytes = SessionRecordingConstants::kMaxFrameBytes;
    int maxMetadataBytes = SessionRecordingConstants::kMaxMetadataBytes;
    int maxFrames = SessionRecordingConstants::kMaxFrames;
    qint64 maxFileBytes = SessionRecordingConstants::kMaxFileBytes;
};

struct SessionRecordingMetadata {
    int format = SessionRecordingConstants::kFormatVersion;
    QString appVersion;
    QString hostName;
    QDateTime startedUtc;
};

struct SessionRecordingFrameInfo {
    qint64 timestampMs = 0;
    int width = 0;
    int height = 0;
    qint64 offset = 0;
    int length = 0;
};

struct SessionRecordingSummary {
    QString filePath;
    QString fileName;
    QString hostName;
    QDateTime startedUtc;
    qint64 sizeBytes = 0;
};

struct SessionRecordingStopResult {
    bool saved = false;
    QString filePath;
    QString errorMessage;
    qint64 durationMs = 0;
    int frameCount = 0;
    qint64 sizeBytes = 0;
};

enum class SessionRecordingWriteStatus {
    Written,
    LimitReached,
    Failed,
};

struct SessionRecordingWriteResult {
    SessionRecordingWriteStatus status = SessionRecordingWriteStatus::Written;
    QString errorMessage;

    static SessionRecordingWriteResult written();
    static SessionRecordingWriteResult limitReached(const QString &message);
    static SessionRecordingWriteResult failed(const QString &message);

    bool isWritten() const { return status == SessionRecordingWriteStatus::Written; }
};

/// Formats a media clock as m:ss (minutes are not wrapped at 60), used by the recording
/// indicator and playback position label.
QString formatRecordingTime(qint64 milliseconds);

/// Writes incoming session JPEG frames to a .drishtirec file with elapsed timestamps.
/// Frames are written to a .part file and atomically renamed after the footer is written.
class SessionRecorder {
public:
    using ElapsedProvider = std::function<qint64()>;

    ~SessionRecorder();

    static std::unique_ptr<SessionRecorder> start(const QString &hostName,
                                                  const QString &destinationDirectory = QString(),
                                                  const QString &appVersion = QString(),
                                                  const QDateTime &startedUtc = QDateTime(),
                                                  ElapsedProvider elapsedMilliseconds = {},
                                                  const QString &filePath = QString(),
                                                  const SessionRecorderLimits &limits = {},
                                                  QString *errorMessage = nullptr);

    static QString ensureExtension(const QString &path);
    static QString createUniqueFilePath(const QString &directory, const QDateTime &startedUtc);

    QString filePath() const { return m_filePath; }
    QString hostName() const { return m_hostName; }
    QString appVersion() const { return m_appVersion; }
    QDateTime startedUtc() const { return m_startedUtc; }
    bool isRecording() const { return m_open && !m_stopped && !m_failed; }
    int frameCount() const { return m_frameCount; }
    qint64 elapsedMs() const;

    /// Appends one JPEG frame. Limit checks run before any bytes are written.
    SessionRecordingWriteResult writeFrame(const VideoFramePacket &frame);

    /// Writes the footer and renames the .part file to the final name. Idempotent.
    SessionRecordingStopResult stop();

private:
    SessionRecorder(const QString &finalPath, const QString &tempPath, const QString &hostName,
                    const QString &appVersion, const QDateTime &startedUtc,
                    ElapsedProvider elapsedMilliseconds, const SessionRecorderLimits &limits);

    bool openAndWriteHeader(QString *errorMessage);
    bool writeHeader(QString *errorMessage);
    bool flushBuffer();
    void closeFile();
    void deletePartial();

    QString m_filePath;
    QString m_tempPath;
    QString m_hostName;
    QString m_appVersion;
    QDateTime m_startedUtc;
    ElapsedProvider m_elapsedProvider;
    QElapsedTimer m_timer;
    SessionRecorderLimits m_limits;
    QByteArray m_buffer;
    std::unique_ptr<QFile> m_file;
    qint64 m_bytesWritten = 0;
    qint64 m_lastTimestampMs = 0;
    qint64 m_lastFlushMs = 0;
    int m_frameCount = 0;
    bool m_open = false;
    bool m_stopped = false;
    bool m_failed = false;
    QString m_failure;
    SessionRecordingStopResult m_stopResult;
};

/// Reader/validator for .drishtirec files (metadata, frame index, frame payloads).
class SessionRecordingFile {
public:
    bool open(const QString &filePath, QString *errorMessage = nullptr);
    bool isOpen() const { return m_open; }

    QString filePath() const { return m_filePath; }
    const SessionRecordingMetadata &metadata() const { return m_metadata; }
    const QList<SessionRecordingFrameInfo> &frames() const { return m_frames; }
    QDateTime endedUtc() const { return m_endedUtc; }
    qint64 durationMs() const { return m_durationMs; }
    qint64 sizeBytes() const { return m_sizeBytes; }

    /// Reads the header metadata and file size without validating the frame stream.
    static bool tryReadSummary(const QString &filePath, SessionRecordingSummary &summary);

    bool readFrameData(int index, QByteArray &data, QString *errorMessage = nullptr) const;

private:
    bool m_open = false;
    QString m_filePath;
    SessionRecordingMetadata m_metadata;
    QList<SessionRecordingFrameInfo> m_frames;
    QDateTime m_endedUtc;
    qint64 m_durationMs = 0;
    qint64 m_sizeBytes = 0;
};

} // namespace drishti
