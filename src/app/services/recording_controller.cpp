#include "app/services/recording_controller.h"

#include <QDateTime>

namespace drishti {

ViewerRecordingController::ViewerRecordingController(const QString &hostName, const QString &destinationDirectory,
                                                     const QString &appVersion, QObject *parent)
    : QObject(parent)
    , m_hostName(hostName.trimmed())
    , m_directory(destinationDirectory.trimmed())
    , m_appVersion(appVersion.trimmed())
{
}

ViewerRecordingController::~ViewerRecordingController()
{
    if (m_recorder) {
        std::unique_ptr<SessionRecorder> recorder = std::move(m_recorder);
        recorder->stop();
    }
}

QString ViewerRecordingController::currentFilePath() const
{
    return m_recorder ? m_recorder->filePath() : QString();
}

qint64 ViewerRecordingController::elapsedMs() const
{
    return m_recorder ? m_recorder->elapsedMs() : 0;
}

QString ViewerRecordingController::elapsedText() const
{
    if (!m_recorder) {
        return {};
    }
    return QStringLiteral("REC %1").arg(formatRecordingTime(m_recorder->elapsedMs()));
}

QString ViewerRecordingController::buttonText() const
{
    return m_recorder ? tr("Stop recording") : tr("Record");
}

int ViewerRecordingController::frameCount() const
{
    return m_recorder ? m_recorder->frameCount() : 0;
}

void ViewerRecordingController::setElapsedProvider(SessionRecorder::ElapsedProvider provider)
{
    m_elapsedProvider = std::move(provider);
}

bool ViewerRecordingController::start()
{
    if (m_recorder) {
        return true;
    }
    QString error;
    std::unique_ptr<SessionRecorder> recorder = SessionRecorder::start(
        m_hostName, m_directory, m_appVersion, QDateTime::currentDateTimeUtc(), m_elapsedProvider,
        QString(), m_limits, &error);
    if (!recorder) {
        emit notice(tr("Could not start recording. Check the recordings folder and try again."));
        return false;
    }
    m_limitReached = false;
    m_recorder = std::move(recorder);
    emit recordingChanged(true);
    emit notice(tr("Recording started: %1").arg(m_recorder->filePath()));
    return true;
}

void ViewerRecordingController::writeFrame(const VideoFramePacket &frame)
{
    if (!m_recorder) {
        return;
    }
    const SessionRecordingWriteResult result = m_recorder->writeFrame(frame);
    if (result.status == SessionRecordingWriteStatus::LimitReached) {
        m_limitReached = true;
        finishRecording();
    } else if (result.status == SessionRecordingWriteStatus::Failed && !m_recorder->isRecording()) {
        finishRecording();
    }
}

QString ViewerRecordingController::stop()
{
    if (!m_recorder) {
        return {};
    }
    m_limitReached = false;
    return finishRecording();
}

QString ViewerRecordingController::finishRecording()
{
    if (!m_recorder) {
        return {};
    }
    std::unique_ptr<SessionRecorder> recorder = std::move(m_recorder);
    const bool limitReached = m_limitReached;
    m_limitReached = false;
    const SessionRecordingStopResult result = recorder->stop();
    QString message;
    if (result.saved) {
        message = limitReached
            ? tr("Recording stopped at the maximum length: %1").arg(result.filePath)
            : tr("Recording saved: %1").arg(result.filePath);
    } else if (!result.errorMessage.isEmpty()) {
        message = tr("Recording failed: %1").arg(result.errorMessage);
    } else {
        message = tr("Recording stopped \u2014 no video frames were captured.");
    }
    emit recordingChanged(false);
    emit notice(message);
    return message;
}

} // namespace drishti
