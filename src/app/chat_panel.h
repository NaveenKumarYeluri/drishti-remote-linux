#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace drishti {

/// Reusable encrypted-chat transcript and composer shared by the controller side panel
/// and the host's chat window. Messages are held in memory for the session lifetime only.
class ChatPanel : public QWidget {
    Q_OBJECT

public:
    explicit ChatPanel(QWidget *parent = nullptr);

    void addMessage(const QString &author, const QString &text, bool outgoing);
    void addMessage(const QString &author, const QString &text, bool outgoing, const QDateTime &timestampUtc);
    void clearInput();
    void focusInput();
    void setActive(bool active);
    void setStatus(const QString &text);
    void setEmptyText(const QString &text);
    int messageCount() const { return m_bubbles.size(); }

signals:
    void sendRequested(const QString &normalizedText);

private:
    void submit();
    void updateSendEnabled();

    QScrollArea *m_scroll = nullptr;
    QWidget *m_messageHost = nullptr;
    QVBoxLayout *m_messageLayout = nullptr;
    QLabel *m_empty = nullptr;
    QLabel *m_status = nullptr;
    QLineEdit *m_input = nullptr;
    QPushButton *m_send = nullptr;
    QList<QWidget *> m_bubbles;
    bool m_active = true;
};

} // namespace drishti
