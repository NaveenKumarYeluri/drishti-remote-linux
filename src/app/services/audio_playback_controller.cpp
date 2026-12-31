#include "app/services/audio_playback_controller.h"

#include "core/protocol/rules.h"

namespace drishti {

ViewerAudioController::ViewerAudioController(std::unique_ptr<IAudioPlayback> playback, bool supported,
                                             QObject *parent)
    : QObject(parent)
    , m_playback(std::move(playback))
    , m_supported(supported)
{
}

ViewerAudioController::~ViewerAudioController()
{
    m_disposed = true;
    stop();
}

QString ViewerAudioController::buttonText() const
{
    return m_muted ? tr("Unmute") : tr("Mute");
}

QString ViewerAudioController::buttonToolTip() const
{
    return m_muted ? tr("Unmute the remote PC's system audio")
                   : tr("Mute the remote PC's system audio");
}

void ViewerAudioController::toggleMute()
{
    if (!m_supported || m_disposed) {
        return;
    }
    m_muted = !m_muted;
    emit mutedChanged(m_muted);
    if (!m_playback) {
        return;
    }
    try {
        m_playback->setVolume(m_muted ? AudioRules::kMinVolume : AudioRules::kDefaultVolume);
    } catch (...) {
        // Playback failures are best effort.
    }
}

void ViewerAudioController::onAudioChunk(const QByteArray &pcm)
{
    if (m_disposed || !m_supported || !AudioRules::isValidChunk(pcm)) {
        return;
    }
    if (m_muted) {
        return;
    }
    if (!m_playback) {
        if (!m_startFailed) {
            m_startFailed = true;
            emit playbackUnavailable();
        }
        return;
    }
    if (!m_started && !m_startFailed) {
        try {
            m_playback->setVolume(AudioRules::kDefaultVolume);
        } catch (...) {
            // ignored
        }
        bool started = false;
        try {
            started = m_playback->start();
        } catch (...) {
            started = false;
        }
        if (started) {
            m_started = true;
        } else {
            m_startFailed = true;
            emit playbackUnavailable();
            return;
        }
    }
    if (!m_started) {
        return;
    }
    try {
        m_playback->addPcm(pcm);
    } catch (...) {
        // Playback failures are best effort.
    }
}

void ViewerAudioController::stop()
{
    if (!m_started || !m_playback) {
        m_started = false;
        return;
    }
    m_started = false;
    try {
        m_playback->stop();
    } catch (...) {
        // ignored
    }
}

} // namespace drishti
