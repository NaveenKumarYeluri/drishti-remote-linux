#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace drishti {

/// Compact labelled progress bar used in the viewer toolbar and the files side panel.
class FileProgressRow : public QWidget {
public:
    explicit FileProgressRow(QWidget *parent = nullptr);

    void setProgress(int percent, const QString &text);

private:
    QLabel *m_text = nullptr;
    QLabel *m_percent = nullptr;
    QProgressBar *m_bar = nullptr;
};

/// Right-side Files tab: active transfer progress, send controls, and shared-file history.
/// Purely presentational; the viewer window drives it from ControllerService signals.
class FileTransferPanel : public QWidget {
    Q_OBJECT

public:
    struct HistoryEntry {
        QString direction;
        QString fileName;
        QString status;
        QString detail;
        QDateTime timestampUtc;
    };

    explicit FileTransferPanel(QWidget *parent = nullptr);

    void setTransferState(bool canStart, bool sending, bool paused, bool canRetry, bool canDismiss);
    void setOutgoingProgress(bool visible, int percent, const QString &text);
    void setIncomingProgress(bool visible, int percent, const QString &text);
    void addHistory(const HistoryEntry &entry);
    int historyCount() const { return m_historyCount; }

signals:
    void sendFileRequested();
    void pauseRequested();
    void cancelRequested();
    void retryRequested();
    void dismissRequested();

private:
    FileProgressRow *m_outgoingRow = nullptr;
    FileProgressRow *m_incomingRow = nullptr;
    QPushButton *m_sendButton = nullptr;
    QPushButton *m_pauseButton = nullptr;
    QPushButton *m_cancelButton = nullptr;
    QPushButton *m_retryButton = nullptr;
    QPushButton *m_dismissButton = nullptr;
    QScrollArea *m_historyScroll = nullptr;
    QWidget *m_historyHost = nullptr;
    QVBoxLayout *m_historyLayout = nullptr;
    QLabel *m_historyEmpty = nullptr;
    QList<QWidget *> m_historyItems;
    int m_historyCount = 0;
};

} // namespace drishti
