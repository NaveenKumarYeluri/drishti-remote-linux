#include "app/services/recording_player.h"

#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QtConcurrentRun>

#include <limits>

namespace drishti {

struct RecordingDecodeState {
    QMutex mutex;
    SessionRecordingFile recording;
    int pendingIndex = -1;
    bool decodeRunning = false;
    bool disposed = false;
};

RecordingPlayer::RecordingPlayer(const QString &filePath, QObject *parent)
    : QObject(parent)
{
    m_timer.setInterval(50);
    connect(&m_timer, &QTimer::timeout, this, &RecordingPlayer::onTimerTick);
    connect(&m_decoder, &QFutureWatcher<QImage>::finished, this, &RecordingPlayer::onDecodeFinished);

    m_open = m_recording.open(filePath, &m_error);
    if (!m_open) {
        if (m_error.isEmpty()) {
            m_error = tr("Could not open the recording file.");
        }
        return;
    }
    m_decodeState = std::make_shared<RecordingDecodeState>();
    m_decodeState->recording = m_recording;
    updateFrameForPosition();
}

RecordingPlayer::~RecordingPlayer()
{
    dispose();
}

QString RecordingPlayer::windowTitle() const
{
    return tr("Recording \u2014 %1").arg(QFileInfo(m_recording.filePath()).fileName());
}

QString RecordingPlayer::headerTitle() const
{
    const QString hostName = m_recording.metadata().hostName.trimmed();
    return hostName.isEmpty() ? tr("Session recording") : hostName;
}

QString RecordingPlayer::headerSubtitle() const
{
    const QDateTime started = m_recording.metadata().startedUtc;
    const QString dateText = started.isValid()
        ? started.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"))
        : tr("Unknown date");
    return QStringLiteral("%1 \u00B7 %2 frames \u00B7 %3")
        .arg(dateText)
        .arg(m_recording.frames().size())
        .arg(formatRecordingTime(m_recording.durationMs()));
}

QString RecordingPlayer::positionText() const
{
    return QStringLiteral("%1 / %2")
        .arg(formatRecordingTime(m_positionMs), formatRecordingTime(m_recording.durationMs()));
}

QString RecordingPlayer::playPauseButtonText() const
{
    return m_playing ? tr("Pause") : tr("Play");
}

QString RecordingPlayer::frameInfoText() const
{
    const QList<SessionRecordingFrameInfo> &frames = m_recording.frames();
    if (m_currentFrameIndex < 0 || m_currentFrameIndex >= frames.size()) {
        return {};
    }
    const SessionRecordingFrameInfo &frame = frames.at(m_currentFrameIndex);
    return QStringLiteral("%1\u00D7%2").arg(frame.width).arg(frame.height);
}

void RecordingPlayer::setPositionMs(qint64 value)
{
    if (!m_open) {
        return;
    }
    const qint64 maximum = qMax<qint64>(0, m_recording.durationMs());
    const qint64 clamped = qBound<qint64>(0, value, maximum);
    if (clamped == m_positionMs) {
        return;
    }
    m_positionMs = clamped;
    emit positionChanged(m_positionMs);
    updateFrameForPosition();
}

void RecordingPlayer::advance(qint64 deltaMs)
{
    if (!m_playing || m_disposed) {
        return;
    }
    const qint64 next = m_positionMs + qMax<qint64>(0, deltaMs);
    if (next >= m_recording.durationMs()) {
        setPositionMs(m_recording.durationMs());
        pause();
        return;
    }
    setPositionMs(next);
}

void RecordingPlayer::togglePlay()
{
    if (m_playing) {
        pause();
    } else {
        play();
    }
}

void RecordingPlayer::play()
{
    if (!m_open || m_disposed || m_playing || m_recording.frames().isEmpty()) {
        return;
    }
    if (m_positionMs >= m_recording.durationMs()) {
        setPositionMs(0);
    }
    m_playing = true;
    m_tickClock.start();
    m_timer.start();
    emit playingChanged(true);
}

void RecordingPlayer::pause()
{
    if (!m_playing) {
        return;
    }
    m_playing = false;
    m_timer.stop();
    emit playingChanged(false);
}

void RecordingPlayer::dispose()
{
    if (m_disposed) {
        return;
    }
    m_disposed = true;
    m_timer.stop();
    m_playing = false;
    if (m_decodeState) {
        QMutexLocker locker(&m_decodeState->mutex);
        m_decodeState->disposed = true;
        m_decodeState->pendingIndex = -1;
    }
    if (m_decoder.isRunning()) {
        m_decoder.waitForFinished();
    }
}

void RecordingPlayer::onTimerTick()
{
    if (!m_playing || m_disposed) {
        return;
    }
    const qint64 elapsed = m_tickClock.isValid() ? m_tickClock.restart() : 0;
    advance(qBound<qint64>(0, elapsed, qint64(1000)));
}

void RecordingPlayer::updateFrameForPosition()
{
    const QList<SessionRecordingFrameInfo> &frames = m_recording.frames();
    if (frames.isEmpty()) {
        return;
    }
    int low = 0;
    int high = frames.size() - 1;
    int found = 0;
    while (low <= high) {
        const int mid = low + (high - low) / 2;
        if (frames.at(mid).timestampMs <= m_positionMs) {
            found = mid;
            low = mid + 1;
        } else {
            high = mid - 1;
        }
    }
    if (found == m_currentFrameIndex) {
        return;
    }
    m_currentFrameIndex = found;
    emit frameChanged(found);
    requestDecode(found);
}

void RecordingPlayer::requestDecode(int index)
{
    if (m_disposed || !m_decodeState) {
        return;
    }
    {
        QMutexLocker locker(&m_decodeState->mutex);
        m_decodeState->pendingIndex = index;
        if (m_decodeState->decodeRunning) {
            return;
        }
        m_decodeState->decodeRunning = true;
    }
    decodeNext();
}

void RecordingPlayer::decodeNext()
{
    if (m_disposed || !m_decodeState) {
        return;
    }
    int index = -1;
    {
        QMutexLocker locker(&m_decodeState->mutex);
        index = m_decodeState->pendingIndex;
        m_decodeState->pendingIndex = -1;
        if (index < 0 || m_decodeState->disposed) {
            m_decodeState->decodeRunning = false;
            return;
        }
    }
    const std::shared_ptr<RecordingDecodeState> state = m_decodeState;
    m_decoder.setFuture(QtConcurrent::run([state, index]() -> QImage {
        QByteArray data;
        if (!state->recording.readFrameData(index, data)) {
            return {};
        }
        QImage image;
        if (!image.loadFromData(data, "JPEG")) {
            return {};
        }
        return image;
    }));
}

void RecordingPlayer::onDecodeFinished()
{
    if (m_disposed || !m_decodeState) {
        return;
    }
    const QImage image = m_decoder.result();
    if (!image.isNull()) {
        emit frameDecoded(image);
    }
    bool havePending = false;
    {
        QMutexLocker locker(&m_decodeState->mutex);
        if (!m_disposed && !m_decodeState->disposed && m_decodeState->pendingIndex >= 0) {
            havePending = true;
        } else {
            m_decodeState->decodeRunning = false;
        }
    }
    if (havePending) {
        decodeNext();
    }
}

} // namespace drishti
