#include "recording_window.h"

#include "app/services/recording_player.h"
#include "styles/chip.h"
#include "styles/icons.h"
#include "styles/ui_helpers.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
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
    auto *controlsColumn = new QVBoxLayout(controls);
    controlsColumn->setContentsMargins(14, 10, 14, 10);
    controlsColumn->setSpacing(8);

    auto *controlsLayout = new QHBoxLayout;
    controlsLayout->setContentsMargins(0, 0, 0, 0);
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

    m_exportResolution = new QComboBox(controls);
    m_exportResolution->setFixedWidth(118);
    m_exportResolution->setToolTip(
        tr("MOV export resolution (Original copies JPEG frames unchanged)"));
    m_exportResolution->addItems(RecordingPlayer::exportResolutionOptions());
    m_exportResolution->setCurrentText(m_player->selectedExportResolution());
    connect(m_exportResolution, &QComboBox::currentTextChanged, m_player,
            &RecordingPlayer::setSelectedExportResolution);
    controlsLayout->addWidget(m_exportResolution, 0, Qt::AlignVCenter);

    m_exportAviButton = Ui::button(m_player->exportButtonText(), "secondary", controls);
    m_exportAviButton->setMinimumWidth(100);
    m_exportAviButton->setToolTip(
        tr("Export this recording as a constant-rate Motion JPEG AVI file"));
    connect(m_exportAviButton, &QPushButton::clicked, this, [this] { chooseExport(false); });
    controlsLayout->addWidget(m_exportAviButton, 0, Qt::AlignVCenter);

    m_exportMovButton = Ui::button(m_player->exportMovButtonText(), "secondary", controls);
    m_exportMovButton->setMinimumWidth(100);
    m_exportMovButton->setToolTip(tr("Export as a variable-frame-rate QuickTime MOV (MJPEG); "
                                     "choose a resolution to re-encode"));
    connect(m_exportMovButton, &QPushButton::clicked, this, [this] { chooseExport(true); });
    controlsLayout->addWidget(m_exportMovButton, 0, Qt::AlignVCenter);
    controlsColumn->addLayout(controlsLayout);

    m_exportProgress = new QProgressBar(controls);
    m_exportProgress->setRange(0, 100);
    m_exportProgress->setValue(0);
    m_exportProgress->setTextVisible(false);
    m_exportProgress->setFixedHeight(6);
    m_exportProgress->setVisible(false);
    controlsColumn->addWidget(m_exportProgress);

    m_exportStatusRow = new QWidget(controls);
    auto *statusLayout = new QHBoxLayout(m_exportStatusRow);
    statusLayout->setContentsMargins(0, 0, 0, 0);
    statusLayout->setSpacing(12);
    m_exportStatus = Ui::label(QString(), "statusText", m_exportStatusRow);
    statusLayout->addWidget(m_exportStatus, 1);
    m_cancelExportButton = Ui::button(tr("Cancel export"), "secondary", m_exportStatusRow);
    connect(m_cancelExportButton, &QPushButton::clicked, m_player, &RecordingPlayer::cancelExport);
    statusLayout->addWidget(m_cancelExportButton, 0, Qt::AlignVCenter);
    m_exportStatusRow->setVisible(false);
    controlsColumn->addWidget(m_exportStatusRow);
    layout->addWidget(controls);

    connect(m_player, &RecordingPlayer::positionChanged, this, &RecordingWindow::syncPosition);
    connect(m_player, &RecordingPlayer::playingChanged, this, &RecordingWindow::updatePlayButton);
    connect(m_player, &RecordingPlayer::frameChanged, this, [this](int) { updateFrameInfo(); });
    connect(m_player, &RecordingPlayer::frameDecoded, this, [this](const QImage &image) {
        m_image = image;
        refreshImage();
    });
    connect(m_player, &RecordingPlayer::exportingChanged, this, &RecordingWindow::refreshExportState);
    connect(m_player, &RecordingPlayer::exportProgressChanged, this,
            &RecordingWindow::updateExportProgress);
    connect(m_player, &RecordingPlayer::exportStatusChanged, this,
            &RecordingWindow::refreshExportState);
    updatePlayButton(m_player->isPlaying());
    updateFrameInfo();
    refreshExportState();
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

void RecordingWindow::chooseExport(bool mov)
{
    if (!m_player || !m_player->canExport()) {
        return;
    }
    const QFileInfo info(m_player->filePath());
    const QString extension = mov ? QStringLiteral(".mov") : QStringLiteral(".avi");
    const QString suggestedPath = info.absolutePath() + QLatin1Char('/') + info.baseName()
        + extension;
    const QString title = mov ? tr("Export recording as MOV") : tr("Export recording as AVI");
    const QString filter = mov
        ? tr("QuickTime movie (MJPEG, variable frame rate) (*.mov)")
        : tr("AVI video (MJPEG) (*.avi)");
    const QString destination = QFileDialog::getSaveFileName(this, title, suggestedPath, filter);
    if (destination.trimmed().isEmpty()) {
        return;
    }
    if (mov) {
        m_player->exportMov(destination);
    } else {
        m_player->exportAvi(destination);
    }
}

void RecordingWindow::refreshExportState()
{
    if (!m_player) {
        return;
    }
    const bool canExport = m_player->canExport();
    if (m_exportResolution) {
        m_exportResolution->setEnabled(canExport);
    }
    if (m_exportAviButton) {
        m_exportAviButton->setEnabled(canExport);
        m_exportAviButton->setText(m_player->exportButtonText());
    }
    if (m_exportMovButton) {
        m_exportMovButton->setEnabled(canExport);
        m_exportMovButton->setText(m_player->exportMovButtonText());
    }
    if (m_exportProgress) {
        m_exportProgress->setVisible(m_player->isExporting());
        m_exportProgress->setValue(m_player->exportProgressPercent());
    }
    if (m_cancelExportButton) {
        m_cancelExportButton->setVisible(m_player->isExporting());
    }
    if (m_exportStatus) {
        const bool hasStatus = m_player->hasExportStatus();
        m_exportStatus->setText(m_player->exportStatusMessage());
        m_exportStatus->setVisible(hasStatus);
        if (hasStatus) {
            const char *style = m_player->isExportStatusError()
                ? "statusError"
                : (m_player->isExportStatusSuccess() ? "statusSuccess" : "statusText");
            m_exportStatus->setObjectName(QString::fromLatin1(style));
            m_exportStatus->style()->unpolish(m_exportStatus);
            m_exportStatus->style()->polish(m_exportStatus);
        }
    }
    if (m_exportStatusRow) {
        m_exportStatusRow->setVisible(m_player->isExporting() || m_player->hasExportStatus());
    }
}

void RecordingWindow::updateExportProgress(int percent)
{
    if (m_exportProgress) {
        m_exportProgress->setValue(percent);
    }
}

} // namespace drishti
