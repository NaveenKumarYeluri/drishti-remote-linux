#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QDragEnterEvent;
class QDropEvent;
class QEvent;
class QFrame;
class QKeyEvent;
class QLabel;
class QPushButton;
class QShowEvent;
class QStackedWidget;
class QWidget;

namespace drishti {

class ControllerService;
struct ControllerSessionInfo;
struct DisplayInfo;
struct HostFileOffer;
struct VideoFramePacket;
class ChatPanel;
class Chip;
class FileProgressRow;
class FileTransferPanel;
class ViewerAudioController;
class ViewerRecordingController;

/// Remote screen viewer, laid out like the Windows edition: a toolbar with the host identity,
/// display and stream-quality selectors, copyable diagnostics, fullscreen and disconnect, with
/// the decoded screen surface below.
class ViewerWindow : public QDialog {
    Q_OBJECT

public:
    explicit ViewerWindow(const ControllerSessionInfo &info, ControllerService *controller,
                          QWidget *parent = nullptr);
    ~ViewerWindow() override;
    void showFrame(const VideoFramePacket &frame);

    /// Plain-text connection diagnostics, also copied by clicking the stats chip.
    QString diagnosticsText() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    enum class SideTab { Chat, Files };

    void decodeNextFrame();
    void refreshImage();
    void updateStats();
    void sendPing();
    void selectDisplay(int comboIndex);
    void updateDisplays(const QList<DisplayInfo> &displays);
    void applyStreamPreset(int comboIndex);
    void copyDiagnostics();
    void showNotice(const QString &text);
    void positionNotice();
    void toggleChat();
    void toggleFiles();
    void showSideTab(SideTab tab);
    void closeSide();
    void updateSideVisibility();
    void updateSideTabs();
    void updateChatButton();
    void updateFilesButton();
    void toggleAudioMute();
    void updateAudioButton();
    void toggleRecording();
    void stopRecording();
    void updateRecordingUi();
    void sendChatMessage(const QString &text);

    // File transfer: controller -> host send queue, host offers and shared-file history.
    bool canSendFiles() const;
    void chooseFilesToSend();
    void sendFiles(const QStringList &paths);
    void startNextSend();
    void completeCurrentSend(const QString &fileName, bool ok, const QString &message);
    void finishSendQueue(bool canceled);
    void onFileSendProgress(const QString &transferId, qint64 bytes, qint64 total);
    void onFileSendFinished(const QString &fileName, bool ok, const QString &message);
    void togglePauseSend();
    void cancelSend();
    void retrySend();
    void dismissSend();
    void updateSendControls();
    void updateOutgoingProgressUi(bool visible, int percent, const QString &text);
    void updateIncomingProgressUi(bool visible, int percent, const QString &text);
    void updateCompactProgress();
    void onHostFileOffered(const HostFileOffer &offer);
    void syncHostOffer();
    void acceptHostOffer();
    void declineHostOffer();
    void clearOfferUi();
    void onHostFileProgress(const QString &transferId, const QString &fileName, qint64 bytes, qint64 total,
                            bool resumed);
    void onHostFileReceiveFinished(const QString &transferId, const QString &fileName, const QString &path,
                                   bool ok, bool canceled, const QString &message);
    void positionOfferBanner();
    void addFileHistory(const QString &direction, const QString &fileName, const QString &status,
                        const QString &detail);
    bool controlActive() const;
    void handleKeyPress(QKeyEvent *event);
    void handleKeyRelease(QKeyEvent *event);
    bool mapPoint(const QPointF &point, bool clamp, double &nx, double &ny) const;
    void releaseKeys();
    void releaseMouseButtons();
    void releaseAllInput();

    QPointer<ControllerService> m_controller;
    QString m_hostName;
    QString m_transportLabel;
    QString m_authLabel;
    bool m_viewOnly = false;

    QComboBox *m_displays = nullptr;
    QComboBox *m_presets = nullptr;
    QPushButton *m_stats = nullptr;
    QPushButton *m_sendFileButton = nullptr;
    QPushButton *m_filesButton = nullptr;
    QPushButton *m_chatButton = nullptr;
    QPushButton *m_audioButton = nullptr;
    ViewerAudioController *m_audio = nullptr;
    QPushButton *m_recordButton = nullptr;
    Chip *m_recChip = nullptr;
    ViewerRecordingController *m_recorder = nullptr;
    QFrame *m_progressBox = nullptr;
    FileProgressRow *m_compactOutgoing = nullptr;
    FileProgressRow *m_compactIncoming = nullptr;
    QWidget *m_chatSide = nullptr;
    QLabel *m_sideTitle = nullptr;
    QPushButton *m_chatTabButton = nullptr;
    QPushButton *m_filesTabButton = nullptr;
    QStackedWidget *m_sideStack = nullptr;
    QWidget *m_chatPage = nullptr;
    ChatPanel *m_chat = nullptr;
    FileTransferPanel *m_filesPanel = nullptr;
    bool m_sideOpen = false;
    SideTab m_sideTab = SideTab::Chat;
    int m_chatUnread = 0;
    bool m_supportsFileTransfer = false;

    bool m_sending = false;
    bool m_sendPaused = false;
    bool m_cancelRequested = false;
    int m_sendAttempt = 0;
    int m_sendTotal = 0;
    int m_sendDone = 0;
    int m_sendFailed = 0;
    int m_sendOrdinal = 0;
    QStringList m_sendQueue;
    QStringList m_failedSendPaths;
    QString m_currentSendPath;
    QString m_currentSendName;
    QString m_sendFirstError;
    QString m_lastSentName;

    bool m_hasOutgoingProgress = false;
    int m_outgoingPercent = 0;
    qint64 m_outgoingBytes = 0;
    qint64 m_outgoingTotal = 0;
    QString m_outgoingText;
    bool m_hasIncomingProgress = false;
    int m_incomingPercent = 0;
    QString m_incomingText;
    bool m_incomingResumed = false;

    QFrame *m_offerBanner = nullptr;
    QLabel *m_offerLabel = nullptr;
    QCheckBox *m_autoAcceptOffer = nullptr;
    QString m_pendingOfferId;
    QString m_pendingOfferName;
    qint64 m_pendingOfferSize = 0;
    qint64 m_pendingOfferResumeOffset = 0;
    bool m_autoAcceptOffers = false;
    bool m_respondingOffer = false;
    QSet<int> m_pressedKeys;
    QHash<int, QPair<int, bool>> m_downKeys;
    QSet<QString> m_pressedButtons;
    double m_lastNx = 0.0;
    double m_lastNy = 0.0;
    int m_wheelRemainder = 0;
    bool m_swallowEscapeRelease = false;
    QLabel *m_screen = nullptr;
    QFrame *m_notice = nullptr;
    QLabel *m_noticeLabel = nullptr;
    QTimer *m_noticeTimer = nullptr;
    QImage m_image;
    QFutureWatcher<QImage> m_decoder;
    QByteArray m_pendingFrame;
    bool m_decoding = false;
    qint64 m_frames = 0;
    qint64 m_framesReceived = 0;
    qint64 m_bytesReceived = 0;
    qint64 m_lastStatsMs = 0;
    qint64 m_startedMs = 0;
    double m_fps = 0.0;
    int m_pingCounter = 0;
    int m_pendingPingId = -1;
    qint64 m_pingSentMs = 0;
    int m_pingMs = 0;
};

} // namespace drishti
