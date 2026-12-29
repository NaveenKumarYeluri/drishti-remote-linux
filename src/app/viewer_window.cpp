#include "viewer_window.h"

#include "core/protocol/packets.h"
#include "styles/icons.h"
#include "styles/ui_helpers.h"

#include <QApplication>
#include <QBuffer>
#include <QDateTime>
#include <QPalette>
#include <QDialog>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <utility>

namespace drishti {

ViewerWindow::ViewerWindow(const QString &hostName, QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("viewer"));
    setWindowTitle(tr("Drishti Remote - %1").arg(hostName));
    resize(1240, 780);
    setMinimumSize(760, 460);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Toolbar
    auto *toolbar = new QWidget(this);
    toolbar->setObjectName(QStringLiteral("viewerToolbar"));
    auto *toolbarLayout = new QHBoxLayout(toolbar);
    toolbarLayout->setContentsMargins(14, 9, 14, 9);
    toolbarLayout->setSpacing(14);

    auto *identity = new QHBoxLayout;
    identity->setSpacing(10);
    identity->addWidget(Ui::iconTile(Icons::Name::Monitor, "iconAccent", toolbar), 0, Qt::AlignVCenter);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(0);
    titles->addWidget(Ui::label(hostName, "h3", toolbar));
    titles->addWidget(Ui::label(tr("View-only session"), "caption", toolbar));
    identity->addLayout(titles);
    toolbarLayout->addLayout(identity);

    toolbarLayout->addStretch();

    m_stats = Ui::label(tr("Waiting for video"), "statsChip", toolbar);
    m_stats->setToolTip(tr("Received frame rate and resolution."));
    m_stats->setTextInteractionFlags(Qt::TextSelectableByMouse);
    toolbarLayout->addWidget(m_stats, 0, Qt::AlignVCenter);

    auto *viewOnlyChip = Ui::chip(tr("VIEW ONLY"), "chipAccent", toolbar);
    toolbarLayout->addWidget(viewOnlyChip, 0, Qt::AlignVCenter);

    auto *fullscreen = Ui::button(tr("Fullscreen"), "secondary", toolbar);
    fullscreen->setIcon(Icons::pixmap(Icons::Name::Monitor, qApp->palette().color(QPalette::WindowText).name(), 13));
    fullscreen->setToolTip(tr("Toggle fullscreen (F11)"));
    toolbarLayout->addWidget(fullscreen, 0, Qt::AlignVCenter);

    auto *disconnect = Ui::button(tr("Disconnect"), "danger", toolbar);
    toolbarLayout->addWidget(disconnect, 0, Qt::AlignVCenter);

    layout->addWidget(toolbar);

    // Screen
    m_screen = new QLabel(tr("Waiting for the host's screen..."), this);
    m_screen->setObjectName(QStringLiteral("viewerScreen"));
    m_screen->setAlignment(Qt::AlignCenter);
    m_screen->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_screen->setMinimumSize(1, 1);
    layout->addWidget(m_screen, 1);

    const auto toggleFullscreen = [this] {
        if (isFullScreen()) {
            showNormal();
        } else {
            showFullScreen();
        }
    };
    auto *shortcut = new QShortcut(QKeySequence(Qt::Key_F11), this);
    connect(shortcut, &QShortcut::activated, this, toggleFullscreen);
    connect(fullscreen, &QPushButton::clicked, this, toggleFullscreen);
    connect(disconnect, &QPushButton::clicked, this, &QDialog::reject);

    auto *statsTimer = new QTimer(this);
    statsTimer->setInterval(1000);
    connect(statsTimer, &QTimer::timeout, this, &ViewerWindow::updateStats);
    statsTimer->start();
    m_lastStatsMs = QDateTime::currentMSecsSinceEpoch();

    connect(&m_decoder, &QFutureWatcher<QImage>::finished, this, [this] {
        m_decoding = false;
        const QImage image = m_decoder.result();
        if (!image.isNull()) {
            m_image = image;
            ++m_frames;
            refreshImage();
        }
        decodeNextFrame();
    });
}

void ViewerWindow::showFrame(const VideoFramePacket &frame)
{
    if (frame.format == VideoFramePacket::kFormatJpeg && !frame.data.isEmpty()) {
        m_pendingFrame = frame.data;
        decodeNextFrame();
    }
}

void ViewerWindow::decodeNextFrame()
{
    if (m_decoding || m_pendingFrame.isEmpty()) {
        return;
    }
    m_decoding = true;
    m_decoder.setFuture(QtConcurrent::run([jpeg = std::exchange(m_pendingFrame, {})] {
        QBuffer buffer;
        buffer.setData(jpeg);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "jpeg");
        const QSize size = reader.size();
        if (size.isEmpty() || qint64(size.width()) * size.height() > 40'000'000) {
            return QImage{};
        }
        return reader.read();
    }));
}

void ViewerWindow::resizeEvent(QResizeEvent *event)
{
    QDialog::resizeEvent(event);
    refreshImage();
}

void ViewerWindow::refreshImage()
{
    if (!m_image.isNull() && !m_screen->size().isEmpty()) {
        m_screen->setPixmap(QPixmap::fromImage(m_image.scaled(m_screen->size(), Qt::KeepAspectRatio,
                                                               Qt::SmoothTransformation)));
    }
}

void ViewerWindow::updateStats()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const double seconds = double(now - m_lastStatsMs) / 1000.0;
    if (seconds >= 0.5) {
        m_fps = m_frames / seconds;
    }
    m_frames = 0;
    m_lastStatsMs = now;
    if (!m_image.isNull()) {
        m_stats->setText(tr("%1 fps  ·  %2x%3")
                             .arg(m_fps, 0, 'f', 0)
                             .arg(m_image.width())
                             .arg(m_image.height()));
    }
}

} // namespace drishti
