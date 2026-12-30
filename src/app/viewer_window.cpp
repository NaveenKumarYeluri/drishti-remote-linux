#include "viewer_window.h"

#include "core/protocol/packets.h"
#include "core/services/controller_service.h"
#include "core/services/session_diagnostics.h"
#include "styles/icons.h"
#include "styles/ui_helpers.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QShortcut>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <utility>

namespace drishti {

namespace {

struct StreamPreset {
    QString name;
    int quality = 72;
    int maxFps = 18;
    double scale = 1.0;
};

const QList<StreamPreset> &streamPresets()
{
    static const QList<StreamPreset> presets = {
        {QCoreApplication::translate("ViewerWindow", "Balanced"), 72, 18, 1.0},
        {QCoreApplication::translate("ViewerWindow", "High quality"), 90, 24, 1.0},
        {QCoreApplication::translate("ViewerWindow", "Text & office"), 82, 10, 1.0},
        {QCoreApplication::translate("ViewerWindow", "Low bandwidth"), 45, 10, 0.75},
    };
    return presets;
}

QString transportLabel(TransportKind kind)
{
    switch (kind) {
    case TransportKind::DirectUdp:
        return QCoreApplication::translate("ViewerWindow", "Direct P2P connection");
    case TransportKind::Relay:
        return QCoreApplication::translate("ViewerWindow", "Relay connection");
    case TransportKind::DirectTcp:
        break;
    }
    return QCoreApplication::translate("ViewerWindow", "Direct connection");
}

QString authLabel(const QString &authMode)
{
    if (authMode == QLatin1String(ControlTypes::kAuthPassword)) {
        return QCoreApplication::translate("ViewerWindow", "Unattended password");
    }
    return QCoreApplication::translate("ViewerWindow", "One-time code");
}

} // namespace

ViewerWindow::ViewerWindow(const ControllerSessionInfo &info, ControllerService *controller, QWidget *parent)
    : QDialog(parent)
    , m_controller(controller)
{
    m_hostName = info.hostName.trimmed().isEmpty() ? tr("Remote host") : info.hostName.trimmed();
    m_viewOnly = info.viewOnly || (controller && controller->isViewOnly());
    m_transportLabel = transportLabel(info.transportKind);
    m_authLabel = authLabel(info.authMode);
    m_startedMs = QDateTime::currentMSecsSinceEpoch();
    m_lastStatsMs = m_startedMs;

    setObjectName(QStringLiteral("viewer"));
    setWindowTitle(m_viewOnly ? tr("Drishti Remote - %1 (view only)").arg(m_hostName)
                              : tr("Drishti Remote - %1").arg(m_hostName));
    resize(1240, 780);
    setMinimumSize(760, 460);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Toolbar: identity + display/preset selectors + diagnostics on the top row, actions below.
    auto *toolbar = new QWidget(this);
    toolbar->setObjectName(QStringLiteral("viewerToolbar"));
    auto *toolbarLayout = new QVBoxLayout(toolbar);
    toolbarLayout->setContentsMargins(14, 9, 14, 9);
    toolbarLayout->setSpacing(8);

    auto *topRow = new QHBoxLayout;
    topRow->setSpacing(14);
    auto *identity = new QHBoxLayout;
    identity->setSpacing(10);
    identity->addWidget(Ui::iconTile(Icons::Name::Monitor, "iconAccent", toolbar), 0, Qt::AlignVCenter);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(0);
    auto *hostLabel = Ui::label(m_hostName, "h3", toolbar);
    hostLabel->setMaximumWidth(200);
    titles->addWidget(hostLabel);
    QString subtitleText = QStringLiteral("%1 · %2").arg(m_transportLabel, m_authLabel);
    if (m_viewOnly) {
        subtitleText += tr(" · View only");
    }
    titles->addWidget(Ui::label(subtitleText, "caption", toolbar));
    identity->addLayout(titles);
    topRow->addLayout(identity);
    topRow->addStretch();

    m_displays = new QComboBox(toolbar);
    m_displays->setFixedWidth(190);
    m_displays->setToolTip(tr("Select which host display to view"));
    if (info.displays.isEmpty()) {
        m_displays->addItem(tr("Primary display"), 0);
    } else {
        for (int i = 0; i < info.displays.size(); ++i) {
            const DisplayInfo &display = info.displays.at(i);
            const QString name = display.primary ? tr("Primary display") : tr("Display %1").arg(i + 1);
            const QString text = display.width > 0 && display.height > 0
                ? QStringLiteral("%1 · %2×%3").arg(name).arg(display.width).arg(display.height)
                : name;
            m_displays->addItem(text, i);
        }
        int initial = 0;
        for (int i = 0; i < info.displays.size(); ++i) {
            if (info.displays.at(i).primary) {
                initial = i;
                break;
            }
        }
        m_displays->setCurrentIndex(initial);
    }
    m_displays->setVisible(info.displays.size() > 1);
    connect(m_displays, &QComboBox::currentIndexChanged, this, &ViewerWindow::selectDisplay);
    topRow->addWidget(m_displays, 0, Qt::AlignVCenter);

    m_presets = new QComboBox(toolbar);
    m_presets->setFixedWidth(150);
    m_presets->setToolTip(tr("Stream quality sent to the host"));
    for (const StreamPreset &preset : streamPresets()) {
        m_presets->addItem(preset.name);
    }
    m_presets->setCurrentIndex(0);
    connect(m_presets, &QComboBox::currentIndexChanged, this, &ViewerWindow::applyStreamPreset);
    topRow->addWidget(m_presets, 0, Qt::AlignVCenter);

    topRow->addStretch();
    m_stats = new QPushButton(tr("Waiting for video"), toolbar);
    m_stats->setObjectName(QStringLiteral("statsChip"));
    m_stats->setCursor(Qt::PointingHandCursor);
    m_stats->setToolTip(tr("Copy connection diagnostics to the clipboard (quality is based on round-trip ping)"));
    connect(m_stats, &QPushButton::clicked, this, &ViewerWindow::copyDiagnostics);
    topRow->addWidget(m_stats, 0, Qt::AlignVCenter);
    toolbarLayout->addLayout(topRow);

    auto *actionRow = new QHBoxLayout;
    actionRow->setSpacing(8);
    if (m_viewOnly) {
        actionRow->addWidget(Ui::chip(tr("VIEW ONLY"), "chipAccent", toolbar), 0, Qt::AlignVCenter);
    }
    actionRow->addStretch();

    auto *fullscreen = Ui::button(tr("Fullscreen"), "secondary", toolbar);
    fullscreen->setIcon(Icons::pixmap(Icons::Name::Monitor, qApp->palette().color(QPalette::WindowText).name(), 13));
    fullscreen->setToolTip(tr("Toggle fullscreen (F11)"));
    actionRow->addWidget(fullscreen, 0, Qt::AlignVCenter);

    auto *disconnect = Ui::button(tr("Disconnect"), "dangerOutline", toolbar);
    actionRow->addWidget(disconnect, 0, Qt::AlignVCenter);
    toolbarLayout->addLayout(actionRow);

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

    if (m_controller) {
        connect(m_controller, &ControllerService::videoFrameReceived, this, &ViewerWindow::showFrame);
        connect(m_controller, &ControllerService::pongReceived, this, [this](int id) {
            if (id != m_pendingPingId) {
                return;
            }
            const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_pingSentMs;
            m_pingMs = qBound(1, static_cast<int>(elapsed), 9999);
            m_pendingPingId = -1;
        });
    }

    auto *statsTimer = new QTimer(this);
    statsTimer->setInterval(1000);
    connect(statsTimer, &QTimer::timeout, this, &ViewerWindow::updateStats);
    statsTimer->start();

    auto *pingTimer = new QTimer(this);
    pingTimer->setInterval(2000);
    connect(pingTimer, &QTimer::timeout, this, &ViewerWindow::sendPing);
    pingTimer->start();
    sendPing();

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
        ++m_framesReceived;
        m_bytesReceived += frame.data.size();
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

void ViewerWindow::selectDisplay(int comboIndex)
{
    if (!m_controller || comboIndex < 0) {
        return;
    }
    m_controller->selectDisplay(m_displays->itemData(comboIndex).toInt());
}

void ViewerWindow::applyStreamPreset(int comboIndex)
{
    if (!m_controller) {
        return;
    }
    const QList<StreamPreset> &presets = streamPresets();
    if (comboIndex < 0 || comboIndex >= presets.size()) {
        return;
    }
    const StreamPreset &preset = presets.at(comboIndex);
    m_controller->setStreamSettings(preset.quality, preset.maxFps, preset.scale, false);
}

void ViewerWindow::sendPing()
{
    if (!m_controller || !m_controller->isConnected()) {
        return;
    }
    const int id = ++m_pingCounter;
    m_pingSentMs = QDateTime::currentMSecsSinceEpoch();
    if (m_controller->sendPing(id)) {
        m_pendingPingId = id;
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
    if (m_image.isNull()) {
        m_stats->setText(tr("Waiting for video"));
        return;
    }
    if (m_pingMs > 0) {
        m_stats->setText(tr("%1 · %2x%3 · %4 fps · %5 ms")
                             .arg(ConnectionQualityRules::labelForRoundTrip(m_pingMs))
                             .arg(m_image.width())
                             .arg(m_image.height())
                             .arg(qRound(m_fps))
                             .arg(m_pingMs));
    } else {
        m_stats->setText(tr("%1x%2 · %3 fps")
                             .arg(m_image.width())
                             .arg(m_image.height())
                             .arg(qRound(m_fps)));
    }
}

QString ViewerWindow::diagnosticsText() const
{
    SessionDiagnostics diagnostics;
    const QString appVersion = QCoreApplication::applicationVersion();
    diagnostics.appVersion = appVersion.isEmpty() ? QStringLiteral("unknown") : appVersion;
    diagnostics.hostName = m_hostName;
    diagnostics.transport = m_transportLabel;
    diagnostics.authentication = m_authLabel;
    diagnostics.connected = m_controller && m_controller->isConnected();
    diagnostics.roundTripMs = m_pingMs;
    diagnostics.frameWidth = m_image.width();
    diagnostics.frameHeight = m_image.height();
    diagnostics.fps = qRound(m_fps);
    diagnostics.framesReceived = m_framesReceived;
    diagnostics.bytesReceived = m_bytesReceived;
    diagnostics.durationMs = qMax<qint64>(0, QDateTime::currentMSecsSinceEpoch() - m_startedMs);
    diagnostics.generatedAtUtc = QDateTime::currentDateTimeUtc();
    return diagnostics.toText();
}

void ViewerWindow::copyDiagnostics()
{
    QGuiApplication::clipboard()->setText(diagnosticsText());
    QToolTip::showText(m_stats->mapToGlobal(QPoint(0, m_stats->height() + 4)),
                       tr("Diagnostics copied to clipboard."), m_stats, QRect(), 2500);
}

} // namespace drishti
