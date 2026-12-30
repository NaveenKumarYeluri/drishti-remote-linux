#pragma once

#include <QDialog>
#include <QPointer>
#include <QString>

class QLabel;

namespace drishti {

class ChatPanel;
class HostService;

/// Host-side chat window for one active controller session. Mirrors the Windows edition:
/// messages stay in memory, the transcript persists while the session lives, and chat works
/// even when the session is view-only.
class HostChatDialog : public QDialog {
    Q_OBJECT

public:
    HostChatDialog(const QString &sessionId, const QString &controllerName, HostService *host,
                   QWidget *parent = nullptr);

    QString sessionId() const { return m_sessionId; }
    bool isSessionActive() const { return m_active; }
    ChatPanel *chatPanel() const { return m_panel; }

protected:
    void showEvent(QShowEvent *event) override;
    bool event(QEvent *event) override;

private:
    void sendMessage(const QString &text);
    void setActive(bool active);

    QPointer<HostService> m_host;
    QString m_sessionId;
    QString m_controllerName;
    ChatPanel *m_panel = nullptr;
    QLabel *m_subtitle = nullptr;
    bool m_active = false;
};

} // namespace drishti
