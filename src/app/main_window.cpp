#include "main_window.h"
#include "viewer_window.h"
#include "core/net/endpoint_parser.h"
#include "core/services/controller_service.h"

#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QMessageBox>
#include <QClipboard>
#include <QComboBox>
#include <QGuiApplication>
#include <QScrollArea>

namespace drishti {

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), m_settings(m_store.load())
{
    setupUi();
}

MainWindow::~MainWindow()
{
    if (m_controller) {
        m_controller->disconnect(this);
        m_controller->disconnectFromHost();
    }
}

void MainWindow::setupUi()
{
    setWindowTitle(QStringLiteral("Drishti Remote"));
    resize(960, 640);

    QWidget *central = new QWidget(this);
    QHBoxLayout *mainLayout = new QHBoxLayout(central);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    // Sidebar
    m_sidebar = new QListWidget(this);
    m_sidebar->setFixedWidth(220);
    m_sidebar->addItem(QStringLiteral("  Home"));
    m_sidebar->addItem(QStringLiteral("  Connect"));
    m_sidebar->addItem(QStringLiteral("  Sessions"));
    m_sidebar->addItem(QStringLiteral("  Settings"));
    m_sidebar->addItem(QStringLiteral("  About"));
    m_sidebar->setCurrentRow(0);
    connect(m_sidebar, &QListWidget::currentRowChanged, this, &MainWindow::onNavChanged);

    mainLayout->addWidget(m_sidebar);

    // Stacked pages
    m_stack = new QStackedWidget(this);
    for (QWidget *page : {createHomePage(), createConnectPage(), createSessionsPage(),
                          createSettingsPage(), createAboutPage()}) {
        auto *scroll = new QScrollArea(m_stack);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setWidget(page);
        m_stack->addWidget(scroll);
    }

    mainLayout->addWidget(m_stack);
    setCentralWidget(central);
}

void MainWindow::onNavChanged(int index)
{
    m_stack->setCurrentIndex(index);
}

QWidget *MainWindow::createHomePage()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(36, 36, 36, 36);
    layout->setSpacing(20);

    QLabel *title = new QLabel(QStringLiteral("Welcome to Drishti Remote"), page);
    title->setObjectName(QStringLiteral("title"));
    layout->addWidget(title);

    auto *subtitle = new QLabel(tr("Connect to a host to view its screen. Hosting from this Linux app is not available yet."),
                               page);
    subtitle->setObjectName(QStringLiteral("subtitle"));
    subtitle->setWordWrap(true);
    layout->addWidget(subtitle);

    // Device ID Card
    QFrame *card = new QFrame(page);
    card->setObjectName(QStringLiteral("card"));
    QVBoxLayout *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(24, 24, 24, 24);

    QLabel *cardTitle = new QLabel(tr("Local device ID (hosting unavailable)"), card);
    cardTitle->setObjectName(QStringLiteral("subtitle"));
    cardLayout->addWidget(cardTitle);

    m_deviceIdLabel = new QLabel(m_settings.deviceId, card);
    m_deviceIdLabel->setObjectName(QStringLiteral("deviceId"));
    cardLayout->addWidget(m_deviceIdLabel);

    QHBoxLayout *btnLayout = new QHBoxLayout();
    QPushButton *copyBtn = new QPushButton(QStringLiteral("Copy ID"), card);
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        QGuiApplication::clipboard()->setText(m_deviceIdLabel->text());
        QMessageBox::information(this, QStringLiteral("Copied"), QStringLiteral("Device ID copied to clipboard."));
    });
    btnLayout->addWidget(copyBtn);

    btnLayout->addStretch();
    cardLayout->addLayout(btnLayout);

    layout->addWidget(card);

    layout->addStretch();
    return page;
}

QWidget *MainWindow::createConnectPage()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(36, 36, 36, 36);
    layout->setSpacing(20);

    QLabel *title = new QLabel(QStringLiteral("Connect to Remote Computer"), page);
    title->setObjectName(QStringLiteral("title"));
    layout->addWidget(title);

    QLabel *desc = new QLabel(tr("View the host's screen over a direct connection or through a shared relay."), page);
    desc->setObjectName(QStringLiteral("subtitle"));
    desc->setWordWrap(true);
    layout->addWidget(desc);

    QFrame *card = new QFrame(page);
    card->setObjectName(QStringLiteral("card"));
    QVBoxLayout *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(24, 24, 24, 24);
    cardLayout->setSpacing(14);

    m_route = new QComboBox(card);
    m_route->addItems({tr("Direct address"), tr("Device ID through relay")});
    cardLayout->addWidget(m_route);
    m_targetLabel = new QLabel(tr("Host address"), card);
    cardLayout->addWidget(m_targetLabel);
    m_targetIdEdit = new QLineEdit(card);
    m_targetIdEdit->setPlaceholderText(tr("Host or host:port"));
    m_targetLabel->setBuddy(m_targetIdEdit);
    cardLayout->addWidget(m_targetIdEdit);
    connect(m_route, &QComboBox::currentIndexChanged, this, [this](int index) {
        const bool direct = index == 0;
        m_targetLabel->setText(direct ? tr("Host address") : tr("Remote device ID"));
        m_targetIdEdit->setPlaceholderText(direct ? tr("Host or host:port") : tr("9-digit device ID"));
        m_targetIdEdit->clear();
    });

    m_auth = new QComboBox(card);
    m_auth->addItem(tr("One-time code"), QStringLiteral("code"));
    m_auth->addItem(tr("Unattended password"), QStringLiteral("password"));
    cardLayout->addWidget(m_auth);
    m_passwordEdit = new QLineEdit(card);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_passwordEdit->setPlaceholderText(QStringLiteral("Enter host access code"));
    cardLayout->addWidget(m_passwordEdit);

    m_connectBtn = new QPushButton(QStringLiteral("Connect"), card);
    connect(m_connectBtn, &QPushButton::clicked, this, &MainWindow::onConnectClicked);
    cardLayout->addWidget(m_connectBtn);
    connect(m_passwordEdit, &QLineEdit::returnPressed, m_connectBtn, &QPushButton::click);
    m_connectStatus = new QLabel(card);
    m_connectStatus->setTextFormat(Qt::PlainText);
    m_connectStatus->setWordWrap(true);
    cardLayout->addWidget(m_connectStatus);

    layout->addWidget(card);
    layout->addStretch();
    return page;
}

QWidget *MainWindow::createSessionsPage()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(36, 36, 36, 36);
    layout->setSpacing(20);

    QLabel *title = new QLabel(QStringLiteral("Active Sessions"), page);
    title->setObjectName(QStringLiteral("title"));
    layout->addWidget(title);

    QLabel *subtitle = new QLabel(tr("Your current outgoing session."), page);
    subtitle->setObjectName(QStringLiteral("subtitle"));
    layout->addWidget(subtitle);

    m_sessionStatus = new QLabel(tr("No active session."), page);
    m_sessionStatus->setTextFormat(Qt::PlainText);
    m_sessionStatus->setWordWrap(true);
    layout->addWidget(m_sessionStatus);
    m_endSessionBtn = new QPushButton(tr("End session"), page);
    m_endSessionBtn->setEnabled(false);
    connect(m_endSessionBtn, &QPushButton::clicked, this, [this] {
        finishConnection(tr("Disconnected."));
    });
    layout->addWidget(m_endSessionBtn);

    layout->addStretch();
    return page;
}

QWidget *MainWindow::createSettingsPage()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(36, 36, 36, 36);
    layout->setSpacing(16);

    QLabel *title = new QLabel(QStringLiteral("Settings"), page);
    title->setObjectName(QStringLiteral("title"));
    layout->addWidget(title);

    layout->addWidget(new QLabel(QStringLiteral("Display Name"), page));
    m_displayNameEdit = new QLineEdit(m_settings.displayName, page);
    layout->addWidget(m_displayNameEdit);

    layout->addWidget(new QLabel(QStringLiteral("Relay Server URL"), page));
    m_relayUrlEdit = new QLineEdit(m_settings.relayUrl, page);
    layout->addWidget(m_relayUrlEdit);

    QPushButton *saveBtn = new QPushButton(QStringLiteral("Save Settings"), page);
    connect(saveBtn, &QPushButton::clicked, this, [this]() {
        QUrl relay;
        if (!EndpointParser::tryNormalizeRelayUrl(m_relayUrlEdit->text(), relay) || !relay.userInfo().isEmpty()) {
            QMessageBox::warning(this, tr("Invalid relay address"), tr("Enter a valid relay server URL."));
            return;
        }
        AppSettings updated = m_settings;
        updated.displayName = m_displayNameEdit->text().trimmed();
        updated.relayUrl = relay.toString();
        if (!m_store.save(updated)) {
            QMessageBox::warning(this, tr("Settings not saved"), tr("Check that your settings directory is writable."));
            return;
        }
        m_settings = updated;
        m_relayUrlEdit->setText(m_settings.relayUrl);
        QMessageBox::information(this, QStringLiteral("Saved"), QStringLiteral("Settings saved successfully."));
    });
    layout->addWidget(saveBtn);

    layout->addStretch();
    return page;
}

QWidget *MainWindow::createAboutPage()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(36, 36, 36, 36);
    layout->setSpacing(16);

    QLabel *title = new QLabel(QStringLiteral("About Drishti Remote"), page);
    title->setObjectName(QStringLiteral("title"));
    layout->addWidget(title);

    QLabel *info = new QLabel(
        QStringLiteral("Drishti Remote (Linux Edition)\n"
                       "Version: %1\n\n"
                       "View-only controller using the Drishti Remote protocol.\n\n"
                       "License: GNU Affero General Public License v3.0 (AGPL-3.0-or-later)")
            .arg(QCoreApplication::applicationVersion()),
        page);
    info->setWordWrap(true);
    layout->addWidget(info);

    layout->addStretch();
    return page;
}

void MainWindow::onConnectClicked()
{
    if (m_controller) {
        finishConnection(tr("Disconnected."));
        return;
    }

    const bool direct = m_route->currentIndex() == 0;
    const QString target = m_targetIdEdit->text().trimmed();
    QString host;
    int port = 0;
    if (direct && !EndpointParser::tryParseDirectAddress(target, AppSettings::kDefaultDirectPort, host, port)) {
        m_connectStatus->setText(tr("Enter a host address and an optional port."));
        return;
    }
    if (!direct && !AppSettings::isValidDeviceId(target)) {
        m_connectStatus->setText(tr("Enter a valid 9-digit device ID."));
        return;
    }
    const QString secret = m_passwordEdit->text();
    if (secret.isEmpty()) {
        m_connectStatus->setText(tr("Enter the host's code or password."));
        return;
    }

    ControllerOptions options;
    options.controllerName = m_settings.effectiveControllerName();
    options.enableP2P = false;
    m_controller = new ControllerService(options, this);
    connect(m_controller, &ControllerService::connected, this, [this](const ControllerSessionInfo &info) {
        if (m_viewer) {
            return;
        }
        const QString hostName = info.hostName.isEmpty() ? tr("Remote host") : info.hostName;
        const QString status = tr("Connected to %1 (view only).").arg(hostName);
        m_connectStatus->setText(status);
        m_sessionStatus->setText(status);
        m_connectBtn->setText(tr("Disconnect"));
        m_viewer = new ViewerWindow(hostName, this);
        connect(m_controller, &ControllerService::videoFrameReceived, m_viewer, &ViewerWindow::showFrame);
        connect(m_viewer, &QDialog::finished, this, [this] { finishConnection(tr("Disconnected.")); });
        m_viewer->show();
    });
    connect(m_controller, &ControllerService::failed, this, [this](const QString &code, const QString &message) {
        finishConnection(tr("Connection failed: %1").arg(message.isEmpty() ? code : message));
    });
    connect(m_controller, &ControllerService::closed, this, [this](const QString &reason) {
        finishConnection(tr("Connection closed: %1").arg(reason));
    });
    m_passwordEdit->clear();
    m_endSessionBtn->setEnabled(true);
    m_connectBtn->setText(tr("Cancel"));
    m_connectStatus->setText(tr("Connecting. The host may need to approve the request."));
    m_sessionStatus->setText(tr("Connection pending."));
    const QString auth = m_auth->currentData().toString();
    if (direct) {
        m_controller->connectDirect(host, port, secret, auth, true);
    } else {
        m_controller->connectRelay(m_settings.relayUrl, target, secret, auth, true);
    }
}

void MainWindow::finishConnection(const QString &message)
{
    if (m_controller) {
        auto *controller = m_controller;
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
    m_connectStatus->setText(message);
    m_sessionStatus->setText(tr("No active session."));
    m_endSessionBtn->setEnabled(false);
    m_connectBtn->setText(tr("Connect"));
}

} // namespace drishti
