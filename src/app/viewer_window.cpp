#include "viewer_window.h"

#include "core/protocol/packets.h"

#include <QBuffer>
#include <QImageReader>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <utility>

namespace drishti {

ViewerWindow::ViewerWindow(const QString &hostName, QWidget *parent)
    : QDialog(parent), m_screen(new QLabel(tr("Waiting for the host's screen..."), this))
{
    resize(960, 600);
    setWindowTitle(tr("Drishti Remote - %1").arg(hostName));
    auto *layout = new QVBoxLayout(this);
    auto *toolbar = new QHBoxLayout;
    toolbar->addWidget(new QLabel(tr("VIEW ONLY"), this));
    toolbar->addStretch();
    auto *fullscreen = new QPushButton(tr("Fullscreen (F11)"), this);
    toolbar->addWidget(fullscreen);
    auto *disconnectButton = new QPushButton(tr("Disconnect"), this);
    toolbar->addWidget(disconnectButton);
    layout->addLayout(toolbar);
    layout->addWidget(m_screen, 1);
    m_screen->setAlignment(Qt::AlignCenter);
    m_screen->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);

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
    connect(disconnectButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(&m_decoder, &QFutureWatcher<QImage>::finished, this, [this] {
        m_decoding = false;
        const QImage image = m_decoder.result();
        if (!image.isNull()) {
            m_image = image;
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

} // namespace drishti
