#include "viewer_window.h"

#include "chat_panel.h"
#include "core/protocol/packets.h"
#include "core/services/controller_service.h"
#include "core/services/session_diagnostics.h"
#include "file_transfer_panel.h"
#include "app/services/audio_playback_controller.h"
#include "app/services/recording_controller.h"
#include "app/services/virtual_keys.h"
#include "platform/linux_audio.h"
#include "platform/linux_paths.h"
#include "styles/icons.h"
#include "styles/ui_helpers.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPalette>
#include <QPushButton>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtConcurrentRun>
#include <memory>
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

int filePercent(qint64 bytes, qint64 total)
{
    if (total <= 0) {
        return bytes > 0 ? 100 : 0;
    }
    const double raw = double(qBound<qint64>(0, bytes, total)) * 100.0 / double(total);
    return qBound(0, qRound(raw), 100);
}

QString formatTransferProgress(const QString &verb, const QString &fileName, qint64 bytes, qint64 total,
                               int ordinal, int totalFiles)
{
    const int percent = filePercent(bytes, total);
    const QString amount = QStringLiteral("%1 / %2")
                               .arg(SessionDiagnostics::formatBytes(qMax<qint64>(0, bytes)),
                                    SessionDiagnostics::formatBytes(qMax<qint64>(0, total)));
    if (totalFiles > 1) {
        return QStringLiteral("%1 %2 (%3/%4) · %5% · %6")
            .arg(verb, fileName)
            .arg(ordinal)
            .arg(totalFiles)
            .arg(percent)
            .arg(amount);
    }
    return QStringLiteral("%1 %2 · %3% · %4").arg(verb, fileName).arg(percent).arg(amount);
}

QStringList localFilePaths(const QMimeData *mime)
{
    QStringList files;
    if (!mime || !mime->hasUrls()) {
        return files;
    }
    for (const QUrl &url : mime->urls()) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QString path = url.toLocalFile();
        const QFileInfo info(path);
        if (info.exists() && info.isFile()) {
            files.append(info.absoluteFilePath());
        }
    }
    return files;
}

} // namespace

ViewerWindow::ViewerWindow(const ControllerSessionInfo &info, ControllerService *controller, QWidget *parent)
    : QDialog(parent)
    , m_controller(controller)
{
    m_hostName = info.hostName.trimmed().isEmpty() ? tr("Remote host") : info.hostName.trimmed();
    m_viewOnly = info.viewOnly || (controller && controller->isViewOnly());
    m_supportsFileTransfer = info.supportsFileTransfer && !m_viewOnly;
    m_transportLabel = transportLabel(info.transportKind);
    m_authLabel = authLabel(info.authMode);
    m_startedMs = QDateTime::currentMSecsSinceEpoch();
    m_lastStatsMs = m_startedMs;

    setObjectName(QStringLiteral("viewer"));
    setWindowTitle(m_viewOnly ? tr("Drishti Remote - %1 (view only)").arg(m_hostName)
                              : tr("Drishti Remote - %1").arg(m_hostName));
    resize(1240, 780);
    setMinimumSize(760, 460);
    setAcceptDrops(true);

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
    if (m_controller) {
        connect(m_controller, &ControllerService::displaysChanged, this, &ViewerWindow::updateDisplays);
    }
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
    } else {
        auto *controlChip = Ui::chip(tr("CONTROL"), "chipOnline", toolbar);
        controlChip->setToolTip(tr("Mouse and keyboard input is sent to the remote PC"));
        actionRow->addWidget(controlChip, 0, Qt::AlignVCenter);
    }
    actionRow->addStretch();

    if (m_supportsFileTransfer) {
        m_sendFileButton = Ui::button(tr("Send file"), "secondary", toolbar);
        m_sendFileButton->setIcon(
            Icons::pixmap(Icons::Name::Send, qApp->palette().color(QPalette::WindowText).name(), 13));
        m_sendFileButton->setIconSize(QSize(14, 14));
        m_sendFileButton->setToolTip(tr("Send one or more files to the remote PC"));
        connect(m_sendFileButton, &QPushButton::clicked, this, &ViewerWindow::chooseFilesToSend);
        actionRow->addWidget(m_sendFileButton, 0, Qt::AlignVCenter);
    }

    m_chatButton = Ui::button(tr("Chat"), "secondary", toolbar);
    m_chatButton->setCheckable(true);
    m_chatButton->setIcon(Icons::pixmap(Icons::Name::Chat, qApp->palette().color(QPalette::WindowText).name(), 13));
    m_chatButton->setIconSize(QSize(14, 14));
    m_chatButton->setToolTip(tr("Open encrypted in-session chat (F9)"));
    connect(m_chatButton, &QPushButton::clicked, this, &ViewerWindow::toggleChat);
    actionRow->addWidget(m_chatButton, 0, Qt::AlignVCenter);

    m_filesButton = Ui::button(tr("Files"), "secondary", toolbar);
    m_filesButton->setCheckable(true);
    m_filesButton->setIcon(Icons::pixmap(Icons::Name::File, qApp->palette().color(QPalette::WindowText).name(), 13));
    m_filesButton->setIconSize(QSize(14, 14));
    m_filesButton->setToolTip(tr("Open file transfers and shared-file history"));
    connect(m_filesButton, &QPushButton::clicked, this, &ViewerWindow::toggleFiles);
    actionRow->addWidget(m_filesButton, 0, Qt::AlignVCenter);

    if (info.supportsAudio) {
        m_audio = new ViewerAudioController(std::make_unique<LinuxAudioPlayback>(), true, this);
        m_audioButton = Ui::button(tr("Mute"), "secondary", toolbar);
        m_audioButton->setIcon(
            Icons::pixmap(Icons::Name::Speaker, qApp->palette().color(QPalette::WindowText).name(), 13));
        m_audioButton->setIconSize(QSize(14, 14));
        m_audioButton->setToolTip(tr("Mute the remote PC's system audio"));
        connect(m_audioButton, &QPushButton::clicked, this, &ViewerWindow::toggleAudioMute);
        connect(m_audio, &ViewerAudioController::mutedChanged, this,
                [this](bool) { updateAudioButton(); });
        connect(m_audio, &ViewerAudioController::playbackUnavailable, this,
                [this]() { showNotice(tr("Audio playback is unavailable on this PC.")); });
        actionRow->addWidget(m_audioButton, 0, Qt::AlignVCenter);
    }

    m_recorder = new ViewerRecordingController(info.hostName.trimmed(), LinuxPaths::recordingsDir(),
                                               QCoreApplication::applicationVersion(), this);
    m_recChip = Ui::chip(QString(), QStringLiteral("chipError"), toolbar);
    m_recChip->setToolTip(tr("Recording the remote video stream to this PC"));
    m_recChip->hide();
    actionRow->addWidget(m_recChip, 0, Qt::AlignVCenter);

    m_recordButton = Ui::button(tr("Record"), "secondary", toolbar);
    m_recordButton->setIcon(Icons::pixmap(Icons::Name::Record, QStringLiteral("#EF4444"), 13));
    m_recordButton->setIconSize(QSize(14, 14));
    m_recordButton->setToolTip(tr("Record the remote screen to a local .drishtirec file (video only)"));
    connect(m_recordButton, &QPushButton::clicked, this, &ViewerWindow::toggleRecording);
    connect(m_recorder, &ViewerRecordingController::notice, this, &ViewerWindow::showNotice);
    connect(m_recorder, &ViewerRecordingController::recordingChanged, this,
            [this](bool) { updateRecordingUi(); });
    actionRow->addWidget(m_recordButton, 0, Qt::AlignVCenter);

    auto *fullscreen = Ui::button(tr("Fullscreen"), "secondary", toolbar);
    fullscreen->setIcon(Icons::pixmap(Icons::Name::Monitor, qApp->palette().color(QPalette::WindowText).name(), 13));
    fullscreen->setToolTip(tr("Toggle fullscreen (F11)"));
    actionRow->addWidget(fullscreen, 0, Qt::AlignVCenter);

    auto *disconnect = Ui::button(tr("Disconnect"), "dangerOutline", toolbar);
    actionRow->addWidget(disconnect, 0, Qt::AlignVCenter);
    toolbarLayout->addLayout(actionRow);

    m_progressBox = new QFrame(toolbar);
    m_progressBox->setObjectName(QStringLiteral("viewerProgressBox"));
    auto *progressLayout = new QVBoxLayout(m_progressBox);
    progressLayout->setContentsMargins(10, 6, 10, 6);
    progressLayout->setSpacing(5);
    m_compactOutgoing = new FileProgressRow(m_progressBox);
    m_compactOutgoing->hide();
    progressLayout->addWidget(m_compactOutgoing);
    m_compactIncoming = new FileProgressRow(m_progressBox);
    m_compactIncoming->hide();
    progressLayout->addWidget(m_compactIncoming);
    m_progressBox->hide();
    toolbarLayout->addWidget(m_progressBox);

    layout->addWidget(toolbar);

    // Screen
    auto *body = new QWidget(this);
    body->setObjectName(QStringLiteral("viewerBody"));
    auto *bodyLayout = new QHBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(0);

    m_screen = new QLabel(tr("Waiting for the host's screen..."), body);
    m_screen->setObjectName(QStringLiteral("viewerScreen"));
    m_screen->setAlignment(Qt::AlignCenter);
    m_screen->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_screen->setMinimumSize(1, 1);
    m_screen->setFocusPolicy(Qt::StrongFocus);
    m_screen->setMouseTracking(true);
    m_screen->setAcceptDrops(true);
    m_screen->setAttribute(Qt::WA_InputMethodEnabled, true);
    m_screen->installEventFilter(this);
    bodyLayout->addWidget(m_screen, 1);

    m_notice = new QFrame(m_screen);
    m_notice->setObjectName(QStringLiteral("viewerNotice"));
    m_notice->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *noticeLayout = new QHBoxLayout(m_notice);
    noticeLayout->setContentsMargins(14, 8, 14, 8);
    m_noticeLabel = new QLabel(m_notice);
    m_noticeLabel->setObjectName(QStringLiteral("noticeText"));
    m_noticeLabel->setTextFormat(Qt::PlainText);
    m_noticeLabel->setWordWrap(true);
    m_noticeLabel->setMaximumWidth(520);
    m_noticeLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    noticeLayout->addWidget(m_noticeLabel);
    m_notice->hide();
    m_noticeTimer = new QTimer(this);
    m_noticeTimer->setSingleShot(true);
    m_noticeTimer->setInterval(5000);
    connect(m_noticeTimer, &QTimer::timeout, m_notice, &QWidget::hide);

    // Host file offer banner, centred at the top of the remote screen.
    m_offerBanner = new QFrame(m_screen);
    m_offerBanner->setObjectName(QStringLiteral("offerBanner"));
    auto *offerLayout = new QHBoxLayout(m_offerBanner);
    offerLayout->setContentsMargins(14, 9, 14, 9);
    offerLayout->setSpacing(12);
    auto *offerTile = new QFrame(m_offerBanner);
    offerTile->setObjectName(QStringLiteral("iconAccent"));
    offerTile->setFixedSize(30, 30);
    auto *offerTileLayout = new QHBoxLayout(offerTile);
    offerTileLayout->setContentsMargins(0, 0, 0, 0);
    auto *offerGlyph = new QLabel(offerTile);
    offerGlyph->setPixmap(Icons::pixmap(Icons::Name::Send, QStringLiteral("#B4BBFF"), 15));
    offerGlyph->setAlignment(Qt::AlignCenter);
    offerTileLayout->addWidget(offerGlyph, 0, Qt::AlignCenter);
    offerLayout->addWidget(offerTile, 0, Qt::AlignVCenter);
    auto *offerText = new QVBoxLayout;
    offerText->setSpacing(1);
    offerText->addWidget(Ui::label(tr("Remote file offer"), "offerTitle", m_offerBanner));
    m_offerLabel = Ui::label(QString(), "caption", m_offerBanner);
    m_offerLabel->setWordWrap(false);
    m_offerLabel->setMaximumWidth(280);
    offerText->addWidget(m_offerLabel);
    offerLayout->addLayout(offerText);
    m_autoAcceptOffer = new QCheckBox(tr("Auto-accept for this session"), m_offerBanner);
    offerLayout->addWidget(m_autoAcceptOffer, 0, Qt::AlignVCenter);
    auto *receiveFile = Ui::button(tr("Receive"), "primary", m_offerBanner);
    auto *declineFile = Ui::button(tr("Decline"), "secondary", m_offerBanner);
    offerLayout->addWidget(receiveFile, 0, Qt::AlignVCenter);
    offerLayout->addWidget(declineFile, 0, Qt::AlignVCenter);
    connect(receiveFile, &QPushButton::clicked, this, &ViewerWindow::acceptHostOffer);
    connect(declineFile, &QPushButton::clicked, this, &ViewerWindow::declineHostOffer);
    m_offerBanner->hide();

    m_chatSide = new QWidget(body);
    m_chatSide->setObjectName(QStringLiteral("chatSide"));
    m_chatSide->setFixedWidth(320);
    auto *sideLayout = new QVBoxLayout(m_chatSide);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(0);
    auto *chatHeader = new QWidget(m_chatSide);
    chatHeader->setObjectName(QStringLiteral("chatHeader"));
    auto *chatHeaderLayout = new QHBoxLayout(chatHeader);
    chatHeaderLayout->setContentsMargins(12, 10, 8, 10);
    chatHeaderLayout->setSpacing(8);
    m_sideTitle = Ui::label(QString(), "h3", chatHeader);
    chatHeaderLayout->addWidget(m_sideTitle, 1);
    auto *closeSide = Ui::button(tr("Close"), "ghost", chatHeader);
    connect(closeSide, &QPushButton::clicked, this, &ViewerWindow::closeSide);
    chatHeaderLayout->addWidget(closeSide);
    sideLayout->addWidget(chatHeader);

    auto *sideTabs = new QWidget(m_chatSide);
    sideTabs->setObjectName(QStringLiteral("sideTabs"));
    auto *sideTabsLayout = new QHBoxLayout(sideTabs);
    sideTabsLayout->setContentsMargins(12, 8, 12, 8);
    sideTabsLayout->setSpacing(6);
    m_chatTabButton = Ui::button(tr("Chat"), "pill", sideTabs);
    m_chatTabButton->setCheckable(true);
    m_chatTabButton->setAutoExclusive(true);
    connect(m_chatTabButton, &QPushButton::clicked, this, [this] { showSideTab(SideTab::Chat); });
    m_filesTabButton = Ui::button(tr("Files"), "pill", sideTabs);
    m_filesTabButton->setCheckable(true);
    m_filesTabButton->setAutoExclusive(true);
    connect(m_filesTabButton, &QPushButton::clicked, this, [this] { showSideTab(SideTab::Files); });
    sideTabsLayout->addWidget(m_chatTabButton);
    sideTabsLayout->addWidget(m_filesTabButton);
    sideTabsLayout->addStretch(1);
    sideLayout->addWidget(sideTabs);

    m_sideStack = new QStackedWidget(m_chatSide);
    m_sideStack->setObjectName(QStringLiteral("sideStack"));

    m_chatPage = new QWidget(m_sideStack);
    auto *chatPageLayout = new QVBoxLayout(m_chatPage);
    chatPageLayout->setContentsMargins(0, 0, 0, 0);
    chatPageLayout->setSpacing(0);
    m_chat = new ChatPanel(m_chatPage);
    chatPageLayout->addWidget(m_chat, 1);
    auto *chatFooter = Ui::caption(tr("Press Enter to send. Encrypted end to end."), m_chatPage);
    chatFooter->setContentsMargins(12, 4, 12, 10);
    chatFooter->setWordWrap(true);
    chatPageLayout->addWidget(chatFooter);
    m_sideStack->addWidget(m_chatPage);

    m_filesPanel = new FileTransferPanel(m_sideStack);
    connect(m_filesPanel, &FileTransferPanel::sendFileRequested, this, &ViewerWindow::chooseFilesToSend);
    connect(m_filesPanel, &FileTransferPanel::pauseRequested, this, &ViewerWindow::togglePauseSend);
    connect(m_filesPanel, &FileTransferPanel::cancelRequested, this, &ViewerWindow::cancelSend);
    connect(m_filesPanel, &FileTransferPanel::retryRequested, this, &ViewerWindow::retrySend);
    connect(m_filesPanel, &FileTransferPanel::dismissRequested, this, &ViewerWindow::dismissSend);
    m_sideStack->addWidget(m_filesPanel);
    sideLayout->addWidget(m_sideStack, 1);

    m_chatSide->hide();
    bodyLayout->addWidget(m_chatSide, 0);
    layout->addWidget(body, 1);
    connect(m_chat, &ChatPanel::sendRequested, this, &ViewerWindow::sendChatMessage);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *old, QWidget *now) {
        if (old == m_screen && now != m_screen) {
            releaseKeys();
        }
    });
    updateSideTabs();
    updateSendControls();

    const auto toggleFullscreen = [this] {
        if (isFullScreen()) {
            showNormal();
        } else {
            showFullScreen();
        }
        updateSideVisibility();
    };
    auto *shortcut = new QShortcut(QKeySequence(Qt::Key_F11), this);
    connect(shortcut, &QShortcut::activated, this, toggleFullscreen);
    connect(fullscreen, &QPushButton::clicked, this, toggleFullscreen);
    auto *chatShortcut = new QShortcut(QKeySequence(Qt::Key_F9), this);
    connect(chatShortcut, &QShortcut::activated, this, &ViewerWindow::toggleChat);
    connect(disconnect, &QPushButton::clicked, this, &QDialog::reject);
    connect(this, &QDialog::finished, this, [this]() {
        stopRecording();
        if (m_audio) {
            m_audio->stop();
        }
    });

    if (m_controller) {
        connect(m_controller, &ControllerService::videoFrameReceived, this, &ViewerWindow::showFrame);
        if (m_audio) {
            connect(m_controller, &ControllerService::audioReceived, m_audio,
                    &ViewerAudioController::onAudioChunk);
        }
        connect(m_controller, &ControllerService::closed, this, [this](const QString &) {
            stopRecording();
            if (m_audio) {
                m_audio->stop();
            }
        });
        connect(m_controller, &ControllerService::pongReceived, this, [this](int id) {
            if (id != m_pendingPingId) {
                return;
            }
            const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_pingSentMs;
            m_pingMs = qBound(1, static_cast<int>(elapsed), 9999);
            m_pendingPingId = -1;
        });
        connect(m_controller, &ControllerService::chatMessageReceived, this, [this](const QString &text) {
            m_chat->addMessage(m_hostName, text, false);
            if (m_sideOpen && m_sideTab == SideTab::Chat && !isFullScreen()) {
                m_chatUnread = 0;
            } else {
                ++m_chatUnread;
            }
            updateChatButton();
        });
        connect(m_controller, &ControllerService::notice, this, [this](const QString &message) {
            showNotice(message);
        });
        connect(m_controller, &ControllerService::clipboardFilesReceived, this,
                [this](const QStringList &paths) {
                    if (paths.size() == 1) {
                        showNotice(tr("Clipboard file received: %1")
                                       .arg(QFileInfo(paths.first()).fileName()));
                    } else {
                        showNotice(tr("Clipboard files received: %1").arg(paths.size()));
                    }
                });
        connect(m_controller, &ControllerService::fileSendProgress, this, &ViewerWindow::onFileSendProgress);
        connect(m_controller, &ControllerService::fileSendFinished, this, &ViewerWindow::onFileSendFinished);
        connect(m_controller, &ControllerService::hostFileOfferReceived, this, &ViewerWindow::onHostFileOffered);
        connect(m_controller, &ControllerService::hostFileOffersChanged, this, &ViewerWindow::syncHostOffer);
        connect(m_controller, &ControllerService::hostFileProgress, this, &ViewerWindow::onHostFileProgress);
        connect(m_controller, &ControllerService::hostFileReceiveFinished, this,
                &ViewerWindow::onHostFileReceiveFinished);
        if (!m_viewOnly && info.supportsClipboard) {
            m_controller->requestClipboard();
        }
    }

    auto *statsTimer = new QTimer(this);
    statsTimer->setInterval(1000);
    connect(statsTimer, &QTimer::timeout, this, &ViewerWindow::updateStats);
    connect(statsTimer, &QTimer::timeout, this, &ViewerWindow::updateRecordingUi);
    statsTimer->start();
    updateRecordingUi();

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

ViewerWindow::~ViewerWindow()
{
    if (m_recorder && m_recorder->isRecording()) {
        m_recorder->disconnect(this);
        m_recorder->stop();
    }
    if (m_audio) {
        m_audio->stop();
    }
    if (m_controller) {
        m_controller->disconnect(this);
        if (m_controller->isConnected()) {
            QString error;
            if (m_sending) {
                m_controller->cancelFileSend(&error);
            }
            if (!m_pendingOfferId.isEmpty()) {
                m_controller->respondToHostFileOffer(m_pendingOfferId, false, &error);
            }
        }
    }
    releaseAllInput();
}

bool ViewerWindow::controlActive() const
{
    return !m_viewOnly && m_controller && m_controller->isConnected() && !m_controller->isViewOnly();
}

void ViewerWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    m_screen->setFocus(Qt::OtherFocusReason);
}

void ViewerWindow::releaseKeys()
{
    const auto down = std::exchange(m_downKeys, {});
    m_pressedKeys.clear();
    if (!m_controller) {
        return;
    }
    for (auto it = down.cbegin(); it != down.cend(); ++it) {
        if (m_controller->isConnected()) {
            m_controller->sendKey(it.value().first, false, it.value().second);
        }
    }
}

void ViewerWindow::releaseMouseButtons()
{
    const QStringList buttons = m_pressedButtons.values();
    m_pressedButtons.clear();
    if (!m_controller || !m_controller->isConnected()) {
        return;
    }
    for (const QString &button : buttons) {
        m_controller->sendMouseButton(button, false, m_lastNx, m_lastNy);
    }
}

void ViewerWindow::releaseAllInput()
{
    releaseKeys();
    releaseMouseButtons();
}

bool ViewerWindow::mapPoint(const QPointF &point, bool clamp, double &nx, double &ny) const
{
    if (!m_screen || m_image.isNull()) {
        return false;
    }
    const double frameWidth = m_image.width();
    const double frameHeight = m_image.height();
    const double boundsWidth = m_screen->width();
    const double boundsHeight = m_screen->height();
    if (frameWidth <= 0 || frameHeight <= 0 || boundsWidth <= 0 || boundsHeight <= 0) {
        return false;
    }
    const double scale = qMin(boundsWidth / frameWidth, boundsHeight / frameHeight);
    const double renderedWidth = frameWidth * scale;
    const double renderedHeight = frameHeight * scale;
    const double offsetX = (boundsWidth - renderedWidth) / 2.0;
    const double offsetY = (boundsHeight - renderedHeight) / 2.0;
    double x = (point.x() - offsetX) / renderedWidth;
    double y = (point.y() - offsetY) / renderedHeight;
    if (clamp) {
        x = qBound(0.0, x, 1.0);
        y = qBound(0.0, y, 1.0);
    } else if (x < 0.0 || x > 1.0 || y < 0.0 || y > 1.0) {
        return false;
    }
    nx = x;
    ny = y;
    return true;
}

void ViewerWindow::handleKeyPress(QKeyEvent *event)
{
    if (!m_controller) {
        return;
    }
    const int key = event->key();
    if (VirtualKeys::isModifierKey(key)) {
        m_pressedKeys.insert(key);
        if (!event->isAutoRepeat() && !m_downKeys.contains(key)) {
            int vk = 0;
            bool extended = false;
            if (VirtualKeys::tryGetVirtualKey(key, event->modifiers(), vk, extended)
                && m_controller->sendKey(vk, true, extended)) {
                m_downKeys.insert(key, qMakePair(vk, extended));
            }
        }
        return;
    }

    m_pressedKeys.insert(key);
    bool ctrl = false;
    bool alt = false;
    bool win = false;
    for (const int pressed : m_pressedKeys) {
        ctrl = ctrl || VirtualKeys::isControlKey(pressed);
        alt = alt || VirtualKeys::isAltKey(pressed);
        win = win || VirtualKeys::isWindowsKey(pressed);
    }
    const bool shortcut = (ctrl && !alt) || (alt && !ctrl) || win;
    const QString text = VirtualKeys::printableText(event->text());

    if (!shortcut && !text.isEmpty()) {
        m_controller->sendText(text);
        return;
    }

    if (event->isAutoRepeat() || m_downKeys.contains(key)) {
        return;
    }
    int vk = 0;
    bool extended = false;
    if (VirtualKeys::tryGetVirtualKey(key, event->modifiers(), vk, extended)
        && m_controller->sendKey(vk, true, extended)) {
        m_downKeys.insert(key, qMakePair(vk, extended));
    }
}

void ViewerWindow::handleKeyRelease(QKeyEvent *event)
{
    const int key = event->key();
    if (event->isAutoRepeat()) {
        return;
    }
    m_pressedKeys.remove(key);
    const auto it = m_downKeys.constFind(key);
    if (it != m_downKeys.cend()) {
        const int vk = it.value().first;
        const bool extended = it.value().second;
        m_downKeys.erase(it);
        if (m_controller && m_controller->isConnected()) {
            m_controller->sendKey(vk, false, extended);
        }
    }
}

bool ViewerWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != m_screen) {
        return QDialog::eventFilter(watched, event);
    }

    if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
        auto *dragEvent = static_cast<QDragMoveEvent *>(event);
        if (canSendFiles() && dragEvent->mimeData() && dragEvent->mimeData()->hasUrls()) {
            dragEvent->acceptProposedAction();
        } else {
            dragEvent->ignore();
        }
        return true;
    }
    if (event->type() == QEvent::Drop) {
        auto *drop = static_cast<QDropEvent *>(event);
        if (!canSendFiles()) {
            drop->ignore();
            return true;
        }
        const QStringList files = localFilePaths(drop->mimeData());
        if (files.isEmpty()) {
            showNotice(tr("Drop files from local disk to send them."));
            drop->ignore();
            return true;
        }
        drop->acceptProposedAction();
        sendFiles(files);
        return true;
    }

    switch (event->type()) {
    case QEvent::Resize:
        positionOfferBanner();
        positionNotice();
        return false;
    case QEvent::InputMethod: {
        auto *ime = static_cast<QInputMethodEvent *>(event);
        if (controlActive() && !ime->commitString().isEmpty()) {
            const QString text = VirtualKeys::printableText(ime->commitString());
            if (!text.isEmpty()) {
                m_controller->sendText(text);
                return true;
            }
        }
        return false;
    }
    case QEvent::KeyPress: {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        const int key = keyEvent->key();
        if (key == Qt::Key_F9 || key == Qt::Key_F11) {
            return false;
        }
        if (key == Qt::Key_Escape && isFullScreen()) {
            if (!keyEvent->isAutoRepeat()) {
                showNormal();
                updateSideVisibility();
                m_swallowEscapeRelease = true;
            }
            return true;
        }
        if (!controlActive()) {
            // Keep Escape from closing the viewer through QDialog's reject shortcut.
            return key == Qt::Key_Escape;
        }
        handleKeyPress(keyEvent);
        return true;
    }
    case QEvent::KeyRelease: {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        const int key = keyEvent->key();
        if (key == Qt::Key_F9 || key == Qt::Key_F11) {
            return false;
        }
        if (key == Qt::Key_Escape && m_swallowEscapeRelease) {
            m_swallowEscapeRelease = false;
            return true;
        }
        if (!controlActive()) {
            return key == Qt::Key_Escape;
        }
        handleKeyRelease(keyEvent);
        return true;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseMove:
    case QEvent::Wheel:
        break;
    default:
        return QDialog::eventFilter(watched, event);
    }

    if (event->type() == QEvent::MouseMove) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (!controlActive()) {
            return false;
        }
        double nx = 0.0;
        double ny = 0.0;
        if (mapPoint(mouseEvent->position(), false, nx, ny)) {
            m_lastNx = nx;
            m_lastNy = ny;
            m_controller->sendMouseMove(nx, ny);
            return true;
        }
        return false;
    }

    if (event->type() == QEvent::Wheel) {
        auto *wheelEvent = static_cast<QWheelEvent *>(event);
        if (!controlActive()) {
            return false;
        }
        // Accumulate high-resolution trackpad deltas until they form whole wheel notches.
        m_wheelRemainder += wheelEvent->angleDelta().y();
        const int notches = m_wheelRemainder > 0 ? m_wheelRemainder / 120
                                                 : (m_wheelRemainder < 0 ? -((-m_wheelRemainder) / 120) : 0);
        if (notches == 0) {
            return true;
        }
        m_wheelRemainder -= notches * 120;
        m_controller->sendMouseWheel(notches * 120);
        return true;
    }

    auto *mouseEvent = static_cast<QMouseEvent *>(event);
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick) {
        m_screen->setFocus(Qt::MouseFocusReason);
        if (!controlActive()) {
            return true;
        }
        QString button;
        if (mouseEvent->button() == Qt::LeftButton) {
            button = QStringLiteral("left");
        } else if (mouseEvent->button() == Qt::RightButton) {
            button = QStringLiteral("right");
        } else if (mouseEvent->button() == Qt::MiddleButton) {
            button = QStringLiteral("middle");
        }
        double nx = m_lastNx;
        double ny = m_lastNy;
        if (!button.isEmpty() && mapPoint(mouseEvent->position(), true, nx, ny)) {
            m_lastNx = nx;
            m_lastNy = ny;
            if (m_controller->sendMouseButton(button, true, nx, ny)) {
                m_pressedButtons.insert(button);
            }
        }
        return true;
    }

    // MouseButtonRelease
    if (!controlActive()) {
        m_pressedButtons.clear();
        return true;
    }
    QString button;
    if (mouseEvent->button() == Qt::LeftButton) {
        button = QStringLiteral("left");
    } else if (mouseEvent->button() == Qt::RightButton) {
        button = QStringLiteral("right");
    } else if (mouseEvent->button() == Qt::MiddleButton) {
        button = QStringLiteral("middle");
    }
    double nx = m_lastNx;
    double ny = m_lastNy;
    if (!button.isEmpty() && mapPoint(mouseEvent->position(), true, nx, ny)) {
        m_lastNx = nx;
        m_lastNy = ny;
        if (m_controller->sendMouseButton(button, false, nx, ny)) {
            m_pressedButtons.remove(button);
        }
    }
    return true;
}

void ViewerWindow::showFrame(const VideoFramePacket &frame)
{
    if (frame.format == VideoFramePacket::kFormatJpeg && !frame.data.isEmpty()) {
        if (m_recorder) {
            m_recorder->writeFrame(frame);
        }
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
    positionOfferBanner();
    positionNotice();
}

void ViewerWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (canSendFiles() && event->mimeData() && event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void ViewerWindow::dropEvent(QDropEvent *event)
{
    if (!canSendFiles()) {
        event->ignore();
        return;
    }
    const QStringList files = localFilePaths(event->mimeData());
    if (files.isEmpty()) {
        showNotice(tr("Drop files from local disk to send them."));
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    sendFiles(files);
}

void ViewerWindow::showNotice(const QString &text)
{
    if (!m_notice || text.trimmed().isEmpty()) {
        return;
    }
    m_noticeLabel->setText(text);
    m_notice->adjustSize();
    positionNotice();
    m_notice->show();
    m_notice->raise();
    m_noticeTimer->start();
}

void ViewerWindow::positionOfferBanner()
{
    if (!m_offerBanner || !m_screen || !m_offerBanner->isVisible()) {
        return;
    }
    const int available = qMax(160, m_screen->width() - 32);
    m_offerLabel->setMaximumWidth(qMin(280, qMax(120, available - 360)));
    m_offerBanner->adjustSize();
    const int x = qMax(0, (m_screen->width() - m_offerBanner->width()) / 2);
    m_offerBanner->move(x, 14);
}

void ViewerWindow::positionNotice()
{
    if (!m_notice || !m_screen) {
        return;
    }
    const int available = qMax(160, m_screen->width() - 40);
    m_noticeLabel->setMaximumWidth(qMin(520, available - 28));
    m_notice->adjustSize();
    const int x = qMax(0, (m_screen->width() - m_notice->width()) / 2);
    int y = 14;
    if (m_offerBanner && m_offerBanner->isVisible()) {
        y = 14 + m_offerBanner->height() + 10;
    }
    m_notice->move(x, y);
}

void ViewerWindow::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        updateSideVisibility();
    } else if (event->type() == QEvent::ActivationChange && !isActiveWindow()) {
        // Losing focus (e.g. Alt+Tab) must not leave keys or buttons stuck on the remote host.
        releaseAllInput();
    }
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

void ViewerWindow::updateDisplays(const QList<DisplayInfo> &displays)
{
    const int selectedIndex = m_displays->currentIndex() >= 0 ? m_displays->currentData().toInt() : -1;
    const QSignalBlocker blocker(m_displays);
    m_displays->clear();
    if (displays.isEmpty()) {
        m_displays->addItem(tr("Primary display"), 0);
    } else {
        for (int i = 0; i < displays.size(); ++i) {
            const DisplayInfo &display = displays.at(i);
            const QString name = display.primary ? tr("Primary display") : tr("Display %1").arg(i + 1);
            const QString text = display.width > 0 && display.height > 0
                ? QStringLiteral("%1 · %2×%3").arg(name).arg(display.width).arg(display.height)
                : name;
            m_displays->addItem(text, i);
        }
        int target = 0;
        for (int i = 0; i < m_displays->count(); ++i) {
            if (m_displays->itemData(i).toInt() == selectedIndex) {
                target = i;
                break;
            }
        }
        m_displays->setCurrentIndex(target);
    }
    m_displays->setVisible(displays.size() > 1);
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
    const QString text = diagnosticsText();
    QGuiApplication::clipboard()->setText(text);
    if (m_controller) {
        m_controller->markLocalClipboardText(text);
    }
    showNotice(tr("Diagnostics copied to clipboard."));
}

void ViewerWindow::toggleChat()
{
    if (m_sideOpen && m_sideTab == SideTab::Chat) {
        closeSide();
        return;
    }
    showSideTab(SideTab::Chat);
}

void ViewerWindow::toggleFiles()
{
    if (m_sideOpen && m_sideTab == SideTab::Files) {
        closeSide();
        return;
    }
    showSideTab(SideTab::Files);
}

void ViewerWindow::showSideTab(SideTab tab)
{
    m_sideOpen = true;
    m_sideTab = tab;
    if (tab == SideTab::Chat) {
        m_chatUnread = 0;
    }
    updateSideTabs();
    updateSideVisibility();
    if (m_chatSide && m_chatSide->isVisible()) {
        if (tab == SideTab::Chat && m_chat) {
            m_chat->focusInput();
        } else if (m_screen) {
            m_screen->setFocus(Qt::OtherFocusReason);
        }
    }
}

void ViewerWindow::closeSide()
{
    if (!m_sideOpen) {
        return;
    }
    m_sideOpen = false;
    updateSideVisibility();
    if (m_screen) {
        m_screen->setFocus(Qt::OtherFocusReason);
    }
}

void ViewerWindow::updateSideVisibility()
{
    if (!m_chatSide) {
        return;
    }
    const bool wasVisible = m_chatSide->isVisible();
    const bool visible = m_sideOpen && !isFullScreen();
    m_chatSide->setVisible(visible);
    if (visible && m_sideTab == SideTab::Chat) {
        m_chatUnread = 0;
    }
    if (!visible && wasVisible && m_screen) {
        m_screen->setFocus(Qt::OtherFocusReason);
    }
    updateSideTabs();
    updateChatButton();
    updateFilesButton();
    positionOfferBanner();
    positionNotice();
}

void ViewerWindow::updateSideTabs()
{
    if (m_sideTitle) {
        m_sideTitle->setText(m_sideTab == SideTab::Chat ? tr("Chat with %1").arg(m_hostName)
                                                        : tr("Files & transfers"));
    }
    if (m_chatTabButton) {
        m_chatTabButton->setChecked(m_sideTab == SideTab::Chat);
    }
    if (m_filesTabButton) {
        m_filesTabButton->setChecked(m_sideTab == SideTab::Files);
    }
    if (m_sideStack) {
        m_sideStack->setCurrentWidget(m_sideTab == SideTab::Chat ? m_chatPage : m_filesPanel);
    }
}

void ViewerWindow::updateChatButton()
{
    if (!m_chatButton) {
        return;
    }
    m_chatButton->setText(m_chatUnread > 0 ? tr("Chat (%1)").arg(m_chatUnread) : tr("Chat"));
    m_chatButton->setChecked(m_sideOpen && m_sideTab == SideTab::Chat);
}

void ViewerWindow::updateFilesButton()
{
    if (m_filesButton) {
        m_filesButton->setChecked(m_sideOpen && m_sideTab == SideTab::Files);
    }
}

void ViewerWindow::toggleAudioMute()
{
    if (m_audio) {
        m_audio->toggleMute();
    }
}

void ViewerWindow::updateAudioButton()
{
    if (!m_audio || !m_audioButton) {
        return;
    }
    m_audioButton->setText(m_audio->buttonText());
    m_audioButton->setToolTip(m_audio->buttonToolTip());
}

void ViewerWindow::toggleRecording()
{
    if (!m_recorder) {
        return;
    }
    if (m_recorder->isRecording()) {
        stopRecording();
        return;
    }
    if (!m_controller || !m_controller->isConnected()) {
        updateRecordingUi();
        return;
    }
    m_recorder->start();
    updateRecordingUi();
}

void ViewerWindow::stopRecording()
{
    if (m_recorder && m_recorder->isRecording()) {
        m_recorder->stop();
    }
    updateRecordingUi();
}

void ViewerWindow::updateRecordingUi()
{
    if (!m_recorder || !m_recordButton) {
        return;
    }
    const bool recording = m_recorder->isRecording();
    const bool connected = m_controller && m_controller->isConnected();
    m_recordButton->setText(m_recorder->buttonText());
    m_recordButton->setEnabled(connected);
    m_recordButton->setIcon(Icons::pixmap(Icons::Name::Record,
                                          recording ? QStringLiteral("#FCA5A5") : QStringLiteral("#EF4444"), 13));
    if (m_recChip) {
        m_recChip->setText(m_recorder->elapsedText());
        m_recChip->setVisible(recording);
    }
}

void ViewerWindow::sendChatMessage(const QString &text)
{
    if (!m_controller || !m_controller->isConnected()) {
        m_chat->setStatus(tr("The session is disconnected."));
        return;
    }
    QString error;
    if (!m_controller->sendChat(text, &error)) {
        m_chat->setStatus(error.isEmpty() ? tr("Message not sent.") : error);
        return;
    }
    m_chat->setStatus(QString());
    m_chat->addMessage(tr("You"), text, true);
    m_chat->clearInput();
}

// ---- File transfer ----

bool ViewerWindow::canSendFiles() const
{
    return m_supportsFileTransfer && !m_viewOnly && m_controller && m_controller->isConnected()
        && !m_controller->isViewOnly() && !m_controller->isFileSendActive();
}

void ViewerWindow::chooseFilesToSend()
{
    if (m_sending || !canSendFiles()) {
        return;
    }
    const QStringList paths =
        QFileDialog::getOpenFileNames(this, tr("Send files to %1").arg(m_hostName));
    if (!paths.isEmpty()) {
        sendFiles(paths);
    }
}

void ViewerWindow::sendFiles(const QStringList &paths)
{
    if (paths.isEmpty()) {
        return;
    }
    if (m_sending) {
        showNotice(tr("A file send is already in progress."));
        return;
    }
    if (!canSendFiles()) {
        showNotice(tr("File transfer is unavailable in this session."));
        return;
    }
    QStringList valid;
    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (info.exists() && info.isFile()) {
            valid.append(info.absoluteFilePath());
        }
    }
    if (valid.isEmpty()) {
        showNotice(tr("Drop files from local disk to send them."));
        return;
    }
    m_sendQueue = valid;
    m_sendTotal = valid.size();
    m_sendDone = 0;
    m_sendFailed = 0;
    m_sendOrdinal = 0;
    m_sendFirstError.clear();
    m_lastSentName.clear();
    m_failedSendPaths.clear();
    m_sending = true;
    m_sendPaused = false;
    m_cancelRequested = false;
    showSideTab(SideTab::Files);
    updateSendControls();
    startNextSend();
}

void ViewerWindow::startNextSend()
{
    if (!m_sending) {
        return;
    }
    if (m_sendQueue.isEmpty()) {
        finishSendQueue(false);
        return;
    }
    const QString path = m_sendQueue.takeFirst();
    m_currentSendPath = path;
    m_currentSendName = QFileInfo(path).fileName();
    ++m_sendOrdinal;
    m_sendPaused = false;
    m_outgoingBytes = 0;
    m_outgoingTotal = QFileInfo(path).size();
    const QString text = formatTransferProgress(tr("Sending"), m_currentSendName, 0, m_outgoingTotal,
                                                m_sendOrdinal, m_sendTotal);
    updateOutgoingProgressUi(true, filePercent(0, m_outgoingTotal), text);
    showNotice(text);
    updateSendControls();
    const int attempt = ++m_sendAttempt;
    QString error;
    if (!m_controller->sendFile(path, &error)) {
        if (m_sending && m_sendAttempt == attempt) {
            completeCurrentSend(m_currentSendName, false,
                                error.trimmed().isEmpty() ? tr("Not sent") : error.trimmed());
        }
    }
}

void ViewerWindow::onFileSendProgress(const QString &transferId, qint64 bytes, qint64 total)
{
    Q_UNUSED(transferId);
    if (!m_sending) {
        return;
    }
    m_outgoingBytes = bytes;
    m_outgoingTotal = total;
    if (m_sendPaused) {
        return;
    }
    const QString text = formatTransferProgress(tr("Sending"), m_currentSendName, bytes, total,
                                                m_sendOrdinal, m_sendTotal);
    updateOutgoingProgressUi(true, filePercent(bytes, total), text);
}

void ViewerWindow::onFileSendFinished(const QString &fileName, bool ok, const QString &message)
{
    if (!m_sending) {
        return;
    }
    completeCurrentSend(fileName, ok, message);
}

void ViewerWindow::completeCurrentSend(const QString &fileName, bool ok, const QString &message)
{
    if (!m_sending) {
        return;
    }
    const QString name = fileName.trimmed().isEmpty() ? m_currentSendName : fileName.trimmed();
    const bool canceled = m_cancelRequested
        || message.contains(QStringLiteral("cancel"), Qt::CaseInsensitive);
    if (ok) {
        ++m_sendDone;
        m_lastSentName = name;
        addFileHistory(tr("Sent"), name, tr("Sent"), tr("To %1").arg(m_hostName));
    } else {
        const QString detail = message.trimmed().isEmpty() ? tr("Not sent") : message.trimmed();
        if (canceled) {
            addFileHistory(tr("Sent"), name, tr("Canceled"), detail);
        } else {
            addFileHistory(tr("Sent"), name, tr("Failed"), detail);
            ++m_sendFailed;
            if (m_sendFirstError.isEmpty()) {
                m_sendFirstError = QStringLiteral("%1: %2").arg(name, detail);
            }
        }
        if (!m_currentSendPath.isEmpty()) {
            m_failedSendPaths.append(m_currentSendPath);
        }
    }
    m_currentSendPath.clear();
    m_currentSendName.clear();
    const bool connected = m_controller && m_controller->isConnected();
    if (canceled) {
        m_failedSendPaths.append(m_sendQueue);
        m_sendQueue.clear();
        finishSendQueue(true);
        return;
    }
    if (!connected && !ok) {
        m_failedSendPaths.append(m_sendQueue);
        m_sendQueue.clear();
        finishSendQueue(false);
        return;
    }
    if (!m_sendQueue.isEmpty()) {
        startNextSend();
        return;
    }
    finishSendQueue(false);
}

void ViewerWindow::finishSendQueue(bool canceled)
{
    m_sending = false;
    m_sendPaused = false;
    m_cancelRequested = false;
    m_sendQueue.clear();
    m_currentSendPath.clear();
    m_currentSendName.clear();

    const int total = m_sendTotal;
    QString finalNotice;
    if (canceled) {
        finalNotice = m_sendDone > 0
            ? tr("File send canceled after %1 of %2 files.").arg(m_sendDone).arg(total)
            : tr("File send canceled.");
    } else if (m_sendFailed == 0 && m_sendDone == total && total > 0) {
        finalNotice = total == 1 ? tr("File sent: %1").arg(m_lastSentName)
                                 : tr("Sent %1 files.").arg(m_sendDone);
    } else if (m_sendDone == 0) {
        finalNotice = m_sendFailed > 0
            ? tr("File not sent: %1").arg(m_sendFirstError.isEmpty() ? tr("Unknown error")
                                                                     : m_sendFirstError)
            : tr("File not sent: the connection was lost.");
    } else if (!m_controller || !m_controller->isConnected()) {
        finalNotice = tr("Sent %1 of %2 files before the connection was lost.")
                          .arg(m_sendDone)
                          .arg(total);
    } else {
        finalNotice = tr("Sent %1 of %2 files; %3 failed.").arg(m_sendDone).arg(total).arg(m_sendFailed);
    }
    updateOutgoingProgressUi(false, 0, QString());
    updateSendControls();
    if (!finalNotice.isEmpty()) {
        showNotice(finalNotice);
    }
}

void ViewerWindow::togglePauseSend()
{
    if (!m_sending || !m_controller) {
        return;
    }
    const bool paused = !m_sendPaused;
    if (!m_controller->setFileSendPaused(paused)) {
        return;
    }
    m_sendPaused = paused;
    const QString text = formatTransferProgress(paused ? tr("Paused") : tr("Sending"), m_currentSendName,
                                                m_outgoingBytes, m_outgoingTotal, m_sendOrdinal, m_sendTotal);
    updateOutgoingProgressUi(true, filePercent(m_outgoingBytes, m_outgoingTotal), text);
    showNotice(text);
    updateSendControls();
}

void ViewerWindow::cancelSend()
{
    if (!m_sending || !m_controller) {
        return;
    }
    m_cancelRequested = true;
    QString error;
    if (!m_controller->cancelFileSend(&error)) {
        if (m_sending) {
            completeCurrentSend(m_currentSendName, false, tr("Transfer canceled."));
        }
    } else if (m_sending) {
        // The controller emits fileSendFinished synchronously; handle a non-signalling state too.
        completeCurrentSend(m_currentSendName, false, tr("Transfer canceled."));
    }
}

void ViewerWindow::retrySend()
{
    if (m_sending || m_failedSendPaths.isEmpty()) {
        return;
    }
    const QStringList paths = m_failedSendPaths;
    sendFiles(paths);
}

void ViewerWindow::dismissSend()
{
    if (m_sending) {
        return;
    }
    m_failedSendPaths.clear();
    updateOutgoingProgressUi(false, 0, QString());
    updateSendControls();
    if (m_noticeTimer) {
        m_noticeTimer->stop();
    }
    if (m_notice) {
        m_notice->hide();
    }
}

void ViewerWindow::updateSendControls()
{
    const bool canStart = canSendFiles() && !m_sending;
    if (m_sendFileButton) {
        m_sendFileButton->setVisible(m_supportsFileTransfer && canStart);
    }
    if (m_filesPanel) {
        const bool canRetry = !m_sending && !m_failedSendPaths.isEmpty() && canSendFiles();
        const bool canDismiss = !m_sending && !m_failedSendPaths.isEmpty();
        m_filesPanel->setTransferState(canStart, m_sending, m_sendPaused, canRetry, canDismiss);
    }
}

void ViewerWindow::updateOutgoingProgressUi(bool visible, int percent, const QString &text)
{
    m_hasOutgoingProgress = visible;
    m_outgoingPercent = visible ? percent : 0;
    m_outgoingText = visible ? text : QString();
    if (m_compactOutgoing) {
        m_compactOutgoing->setVisible(visible);
        if (visible) {
            m_compactOutgoing->setProgress(percent, text);
        }
    }
    if (m_filesPanel) {
        m_filesPanel->setOutgoingProgress(visible, percent, text);
    }
    updateCompactProgress();
}

void ViewerWindow::updateIncomingProgressUi(bool visible, int percent, const QString &text)
{
    m_hasIncomingProgress = visible;
    m_incomingPercent = visible ? percent : 0;
    m_incomingText = visible ? text : QString();
    if (m_compactIncoming) {
        m_compactIncoming->setVisible(visible);
        if (visible) {
            m_compactIncoming->setProgress(percent, text);
        }
    }
    if (m_filesPanel) {
        m_filesPanel->setIncomingProgress(visible, percent, text);
    }
    updateCompactProgress();
}

void ViewerWindow::updateCompactProgress()
{
    if (m_progressBox) {
        m_progressBox->setVisible(m_hasOutgoingProgress || m_hasIncomingProgress);
    }
}

void ViewerWindow::onHostFileOffered(const HostFileOffer &offer)
{
    if (!m_controller) {
        return;
    }
    if (!m_supportsFileTransfer) {
        QString error;
        m_controller->respondToHostFileOffer(offer.transferId, false, &error);
        return;
    }
    if (m_autoAcceptOffers) {
        m_respondingOffer = true;
        QString error;
        const bool ok = m_controller->respondToHostFileOffer(offer.transferId, true, &error);
        m_respondingOffer = false;
        if (!ok) {
            const QString detail = error.trimmed().isEmpty() ? tr("Not received") : error.trimmed();
            addFileHistory(tr("Received"), offer.fileName, tr("Failed"), detail);
            showNotice(tr("File not received: %1").arg(detail));
        }
        return;
    }
    if (!m_pendingOfferId.isEmpty()) {
        QString error;
        m_controller->respondToHostFileOffer(offer.transferId, false, &error);
        return;
    }
    m_pendingOfferId = offer.transferId;
    m_pendingOfferName = offer.fileName;
    m_pendingOfferSize = offer.fileSize;
    m_pendingOfferResumeOffset = offer.resumeOffset;
    QString text = QStringLiteral("%1 · %2").arg(offer.fileName, SessionDiagnostics::formatBytes(offer.fileSize));
    if (offer.resumeOffset > 0 && offer.fileSize > 0) {
        text += tr(" · resume at %1%").arg(filePercent(offer.resumeOffset, offer.fileSize));
    }
    if (m_offerLabel) {
        m_offerLabel->setText(text);
        m_offerLabel->setToolTip(text);
    }
    if (m_autoAcceptOffer) {
        m_autoAcceptOffer->setChecked(false);
    }
    showSideTab(SideTab::Files);
    if (m_offerBanner) {
        m_offerBanner->show();
        positionOfferBanner();
        m_offerBanner->raise();
    }
    positionNotice();
}

void ViewerWindow::syncHostOffer()
{
    if (m_pendingOfferId.isEmpty() || m_respondingOffer || !m_controller) {
        return;
    }
    bool stillPending = false;
    const QList<HostFileOffer> offers = m_controller->pendingHostFileOffers();
    for (const HostFileOffer &offer : offers) {
        if (QString::compare(offer.transferId, m_pendingOfferId, Qt::CaseInsensitive) == 0) {
            stillPending = true;
            break;
        }
    }
    if (!stillPending) {
        const QString name = m_pendingOfferName;
        clearOfferUi();
        showNotice(tr("File offer expired: %1").arg(name));
    }
}

void ViewerWindow::acceptHostOffer()
{
    if (m_pendingOfferId.isEmpty() || !m_controller) {
        return;
    }
    const QString id = m_pendingOfferId;
    const QString name = m_pendingOfferName;
    const bool remember = m_autoAcceptOffer && m_autoAcceptOffer->isChecked();
    if (m_autoAcceptOffer) {
        m_autoAcceptOffer->setChecked(false);
    }
    m_respondingOffer = true;
    QString error;
    const bool ok = m_controller->respondToHostFileOffer(id, true, &error);
    m_respondingOffer = false;
    if (!ok) {
        clearOfferUi();
        const QString detail = error.trimmed().isEmpty() ? tr("The offer is no longer available.")
                                                         : error.trimmed();
        addFileHistory(tr("Received"), name, tr("Failed"), detail);
        showNotice(tr("File not received: %1").arg(detail));
        return;
    }
    if (remember) {
        m_autoAcceptOffers = true;
    }
    clearOfferUi();
}

void ViewerWindow::declineHostOffer()
{
    if (m_pendingOfferId.isEmpty() || !m_controller) {
        return;
    }
    const QString id = m_pendingOfferId;
    const QString name = m_pendingOfferName;
    if (m_autoAcceptOffer) {
        m_autoAcceptOffer->setChecked(false);
    }
    m_respondingOffer = true;
    QString error;
    const bool ok = m_controller->respondToHostFileOffer(id, false, &error);
    m_respondingOffer = false;
    clearOfferUi();
    if (ok) {
        addFileHistory(tr("Received"), name, tr("Declined"), tr("You declined the file."));
        showNotice(tr("Declined %1.").arg(name));
    } else if (!error.trimmed().isEmpty()) {
        showNotice(error.trimmed());
    }
}

void ViewerWindow::clearOfferUi()
{
    m_pendingOfferId.clear();
    m_pendingOfferName.clear();
    m_pendingOfferSize = 0;
    m_pendingOfferResumeOffset = 0;
    if (m_autoAcceptOffer) {
        m_autoAcceptOffer->setChecked(false);
    }
    if (m_offerBanner) {
        m_offerBanner->hide();
    }
    positionOfferBanner();
    positionNotice();
}

void ViewerWindow::onHostFileProgress(const QString &transferId, const QString &fileName, qint64 bytes,
                                      qint64 total, bool resumed)
{
    Q_UNUSED(transferId);
    if (!m_controller) {
        return;
    }
    if (!m_pendingOfferId.isEmpty() && !m_respondingOffer) {
        return;
    }
    m_incomingResumed = resumed;
    const QString text = formatTransferProgress(resumed ? tr("Resuming") : tr("Receiving"), fileName, bytes,
                                                total, 1, 1);
    updateIncomingProgressUi(true, filePercent(bytes, total), text);
}

void ViewerWindow::onHostFileReceiveFinished(const QString &transferId, const QString &fileName,
                                             const QString &path, bool ok, bool canceled,
                                             const QString &message)
{
    Q_UNUSED(path);
    if (!m_pendingOfferId.isEmpty()
        && QString::compare(transferId, m_pendingOfferId, Qt::CaseInsensitive) == 0) {
        clearOfferUi();
    }
    const bool wasResumed = m_incomingResumed;
    m_incomingResumed = false;
    updateIncomingProgressUi(false, 0, QString());
    const QString name = fileName.trimmed().isEmpty() ? tr("file") : fileName.trimmed();
    if (ok) {
        const QString status = wasResumed ? tr("Received (resumed)") : tr("Received");
        addFileHistory(tr("Received"), name, status, tr("From %1").arg(m_hostName));
        const QString resumedText = wasResumed ? tr(" (resumed)") : QString();
        showNotice(tr("File received%1: %2").arg(resumedText, name));
    } else if (canceled) {
        addFileHistory(tr("Received"), name, tr("Canceled"), tr("Transfer canceled"));
        showNotice(tr("File transfer canceled."));
    } else {
        const QString detail = message.trimmed().isEmpty() ? tr("Not received") : message.trimmed();
        addFileHistory(tr("Received"), name, tr("Failed"), detail);
        showNotice(tr("File not received: %1").arg(detail));
    }
}

void ViewerWindow::addFileHistory(const QString &direction, const QString &fileName,
                                  const QString &status, const QString &detail)
{
    if (!m_filesPanel) {
        return;
    }
    FileTransferPanel::HistoryEntry entry;
    entry.direction = direction;
    entry.fileName = fileName;
    entry.status = status;
    entry.detail = detail;
    entry.timestampUtc = QDateTime::currentDateTimeUtc();
    m_filesPanel->addHistory(entry);
}

} // namespace drishti
