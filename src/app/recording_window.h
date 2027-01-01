#pragma once

#include <QDialog>
#include <QImage>
#include <QString>

class QCloseEvent;
class QLabel;
class QPushButton;
class QResizeEvent;
class QSlider;

namespace drishti {

class Chip;
class RecordingPlayer;

/// Built-in playback window for a local .drishtirec session recording: header metadata,
/// letterboxed video frame, play/pause, seek slider, and position clock.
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

    RecordingPlayer *m_player = nullptr;
    QLabel *m_screen = nullptr;
    QPushButton *m_playButton = nullptr;
    QSlider *m_slider = nullptr;
    QLabel *m_positionLabel = nullptr;
    Chip *m_frameChip = nullptr;
    QImage m_image;
};

} // namespace drishti
