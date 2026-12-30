#include "host_chat_dialog.h"

#include "chat_panel.h"
#include "core/services/host_options.h"
#include "core/services/host_service.h"
#include "styles/icons.h"
#include "styles/ui_helpers.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QShowEvent>
#include <QVBoxLayout>

namespace drishti {

HostChatDialog::HostChatDialog(const QString &sessionId, const QString &controllerName,
                               HostService *host, QWidget *parent)
    : QDialog(parent)
    , m_host(host)
    , m_sessionId(sessionId)
    , m_controllerName(controllerName.trimmed().isEmpty() ? tr("Remote controller") : controllerName.trimmed())
{
    setObjectName(QStringLiteral("hostChat"));
    setWindowTitle(tr("Chat - %1").arg(m_controllerName));
    resize(540, 620);
    setMinimumSize(380, 420);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *header = new QWidget(this);
    header->setObjectName(QStringLiteral("chatHeader"));
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(16, 12, 16, 12);
    headerLayout->setSpacing(10);
    headerLayout->addWidget(Ui::iconTile(Icons::Name::Chat, QStringLiteral("iconAccent"), header), 0,
                            Qt::AlignVCenter);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(1);
    titles->addWidget(Ui::label(m_controllerName, "h3", header));
    m_subtitle = Ui::caption(QString(), header);
    titles->addWidget(m_subtitle);
    headerLayout->addLayout(titles, 1);
    layout->addWidget(header);

    m_panel = new ChatPanel(this);
    layout->addWidget(m_panel, 1);

    auto *footer = Ui::caption(tr("Press Enter to send. Chat works even in view-only sessions."), this);
    footer->setContentsMargins(14, 4, 14, 10);
    footer->setWordWrap(true);
    layout->addWidget(footer);

    if (m_host) {
        for (const HostChatMessage &entry : m_host->chatHistory(m_sessionId)) {
            m_panel->addMessage(entry.fromController ? m_controllerName : tr("You"), entry.text,
                                !entry.fromController);
        }
        connect(m_host, &HostService::sessionChatMessage, this,
                [this](const QString &id, const QString &text) {
                    if (id != m_sessionId) {
                        return;
                    }
                    m_panel->addMessage(m_controllerName, text, false);
                    if (m_host && isVisible()) {
                        m_host->markChatRead(m_sessionId);
                    }
                });
        connect(m_host, &HostService::sessionRemoved, this,
                [this](const QString &id, const QString &) {
                    if (id == m_sessionId) {
                        setActive(false);
                    }
                });
    }
    connect(m_panel, &ChatPanel::sendRequested, this, &HostChatDialog::sendMessage);

    bool active = false;
    if (m_host) {
        for (const ActiveHostSession &session : m_host->status().sessions) {
            if (session.id == m_sessionId) {
                active = true;
                break;
            }
        }
    }
    setActive(active);
}

void HostChatDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (m_host && m_active) {
        m_host->markChatRead(m_sessionId);
    }
    m_panel->focusInput();
}

bool HostChatDialog::event(QEvent *event)
{
    if (event->type() == QEvent::WindowActivate && m_host && m_active) {
        m_host->markChatRead(m_sessionId);
    }
    return QDialog::event(event);
}

void HostChatDialog::sendMessage(const QString &text)
{
    if (!m_host || !m_active) {
        m_panel->setStatus(tr("This session has ended."));
        return;
    }
    QString error;
    if (!m_host->sendChat(m_sessionId, text, &error)) {
        m_panel->setStatus(error.isEmpty() ? tr("Message not sent.") : error);
        if (!m_host->sessionRunner(m_sessionId)) {
            setActive(false);
        }
        return;
    }
    m_panel->setStatus(QString());
    m_panel->addMessage(tr("You"), text, true);
    m_panel->clearInput();
}

void HostChatDialog::setActive(bool active)
{
    m_active = active;
    m_panel->setActive(active);
    m_subtitle->setText(active ? tr("End-to-end encrypted session chat. Messages are not saved.")
                               : tr("This session has ended."));
}

} // namespace drishti
