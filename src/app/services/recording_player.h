#pragma once

#include "app/services/session_recording.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QImage>
#include <QObject>
#include <QString>
#include <QTimer>

#include <memory>

namespace drishti {

struct RecordingDecodeState;

/// Drives playback of a .drishtirec session recording: validates the file, exposes
/// play/pause/seek state for headless tests, and decodes video frames on a coalesced worker.
class RecordingPlayer : public QObject {
    Q_OBJECT

public:
    explicit RecordingPlayer(const QString &filePath, QObject *parent = nullptr);
    ~RecordingPlayer() override;

    bool isOpen() const { return m_open; }
    QString errorMessage() const { return m_error; }
    QString filePath() const { return m_recording.filePath(); }
    const SessionRecordingFile &recording() const { return m_recording; }

    QString windowTitle() const;
    QString headerTitle() const;
    QString headerSubtitle() const;
    qint64 durationMs() const { return m_recording.durationMs(); }
    qint64 positionMs() const { return m_positionMs; }
    QString positionText() const;
    bool isPlaying() const { return m_playing; }
    QString playPauseButtonText() const;
    int frameCount() const { return m_recording.frames().size(); }
    int currentFrameIndex() const { return m_currentFrameIndex; }
    QString frameInfoText() const;

    void setPositionMs(qint64 value);
    void advance(qint64 deltaMs);
    void togglePlay();
    void play();
    void pause();
    void dispose();

signals:
    void positionChanged(qint64 positionMs);
    void playingChanged(bool playing);
    void frameChanged(int index);
    void frameDecoded(const QImage &image);

private slots:
    void onTimerTick();
    void onDecodeFinished();

private:
    void updateFrameForPosition();
    void requestDecode(int index);
    void decodeNext();

    SessionRecordingFile m_recording;
    bool m_open = false;
    QString m_error;
    qint64 m_positionMs = 0;
    int m_currentFrameIndex = -1;
    bool m_playing = false;
    bool m_disposed = false;
    QTimer m_timer;
    QElapsedTimer m_tickClock;
    QFutureWatcher<QImage> m_decoder;
    std::shared_ptr<RecordingDecodeState> m_decodeState;
};

} // namespace drishti
