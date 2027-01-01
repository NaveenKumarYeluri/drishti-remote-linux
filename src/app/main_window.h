#pragma once

#include "core/services/host_options.h"
#include "core/storage/settings_store.h"
#include "styles/icons.h"
#include "styles/nav_button.h"

#include <QDateTime>
#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QPushButton>

class QComboBox;
class QCheckBox;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QSpinBox;
class QStackedWidget;
class QVBoxLayout;

namespace drishti {

class ControllerService;
class ConsentPrompt;
class HostChatDialog;
class HostService;
class LinuxClipboard;
class ViewerWindow;
class X11InputSink;
class X11ScreenCapture;

/// Desktop shell mirroring the Windows edition's MainWindow: brand sidebar with navigation,
/// a "THIS PC" summary card, an active-session banner, and the stacked pages.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onConnectClicked();

private:
    enum class Page { Home, Connect, Sessions, Recordings, Settings, About };

    void setupUi();
    QWidget *createSidebar();
    QWidget *createContent();
    void addPage(Page page, QWidget *content);
    void navigateTo(Page page);

    QWidget *createHomePage();
    QWidget *createConnectPage();
    QWidget *createSessionsPage();
    QWidget *createRecordingsPage();
    QWidget *createSettingsPage();
    QWidget *createAboutPage();
    QWidget *wrapPage(QWidget *inner, int maxWidth) const;

    void refreshRecordings();
    void openRecording(const QString &path);
    void confirmDeleteRecording(const QString &path);
    bool deleteRecordingFile(const QString &path);
    void openRecordingsFolder();
    void onRecordingListLimitChanged(int value);
    void setRecordingsStatus(const QString &text, bool error);
    void refreshSettingsPage();
    void saveSettings();
    void updateSessionBanner(const QString &text, bool active);
    void setHosting(bool enabled);
    void refreshHosting();
    void refreshHostSessions();
    void openHostChat(const ActiveHostSession &session);
    void requestConsent(ConsentPrompt *prompt);
    void refreshAddressBook();
    void updateRelayHint();
    void refreshHistory();
    void clearHistory();
    void recordHistory(SessionHistoryEntry entry);
    void recordOutgoingHistory(const QString &outcome);
    void finishConnection(const QString &message, const QString &outcome);

    SettingsStore m_store;
    AppSettings m_settings;

    QHash<Page, NavButton *> m_navButtons;
    QStackedWidget *m_stack = nullptr;
    QLabel *m_bannerText = nullptr;
    QFrame *m_banner = nullptr;

    // Home
    QLabel *m_deviceId = nullptr;
    QLabel *m_securityCode = nullptr;
    QLabel *m_sharingSummary = nullptr;
    QLabel *m_hostStatus = nullptr;
    QCheckBox *m_acceptConnections = nullptr;
    QPushButton *m_copyCode = nullptr;
    HostService *m_host = nullptr;
    LinuxClipboard *m_clipboard = nullptr;
    X11ScreenCapture *m_screen = nullptr;
    X11InputSink *m_input = nullptr;
    bool m_hostControlAvailable = false;

    // Connect
    bool m_usesPassword = false;
    QLineEdit *m_target = nullptr;
    QLineEdit *m_secret = nullptr;
    QLineEdit *m_controllerName = nullptr;
    QLabel *m_targetLabel = nullptr;
    QLabel *m_relayHint = nullptr;
    QLabel *m_authHint = nullptr;
    QLabel *m_errorBox = nullptr;
    QFrame *m_errorFrame = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_connectBtn = nullptr;
    ModeCard *m_relayMode = nullptr;
    ModeCard *m_directMode = nullptr;
    bool m_directSelected = false;
    QPushButton *m_viewOnlyToggle = nullptr;
    QFrame *m_addressBookCard = nullptr;
    QLineEdit *m_savedSearch = nullptr;
    QGridLayout *m_groupFilters = nullptr;
    QVBoxLayout *m_savedList = nullptr;
    QLabel *m_savedEmpty = nullptr;
    QString m_groupFilter;
    QString m_pendingMode;
    QString m_pendingTarget;
    QString m_pendingRelayUrl;
    QString m_pendingAuth;
    QString m_sessionHostName;
    QString m_sessionAuth;
    QDateTime m_sessionStartedUtc;
    bool m_sessionConnected = false;

    // Sessions
    QFrame *m_sessionEmpty = nullptr;
    QLabel *m_sessionStatus = nullptr;
    QWidget *m_sessionActive = nullptr;
    QFrame *m_hostSessionsCard = nullptr;
    QVBoxLayout *m_hostSessionsList = nullptr;
    QHash<QString, QPointer<HostChatDialog>> m_hostChats;
    QHash<QString, ActiveHostSession> m_hostSessionDetails;
    QFrame *m_historyCard = nullptr;
    QVBoxLayout *m_historyList = nullptr;
    QPushButton *m_clearHistory = nullptr;
    QLabel *m_historyEmpty = nullptr;

    // Recordings
    QString m_recordingsDirectory;
    QSpinBox *m_recordingListLimit = nullptr;
    QLabel *m_recordingsSummary = nullptr;
    QLabel *m_recordingsEmpty = nullptr;
    QLabel *m_recordingsStatus = nullptr;
    QVBoxLayout *m_recordingsList = nullptr;

    // Settings
    QLineEdit *m_displayName = nullptr;
    QLineEdit *m_controllerNameSetting = nullptr;
    QLineEdit *m_relayUrl = nullptr;
    QComboBox *m_theme = nullptr;
    QCheckBox *m_shareAudio = nullptr;
    QLabel *m_settingsStatus = nullptr;

    QPointer<ControllerService> m_controller;
    QPointer<ViewerWindow> m_viewer;
};

} // namespace drishti
