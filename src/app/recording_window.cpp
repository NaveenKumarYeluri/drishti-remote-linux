#include "recording_window.h"

#include "app/services/recording_player.h"
#include "styles/chip.h"
#include "styles/icons.h"
#include "styles/ui_helpers.h"

#include <QCloseEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

#include <limits>

namespace drishti {

RecordingWindow::RecordingWindow(const QString &filePath, QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("recordingWindow"));
    setAttribute(Qt::WA_DeleteOnClose, true);
    setWindowIcon(Icons::appIcon());
    resize(1100, 720);
    setMinimumSize(640, 440);
    m_player = new RecordingPlayer(filePath, this);
    setWindowTitle(m_player->windowTitle());

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *header = new QFrame(this);
    header->setObjectName(QStringLiteral("recordingHeader"));
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(14, 9, 14, 9);
    headerLayout->setSpacing(12);

    headerLayout->addWidget(Ui::iconTile(Icons::Name::Recordings, QStringLiteral("iconAccent"), header), 0,
                            Qt::AlignVCenter);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(0);
    auto *title = Ui::label(m_player->headerTitle(), "h3", header);
    title->setMaximumWidth(420);
    titles->addWidget(title);
    titles->addWidget(Ui::caption(m_player->headerSubtitle(), header));
    headerLayout->addLayout(titles, 1);
    m_frameChip = Ui::chip(m_player->frameInfoText(), QStringLiteral("chip"), header);
    headerLayout->addWidget(m_frameChip, 0, Qt::AlignVCenter);
    layout->addWidget(header);

    m_screen = new QLabel(this);
    m_screen->setObjectName(QStringLiteral("recordingScreen"));
    m_screen->setAlignment(Qt::AlignCenter);
    m_screen->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_screen->setMinimumSize(1, 1);
    layout->addWidget(m_screen, 1);

    auto *controls = new QFrame(this);
    controls->setObjectName(QStringLiteral("recordingControls"));
    auto *controlsLayout = new QHBoxLayout(controls);
    controlsLayout->setContentsMargins(14, 10, 14, 10);
    controlsLayout->setSpacing(12);

    m_playButton = Ui::button(m_player->playPauseButtonText(), "primary", controls);
    m_playButton->setMinimumWidth(84);
    connect(m_playButton, &QPushButton::clicked, m_player, &RecordingPlayer::togglePlay);
    controlsLayout->addWidget(m_playButton, 0, Qt::AlignVCenter);

    m_slider = new QSlider(Qt::Horizontal, controls);
    const int maxSliderMs = static_cast<int>(qMin<qint64>(m_player->durationMs(),
                                                          std::numeric_limits<int>::max()));
    m_slider->setRange(0, maxSliderMs);
    m_slider->setValue(0);
    connect(m_slider, &QSlider::valueChanged, this, [this](int value) {
        if (m_player) {
            m_player->setPositionMs(value);
        }
    });
    controlsLayout->addWidget(m_slider, 1);

    m_positionLabel = Ui::label(m_player->positionText(), "mono", controls);
    m_positionLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    controlsLayout->addWidget(m_positionLabel, 0, Qt::AlignVCenter);
    layout->addWidget(controls);

    connect(m_player, &RecordingPlayer::positionChanged, this, &RecordingWindow::syncPosition);
    connect(m_player, &RecordingPlayer::playingChanged, this, &RecordingWindow::updatePlayButton);
    connect(m_player, &RecordingPlayer::frameChanged, this, [this](int) { updateFrameInfo(); });
    connect(m_player, &RecordingPlayer::frameDecoded, this, [this](const QImage &image) {
        m_image = image;
        refreshImage();
    });
    updatePlayButton(m_player->isPlaying());
    updateFrameInfo();
}

bool RecordingWindow::isOpen() const
{
    return m_player && m_player->isOpen();
}

QString RecordingWindow::errorMessage() const
{
    if (!m_player) {
        return tr("Could not open the recording file.");
    }
    return m_player->errorMessage().isEmpty() ? tr("Could not open the recording file.")
                                              : m_player->errorMessage();
}

void RecordingWindow::resizeEvent(QResizeEvent *event)
{
    QDialog::resizeEvent(event);
    refreshImage();
}

void RecordingWindow::closeEvent(QCloseEvent *event)
{
    if (m_player) {
        m_player->dispose();
    }
    QDialog::closeEvent(event);
}

void RecordingWindow::refreshImage()
{
    if (!m_screen || m_image.isNull() || m_screen->size().isEmpty()) {
        return;
    }
    m_screen->setPixmap(QPixmap::fromImage(m_image.scaled(m_screen->size(), Qt::KeepAspectRatio,
                                                          Qt::SmoothTransformation)));
}

void RecordingWindow::syncPosition(qint64 positionMs)
{
    if (m_slider) {
        const QSignalBlocker blocker(m_slider);
        m_slider->setValue(static_cast<int>(qMin<qint64>(positionMs, std::numeric_limits<int>::max())));
    }
    if (m_positionLabel && m_player) {
        m_positionLabel->setText(m_player->positionText());
    }
}

void RecordingWindow::updatePlayButton(bool playing)
{
    if (m_playButton && m_player) {
        Q_UNUSED(playing);
        m_playButton->setText(m_player->playPauseButtonText());
    }
}

void RecordingWindow::updateFrameInfo()
{
    if (m_frameChip && m_player) {
        m_frameChip->setText(m_player->frameInfoText());
    }
}

} // namespace drishti
