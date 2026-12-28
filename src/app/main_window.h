#pragma once

#include <QMainWindow>
#include <QStackedWidget>
#include <QListWidget>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

namespace drishti {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override = default;

private slots:
    void onNavChanged(int index);
    void onRefreshId();
    void onConnectClicked();

private:
    void setupUi();
    QWidget *createHomePage();
    QWidget *createConnectPage();
    QWidget *createSessionsPage();
    QWidget *createSettingsPage();
    QWidget *createAboutPage();

    QListWidget *m_sidebar = nullptr;
    QStackedWidget *m_stack = nullptr;

    // Home page widgets
    QLabel *m_deviceIdLabel = nullptr;
    QLabel *m_statusLabel = nullptr;

    // Connect page widgets
    QLineEdit *m_targetIdEdit = nullptr;
    QLineEdit *m_passwordEdit = nullptr;
    QPushButton *m_connectBtn = nullptr;

    // Settings widgets
    QLineEdit *m_displayNameEdit = nullptr;
    QLineEdit *m_relayUrlEdit = nullptr;
};

} // namespace drishti
