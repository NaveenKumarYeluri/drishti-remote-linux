#include "main_window.h"
#include "core/storage/settings_store.h"
#include "core/services/host_options.h"
#include "platform/linux_paths.h"
#include "platform/xdg_autostart.h"

#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QClipboard>
#include <QGuiApplication>
#include <QRandomGenerator>

namespace drishti {

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setupUi();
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
    m_stack->addWidget(createHomePage());
    m_stack->addWidget(createConnectPage());
    m_stack->addWidget(createSessionsPage());
    m_stack->addWidget(createSettingsPage());
    m_stack->addWidget(createAboutPage());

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

    QLabel *subtitle = new QLabel(QStringLiteral("Secure, high-performance remote desktop for Linux and Windows."), page);
    subtitle->setObjectName(QStringLiteral("subtitle"));
    layout->addWidget(subtitle);

    // Device ID Card
    QFrame *card = new QFrame(page);
    card->setObjectName(QStringLiteral("card"));
    QVBoxLayout *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(24, 24, 24, 24);

    QLabel *cardTitle = new QLabel(QStringLiteral("Your Device ID"), card);
    cardTitle->setStyleSheet(QStringLiteral("color: #9ca3af; font-weight: bold;"));
    cardLayout->addWidget(cardTitle);

    // Generate random 9-digit ID if not set
    quint32 randomId = QRandomGenerator::global()->bounded(100000000U, 999999999U);
    m_deviceIdLabel = new QLabel(QString::number(randomId), card);
    m_deviceIdLabel->setStyleSheet(QStringLiteral("font-size: 38px; font-weight: bold; color: #60a5fa; letter-spacing: 2px;"));
    cardLayout->addWidget(m_deviceIdLabel);

    QHBoxLayout *btnLayout = new QHBoxLayout();
    QPushButton *copyBtn = new QPushButton(QStringLiteral("Copy ID"), card);
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        QGuiApplication::clipboard()->setText(m_deviceIdLabel->text());
        QMessageBox::information(this, QStringLiteral("Copied"), QStringLiteral("Device ID copied to clipboard."));
    });
    btnLayout->addWidget(copyBtn);

    QPushButton *refreshBtn = new QPushButton(QStringLiteral("New ID"), card);
    refreshBtn->setObjectName(QStringLiteral("secondaryBtn"));
    connect(refreshBtn, &QPushButton::clicked, this, &MainWindow::onRefreshId);
    btnLayout->addWidget(refreshBtn);
    btnLayout->addStretch();
    cardLayout->addLayout(btnLayout);

    layout->addWidget(card);

    m_statusLabel = new QLabel(QStringLiteral("Status: Ready for incoming connections (Direct & Relay active)"), page);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #34d399; font-weight: 500;"));
    layout->addWidget(m_statusLabel);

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

    QLabel *desc = new QLabel(QStringLiteral("Enter the 9-digit device ID and one-time code or password of the remote host."), page);
    desc->setObjectName(QStringLiteral("subtitle"));
    layout->addWidget(desc);

    QFrame *card = new QFrame(page);
    card->setObjectName(QStringLiteral("card"));
    QVBoxLayout *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(24, 24, 24, 24);
    cardLayout->setSpacing(14);

    cardLayout->addWidget(new QLabel(QStringLiteral("Remote Device ID"), card));
    m_targetIdEdit = new QLineEdit(card);
    m_targetIdEdit->setPlaceholderText(QStringLiteral("e.g. 482910382"));
    cardLayout->addWidget(m_targetIdEdit);

    cardLayout->addWidget(new QLabel(QStringLiteral("One-Time Code / Password"), card));
    m_passwordEdit = new QLineEdit(card);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_passwordEdit->setPlaceholderText(QStringLiteral("Enter host access code"));
    cardLayout->addWidget(m_passwordEdit);

    m_connectBtn = new QPushButton(QStringLiteral("Connect"), card);
    connect(m_connectBtn, &QPushButton::clicked, this, &MainWindow::onConnectClicked);
    cardLayout->addWidget(m_connectBtn);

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

    QLabel *subtitle = new QLabel(QStringLiteral("Active incoming and outgoing remote desktop sessions."), page);
    subtitle->setObjectName(QStringLiteral("subtitle"));
    layout->addWidget(subtitle);

    QListWidget *list = new QListWidget(page);
    list->addItem(QStringLiteral("No active sessions. Connect to a remote host to begin."));
    layout->addWidget(list);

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

    SettingsStore store;
    AppSettings settings = store.load();

    layout->addWidget(new QLabel(QStringLiteral("Display Name"), page));
    m_displayNameEdit = new QLineEdit(settings.displayName, page);
    layout->addWidget(m_displayNameEdit);

    layout->addWidget(new QLabel(QStringLiteral("Relay Server URL"), page));
    m_relayUrlEdit = new QLineEdit(settings.relayUrl, page);
    layout->addWidget(m_relayUrlEdit);

    QPushButton *saveBtn = new QPushButton(QStringLiteral("Save Settings"), page);
    connect(saveBtn, &QPushButton::clicked, this, [this]() {
        SettingsStore store;
        AppSettings s = store.load();
        s.displayName = m_displayNameEdit->text();
        s.relayUrl = m_relayUrlEdit->text();
        store.save(s);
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
                       "Version: 0.1.0\n\n"
                       "A secure, open-source remote desktop application.\n"
                       "Wire-compatible with Drishti Remote (Windows).\n\n"
                       "License: GNU Affero General Public License v3.0 (AGPL-3.0-or-later)"),
        page);
    info->setWordWrap(true);
    layout->addWidget(info);

    layout->addStretch();
    return page;
}

void MainWindow::onRefreshId()
{
    quint32 randomId = QRandomGenerator::global()->bounded(100000000U, 999999999U);
    if (m_deviceIdLabel) {
        m_deviceIdLabel->setText(QString::number(randomId));
    }
}

void MainWindow::onConnectClicked()
{
    const QString targetId = m_targetIdEdit->text().trimmed();
    if (targetId.length() != 9) {
        QMessageBox::warning(this, QStringLiteral("Invalid ID"), QStringLiteral("Device ID must be exactly 9 digits."));
        return;
    }
    QMessageBox::information(this, QStringLiteral("Connecting"), QStringLiteral("Initiating connection to device %1...").arg(targetId));
}

} // namespace drishti
