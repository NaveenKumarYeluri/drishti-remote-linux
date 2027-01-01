#pragma once

#include "app/services/session_recording.h"

#include <QObject>
#include <QString>

#include <memory>

namespace drishti {

/// Viewer-side local recording state: starts a .drishtirec recording, feeds incoming video
/// frames, reports user-facing notices, stops on the size/frame limits, and reports errors.
class ViewerRecordingController : public QObject {
    Q_OBJECT

public:
    explicit ViewerRecordingController(const QString &hostName, const QString &destinationDirectory,
                                       const QString &appVersion, QObject *parent = nullptr);
    ~ViewerRecordingController() override;

    bool isRecording() const { return m_recorder != nullptr; }
    QString currentFilePath() const;
    qint64 elapsedMs() const;
    QString elapsedText() const;
    QString buttonText() const;
    int frameCount() const;

    bool canStart(bool connected) const { return connected && !m_recorder; }

    void setElapsedProvider(SessionRecorder::ElapsedProvider provider);
    void setRecordingLimits(const SessionRecorderLimits &limits) { m_limits = limits; }

    bool start();
    void writeFrame(const VideoFramePacket &frame);
    QString stop();

signals:
    void recordingChanged(bool recording);
    void notice(const QString &text);

private:
    QString finishRecording();

    QString m_hostName;
    QString m_directory;
    QString m_appVersion;
    SessionRecorder::ElapsedProvider m_elapsedProvider;
    SessionRecorderLimits m_limits;
    std::unique_ptr<SessionRecorder> m_recorder;
    bool m_limitReached = false;
};

} // namespace drishti
