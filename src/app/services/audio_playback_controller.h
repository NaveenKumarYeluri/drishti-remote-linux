#pragma once

#include "core/platform/abstractions.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <memory>

namespace drishti {

/// Viewer-side audio playback state: validates incoming chunks, starts playback lazily on the
/// first chunk, handles Mute/Unmute via software volume, and reports a start failure once.
class ViewerAudioController : public QObject {
    Q_OBJECT

public:
    explicit ViewerAudioController(std::unique_ptr<IAudioPlayback> playback, bool supported,
                                   QObject *parent = nullptr);
    ~ViewerAudioController() override;

    bool isSupported() const { return m_supported; }
    bool isMuted() const { return m_muted; }
    QString buttonText() const;
    QString buttonToolTip() const;
    bool isPlaybackStarted() const { return m_started; }

    void toggleMute();
    void onAudioChunk(const QByteArray &pcm);
    void stop();

signals:
    void mutedChanged(bool muted);
    void playbackUnavailable();

private:
    std::unique_ptr<IAudioPlayback> m_playback;
    bool m_supported = false;
    bool m_muted = false;
    bool m_started = false;
    bool m_startFailed = false;
    bool m_disposed = false;
};

} // namespace drishti
