#include "app/services/session_recording.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QStandardPaths>
#include <QTimeZone>
#include <QUuid>
#include <QtEndian>

namespace drishti {

namespace {

constexpr qint64 kMaxAcceptedFileBytes = SessionRecordingConstants::kMaxFileBytes + 1024 * 1024;
constexpr int kFrameHeaderBytes = 1 + 8 + 4 + 4 + 4; // kind + timestamp + width + height + length
constexpr int kFooterBytes = 1 + 8 + 8 + 4;
constexpr int kFlushBufferBytes = 256 * 1024;
constexpr qint64 kFlushIntervalMs = 2000;
constexpr int kFlushFrameBytes = 512 * 1024;

QByteArray magicBytes()
{
    return QByteArray(SessionRecordingConstants::kMagic, 8);
}

QString appVersionFallback(const QString &value)
{
    const QString trimmed = value.trimmed();
    if (!trimmed.isEmpty()) {
        return trimmed;
    }
    const QString appVersion = QCoreApplication::applicationVersion();
    if (!appVersion.isEmpty()) {
        return appVersion;
    }
    return QStringLiteral(DRISHTI_VERSION);
}

void appendI32(QByteArray &out, qint32 value)
{
    char buffer[4];
    qToLittleEndian(value, buffer);
    out.append(buffer, 4);
}

void appendI64(QByteArray &out, qint64 value)
{
    char buffer[8];
    qToLittleEndian(value, buffer);
    out.append(buffer, 8);
}

bool readExact(QFile &file, qint64 length, QByteArray &out)
{
    if (length < 0) {
        return false;
    }
    out = file.read(length);
    return out.size() == length;
}

bool readByte(QFile &file, quint8 &value)
{
    char c = 0;
    if (file.read(&c, 1) != 1) {
        return false;
    }
    value = static_cast<quint8>(c);
    return true;
}

bool readI32(QFile &file, qint32 &value)
{
    QByteArray bytes;
    if (!readExact(file, 4, bytes)) {
        return false;
    }
    value = qFromLittleEndian<qint32>(reinterpret_cast<const uchar *>(bytes.constData()));
    return true;
}

bool readI64(QFile &file, qint64 &value)
{
    QByteArray bytes;
    if (!readExact(file, 8, bytes)) {
        return false;
    }
    value = qFromLittleEndian<qint64>(reinterpret_cast<const uchar *>(bytes.constData()));
    return true;
}

bool parseMetadata(const QByteArray &bytes, SessionRecordingMetadata &out, QString *errorMessage)
{
    const auto fail = [errorMessage](const QString &message) {
        if (errorMessage) {
            *errorMessage = message;
        }
        return false;
    };

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return fail(QStringLiteral("The recording metadata is not valid."));
    }
    const QJsonObject obj = doc.object();
    const QJsonValue formatValue = obj.value(QStringLiteral("format"));
    int format = SessionRecordingConstants::kFormatVersion;
    if (!formatValue.isUndefined()) {
        if (!formatValue.isDouble()) {
            return fail(QStringLiteral("The recording metadata is not valid."));
        }
        format = formatValue.toInt(SessionRecordingConstants::kFormatVersion);
    }

    SessionRecordingMetadata metadata;
    metadata.format = format;
    metadata.appVersion = obj.value(QStringLiteral("appVersion")).toString().trimmed();
    metadata.hostName = obj.value(QStringLiteral("hostName")).toString().trimmed();
    if (obj.contains(QStringLiteral("startedUtc"))) {
        const QJsonValue startedValue = obj.value(QStringLiteral("startedUtc"));
        if (!startedValue.isString()) {
            return fail(QStringLiteral("The recording metadata is not valid."));
        }
        QDateTime started = QDateTime::fromString(startedValue.toString(), Qt::ISODateWithMs);
        if (!started.isValid()) {
            started = QDateTime::fromString(startedValue.toString(), Qt::ISODate);
        }
        if (!started.isValid()) {
            return fail(QStringLiteral("The recording metadata is not valid."));
        }
        metadata.startedUtc = started.toUTC();
    }
    if (format != SessionRecordingConstants::kFormatVersion) {
        return fail(QStringLiteral("This recording was made by an unsupported version."));
    }
    out = metadata;
    return true;
}

QByteArray serializeMetadata(const SessionRecordingMetadata &metadata)
{
    QJsonObject obj;
    obj[QStringLiteral("format")] = metadata.format;
    obj[QStringLiteral("appVersion")] = metadata.appVersion;
    obj[QStringLiteral("hostName")] = metadata.hostName;
    obj[QStringLiteral("startedUtc")] = metadata.startedUtc.toUTC().toString(Qt::ISODateWithMs);
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

} // namespace

QString SessionRecordingConstants::defaultRecordingsDirectory()
{
    const QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (!videos.isEmpty()) {
        return videos + QStringLiteral("/DrishtiRemote/Recordings");
    }
    return QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
        + QStringLiteral("/Videos/DrishtiRemote/Recordings");
}

SessionRecordingWriteResult SessionRecordingWriteResult::written()
{
    return {};
}

SessionRecordingWriteResult SessionRecordingWriteResult::limitReached(const QString &message)
{
    return {SessionRecordingWriteStatus::LimitReached, message};
}

SessionRecordingWriteResult SessionRecordingWriteResult::failed(const QString &message)
{
    return {SessionRecordingWriteStatus::Failed, message};
}

QString formatRecordingTime(qint64 milliseconds)
{
    const qint64 totalSeconds = qMax<qint64>(0, milliseconds / 1000);
    return QStringLiteral("%1:%2")
        .arg(totalSeconds / 60)
        .arg(totalSeconds % 60, 2, 10, QLatin1Char('0'));
}

SessionRecorder::SessionRecorder(const QString &finalPath, const QString &tempPath, const QString &hostName,
                                 const QString &appVersion, const QDateTime &startedUtc,
                                 ElapsedProvider elapsedMilliseconds, const SessionRecorderLimits &limits)
    : m_filePath(finalPath)
    , m_tempPath(tempPath)
    , m_hostName(hostName)
    , m_appVersion(appVersion)
    , m_startedUtc(startedUtc)
    , m_elapsedProvider(std::move(elapsedMilliseconds))
    , m_limits(limits)
{
    if (!m_elapsedProvider) {
        m_timer.start();
    }
}

SessionRecorder::~SessionRecorder()
{
    if (!m_stopped) {
        stop();
    }
}

std::unique_ptr<SessionRecorder> SessionRecorder::start(const QString &hostName,
                                                        const QString &destinationDirectory,
                                                        const QString &appVersion,
                                                        const QDateTime &startedUtc,
                                                        ElapsedProvider elapsedMilliseconds,
                                                        const QString &filePath,
                                                        const SessionRecorderLimits &limits,
                                                        QString *errorMessage)
{
    const auto fail = [errorMessage](const QString &message) {
        if (errorMessage) {
            *errorMessage = message;
        }
        return std::unique_ptr<SessionRecorder>();
    };

    const QDateTime started = startedUtc.isValid() ? startedUtc.toUTC() : QDateTime::currentDateTimeUtc();
    QString finalPath;
    if (!filePath.trimmed().isEmpty()) {
        const QFileInfo info(filePath.trimmed());
        if (info.fileName().isEmpty()) {
            return fail(QStringLiteral("The recording file path is not valid."));
        }
        finalPath = ensureExtension(info.absoluteFilePath());
        const QString parent = QFileInfo(finalPath).absolutePath();
        if (parent.isEmpty() || !QDir().mkpath(parent)) {
            return fail(QStringLiteral("Could not create the recordings folder."));
        }
        if (QFileInfo::exists(finalPath)) {
            return fail(QStringLiteral("The recording file already exists."));
        }
    } else {
        const QString directory = destinationDirectory.trimmed().isEmpty()
            ? SessionRecordingConstants::defaultRecordingsDirectory()
            : destinationDirectory.trimmed();
        if (!QDir().mkpath(directory)) {
            return fail(QStringLiteral("Could not create the recordings folder."));
        }
        finalPath = createUniqueFilePath(directory, started);
    }

    const QString tempPath = finalPath + QString::fromLatin1(SessionRecordingConstants::kPartialExtension);
    auto recorder = std::unique_ptr<SessionRecorder>(new SessionRecorder(
        finalPath, tempPath, hostName.trimmed(), appVersionFallback(appVersion), started,
        std::move(elapsedMilliseconds), limits));
    if (!recorder->openAndWriteHeader(errorMessage)) {
        recorder->deletePartial();
        return {};
    }
    recorder->m_open = true;
    return recorder;
}

QString SessionRecorder::ensureExtension(const QString &path)
{
    const QString extension = QString::fromLatin1(SessionRecordingConstants::kFileExtension);
    return path.endsWith(extension, Qt::CaseInsensitive) ? path : path + extension;
}

QString SessionRecorder::createUniqueFilePath(const QString &directory, const QDateTime &startedUtc)
{
    const QDateTime local = (startedUtc.isValid() ? startedUtc : QDateTime::currentDateTimeUtc()).toLocalTime();
    const QString baseName = QStringLiteral("session-") + local.toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString extension = QString::fromLatin1(SessionRecordingConstants::kFileExtension);
    const QString partial = QString::fromLatin1(SessionRecordingConstants::kPartialExtension);
    for (int attempt = 1; attempt < 10000; ++attempt) {
        const QString suffix = attempt == 1 ? QString() : QStringLiteral("-%1").arg(attempt);
        const QString candidate = QDir(directory).filePath(baseName + suffix + extension);
        if (!QFileInfo::exists(candidate) && !QFileInfo::exists(candidate + partial)) {
            return candidate;
        }
    }
    QString unique = QUuid::createUuid().toString(QUuid::Id128);
    unique.remove(QLatin1Char('-'));
    return QDir(directory).filePath(baseName + QLatin1Char('-') + unique + extension);
}

qint64 SessionRecorder::elapsedMs() const
{
    if (m_elapsedProvider) {
        return qMax<qint64>(0, m_elapsedProvider());
    }
    return m_timer.isValid() ? qMax<qint64>(0, m_timer.elapsed()) : 0;
}

bool SessionRecorder::openAndWriteHeader(QString *errorMessage)
{
    m_file = std::make_unique<QFile>(m_tempPath);
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Could not create the recording file.");
        }
        m_file.reset();
        return false;
    }
    if (!writeHeader(errorMessage)) {
        closeFile();
        return false;
    }
    if (!flushBuffer()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("The recording could not be written to disk.");
        }
        closeFile();
        return false;
    }
    return true;
}

bool SessionRecorder::writeHeader(QString *errorMessage)
{
    SessionRecordingMetadata metadata;
    metadata.format = SessionRecordingConstants::kFormatVersion;
    metadata.appVersion = m_appVersion;
    metadata.hostName = m_hostName;
    metadata.startedUtc = m_startedUtc;
    const QByteArray json = serializeMetadata(metadata);
    if (json.size() > m_limits.maxMetadataBytes) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Recording metadata is too large.");
        }
        return false;
    }
    m_buffer.clear();
    m_buffer.append(magicBytes());
    m_buffer.append(static_cast<char>(SessionRecordingConstants::kRecordMetadata));
    appendI32(m_buffer, json.size());
    m_buffer.append(json);
    m_bytesWritten = 8 + 1 + 4 + json.size();
    return true;
}

bool SessionRecorder::flushBuffer()
{
    if (!m_file) {
        return false;
    }
    if (!m_buffer.isEmpty()) {
        const qint64 written = m_file->write(m_buffer);
        const bool complete = written == m_buffer.size();
        m_buffer.clear();
        if (!complete) {
            return false;
        }
    }
    return m_file->flush();
}

void SessionRecorder::closeFile()
{
    if (m_file) {
        if (m_file->isOpen()) {
            m_file->close();
        }
        m_file.reset();
    }
}

void SessionRecorder::deletePartial()
{
    if (!m_tempPath.isEmpty()) {
        QFile::remove(m_tempPath);
    }
}

SessionRecordingWriteResult SessionRecorder::writeFrame(const VideoFramePacket &frame)
{
    if (m_stopped) {
        return SessionRecordingWriteResult::failed(QStringLiteral("The recording is not active."));
    }
    if (m_failed) {
        return SessionRecordingWriteResult::failed(
            m_failure.isEmpty() ? QStringLiteral("The recording failed.") : m_failure);
    }
    if (!m_file || frame.data.isEmpty() || frame.data.size() > m_limits.maxFrameBytes
        || frame.width <= 0 || frame.height <= 0 || frame.width > 65535 || frame.height > 65535) {
        return SessionRecordingWriteResult::failed(QStringLiteral("The frame could not be recorded."));
    }
    if (m_frameCount >= m_limits.maxFrames) {
        return SessionRecordingWriteResult::limitReached(QStringLiteral("The recording reached its maximum length."));
    }
    const qint64 recordBytes = kFrameHeaderBytes + frame.data.size();
    if (m_bytesWritten + recordBytes + kFooterBytes > m_limits.maxFileBytes) {
        return SessionRecordingWriteResult::limitReached(
            QStringLiteral("The recording reached its maximum file size."));
    }

    const qint64 timestampMs = qMax(m_lastTimestampMs, elapsedMs());
    QByteArray record;
    record.reserve(kFrameHeaderBytes);
    record.append(static_cast<char>(SessionRecordingConstants::kRecordFrame));
    appendI64(record, timestampMs);
    appendI32(record, frame.width);
    appendI32(record, frame.height);
    appendI32(record, frame.data.size());
    m_buffer.append(record);
    m_buffer.append(frame.data);
    ++m_frameCount;
    m_lastTimestampMs = timestampMs;
    m_bytesWritten += recordBytes;

    bool ok = true;
    if (timestampMs - m_lastFlushMs >= kFlushIntervalMs || frame.data.size() >= kFlushFrameBytes
        || m_buffer.size() >= kFlushBufferBytes) {
        ok = flushBuffer();
        m_lastFlushMs = timestampMs;
    }
    if (!ok) {
        m_failed = true;
        m_failure = QStringLiteral("The recording could not be written to disk.");
        m_buffer.clear();
        return SessionRecordingWriteResult::failed(m_failure);
    }
    return SessionRecordingWriteResult::written();
}

SessionRecordingStopResult SessionRecorder::stop()
{
    if (m_stopped) {
        return m_stopResult;
    }
    m_stopped = true;
    m_stopResult = SessionRecordingStopResult{};
    m_stopResult.frameCount = m_frameCount;
    m_stopResult.durationMs = qMax(m_lastTimestampMs, elapsedMs());

    if (m_failed) {
        closeFile();
        deletePartial();
        m_stopResult.errorMessage = m_failure.isEmpty() ? QStringLiteral("The recording failed.") : m_failure;
        return m_stopResult;
    }
    if (m_frameCount == 0 || !m_file) {
        closeFile();
        deletePartial();
        return m_stopResult;
    }

    m_buffer.append(static_cast<char>(SessionRecordingConstants::kRecordFooter));
    appendI64(m_buffer, QDateTime::currentDateTimeUtc().toMSecsSinceEpoch());
    appendI64(m_buffer, m_stopResult.durationMs);
    appendI32(m_buffer, m_frameCount);
    const bool flushed = flushBuffer();
    closeFile();
    if (!flushed) {
        deletePartial();
        m_stopResult.errorMessage = QStringLiteral("The recording could not be saved.");
        return m_stopResult;
    }
    if (QFileInfo::exists(m_filePath) || !QFile::rename(m_tempPath, m_filePath)) {
        deletePartial();
        m_stopResult.errorMessage = QStringLiteral("The recording could not be saved.");
        return m_stopResult;
    }
    m_stopResult.saved = true;
    m_stopResult.filePath = m_filePath;
    m_stopResult.sizeBytes = QFileInfo(m_filePath).size();
    return m_stopResult;
}

bool SessionRecordingFile::open(const QString &filePath, QString *errorMessage)
{
    *this = SessionRecordingFile();
    const auto fail = [this, errorMessage](const QString &message) {
        m_open = false;
        if (errorMessage) {
            *errorMessage = message;
        }
        return false;
    };
    if (filePath.trimmed().isEmpty()) {
        return fail(QStringLiteral("A recording file path is required."));
    }
    const QString fullPath = QFileInfo(filePath.trimmed()).absoluteFilePath();
    QFile file(fullPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(QStringLiteral("Could not open the recording file."));
    }
    const qint64 fileLength = file.size();
    if (fileLength > kMaxAcceptedFileBytes) {
        return fail(QStringLiteral("The recording file is too large."));
    }
    QByteArray magic;
    if (!readExact(file, 8, magic) || magic != magicBytes()) {
        return fail(QStringLiteral("The file is not a Drishti Remote recording."));
    }
    quint8 kind = 0;
    if (!readByte(file, kind) || kind != SessionRecordingConstants::kRecordMetadata) {
        return fail(QStringLiteral("The recording metadata is missing."));
    }
    qint32 metadataLength = 0;
    if (!readI32(file, metadataLength) || metadataLength <= 0
        || metadataLength > SessionRecordingConstants::kMaxMetadataBytes) {
        return fail(QStringLiteral("The recording metadata is not valid."));
    }
    QByteArray metadataBytes;
    if (!readExact(file, metadataLength, metadataBytes)) {
        return fail(QStringLiteral("The recording is incomplete or damaged."));
    }
    SessionRecordingMetadata metadata;
    QString metadataError;
    if (!parseMetadata(metadataBytes, metadata, &metadataError)) {
        return fail(metadataError);
    }

    QList<SessionRecordingFrameInfo> frames;
    qint64 lastTimestampMs = 0;
    while (true) {
        quint8 recordKind = 0;
        if (!readByte(file, recordKind)) {
            return fail(QStringLiteral("The recording is incomplete or damaged (missing footer)."));
        }
        if (recordKind == SessionRecordingConstants::kRecordFooter) {
            qint64 endedUnixMs = 0;
            qint64 durationMs = 0;
            qint32 frameCount = 0;
            if (!readI64(file, endedUnixMs) || !readI64(file, durationMs) || !readI32(file, frameCount)) {
                return fail(QStringLiteral("The recording is incomplete or damaged."));
            }
            const qint64 lastFrameTimestamp = frames.isEmpty() ? qint64(0) : frames.last().timestampMs;
            if (frameCount != frames.size() || durationMs < 0 || durationMs < lastFrameTimestamp) {
                return fail(QStringLiteral("The recording footer is not valid."));
            }
            const QDateTime endedUtc = QDateTime::fromMSecsSinceEpoch(endedUnixMs, QTimeZone::utc());
            if (!endedUtc.isValid()) {
                return fail(QStringLiteral("The recording footer is not valid."));
            }
            char trailing = 0;
            const qint64 extra = file.read(&trailing, 1);
            if (extra < 0) {
                return fail(QStringLiteral("The recording is incomplete or damaged."));
            }
            if (extra > 0) {
                return fail(QStringLiteral("The recording contains unexpected trailing data."));
            }
            m_filePath = fullPath;
            m_metadata = metadata;
            m_frames = frames;
            m_endedUtc = endedUtc;
            m_durationMs = durationMs;
            m_sizeBytes = fileLength;
            m_open = true;
            return true;
        }
        if (recordKind != SessionRecordingConstants::kRecordFrame) {
            return fail(QStringLiteral("The recording contains an unknown record."));
        }
        if (frames.size() >= SessionRecordingConstants::kMaxFrames) {
            return fail(QStringLiteral("The recording contains too many frames."));
        }
        qint64 timestampMs = 0;
        qint32 width = 0;
        qint32 height = 0;
        qint32 dataLength = 0;
        if (!readI64(file, timestampMs) || !readI32(file, width) || !readI32(file, height)
            || !readI32(file, dataLength)) {
            return fail(QStringLiteral("The recording is incomplete or damaged."));
        }
        if (timestampMs < 0 || timestampMs < lastTimestampMs || width <= 0 || height <= 0 || width > 65535
            || height > 65535 || dataLength <= 0 || dataLength > SessionRecordingConstants::kMaxFrameBytes) {
            return fail(QStringLiteral("The recording contains an invalid frame header."));
        }
        const qint64 offset = file.pos();
        if (offset < 0 || offset + dataLength > fileLength) {
            return fail(QStringLiteral("The recording is incomplete or damaged."));
        }
        frames.append({timestampMs, width, height, offset, dataLength});
        lastTimestampMs = timestampMs;
        if (!file.seek(offset + dataLength)) {
            return fail(QStringLiteral("The recording is incomplete or damaged."));
        }
    }
}

bool SessionRecordingFile::tryReadSummary(const QString &filePath, SessionRecordingSummary &summary)
{
    if (filePath.trimmed().isEmpty()) {
        return false;
    }
    const QString fullPath = QFileInfo(filePath.trimmed()).absoluteFilePath();
    QFile file(fullPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const qint64 fileLength = file.size();
    if (fileLength < 8 + 1 + 4) {
        return false;
    }
    QByteArray magic;
    if (!readExact(file, 8, magic) || magic != magicBytes()) {
        return false;
    }
    quint8 kind = 0;
    if (!readByte(file, kind) || kind != SessionRecordingConstants::kRecordMetadata) {
        return false;
    }
    qint32 metadataLength = 0;
    if (!readI32(file, metadataLength) || metadataLength <= 0
        || metadataLength > SessionRecordingConstants::kMaxMetadataBytes) {
        return false;
    }
    QByteArray metadataBytes;
    if (!readExact(file, metadataLength, metadataBytes)) {
        return false;
    }
    SessionRecordingMetadata metadata;
    if (!parseMetadata(metadataBytes, metadata, nullptr)) {
        return false;
    }
    summary.filePath = fullPath;
    summary.fileName = QFileInfo(fullPath).fileName();
    summary.hostName = metadata.hostName.trimmed();
    summary.startedUtc = metadata.startedUtc;
    summary.sizeBytes = fileLength;
    return true;
}

bool SessionRecordingFile::readFrameData(int index, QByteArray &data, QString *errorMessage) const
{
    if (!m_open || index < 0 || index >= m_frames.size()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("The frame could not be read.");
        }
        return false;
    }
    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Could not open the recording file.");
        }
        return false;
    }
    const SessionRecordingFrameInfo &frame = m_frames.at(index);
    if (!file.seek(frame.offset) || !readExact(file, frame.length, data)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("The recording is incomplete or damaged.");
        }
        return false;
    }
    return true;
}

} // namespace drishti
