#include "chat_panel.h"

#include "core/protocol/rules.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

namespace drishti {

ChatPanel::ChatPanel(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("chatPanel"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_scroll = new QScrollArea(this);
    m_scroll->setObjectName(QStringLiteral("chatScroll"));
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_messageHost = new QWidget(m_scroll);
    m_messageHost->setObjectName(QStringLiteral("chatMessages"));
    m_messageLayout = new QVBoxLayout(m_messageHost);
    m_messageLayout->setContentsMargins(10, 10, 10, 10);
    m_messageLayout->setSpacing(8);

    m_empty = new QLabel(tr("No messages yet. Say hello or share a quick note."), m_messageHost);
    m_empty->setObjectName(QStringLiteral("chatEmpty"));
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    m_empty->setContentsMargins(18, 18, 18, 18);
    m_messageLayout->addWidget(m_empty);
    m_messageLayout->addStretch(1);
    m_scroll->setWidget(m_messageHost);
    layout->addWidget(m_scroll, 1);

    auto *composer = new QWidget(this);
    composer->setObjectName(QStringLiteral("chatComposer"));
    auto *composerLayout = new QVBoxLayout(composer);
    composerLayout->setContentsMargins(10, 10, 10, 10);
    composerLayout->setSpacing(6);

    auto *inputRow = new QHBoxLayout;
    inputRow->setSpacing(6);
    m_input = new QLineEdit(composer);
    m_input->setObjectName(QStringLiteral("chatInput"));
    m_input->setPlaceholderText(tr("Type a message..."));
    m_input->setMinimumHeight(36);
    connect(m_input, &QLineEdit::returnPressed, this, &ChatPanel::submit);
    connect(m_input, &QLineEdit::textChanged, this, [this] {
        if (m_status && m_status->isVisible()) {
            m_status->clear();
            m_status->hide();
        }
        updateSendEnabled();
    });
    inputRow->addWidget(m_input, 1);

    m_send = new QPushButton(tr("Send"), composer);
    m_send->setObjectName(QStringLiteral("chatSend"));
    m_send->setCursor(Qt::PointingHandCursor);
    connect(m_send, &QPushButton::clicked, this, &ChatPanel::submit);
    inputRow->addWidget(m_send, 0);
    composerLayout->addLayout(inputRow);

    m_status = new QLabel(composer);
    m_status->setObjectName(QStringLiteral("chatStatus"));
    m_status->setWordWrap(true);
    m_status->hide();
    composerLayout->addWidget(m_status);
    layout->addWidget(composer);

    updateSendEnabled();
}

void ChatPanel::addMessage(const QString &author, const QString &text, bool outgoing)
{
    addMessage(author, text, outgoing, QDateTime::currentDateTimeUtc());
}

void ChatPanel::addMessage(const QString &author, const QString &text, bool outgoing,
                           const QDateTime &timestampUtc)
{
    auto *bubble = new QFrame(m_messageHost);
    bubble->setObjectName(outgoing ? QStringLiteral("chatBubbleMine") : QStringLiteral("chatBubble"));
    bubble->setMaximumWidth(340);
    auto *bubbleLayout = new QVBoxLayout(bubble);
    bubbleLayout->setContentsMargins(10, 7, 10, 7);
    bubbleLayout->setSpacing(2);

    auto *meta = new QHBoxLayout;
    meta->setSpacing(12);
    auto *authorLabel = new QLabel(author, bubble);
    authorLabel->setObjectName(QStringLiteral("chatAuthor"));
    auto *timeLabel = new QLabel(timestampUtc.toLocalTime().toString(QStringLiteral("HH:mm")), bubble);
    timeLabel->setObjectName(QStringLiteral("chatAuthor"));
    meta->addWidget(authorLabel, 1);
    meta->addWidget(timeLabel, 0, Qt::AlignRight);
    bubbleLayout->addLayout(meta);

    auto *textLabel = new QLabel(text, bubble);
    textLabel->setObjectName(QStringLiteral("chatText"));
    textLabel->setWordWrap(true);
    textLabel->setTextFormat(Qt::PlainText);
    textLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    textLabel->setMaximumWidth(320);
    bubbleLayout->addWidget(textLabel);

    m_messageLayout->insertWidget(m_messageLayout->count() - 1, bubble, 0,
                                  outgoing ? Qt::AlignRight : Qt::AlignLeft);
    m_bubbles.append(bubble);
    while (m_bubbles.size() > ChatRules::kMaxHistoryEntries) {
        QWidget *oldest = m_bubbles.takeFirst();
        delete oldest;
    }
    m_empty->hide();

    QTimer::singleShot(0, this, [this] {
        if (m_scroll && m_scroll->verticalScrollBar()) {
            m_scroll->verticalScrollBar()->setValue(m_scroll->verticalScrollBar()->maximum());
        }
    });
}

void ChatPanel::clearInput()
{
    m_input->clear();
    updateSendEnabled();
}

void ChatPanel::focusInput()
{
    if (m_active) {
        m_input->setFocus(Qt::OtherFocusReason);
    }
}

void ChatPanel::setActive(bool active)
{
    m_active = active;
    m_input->setEnabled(active);
    m_input->setPlaceholderText(active ? tr("Type a message...") : tr("This session has ended."));
    updateSendEnabled();
}

void ChatPanel::setStatus(const QString &text)
{
    if (text.isEmpty()) {
        m_status->clear();
        m_status->hide();
        return;
    }
    m_status->setText(text);
    m_status->show();
}

void ChatPanel::setEmptyText(const QString &text)
{
    m_empty->setText(text);
}

void ChatPanel::submit()
{
    if (!m_active) {
        return;
    }
    QString normalized;
    QString error;
    if (!ChatRules::normalize(m_input->text(), normalized, error)) {
        setStatus(error.isEmpty() ? tr("Enter a message to send.") : error);
        return;
    }
    setStatus(QString());
    emit sendRequested(normalized);
}

void ChatPanel::updateSendEnabled()
{
    m_send->setEnabled(m_active && !m_input->text().trimmed().isEmpty());
}

} // namespace drishti
