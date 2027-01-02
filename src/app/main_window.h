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
#include <QStringList>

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

class Chip;
class ControllerService;
class ConsentPrompt;
class HostChatDialog;
class HostFileOfferPrompt;
class HostService;
class LinuxClipboard;
class LocalRelayManager;
class PortalScreenCapture;
class UinputInputSink;
class UpdateService;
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
    enum class Page { Home, Connect, Sessions, Recordings, Settings, Unattended, About };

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
    QWidget *createUnattendedPage();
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
    void setSettingsStatus(const QString &text, bool error);
    void enableUnattendedAccess();
    void disableUnattendedAccess();
    void refreshUnattendedUi();
    void setUnattendedStatus(const QString &text, bool error);
    void setDiagnosticsStatus(const QString &text, bool error);
    void exportLogs();
    void openLogsFolder();
    void refreshLocalRelayUi();
    void setRelayStatus(const QString &text, bool error);
    void openRelayLogsFolder();
    void refreshUpdateUi();
    void maybeAutoCheckUpdates();
    void onUpdateCheckFinished(bool updateAvailable);
    void updateSessionBanner(const QString &text, bool active);
    void setHosting(bool enabled);
    void configureAndStartHost(IScreenCapture *screen, IInputSink *input, bool controlAvailable);
    void onPortalCaptureStarted();
    void onPortalCaptureFailed(const QString &message);
    void showHostingError(const QString &message);
    void refreshHosting();
    void refreshNearbyDevices(const QList<DiscoveredDevice> &devices);
    void refreshHostSessions();
    void selectConnectMode(bool direct);
    void prefillDirectTarget(const QString &address);
    void openHostChat(const ActiveHostSession &session);
    void sendHostFiles(const QString &sessionId, const QString &controllerName, const QStringList &paths);
    void startNextHostFile();
    void finishHostFileSend();
    void abortHostFileSendForSession();
    void onHostFileSendProgress(const QString &sessionId, qint64 bytes, qint64 total);
    void onHostFileSendFinished(const QString &sessionId, const QString &name, bool ok,
                                const QString &message);
    void togglePauseHostFileSend();
    void cancelHostFileSend();
    void retryHostFileSend();
    void dismissHostFileSend();
    void refreshHostFileSendUi();
    void requestConsent(ConsentPrompt *prompt);
    void requestFileOffer(HostFileOfferPrompt *prompt);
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
    QLabel *m_homeUnattended = nullptr;
    QCheckBox *m_acceptConnections = nullptr;
    QPushButton *m_copyCode = nullptr;
    QLabel *m_nearbyEmpty = nullptr;
    QVBoxLayout *m_nearbyList = nullptr;
    QList<DiscoveredDevice> m_nearbyDevices;
    HostService *m_host = nullptr;
    LinuxClipboard *m_clipboard = nullptr;
    X11ScreenCapture *m_x11Screen = nullptr;
    X11InputSink *m_x11Input = nullptr;
    PortalScreenCapture *m_portalScreen = nullptr;
    UinputInputSink *m_uinputInput = nullptr;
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

    // Unattended
    Chip *m_unattendedChip = nullptr;
    QLabel *m_unattendedStatusText = nullptr;
    QLineEdit *m_newUnattendedPassword = nullptr;
    QLineEdit *m_confirmUnattendedPassword = nullptr;
    QPushButton *m_removeUnattendedBtn = nullptr;
    QLabel *m_unattendedStatus = nullptr;

    // Sessions
    QFrame *m_sessionEmpty = nullptr;
    QLabel *m_sessionStatus = nullptr;
    QWidget *m_sessionActive = nullptr;
    QFrame *m_hostSessionsCard = nullptr;
    QVBoxLayout *m_hostSessionsList = nullptr;
    QHash<QString, QPointer<HostChatDialog>> m_hostChats;
    QHash<QString, ActiveHostSession> m_hostSessionDetails;
    struct HostFileSendState {
        bool active = false;
        bool paused = false;
        bool canceling = false;
        bool starting = false;
        QString startingError;
        QString sessionId;
        QString controllerName;
        QStringList queue;
        QStringList failedPaths;
        QString currentPath;
        QString currentName;
        QString lastError;
        int total = 0;
        int sent = 0;
        int failed = 0;
        qint64 bytes = 0;
        qint64 totalBytes = 0;
        int percent = 0;
        QString statusText;
    };
    QFrame *m_hostFileSendCard = nullptr;
    QLabel *m_hostFileSendTitle = nullptr;
    QLabel *m_hostFileSendStatus = nullptr;
    QProgressBar *m_hostFileSendProgress = nullptr;
    QPushButton *m_hostFileSendPauseBtn = nullptr;
    QPushButton *m_hostFileSendCancelBtn = nullptr;
    QPushButton *m_hostFileSendRetryBtn = nullptr;
    QPushButton *m_hostFileSendDismissBtn = nullptr;
    HostFileSendState m_hostFileSend;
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
    QLineEdit *m_proxyUrl = nullptr;
    QComboBox *m_theme = nullptr;
    QCheckBox *m_allowAttended = nullptr;
    QCheckBox *m_enableRelay = nullptr;
    QCheckBox *m_enableDirectListener = nullptr;
    QSpinBox *m_directPort = nullptr;
    QCheckBox *m_enableLanDiscovery = nullptr;
    QCheckBox *m_enableP2P = nullptr;
    QCheckBox *m_shareAudio = nullptr;
    QCheckBox *m_autoAcceptFiles = nullptr;
    QCheckBox *m_startAtLogin = nullptr;
    QCheckBox *m_autoCheckUpdates = nullptr;
    QComboBox *m_updateFrequency = nullptr;
    QSpinBox *m_updateCustomDays = nullptr;
    QCheckBox *m_updatePrereleases = nullptr;
    QCheckBox *m_autoDownloadUpdates = nullptr;
    QLabel *m_updateReleaseInfo = nullptr;
    QLabel *m_updateStatus = nullptr;
    QProgressBar *m_updateProgress = nullptr;
    QPushButton *m_checkUpdatesBtn = nullptr;
    QPushButton *m_downloadUpdateBtn = nullptr;
    QPushButton *m_installUpdateBtn = nullptr;
    QPushButton *m_skipUpdateBtn = nullptr;
    QLabel *m_localRelayStatus = nullptr;
    QPushButton *m_localRelayStartBtn = nullptr;
    QPushButton *m_localRelayStopBtn = nullptr;
    QPushButton *m_localRelayPauseBtn = nullptr;
    QPushButton *m_localRelayResumeBtn = nullptr;
    QLabel *m_diagnosticsStatus = nullptr;
    QLabel *m_settingsStatus = nullptr;
    QLabel *m_environmentLabel = nullptr;
    LocalRelayManager *m_localRelay = nullptr;
    UpdateService *m_updater = nullptr;

    QPointer<ControllerService> m_controller;
    QPointer<ViewerWindow> m_viewer;
};

} // namespace drishti
