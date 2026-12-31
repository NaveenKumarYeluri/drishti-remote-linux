#include "viewer_window.h"

#include "chat_panel.h"
#include "core/protocol/packets.h"
#include "core/services/controller_service.h"
#include "core/services/session_diagnostics.h"
#include "app/services/virtual_keys.h"
#include "styles/icons.h"
#include "styles/ui_helpers.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPalette>
#include <QPushButton>
#include <QShortcut>
#include <QShowEvent>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>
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
    } else {
        auto *controlChip = Ui::chip(tr("CONTROL"), "chipOnline", toolbar);
        controlChip->setToolTip(tr("Mouse and keyboard input is sent to the remote PC"));
        actionRow->addWidget(controlChip, 0, Qt::AlignVCenter);
    }
    actionRow->addStretch();

    m_chatButton = Ui::button(tr("Chat"), "secondary", toolbar);
    m_chatButton->setCheckable(true);
    m_chatButton->setIcon(Icons::pixmap(Icons::Name::Chat, qApp->palette().color(QPalette::WindowText).name(), 13));
    m_chatButton->setIconSize(QSize(14, 14));
    m_chatButton->setToolTip(tr("Open encrypted in-session chat (F9)"));
    connect(m_chatButton, &QPushButton::clicked, this, &ViewerWindow::toggleChat);
    actionRow->addWidget(m_chatButton, 0, Qt::AlignVCenter);

    auto *fullscreen = Ui::button(tr("Fullscreen"), "secondary", toolbar);
    fullscreen->setIcon(Icons::pixmap(Icons::Name::Monitor, qApp->palette().color(QPalette::WindowText).name(), 13));
    fullscreen->setToolTip(tr("Toggle fullscreen (F11)"));
    actionRow->addWidget(fullscreen, 0, Qt::AlignVCenter);

    auto *disconnect = Ui::button(tr("Disconnect"), "dangerOutline", toolbar);
    actionRow->addWidget(disconnect, 0, Qt::AlignVCenter);
    toolbarLayout->addLayout(actionRow);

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

    m_chatSide = new QWidget(body);
    m_chatSide->setObjectName(QStringLiteral("chatSide"));
    m_chatSide->setFixedWidth(310);
    auto *sideLayout = new QVBoxLayout(m_chatSide);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(0);
    auto *chatHeader = new QWidget(m_chatSide);
    chatHeader->setObjectName(QStringLiteral("chatHeader"));
    auto *chatHeaderLayout = new QHBoxLayout(chatHeader);
    chatHeaderLayout->setContentsMargins(12, 10, 8, 10);
    chatHeaderLayout->setSpacing(8);
    chatHeaderLayout->addWidget(Ui::label(tr("Chat with %1").arg(m_hostName), "h3", chatHeader), 1);
    auto *closeChat = Ui::button(tr("Close"), "ghost", chatHeader);
    connect(closeChat, &QPushButton::clicked, this, [this] {
        if (m_chatOpen) {
            toggleChat();
        }
    });
    chatHeaderLayout->addWidget(closeChat);
    sideLayout->addWidget(chatHeader);
    m_chat = new ChatPanel(m_chatSide);
    sideLayout->addWidget(m_chat, 1);
    auto *chatFooter = Ui::caption(tr("Press Enter to send. Encrypted end to end."), m_chatSide);
    chatFooter->setContentsMargins(12, 4, 12, 10);
    chatFooter->setWordWrap(true);
    sideLayout->addWidget(chatFooter);
    m_chatSide->hide();
    bodyLayout->addWidget(m_chatSide, 0);
    layout->addWidget(body, 1);
    connect(m_chat, &ChatPanel::sendRequested, this, &ViewerWindow::sendChatMessage);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *old, QWidget *now) {
        if (old == m_screen && now != m_screen) {
            releaseKeys();
        }
    });

    const auto toggleFullscreen = [this] {
        if (isFullScreen()) {
            showNormal();
        } else {
            showFullScreen();
        }
        updateChatVisibility();
    };
    auto *shortcut = new QShortcut(QKeySequence(Qt::Key_F11), this);
    connect(shortcut, &QShortcut::activated, this, toggleFullscreen);
    connect(fullscreen, &QPushButton::clicked, this, toggleFullscreen);
    auto *chatShortcut = new QShortcut(QKeySequence(Qt::Key_F9), this);
    connect(chatShortcut, &QShortcut::activated, this, &ViewerWindow::toggleChat);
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
        connect(m_controller, &ControllerService::chatMessageReceived, this, [this](const QString &text) {
            m_chat->addMessage(m_hostName, text, false);
            if (m_chatSide->isVisible()) {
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
        if (!m_viewOnly && info.supportsClipboard) {
            m_controller->requestClipboard();
        }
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

ViewerWindow::~ViewerWindow()
{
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

    switch (event->type()) {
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
                updateChatVisibility();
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
    positionNotice();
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

void ViewerWindow::positionNotice()
{
    if (!m_notice || !m_screen) {
        return;
    }
    const int available = qMax(160, m_screen->width() - 40);
    m_noticeLabel->setMaximumWidth(qMin(520, available - 28));
    m_notice->adjustSize();
    const int x = qMax(0, (m_screen->width() - m_notice->width()) / 2);
    m_notice->move(x, 14);
}

void ViewerWindow::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        updateChatVisibility();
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
    m_chatOpen = !m_chatOpen;
    if (m_chatOpen) {
        m_chatUnread = 0;
    }
    updateChatVisibility();
    if (m_chatOpen && m_chatSide->isVisible()) {
        m_chat->focusInput();
    } else if (m_screen) {
        m_screen->setFocus(Qt::OtherFocusReason);
    }
}

void ViewerWindow::updateChatVisibility()
{
    if (!m_chatSide || !m_chatButton) {
        return;
    }
    const bool wasVisible = m_chatSide->isVisible();
    const bool visible = m_chatOpen && !isFullScreen();
    m_chatSide->setVisible(visible);
    if (visible) {
        m_chatUnread = 0;
    } else if (wasVisible && m_screen) {
        m_screen->setFocus(Qt::OtherFocusReason);
    }
    m_chatButton->setChecked(m_chatOpen);
    updateChatButton();
    positionNotice();
}

void ViewerWindow::updateChatButton()
{
    if (!m_chatButton) {
        return;
    }
    m_chatButton->setText(m_chatUnread > 0 ? tr("Chat (%1)").arg(m_chatUnread) : tr("Chat"));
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

} // namespace drishti
