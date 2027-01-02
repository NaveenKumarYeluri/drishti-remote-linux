#pragma once

#include <QDialog>
#include <QImage>
#include <QString>

class QCloseEvent;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QResizeEvent;
class QSlider;
class QWidget;

namespace drishti {

class Chip;
class RecordingPlayer;

/// Built-in playback window for a local .drishtirec session recording: header metadata,
/// letterboxed video frame, play/pause, seek slider, position clock, and AVI/MOV export controls.
class RecordingWindow : public QDialog {
    Q_OBJECT

public:
    explicit RecordingWindow(const QString &filePath, QWidget *parent = nullptr);

    bool isOpen() const;
    QString errorMessage() const;
    RecordingPlayer *player() const { return m_player; }

protected:
    void resizeEvent(QResizeEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    void refreshImage();
    void syncPosition(qint64 positionMs);
    void updatePlayButton(bool playing);
    void updateFrameInfo();
    void chooseExport(bool mov);
    void refreshExportState();
    void updateExportProgress(int percent);

    RecordingPlayer *m_player = nullptr;
    QLabel *m_screen = nullptr;
    QPushButton *m_playButton = nullptr;
    QSlider *m_slider = nullptr;
    QLabel *m_positionLabel = nullptr;
    Chip *m_frameChip = nullptr;
    QComboBox *m_exportResolution = nullptr;
    QPushButton *m_exportAviButton = nullptr;
    QPushButton *m_exportMovButton = nullptr;
    QProgressBar *m_exportProgress = nullptr;
    QWidget *m_exportStatusRow = nullptr;
    QLabel *m_exportStatus = nullptr;
    QPushButton *m_cancelExportButton = nullptr;
    QImage m_image;
};

} // namespace drishti
