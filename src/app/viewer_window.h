#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QPointer>
#include <QSet>
#include <QString>

class QComboBox;
class QEvent;
class QFrame;
class QKeyEvent;
class QLabel;
class QPushButton;
class QShowEvent;
class QWidget;

namespace drishti {

class ControllerService;
struct ControllerSessionInfo;
struct VideoFramePacket;
class ChatPanel;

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
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void decodeNextFrame();
    void refreshImage();
    void updateStats();
    void sendPing();
    void selectDisplay(int comboIndex);
    void applyStreamPreset(int comboIndex);
    void copyDiagnostics();
    void showNotice(const QString &text);
    void positionNotice();
    void toggleChat();
    void updateChatVisibility();
    void updateChatButton();
    void sendChatMessage(const QString &text);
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
    QPushButton *m_chatButton = nullptr;
    QWidget *m_chatSide = nullptr;
    ChatPanel *m_chat = nullptr;
    bool m_chatOpen = false;
    int m_chatUnread = 0;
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
