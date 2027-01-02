#pragma once

#include "app/services/session_recording.h"

#include <QString>

#include <functional>
#include <utility>

namespace drishti {

/// Outcome of exporting one .drishtirec recording to a shareable video file.
struct RecordingExportResult {
    bool success = false;
    bool canceled = false;
    QString outputPath;
    int frameCount = 0;
    qint64 sizeBytes = 0;
    QString errorMessage;

    static RecordingExportResult ok(const QString &outputPath, int frameCount, qint64 sizeBytes);
    static RecordingExportResult fail(const QString &error, const QString &outputPath = QString());
    static RecordingExportResult cancelled(const QString &outputPath = QString());
};

/// Optional re-encoding settings for recording exports. maxDimension 0 copies frames unchanged.
struct RecordingExportOptions {
    int maxDimension = 0;
    int jpegQuality = 85;

    bool reencode() const { return maxDimension > 0; }
};

/// Exports a .drishtirec session recording to a Motion JPEG AVI file. Frames are copied
/// unchanged, timing is constant-rate from the average duration, and audio is never included.
class RecordingAviExporter {
public:
    static QString ensureExtension(const QString &path);
    static RecordingExportResult exportFile(const QString &recordingPath, const QString &outputPath,
                                            const std::function<void(double)> &progress = {},
                                            const std::function<bool()> &isCanceled = {});
    static RecordingExportResult exportRecording(const SessionRecordingFile &recording,
                                                 const QString &outputPath,
                                                 const std::function<void(double)> &progress = {},
                                                 const std::function<bool()> &isCanceled = {});
};

/// Exports a .drishtirec session recording to a variable-frame-rate QuickTime MOV (MJPEG).
/// Each frame keeps its original timestamp spacing; setting maxDimension decodes, scales, and
/// re-encodes JPEG frames to fit that longest side (even dimensions).
class RecordingMovExporter {
public:
    static QString ensureExtension(const QString &path);
    static std::pair<int, int> targetDimensions(int width, int height,
                                                const RecordingExportOptions &options);
    static RecordingExportResult exportFile(const QString &recordingPath, const QString &outputPath,
                                            const RecordingExportOptions &options = {},
                                            const std::function<void(double)> &progress = {},
                                            const std::function<bool()> &isCanceled = {});
    static RecordingExportResult exportRecording(const SessionRecordingFile &recording,
                                                 const QString &outputPath,
                                                 const RecordingExportOptions &options = {},
                                                 const std::function<void(double)> &progress = {},
                                                 const std::function<bool()> &isCanceled = {});
};

} // namespace drishti
