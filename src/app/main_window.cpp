#include "main_window.h"

#include "core/net/endpoint_parser.h"
#include "core/services/controller_service.h"
#include "core/services/host_service.h"
#include "host_chat_dialog.h"
#include "platform/linux_session.h"
#include "platform/x11_screen_capture.h"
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

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_settings(m_store.load())
{
    Theme::apply(*qApp, m_settings.theme);
    setWindowTitle(QStringLiteral("Drishti Remote"));
    setWindowIcon(Icons::appIcon());
    resize(1200, 760);
    setMinimumSize(860, 500);
    setupUi();
}

MainWindow::~MainWindow()
{
    if (m_host) {
        m_host->stop();
    }
    if (m_controller) {
        m_controller->disconnect(this);
        m_controller->disconnectFromHost();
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
    addNav(Page::Settings, tr("Settings"), Icons::Name::Settings);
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
    connect(endButton, &QPushButton::clicked, this, [this]() { finishConnection(tr("Disconnected.")); });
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
    addPage(Page::Settings, createSettingsPage());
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
    m_hostStatus = caption(tr("Screen sharing is off. Turn it on to allow view-only requests."), sharing);
    if (!LinuxSession::isX11()) {
        m_acceptConnections->setEnabled(false);
        m_hostStatus->setText(tr("Hosting requires an X11 desktop. You can still connect to other computers."));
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
    codeLayout->addStretch();
    cardsLayout->addWidget(codeCard, 1);
    addRow(layout, cards);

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
    const auto selectMode = [this](bool direct) {
        m_directSelected = direct;
        m_relayMode->setChecked(!direct);
        m_directMode->setChecked(direct);
        m_targetLabel->setText(direct ? tr("ADDRESS") : tr("DEVICE ID"));
        m_target->setPlaceholderText(direct ? tr("host or host:port") : tr("9-digit device ID"));
    };
    connect(m_relayMode, &ModeCard::clicked, this, [selectMode]() { selectMode(false); });
    connect(m_directMode, &ModeCard::clicked, this, [selectMode]() { selectMode(true); });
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
        tr("Watch the remote screen without controlling the mouse or keyboard, syncing the clipboard, or transferring files."),
        viewOnlyRow));
    viewOnlyLayout->addLayout(viewOnlyText, 1);
    viewOnlyLayout->addWidget(chip(tr("Always on"), QStringLiteral("chipAccent"), viewOnlyRow),
                              0, Qt::AlignVCenter);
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
    connect(m_target, &QLineEdit::textChanged, this, connectAndClear);
    connect(m_secret, &QLineEdit::textChanged, this, connectAndClear);
    form->addStretch();

    addRow(layout, formCard);
    addRow(layout, infoBox(
              tr("Connections are end-to-end encrypted with SRP-6a and AES-256-GCM. A relay server only forwards encrypted packets — it never sees your screen, code, or password."),
              page));
    return wrapPage(page, 960);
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
    connect(endButton, &QPushButton::clicked, this, [this]() { finishConnection(tr("Disconnected.")); });
    activeRow->addWidget(endButton, 0, Qt::AlignVCenter);
    activeLayout->addLayout(activeRow);
    m_sessionActive = activeCard;
    m_sessionActive->hide();

    m_hostSessionsCard = card(page);
    auto *hostSessionsLayout = cardLayout(m_hostSessionsCard, 20, 12);
    hostSessionsLayout->addWidget(h2(tr("Active host sessions"), m_hostSessionsCard));
    hostSessionsLayout->addWidget(caption(
        tr("People currently viewing this PC. Chat is end-to-end encrypted and works in view-only sessions."),
        m_hostSessionsCard));
    m_hostSessionsList = new QVBoxLayout;
    m_hostSessionsList->setSpacing(8);
    hostSessionsLayout->addLayout(m_hostSessionsList);
    m_hostSessionsCard->hide();

    addRow(layout, emptyCard);
    addRow(layout, activeCard);
    addRow(layout, m_hostSessionsCard);
    return wrapPage(page, 1000);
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
    addRow(layout, deviceCard);

    auto *networkCard = card(page);
    auto *networkLayout = cardLayout(networkCard);
    networkLayout->addWidget(h2(tr("Hosting & network"), networkCard));
    m_relayUrl = lineEdit(networkCard, tr("ws:// or wss:// address of your relay"));
    m_relayUrl->setText(m_settings.relayUrl);
    networkLayout->addWidget(field(networkCard, tr("RELAY URL"), m_relayUrl,
                                   tr("Address of your self-hosted Drishti relay (ws:// or wss://).")));
    networkLayout->addWidget(caption(
        tr("The relay URL applies to outgoing connections immediately and to hosting the next time you turn sharing on."),
        networkCard));
    addRow(layout, networkCard);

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

void MainWindow::setHosting(bool enabled)
{
    if (!enabled) {
        if (m_host) {
            m_host->stop();
        }
        return;
    }

    if (!m_screen) {
        m_screen = new X11ScreenCapture(this);
    }
    if (!LinuxSession::isX11() || m_screen->displays().isEmpty()) {
        const QSignalBlocker blocker(m_acceptConnections);
        m_acceptConnections->setChecked(false);
        m_hostStatus->setText(tr("Could not open an X11 display for sharing."));
        return;
    }

    HostOptions options;
    options.deviceId = m_settings.deviceId;
    options.displayName = m_settings.effectiveDisplayName();
    options.relayUrl = m_settings.relayUrl;
    options.enableRelay = m_settings.enableRelay;
    options.enableDirectListener = m_settings.enableDirectListener;
    options.directPort = m_settings.directPort;
    options.enableLanDiscovery = false;
    options.enableP2P = false;
    options.forceViewOnly = true;
    options.version = QCoreApplication::applicationVersion();
    options.defaultMaxFps = 10;
    options.screen = m_screen;
    if (!m_host) {
        m_host = new HostService(options, this);
        connect(m_host, &HostService::statusChanged, this, &MainWindow::refreshHosting);
        connect(m_host, &HostService::consentRequested, this, &MainWindow::requestConsent);
        connect(m_host, &HostService::sessionUnreadChanged, this,
                [this](const QString &, int) { refreshHostSessions(); });
    } else {
        m_host->updateOptions(options);
    }
    m_host->start();
}

void MainWindow::refreshHosting()
{
    refreshHostSessions();
    const HostStatus status = m_host->status();
    m_securityCode->setText(status.running ? status.securityCode : QStringLiteral("----"));
    m_copyCode->setEnabled(status.running);
    if (!status.running) {
        m_hostStatus->setText(tr("Screen sharing is off. Turn it on to allow view-only requests."));
        m_sharingSummary->setText(tr("Screen sharing off"));
        return;
    }

    QStringList details;
    if (status.directListening) {
        const auto endpoints = EndpointParser::formatDirectEndpoints(EndpointParser::localIPv4Addresses(),
                                                                    status.directPort);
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
    if (details.isEmpty()) {
        details.append(tr("No connection route available"));
    }
    details.append(tr("%n active viewer(s)", nullptr, status.sessions.size()));
    m_hostStatus->setText(details.join(QStringLiteral(". ")));
    m_sharingSummary->setText(status.sessions.isEmpty() ? tr("Accepting view-only requests")
                                                        : tr("Screen sharing active"));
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
        if (session.viewOnly) {
            rowLayout->addWidget(chip(tr("VIEW ONLY"), QStringLiteral("chipAccent"), row), 0,
                                 Qt::AlignVCenter);
        }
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

void MainWindow::requestConsent(ConsentPrompt *prompt)
{
    auto *dialog = new QMessageBox(QMessageBox::Question, tr("Incoming connection"), QString(),
                                   QMessageBox::Yes | QMessageBox::No, this);
    dialog->setTextFormat(Qt::PlainText);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setText(tr("%1 wants to view your screen.").arg(prompt->controllerName()));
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
        dialog->setInformativeText(tr("View only. The request expires in %n second(s).", nullptr, (ms + 999) / 1000));
    };
    connect(timer, &QTimer::timeout, dialog, refresh);
    refresh();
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
    m_controllerName->setText(m_settings.effectiveControllerName());
}

void MainWindow::saveSettings()
{
    QUrl relay;
    if (!EndpointParser::tryNormalizeRelayUrl(m_relayUrl->text(), relay) || !relay.userInfo().isEmpty()) {
        m_settingsStatus->setObjectName(QStringLiteral("statusError"));
        m_settingsStatus->setText(tr("Enter a valid relay server URL."));
        m_settingsStatus->style()->unpolish(m_settingsStatus);
        m_settingsStatus->style()->polish(m_settingsStatus);
        return;
    }
    AppSettings updated = m_settings;
    updated.displayName = m_displayName->text().trimmed();
    updated.controllerName = m_controllerNameSetting->text().trimmed();
    updated.relayUrl = relay.toString();
    updated.theme = m_theme->currentData().toString();
    if (!m_store.save(updated)) {
        m_settingsStatus->setObjectName(QStringLiteral("statusError"));
        m_settingsStatus->setText(tr("Settings were not saved. Check that your settings directory is writable."));
        m_settingsStatus->style()->unpolish(m_settingsStatus);
        m_settingsStatus->style()->polish(m_settingsStatus);
        return;
    }
    m_settings = updated;
    Theme::apply(*qApp, m_settings.theme);
    refreshSettingsPage();
    m_settingsStatus->setObjectName(QStringLiteral("statusSuccess"));
    m_settingsStatus->setText(tr("Settings saved."));
    m_settingsStatus->style()->unpolish(m_settingsStatus);
    m_settingsStatus->style()->polish(m_settingsStatus);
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
        finishConnection(tr("Disconnected."));
        return;
    }
    const QString target = m_target->text().trimmed();
    QString host;
    int port = 0;
    if (m_directSelected && !EndpointParser::tryParseDirectAddress(target, AppSettings::kDefaultDirectPort, host, port)) {
        showInlineError(m_errorBox, tr("Enter a host address and an optional port."));
        m_errorFrame->show();
        return;
    }
    if (!m_directSelected && !AppSettings::isValidDeviceId(target)) {
        showInlineError(m_errorBox, tr("Enter a valid 9-digit device ID."));
        m_errorFrame->show();
        return;
    }
    const QString secret = m_secret->text();
    if (secret.isEmpty()) {
        showInlineError(m_errorBox, tr("Enter the host's code or password."));
        m_errorFrame->show();
        return;
    }

    ControllerOptions options;
    options.controllerName = m_controllerName->text().trimmed().isEmpty()
        ? m_settings.effectiveControllerName()
        : m_controllerName->text().trimmed();
    options.enableP2P = false;
    m_controller = new ControllerService(options, this);
    connect(m_controller, &ControllerService::connected, this, [this](const ControllerSessionInfo &info) {
        if (m_viewer) {
            return;
        }
        const QString hostName = info.hostName.isEmpty() ? tr("Remote host") : info.hostName;
        const QString status = tr("Connected to %1 (view only).").arg(hostName);
        m_progress->hide();
        m_status->setText(status);
        m_connectBtn->setText(tr("Disconnect"));
        m_viewer = new ViewerWindow(info, m_controller.data(), this);
        connect(m_viewer.data(), &ViewerWindow::finished, this, [this]() { finishConnection(tr("Disconnected.")); });
        updateSessionBanner(status, true);
        m_viewer->show();
    });
    connect(m_controller, &ControllerService::failed, this, [this](const QString &code, const QString &message) {
        finishConnection(tr("Connection failed: %1").arg(message.isEmpty() ? code : message));
    });
    connect(m_controller, &ControllerService::closed, this, [this](const QString &reason) {
        finishConnection(tr("Connection closed: %1").arg(reason));
    });
    m_secret->clear();
    m_progress->show();
    m_connectBtn->setText(tr("Cancel"));
    m_status->setText(tr("Connecting. The host may need to approve the request."));
    m_sessionStatus->setText(m_status->text());
    m_sessionEmpty->hide();
    m_sessionActive->show();
    const QString auth = m_usesPassword ? QStringLiteral("password") : QStringLiteral("code");
    if (m_directSelected) {
        m_controller->connectDirect(host, port, secret, auth, true);
    } else {
        m_controller->connectRelay(m_settings.relayUrl, target, secret, auth, true);
    }
}

void MainWindow::finishConnection(const QString &message)
{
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
