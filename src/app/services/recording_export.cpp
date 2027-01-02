#include "app/services/recording_export.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QtEndian>

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace drishti {

RecordingExportResult RecordingExportResult::ok(const QString &outputPath, int frameCount,
                                                qint64 sizeBytes)
{
    RecordingExportResult result;
    result.success = true;
    result.outputPath = outputPath;
    result.frameCount = frameCount;
    result.sizeBytes = sizeBytes;
    return result;
}

RecordingExportResult RecordingExportResult::fail(const QString &error, const QString &outputPath)
{
    RecordingExportResult result;
    result.errorMessage = error;
    result.outputPath = outputPath;
    return result;
}

RecordingExportResult RecordingExportResult::cancelled(const QString &outputPath)
{
    RecordingExportResult result;
    result.canceled = true;
    result.outputPath = outputPath;
    return result;
}

namespace {

constexpr quint32 kAviIndexFlag = 0x10u;
constexpr quint32 kAviiKeyframe = 0x10u;
constexpr quint32 kDefaultMicrosecondsPerFrame = 40u * 1000u;
constexpr qint64 kMaxDecodePixels = 16000000;

enum class ExportWriteStatus { Ok, Canceled, Failed };

using ProgressFn = std::function<void(double)>;
using CancelFn = std::function<bool()>;

void reportProgress(const ProgressFn &progress, double value)
{
    if (progress) {
        progress(value);
    }
}

bool isCanceled(const CancelFn &canceled)
{
    return canceled && canceled();
}

void removeIfExists(const QString &path)
{
    QFile::remove(path);
}

bool writeBytes(QFile &file, const QByteArray &data)
{
    return file.write(data) == data.size();
}

bool writeFourCc(QFile &file, const char *fourCc)
{
    return writeBytes(file, QByteArray(fourCc, 4));
}

bool writeU16Le(QFile &file, quint16 value)
{
    char buffer[2];
    qToLittleEndian(value, buffer);
    return file.write(buffer, 2) == 2;
}

bool writeI16Le(QFile &file, qint16 value)
{
    char buffer[2];
    qToLittleEndian(value, buffer);
    return file.write(buffer, 2) == 2;
}

bool writeU32Le(QFile &file, quint32 value)
{
    char buffer[4];
    qToLittleEndian(value, buffer);
    return file.write(buffer, 4) == 4;
}

bool writeI32Le(QFile &file, qint32 value)
{
    char buffer[4];
    qToLittleEndian(value, buffer);
    return file.write(buffer, 4) == 4;
}

bool writeU32Be(QFile &file, quint32 value)
{
    char buffer[4];
    qToBigEndian(value, buffer);
    return file.write(buffer, 4) == 4;
}

bool patchU32Le(QFile &file, qint64 position, quint32 value)
{
    const qint64 end = file.pos();
    if (!file.seek(position) || !writeU32Le(file, value)) {
        return false;
    }
    return file.seek(end);
}

bool patchU32Be(QFile &file, qint64 position, quint32 value)
{
    const qint64 end = file.pos();
    if (!file.seek(position) || !writeU32Be(file, value)) {
        return false;
    }
    return file.seek(end);
}

bool writeAviChunkSize(QFile &file, qint64 sizePosition)
{
    const qint64 end = file.pos();
    if (end < sizePosition + 4) {
        return false;
    }
    return patchU32Le(file, sizePosition, static_cast<quint32>(end - (sizePosition + 4)));
}

struct ExportPaths {
    QString fullPath;
    QString tempPath;
};

bool resolveExportPath(const SessionRecordingFile &recording, const QString &outputPath,
                       const QString &extension, ExportPaths &paths, RecordingExportResult &failure)
{
    if (outputPath.trimmed().isEmpty()) {
        failure = RecordingExportResult::fail(QStringLiteral("Choose an output file."));
        return false;
    }
    const QString rawFullPath = QDir::cleanPath(QFileInfo(outputPath.trimmed()).absoluteFilePath());
    const QString recordingFullPath = QDir::cleanPath(QFileInfo(recording.filePath()).absoluteFilePath());
    if (rawFullPath == recordingFullPath) {
        failure = RecordingExportResult::fail(
            QStringLiteral("Choose a different output file from the original recording."),
            rawFullPath);
        return false;
    }
    QString fullPath = rawFullPath;
    if (!fullPath.endsWith(extension, Qt::CaseInsensitive)) {
        fullPath += extension;
    }
    const QString parent = QFileInfo(fullPath).absolutePath();
    if (parent.isEmpty()) {
        failure = RecordingExportResult::fail(QStringLiteral("The output path is not valid."),
                                              fullPath);
        return false;
    }
    paths.fullPath = fullPath;
    paths.tempPath = fullPath + QStringLiteral(".part");
    return true;
}

using ExportWriter = std::function<ExportWriteStatus(QFile &file, QString &detail)>;

RecordingExportResult runExport(const SessionRecordingFile &recording, const QString &outputPath,
                                const QString &extension, const ProgressFn &progress,
                                const CancelFn &canceled, const ExportWriter &writer)
{
    ExportPaths paths;
    RecordingExportResult failure;
    if (!resolveExportPath(recording, outputPath, extension, paths, failure)) {
        return failure;
    }
    const QString parent = QFileInfo(paths.fullPath).absolutePath();
    if (!QDir().mkpath(parent)) {
        return RecordingExportResult::fail(
            QStringLiteral("Could not export the recording: could not create the output folder."),
            paths.fullPath);
    }
    if (isCanceled(canceled)) {
        return RecordingExportResult::cancelled(paths.fullPath);
    }

    QFile file(paths.tempPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        removeIfExists(paths.tempPath);
        return RecordingExportResult::fail(
            QStringLiteral("Could not export the recording: %1").arg(file.errorString()),
            paths.fullPath);
    }
    QString detail;
    const ExportWriteStatus status = writer(file, detail);
    if (status != ExportWriteStatus::Ok) {
        file.close();
        removeIfExists(paths.tempPath);
        if (status == ExportWriteStatus::Canceled) {
            return RecordingExportResult::cancelled(paths.fullPath);
        }
        return RecordingExportResult::fail(
            QStringLiteral("Could not export the recording: %1")
                .arg(detail.isEmpty() ? QStringLiteral("unknown error") : detail),
            paths.fullPath);
    }
    if (!file.flush()) {
        detail = file.errorString();
        file.close();
        removeIfExists(paths.tempPath);
        return RecordingExportResult::fail(
            QStringLiteral("Could not export the recording: %1").arg(detail), paths.fullPath);
    }
    file.close();
    if (isCanceled(canceled)) {
        removeIfExists(paths.tempPath);
        return RecordingExportResult::cancelled(paths.fullPath);
    }
    const QByteArray tempBytes = QFile::encodeName(paths.tempPath);
    const QByteArray finalBytes = QFile::encodeName(paths.fullPath);
    if (std::rename(tempBytes.constData(), finalBytes.constData()) != 0) {
        const QString detailMessage = QString::fromLocal8Bit(std::strerror(errno));
        removeIfExists(paths.tempPath);
        return RecordingExportResult::fail(
            QStringLiteral("Could not export the recording: %1").arg(detailMessage), paths.fullPath);
    }
    const qint64 size = QFileInfo(paths.fullPath).size();
    reportProgress(progress, 100.0);
    return RecordingExportResult::ok(paths.fullPath, recording.frames().size(), size);
}

quint32 computeMicrosecondsPerFrame(qint64 durationMs, int frameCount)
{
    if (durationMs <= 0 || frameCount <= 0) {
        return kDefaultMicrosecondsPerFrame;
    }
    const double micros = std::nearbyint(durationMs * 1000.0 / frameCount);
    const qint64 clamped = qBound<qint64>(1, static_cast<qint64>(micros), qint64(1000000));
    return static_cast<quint32>(clamped);
}

class BoxWriter {
public:
    QByteArray bytes;

    void box(const char *type, const std::function<void(BoxWriter &)> &body)
    {
        BoxWriter child;
        body(child);
        u32(static_cast<quint32>(8 + child.bytes.size()));
        fourcc(type);
        bytes.append(child.bytes);
    }

    void fourcc(const char *value) { bytes.append(value, 4); }
    void u8(quint8 value) { bytes.append(static_cast<char>(value)); }

    void u16(quint16 value)
    {
        char buffer[2];
        qToBigEndian(value, buffer);
        bytes.append(buffer, 2);
    }

    void u32(quint32 value)
    {
        char buffer[4];
        qToBigEndian(value, buffer);
        bytes.append(buffer, 4);
    }

    void raw(const QByteArray &data) { bytes.append(data); }

    void zeros(int count) { bytes.append(QByteArray(count, '\0')); }
};

void writeMatrix(BoxWriter &writer)
{
    writer.u32(0x00010000u);
    writer.u32(0);
    writer.u32(0);
    writer.u32(0);
    writer.u32(0x00010000u);
    writer.u32(0);
    writer.u32(0);
    writer.u32(0);
    writer.u32(0x40000000u);
}

bool writeAviHeader(QFile &file, quint32 microsPerFrame, quint32 maxBytesPerSecond, int frameCount,
                    quint32 maxFrameBytes, int width, int height)
{
    if (!writeFourCc(file, "avih") || !writeU32Le(file, 56)) {
        return false;
    }
    const quint32 safeWidth = static_cast<quint32>(qBound(0, width, 65535));
    const quint32 safeHeight = static_cast<quint32>(qBound(0, height, 65535));
    return writeU32Le(file, microsPerFrame) && writeU32Le(file, maxBytesPerSecond)
        && writeU32Le(file, 0) && writeU32Le(file, kAviIndexFlag)
        && writeU32Le(file, static_cast<quint32>(frameCount)) && writeU32Le(file, 0)
        && writeU32Le(file, 1) && writeU32Le(file, maxFrameBytes)
        && writeU32Le(file, safeWidth) && writeU32Le(file, safeHeight)
        && writeU32Le(file, 0) && writeU32Le(file, 0) && writeU32Le(file, 0)
        && writeU32Le(file, 0);
}

bool writeAviStreamHeader(QFile &file, quint32 microsPerFrame, int frameCount,
                          quint32 maxFrameBytes, int width, int height)
{
    if (!writeFourCc(file, "strh") || !writeU32Le(file, 56)) {
        return false;
    }
    const qint16 safeWidth = static_cast<qint16>(qBound(0, width, 32767));
    const qint16 safeHeight = static_cast<qint16>(qBound(0, height, 32767));
    return writeFourCc(file, "vids") && writeFourCc(file, "MJPG") && writeU32Le(file, 0)
        && writeU16Le(file, 0) && writeU16Le(file, 0) && writeU32Le(file, 0)
        && writeU32Le(file, microsPerFrame) && writeU32Le(file, 1000000u) && writeU32Le(file, 0)
        && writeU32Le(file, static_cast<quint32>(frameCount))
        && writeU32Le(file, maxFrameBytes) && writeU32Le(file, 0xFFFFFFFFu) && writeU32Le(file, 0)
        && writeI16Le(file, 0) && writeI16Le(file, 0) && writeI16Le(file, safeWidth)
        && writeI16Le(file, safeHeight);
}

bool writeAviStreamFormat(QFile &file, int width, int height)
{
    if (!writeFourCc(file, "strf") || !writeU32Le(file, 40)) {
        return false;
    }
    const qint64 imageBytes = qMax<qint64>(0, width) * qMax<qint64>(0, height) * 3;
    const quint32 sizeImage = static_cast<quint32>(
        qMin<qint64>(imageBytes, std::numeric_limits<quint32>::max()));
    return writeU32Le(file, 40) && writeI32Le(file, width) && writeI32Le(file, height)
        && writeU16Le(file, 1) && writeU16Le(file, 24) && writeFourCc(file, "MJPG")
        && writeU32Le(file, sizeImage) && writeI32Le(file, 0) && writeI32Le(file, 0)
        && writeU32Le(file, 0) && writeU32Le(file, 0);
}

ExportWriteStatus writeAvi(const SessionRecordingFile &recording, QFile &file,
                           const ProgressFn &progress, const CancelFn &canceled, QString &detail)
{
    const QList<SessionRecordingFrameInfo> &frames = recording.frames();
    const SessionRecordingFrameInfo &first = frames.first();
    const int width = first.width;
    const int height = first.height;
    quint32 maxFrameBytes = 0;
    for (const SessionRecordingFrameInfo &frame : frames) {
        maxFrameBytes = qMax(maxFrameBytes, static_cast<quint32>(
            qMin<qint64>(frame.length, std::numeric_limits<qint32>::max())));
    }
    const quint32 microsPerFrame = computeMicrosecondsPerFrame(recording.durationMs(),
                                                               frames.size());
    const qint64 bytesPerSecond = static_cast<qint64>(maxFrameBytes) * 1000000LL
        / qMax<qint64>(1, static_cast<qint64>(microsPerFrame));
    const quint32 maxBytesPerSecond = static_cast<quint32>(
        qMin<qint64>(bytesPerSecond, std::numeric_limits<quint32>::max()));

    if (!writeFourCc(file, "RIFF") || !writeU32Le(file, 0) || !writeFourCc(file, "AVI ")
        || !writeFourCc(file, "LIST") || !writeU32Le(file, 0) || !writeFourCc(file, "hdrl")) {
        detail = file.errorString();
        return ExportWriteStatus::Failed;
    }
    const qint64 hdrlSizePosition = file.pos() - 8;
    if (!writeAviHeader(file, microsPerFrame, maxBytesPerSecond, frames.size(), maxFrameBytes, width,
                        height)
        || !writeAviStreamHeader(file, microsPerFrame, frames.size(), maxFrameBytes, width,
                                 height)
        || !writeAviStreamFormat(file, width, height) || !writeAviChunkSize(file, hdrlSizePosition)) {
        detail = file.errorString().isEmpty() ? QStringLiteral("could not write the AVI header.")
                                              : file.errorString();
        return ExportWriteStatus::Failed;
    }

    if (!writeFourCc(file, "LIST") || !writeU32Le(file, 0) || !writeFourCc(file, "movi")) {
        detail = file.errorString();
        return ExportWriteStatus::Failed;
    }
    const qint64 moviSizePosition = file.pos() - 8;
    const qint64 moviDataStart = file.pos();
    QList<QPair<quint32, quint32>> index;
    index.reserve(frames.size());
    for (int i = 0; i < frames.size(); ++i) {
        if (isCanceled(canceled)) {
            return ExportWriteStatus::Canceled;
        }
        QByteArray data;
        QString readError;
        if (!recording.readFrameData(i, data, &readError)) {
            detail = readError.isEmpty() ? QStringLiteral("The frame could not be read.") : readError;
            return ExportWriteStatus::Failed;
        }
        if (data.isEmpty() || data.size() > SessionRecordingConstants::kMaxFrameBytes) {
            detail = QStringLiteral("A recording frame is not valid.");
            return ExportWriteStatus::Failed;
        }
        const qint64 chunkPosition = file.pos();
        const quint32 offset = static_cast<quint32>(chunkPosition - moviDataStart + 4);
        if (!writeFourCc(file, "00dc") || !writeU32Le(file, static_cast<quint32>(data.size()))
            || !writeBytes(file, data)) {
            detail = file.errorString();
            return ExportWriteStatus::Failed;
        }
        if ((data.size() & 1) != 0) {
            const char pad = 0;
            if (file.write(&pad, 1) != 1) {
                detail = file.errorString();
                return ExportWriteStatus::Failed;
            }
        }
        index.append(qMakePair(offset, static_cast<quint32>(data.size())));
        reportProgress(progress, (i + 1) * 100.0 / frames.size());
    }
    if (!writeAviChunkSize(file, moviSizePosition)) {
        detail = file.errorString();
        return ExportWriteStatus::Failed;
    }

    const qint64 indexSize = static_cast<qint64>(index.size()) * 16;
    if (!writeFourCc(file, "idx1") || !writeU32Le(file, static_cast<quint32>(indexSize))) {
        detail = file.errorString();
        return ExportWriteStatus::Failed;
    }
    for (const QPair<quint32, quint32> &entry : index) {
        if (!writeFourCc(file, "00dc") || !writeU32Le(file, kAviiKeyframe)
            || !writeU32Le(file, entry.first) || !writeU32Le(file, entry.second)) {
            detail = file.errorString();
            return ExportWriteStatus::Failed;
        }
    }
    if (!patchU32Le(file, 4, static_cast<quint32>(file.pos() - 8))) {
        detail = file.errorString();
        return ExportWriteStatus::Failed;
    }
    return ExportWriteStatus::Ok;
}

QList<int> computeSampleDurationsMs(const QList<SessionRecordingFrameInfo> &frames,
                                    qint64 durationMs)
{
    const int count = frames.size();
    QList<int> durations;
    durations.reserve(count);
    for (int i = 0; i < count; ++i) {
        qint64 delta = 0;
        if (count == 1) {
            delta = qMax<qint64>(1, durationMs);
        } else if (i < count - 1) {
            delta = frames.at(i + 1).timestampMs - frames.at(i).timestampMs;
        } else {
            delta = qMax<qint64>(1, durationMs - frames.at(i).timestampMs);
        }
        if (delta <= 0) {
            delta = i > 0 ? durations.at(i - 1) : 40;
        }
        if (delta > std::numeric_limits<int>::max()) {
            delta = std::numeric_limits<int>::max();
        }
        durations.append(static_cast<int>(qMax<qint64>(1, delta)));
    }
    return durations;
}

bool reencodeFrame(const QByteArray &data, int targetWidth, int targetHeight, int quality,
                   QByteArray &encoded, QString &detail)
{
    QBuffer input;
    input.setData(data);
    if (!input.open(QIODevice::ReadOnly)) {
        detail = QStringLiteral("A recording frame is not a valid JPEG image.");
        return false;
    }
    QImageReader reader(&input);
    reader.setDecideFormatFromContent(true);
    const QSize sourceSize = reader.size();
    if (!sourceSize.isValid() || sourceSize.width() <= 0 || sourceSize.height() <= 0) {
        detail = QStringLiteral("A recording frame is not a valid JPEG image.");
        return false;
    }
    const qint64 sourcePixels = static_cast<qint64>(sourceSize.width()) * sourceSize.height();
    if (sourcePixels > kMaxDecodePixels) {
        detail = QStringLiteral("A recording frame has invalid or oversized dimensions.");
        return false;
    }
    const QImage source = reader.read();
    if (source.isNull() || source.width() <= 0 || source.height() <= 0) {
        detail = QStringLiteral("A recording frame is not a valid JPEG image.");
        return false;
    }
    if (static_cast<qint64>(source.width()) * source.height() > kMaxDecodePixels) {
        detail = QStringLiteral("A recording frame has invalid or oversized dimensions.");
        return false;
    }
    QImage target = source;
    if (source.size() != QSize(targetWidth, targetHeight)) {
        target = source.scaled(targetWidth, targetHeight, Qt::IgnoreAspectRatio,
                               Qt::SmoothTransformation);
    }
    if (target.isNull() || target.width() != targetWidth || target.height() != targetHeight) {
        detail = QStringLiteral("Could not encode a recording frame.");
        return false;
    }
    QBuffer output;
    output.open(QIODevice::WriteOnly);
    QImageWriter writer(&output, "jpeg");
    writer.setQuality(qBound(1, quality, 100));
    if (!writer.write(target) || output.data().isEmpty()) {
        detail = QStringLiteral("Could not encode a recording frame.");
        return false;
    }
    encoded = output.data();
    return true;
}

ExportWriteStatus writeMov(const SessionRecordingFile &recording, const RecordingExportOptions &options,
                           QFile &file, const ProgressFn &progress, const CancelFn &canceled,
                           QString &detail)
{
    const QList<SessionRecordingFrameInfo> &frames = recording.frames();
    const SessionRecordingFrameInfo &first = frames.first();
    const std::pair<int, int> dimensions = RecordingMovExporter::targetDimensions(
        first.width, first.height, options);
    const int width = dimensions.first;
    const int height = dimensions.second;
    if (width <= 0 || height <= 0) {
        detail = QStringLiteral("A recording frame has invalid dimensions.");
        return ExportWriteStatus::Failed;
    }
    if (width > 65535 || height > 65535) {
        detail = QStringLiteral("The recording dimensions are too large for MOV export.");
        return ExportWriteStatus::Failed;
    }

    const QList<int> durations = computeSampleDurationsMs(frames, recording.durationMs());
    qint64 totalDuration = 0;
    for (int duration : durations) {
        totalDuration += duration;
    }
    const quint32 movieDuration = static_cast<quint32>(qBound<qint64>(
        1, totalDuration, static_cast<qint64>(std::numeric_limits<quint32>::max())));

    BoxWriter ftyp;
    ftyp.box("ftyp", [](BoxWriter &w) {
        w.fourcc("qt  ");
        w.u32(0);
        w.fourcc("qt  ");
        w.fourcc("isom");
    });
    if (!writeBytes(file, ftyp.bytes)) {
        detail = file.errorString();
        return ExportWriteStatus::Failed;
    }

    const qint64 mdatSizePosition = file.pos();
    if (!writeU32Be(file, 0) || !writeFourCc(file, "mdat")) {
        detail = file.errorString();
        return ExportWriteStatus::Failed;
    }
    const qint64 sampleDataOffset = file.pos();
    QList<quint32> sizes;
    sizes.reserve(frames.size());
    for (int i = 0; i < frames.size(); ++i) {
        if (isCanceled(canceled)) {
            return ExportWriteStatus::Canceled;
        }
        QByteArray data;
        QString readError;
        if (!recording.readFrameData(i, data, &readError)) {
            detail = readError.isEmpty() ? QStringLiteral("The frame could not be read.") : readError;
            return ExportWriteStatus::Failed;
        }
        if (data.isEmpty() || data.size() > SessionRecordingConstants::kMaxFrameBytes) {
            detail = QStringLiteral("A recording frame is not valid.");
            return ExportWriteStatus::Failed;
        }
        if (options.reencode()) {
            QByteArray encoded;
            if (!reencodeFrame(data, width, height, options.jpegQuality, encoded, detail)) {
                return ExportWriteStatus::Failed;
            }
            data = encoded;
        }
        if (!writeBytes(file, data)) {
            detail = file.errorString();
            return ExportWriteStatus::Failed;
        }
        sizes.append(static_cast<quint32>(data.size()));
        reportProgress(progress, (i + 1) * 100.0 / frames.size());
    }
    if (!patchU32Be(file, mdatSizePosition, static_cast<quint32>(file.pos() - mdatSizePosition))) {
        detail = file.errorString();
        return ExportWriteStatus::Failed;
    }

    BoxWriter moov;
    moov.box("moov", [&](BoxWriter &m) {
        m.box("mvhd", [&](BoxWriter &w) {
            w.u32(0);
            w.u32(0);
            w.u32(0);
            w.u32(1000);
            w.u32(movieDuration);
            w.u32(0x00010000u);
            w.u16(0x0100);
            w.u16(0);
            w.u32(0);
            w.u32(0);
            writeMatrix(w);
            for (int i = 0; i < 6; ++i) {
                w.u32(0);
            }
            w.u32(2);
        });
        m.box("trak", [&](BoxWriter &t) {
            t.box("tkhd", [&](BoxWriter &w) {
                w.u32(0x00000007u);
                w.u32(0);
                w.u32(0);
                w.u32(1);
                w.u32(0);
                w.u32(movieDuration);
                w.u32(0);
                w.u32(0);
                w.u16(0);
                w.u16(0);
                w.u16(0);
                w.u16(0);
                writeMatrix(w);
                w.u32(static_cast<quint32>(width) << 16);
                w.u32(static_cast<quint32>(height) << 16);
            });
            t.box("mdia", [&](BoxWriter &md) {
                md.box("mdhd", [&](BoxWriter &w) {
                    w.u32(0);
                    w.u32(0);
                    w.u32(0);
                    w.u32(1000);
                    w.u32(movieDuration);
                    w.u16(0x55C4);
                    w.u16(0);
                });
                md.box("hdlr", [&](BoxWriter &w) {
                    w.u32(0);
                    w.u32(0);
                    w.fourcc("vide");
                    w.u32(0);
                    w.u32(0);
                    w.u32(0);
                    w.raw(QByteArray("VideoHandler\0", 13));
                });
                md.box("minf", [&](BoxWriter &n) {
                    n.box("vmhd", [&](BoxWriter &w) {
                        w.u32(1);
                        w.u16(0);
                        w.u16(0);
                        w.u16(0);
                        w.u16(0);
                    });
                    n.box("dinf", [&](BoxWriter &d) {
                        d.box("dref", [&](BoxWriter &r) {
                            r.u32(0);
                            r.u32(1);
                            r.box("url ", [](BoxWriter &u) { u.u32(1); });
                        });
                    });
                    n.box("stbl", [&](BoxWriter &b) {
                        b.box("stsd", [&](BoxWriter &s) {
                            s.u32(0);
                            s.u32(1);
                            s.box("jpeg", [&](BoxWriter &e) {
                                e.zeros(6);
                                e.u16(1);
                                e.u16(0);
                                e.u16(0);
                                e.u32(0);
                                e.u32(0);
                                e.u32(0);
                                e.u16(static_cast<quint16>(width));
                                e.u16(static_cast<quint16>(height));
                                e.u32(0x00480000u);
                                e.u32(0x00480000u);
                                e.u32(0);
                                e.u16(1);
                                const QByteArray name("Drishti Remote");
                                e.u8(static_cast<quint8>(name.size()));
                                e.raw(name);
                                e.zeros(31 - name.size());
                                e.u16(24);
                                e.u16(0xFFFF);
                            });
                        });
                        b.box("stts", [&](BoxWriter &s) {
                            QList<QPair<quint32, quint32>> runs;
                            for (int duration : durations) {
                                const quint32 delta = static_cast<quint32>(qMax(1, duration));
                                if (!runs.isEmpty() && runs.last().second == delta) {
                                    runs.last().first += 1;
                                } else {
                                    runs.append(qMakePair(1u, delta));
                                }
                            }
                            s.u32(0);
                            s.u32(static_cast<quint32>(runs.size()));
                            for (const QPair<quint32, quint32> &run : runs) {
                                s.u32(run.first);
                                s.u32(run.second);
                            }
                        });
                        b.box("stsc", [&](BoxWriter &s) {
                            s.u32(0);
                            s.u32(1);
                            s.u32(1);
                            s.u32(static_cast<quint32>(frames.size()));
                            s.u32(1);
                        });
                        b.box("stsz", [&](BoxWriter &s) {
                            s.u32(0);
                            s.u32(0);
                            s.u32(static_cast<quint32>(sizes.size()));
                            for (quint32 size : sizes) {
                                s.u32(size);
                            }
                        });
                        b.box("stco", [&](BoxWriter &s) {
                            s.u32(0);
                            s.u32(1);
                            s.u32(static_cast<quint32>(sampleDataOffset));
                        });
                    });
                });
            });
        });
    });
    if (!writeBytes(file, moov.bytes) || !file.flush()) {
        detail = file.errorString();
        return ExportWriteStatus::Failed;
    }
    return ExportWriteStatus::Ok;
}

} // namespace

QString RecordingAviExporter::ensureExtension(const QString &path)
{
    static const QString extension = QStringLiteral(".avi");
    return path.endsWith(extension, Qt::CaseInsensitive) ? path : path + extension;
}

RecordingExportResult RecordingAviExporter::exportFile(const QString &recordingPath,
                                                       const QString &outputPath,
                                                       const std::function<void(double)> &progress,
                                                       const std::function<bool()> &isCanceled)
{
    SessionRecordingFile recording;
    QString error;
    if (!recording.open(recordingPath, &error)) {
        return RecordingExportResult::fail(
            error.isEmpty() ? QStringLiteral("Could not open the recording file.") : error);
    }
    return exportRecording(recording, outputPath, progress, isCanceled);
}

RecordingExportResult RecordingAviExporter::exportRecording(const SessionRecordingFile &recording,
                                                            const QString &outputPath,
                                                            const std::function<void(double)> &progress,
                                                            const std::function<bool()> &isCanceled)
{
    if (outputPath.trimmed().isEmpty()) {
        return RecordingExportResult::fail(QStringLiteral("Choose an output file."));
    }
    const QList<SessionRecordingFrameInfo> &frames = recording.frames();
    if (frames.isEmpty()) {
        return RecordingExportResult::fail(QStringLiteral("This recording has no frames to export."));
    }
    return runExport(recording, outputPath, QStringLiteral(".avi"), progress, isCanceled,
                     [&recording, &progress, &isCanceled](QFile &file, QString &detail) {
                         return writeAvi(recording, file, progress, isCanceled, detail);
                     });
}

QString RecordingMovExporter::ensureExtension(const QString &path)
{
    static const QString extension = QStringLiteral(".mov");
    return path.endsWith(extension, Qt::CaseInsensitive) ? path : path + extension;
}

std::pair<int, int> RecordingMovExporter::targetDimensions(int width, int height,
                                                           const RecordingExportOptions &options)
{
    if (width <= 0 || height <= 0) {
        return {0, 0};
    }
    if (!options.reencode()) {
        return {width, height};
    }
    const int longest = qMax(width, height);
    const double scale = longest > options.maxDimension
        ? options.maxDimension / static_cast<double>(longest)
        : 1.0;
    const auto makeEven = [](int value) { return value & ~1; };
    const int scaledWidth = makeEven(qMax(2, static_cast<int>(std::nearbyint(width * scale))));
    const int scaledHeight = makeEven(qMax(2, static_cast<int>(std::nearbyint(height * scale))));
    return {scaledWidth, scaledHeight};
}

RecordingExportResult RecordingMovExporter::exportFile(const QString &recordingPath,
                                                       const QString &outputPath,
                                                       const RecordingExportOptions &options,
                                                       const std::function<void(double)> &progress,
                                                       const std::function<bool()> &isCanceled)
{
    SessionRecordingFile recording;
    QString error;
    if (!recording.open(recordingPath, &error)) {
        return RecordingExportResult::fail(
            error.isEmpty() ? QStringLiteral("Could not open the recording file.") : error);
    }
    return exportRecording(recording, outputPath, options, progress, isCanceled);
}

RecordingExportResult RecordingMovExporter::exportRecording(const SessionRecordingFile &recording,
                                                            const QString &outputPath,
                                                            const RecordingExportOptions &options,
                                                            const std::function<void(double)> &progress,
                                                            const std::function<bool()> &isCanceled)
{
    if (outputPath.trimmed().isEmpty()) {
        return RecordingExportResult::fail(QStringLiteral("Choose an output file."));
    }
    const QList<SessionRecordingFrameInfo> &frames = recording.frames();
    if (frames.isEmpty()) {
        return RecordingExportResult::fail(QStringLiteral("This recording has no frames to export."));
    }
    if (options.jpegQuality < 1 || options.jpegQuality > 100) {
        return RecordingExportResult::fail(QStringLiteral("Choose a JPEG quality between 1 and 100."));
    }
    return runExport(recording, outputPath, QStringLiteral(".mov"), progress, isCanceled,
                     [&recording, &options, &progress, &isCanceled](QFile &file, QString &detail) {
                         return writeMov(recording, options, file, progress, isCanceled, detail);
                     });
}

} // namespace drishti
