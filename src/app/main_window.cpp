#include "main_window.h"

#include "core/net/endpoint_parser.h"
#include "core/protocol/guid.h"
#include "core/services/controller_service.h"
#include "core/services/host_service.h"
#include "core/services/session_diagnostics.h"
#include "core/storage/address_book.h"
#include "core/storage/session_history.h"
#include "core/transport/proxy_rules.h"
#include "app/services/app_log.h"
#include "app/services/local_relay_manager.h"
#include "app/services/recordings_library.h"
#include "app/services/update_service.h"
#include "host_chat_dialog.h"
#include "platform/linux_audio.h"
#include "platform/linux_clipboard.h"
#include "platform/linux_paths.h"
#include "platform/linux_platform.h"
#include "platform/linux_session.h"
#include "platform/portal_screen_capture.h"
#include "platform/uinput_input_sink.h"
#include "platform/xdg_autostart.h"
#include "platform/x11_input_sink.h"
#include "platform/x11_screen_capture.h"
#include "recording_window.h"
#include "styles/theme.h"
#include "styles/ui_helpers.h"
#include "viewer_window.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QLocale>
#include <QStyle>
#include <QStatusBar>
#include <QUrl>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPalette>
#include <QProgressBar>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace drishti {

namespace {

using namespace Ui;

constexpr int kSidebarWidth = 252;

QVBoxLayout *pageLayout(QWidget *page, int spacing = 18)
{
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(30, 26, 30, 30);
    layout->setSpacing(spacing);
    layout->addStretch();
    return layout;
}

/// Inserts a widget above the trailing stretch of a page layout.
void addRow(QVBoxLayout *layout, QWidget *widget)
{
    layout->insertWidget(layout->count() - 1, widget);
}

void addRow(QVBoxLayout *layout, QLayout *row)
{
    layout->insertLayout(layout->count() - 1, row);
}

QVBoxLayout *cardLayout(QFrame *card, int margins = 20, int spacing = 12)
{
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(margins, margins, margins, margins);
    layout->setSpacing(spacing);
    return layout;
}

QWidget *headerRow(const QString &title, const QString &subtitleText, QWidget *parent)
{
    auto *header = new QWidget(parent);
    auto *row = new QHBoxLayout(header);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(16);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(4);
    titles->addWidget(h1(title, header));
    titles->addWidget(subtitle(subtitleText, header));
    row->addLayout(titles, 1);
    return header;
}

QWidget *field(QWidget *parent, const QString &captionText, QWidget *input, const QString &hint = QString())
{
    auto *container = new QWidget(parent);
    auto *layout = new QVBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(caption(captionText, container));
    layout->addWidget(input);
    if (!hint.isEmpty()) {
        layout->addWidget(caption(hint, container));
    }
    return container;
}

QLineEdit *lineEdit(QWidget *parent, const QString &placeholder)
{
    auto *edit = new QLineEdit(parent);
    edit->setPlaceholderText(placeholder);
    edit->setMinimumHeight(38);
    return edit;
}

void clearLayout(QLayout *layout)
{
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            delete widget;
        }
        if (QLayout *child = item->layout()) {
            clearLayout(child);
        }
        delete item;
    }
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_settings(m_store.load())
    , m_recordingsDirectory(LinuxPaths::recordingsDir())
{
    Theme::apply(*qApp, m_settings.theme);
    m_clipboard = new LinuxClipboard(this);
    m_localRelay = new LocalRelayManager(this);
    m_updater = new UpdateService(this);
    connect(m_localRelay, &LocalRelayManager::stateChanged, this, &MainWindow::refreshLocalRelayUi);
    connect(m_localRelay, &LocalRelayManager::controlFinished, this,
            [this](const QString &action, bool ok, const QString &message) {
                if (!ok) {
                    setRelayStatus(message, true);
                    refreshLocalRelayUi();
                    return;
                }
                const QString verb = action == QLatin1String("pause") ? tr("paused")
                    : action == QLatin1String("resume")                 ? tr("resumed")
                    : action == QLatin1String("shutdown")               ? tr("stopping")
                                                                        : action;
                statusBar()->showMessage(tr("Local relay %1.").arg(verb), 3000);
                refreshLocalRelayUi();
            });
    connect(m_updater, &UpdateService::stateChanged, this, &MainWindow::refreshUpdateUi);
    connect(m_updater, &UpdateService::downloadProgressChanged, this,
            [this](qint64, qint64) { refreshUpdateUi(); });
    connect(m_updater, &UpdateService::checkFinished, this, &MainWindow::onUpdateCheckFinished);
    connect(m_updater, &UpdateService::downloadFinished, this,
            [this](bool ok) {
                if (ok) {
                    statusBar()->showMessage(tr("Update staged and ready to install."), 4000);
                }
                refreshUpdateUi();
            });
    setWindowTitle(QStringLiteral("Drishti Remote"));
    setWindowIcon(Icons::appIcon());
    resize(1200, 760);
    setMinimumSize(860, 540);
    setupUi();
    refreshLocalRelayUi();
    refreshUpdateUi();
    QTimer::singleShot(1200, this, &MainWindow::maybeAutoCheckUpdates);
}

MainWindow::~MainWindow()
{
    if (m_host) {
        m_host->stop();
    }
    if (m_portalScreen) {
        m_portalScreen->stop();
    }
    if (m_controller) {
        m_controller->disconnect(this);
        m_controller->disconnectFromHost();
    }
    if (m_localRelay) {
        m_localRelay->shutdownNow();
    }
}

void MainWindow::setupUi()
{
    auto *central = new QWidget(this);
    auto *layout = new QHBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createSidebar());
    layout->addWidget(createContent(), 1);
    setCentralWidget(central);
    navigateTo(Page::Home);
}

QWidget *MainWindow::createSidebar()
{
    auto *sidebar = new QWidget(this);
    sidebar->setObjectName(QStringLiteral("sidebar"));
    sidebar->setFixedWidth(kSidebarWidth);
    auto *layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Brand header
    auto *brand = new QWidget(sidebar);
    auto *brandLayout = new QHBoxLayout(brand);
    brandLayout->setContentsMargins(18, 24, 18, 22);
    brandLayout->setSpacing(12);
    auto *logo = new QLabel(brand);
    logo->setPixmap(Icons::appIcon().pixmap(42, 42));
    logo->setFixedSize(42, 42);
    auto *brandText = new QVBoxLayout;
    brandText->setSpacing(1);
    brandText->addWidget(label(QStringLiteral("Drishti Remote"), "brandName", brand));
    brandText->addWidget(label(QStringLiteral("See and control, anywhere"), "brandTagline", brand));
    brandLayout->addWidget(logo, 0, Qt::AlignVCenter);
    brandLayout->addLayout(brandText, 1);
    layout->addWidget(brand);

    // Navigation
    auto *nav = new QVBoxLayout;
    nav->setContentsMargins(12, 4, 12, 0);
    nav->setSpacing(4);
    const auto addNav = [this, nav, sidebar](Page page, const QString &title, Icons::Name icon) {
        auto *b = new NavButton(title, icon, sidebar);
        nav->addWidget(b);
        m_navButtons.insert(page, b);
        connect(b, &NavButton::clicked, this, [this, page]() { navigateTo(page); });
    };
    addNav(Page::Home, tr("This PC"), Icons::Name::Home);
    addNav(Page::Connect, tr("Connect"), Icons::Name::Connect);
    addNav(Page::Sessions, tr("Sessions"), Icons::Name::Sessions);
    addNav(Page::Recordings, tr("Recordings"), Icons::Name::Recordings);
    addNav(Page::Settings, tr("Settings"), Icons::Name::Settings);
    addNav(Page::Unattended, tr("Unattended"), Icons::Name::Lock);
    addNav(Page::About, tr("About"), Icons::Name::About);
    layout->addLayout(nav);
    layout->addStretch();

    // "THIS PC" summary card
    auto *thisPc = new QFrame(sidebar);
    thisPc->setObjectName(QStringLiteral("thisPcCard"));
    auto *thisPcLayout = new QVBoxLayout(thisPc);
    thisPcLayout->setContentsMargins(12, 12, 12, 12);
    thisPcLayout->setSpacing(5);
    thisPcLayout->addWidget(label(QStringLiteral("THIS PC"), "label", thisPc));
    thisPcLayout->addWidget(label(m_settings.deviceId, "codeSmall", thisPc));
    m_sharingSummary = caption(tr("Screen sharing off"), thisPc);
    thisPcLayout->addWidget(m_sharingSummary);
    auto *thisPcWrap = new QWidget(sidebar);
    auto *thisPcWrapLayout = new QVBoxLayout(thisPcWrap);
    thisPcWrapLayout->setContentsMargins(14, 10, 14, 16);
    thisPcWrapLayout->addWidget(thisPc);
    layout->addWidget(thisPcWrap);
    return sidebar;
}

QWidget *MainWindow::createContent()
{
    auto *content = new QWidget(this);
    content->setObjectName(QStringLiteral("pageRoot"));
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_banner = new QFrame(content);
    m_banner->setObjectName(QStringLiteral("banner"));
    auto *bannerLayout = new QHBoxLayout(m_banner);
    bannerLayout->setContentsMargins(22, 10, 22, 10);
    bannerLayout->setSpacing(12);
    auto *dot = new QLabel(m_banner);
    dot->setPixmap(Icons::pixmap(Icons::Name::Sessions, QStringLiteral("#EF4444"), 10));
    dot->setFixedSize(10, 10);
    m_bannerText = label(QString(), "bannerText", m_banner);
    auto *endButton = button(tr("End session"), "danger", m_banner);
    connect(endButton, &QPushButton::clicked, this, [this]() {
        finishConnection(tr("Disconnected."), QStringLiteral("completed"));
    });
    bannerLayout->addWidget(dot, 0, Qt::AlignVCenter);
    bannerLayout->addWidget(m_bannerText, 1);
    bannerLayout->addWidget(endButton);
    m_banner->hide();
    layout->addWidget(m_banner);

    m_stack = new QStackedWidget(content);
    layout->addWidget(m_stack, 1);
    addPage(Page::Home, createHomePage());
    addPage(Page::Connect, createConnectPage());
    addPage(Page::Sessions, createSessionsPage());
    addPage(Page::Recordings, createRecordingsPage());
    addPage(Page::Settings, createSettingsPage());
    addPage(Page::Unattended, createUnattendedPage());
    addPage(Page::About, createAboutPage());
    return content;
}

void MainWindow::addPage(Page page, QWidget *content)
{
    auto *scroll = new QScrollArea(m_stack);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(content);
    const int index = m_stack->addWidget(scroll);
    Q_ASSERT(index == static_cast<int>(page));
}

QWidget *MainWindow::wrapPage(QWidget *inner, int maxWidth) const
{
    inner->setObjectName(QStringLiteral("pageRoot"));
    inner->setMaximumWidth(maxWidth > 0 ? maxWidth : QWIDGETSIZE_MAX);
    auto *outer = new QWidget;
    outer->setObjectName(QStringLiteral("pageRoot"));
    auto *layout = new QHBoxLayout(outer);
    layout->setContentsMargins(0, 0, 0, 0);
    if (maxWidth > 0) {
        layout->addStretch(1);
        layout->addWidget(inner, 1000);
        layout->addStretch(1);
    } else {
        layout->addWidget(inner, 1);
    }
    return outer;
}

void MainWindow::navigateTo(Page page)
{
    m_stack->setCurrentIndex(static_cast<int>(page));
    for (auto it = m_navButtons.cbegin(); it != m_navButtons.cend(); ++it) {
        it.value()->setChecked(it.key() == page);
    }
    if (page == Page::Recordings) {
        refreshRecordings();
    } else if (page == Page::Unattended) {
        refreshUnattendedUi();
    }
}

// ---------------------------------------------------------------- This PC

QWidget *MainWindow::createHomePage()
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);

    auto *header = headerRow(tr("This PC"),
                             tr("View this device’s details or connect to a remote computer."),
                             page);
    auto *connectShortcut = button(tr("Connect to a device"), "primary", header, Icons::Name::Connect);
    connect(connectShortcut, &QPushButton::clicked, this, [this]() { navigateTo(Page::Connect); });
    header->layout()->addWidget(connectShortcut);
    addRow(layout, header);

    auto *sharing = subtle(page);
    auto *sharingLayout = cardLayout(sharing, 14, 8);
    m_acceptConnections = new QCheckBox(tr("Accept connections"), sharing);
    m_hostStatus = caption(tr("Screen sharing is off. Turn it on to allow connection requests."), sharing);
    if (LinuxSession::isX11()) {
        // X11 hosting is always available through XRandR/XTest.
    } else if (LinuxSession::isWayland()) {
        QString reason;
        if (PortalScreenCapture::isSupported(&reason)) {
            const QFileInfo uinput(QStringLiteral("/dev/uinput"));
            if (!(uinput.exists() && uinput.isWritable())) {
                m_hostStatus->setText(
                    tr("Screen sharing uses the system portal. Input control needs /dev/uinput access, so sessions will be view-only."));
            }
        } else {
            m_acceptConnections->setEnabled(false);
            m_hostStatus->setText(
                tr("Wayland screen sharing is unavailable: %1. You can still connect to other computers.")
                    .arg(reason));
        }
    } else {
        m_acceptConnections->setEnabled(false);
        m_hostStatus->setText(
            tr("Hosting requires an X11 or Wayland desktop. You can still connect to other computers."));
    }
    connect(m_acceptConnections, &QCheckBox::toggled, this, &MainWindow::setHosting);
    sharingLayout->addWidget(m_acceptConnections);
    sharingLayout->addWidget(m_hostStatus);
    addRow(layout, sharing);

    // Device ID + security code
    auto *cards = new QWidget(page);
    auto *cardsLayout = new QHBoxLayout(cards);
    cardsLayout->setContentsMargins(0, 0, 0, 0);
    cardsLayout->setSpacing(18);

    auto *idCard = card(cards);
    auto *idLayout = cardLayout(idCard, 20, 12);
    idLayout->addWidget(label(tr("YOUR DEVICE ID"), "label", idCard));
    auto *idBox = codeBox(idCard);
    auto *idBoxLayout = new QVBoxLayout(idBox);
    idBoxLayout->setContentsMargins(16, 14, 16, 14);
    m_deviceId = label(m_settings.deviceId, "code", idBox);
    idBoxLayout->addWidget(m_deviceId);
    idLayout->addWidget(idBox);
    idLayout->addWidget(caption(
        tr("This ID identifies your local installation."),
        idCard));
    auto *idButtons = new QHBoxLayout;
    idButtons->setSpacing(8);
    auto *copyId = button(tr("Copy ID"), "secondary", idCard, Icons::Name::Copy);
    connect(copyId, &QPushButton::clicked, this, [this]() {
        QGuiApplication::clipboard()->setText(m_deviceId->text());
        statusBar()->showMessage(tr("Device ID copied."), 3000);
    });
    idButtons->addWidget(copyId);
    idButtons->addStretch();
    idLayout->addLayout(idButtons);
    idLayout->addStretch();
    cardsLayout->addWidget(idCard, 1);

    auto *codeCard = card(cards);
    auto *codeLayout = cardLayout(codeCard, 20, 12);
    codeLayout->addWidget(label(tr("SECURITY CODE"), "label", codeCard));
    auto *codeBoxFrame = codeBox(codeCard);
    auto *codeBoxLayout = new QVBoxLayout(codeBoxFrame);
    codeBoxLayout->setContentsMargins(16, 14, 16, 14);
    m_securityCode = label(QStringLiteral("----"), "code", codeBoxFrame);
    codeBoxLayout->addWidget(m_securityCode);
    codeLayout->addWidget(codeBoxFrame);
    codeLayout->addWidget(caption(tr("The code rotates every five minutes. You must approve each request."), codeCard));
    m_copyCode = button(tr("Copy code"), "secondary", codeCard, Icons::Name::Copy);
    m_copyCode->setEnabled(false);
    connect(m_copyCode, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(m_securityCode->text());
        statusBar()->showMessage(tr("Security code copied."), 3000);
    });
    codeLayout->addWidget(m_copyCode, 0, Qt::AlignLeft);
    auto *unattendedRow = subtle(codeCard);
    auto *unattendedRowLayout = new QHBoxLayout(unattendedRow);
    unattendedRowLayout->setContentsMargins(12, 10, 12, 10);
    unattendedRowLayout->setSpacing(10);
    auto *unattendedGlyph = new QLabel(unattendedRow);
    unattendedGlyph->setPixmap(Icons::pixmap(Icons::Name::Lock, QStringLiteral("#74809A"), 15));
    unattendedGlyph->setFixedSize(15, 15);
    unattendedGlyph->setAlignment(Qt::AlignVCenter);
    unattendedRowLayout->addWidget(unattendedGlyph, 0, Qt::AlignVCenter);
    m_homeUnattended = caption(QString(), unattendedRow);
    m_homeUnattended->setWordWrap(true);
    unattendedRowLayout->addWidget(m_homeUnattended, 1, Qt::AlignVCenter);
    codeLayout->addWidget(unattendedRow);
    codeLayout->addStretch();
    cardsLayout->addWidget(codeCard, 1);
    addRow(layout, cards);

    auto *nearbyCard = card(page);
    auto *nearbyLayout = cardLayout(nearbyCard, 20, 12);
    nearbyLayout->addWidget(h2(tr("Nearby devices"), nearbyCard));
    nearbyLayout->addWidget(caption(
        tr("Other Drishti Remote PCs discovered on your local network. Select Connect to fill in their direct address."),
        nearbyCard));
    m_nearbyEmpty = caption(
        tr("No devices found yet. Open Drishti Remote on another PC on this network and it will appear here automatically."),
        nearbyCard);
    m_nearbyEmpty->setWordWrap(true);
    nearbyLayout->addWidget(m_nearbyEmpty);
    m_nearbyList = new QVBoxLayout;
    m_nearbyList->setSpacing(8);
    nearbyLayout->addLayout(m_nearbyList);
    addRow(layout, nearbyCard);

    return wrapPage(page, 0);
}

// ---------------------------------------------------------------- Connect

QWidget *MainWindow::createConnectPage()
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);

    addRow(layout, headerRow(tr("Connect"),
                             tr("View another computer running Drishti Remote. Choose how to reach it, then enter its security code."),
                             page));

    auto *formCard = card(page);
    auto *form = cardLayout(formCard, 20, 16);

    // Mode selector cards
    auto *modes = new QHBoxLayout;
    modes->setSpacing(12);
    m_relayMode = new ModeCard(tr("Internet · Device ID"),
                               tr("Works across networks through the relay server using a 9-digit ID."),
                               Icons::Name::Globe, false, formCard);
    m_directMode = new ModeCard(tr("Local network · Direct"),
                                tr("Connects straight to the other PC's address. Lowest latency, no relay server."),
                                Icons::Name::Monitor, true, formCard);
    modes->addWidget(m_relayMode, 1);
    modes->addWidget(m_directMode, 1);
    form->addLayout(modes);
    connect(m_relayMode, &ModeCard::clicked, this, [this]() { selectConnectMode(false); });
    connect(m_directMode, &ModeCard::clicked, this, [this]() { selectConnectMode(true); });
    m_relayMode->setChecked(true);

    // Target
    auto *targetField = new QWidget(formCard);
    auto *targetLayout = new QVBoxLayout(targetField);
    targetLayout->setContentsMargins(0, 0, 0, 0);
    targetLayout->setSpacing(6);
    m_targetLabel = label(tr("DEVICE ID"), "label", targetField);
    m_target = lineEdit(targetField, tr("9-digit device ID"));
    m_target->setClearButtonEnabled(true);
    targetLayout->addWidget(m_targetLabel);
    targetLayout->addWidget(m_target);
    m_relayHint = caption(QString(), targetField);
    m_relayHint->hide();
    targetLayout->addWidget(m_relayHint);
    form->addWidget(targetField);

    // Authentication
    auto *authField = new QWidget(formCard);
    auto *authLayout = new QVBoxLayout(authField);
    authLayout->setContentsMargins(0, 0, 0, 0);
    authLayout->setSpacing(8);
    authLayout->addWidget(label(tr("AUTHENTICATION"), "label", authField));
    auto *pills = new QHBoxLayout;
    pills->setSpacing(8);
    auto *codePill = button(tr("One-time code"), "pill", authField);
    auto *passwordPill = button(tr("Unattended password"), "pill", authField);
    codePill->setCheckable(true);
    passwordPill->setCheckable(true);
    codePill->setChecked(true);
    codePill->setCursor(Qt::PointingHandCursor);
    passwordPill->setCursor(Qt::PointingHandCursor);
    pills->addWidget(codePill);
    pills->addWidget(passwordPill);
    pills->addStretch();
    authLayout->addLayout(pills);
    m_secret = lineEdit(authField, tr("Security code"));
    m_secret->setEchoMode(QLineEdit::Password);
    m_authHint = caption(tr("Ask the person at the computer for their current code."), authField);
    authLayout->addWidget(m_secret);
    authLayout->addWidget(m_authHint);
    form->addWidget(authField);
    const auto selectAuth = [this, codePill, passwordPill](bool password) {
        codePill->setChecked(!password);
        passwordPill->setChecked(password);
        m_usesPassword = password;
        m_secret->setPlaceholderText(password ? tr("Unattended password") : tr("Security code"));
        m_authHint->setText(password ? tr("Use the password set on the host for unattended access.")
                                     : tr("Ask the person at the computer for their current code."));
    };
    connect(codePill, &QPushButton::clicked, this, [selectAuth]() { selectAuth(false); });
    connect(passwordPill, &QPushButton::clicked, this, [selectAuth]() { selectAuth(true); });

    // View only
    auto *viewOnlyRow = subtle(formCard);
    auto *viewOnlyLayout = new QHBoxLayout(viewOnlyRow);
    viewOnlyLayout->setContentsMargins(14, 10, 14, 10);
    viewOnlyLayout->setSpacing(12);
    auto *viewOnlyText = new QVBoxLayout;
    viewOnlyText->setSpacing(2);
    auto *viewOnlyTitle = label(tr("View only"), "h3", viewOnlyRow);
    viewOnlyTitle->setTextFormat(Qt::PlainText);
    viewOnlyText->addWidget(viewOnlyTitle);
    viewOnlyText->addWidget(caption(
        tr("Watch the remote screen without controlling the mouse or keyboard, "
           "syncing the clipboard, or transferring files."),
        viewOnlyRow));
    viewOnlyLayout->addLayout(viewOnlyText, 1);
    m_viewOnlyToggle = button(tr("Off"), "pill", viewOnlyRow);
    m_viewOnlyToggle->setCheckable(true);
    m_viewOnlyToggle->setAccessibleName(tr("View only"));
    m_viewOnlyToggle->setMinimumWidth(52);
    m_viewOnlyToggle->setToolTip(tr("When on, the session cannot control the remote PC"));
    connect(m_viewOnlyToggle, &QPushButton::toggled, this, [this](bool checked) {
        if (m_viewOnlyToggle) {
            m_viewOnlyToggle->setText(checked ? tr("On") : tr("Off"));
        }
    });
    viewOnlyLayout->addWidget(m_viewOnlyToggle, 0, Qt::AlignVCenter);
    form->addWidget(viewOnlyRow);

    // Controller name
    m_controllerName = lineEdit(formCard, tr("Your name"));
    m_controllerName->setText(m_settings.effectiveControllerName());
    form->addWidget(field(formCard, tr("YOUR NAME (SHOWN TO THE HOST FOR APPROVAL)"), m_controllerName));

    // Error + action row
    m_errorFrame = errorBox(QString(), formCard);
    m_errorBox = m_errorFrame->findChild<QLabel *>(QStringLiteral("errorText"));
    m_errorFrame->hide();
    form->addWidget(m_errorFrame);

    auto *actionRow = new QHBoxLayout;
    actionRow->setSpacing(14);
    m_connectBtn = button(tr("Connect"), "primary", formCard, Icons::Name::Connect);
    m_connectBtn->setMinimumWidth(140);
    m_connectBtn->setDefault(true);
    connect(m_connectBtn, &QPushButton::clicked, this, &MainWindow::onConnectClicked);
    m_progress = new QProgressBar(formCard);
    m_progress->setRange(0, 0);
    m_progress->setFixedWidth(120);
    m_progress->hide();
    m_status = label(QString(), "statusText", formCard);
    actionRow->addWidget(m_connectBtn);
    actionRow->addWidget(m_progress);
    actionRow->addWidget(m_status, 1);
    form->addLayout(actionRow);
    auto connectAndClear = [this] {
        showInlineError(m_errorBox, QString());
        m_errorFrame->hide();
    };
    connect(m_target, &QLineEdit::returnPressed, m_connectBtn, &QPushButton::click);
    connect(m_secret, &QLineEdit::returnPressed, m_connectBtn, &QPushButton::click);
    connect(m_controllerName, &QLineEdit::returnPressed, m_connectBtn, &QPushButton::click);
    connect(m_target, &QLineEdit::textChanged, this, [this, connectAndClear] {
        connectAndClear();
        updateRelayHint();
    });
    connect(m_secret, &QLineEdit::textChanged, this, connectAndClear);
    form->addStretch();

    addRow(layout, formCard);

    m_groupFilter = AddressBook::allFilter();
    m_addressBookCard = card(page);
    auto *bookLayout = cardLayout(m_addressBookCard, 20, 12);
    bookLayout->addWidget(h2(tr("Address book"), m_addressBookCard));
    bookLayout->addWidget(caption(
        tr("Saved computers for quick reconnect. Star favorites, group devices, "
           "or give a device its own relay server."),
        m_addressBookCard));
    m_savedSearch = lineEdit(m_addressBookCard, tr("Search saved devices by name, address, group, or relay"));
    m_savedSearch->setClearButtonEnabled(true);
    connect(m_savedSearch, &QLineEdit::textChanged, this, [this] { refreshAddressBook(); });
    bookLayout->addWidget(m_savedSearch);

    auto *filtersHost = new QWidget(m_addressBookCard);
    m_groupFilters = new QGridLayout(filtersHost);
    m_groupFilters->setContentsMargins(0, 0, 0, 0);
    m_groupFilters->setHorizontalSpacing(8);
    m_groupFilters->setVerticalSpacing(8);
    bookLayout->addWidget(filtersHost);

    m_savedEmpty = caption(QString(), m_addressBookCard);
    m_savedEmpty->hide();
    bookLayout->addWidget(m_savedEmpty);
    m_savedList = new QVBoxLayout;
    m_savedList->setSpacing(8);
    bookLayout->addLayout(m_savedList);
    m_addressBookCard->hide();
    addRow(layout, m_addressBookCard);
    refreshAddressBook();

    addRow(layout, infoBox(
              tr("Connections are end-to-end encrypted with SRP-6a and AES-256-GCM. A relay server only forwards encrypted packets — it never sees your screen, code, or password."),
              page));
    return wrapPage(page, 960);
}

void MainWindow::selectConnectMode(bool direct)
{
    m_directSelected = direct;
    if (m_relayMode) {
        m_relayMode->setChecked(!direct);
    }
    if (m_directMode) {
        m_directMode->setChecked(direct);
    }
    if (m_targetLabel) {
        m_targetLabel->setText(direct ? tr("ADDRESS") : tr("DEVICE ID"));
    }
    if (m_target) {
        m_target->setPlaceholderText(direct ? tr("host or host:port") : tr("9-digit device ID"));
    }
    updateRelayHint();
}

void MainWindow::prefillDirectTarget(const QString &address)
{
    selectConnectMode(true);
    if (m_target) {
        m_target->setText(address);
    }
    if (m_secret) {
        m_secret->clear();
    }
    if (m_errorFrame) {
        m_errorFrame->hide();
    }
    navigateTo(Page::Connect);
    if (m_secret) {
        m_secret->setFocus();
    }
}

// ---------------------------------------------------------------- Sessions

QWidget *MainWindow::createSessionsPage()
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);

    addRow(layout, headerRow(tr("Sessions"),
                             tr("View and manage outgoing connections and people viewing this PC."),
                             page));

    auto *emptyCard = card(page);
    auto *emptyLayout = new QVBoxLayout(emptyCard);
    emptyLayout->setContentsMargins(28, 26, 28, 26);
    emptyLayout->setSpacing(8);
    auto *glyph = new QLabel(emptyCard);
    glyph->setPixmap(Icons::pixmap(Icons::Name::Sessions, QStringLiteral("#74809A"), 34));
    glyph->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(glyph);
    auto *emptyTitle = h2(tr("No active session"), emptyCard);
    emptyTitle->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(emptyTitle);
    auto *emptyText = caption(
        tr("Start a connection from Connect to see it here."),
        emptyCard);
    emptyText->setAlignment(Qt::AlignCenter);
    emptyText->setMaximumWidth(440);
    emptyText->setWordWrap(true);
    auto *emptyCenter = new QHBoxLayout;
    emptyCenter->addStretch();
    emptyCenter->addWidget(emptyText);
    emptyCenter->addStretch();
    emptyLayout->addLayout(emptyCenter);
    m_sessionEmpty = emptyCard;

    auto *activeCard = card(page);
    auto *activeLayout = cardLayout(activeCard, 20, 12);
    activeLayout->addWidget(h2(tr("Current connection"), activeCard));
    auto *activeRow = new QHBoxLayout;
    activeRow->setSpacing(12);
    activeRow->addWidget(iconTile(Icons::Name::Monitor, "iconSuccess", activeCard), 0, Qt::AlignTop);
    m_sessionStatus = label(QString(), "statusText", activeCard);
    activeRow->addWidget(m_sessionStatus, 1);
    auto *endButton = button(tr("Disconnect"), "dangerOutline", activeCard);
    connect(endButton, &QPushButton::clicked, this, [this]() {
        finishConnection(tr("Disconnected."), QStringLiteral("completed"));
    });
    activeRow->addWidget(endButton, 0, Qt::AlignVCenter);
    activeLayout->addLayout(activeRow);
    m_sessionActive = activeCard;
    m_sessionActive->hide();

    m_hostSessionsCard = card(page);
    auto *hostSessionsLayout = cardLayout(m_hostSessionsCard, 20, 12);
    hostSessionsLayout->addWidget(h2(tr("Active host sessions"), m_hostSessionsCard));
    hostSessionsLayout->addWidget(caption(
        tr("People currently connected to this PC. Chat is end-to-end encrypted and is kept in memory only."),
        m_hostSessionsCard));
    m_hostSessionsList = new QVBoxLayout;
    m_hostSessionsList->setSpacing(8);
    hostSessionsLayout->addLayout(m_hostSessionsList);
    m_hostSessionsCard->hide();

    m_hostFileSendCard = card(page);
    auto *hostSendLayout = cardLayout(m_hostFileSendCard, 20, 10);
    m_hostFileSendTitle = h2(tr("Host file transfer"), m_hostFileSendCard);
    hostSendLayout->addWidget(m_hostFileSendTitle);
    m_hostFileSendStatus = label(QString(), "statusText", m_hostFileSendCard);
    m_hostFileSendStatus->setWordWrap(true);
    hostSendLayout->addWidget(m_hostFileSendStatus);
    m_hostFileSendProgress = new QProgressBar(m_hostFileSendCard);
    m_hostFileSendProgress->setRange(0, 100);
    m_hostFileSendProgress->setTextVisible(true);
    hostSendLayout->addWidget(m_hostFileSendProgress);
    auto *hostSendActions = new QHBoxLayout;
    hostSendActions->setSpacing(8);
    m_hostFileSendPauseBtn = button(tr("Pause send"), "secondary", m_hostFileSendCard);
    m_hostFileSendCancelBtn = button(tr("Cancel send"), "dangerOutline", m_hostFileSendCard);
    m_hostFileSendRetryBtn = button(tr("Retry send"), "secondary", m_hostFileSendCard);
    m_hostFileSendDismissBtn = button(tr("Dismiss"), "secondary", m_hostFileSendCard);
    connect(m_hostFileSendPauseBtn, &QPushButton::clicked, this, &MainWindow::togglePauseHostFileSend);
    connect(m_hostFileSendCancelBtn, &QPushButton::clicked, this, &MainWindow::cancelHostFileSend);
    connect(m_hostFileSendRetryBtn, &QPushButton::clicked, this, &MainWindow::retryHostFileSend);
    connect(m_hostFileSendDismissBtn, &QPushButton::clicked, this, &MainWindow::dismissHostFileSend);
    hostSendActions->addWidget(m_hostFileSendPauseBtn);
    hostSendActions->addWidget(m_hostFileSendCancelBtn);
    hostSendActions->addWidget(m_hostFileSendRetryBtn);
    hostSendActions->addWidget(m_hostFileSendDismissBtn);
    hostSendActions->addStretch(1);
    hostSendLayout->addLayout(hostSendActions);
    m_hostFileSendCard->hide();

    m_historyCard = card(page);
    auto *historyLayout = cardLayout(m_historyCard, 20, 12);
    auto *historyHeader = new QHBoxLayout;
    historyHeader->setSpacing(12);
    historyHeader->addWidget(h2(tr("Session history"), m_historyCard), 1);
    m_clearHistory = button(tr("Clear history"), "secondary", m_historyCard);
    connect(m_clearHistory, &QPushButton::clicked, this, &MainWindow::clearHistory);
    historyHeader->addWidget(m_clearHistory, 0, Qt::AlignVCenter);
    historyLayout->addLayout(historyHeader);
    historyLayout->addWidget(caption(
        tr("Connections you hosted and joined on this PC. Newest sessions appear first."),
        m_historyCard));
    m_historyEmpty = caption(
        tr("No sessions yet. Completed outgoing and incoming sessions will be listed here."),
        m_historyCard);
    historyLayout->addWidget(m_historyEmpty);
    m_historyList = new QVBoxLayout;
    m_historyList->setSpacing(8);
    historyLayout->addLayout(m_historyList);

    addRow(layout, emptyCard);
    addRow(layout, activeCard);
    addRow(layout, m_hostSessionsCard);
    addRow(layout, m_hostFileSendCard);
    addRow(layout, m_historyCard);
    refreshHistory();
    return wrapPage(page, 1000);
}

// ---------------------------------------------------------------- Recordings

QWidget *MainWindow::createRecordingsPage()
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);

    addRow(layout, headerRow(
                       tr("Recordings"),
                       tr("Session recordings are saved locally as .drishtirec files. They capture the remote video stream only (not chat, clipboard, or files) and stay on this PC."),
                       page));

    auto *folderCard = card(page);
    auto *folderLayout = cardLayout(folderCard, 20, 10);
    folderLayout->addWidget(fieldLabel(tr("RECORDINGS FOLDER"), folderCard));
    auto *path = label(QDir::toNativeSeparators(m_recordingsDirectory), "mono", folderCard);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    path->setWordWrap(true);
    folderLayout->addWidget(path);

    auto *folderControls = new QHBoxLayout;
    folderControls->setSpacing(10);
    folderControls->addWidget(caption(tr("Show latest"), folderCard), 0, Qt::AlignVCenter);
    m_recordingListLimit = new QSpinBox(folderCard);
    m_recordingListLimit->setRange(AppSettings::kMinRecordingListLimit, AppSettings::kMaxRecordingListLimit);
    m_recordingListLimit->setSuffix(tr(" recordings (1-500)"));
    m_recordingListLimit->setValue(m_settings.recordingListLimit);
    m_recordingListLimit->setToolTip(tr("How many recent recordings to show on this page"));
    connect(m_recordingListLimit, &QSpinBox::valueChanged, this, &MainWindow::onRecordingListLimitChanged);
    folderControls->addWidget(m_recordingListLimit, 0, Qt::AlignVCenter);
    folderControls->addStretch(1);
    auto *refresh = button(tr("Refresh"), "secondary", folderCard, Icons::Name::Refresh);
    refresh->setIcon(Icons::pixmap(Icons::Name::Refresh,
                                   palette().color(QPalette::WindowText).name(), 14));
    refresh->setIconSize(QSize(14, 14));
    connect(refresh, &QPushButton::clicked, this, &MainWindow::refreshRecordings);
    folderControls->addWidget(refresh, 0, Qt::AlignVCenter);
    auto *openFolder = button(tr("Open recordings folder"), "secondary", folderCard);
    openFolder->setIcon(Icons::pixmap(Icons::Name::File,
                                      palette().color(QPalette::WindowText).name(), 14));
    openFolder->setIconSize(QSize(14, 14));
    connect(openFolder, &QPushButton::clicked, this, &MainWindow::openRecordingsFolder);
    folderControls->addWidget(openFolder, 0, Qt::AlignVCenter);
    folderLayout->addLayout(folderControls);
    addRow(layout, folderCard);

    auto *listCard = card(page);
    auto *listLayout = cardLayout(listCard, 20, 12);
    m_recordingsSummary = caption(QString(), listCard);
    listLayout->addWidget(m_recordingsSummary);
    m_recordingsEmpty = caption(
        tr("No recordings yet. Start a recording from the viewer toolbar while connected to a remote PC."),
        listCard);
    m_recordingsEmpty->setWordWrap(true);
    listLayout->addWidget(m_recordingsEmpty);
    m_recordingsList = new QVBoxLayout;
    m_recordingsList->setSpacing(8);
    listLayout->addLayout(m_recordingsList);
    m_recordingsStatus = label(QString(), "statusText", listCard);
    m_recordingsStatus->hide();
    listLayout->addWidget(m_recordingsStatus);
    addRow(layout, listCard);

    refreshRecordings();
    return wrapPage(page, 1000);
}

void MainWindow::refreshRecordings()
{
    if (!m_recordingsList || !m_recordingsSummary || !m_recordingsEmpty) {
        return;
    }
    clearLayout(m_recordingsList);
    const int limit = qBound(AppSettings::kMinRecordingListLimit, m_settings.recordingListLimit,
                             AppSettings::kMaxRecordingListLimit);
    const RecordingsLibrary library(m_recordingsDirectory);
    const RecordingListResult result = library.list(limit);
    if (!result.ok) {
        m_recordingsSummary->clear();
        m_recordingsEmpty->hide();
        setRecordingsStatus(result.errorMessage.isEmpty() ? tr("Could not read the recordings folder.")
                                                          : result.errorMessage,
                            true);
        return;
    }
    setRecordingsStatus(QString(), false);
    const int shown = result.rows.size();
    if (shown == 0) {
        m_recordingsSummary->clear();
    } else if (result.totalCount > shown) {
        m_recordingsSummary->setText(
            tr("Showing the latest %1 of %2 recordings. Older recordings are still in the folder.")
                .arg(shown)
                .arg(result.totalCount));
    } else {
        m_recordingsSummary->setText(tr("Showing %1 recording(s).").arg(shown));
    }
    m_recordingsEmpty->setVisible(result.totalCount == 0);
    for (const RecordingRow &item : result.rows) {
        auto *row = subtle(m_recordingsList->parentWidget());
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(10, 10, 10, 10);
        rowLayout->setSpacing(12);
        rowLayout->addWidget(iconTile(Icons::Name::Recordings, QStringLiteral("iconAccent"), row), 0,
                             Qt::AlignVCenter);
        auto *titles = new QVBoxLayout;
        titles->setSpacing(2);
        auto *name = label(item.fileName, "h3", row);
        name->setTextInteractionFlags(Qt::TextSelectableByMouse);
        titles->addWidget(name);
        titles->addWidget(caption(item.detailText(), row));
        rowLayout->addLayout(titles, 1);
        auto *play = button(tr("Play"), "secondary", row);
        connect(play, &QPushButton::clicked, this, [this, path = item.filePath] { openRecording(path); });
        rowLayout->addWidget(play, 0, Qt::AlignVCenter);
        auto *remove = button(tr("Delete"), "dangerOutline", row);
        connect(remove, &QPushButton::clicked, this,
                [this, path = item.filePath] { confirmDeleteRecording(path); });
        rowLayout->addWidget(remove, 0, Qt::AlignVCenter);
        m_recordingsList->addWidget(row);
    }
}

void MainWindow::openRecording(const QString &path)
{
    auto *window = new RecordingWindow(path, this);
    if (!window->isOpen()) {
        const QString message = window->errorMessage();
        setRecordingsStatus(message.isEmpty() ? tr("Could not open the recording file.") : message, true);
        window->deleteLater();
        return;
    }
    setRecordingsStatus(QString(), false);
    window->show();
    window->raise();
    window->activateWindow();
}

void MainWindow::confirmDeleteRecording(const QString &path)
{
    QMessageBox box(QMessageBox::Question, tr("Delete recording?"),
                    tr("%1 will be permanently deleted from this PC.").arg(QFileInfo(path).fileName()),
                    QMessageBox::NoButton, this);
    auto *deleteButton = box.addButton(tr("Delete"), QMessageBox::DestructiveRole);
    auto *cancelButton = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(cancelButton);
    box.setEscapeButton(cancelButton);
    box.exec();
    if (box.clickedButton() != deleteButton) {
        return;
    }
    deleteRecordingFile(path);
}

bool MainWindow::deleteRecordingFile(const QString &path)
{
    const RecordingsLibrary library(m_recordingsDirectory);
    QString error;
    if (!library.deleteRecording(path, &error)) {
        setRecordingsStatus(error.isEmpty() ? tr("Could not delete the recording.") : error, true);
        return false;
    }
    refreshRecordings();
    setRecordingsStatus(tr("Recording deleted."), false);
    return true;
}

void MainWindow::openRecordingsFolder()
{
    const RecordingsLibrary library(m_recordingsDirectory);
    QString error;
    if (!library.ensureDirectory(&error)) {
        setRecordingsStatus(error.isEmpty() ? tr("Could not open the recordings folder.") : error, true);
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(m_recordingsDirectory))) {
        setRecordingsStatus(tr("Could not open the recordings folder."), true);
        return;
    }
}

void MainWindow::onRecordingListLimitChanged(int value)
{
    const int limit = qBound(AppSettings::kMinRecordingListLimit, value, AppSettings::kMaxRecordingListLimit);
    if (m_settings.recordingListLimit == limit) {
        return;
    }
    m_settings.recordingListLimit = limit;
    const bool saved = m_store.save(m_settings);
    refreshRecordings();
    if (!saved) {
        setRecordingsStatus(tr("The recordings list setting could not be saved."), true);
    }
}

void MainWindow::setRecordingsStatus(const QString &text, bool error)
{
    if (!m_recordingsStatus) {
        return;
    }
    m_recordingsStatus->setObjectName(error ? QStringLiteral("statusError") : QStringLiteral("statusSuccess"));
    m_recordingsStatus->setText(text);
    m_recordingsStatus->setVisible(!text.isEmpty());
    m_recordingsStatus->style()->unpolish(m_recordingsStatus);
    m_recordingsStatus->style()->polish(m_recordingsStatus);
}

// ---------------------------------------------------------------- Settings

QWidget *MainWindow::createSettingsPage()
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);

    addRow(layout, headerRow(tr("Settings"),
                             tr("Device, relay, and appearance settings. Changes apply when you select Save settings."),
                             page));

    auto *deviceCard = card(page);
    auto *deviceLayout = cardLayout(deviceCard);
    deviceLayout->addWidget(h2(tr("This device"), deviceCard));
    m_displayName = lineEdit(deviceCard, tr("Name shown to other devices"));
    m_displayName->setText(m_settings.displayName);
    deviceLayout->addWidget(field(deviceCard, tr("DISPLAY NAME"), m_displayName,
                                  tr("Shown to controllers, in consent requests, and to devices on your network.")));
    m_controllerNameSetting = lineEdit(deviceCard, tr("Defaults to your Linux user name"));
    m_controllerNameSetting->setText(m_settings.controllerName);
    deviceLayout->addWidget(field(deviceCard, tr("YOUR CONTROLLER NAME"), m_controllerNameSetting,
                                  tr("Shown on the remote PC while you are connected. Leave empty to use your Linux user name.")));
    auto *themeRow = new QHBoxLayout;
    m_theme = new QComboBox(deviceCard);
    m_theme->addItem(tr("Dark"), QStringLiteral("Dark"));
    m_theme->addItem(tr("Light"), QStringLiteral("Light"));
    m_theme->addItem(tr("System"), QStringLiteral("System"));
    const int themeIndex = qMax(0, m_theme->findData(m_settings.theme));
    m_theme->setCurrentIndex(themeIndex);
    themeRow->addWidget(field(deviceCard, tr("THEME"), m_theme), 0);
    themeRow->addStretch(1);
    deviceLayout->addLayout(themeRow);

    auto *startupRow = new QWidget(deviceCard);
    auto *startupLayout = new QHBoxLayout(startupRow);
    startupLayout->setContentsMargins(0, 6, 0, 0);
    startupLayout->setSpacing(16);
    auto *startupText = new QVBoxLayout;
    startupText->setSpacing(2);
    startupText->addWidget(label(tr("Start at login"), "h3", startupRow));
    auto *startupCaption = caption(
        tr("Open Drishti Remote automatically when you sign in to this desktop (XDG autostart)."),
        startupRow);
    startupCaption->setWordWrap(true);
    startupText->addWidget(startupCaption);
    startupLayout->addLayout(startupText, 1);
    m_startAtLogin = new QCheckBox(startupRow);
    m_startAtLogin->setChecked(XdgAutostart::isEnabled());
    m_startAtLogin->setAccessibleName(tr("Start at login"));
    m_startAtLogin->setToolTip(tr("Launch Drishti Remote automatically when you sign in"));
    startupLayout->addWidget(m_startAtLogin, 0, Qt::AlignVCenter);
    deviceLayout->addWidget(startupRow);
    addRow(layout, deviceCard);

    auto *networkCard = card(page);
    auto *networkLayout = cardLayout(networkCard);
    networkLayout->addWidget(h2(tr("Hosting & network"), networkCard));
    const auto addToggleRow = [networkCard, networkLayout](const QString &title, const QString &description,
                                                           bool checked,
                                                           const QString &accessibleName) {
        auto *row = new QWidget(networkCard);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 6, 0, 0);
        rowLayout->setSpacing(16);
        auto *text = new QVBoxLayout;
        text->setSpacing(2);
        text->addWidget(label(title, "h3", row));
        auto *desc = caption(description, row);
        desc->setWordWrap(true);
        text->addWidget(desc);
        rowLayout->addLayout(text, 1);
        auto *check = new QCheckBox(row);
        check->setChecked(checked);
        check->setAccessibleName(accessibleName);
        rowLayout->addWidget(check, 0, Qt::AlignVCenter);
        networkLayout->addWidget(row);
        return check;
    };
    m_allowAttended = addToggleRow(
        tr("Allow attended sessions"),
        tr("People with the current one-time code can ask to connect; you approve each request."),
        m_settings.allowAttended, tr("Allow attended sessions"));
    m_enableRelay = addToggleRow(
        tr("Register on the relay server"),
        tr("Required for connections over the internet using your 9-digit device ID."),
        m_settings.enableRelay, tr("Register on the relay server"));
    m_relayUrl = lineEdit(networkCard, tr("ws:// or wss:// address of your relay"));
    m_relayUrl->setText(m_settings.relayUrl);
    networkLayout->addWidget(field(networkCard, tr("RELAY URL"), m_relayUrl,
                                   tr("Address of your self-hosted Drishti relay (ws:// or wss://).")));
    m_proxyUrl = lineEdit(networkCard, tr("http://127.0.0.1:8080"));
    m_proxyUrl->setText(m_settings.proxyUrl);
    networkLayout->addWidget(field(networkCard, tr("HTTP PROXY (OPTIONAL)"), m_proxyUrl,
                                   tr("HTTP/HTTPS proxy for relay WebSocket connections on this PC. Leave blank to connect directly; credentials and paths are not supported.")));
    m_enableDirectListener = addToggleRow(
        tr("Direct TCP listener"),
        tr("Accepts direct connections on your LAN, or over the internet if you forward the port."),
        m_settings.enableDirectListener, tr("Direct TCP listener"));
    m_directPort = new QSpinBox(networkCard);
    m_directPort->setRange(1024, 65535);
    m_directPort->setValue(m_settings.directPort);
    m_directPort->setMaximumWidth(180);
    networkLayout->addWidget(field(networkCard, tr("DIRECT PORT"), m_directPort,
                                   tr("TCP port between 1024 and 65535. Default is 47821.")));
    m_enableLanDiscovery = addToggleRow(
        tr("Local network discovery"),
        tr("Announces this PC on your network and lists other Drishti Remote devices automatically."),
        m_settings.enableLanDiscovery, tr("Local network discovery"));
    m_enableP2P = addToggleRow(
        tr("Direct peer-to-peer (UDP hole punching)"),
        tr("When the relay server supports it, try a direct encrypted UDP path and fall back to the relay if hole punching fails."),
        m_settings.enableP2P, tr("Direct peer-to-peer (UDP hole punching)"));
    m_shareAudio = addToggleRow(
        tr("Share system audio"),
        tr("Stream this PC's speaker output to connected controllers (encrypted end-to-end; off by default; never recorded to disk)."),
        m_settings.shareAudio, tr("Share system audio"));
    m_shareAudio->setToolTip(tr("Share this PC's system audio with connected controllers"));
    m_autoAcceptFiles = addToggleRow(
        tr("Auto-accept files from controllers"),
        tr("When off, each regular file sent by a controller asks Receive/Decline. Clipboard copied-file batches always sync automatically without a prompt."),
        m_settings.autoAcceptFiles, tr("Auto-accept files from controllers"));
    networkLayout->addWidget(caption(
        tr("Hosting changes apply immediately while sharing is active. The relay URL also applies to outgoing connections."),
        networkCard));
    addRow(layout, networkCard);

    auto *updateCard = card(page);
    auto *updateLayout = cardLayout(updateCard, 20, 12);
    updateLayout->addWidget(h2(tr("Updates"), updateCard));
    const QString updateDescription = m_updater && m_updater->isAppImage()
        ? tr("Check GitHub Releases for new Linux builds. This copy runs from a read-only AppImage mount, "
             "so in-app installation is unavailable: open the release page, download the new AppImage, "
             "and replace this file manually.")
        : tr("Check GitHub Releases for new Linux builds. The tarball and SHA-256 checksum are verified "
             "before staging; installation only starts after you choose Restart and install.");
    updateLayout->addWidget(caption(updateDescription, updateCard));

    m_autoCheckUpdates = new QCheckBox(tr("Check for updates automatically"), updateCard);
    m_autoCheckUpdates->setChecked(m_settings.autoCheckUpdates);
    updateLayout->addWidget(m_autoCheckUpdates);
    auto *frequencyRow = new QHBoxLayout;
    frequencyRow->setSpacing(10);
    frequencyRow->addWidget(caption(tr("Frequency"), updateCard), 0, Qt::AlignVCenter);
    m_updateFrequency = new QComboBox(updateCard);
    m_updateFrequency->addItem(tr("Daily"), QString::fromLatin1(AppSettings::kUpdateFrequencyDaily));
    m_updateFrequency->addItem(tr("Weekly"), QString::fromLatin1(AppSettings::kUpdateFrequencyWeekly));
    m_updateFrequency->addItem(tr("Monthly"), QString::fromLatin1(AppSettings::kUpdateFrequencyMonthly));
    m_updateFrequency->addItem(tr("Custom days"), QString::fromLatin1(AppSettings::kUpdateFrequencyCustomDays));
    m_updateFrequency->setCurrentIndex(qMax(0, m_updateFrequency->findData(m_settings.updateFrequency)));
    frequencyRow->addWidget(m_updateFrequency);
    m_updateCustomDays = new QSpinBox(updateCard);
    m_updateCustomDays->setRange(1, 365);
    m_updateCustomDays->setValue(m_settings.updateCustomDays);
    m_updateCustomDays->setSuffix(tr(" days"));
    frequencyRow->addWidget(m_updateCustomDays);
    frequencyRow->addStretch(1);
    updateLayout->addLayout(frequencyRow);
    const auto syncFrequencyControls = [this]() {
        const bool custom =
            m_updateFrequency->currentData().toString() == QLatin1String(AppSettings::kUpdateFrequencyCustomDays);
        m_updateCustomDays->setVisible(custom);
        m_updateCustomDays->setEnabled(custom);
    };
    connect(m_updateFrequency, &QComboBox::currentIndexChanged, this, syncFrequencyControls);
    syncFrequencyControls();

    m_updatePrereleases = new QCheckBox(tr("Include pre-release versions (beta channel)"), updateCard);
    m_updatePrereleases->setChecked(m_settings.updateIncludePrereleases);
    updateLayout->addWidget(m_updatePrereleases);
    m_autoDownloadUpdates = new QCheckBox(tr("Download updates automatically after finding one"), updateCard);
    m_autoDownloadUpdates->setChecked(m_settings.autoDownloadUpdates);
    updateLayout->addWidget(m_autoDownloadUpdates);

    m_updateReleaseInfo = caption(QString(), updateCard);
    m_updateReleaseInfo->setWordWrap(true);
    m_updateReleaseInfo->hide();
    updateLayout->addWidget(m_updateReleaseInfo);

    auto *updateActions = new QHBoxLayout;
    updateActions->setSpacing(8);
    m_checkUpdatesBtn = button(tr("Check now"), "secondary", updateCard);
    m_downloadUpdateBtn = button(tr("Download update"), "primary", updateCard);
    m_installUpdateBtn = button(tr("Restart and install"), "primary", updateCard);
    m_skipUpdateBtn = button(tr("Skip this version"), "ghost", updateCard);
    connect(m_checkUpdatesBtn, &QPushButton::clicked, this, [this]() {
        if (m_updater) {
            m_updater->checkForUpdates(m_updatePrereleases && m_updatePrereleases->isChecked());
        }
    });
    connect(m_downloadUpdateBtn, &QPushButton::clicked, this, [this]() {
        if (m_updater) {
            m_updater->downloadUpdate();
        }
    });
    connect(m_installUpdateBtn, &QPushButton::clicked, this, [this]() {
        if (!m_updater) {
            return;
        }
        if (m_updater->isAppImage()) {
            const QString releaseUrl = m_updater->hasUpdate() && !m_updater->release().htmlUrl.isEmpty()
                ? m_updater->release().htmlUrl
                : QStringLiteral("https://github.com/NaveenKumarYeluri/drishti-remote-linux/releases");
            if (!QDesktopServices::openUrl(QUrl(releaseUrl))) {
                statusBar()->showMessage(tr("Could not open the release page."), 4000);
            }
            return;
        }
        QString error;
        if (!m_updater->restartAndInstall(&error)) {
            statusBar()->showMessage(error.isEmpty() ? tr("Could not start the update.") : error, 4000);
            return;
        }
        statusBar()->showMessage(tr("Restarting to install the update..."), 3000);
        QTimer::singleShot(150, qApp, &QCoreApplication::quit);
    });
    connect(m_skipUpdateBtn, &QPushButton::clicked, this, [this]() {
        if (!m_updater || !m_updater->hasUpdate()) {
            return;
        }
        m_settings.skippedUpdateVersion = m_updater->release().versionText();
        if (!m_store.save(m_settings)) {
            statusBar()->showMessage(tr("The skipped version could not be saved."), 4000);
        }
        refreshUpdateUi();
    });
    updateActions->addWidget(m_checkUpdatesBtn);
    updateActions->addWidget(m_downloadUpdateBtn);
    updateActions->addWidget(m_installUpdateBtn);
    updateActions->addWidget(m_skipUpdateBtn);
    updateActions->addStretch(1);
    updateLayout->addLayout(updateActions);

    m_updateProgress = new QProgressBar(updateCard);
    m_updateProgress->setRange(0, 100);
    m_updateProgress->setValue(0);
    m_updateProgress->hide();
    updateLayout->addWidget(m_updateProgress);
    m_updateStatus = label(QString(), "statusText", updateCard);
    m_updateStatus->setTextFormat(Qt::PlainText);
    m_updateStatus->setWordWrap(true);
    m_updateStatus->hide();
    updateLayout->addWidget(m_updateStatus);
    addRow(layout, updateCard);

    auto *relayCard = card(page);
    auto *relayLayout = cardLayout(relayCard, 20, 12);
    relayLayout->addWidget(h2(tr("Local relay server"), relayCard));
    relayLayout->addWidget(caption(
        tr("Run the Drishti relay on this PC (ws://127.0.0.1:47800) for local sessions and self-hosted testing. The app starts it with a random loopback-only control token and stops it when it exits."),
        relayCard));
    const QString relayBinary = m_localRelay ? m_localRelay->binaryPath() : QString();
    auto *relayBinaryLabel = caption(
        relayBinary.isEmpty()
            ? tr("Relay binary: not found. Build DrishtiRelay or use the release bundle.")
            : tr("Relay binary: %1").arg(QDir::toNativeSeparators(relayBinary)),
        relayCard);
    relayBinaryLabel->setWordWrap(true);
    relayBinaryLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    relayLayout->addWidget(relayBinaryLabel);
    m_localRelayStatus = label(QString(), "statusText", relayCard);
    m_localRelayStatus->setTextFormat(Qt::PlainText);
    m_localRelayStatus->setWordWrap(true);
    relayLayout->addWidget(m_localRelayStatus);
    auto *relayActions = new QHBoxLayout;
    relayActions->setSpacing(8);
    m_localRelayStartBtn = button(tr("Start relay"), "primary", relayCard);
    m_localRelayPauseBtn = button(tr("Pause"), "secondary", relayCard);
    m_localRelayResumeBtn = button(tr("Resume"), "secondary", relayCard);
    m_localRelayStopBtn = button(tr("Stop"), "dangerOutline", relayCard);
    auto *relayLogsBtn = button(tr("Open relay logs"), "secondary", relayCard);
    connect(m_localRelayStartBtn, &QPushButton::clicked, this, [this]() {
        if (m_localRelay) {
            m_localRelay->start();
        }
    });
    connect(m_localRelayPauseBtn, &QPushButton::clicked, this, [this]() {
        if (m_localRelay) {
            m_localRelay->pause();
        }
    });
    connect(m_localRelayResumeBtn, &QPushButton::clicked, this, [this]() {
        if (m_localRelay) {
            m_localRelay->resume();
        }
    });
    connect(m_localRelayStopBtn, &QPushButton::clicked, this, [this]() {
        if (m_localRelay) {
            m_localRelay->stop();
        }
    });
    connect(relayLogsBtn, &QPushButton::clicked, this, &MainWindow::openRelayLogsFolder);
    relayActions->addWidget(m_localRelayStartBtn);
    relayActions->addWidget(m_localRelayPauseBtn);
    relayActions->addWidget(m_localRelayResumeBtn);
    relayActions->addWidget(m_localRelayStopBtn);
    relayActions->addWidget(relayLogsBtn);
    relayActions->addStretch(1);
    relayLayout->addLayout(relayActions);
    addRow(layout, relayCard);

    auto *diagnosticsCard = card(page);
    auto *diagnosticsLayout = cardLayout(diagnosticsCard, 20, 10);
    diagnosticsLayout->addWidget(h2(tr("Diagnostics & logs"), diagnosticsCard));
    diagnosticsLayout->addWidget(caption(
        tr("Operational logs are sanitized and rotated. They never contain passwords, one-time codes, SRP values, clipboard contents, chat messages, screen contents, or file bytes."),
        diagnosticsCard));
    diagnosticsLayout->addWidget(fieldLabel(tr("LOG FOLDER"), diagnosticsCard));
    auto *logPath = label(QDir::toNativeSeparators(LinuxPaths::logsDir()), "mono", diagnosticsCard);
    logPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    logPath->setWordWrap(true);
    diagnosticsLayout->addWidget(logPath);
    auto *diagnosticsActions = new QHBoxLayout;
    diagnosticsActions->setSpacing(8);
    auto *exportLogsBtn = button(tr("Export logs"), "secondary", diagnosticsCard);
    auto *openLogsBtn = button(tr("Open logs folder"), "secondary", diagnosticsCard);
    connect(exportLogsBtn, &QPushButton::clicked, this, &MainWindow::exportLogs);
    connect(openLogsBtn, &QPushButton::clicked, this, &MainWindow::openLogsFolder);
    diagnosticsActions->addWidget(exportLogsBtn);
    diagnosticsActions->addWidget(openLogsBtn);
    diagnosticsActions->addStretch(1);
    diagnosticsLayout->addLayout(diagnosticsActions);
    m_diagnosticsStatus = label(QString(), "statusText", diagnosticsCard);
    m_diagnosticsStatus->setWordWrap(true);
    m_diagnosticsStatus->hide();
    diagnosticsLayout->addWidget(m_diagnosticsStatus);
    addRow(layout, diagnosticsCard);

    m_settingsStatus = label(QString(), "statusText", page);
    auto *saveRow = new QHBoxLayout;
    auto *save = button(tr("Save settings"), "primary", page);
    save->setMinimumWidth(150);
    connect(save, &QPushButton::clicked, this, &MainWindow::saveSettings);
    saveRow->addWidget(save);
    saveRow->addWidget(m_settingsStatus, 1);
    addRow(layout, saveRow);
    return wrapPage(page, 0);
}

// ---------------------------------------------------------------- Unattended

QWidget *MainWindow::createUnattendedPage()
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);

    addRow(layout, headerRow(
                      tr("Unattended access"),
                      tr("Allow connecting with a saved password instead of a one-time code and approval."),
                      page));

    auto *accessCard = card(page);
    auto *accessLayout = cardLayout(accessCard, 20, 14);

    auto *statusSurface = subtle(accessCard);
    auto *statusRow = new QHBoxLayout(statusSurface);
    statusRow->setContentsMargins(12, 10, 12, 10);
    statusRow->setSpacing(12);
    m_unattendedChip = chip(tr("Unattended"), QStringLiteral("chip"), statusSurface);
    statusRow->addWidget(m_unattendedChip, 0, Qt::AlignTop);
    m_unattendedStatusText = caption(QString(), statusSurface);
    m_unattendedStatusText->setWordWrap(true);
    statusRow->addWidget(m_unattendedStatusText, 1, Qt::AlignVCenter);
    accessLayout->addWidget(statusSurface);

    accessLayout->addWidget(errorBox(
        tr("Only enable this on a PC you keep physically secure. Anyone with the password can control it without you present. The password itself is never stored — only a salted SRP verifier."),
        accessCard));

    auto *passwordRow = new QHBoxLayout;
    passwordRow->setSpacing(12);
    m_newUnattendedPassword = lineEdit(accessCard, tr("New password (at least 8 characters)"));
    m_newUnattendedPassword->setEchoMode(QLineEdit::Password);
    m_newUnattendedPassword->setAccessibleName(tr("New unattended password"));
    m_confirmUnattendedPassword = lineEdit(accessCard, tr("Confirm password"));
    m_confirmUnattendedPassword->setEchoMode(QLineEdit::Password);
    m_confirmUnattendedPassword->setAccessibleName(tr("Confirm unattended password"));
    passwordRow->addWidget(m_newUnattendedPassword, 1);
    passwordRow->addWidget(m_confirmUnattendedPassword, 1);
    accessLayout->addLayout(passwordRow);

    auto *actions = new QHBoxLayout;
    actions->setSpacing(10);
    auto *enableButton = button(tr("Enable / change password"), "primary", accessCard);
    connect(enableButton, &QPushButton::clicked, this, &MainWindow::enableUnattendedAccess);
    connect(m_newUnattendedPassword, &QLineEdit::returnPressed, this,
            &MainWindow::enableUnattendedAccess);
    connect(m_confirmUnattendedPassword, &QLineEdit::returnPressed, this,
            &MainWindow::enableUnattendedAccess);
    actions->addWidget(enableButton);
    m_removeUnattendedBtn = button(tr("Disable unattended access"), "dangerOutline", accessCard);
    connect(m_removeUnattendedBtn, &QPushButton::clicked, this, &MainWindow::disableUnattendedAccess);
    actions->addWidget(m_removeUnattendedBtn);
    actions->addStretch(1);
    accessLayout->addLayout(actions);

    m_unattendedStatus = label(QString(), "statusText", accessCard);
    m_unattendedStatus->hide();
    accessLayout->addWidget(m_unattendedStatus);

    addRow(layout, accessCard);

    addRow(layout, infoBox(
              tr("Unattended connections still use SRP-6a and end-to-end AES-256-GCM encryption. They skip the host approval prompt, so share the password only with people you trust."),
              page));

    refreshUnattendedUi();
    return wrapPage(page, 920);
}

// ---------------------------------------------------------------- About

QWidget *MainWindow::createAboutPage()
{
    auto *page = new QWidget;
    auto *layout = pageLayout(page);

    addRow(layout, headerRow(tr("About"),
                             tr("Drishti Remote — open-source remote desktop for Linux, built with C++ and Qt."),
                             page));

    auto *productCard = card(page);
    auto *productLayout = new QHBoxLayout(productCard);
    productLayout->setContentsMargins(20, 20, 20, 20);
    productLayout->setSpacing(18);
    auto *logo = new QLabel(productCard);
    logo->setPixmap(Icons::appIcon().pixmap(68, 68));
    logo->setFixedSize(68, 68);
    logo->setAlignment(Qt::AlignTop);
    productLayout->addWidget(logo, 0, Qt::AlignTop);
    auto *productText = new QVBoxLayout;
    productText->setSpacing(8);
    auto *titleRow = new QHBoxLayout;
    titleRow->setSpacing(12);
    titleRow->addWidget(h1(QStringLiteral("Drishti Remote"), productCard));
    titleRow->addWidget(chip(QCoreApplication::applicationVersion(), "chipAccent", productCard), 0, Qt::AlignVCenter);
    titleRow->addStretch();
    productText->addLayout(titleRow);
    productText->addWidget(label(
        tr("दृष्टि (Drishti) means vision. Drishti Remote lets you view another computer over your local network or across the internet, with end-to-end encryption and a hybrid connection model: direct TCP and an optional self-hosted relay for 9-digit ID connections."),
        "subtitle", productCard));
    auto *repo = button(tr("View on GitHub"), "secondary", productCard, Icons::Name::Globe);
    repo->setIcon(Icons::pixmap(Icons::Name::Globe, palette().color(QPalette::WindowText).name(), 14));
    connect(repo, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/NaveenKumarYeluri/drishti-remote-linux")));
    });
    productText->addWidget(repo, 0, Qt::AlignLeft);
    productLayout->addLayout(productText, 1);
    addRow(layout, productCard);

    auto *securityCard = card(page);
    auto *securityLayout = cardLayout(securityCard, 20, 10);
    securityLayout->addWidget(h2(tr("Security by design"), securityCard));
    const QStringList points = {
        tr("End-to-end encryption: SRP-6a password-authenticated key exchange (RFC 3526 group 14, SHA-256) derives AES-256-GCM session keys that only the two endpoints know."),
        tr("Attended sessions use a one-time code that rotates every 5 minutes and after each connection, plus explicit host approval before any screen data is sent."),
        tr("Unattended access is opt-in and stores only a salted SRP verifier, never the plaintext password."),
        tr("The relay server only matches 9-digit IDs and forwards already-encrypted frames. It never sees your screen, input, code, or password."),
    };
    for (const QString &text : points) {
        auto *row = new QHBoxLayout;
        row->setSpacing(10);
        auto *glyph = new QLabel(securityCard);
        glyph->setPixmap(Icons::pixmap(Icons::Name::Shield, QStringLiteral("#5EE597"), 15));
        glyph->setFixedSize(15, 15);
        glyph->setAlignment(Qt::AlignTop);
        row->addWidget(glyph, 0, Qt::AlignTop);
        row->addWidget(label(text, "subtitle", securityCard), 1);
        securityLayout->addLayout(row);
    }
    addRow(layout, securityCard);

    auto *environmentCard = card(page);
    auto *environmentLayout = cardLayout(environmentCard, 20, 10);
    environmentLayout->addWidget(h2(tr("Environment"), environmentCard));
    environmentLayout->addWidget(caption(
        tr("Platform and capability diagnostics captured at startup. The same summary is written to the application log."),
        environmentCard));
    m_environmentLabel = label(LinuxPlatform::diagnostics(), "mono", environmentCard);
    m_environmentLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_environmentLabel->setWordWrap(true);
    environmentLayout->addWidget(m_environmentLabel);
    addRow(layout, environmentCard);

    auto *licenseCard = card(page);
    auto *licenseLayout = cardLayout(licenseCard, 20, 10);
    licenseLayout->addWidget(h2(tr("License"), licenseCard));
    licenseLayout->addWidget(label(
        tr("Drishti Remote is free software licensed under the GNU Affero General Public License v3.0 or later (AGPL-3.0-or-later). You are free to use, study, share, and modify it. If you modify it and let others use it over a network, you must make the modified source available under the same license."),
        "subtitle", licenseCard));
    licenseLayout->addWidget(caption(
        tr("This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE."),
        licenseCard));
    addRow(layout, licenseCard);

    return wrapPage(page, 920);
}

// ---------------------------------------------------------------- Behavior

void MainWindow::showHostingError(const QString &message)
{
    if (m_host) {
        m_host->stop();
    }
    if (m_portalScreen) {
        m_portalScreen->stop();
    }
    if (m_acceptConnections && m_acceptConnections->isChecked()) {
        const QSignalBlocker blocker(m_acceptConnections);
        m_acceptConnections->setChecked(false);
    }
    if (m_hostStatus) {
        m_hostStatus->setText(message);
    }
    if (m_sharingSummary) {
        m_sharingSummary->setText(tr("Screen sharing off"));
    }
}

void MainWindow::setHosting(bool enabled)
{
    if (!enabled) {
        if (m_host) {
            m_host->stop();
        }
        if (m_portalScreen && (m_portalScreen->isStarting() || m_portalScreen->isRunning())) {
            m_portalScreen->stop();
        }
        if (m_hostStatus && (!m_host || !m_host->isRunning())) {
            m_hostStatus->setText(tr("Screen sharing is off. Turn it on to allow connection requests."));
        }
        if (m_sharingSummary) {
            m_sharingSummary->setText(tr("Screen sharing off"));
        }
        return;
    }

    if (LinuxSession::isWayland()) {
        if (!m_portalScreen) {
            m_portalScreen = new PortalScreenCapture(this);
            connect(m_portalScreen, &PortalScreenCapture::started, this,
                    &MainWindow::onPortalCaptureStarted);
            connect(m_portalScreen, &PortalScreenCapture::failed, this,
                    &MainWindow::onPortalCaptureFailed);
            connect(m_portalScreen, &PortalScreenCapture::displaysChanged, this, [this]() {
                if (m_portalScreen && m_portalScreen->isRunning()) {
                    AppLog::info(QStringLiteral("hosting"),
                                 QStringLiteral("Wayland capture display metadata changed"));
                }
            });
        }
        if (m_portalScreen->isRunning()) {
            if (!m_uinputInput) {
                m_uinputInput = new UinputInputSink(this);
            }
            const bool controlAvailable = m_uinputInput->initialize();
            if (!controlAvailable) {
                AppLog::warn(QStringLiteral("hosting"),
                             QStringLiteral("Wayland input control unavailable: %1")
                                 .arg(m_uinputInput->lastError()));
            }
            configureAndStartHost(m_portalScreen, m_uinputInput, controlAvailable);
            return;
        }
        if (m_portalScreen->isStarting()) {
            return;
        }
        if (m_hostStatus) {
            m_hostStatus->setText(tr("Waiting for screen sharing permission. Choose a display in the system dialog."));
        }
        if (m_sharingSummary) {
            m_sharingSummary->setText(tr("Waiting for screen sharing permission"));
        }
        m_portalScreen->start();
        return;
    }

    if (!LinuxSession::isX11()) {
        showHostingError(
            tr("Hosting requires an X11 or Wayland desktop. You can still connect to other computers."));
        return;
    }

    if (!m_x11Screen) {
        m_x11Screen = new X11ScreenCapture(this);
    }
    if (m_x11Screen->displays().isEmpty()) {
        showHostingError(tr("Could not open an X11 display for sharing."));
        return;
    }
    if (!m_x11Input) {
        m_x11Input = new X11InputSink(this);
    }
    const bool controlAvailable = m_x11Input->initialize();
    configureAndStartHost(m_x11Screen, m_x11Input, controlAvailable);
}

void MainWindow::onPortalCaptureStarted()
{
    if (!m_acceptConnections || !m_acceptConnections->isChecked()) {
        if (m_portalScreen) {
            m_portalScreen->stop();
        }
        return;
    }
    if (!m_portalScreen || m_portalScreen->displays().isEmpty()) {
        onPortalCaptureFailed(tr("The desktop did not provide a usable screen capture stream."));
        return;
    }
    if (!m_uinputInput) {
        m_uinputInput = new UinputInputSink(this);
    }
    const bool controlAvailable = m_uinputInput->initialize();
    if (!controlAvailable) {
        AppLog::warn(QStringLiteral("hosting"),
                     QStringLiteral("Wayland input control unavailable: %1")
                         .arg(m_uinputInput->lastError()));
    }
    configureAndStartHost(m_portalScreen, m_uinputInput, controlAvailable);
}

void MainWindow::onPortalCaptureFailed(const QString &message)
{
    AppLog::warn(QStringLiteral("hosting"),
                 QStringLiteral("Wayland screen sharing failed: %1").arg(message));
    showHostingError(message);
}

void MainWindow::configureAndStartHost(IScreenCapture *screen, IInputSink *input, bool controlAvailable)
{
    m_hostControlAvailable = controlAvailable;

    HostOptions options;
    options.deviceId = m_settings.deviceId;
    options.displayName = m_settings.effectiveDisplayName();
    options.relayUrl = m_settings.relayUrl;
    options.proxyUrl = m_settings.proxyUrl;
    options.enableRelay = m_settings.enableRelay;
    options.enableDirectListener = m_settings.enableDirectListener;
    options.directPort = m_settings.directPort;
    options.enableLanDiscovery = m_settings.enableLanDiscovery;
    options.enableP2P = m_settings.enableP2P;
    options.allowAttended = m_settings.allowAttended;
    options.unattendedVerifier = m_settings.unattendedEnabled ? m_settings.unattendedVerifierValue()
                                                              : SrpVerifier{};
    options.hasUnattendedVerifier = options.unattendedVerifier.isValid();
    options.forceViewOnly = !controlAvailable;
    options.input = controlAvailable ? input : nullptr;
    options.clipboard = m_clipboard;
    options.shareAudio = m_settings.shareAudio;
    options.autoAcceptFiles = m_settings.autoAcceptFiles;
    options.audioCaptureFactory = []() -> IAudioCapture * { return new LinuxAudioCapture(); };
    options.version = QCoreApplication::applicationVersion();
    options.defaultMaxFps = 10;
    options.screen = screen;
    if (!m_host) {
        m_host = new HostService(options, this);
        connect(m_host, &HostService::statusChanged, this, &MainWindow::refreshHosting);
        connect(m_host, &HostService::consentRequested, this, &MainWindow::requestConsent);
        connect(m_host, &HostService::fileOfferRequested, this, &MainWindow::requestFileOffer);
        connect(m_host, &HostService::sessionHostFileSendProgress, this,
                [this](const QString &sessionId, const QString &, qint64 bytes, qint64 total) {
                    onHostFileSendProgress(sessionId, bytes, total);
                });
        connect(m_host, &HostService::sessionHostFileSendFinished, this,
                [this](const QString &sessionId, const QString &name, bool ok,
                       const QString &message) {
                    onHostFileSendFinished(sessionId, name, ok, message);
                });
        connect(m_host, &HostService::sessionUnreadChanged, this,
                [this](const QString &, int) { refreshHostSessions(); });
        connect(m_host, &HostService::sessionAdded, this, [this](const ActiveHostSession &session) {
            m_hostSessionDetails.insert(session.id, session);
            refreshHostSessions();
        });
        connect(m_host, &HostService::sessionRemoved, this,
                [this](const QString &id, const QString &reason) {
                    if (m_hostFileSend.active && m_hostFileSend.sessionId == id) {
                        abortHostFileSendForSession();
                    }
                    const ActiveHostSession session = m_hostSessionDetails.take(id);
                    if (!session.id.isEmpty()) {
                        SessionHistoryEntry entry;
                        entry.id = guidKey(newGuid());
                        entry.timestampUtc = QDateTime::currentDateTimeUtc();
                        entry.direction = QStringLiteral("incoming");
                        entry.peerName = session.controllerName;
                        entry.mode = transportKindName(session.transportKind);
                        entry.authMode = session.authMode;
                        entry.outcome = SessionHistoryRules::outcomeForCloseReason(reason);
                        entry.durationSeconds = qMax(
                            0, static_cast<int>(session.connectedAtUtc.secsTo(QDateTime::currentDateTimeUtc())));
                        recordHistory(entry);
                    }
                    refreshHostSessions();
                });
    } else {
        m_host->updateOptions(options);
    }
    m_host->start();
    refreshHosting();
}

void MainWindow::refreshHosting()
{
    refreshHostSessions();
    if (!m_host) {
        refreshNearbyDevices({});
        return;
    }
    const HostStatus status = m_host->status();
    refreshNearbyDevices(status.lanDevices);
    refreshUnattendedUi();
    m_securityCode->setText(status.running ? status.securityCode : QStringLiteral("----"));
    m_copyCode->setEnabled(status.running);
    if (!status.running) {
        if (m_portalScreen && m_portalScreen->isStarting()) {
            m_hostStatus->setText(
                tr("Waiting for screen sharing permission. Choose a display in the system dialog."));
            m_sharingSummary->setText(tr("Waiting for screen sharing permission"));
            return;
        }
        m_hostStatus->setText(tr("Screen sharing is off. Turn it on to allow connection requests."));
        m_sharingSummary->setText(tr("Screen sharing off"));
        return;
    }

    QStringList details;
    if (status.directListening) {
        const QStringList localAddresses = EndpointParser::localIPv4Addresses()
            + EndpointParser::localIPv6Addresses();
        const auto endpoints = EndpointParser::formatDirectEndpoints(localAddresses, status.directPort);
        details.append(endpoints.isEmpty() ? tr("Direct port: %1").arg(status.directPort)
                                          : tr("Direct: %1").arg(endpoints.join(QStringLiteral(", "))));
    } else if (!status.directError.isEmpty()) {
        details.append(tr("Direct listener unavailable: %1").arg(status.directError));
    }
    if (status.relayState == QLatin1String("Connected")) {
        details.append(tr("Relay online"));
    } else if (status.relayState == QLatin1String("Connecting")) {
        details.append(tr("Waiting for relay registration"));
    }
    if (!m_hostControlAvailable) {
        details.append(tr("Input control unavailable; view-only requests only"));
    }
    if (details.isEmpty()) {
        details.append(tr("No connection route available"));
    }
    details.append(tr("%n active viewer(s)", nullptr, status.sessions.size()));
    m_hostStatus->setText(details.join(QStringLiteral(". ")));
    m_sharingSummary->setText(
        status.sessions.isEmpty()
            ? (m_hostControlAvailable ? tr("Accepting view and control requests") : tr("Accepting view-only requests"))
            : tr("Screen sharing active"));
}

void MainWindow::refreshNearbyDevices(const QList<DiscoveredDevice> &devices)
{
    if (!m_nearbyList || !m_nearbyEmpty) {
        return;
    }
    bool changed = devices.size() != m_nearbyDevices.size();
    if (!changed) {
        for (int i = 0; i < devices.size(); ++i) {
            const DiscoveredDevice &a = devices.at(i);
            const DiscoveredDevice &b = m_nearbyDevices.at(i);
            if (a.deviceId != b.deviceId || a.name != b.name || a.directPort != b.directPort
                || a.address != b.address) {
                changed = true;
                break;
            }
        }
    }
    if (!changed) {
        return;
    }
    m_nearbyDevices = devices;
    clearLayout(m_nearbyList);
    m_nearbyEmpty->setVisible(devices.isEmpty());
    for (const DiscoveredDevice &device : devices) {
        auto *row = subtle(m_nearbyList->parentWidget());
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(12, 10, 12, 10);
        rowLayout->setSpacing(12);
        rowLayout->addWidget(iconTile(Icons::Name::Monitor, QStringLiteral("iconAccent"), row), 0,
                             Qt::AlignVCenter);
        auto *titles = new QVBoxLayout;
        titles->setSpacing(1);
        titles->addWidget(label(device.name, "h3", row));
        titles->addWidget(caption(device.deviceId, row));
        rowLayout->addLayout(titles, 1);
        auto *endpoint = label(device.endpointText(), "mono", row);
        endpoint->setTextInteractionFlags(Qt::TextSelectableByMouse);
        rowLayout->addWidget(endpoint, 0, Qt::AlignVCenter);
        auto *connectButton = button(tr("Connect"), "secondary", row);
        connect(connectButton, &QPushButton::clicked, this,
                [this, address = device.endpointText()]() { prefillDirectTarget(address); });
        rowLayout->addWidget(connectButton, 0, Qt::AlignVCenter);
        m_nearbyList->addWidget(row);
    }
}

void MainWindow::refreshHostSessions()
{
    if (!m_hostSessionsCard || !m_hostSessionsList) {
        return;
    }
    while (QLayoutItem *item = m_hostSessionsList->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            delete widget;
        }
        delete item;
    }
    if (!m_host) {
        m_hostSessionsCard->hide();
        return;
    }
    const QList<ActiveHostSession> sessions = m_host->status().sessions;
    if (sessions.isEmpty()) {
        m_hostSessionsCard->hide();
        return;
    }
    for (const ActiveHostSession &session : sessions) {
        auto *row = new QFrame(m_hostSessionsCard);
        row->setObjectName(QStringLiteral("subtle"));
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(12, 10, 12, 10);
        rowLayout->setSpacing(12);
        rowLayout->addWidget(iconTile(Icons::Name::Monitor, QStringLiteral("iconAccent"), row), 0,
                             Qt::AlignVCenter);
        auto *titles = new QVBoxLayout;
        titles->setSpacing(1);
        titles->addWidget(label(session.controllerName.isEmpty() ? tr("Remote controller")
                                                                  : session.controllerName,
                                "h3", row));
        titles->addWidget(caption(session.subtitle(), row));
        rowLayout->addLayout(titles, 1);
        rowLayout->addWidget(chip(session.viewOnly ? tr("VIEW ONLY") : tr("CONTROL"),
                                  session.viewOnly ? QStringLiteral("chipAccent") : QStringLiteral("chipWarn"), row),
                             0, Qt::AlignVCenter);
        auto *chatButton = button(session.unreadChatCount > 0
                                      ? tr("Chat (%1)").arg(session.unreadChatCount)
                                      : tr("Chat"),
                                  "secondary", row);
        chatButton->setIcon(Icons::pixmap(Icons::Name::Chat,
                                          palette().color(QPalette::WindowText).name(), 13));
        chatButton->setIconSize(QSize(14, 14));
        chatButton->setToolTip(tr("Open encrypted chat with this remote session"));
        connect(chatButton, &QPushButton::clicked, this,
                [this, session]() { openHostChat(session); });
        rowLayout->addWidget(chatButton, 0, Qt::AlignVCenter);
        if (session.canOfferFiles()) {
            auto *sendButton = button(tr("Send file"), "secondary", row);
            sendButton->setIcon(
                Icons::pixmap(Icons::Name::Send, palette().color(QPalette::WindowText).name(), 13));
            sendButton->setIconSize(QSize(14, 14));
            sendButton->setToolTip(tr("Send one or more files to this remote session"));
            sendButton->setEnabled(!m_hostFileSend.active);
            connect(sendButton, &QPushButton::clicked, this, [this, session]() {
                if (m_hostFileSend.active || !m_host) {
                    return;
                }
                const QString name = session.controllerName.trimmed().isEmpty()
                    ? tr("the remote PC")
                    : session.controllerName.trimmed();
                const QStringList paths = QFileDialog::getOpenFileNames(
                    this, tr("Send files to %1").arg(name), QString(), tr("All files (*)"));
                if (!paths.isEmpty()) {
                    const QString sessionId = session.id;
                    QTimer::singleShot(0, this,
                                       [this, sessionId, name, paths]() {
                                           sendHostFiles(sessionId, name, paths);
                                       });
                }
            });
            rowLayout->addWidget(sendButton, 0, Qt::AlignVCenter);
        }
        auto *endButton = button(tr("Disconnect"), "dangerOutline", row);
        connect(endButton, &QPushButton::clicked, this, [this, id = session.id]() {
            if (m_host) {
                m_host->closeSession(id);
            }
        });
        rowLayout->addWidget(endButton, 0, Qt::AlignVCenter);
        m_hostSessionsList->addWidget(row);
    }
    m_hostSessionsCard->show();
}

void MainWindow::openHostChat(const ActiveHostSession &session)
{
    if (HostChatDialog *existing = m_hostChats.value(session.id, nullptr)) {
        existing->show();
        existing->raise();
        existing->activateWindow();
        return;
    }
    if (!m_host) {
        return;
    }
    auto *dialog = new HostChatDialog(session.id, session.controllerName, m_host, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    m_hostChats.insert(session.id, dialog);
    connect(dialog, &QObject::destroyed, this,
            [this, id = session.id]() { m_hostChats.remove(id); });
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void MainWindow::sendHostFiles(const QString &sessionId, const QString &controllerName,
                               const QStringList &paths)
{
    if (m_hostFileSend.active || paths.isEmpty() || !m_host) {
        return;
    }
    m_hostFileSend = HostFileSendState {};
    m_hostFileSend.active = true;
    m_hostFileSend.sessionId = sessionId;
    m_hostFileSend.controllerName = controllerName.trimmed().isEmpty()
        ? tr("the remote PC")
        : controllerName.trimmed();
    m_hostFileSend.queue = paths;
    m_hostFileSend.total = paths.size();
    m_hostFileSend.statusText = tr("Preparing to send files to %1…").arg(m_hostFileSend.controllerName);
    refreshHostFileSendUi();
    refreshHostSessions();
    startNextHostFile();
}

void MainWindow::startNextHostFile()
{
    if (!m_hostFileSend.active) {
        return;
    }
    while (true) {
        if (m_hostFileSend.queue.isEmpty()) {
            finishHostFileSend();
            return;
        }
        ActiveHostSession session;
        if (m_host) {
            const QList<ActiveHostSession> sessions = m_host->status().sessions;
            for (const ActiveHostSession &candidate : sessions) {
                if (candidate.id == m_hostFileSend.sessionId) {
                    session = candidate;
                    break;
                }
            }
        }
        if (session.id.isEmpty() || !session.canOfferFiles()) {
            abortHostFileSendForSession();
            return;
        }
        const QString path = m_hostFileSend.queue.takeFirst();
        const QFileInfo info(path);
        m_hostFileSend.currentPath = path;
        m_hostFileSend.currentName = info.fileName().isEmpty() ? path : info.fileName();
        m_hostFileSend.bytes = 0;
        m_hostFileSend.totalBytes = qMax<qint64>(0, info.size());
        m_hostFileSend.percent = 0;
        m_hostFileSend.paused = false;
        m_hostFileSend.starting = true;
        m_hostFileSend.startingError.clear();
        QString error;
        const bool ok = m_host->sendFile(m_hostFileSend.sessionId, path, &error);
        m_hostFileSend.starting = false;
        if (!ok) {
            const QString detail = !m_hostFileSend.startingError.isEmpty()
                ? m_hostFileSend.startingError
                : (error.trimmed().isEmpty() ? tr("The file could not be sent.") : error.trimmed());
            m_hostFileSend.startingError.clear();
            ++m_hostFileSend.failed;
            m_hostFileSend.lastError =
                QStringLiteral("%1: %2").arg(m_hostFileSend.currentName, detail);
            m_hostFileSend.failedPaths.append(path);
            m_hostFileSend.currentPath.clear();
            m_hostFileSend.currentName.clear();
            continue;
        }
        m_hostFileSend.startingError.clear();
        const int ordinal = m_hostFileSend.sent + m_hostFileSend.failed + 1;
        m_hostFileSend.statusText = m_hostFileSend.total <= 1
            ? tr("Sending %1 to %2…").arg(m_hostFileSend.currentName, m_hostFileSend.controllerName)
            : tr("Sending %1 (%2/%3) to %4…")
                  .arg(m_hostFileSend.currentName)
                  .arg(ordinal)
                  .arg(m_hostFileSend.total)
                  .arg(m_hostFileSend.controllerName);
        refreshHostFileSendUi();
        return;
    }
}

void MainWindow::finishHostFileSend()
{
    m_hostFileSend.active = false;
    m_hostFileSend.paused = false;
    m_hostFileSend.currentPath.clear();
    m_hostFileSend.currentName.clear();
    m_hostFileSend.bytes = 0;
    m_hostFileSend.totalBytes = 0;
    m_hostFileSend.percent = 0;
    if (m_hostFileSend.failed == 0 && m_hostFileSend.sent == m_hostFileSend.total) {
        m_hostFileSend.statusText = m_hostFileSend.total <= 1
            ? tr("File sent to %1.").arg(m_hostFileSend.controllerName)
            : tr("Sent %1 files to %2.").arg(m_hostFileSend.sent).arg(m_hostFileSend.controllerName);
        m_hostFileSend.lastError.clear();
    } else if (m_hostFileSend.sent == 0) {
        m_hostFileSend.statusText = tr("File not sent: %1")
            .arg(m_hostFileSend.lastError.isEmpty() ? tr("the file could not be sent.")
                                                    : m_hostFileSend.lastError);
    } else {
        m_hostFileSend.statusText = tr("Sent %1 of %2 files to %3; %4 failed.")
                                        .arg(m_hostFileSend.sent)
                                        .arg(m_hostFileSend.total)
                                        .arg(m_hostFileSend.controllerName)
                                        .arg(m_hostFileSend.failed);
    }
    refreshHostFileSendUi();
    refreshHostSessions();
}

void MainWindow::abortHostFileSendForSession()
{
    if (!m_hostFileSend.active) {
        return;
    }
    m_hostFileSend.active = false;
    m_hostFileSend.paused = false;
    m_hostFileSend.queue.clear();
    m_hostFileSend.failedPaths.clear();
    m_hostFileSend.currentPath.clear();
    m_hostFileSend.currentName.clear();
    m_hostFileSend.bytes = 0;
    m_hostFileSend.totalBytes = 0;
    m_hostFileSend.percent = 0;
    m_hostFileSend.statusText = tr("File send failed: the session ended.");
    refreshHostFileSendUi();
}

void MainWindow::onHostFileSendProgress(const QString &sessionId, qint64 bytes, qint64 total)
{
    if (!m_hostFileSend.active || m_hostFileSend.starting || sessionId != m_hostFileSend.sessionId) {
        return;
    }
    m_hostFileSend.bytes = qMax<qint64>(0, bytes);
    m_hostFileSend.totalBytes = qMax<qint64>(0, total);
    m_hostFileSend.percent = m_hostFileSend.totalBytes > 0
        ? static_cast<int>(qBound<qint64>(qint64(0), m_hostFileSend.bytes * 100 / m_hostFileSend.totalBytes,
                                          qint64(100)))
        : 0;
    const QString bytesText = tr("%1 / %2")
                                  .arg(SessionDiagnostics::formatBytes(m_hostFileSend.bytes),
                                       SessionDiagnostics::formatBytes(m_hostFileSend.totalBytes));
    const int ordinal = m_hostFileSend.sent + m_hostFileSend.failed + 1;
    const QString target = m_hostFileSend.total <= 1
        ? m_hostFileSend.currentName
        : tr("%1 (%2/%3)").arg(m_hostFileSend.currentName).arg(ordinal).arg(m_hostFileSend.total);
    const QString verb = m_hostFileSend.paused ? tr("Paused") : tr("Sending");
    m_hostFileSend.statusText = tr("%1 %2 to %3 · %4% · %5")
                                    .arg(verb, target, m_hostFileSend.controllerName)
                                    .arg(m_hostFileSend.percent)
                                    .arg(bytesText);
    refreshHostFileSendUi();
}

void MainWindow::onHostFileSendFinished(const QString &sessionId, const QString &name, bool ok,
                                        const QString &message)
{
    if (m_hostFileSend.starting) {
        if (sessionId == m_hostFileSend.sessionId && !ok && !message.trimmed().isEmpty()) {
            m_hostFileSend.startingError = message.trimmed();
        }
        return;
    }
    if (!m_hostFileSend.active || sessionId != m_hostFileSend.sessionId) {
        return;
    }
    if (m_hostFileSend.canceling) {
        if (!m_hostFileSend.currentPath.isEmpty()) {
            m_hostFileSend.failedPaths.append(m_hostFileSend.currentPath);
        }
        m_hostFileSend.failedPaths.append(m_hostFileSend.queue);
        m_hostFileSend.queue.clear();
        m_hostFileSend.active = false;
        m_hostFileSend.paused = false;
        m_hostFileSend.currentPath.clear();
        m_hostFileSend.currentName.clear();
        m_hostFileSend.bytes = 0;
        m_hostFileSend.totalBytes = 0;
        m_hostFileSend.percent = 0;
        m_hostFileSend.statusText = m_hostFileSend.sent > 0
            ? tr("File send canceled after %1 of %2 files.")
                  .arg(m_hostFileSend.sent)
                  .arg(m_hostFileSend.total)
            : tr("File send canceled.");
        refreshHostFileSendUi();
        refreshHostSessions();
        return;
    }
    if (ok) {
        ++m_hostFileSend.sent;
    } else {
        ++m_hostFileSend.failed;
        const QString fileName = !name.trimmed().isEmpty() ? name : m_hostFileSend.currentName;
        m_hostFileSend.lastError = QStringLiteral("%1: %2")
                                       .arg(fileName,
                                            message.trimmed().isEmpty() ? tr("the file was not sent.")
                                                                        : message.trimmed());
        if (!m_hostFileSend.currentPath.isEmpty()) {
            m_hostFileSend.failedPaths.append(m_hostFileSend.currentPath);
        }
    }
    m_hostFileSend.currentPath.clear();
    m_hostFileSend.currentName.clear();
    m_hostFileSend.bytes = 0;
    m_hostFileSend.totalBytes = 0;
    m_hostFileSend.percent = 0;
    m_hostFileSend.paused = false;
    startNextHostFile();
}

void MainWindow::togglePauseHostFileSend()
{
    if (!m_hostFileSend.active || !m_host) {
        return;
    }
    const bool paused = !m_hostFileSend.paused;
    if (!m_host->setFileSendPaused(m_hostFileSend.sessionId, paused)) {
        return;
    }
    m_hostFileSend.paused = paused;
    if (!m_hostFileSend.currentName.isEmpty()) {
        onHostFileSendProgress(m_hostFileSend.sessionId, m_hostFileSend.bytes, m_hostFileSend.totalBytes);
    } else {
        refreshHostFileSendUi();
    }
}

void MainWindow::cancelHostFileSend()
{
    if (!m_hostFileSend.active || !m_host) {
        return;
    }
    m_hostFileSend.canceling = true;
    QString error;
    const bool ok = m_host->cancelFileSend(m_hostFileSend.sessionId, &error);
    m_hostFileSend.canceling = false;
    if (!ok && m_hostFileSend.active) {
        // The transfer may have completed just before the cancel request; let its
        // completion handler settle the UI state.
        refreshHostFileSendUi();
    }
}

void MainWindow::retryHostFileSend()
{
    if (m_hostFileSend.active || m_hostFileSend.failedPaths.isEmpty() || !m_host) {
        return;
    }
    bool sessionActive = false;
    const QList<ActiveHostSession> sessions = m_host->status().sessions;
    for (const ActiveHostSession &session : sessions) {
        if (session.id == m_hostFileSend.sessionId && session.canOfferFiles()) {
            sessionActive = true;
            break;
        }
    }
    if (!sessionActive) {
        return;
    }
    const QString sessionId = m_hostFileSend.sessionId;
    const QString controllerName = m_hostFileSend.controllerName;
    const QStringList paths = m_hostFileSend.failedPaths;
    sendHostFiles(sessionId, controllerName, paths);
}

void MainWindow::dismissHostFileSend()
{
    if (m_hostFileSend.active) {
        return;
    }
    m_hostFileSend = HostFileSendState {};
    refreshHostFileSendUi();
}

void MainWindow::refreshHostFileSendUi()
{
    if (!m_hostFileSendCard) {
        return;
    }
    const bool visible = m_hostFileSend.active || !m_hostFileSend.statusText.isEmpty();
    m_hostFileSendCard->setVisible(visible);
    if (!visible) {
        return;
    }
    if (m_hostFileSend.active) {
        m_hostFileSendTitle->setText(m_hostFileSend.paused
                                         ? tr("Paused sending to %1").arg(m_hostFileSend.controllerName)
                                         : tr("Sending files to %1").arg(m_hostFileSend.controllerName));
    } else {
        m_hostFileSendTitle->setText(tr("Host file transfer"));
    }
    m_hostFileSendStatus->setText(m_hostFileSend.statusText);
    m_hostFileSendStatus->setVisible(!m_hostFileSend.statusText.isEmpty());
    m_hostFileSendProgress->setVisible(m_hostFileSend.active);
    m_hostFileSendProgress->setValue(qBound(0, m_hostFileSend.percent, 100));
    m_hostFileSendPauseBtn->setVisible(m_hostFileSend.active);
    m_hostFileSendPauseBtn->setText(m_hostFileSend.paused ? tr("Resume send") : tr("Pause send"));
    m_hostFileSendCancelBtn->setVisible(m_hostFileSend.active);
    bool canRetry = !m_hostFileSend.active && !m_hostFileSend.failedPaths.isEmpty() && m_host;
    if (canRetry) {
        canRetry = false;
        const QList<ActiveHostSession> sessions = m_host->status().sessions;
        for (const ActiveHostSession &session : sessions) {
            if (session.id == m_hostFileSend.sessionId && session.canOfferFiles()) {
                canRetry = true;
                break;
            }
        }
    }
    m_hostFileSendRetryBtn->setVisible(canRetry);
    m_hostFileSendDismissBtn->setVisible(!m_hostFileSend.active);
}

void MainWindow::refreshAddressBook()
{
    if (!m_addressBookCard || !m_savedList || !m_groupFilters) {
        return;
    }
    if (m_settings.savedDevices.isEmpty()) {
        clearLayout(m_savedList);
        clearLayout(m_groupFilters);
        m_addressBookCard->hide();
        return;
    }

    QStringList groupNames = AddressBook::groups(m_settings);
    bool hasUngrouped = false;
    for (const SavedDevice &device : m_settings.savedDevices) {
        if (device.group.trimmed().isEmpty()) {
            hasUngrouped = true;
            break;
        }
    }
    QStringList filters;
    filters << AddressBook::allFilter() << AddressBook::favoritesFilter();
    filters.append(groupNames);
    if (hasUngrouped) {
        filters << AddressBook::ungroupedFilter();
    }
    bool filterValid = false;
    for (const QString &filter : filters) {
        if (filter.compare(m_groupFilter, Qt::CaseInsensitive) == 0) {
            filterValid = true;
            break;
        }
    }
    if (!filterValid) {
        m_groupFilter = AddressBook::allFilter();
    }

    clearLayout(m_groupFilters);
    int filterIndex = 0;
    for (const QString &filter : filters) {
        auto *pill = button(filter, "pill", m_addressBookCard);
        pill->setCheckable(true);
        pill->setChecked(filter.compare(m_groupFilter, Qt::CaseInsensitive) == 0);
        connect(pill, &QPushButton::clicked, this, [this, filter] {
            m_groupFilter = filter;
            QTimer::singleShot(0, this, &MainWindow::refreshAddressBook);
        });
        m_groupFilters->addWidget(pill, filterIndex / 5, filterIndex % 5);
        ++filterIndex;
    }

    clearLayout(m_savedList);
    const QList<SavedDevice> devices = AddressBook::filtered(m_settings, m_savedSearch->text(), m_groupFilter);
    m_savedEmpty->setVisible(devices.isEmpty());
    m_savedEmpty->setText(tr("No saved devices match your search or filter."));
    for (const SavedDevice &device : devices) {
        const QString mode = AddressBook::modeOf(device);
        const QString target = AddressBook::targetOf(device);
        auto *row = subtle(m_addressBookCard);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(10, 10, 10, 10);
        rowLayout->setSpacing(10);
        rowLayout->addWidget(iconTile(mode == QLatin1String("direct") ? Icons::Name::Monitor : Icons::Name::Globe,
                                      QStringLiteral("iconAccent"), row),
                             0, Qt::AlignVCenter);
        auto *titles = new QVBoxLayout;
        titles->setSpacing(2);
        auto *nameRow = new QHBoxLayout;
        nameRow->setSpacing(8);
        nameRow->addWidget(label(AddressBook::displayNameOf(device), "h3", row));
        if (!device.group.trimmed().isEmpty()) {
            nameRow->addWidget(chip(device.group.trimmed(), QStringLiteral("chipAccent"), row), 0,
                               Qt::AlignVCenter);
        }
        nameRow->addStretch();
        titles->addLayout(nameRow);
        const QString lastUsed = device.lastConnectedUtc.isValid()
            ? QLocale().toString(device.lastConnectedUtc.toLocalTime(), QStringLiteral("MMM d, HH:mm"))
            : tr("Never");
        titles->addWidget(caption(tr("%1 · %2 · Last used %3")
                                      .arg(target, mode == QLatin1String("direct") ? tr("Direct") : tr("Relay"),
                                           lastUsed),
                                  row));
        if (mode == QLatin1String("relay") && !device.relayUrl.trimmed().isEmpty()) {
            auto *relayRow = new QHBoxLayout;
            relayRow->setSpacing(0);
            relayRow->addWidget(chip(tr("Relay: %1").arg(device.relayUrl.trimmed()), QStringLiteral("chip"), row));
            relayRow->addStretch();
            titles->addLayout(relayRow);
        }
        rowLayout->addLayout(titles, 1);

        auto *favoriteButton = button(device.isFavorite ? QStringLiteral("★") : QStringLiteral("☆"), "ghost", row);
        favoriteButton->setToolTip(device.isFavorite ? tr("Remove from favorites") : tr("Add to favorites"));
        favoriteButton->setFixedWidth(34);
        connect(favoriteButton, &QPushButton::clicked, this, [this, mode, target] {
            AppSettings updated = m_settings;
            if (SavedDevice *saved = AddressBook::find(updated, mode, target)) {
                saved->isFavorite = !saved->isFavorite;
            }
            if (m_store.save(updated)) {
                m_settings = updated;
            } else {
                statusBar()->showMessage(tr("Saved devices could not be saved."), 4000);
            }
            QTimer::singleShot(0, this, &MainWindow::refreshAddressBook);
        });
        rowLayout->addWidget(favoriteButton, 0, Qt::AlignVCenter);

        auto *useButton = button(tr("Use"), "secondary", row);
        connect(useButton, &QPushButton::clicked, this, [this, device] {
            if (AddressBook::modeOf(device) == QLatin1String("direct")) {
                m_directMode->click();
            } else {
                m_relayMode->click();
            }
            m_target->setText(AddressBook::targetOf(device));
            m_errorFrame->hide();
            m_secret->setFocus(Qt::OtherFocusReason);
        });
        rowLayout->addWidget(useButton, 0, Qt::AlignVCenter);

        auto *editButton = button(tr("Edit"), "ghost", row);
        connect(editButton, &QPushButton::clicked, this, [this, mode, target] {
            const SavedDevice *current = AddressBook::find(m_settings, mode, target);
            if (!current) {
                refreshAddressBook();
                return;
            }
            const SavedDevice editing = *current;
            QDialog dialog(this);
            dialog.setObjectName(QStringLiteral("editDeviceDialog"));
            dialog.setWindowTitle(tr("Edit saved device"));
            dialog.setMinimumWidth(430);
            auto *dialogLayout = new QVBoxLayout(&dialog);
            dialogLayout->setContentsMargins(20, 18, 20, 18);
            dialogLayout->setSpacing(12);
            dialogLayout->addWidget(h2(tr("Edit saved device"), &dialog));
            auto *nameEdit = lineEdit(&dialog, tr("Name for this computer"));
            nameEdit->setText(editing.name);
            nameEdit->setMaxLength(AppSettings::kMaxSavedDeviceNameLength);
            dialogLayout->addWidget(field(&dialog, tr("DISPLAY NAME"), nameEdit));
            auto *groupEdit = lineEdit(&dialog, tr("e.g. Office, Family"));
            groupEdit->setText(editing.group);
            groupEdit->setMaxLength(AppSettings::kMaxSavedDeviceGroupLength);
            dialogLayout->addWidget(field(&dialog, tr("GROUP"), groupEdit));
            QLineEdit *relayEdit = nullptr;
            if (AddressBook::modeOf(editing) == QLatin1String("relay")) {
                relayEdit = lineEdit(&dialog, tr("Leave blank to use your default relay URL"));
                relayEdit->setText(editing.relayUrl);
                dialogLayout->addWidget(field(
                    &dialog, tr("RELAY SERVER FOR THIS DEVICE (OPTIONAL)"), relayEdit,
                    tr("Set this when the device is registered on a different relay server.")));
            }
            auto *favorite = new QCheckBox(tr("Favorite"), &dialog);
            favorite->setChecked(editing.isFavorite);
            dialogLayout->addWidget(favorite);
            auto *error = label(QString(), "statusError", &dialog);
            error->hide();
            dialogLayout->addWidget(error);
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
            buttons->button(QDialogButtonBox::Save)->setObjectName(QStringLiteral("primary"));
            buttons->button(QDialogButtonBox::Cancel)->setObjectName(QStringLiteral("secondary"));
            connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
                AppSettings updated = m_settings;
                QString validationError;
                if (!AddressBook::applyEdit(updated, mode, target, nameEdit->text(), groupEdit->text(),
                                            favorite->isChecked(), relayEdit ? relayEdit->text() : QString(),
                                            &validationError)) {
                    error->setText(validationError);
                    error->show();
                    return;
                }
                if (!m_store.save(updated)) {
                    error->setText(tr("Saved devices could not be saved."));
                    error->show();
                    return;
                }
                m_settings = updated;
                dialog.accept();
                QTimer::singleShot(0, this, [this] {
                    refreshAddressBook();
                    updateRelayHint();
                });
            });
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            dialog.exec();
        });
        rowLayout->addWidget(editButton, 0, Qt::AlignVCenter);

        auto *removeButton = button(tr("Remove"), "ghost", row);
        connect(removeButton, &QPushButton::clicked, this, [this, mode, target] {
            AppSettings updated = m_settings;
            AddressBook::remove(updated, mode, target);
            if (m_store.save(updated)) {
                m_settings = updated;
            } else {
                statusBar()->showMessage(tr("Saved devices could not be saved."), 4000);
            }
            QTimer::singleShot(0, this, [this] {
                refreshAddressBook();
                updateRelayHint();
            });
        });
        rowLayout->addWidget(removeButton, 0, Qt::AlignVCenter);
        m_savedList->addWidget(row);
    }
    m_addressBookCard->show();
}

void MainWindow::updateRelayHint()
{
    if (!m_relayHint || !m_target) {
        return;
    }
    if (m_directSelected) {
        m_relayHint->hide();
        return;
    }
    const QString id = AddressBook::normalizeDeviceIdInput(m_target->text());
    const QString override = AddressBook::relayOverride(m_settings, id);
    if (override.isEmpty()) {
        m_relayHint->hide();
        return;
    }
    m_relayHint->setText(tr("Uses this device's saved relay: %1").arg(override));
    m_relayHint->show();
}

void MainWindow::refreshHistory()
{
    if (!m_historyList) {
        return;
    }
    clearLayout(m_historyList);
    if (m_clearHistory) {
        m_clearHistory->setEnabled(!m_settings.history.isEmpty());
    }
    if (m_historyEmpty) {
        m_historyEmpty->setVisible(m_settings.history.isEmpty());
    }
    for (const SessionHistoryEntry &entry : m_settings.history) {
        const SessionHistoryView view = SessionHistoryRules::describe(entry);
        auto *row = subtle(m_historyCard);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(10, 10, 10, 10);
        rowLayout->setSpacing(12);
        rowLayout->addWidget(iconTile(view.incoming ? Icons::Name::Monitor : Icons::Name::Globe,
                                      QStringLiteral("iconAccent"), row),
                             0, Qt::AlignVCenter);
        auto *titles = new QVBoxLayout;
        titles->setSpacing(2);
        titles->addWidget(label(view.peerName, "h3", row));
        titles->addWidget(caption(view.detailLine, row));
        rowLayout->addLayout(titles, 1);
        const QString tone = view.success ? QStringLiteral("chipOnline")
            : view.failure ? QStringLiteral("chipError") : QStringLiteral("chip");
        rowLayout->addWidget(chip(view.outcomeLabel, tone, row), 0, Qt::AlignVCenter);
        auto *timing = new QVBoxLayout;
        timing->setSpacing(2);
        auto *when = caption(view.whenText, row);
        when->setAlignment(Qt::AlignRight);
        timing->addWidget(when);
        if (!view.durationText.isEmpty()) {
            auto *duration = caption(view.durationText, row);
            duration->setAlignment(Qt::AlignRight);
            timing->addWidget(duration);
        }
        rowLayout->addLayout(timing);
        m_historyList->addWidget(row);
    }
}

void MainWindow::clearHistory()
{
    if (m_settings.history.isEmpty()) {
        return;
    }
    AppSettings updated = m_settings;
    updated.history.clear();
    if (!m_store.save(updated)) {
        statusBar()->showMessage(tr("Session history could not be saved."), 4000);
        return;
    }
    m_settings = updated;
    refreshHistory();
}

void MainWindow::recordHistory(SessionHistoryEntry entry)
{
    if (entry.id.trimmed().isEmpty()) {
        entry.id = guidKey(newGuid());
    }
    if (!entry.timestampUtc.isValid()) {
        entry.timestampUtc = QDateTime::currentDateTimeUtc();
    }
    m_settings.addHistory(entry);
    if (!m_store.save(m_settings)) {
        statusBar()->showMessage(tr("Session history could not be saved."), 4000);
    }
    refreshHistory();
}

void MainWindow::recordOutgoingHistory(const QString &outcome)
{
    if (!m_sessionConnected) {
        return;
    }
    SessionHistoryEntry entry;
    entry.id = guidKey(newGuid());
    entry.timestampUtc = QDateTime::currentDateTimeUtc();
    entry.direction = QStringLiteral("outgoing");
    entry.peerName = m_sessionHostName.trimmed().isEmpty() ? m_pendingTarget : m_sessionHostName.trimmed();
    entry.mode = m_pendingMode;
    entry.authMode = m_sessionAuth;
    entry.outcome = outcome.trimmed().isEmpty() ? QStringLiteral("completed") : outcome;
    entry.durationSeconds = qMax(0, static_cast<int>(m_sessionStartedUtc.secsTo(QDateTime::currentDateTimeUtc())));
    m_sessionConnected = false;
    recordHistory(entry);
}

void MainWindow::requestConsent(ConsentPrompt *prompt)
{
    auto *dialog = new QMessageBox(QMessageBox::Question, tr("Incoming connection"), QString(),
                                   QMessageBox::Yes | QMessageBox::No, this);
    dialog->setTextFormat(Qt::PlainText);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(prompt->viewOnly() ? tr("Incoming view-only request")
                                              : tr("Incoming control request"));
    dialog->setText(prompt->viewOnly()
                        ? tr("%1 wants to view your screen.").arg(prompt->controllerName())
                        : tr("%1 wants to view and control your screen.").arg(prompt->controllerName()));
    dialog->button(QMessageBox::Yes)->setText(tr("Allow"));
    dialog->button(QMessageBox::No)->setText(tr("Deny"));
    dialog->setDefaultButton(QMessageBox::No);
    dialog->setEscapeButton(QMessageBox::No);

    const QPointer<ConsentPrompt> pending(prompt);
    connect(dialog, &QDialog::finished, this, [pending](int result) {
        if (pending && !pending->isCompleted()) {
            if (result == QMessageBox::Yes && QDateTime::currentDateTimeUtc() < pending->expiresAtUtc()) {
                pending->allow();
            } else {
                pending->deny();
            }
        }
    });
    connect(prompt, &ConsentPrompt::decided, dialog, [dialog] {
        if (dialog->isVisible()) {
            dialog->reject();
        }
    });
    connect(prompt, &QObject::destroyed, dialog, &QDialog::reject);
    auto *timer = new QTimer(dialog);
    const auto refresh = [dialog, pending] {
        if (!pending || pending->isCompleted()) {
            dialog->reject();
            return;
        }
        const auto ms = QDateTime::currentDateTimeUtc().msecsTo(pending->expiresAtUtc());
        if (ms <= 0) {
            pending->expire();
            return;
        }
        const int seconds = (ms + 999) / 1000;
        dialog->setInformativeText(
            pending->viewOnly()
                ? tr("View only. The request expires in %n second(s).", nullptr, seconds)
                : tr("Keyboard and mouse control. The request expires in %n second(s).", nullptr, seconds));
    };
    connect(timer, &QTimer::timeout, dialog, refresh);
    refresh();
    timer->start(1000);
    if (isMinimized()) {
        showNormal();
    }
    dialog->open();
}

void MainWindow::requestFileOffer(HostFileOfferPrompt *prompt)
{
    if (!prompt) {
        return;
    }
    auto *dialog = new QMessageBox(QMessageBox::Question, tr("Incoming file"), QString(),
                                   QMessageBox::Yes | QMessageBox::No, this);
    dialog->setTextFormat(Qt::PlainText);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const QString controller = prompt->controllerName().trimmed().isEmpty()
        ? tr("Unknown controller")
        : prompt->controllerName().trimmed();
    dialog->setText(tr("%1 wants to send a file to this PC.").arg(controller));
    dialog->button(QMessageBox::Yes)->setText(tr("Receive"));
    dialog->button(QMessageBox::No)->setText(tr("Decline"));
    dialog->setDefaultButton(QMessageBox::No);
    dialog->setEscapeButton(QMessageBox::No);

    auto *autoAccept = new QCheckBox(
        tr("Auto-accept files from this controller for the rest of this session"), dialog);
    dialog->setCheckBox(autoAccept);

    const QPointer<HostFileOfferPrompt> pending(prompt);
    const auto updateDetails = [dialog, pending] {
        if (!pending) {
            return;
        }
        const qint64 ms = QDateTime::currentDateTimeUtc().msecsTo(pending->expiresAtUtc());
        const int seconds = static_cast<int>((qMax<qint64>(0, ms) + 999) / 1000);
        QStringList lines;
        lines.append(QStringLiteral("%1 · %2")
                         .arg(pending->fileName(), SessionDiagnostics::formatBytes(pending->fileSize())));
        if (pending->isResume() && pending->fileSize() > 0) {
            const int percent = static_cast<int>(
                static_cast<double>(pending->resumeOffset()) * 100.0 / static_cast<double>(pending->fileSize()));
            lines.append(tr("Resuming at %1% (%2 already received).")
                             .arg(percent)
                             .arg(SessionDiagnostics::formatBytes(pending->resumeOffset())));
        }
        lines.append(tr("Regular files are saved in Downloads/DrishtiRemote. Clipboard copied-file batches still sync automatically."));
        lines.append(seconds <= 0
                         ? tr("The offer will be declined automatically.")
                         : tr("Automatically declined in %1:%2")
                               .arg(seconds / 60)
                               .arg(seconds % 60, 2, 10, QLatin1Char('0')));
        dialog->setInformativeText(lines.join(QLatin1Char('\n')));
    };
    connect(dialog, &QDialog::finished, dialog, [pending, autoAccept, updateDetails](int result) {
        if (!pending || pending->isCompleted()) {
            return;
        }
        if (result == QMessageBox::Yes) {
            if (QDateTime::currentDateTimeUtc() < pending->expiresAtUtc()) {
                pending->accept(autoAccept && autoAccept->isChecked());
            } else {
                pending->expire();
            }
        } else {
            pending->decline();
        }
    });
    connect(prompt, &HostFileOfferPrompt::decided, dialog, [dialog] {
        if (dialog->isVisible()) {
            dialog->reject();
        }
    });
    connect(prompt, &QObject::destroyed, dialog, [dialog] {
        if (dialog->isVisible()) {
            dialog->reject();
        }
    });
    auto *timer = new QTimer(dialog);
    const auto refresh = [dialog, pending, updateDetails] {
        if (!pending || pending->isCompleted()) {
            dialog->reject();
            return;
        }
        if (QDateTime::currentDateTimeUtc() >= pending->expiresAtUtc()) {
            pending->expire();
            return;
        }
        updateDetails();
    };
    connect(timer, &QTimer::timeout, dialog, refresh);
    updateDetails();
    timer->start(1000);
    if (isMinimized()) {
        showNormal();
    }
    dialog->open();
}

void MainWindow::refreshSettingsPage()
{
    m_displayName->setText(m_settings.displayName);
    m_controllerNameSetting->setText(m_settings.controllerName);
    m_relayUrl->setText(m_settings.relayUrl);
    m_proxyUrl->setText(m_settings.proxyUrl);
    if (m_allowAttended) {
        m_allowAttended->setChecked(m_settings.allowAttended);
    }
    if (m_enableRelay) {
        m_enableRelay->setChecked(m_settings.enableRelay);
    }
    if (m_enableDirectListener) {
        m_enableDirectListener->setChecked(m_settings.enableDirectListener);
    }
    if (m_directPort) {
        const QSignalBlocker blocker(m_directPort);
        m_directPort->setValue(m_settings.directPort);
    }
    if (m_enableLanDiscovery) {
        m_enableLanDiscovery->setChecked(m_settings.enableLanDiscovery);
    }
    if (m_enableP2P) {
        m_enableP2P->setChecked(m_settings.enableP2P);
    }
    if (m_shareAudio) {
        m_shareAudio->setChecked(m_settings.shareAudio);
    }
    if (m_autoAcceptFiles) {
        m_autoAcceptFiles->setChecked(m_settings.autoAcceptFiles);
    }
    if (m_startAtLogin) {
        const QSignalBlocker blocker(m_startAtLogin);
        m_startAtLogin->setChecked(XdgAutostart::isEnabled());
    }
    if (m_autoCheckUpdates) {
        m_autoCheckUpdates->setChecked(m_settings.autoCheckUpdates);
    }
    if (m_updateFrequency) {
        const QSignalBlocker blocker(m_updateFrequency);
        m_updateFrequency->setCurrentIndex(
            qMax(0, m_updateFrequency->findData(m_settings.updateFrequency)));
        if (m_updateCustomDays) {
            const bool custom = m_updateFrequency->currentData().toString()
                == QLatin1String(AppSettings::kUpdateFrequencyCustomDays);
            m_updateCustomDays->setVisible(custom);
            m_updateCustomDays->setEnabled(custom);
        }
    }
    if (m_updateCustomDays) {
        const QSignalBlocker blocker(m_updateCustomDays);
        m_updateCustomDays->setValue(m_settings.updateCustomDays);
    }
    if (m_updatePrereleases) {
        m_updatePrereleases->setChecked(m_settings.updateIncludePrereleases);
    }
    if (m_autoDownloadUpdates) {
        m_autoDownloadUpdates->setChecked(m_settings.autoDownloadUpdates);
    }
    if (m_recordingListLimit) {
        const QSignalBlocker blocker(m_recordingListLimit);
        m_recordingListLimit->setValue(m_settings.recordingListLimit);
    }
    m_controllerName->setText(m_settings.effectiveControllerName());
    updateRelayHint();
}

void MainWindow::setSettingsStatus(const QString &text, bool error)
{
    if (!m_settingsStatus) {
        return;
    }
    m_settingsStatus->setObjectName(error ? QStringLiteral("statusError") : QStringLiteral("statusSuccess"));
    m_settingsStatus->setText(text);
    m_settingsStatus->style()->unpolish(m_settingsStatus);
    m_settingsStatus->style()->polish(m_settingsStatus);
}

void MainWindow::saveSettings()
{
    QUrl relay;
    if (!EndpointParser::tryNormalizeRelayUrl(m_relayUrl->text(), relay) || !relay.userInfo().isEmpty()) {
        setSettingsStatus(tr("Enter a valid relay server URL."), true);
        return;
    }
    QString normalizedProxy;
    if (!normalizeProxyUrl(m_proxyUrl->text(), &normalizedProxy)) {
        setSettingsStatus(tr("Proxy URL is not valid. Use an http:// or https:// address without credentials, a path, or a query, or leave it blank."), true);
        return;
    }
    bool autostartFailed = false;
    const bool startAtLogin = m_startAtLogin && m_startAtLogin->isChecked();
    if (startAtLogin != XdgAutostart::isEnabled()) {
        if (!XdgAutostart::setEnabled(startAtLogin, QCoreApplication::applicationFilePath())) {
            autostartFailed = true;
        }
    }
    AppSettings updated = m_settings;
    updated.displayName = m_displayName->text().trimmed();
    updated.controllerName = m_controllerNameSetting->text().trimmed();
    updated.relayUrl = relay.toString();
    updated.proxyUrl = normalizedProxy;
    updated.theme = m_theme->currentData().toString();
    if (m_allowAttended) {
        updated.allowAttended = m_allowAttended->isChecked();
    }
    if (m_enableRelay) {
        updated.enableRelay = m_enableRelay->isChecked();
    }
    if (m_enableDirectListener) {
        updated.enableDirectListener = m_enableDirectListener->isChecked();
    }
    if (m_directPort) {
        updated.directPort = m_directPort->value();
    }
    if (m_enableLanDiscovery) {
        updated.enableLanDiscovery = m_enableLanDiscovery->isChecked();
    }
    if (m_enableP2P) {
        updated.enableP2P = m_enableP2P->isChecked();
    }
    updated.shareAudio = m_shareAudio && m_shareAudio->isChecked();
    if (m_autoAcceptFiles) {
        updated.autoAcceptFiles = m_autoAcceptFiles->isChecked();
    }
    if (!autostartFailed) {
        updated.startWithWindows = startAtLogin;
    }
    if (m_autoCheckUpdates) {
        updated.autoCheckUpdates = m_autoCheckUpdates->isChecked();
    }
    if (m_updateFrequency) {
        updated.updateFrequency = m_updateFrequency->currentData().toString();
    }
    if (m_updateCustomDays) {
        updated.updateCustomDays = m_updateCustomDays->value();
    }
    if (m_updatePrereleases) {
        updated.updateIncludePrereleases = m_updatePrereleases->isChecked();
    }
    if (m_autoDownloadUpdates) {
        updated.autoDownloadUpdates = m_autoDownloadUpdates->isChecked();
    }
    if (m_recordingListLimit) {
        updated.recordingListLimit = m_recordingListLimit->value();
    }
    if (!m_store.save(updated)) {
        setSettingsStatus(tr("Settings were not saved. Check that your settings directory is writable."), true);
        return;
    }
    m_settings = updated;
    Theme::apply(*qApp, m_settings.theme);
    refreshSettingsPage();
    updateRelayHint();
    if (m_host && m_host->isRunning()) {
        setHosting(true);
    }
    if (autostartFailed) {
        setSettingsStatus(
            tr("Settings saved, but the login autostart entry could not be updated. Check that your autostart folder is writable."),
            true);
    } else {
        setSettingsStatus(tr("Settings saved."), false);
    }
}

void MainWindow::enableUnattendedAccess()
{
    const QString password = m_newUnattendedPassword ? m_newUnattendedPassword->text() : QString();
    if (password.size() < 8) {
        setUnattendedStatus(tr("Unattended password must be at least 8 characters."), true);
        return;
    }
    if (password != (m_confirmUnattendedPassword ? m_confirmUnattendedPassword->text() : QString())) {
        setUnattendedStatus(tr("The two passwords do not match."), true);
        return;
    }
    AppSettings updated = m_settings;
    updated.setUnattendedPassword(password);
    if (!m_store.save(updated)) {
        setUnattendedStatus(
            tr("Unattended access could not be saved. Check that your settings directory is writable."),
            true);
        return;
    }
    m_settings = updated;
    if (m_newUnattendedPassword) {
        m_newUnattendedPassword->clear();
    }
    if (m_confirmUnattendedPassword) {
        m_confirmUnattendedPassword->clear();
    }
    AppLog::info(QStringLiteral("security"), QStringLiteral("Unattended access enabled"));
    if (m_host && m_host->isRunning()) {
        setHosting(true);
    }
    refreshUnattendedUi();
    setUnattendedStatus(
        tr("Unattended access enabled. Only a salted verifier is stored on this PC."), false);
}

void MainWindow::disableUnattendedAccess()
{
    AppSettings updated = m_settings;
    updated.clearUnattendedPassword();
    if (!m_store.save(updated)) {
        setUnattendedStatus(
            tr("Unattended access could not be disabled. Check that your settings directory is writable."),
            true);
        return;
    }
    m_settings = updated;
    if (m_newUnattendedPassword) {
        m_newUnattendedPassword->clear();
    }
    if (m_confirmUnattendedPassword) {
        m_confirmUnattendedPassword->clear();
    }
    AppLog::info(QStringLiteral("security"), QStringLiteral("Unattended access disabled"));
    if (m_host && m_host->isRunning()) {
        setHosting(true);
    }
    refreshUnattendedUi();
    setUnattendedStatus(
        tr("Unattended access disabled. Approval is required for every connection again."), false);
}

void MainWindow::refreshUnattendedUi()
{
    const bool enabled = m_settings.unattendedEnabled && m_settings.unattendedVerifierValue().isValid();
    if (m_unattendedChip) {
        m_unattendedChip->setText(tr("Unattended"));
        m_unattendedChip->setTone(enabled ? QStringLiteral("chipOnline") : QStringLiteral("chip"));
    }
    if (m_unattendedStatusText) {
        m_unattendedStatusText->setText(
            enabled
                ? tr("Unattended access is ON. Anyone with the saved password can connect without approval.")
                : tr("Unattended access is OFF. Every connection requires the one-time code and your approval."));
    }
    if (m_removeUnattendedBtn) {
        m_removeUnattendedBtn->setVisible(enabled);
    }
    if (m_homeUnattended) {
        m_homeUnattended->setText(
            enabled
                ? tr("Unattended access is ON — the saved password allows connections without approval.")
                : tr("Unattended access is OFF. Approval is required for every connection."));
    }
}

void MainWindow::setUnattendedStatus(const QString &text, bool error)
{
    if (!m_unattendedStatus) {
        return;
    }
    m_unattendedStatus->setObjectName(error ? QStringLiteral("statusError")
                                            : QStringLiteral("statusSuccess"));
    m_unattendedStatus->setText(text);
    m_unattendedStatus->style()->unpolish(m_unattendedStatus);
    m_unattendedStatus->style()->polish(m_unattendedStatus);
    m_unattendedStatus->show();
}

void MainWindow::setDiagnosticsStatus(const QString &text, bool error)
{
    if (!m_diagnosticsStatus) {
        return;
    }
    m_diagnosticsStatus->setObjectName(error ? QStringLiteral("statusError") : QStringLiteral("statusSuccess"));
    m_diagnosticsStatus->setText(text);
    m_diagnosticsStatus->setVisible(!text.isEmpty());
    m_diagnosticsStatus->style()->unpolish(m_diagnosticsStatus);
    m_diagnosticsStatus->style()->polish(m_diagnosticsStatus);
}

void MainWindow::exportLogs()
{
    const QString defaultName = QStringLiteral("drishti-remote-logs-%1.txt")
                                    .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    const QString destination = QFileDialog::getSaveFileName(
        this, tr("Export logs"), QDir(LinuxPaths::downloadsDir()).filePath(defaultName),
        tr("Log export (*.txt);;All files (*)"));
    if (destination.isEmpty()) {
        return;
    }
    QString error;
    if (!AppLog::exportReport(destination, &error)) {
        setDiagnosticsStatus(error.isEmpty() ? tr("Could not export the logs.") : error, true);
        return;
    }
    AppLog::info(QStringLiteral("app"), QStringLiteral("Diagnostic log export written"));
    setDiagnosticsStatus(tr("Logs exported to %1.").arg(QDir::toNativeSeparators(destination)), false);
}

void MainWindow::openLogsFolder()
{
    const QString logsDir = LinuxPaths::logsDir();
    if (!QDir().mkpath(logsDir)) {
        setDiagnosticsStatus(tr("Could not open the logs folder."), true);
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(logsDir))) {
        setDiagnosticsStatus(tr("Could not open the logs folder."), true);
        return;
    }
}

void MainWindow::setRelayStatus(const QString &text, bool error)
{
    if (!m_localRelayStatus) {
        return;
    }
    m_localRelayStatus->setObjectName(error ? QStringLiteral("statusError") : QStringLiteral("statusText"));
    m_localRelayStatus->setText(text);
    m_localRelayStatus->style()->unpolish(m_localRelayStatus);
    m_localRelayStatus->style()->polish(m_localRelayStatus);
}

void MainWindow::refreshLocalRelayUi()
{
    if (!m_localRelay || !m_localRelayStatus) {
        return;
    }
    const bool running = m_localRelay->isRunning();
    const bool starting = m_localRelay->isStarting();
    const bool stopping = m_localRelay->isStopping();
    const bool paused = m_localRelay->isPaused();
    const bool hasBinary = !m_localRelay->binaryPath().isEmpty();

    if (starting) {
        setRelayStatus(tr("Starting local relay..."), false);
    } else if (stopping) {
        setRelayStatus(tr("Stopping local relay..."), false);
    } else if (running) {
        setRelayStatus(paused ? tr("Running (paused) at %1").arg(m_localRelay->relayUrl())
                              : tr("Running at %1").arg(m_localRelay->relayUrl()),
                       false);
    } else if (!m_localRelay->lastError().isEmpty()) {
        setRelayStatus(m_localRelay->lastError(), true);
    } else if (!hasBinary) {
        setRelayStatus(tr("Stopped. Relay binary not found."), true);
    } else {
        setRelayStatus(tr("Stopped."), false);
    }

    if (m_localRelayStartBtn) {
        m_localRelayStartBtn->setEnabled(!running && !starting && !stopping && hasBinary);
    }
    if (m_localRelayStopBtn) {
        m_localRelayStopBtn->setEnabled((running || starting) && !stopping);
    }
    if (m_localRelayPauseBtn) {
        m_localRelayPauseBtn->setEnabled(running && !paused && !stopping);
    }
    if (m_localRelayResumeBtn) {
        m_localRelayResumeBtn->setEnabled(running && paused && !stopping);
    }
}

void MainWindow::openRelayLogsFolder()
{
    if (!m_localRelay) {
        return;
    }
    const QString stateDir = QFileInfo(m_localRelay->logFilePath()).absolutePath();
    if (!QDir().mkpath(stateDir)) {
        setRelayStatus(tr("Could not open the relay logs folder."), true);
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(stateDir))) {
        setRelayStatus(tr("Could not open the relay logs folder."), true);
    }
}

void MainWindow::refreshUpdateUi()
{
    if (!m_updater || !m_updateStatus) {
        return;
    }
    const UpdateService::Phase phase = m_updater->phase();
    const bool hasRelease = m_updater->hasUpdate();
    const bool busy = m_updater->isDownloadingOrInstalling();
    const bool staged = hasRelease && m_updater->isStagedReady();
    const bool skipped = hasRelease && m_updater->release().versionText() == m_settings.skippedUpdateVersion;

    const QString status = m_updater->statusText();
    if (!status.isEmpty()) {
        m_updateStatus->setObjectName(phase == UpdateService::Phase::Error ? QStringLiteral("statusError")
                                                                           : QStringLiteral("statusText"));
        m_updateStatus->setText(status);
        m_updateStatus->style()->unpolish(m_updateStatus);
        m_updateStatus->style()->polish(m_updateStatus);
        m_updateStatus->setVisible(true);
    } else {
        m_updateStatus->setVisible(false);
    }

    if (m_updateReleaseInfo) {
        if (hasRelease) {
            const UpdateRelease &release = m_updater->release();
            QString info = tr("Version %1 is available").arg(release.versionText());
            if (release.prerelease) {
                info += tr(" (pre-release)");
            }
            if (release.publishedAtUtc.isValid()) {
                info += QStringLiteral(" • ") + release.publishedAtUtc.toLocalTime().date().toString(Qt::ISODate);
            }
            if (skipped) {
                info += tr(" • skipped");
            }
            const QString notes = release.notes.trimmed();
            if (!notes.isEmpty()) {
                QString excerpt = notes.left(500);
                if (notes.size() > excerpt.size()) {
                    excerpt += QStringLiteral("...");
                }
                info += QLatin1Char('\n') + excerpt;
            }
            m_updateReleaseInfo->setText(info);
            m_updateReleaseInfo->setVisible(true);
        } else {
            m_updateReleaseInfo->setVisible(false);
        }
    }

    if (m_updateProgress) {
        const bool activeDownload = phase == UpdateService::Phase::Downloading;
        m_updateProgress->setVisible(activeDownload);
        if (activeDownload) {
            const int percent = m_updater->downloadPercent();
            if (m_updater->downloadTotal() > 0 && percent >= 0) {
                m_updateProgress->setRange(0, 100);
                m_updateProgress->setValue(percent);
            } else {
                m_updateProgress->setRange(0, 0);
            }
        }
    }

    if (m_checkUpdatesBtn) {
        m_checkUpdatesBtn->setEnabled(!busy);
        m_checkUpdatesBtn->setText(phase == UpdateService::Phase::Checking ? tr("Checking...")
                                                                           : tr("Check now"));
    }
    const bool appImage = m_updater->isAppImage();
    if (m_downloadUpdateBtn) {
        const bool canDownload = hasRelease && !staged && !skipped
            && (phase == UpdateService::Phase::UpdateAvailable
                || (phase == UpdateService::Phase::Error && !m_updater->release().tarballUrl.isEmpty()));
        m_downloadUpdateBtn->setVisible(!appImage && hasRelease && !staged
                                        && phase != UpdateService::Phase::ReadyToInstall
                                        && phase != UpdateService::Phase::Installing);
        m_downloadUpdateBtn->setEnabled(canDownload && !busy);
        m_downloadUpdateBtn->setText(phase == UpdateService::Phase::Downloading ? tr("Downloading...")
                                                                                : tr("Download update"));
    }
    if (m_installUpdateBtn) {
        if (appImage) {
            m_installUpdateBtn->setText(tr("Open release page"));
            m_installUpdateBtn->setVisible(hasRelease && phase != UpdateService::Phase::Installing);
            m_installUpdateBtn->setEnabled(hasRelease && !busy);
        } else {
            m_installUpdateBtn->setText(tr("Restart and install"));
            m_installUpdateBtn->setVisible(staged || phase == UpdateService::Phase::ReadyToInstall
                                            || phase == UpdateService::Phase::Installing);
            m_installUpdateBtn->setEnabled(staged && phase != UpdateService::Phase::Installing);
        }
    }
    if (m_skipUpdateBtn) {
        m_skipUpdateBtn->setVisible(hasRelease && !staged && phase != UpdateService::Phase::Installing);
        m_skipUpdateBtn->setEnabled(hasRelease && !skipped && !busy);
    }
}

void MainWindow::maybeAutoCheckUpdates()
{
    if (!m_updater || !m_settings.autoCheckUpdates) {
        return;
    }
    if (!UpdateService::shouldAutoCheck(m_settings.lastUpdateCheckUtc, m_settings.updateFrequency,
                                        m_settings.updateCustomDays, QDateTime::currentDateTimeUtc())) {
        return;
    }
    m_updater->checkForUpdates(m_settings.updateIncludePrereleases);
}

void MainWindow::onUpdateCheckFinished(bool updateAvailable)
{
    if (!m_updater) {
        return;
    }
    if (m_updater->phase() != UpdateService::Phase::Error) {
        m_settings.lastUpdateCheckUtc = QDateTime::currentDateTimeUtc();
        if (!m_store.save(m_settings)) {
            AppLog::warn(QStringLiteral("update"),
                         QStringLiteral("Could not persist the last update check time"));
        }
    }
    if (updateAvailable && m_updater->hasUpdate()) {
        const UpdateRelease &release = m_updater->release();
        const QString version = release.versionText();
        if (version == m_settings.skippedUpdateVersion) {
            statusBar()->showMessage(tr("Version %1 is available (skipped).").arg(version), 4000);
        } else {
            statusBar()->showMessage(tr("Drishti Remote %1 is available in Settings.").arg(version), 6000);
            if (m_settings.autoDownloadUpdates && !m_updater->isAppImage()) {
                m_updater->downloadUpdate();
            }
        }
    }
    refreshUpdateUi();
}

void MainWindow::updateSessionBanner(const QString &text, bool active)
{
    m_bannerText->setText(text);
    m_banner->setVisible(active);
    m_sessionActive->setVisible(active);
    m_sessionEmpty->setVisible(!active);
    if (active) {
        m_sessionStatus->setText(text);
    }
}

void MainWindow::onConnectClicked()
{
    if (m_controller) {
        finishConnection(tr("Disconnected."), QStringLiteral("completed"));
        return;
    }
    QString target = m_target->text().trimmed();
    QString host;
    int port = 0;
    if (m_directSelected
        && !EndpointParser::tryParseDirectAddress(target, AppSettings::kDefaultDirectPort, host, port)) {
        showInlineError(m_errorBox, tr("Enter a host address and an optional port."));
        m_errorFrame->show();
        return;
    }
    if (!m_directSelected) {
        target = AddressBook::normalizeDeviceIdInput(target);
        if (!AppSettings::isValidDeviceId(target)) {
            showInlineError(m_errorBox, tr("Enter a valid 9-digit device ID."));
            m_errorFrame->show();
            return;
        }
    }
    const QString secret = m_secret->text();
    if (secret.isEmpty()) {
        showInlineError(m_errorBox, tr("Enter the host's code or password."));
        m_errorFrame->show();
        return;
    }

    const QString mode = m_directSelected ? QStringLiteral("direct") : QStringLiteral("relay");
    const QString storedTarget = m_directSelected ? AddressBook::canonicalDirectTarget(host, port) : target;
    const QString relayUrl = m_directSelected ? m_settings.relayUrl : AddressBook::resolvedRelayUrl(m_settings, target);
    m_pendingMode = mode;
    m_pendingTarget = storedTarget;
    m_pendingRelayUrl = relayUrl;
    m_pendingAuth = m_usesPassword ? QStringLiteral("password") : QStringLiteral("code");
    m_sessionConnected = false;
    m_sessionHostName.clear();
    m_sessionAuth.clear();

    ControllerOptions options;
    options.controllerName = m_controllerName->text().trimmed().isEmpty()
        ? m_settings.effectiveControllerName()
        : m_controllerName->text().trimmed();
    options.proxyUrl = m_settings.proxyUrl;
    options.enableP2P = m_settings.enableP2P;
    options.clipboard = m_clipboard;
    m_controller = new ControllerService(options, this);
    connect(m_controller, &ControllerService::connected, this, [this](const ControllerSessionInfo &info) {
        if (m_viewer) {
            return;
        }
        m_sessionConnected = true;
        m_sessionStartedUtc = QDateTime::currentDateTimeUtc();
        m_sessionHostName = info.hostName;
        m_sessionAuth = info.authMode.isEmpty() ? m_pendingAuth : info.authMode;
        AddressBook::recordConnection(m_settings, m_pendingMode, m_pendingTarget, info.hostName,
                                      m_pendingRelayUrl);
        if (!m_store.save(m_settings)) {
            statusBar()->showMessage(tr("Saved devices could not be saved."), 4000);
        }
        refreshAddressBook();
        m_target->setText(m_pendingTarget);
        const QString hostName = info.hostName.isEmpty() ? tr("Remote host") : info.hostName;
        const QString status = info.viewOnly ? tr("Connected to %1 (view only).").arg(hostName)
                                             : tr("Connected to %1.").arg(hostName);
        m_progress->hide();
        m_status->setText(status);
        m_connectBtn->setText(tr("Disconnect"));
        m_viewer = new ViewerWindow(info, m_controller.data(), this);
        connect(m_viewer.data(), &ViewerWindow::finished, this, [this]() {
            finishConnection(tr("Disconnected."), QStringLiteral("completed"));
        });
        updateSessionBanner(status, true);
        m_viewer->show();
    });
    connect(m_controller, &ControllerService::failed, this, [this](const QString &code, const QString &message) {
        finishConnection(tr("Connection failed: %1").arg(message.isEmpty() ? code : message), QString());
    });
    connect(m_controller, &ControllerService::closed, this, [this](const QString &reason) {
        finishConnection(tr("Connection closed: %1").arg(reason),
                         SessionHistoryRules::outcomeForCloseReason(reason));
    });
    m_secret->clear();
    m_progress->show();
    m_connectBtn->setText(tr("Cancel"));
    m_status->setText(tr("Connecting. The host may need to approve the request."));
    m_sessionStatus->setText(m_status->text());
    m_sessionEmpty->hide();
    m_sessionActive->show();
    const bool viewOnly = m_viewOnlyToggle && m_viewOnlyToggle->isChecked();
    if (m_directSelected) {
        m_controller->connectDirect(host, port, secret, m_pendingAuth, viewOnly);
    } else {
        m_controller->connectRelay(m_pendingRelayUrl, target, secret, m_pendingAuth, viewOnly);
    }
}

void MainWindow::finishConnection(const QString &message, const QString &outcome)
{
    recordOutgoingHistory(outcome);
    if (m_controller) {
        auto *controller = m_controller.data();
        m_controller = nullptr;
        controller->disconnect(this);
        controller->disconnectFromHost();
        controller->deleteLater();
    }
    if (m_viewer) {
        m_viewer->disconnect(this);
        m_viewer->hide();
        m_viewer->deleteLater();
        m_viewer = nullptr;
    }
    m_progress->hide();
    m_status->setText(message);
    m_connectBtn->setText(tr("Connect"));
    updateSessionBanner(QString(), false);
}

} // namespace drishti
