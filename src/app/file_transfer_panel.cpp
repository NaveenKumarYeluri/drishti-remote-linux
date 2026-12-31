#include "file_transfer_panel.h"

#include "styles/ui_helpers.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QVBoxLayout>

namespace drishti {

FileProgressRow::FileProgressRow(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(3);

    auto *header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(8);
    m_text = new QLabel(this);
    m_text->setObjectName(QStringLiteral("caption"));
    m_text->setTextFormat(Qt::PlainText);
    m_text->setMinimumWidth(0);
    m_text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_percent = new QLabel(this);
    m_percent->setObjectName(QStringLiteral("caption"));
    m_percent->setTextFormat(Qt::PlainText);
    m_percent->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    header->addWidget(m_text, 1);
    header->addWidget(m_percent, 0);
    layout->addLayout(header);

    m_bar = new QProgressBar(this);
    m_bar->setRange(0, 100);
    m_bar->setValue(0);
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(8);
    layout->addWidget(m_bar);
}

void FileProgressRow::setProgress(int percent, const QString &text)
{
    const int clamped = qBound(0, percent, 100);
    m_text->setText(text);
    m_text->setToolTip(text);
    m_percent->setText(QStringLiteral("%1%").arg(clamped));
    m_bar->setValue(clamped);
}

FileTransferPanel::FileTransferPanel(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("filePanel"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *transferSection = new QWidget(this);
    transferSection->setObjectName(QStringLiteral("fileSection"));
    auto *transferLayout = new QVBoxLayout(transferSection);
    transferLayout->setContentsMargins(12, 12, 12, 12);
    transferLayout->setSpacing(8);

    auto *sectionLabel = Ui::label(tr("FILE TRANSFER"), "label", transferSection);
    transferLayout->addWidget(sectionLabel);
    auto *hint = Ui::caption(tr("Send files with the toolbar or drag them onto the remote screen."),
                             transferSection);
    transferLayout->addWidget(hint);

    m_outgoingRow = new FileProgressRow(transferSection);
    m_outgoingRow->hide();
    transferLayout->addWidget(m_outgoingRow);
    m_incomingRow = new FileProgressRow(transferSection);
    m_incomingRow->hide();
    transferLayout->addWidget(m_incomingRow);

    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(6);
    m_sendButton = Ui::button(tr("Send file"), "secondary", transferSection);
    m_sendButton->setToolTip(tr("Send one or more files to the remote PC"));
    m_pauseButton = Ui::button(tr("Pause send"), "secondary", transferSection);
    m_cancelButton = Ui::button(tr("Cancel send"), "secondary", transferSection);
    m_retryButton = Ui::button(tr("Retry send"), "primary", transferSection);
    m_dismissButton = Ui::button(tr("Dismiss"), "secondary", transferSection);
    for (QPushButton *button : {m_sendButton, m_pauseButton, m_cancelButton, m_retryButton, m_dismissButton}) {
        button->hide();
        buttons->addWidget(button);
    }
    buttons->addStretch(1);
    transferLayout->addLayout(buttons);
    layout->addWidget(transferSection);

    auto *historyHeading = new QWidget(this);
    auto *historyHeadingLayout = new QVBoxLayout(historyHeading);
    historyHeadingLayout->setContentsMargins(12, 12, 12, 6);
    historyHeadingLayout->setSpacing(0);
    historyHeadingLayout->addWidget(Ui::label(tr("SHARED FILE HISTORY"), "label", historyHeading));
    layout->addWidget(historyHeading);

    m_historyScroll = new QScrollArea(this);
    m_historyScroll->setObjectName(QStringLiteral("fileHistoryScroll"));
    m_historyScroll->setWidgetResizable(true);
    m_historyScroll->setFrameShape(QFrame::NoFrame);
    m_historyScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_historyHost = new QWidget(m_historyScroll);
    m_historyHost->setObjectName(QStringLiteral("fileHistoryHost"));
    m_historyLayout = new QVBoxLayout(m_historyHost);
    m_historyLayout->setContentsMargins(10, 4, 10, 10);
    m_historyLayout->setSpacing(8);
    m_historyEmpty = new QLabel(tr("No files shared in this session yet."), m_historyHost);
    m_historyEmpty->setObjectName(QStringLiteral("chatEmpty"));
    m_historyEmpty->setAlignment(Qt::AlignCenter);
    m_historyEmpty->setWordWrap(true);
    m_historyEmpty->setContentsMargins(18, 18, 18, 18);
    m_historyLayout->addWidget(m_historyEmpty);
    m_historyLayout->addStretch(1);
    m_historyScroll->setWidget(m_historyHost);
    layout->addWidget(m_historyScroll, 1);

    connect(m_sendButton, &QPushButton::clicked, this, &FileTransferPanel::sendFileRequested);
    connect(m_pauseButton, &QPushButton::clicked, this, &FileTransferPanel::pauseRequested);
    connect(m_cancelButton, &QPushButton::clicked, this, &FileTransferPanel::cancelRequested);
    connect(m_retryButton, &QPushButton::clicked, this, &FileTransferPanel::retryRequested);
    connect(m_dismissButton, &QPushButton::clicked, this, &FileTransferPanel::dismissRequested);
}

void FileTransferPanel::setTransferState(bool canStart, bool sending, bool paused, bool canRetry,
                                         bool canDismiss)
{
    m_sendButton->setVisible(canStart);
    m_pauseButton->setVisible(sending);
    m_pauseButton->setText(paused ? tr("Resume send") : tr("Pause send"));
    m_cancelButton->setVisible(sending);
    m_retryButton->setVisible(canRetry);
    m_dismissButton->setVisible(canDismiss);
}

void FileTransferPanel::setOutgoingProgress(bool visible, int percent, const QString &text)
{
    m_outgoingRow->setVisible(visible);
    if (visible) {
        m_outgoingRow->setProgress(percent, text);
    }
}

void FileTransferPanel::setIncomingProgress(bool visible, int percent, const QString &text)
{
    m_incomingRow->setVisible(visible);
    if (visible) {
        m_incomingRow->setProgress(percent, text);
    }
}

void FileTransferPanel::addHistory(const HistoryEntry &entry)
{
    auto *item = new QFrame(m_historyHost);
    item->setObjectName(QStringLiteral("subtle"));
    auto *itemLayout = new QVBoxLayout(item);
    itemLayout->setContentsMargins(10, 8, 10, 8);
    itemLayout->setSpacing(2);

    auto *top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(8);
    const QString safeName = entry.fileName.trimmed().isEmpty() ? tr("file") : entry.fileName.trimmed();
    const QString headline = QStringLiteral("%1 %2").arg(entry.direction, safeName);
    auto *headlineLabel = new QLabel(headline, item);
    headlineLabel->setObjectName(QStringLiteral("fileHistoryHeadline"));
    headlineLabel->setTextFormat(Qt::PlainText);
    headlineLabel->setToolTip(headline);
    headlineLabel->setMinimumWidth(0);
    headlineLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *timeLabel = new QLabel(entry.timestampUtc.toLocalTime().toString(QStringLiteral("HH:mm")), item);
    timeLabel->setObjectName(QStringLiteral("caption"));
    top->addWidget(headlineLabel, 1);
    top->addWidget(timeLabel, 0, Qt::AlignRight);
    itemLayout->addLayout(top);

    QString detailText = entry.status;
    if (!entry.detail.trimmed().isEmpty()) {
        detailText = QStringLiteral("%1 · %2").arg(entry.status, entry.detail.trimmed());
    }
    auto *detailLabel = new QLabel(detailText, item);
    detailLabel->setObjectName(QStringLiteral("caption"));
    detailLabel->setTextFormat(Qt::PlainText);
    detailLabel->setWordWrap(true);
    itemLayout->addWidget(detailLabel);

    m_historyLayout->insertWidget(0, item);
    m_historyItems.prepend(item);
    ++m_historyCount;
    m_historyEmpty->hide();
    while (m_historyItems.size() > 100) {
        QWidget *oldest = m_historyItems.takeLast();
        m_historyLayout->removeWidget(oldest);
        oldest->deleteLater();
        --m_historyCount;
    }
}

} // namespace drishti
