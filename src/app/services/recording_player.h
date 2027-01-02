#pragma once

#include "app/services/recording_export.h"
#include "app/services/session_recording.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QImage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <memory>

namespace drishti {

struct RecordingDecodeState;

/// Drives playback and export of a .drishtirec session recording: validates the file, exposes
/// play/pause/seek state for headless tests, decodes video frames on a coalesced worker, and
/// exports Motion JPEG AVI / variable-frame-rate QuickTime MOV copies off the GUI thread.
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

    /// Export state and controls (Motion JPEG AVI and variable-frame-rate QuickTime MOV).
    static QStringList exportResolutionOptions();
    QString selectedExportResolution() const { return m_selectedExportResolution; }
    void setSelectedExportResolution(const QString &resolution);
    RecordingExportOptions currentExportOptions() const;
    bool canExport() const { return m_open && !m_exporting && !m_recording.frames().isEmpty(); }
    bool isExporting() const { return m_exporting; }
    QString exportButtonText() const;
    QString exportMovButtonText() const;
    int exportProgressPercent() const { return m_exportProgressPercent; }
    QString exportStatusMessage() const { return m_exportStatusMessage; }
    bool hasExportStatus() const { return !m_exportStatusMessage.isEmpty(); }
    bool isExportStatusSuccess() const { return m_exportStatusSuccess; }
    bool isExportStatusError() const { return m_exportStatusError; }
    const RecordingExportResult &lastExportResult() const { return m_lastExportResult; }

    void exportAvi(const QString &outputPath);
    void exportMov(const QString &outputPath);
    void cancelExport();
    void reportExportError(const QString &message);

signals:
    void positionChanged(qint64 positionMs);
    void playingChanged(bool playing);
    void frameChanged(int index);
    void frameDecoded(const QImage &image);
    void exportingChanged(bool exporting);
    void exportProgressChanged(int percent);
    void exportStatusChanged();
    void exportFinished();

private slots:
    void onTimerTick();
    void onDecodeFinished();
    void onExportFinished();

private:
    void updateFrameForPosition();
    void requestDecode(int index);
    void decodeNext();
    void startExport(bool mov, const QString &outputPath);
    void setExportStatus(const QString &message, bool success, bool error, bool emitChange = true);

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

    bool m_exporting = false;
    QString m_selectedExportResolution = QStringLiteral("Original");
    int m_exportProgressPercent = 0;
    QString m_exportStatusMessage;
    bool m_exportStatusSuccess = false;
    bool m_exportStatusError = false;
    RecordingExportResult m_lastExportResult;
    std::shared_ptr<std::atomic_bool> m_exportCanceled;
    QFutureWatcher<RecordingExportResult> m_exporter;
};

} // namespace drishti
