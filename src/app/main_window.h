#pragma once

#include <QMainWindow>
#include <QStackedWidget>
#include <QListWidget>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include "core/storage/settings_store.h"

class QComboBox;

namespace drishti {

class ControllerService;
class ViewerWindow;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onNavChanged(int index);
    void onConnectClicked();

private:
    void setupUi();
    QWidget *createHomePage();
    QWidget *createConnectPage();
    QWidget *createSessionsPage();
    QWidget *createSettingsPage();
    QWidget *createAboutPage();
    void finishConnection(const QString &message);

    QListWidget *m_sidebar = nullptr;
    QStackedWidget *m_stack = nullptr;

    // Home page widgets
    QLabel *m_deviceIdLabel = nullptr;

    // Connect page widgets
    QLineEdit *m_targetIdEdit = nullptr;
    QLineEdit *m_passwordEdit = nullptr;
    QPushButton *m_connectBtn = nullptr;
    QComboBox *m_route = nullptr;
    QComboBox *m_auth = nullptr;
    QLabel *m_targetLabel = nullptr;
    QLabel *m_connectStatus = nullptr;
    QLabel *m_sessionStatus = nullptr;
    QPushButton *m_endSessionBtn = nullptr;
    ControllerService *m_controller = nullptr;
    ViewerWindow *m_viewer = nullptr;

    // Settings widgets
    QLineEdit *m_displayNameEdit = nullptr;
    QLineEdit *m_relayUrlEdit = nullptr;
    SettingsStore m_store;
    AppSettings m_settings;
};

} // namespace drishti
