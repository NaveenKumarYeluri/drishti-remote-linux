#pragma once

#include "core/services/host_options.h"
#include "core/session/secure_session.h"

#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <memory>

namespace drishti {

class RelayClient;
class RelaySessionTransport;
class UdpTransport;

struct ControllerSessionInfo {
    QString hostName;
    QString platform;
    QString version;
    QList<DisplayInfo> displays;
    bool viewOnly = false;
    bool supportsClipboard = false;
    bool supportsFileTransfer = false;
    bool supportsAudio = false;
    QString audioCodec = QStringLiteral("pcm");
    QString authMode = QStringLiteral("code");
    TransportKind transportKind = TransportKind::DirectTcp;

    bool supportsAdpcmAudio() const { return audioCodec == QLatin1String("adpcm"); }
};

/// Controller engine: direct/relay connection, optional P2P upgrade, SRP handshake, video/audio
/// reception, input sending, clipboard sync, chat, and resumable file transfers in both directions.
class ControllerService : public QObject {
    Q_OBJECT

public:
    explicit ControllerService(const ControllerOptions &options, QObject *parent = nullptr);
    ~ControllerService() override;

    void connectDirect(const QString &host, int port, const QString &secret,
                       const QString &authMode = QStringLiteral("code"), bool viewOnly = false);
    void connectRelay(const QString &relayUrl, const QString &targetDeviceId, const QString &secret,
                      const QString &authMode = QStringLiteral("code"), bool viewOnly = false);
    void disconnectFromHost();

    bool isConnected() const { return m_session && !m_session->isClosed(); }
    ControllerSessionInfo sessionInfo() const { return m_info; }
    TransportKind transportKind() const { return m_info.transportKind; }
    bool isViewOnly() const { return m_info.viewOnly; }
    bool localViewOnly() const { return m_requestedViewOnly; }

    // Stream control
    void selectDisplay(int index);
    void setStreamSettings(int quality, int maxFps, double scale, bool paused);
    bool sendPing(int id);

    // Input (blocked in view-only or when disconnected)
    bool sendMouseMove(double nx, double ny);
    bool sendMouseButton(const QString &button, bool down, double nx, double ny);
    bool sendMouseWheel(int delta);
    bool sendKey(int vk, bool down, bool extended = false);
    bool sendText(const QString &value);

    // Clipboard
    void requestClipboard();
    bool sendClipboardText(const QString &text);
    bool sendClipboardImage(const QByteArray &png);
    /// Records locally generated text (for example copied diagnostics) as already seen so the
    /// clipboard poller does not forward it to the host.
    void markLocalClipboardText(const QString &text);

    // Chat (available in view-only sessions)
    bool sendChat(const QString &raw, QString *error = nullptr);

    // File transfer controller -> host
    bool sendFile(const QString &filePath, QString *error = nullptr);
    /// Sends copied files to the host clipboard as one clipboard batch.
    bool sendClipboardFiles(const QStringList &files, QString *error = nullptr);
    /// Pauses or resumes the active regular file send between chunks.
    bool setFileSendPaused(bool paused);
    bool isFileSendPaused() const;
    bool isFileSendActive() const { return m_outgoing.active; }
    /// Cancels the active outgoing file transfer; the host preserves a resumable partial.
    bool cancelFileSend(QString *error = nullptr);

    // Host file offers (host -> controller)
    QList<HostFileOffer> pendingHostFileOffers() const;
    bool respondToHostFileOffer(const QString &transferId, bool accept, QString *error = nullptr);

signals:
    void connecting();
    void connected(const drishti::ControllerSessionInfo &info);
    void displaysChanged(const QList<drishti::DisplayInfo> &displays);
    void failed(const QString &code, const QString &message);
    void closed(const QString &reason);
    void videoFrameReceived(const drishti::VideoFramePacket &frame);
    void audioReceived(const QByteArray &pcm);
    void pongReceived(int id);
    void clipboardTextReceived(const QString &text);
    void clipboardImageReceived(const QByteArray &png);
    void clipboardFilesReceived(const QStringList &paths);
    void chatMessageReceived(const QString &text);
    void notice(const QString &message);
    void hostFileOffersChanged();
    void hostFileOfferReceived(const drishti::HostFileOffer &offer);
    void fileSendProgress(const QString &transferId, qint64 bytes, qint64 total);
    void hostFileProgress(const QString &transferId, const QString &fileName, qint64 bytes, qint64 total,
                          bool resumed);
    void fileReceived(const QString &path);
    void hostFileReceiveFinished(const QString &transferId, const QString &fileName, const QString &path,
                                 bool ok, bool canceled, const QString &message);
    void fileSendFinished(const QString &fileName, bool ok, const QString &message);

private slots:
    void onSessionPacket(const SessionPacket &packet);
    void onSessionClosed(const QString &reason);
    void onClipboardPoll();
    void onOutgoingTick();
    void onHostOfferTimeout();

private:
    enum class State { Idle, Connecting, AwaitingHandshake, Connected };
    struct PendingHostOffer {
        HostFileOffer offer;
        QDateTime expiresAtUtc;
    };
    struct IncomingHostFile {
        bool active = false;
        QString transferId;
        QString fileName;
        qint64 expectedSize = 0;
        qint64 bytesWritten = 0;
        bool resumable = false;
        QString resumeKey;
        std::unique_ptr<QFile> file;
        QString partialPath;
        QString finalPath;
        bool clipboardBatch = false;
        QString clipboardGroup;
        bool clipboardLast = false;
    };
    struct HostClipboardGroup {
        qint64 totalBytes = 0;
        QStringList paths;
    };
    struct OutgoingFile {
        bool active = false;
        bool paused = false;
        bool clipboardBatch = false;
        QString clipboardGroup;
        bool clipboardLast = false;
        QString transferId;
        QByteArray transferIdWire;
        QString fileName;
        qint64 fileSize = 0;
        qint64 offset = 0;
        std::unique_ptr<QFile> file;
    };

    void beginHandshake(Transport *transport, const QString &secret, const QString &authMode,
                        bool viewOnly);
    void onHandshakeFinished(const ControllerHandshakeResult &result);
    void fail(const QString &code, const QString &message);
    void cleanupTransport();
    bool sendControl(const ControlMessage &message);
    void handleControl(const ControlMessage &message);
    void handleHostFileStart(const ControlMessage &message);
    void handleHostFileComplete(const ControlMessage &message);
    void handleHostFileCancel(const ControlMessage &message);
    bool startIncomingHostFile(const HostFileOffer &offer, bool clipboardBatch, bool clipboardLast,
                               const QString &clipboardGroup, QString *error);
    bool sendFileInternal(const QString &filePath, const QString &clipboardGroup, bool clipboardLast,
                          QString *error);
    bool startNextClipboardFile(QString *error);
    void handleFileChunk(const FileChunkPacket &chunk);
    void finishHostOffer(const QString &transferId, bool accepted, const QString &message);
    void clearOutgoing(const QString &message, bool ok);
    void clearIncoming();
    void failIncomingHostFile(const QString &message, bool canceled);
    void applyRemoteText(const QString &text);
    void applyRemoteImage(const QByteArray &png);
    void applyRemoteFiles(const QStringList &paths);
    void snapshotLocalClipboard();
    void pollClipboardNow();
    QString receiveDirectory() const;
    QString partialDirectory() const;
    static bool isHex64(const QString &value);

    ControllerOptions m_options;
    State m_state = State::Idle;
    bool m_requestedViewOnly = false;
    QString m_requestedAuthMode = QStringLiteral("code");
    ControllerSessionInfo m_info;
    QPointer<Transport> m_transport;
    std::shared_ptr<SecureSession> m_session;
    RelayClient *m_relayClient = nullptr;
    QString m_pendingTargetId;
    QString m_relayUrl;
    QTimer *m_clipboardTimer = nullptr;
    QTimer *m_outgoingTimer = nullptr;
    QTimer *m_offerTimer = nullptr;

    bool m_sessionInfoReceived = false;
    bool m_supportsClipboard = false;
    QString m_lastClipSignature;
    QList<PendingHostOffer> m_hostOffers;
    QHash<QString, HostClipboardGroup> m_hostClipboardGroups;
    IncomingHostFile m_incoming;
    OutgoingFile m_outgoing;
    QStringList m_clipboardFileQueue;
    QString m_clipboardFileGroup;
};

} // namespace drishti
