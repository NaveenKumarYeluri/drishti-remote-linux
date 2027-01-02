#pragma once

#include "core/platform/abstractions.h"
#include "core/protocol/packets.h"
#include "core/services/host_options.h"
#include "core/session/secure_session.h"

#include <QFile>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QTimerEvent>
#include <memory>

namespace drishti {

struct CapturedScreen;

struct HostSessionContext {
    QString sessionId;
    QString controllerName;
    QString authMode = QStringLiteral("code");
    TransportKind transportKind = TransportKind::DirectTcp;
    bool isUnattended = false;
    bool viewOnly = false;
    bool controllerSupportsAdpcmAudio = false;
};

/// Runs one accepted host session: sends session_info, streams screen frames, injects remote
/// input, syncs clipboard, chats, and transfers files in both directions. Enforces view-only.
class HostSessionRunner : public QObject {
    Q_OBJECT

public:
    HostSessionRunner(const HostSessionContext &context, std::shared_ptr<SecureSession> session,
                      const HostOptions &options, std::unique_ptr<IAudioCapture> audioCapture = nullptr,
                      QObject *parent = nullptr);
    ~HostSessionRunner() override;

    void start();

    /// Offers a local file to the controller (host -> controller).
    bool sendFile(const QString &filePath, QString *error = nullptr);
    /// Pauses or resumes the active host-to-controller file send between chunks. Returns
    /// false when no regular outgoing file transfer is active.
    bool setFileSendPaused(bool paused);
    bool isFileSendPaused() const;
    /// Cancels the active host-to-controller file send and notifies the controller.
    bool cancelFileSend(QString *error = nullptr);
    /// Sends an in-session chat message; returns false when invalid.
    bool sendChat(const QString &raw, QString *error = nullptr);
    /// Updates the host's auto-accept preference for future controller file offers (active
    /// sessions also honor it; a per-session auto-accept grant remains separate).
    void setAutoAcceptFiles(bool autoAccept);
    void close();

    const HostSessionContext &context() const { return m_context; }
    int unreadChatCount() const { return m_unread; }
    bool isViewOnly() const { return m_context.viewOnly; }
    QList<HostChatMessage> chatHistory() const { return m_transcript; }
    void markChatRead();

signals:
    void closed(const QString &sessionId, const QString &reason);
    void chatMessageReceived(const QString &sessionId, const QString &text);
    void unreadChatCountChanged(const QString &sessionId, int count);
    void fileReceived(const QString &sessionId, const QString &path);
    void fileProgress(const QString &sessionId, const QString &transferId, qint64 bytes, qint64 total);
    void hostFileSendProgress(const QString &sessionId, const QString &transferId, qint64 bytes,
                              qint64 total);
    void hostFileSendFinished(const QString &sessionId, const QString &fileName, bool ok,
                              const QString &message);
    void fileOfferRequested(drishti::HostFileOfferPrompt *prompt);
    void notice(const QString &sessionId, const QString &message);

private slots:
    void onPacket(const SessionPacket &packet);
    void onSessionClosed(const QString &reason);
    void onVideoTick();
    void onClipboardPoll();
    void onOutgoingTick();
    void onAudioTick();

private:
    struct IncomingFile {
        bool active = false;
        QString transferId;
        QString fileName;
        qint64 expectedSize = 0;
        qint64 bytesWritten = 0;
        bool resumable = false;
        bool legacy = false;
        QString resumeKey;
        QString partialPath;
        QString finalTargetPath;
        std::unique_ptr<QFile> file;
        bool clipboardBatch = false;
        QString clipboardGroup;
        bool clipboardLast = false;
        bool groupCounted = false;
    };

    struct OutgoingFile {
        bool active = false;
        bool batch = false;
        QString transferId;
        QByteArray transferIdWire;
        QString filePath;
        QString fileName;
        QString resumeKey;
        qint64 fileSize = 0;
        qint64 offset = 0;
        bool accepted = false;
        bool streaming = false;
        bool paused = false;
        std::unique_ptr<QFile> file;
        QString clipboardGroup;
        bool clipboardLast = false;
    };

    struct GroupTotals {
        int count = 0;
        qint64 bytes = 0;
    };

    struct PendingIncomingOffer {
        bool active = false;
        QString transferId;
        QString fileName;
        qint64 expectedSize = 0;
        QString resumeKey;
        QPointer<HostFileOfferPrompt> prompt;
        QTimer *timer = nullptr;
    };

    void sendSessionInfo();
    void refreshDisplaysIfChanged();
    void cancelCapture();
    void stopAudioCapture();
    void onCaptureFinished(quint64 generation, bool ok, CapturedScreen captured);
    void handleControl(const ControlMessage &msg);
    void handleBinary(const SessionPacket &packet);
    void handleFileStart(const ControlMessage &msg);
    void beginIncomingFile(const QString &transferId, const QString &fileName, qint64 fileSize,
                           const QString &resumeKey, bool clipboardBatch, const QString &clipboardGroup,
                           bool clipboardLast);
    void sendFileError(const QString &transferId, const QString &message);
    void clearPendingIncomingOffer(bool cancelPrompt);
    void handleFileComplete(const ControlMessage &msg);
    void handleFileCancel(const ControlMessage &msg);
    void handleFileChunk(const FileChunkPacket &chunk);
    void failIncoming(const QString &message, bool sendError = true);
    void finishIncoming();
    void clearGroupForIncoming();
    bool sendHostFileOffer(const QString &filePath, bool batch, const QString &group, bool last);
    void clearOutgoing(const QString &error, bool notify);
    void startNextBatchFile();
    void applyRemoteText(const QString &text);
    void applyRemoteImage(const QByteArray &png);
    void requestClipboardNow();
    bool startClipboardFileBatch(const QStringList &files);
    QString receiveDirectory() const;
    QString partialDirectory() const;
    bool computeFileSha256(const QString &path, QString &hex) const;
    QStringList validClipboardFiles(const QStringList &files) const;
    void pruneOldPartials();
    void appendTranscript(const QString &text, bool fromController);

    HostSessionContext m_context;
    std::shared_ptr<SecureSession> m_session;
    HostOptions m_options;
    QList<DisplayInfo> m_displays;
    int m_displayIndex = 0;
    qint64 m_lastDisplayRefreshMs = 0;
    int m_quality = 72;
    int m_maxFps = 18;
    double m_scale = 1.0;
    bool m_paused = false;
    quint32 m_frameId = 0;
    qint64 m_lastFrameHash = 0;
    bool m_hasLastFrame = false;
    bool m_supportsClipboard = false;
    bool m_supportsFileTransfer = true;
    bool m_supportsAudio = false;
    bool m_closed = false;
    bool m_closedEmitted = false;
    bool m_partialsPruned = false;

    QTimer *m_videoTimer = nullptr;
    QThreadPool *m_capturePool = nullptr;
    quint64 m_captureGeneration = 0;
    bool m_captureInFlight = false;
    QTimer *m_clipboardTimer = nullptr;
    QTimer *m_outgoingTimer = nullptr;
    QTimer *m_audioTimer = nullptr;
    QString m_lastClipSignature;
    QStringList m_clipboardBatchSaved;
    QString m_clipboardBatchGroup;

    IncomingFile m_incoming;
    PendingIncomingOffer m_pendingOffer;
    bool m_sessionAutoAcceptFiles = false;
    OutgoingFile m_outgoing;
    QStringList m_batchQueue;
    QString m_batchGroup;
    QHash<QString, GroupTotals> m_groupTotals;

    QQueue<QByteArray> m_audioQueue;
    std::unique_ptr<IAudioCapture> m_audioCapture;
    int m_unread = 0;
    QList<HostChatMessage> m_transcript;
};

} // namespace drishti
