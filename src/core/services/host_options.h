#pragma once

#include "core/crypto/srp.h"
#include "core/net/lan_discovery.h"
#include "core/session/handshake.h"
#include "core/transport/transport.h"

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>
#include <functional>
#include <memory>

namespace drishti {

class IScreenCapture;
class IInputSink;
class IClipboardAccess;
class IAudioCapture;

struct HostOptions {
    QString deviceId;
    QString displayName = QStringLiteral("Linux PC");
    QString relayUrl = QStringLiteral("ws://127.0.0.1:47800");
    QString proxyUrl;
    bool allowIncoming = true;
    bool allowAttended = true;
    bool forceViewOnly = false;
    bool enableRelay = true;
    bool enableDirectListener = true;
    bool enableLanDiscovery = true;
    bool enableP2P = true;
    int p2pTimeoutMs = 3000;
    bool shareAudio = false;
    /// When false (default), regular files offered by controllers wait for host approval.
    bool autoAcceptFiles = false;
    int directPort = 47821;
    QString listenAddress = QStringLiteral("0.0.0.0");
    SrpVerifier unattendedVerifier;
    bool hasUnattendedVerifier = false;
    int defaultJpegQuality = 72;
    int defaultMaxFps = 18;
    double defaultScale = 1.0;
    int lanDiscoveryPort = 47825;
    int codeRotationIntervalMs = 5 * 60 * 1000;
    int approvalTimeoutMs = 60000;
    QString platform = QStringLiteral("linux");
    QString version = QStringLiteral("0.1.0");
    QString receivedFilesDirectory;

    // Platform dependencies (optional in headless tests).
    IScreenCapture *screen = nullptr;
    IInputSink *input = nullptr;
    IClipboardAccess *clipboard = nullptr;
    /// Creates a fresh system-audio capture for each host session when shareAudio is true.
    /// The session runner takes ownership and stops/deletes it when the session ends.
    std::function<IAudioCapture *()> audioCaptureFactory;
};

struct ActiveHostSession {
    QString id;
    QString controllerName;
    QString authMode;
    TransportKind transportKind = TransportKind::DirectTcp;
    QDateTime connectedAtUtc;
    bool viewOnly = false;
    int unreadChatCount = 0;

    bool isUnattended() const { return authMode == QLatin1String("password"); }
    QString transportLabel() const;
    QString authLabel() const;
    QString subtitle() const;
    bool canOfferFiles() const { return !viewOnly; }
};

/// One line of the host-side chat transcript. Messages are kept in memory for the session only.
struct HostChatMessage {
    QString text;
    bool fromController = false;
    QDateTime timestampUtc;
};

struct HostStatus {
    bool running = false;
    bool acceptingConnections = false;
    QString deviceId;
    QString displayName;
    bool directListening = false;
    int directPort = 0;
    QString directError;
    QString relayState = QStringLiteral("Disabled");
    QString relayMessage;
    bool lanDiscoveryActive = false;
    QList<DiscoveredDevice> lanDevices;
    QString securityCode;
    QDateTime securityCodeExpiresAtUtc;
    QList<ActiveHostSession> sessions;
};

/// Pending host-approval request shown through HostService::consentRequested.
class ConsentPrompt : public QObject {
    Q_OBJECT

public:
    ConsentPrompt(const AuthContext &context, const QDateTime &expiresAtUtc, QObject *parent = nullptr);

    QString controllerName() const { return m_controllerName; }
    QString authMode() const { return m_authMode; }
    TransportKind transportKind() const { return m_transportKind; }
    bool viewOnly() const { return m_viewOnly; }
    QDateTime expiresAtUtc() const { return m_expiresAtUtc; }
    bool isCompleted() const { return m_completed; }

    void allow();
    void deny();
    void expire();

signals:
    void decided(bool allowed);
    void expired();

private:
    void complete(bool allowed, bool timedOut);

    QString m_controllerName;
    QString m_authMode;
    TransportKind m_transportKind = TransportKind::DirectTcp;
    bool m_viewOnly = false;
    QDateTime m_expiresAtUtc;
    bool m_completed = false;
};

/// Pending approval for a regular file offered by a controller to the host.
class HostFileOfferPrompt : public QObject {
    Q_OBJECT

public:
    HostFileOfferPrompt(const QString &controllerName, const QString &transferId,
                        const QString &fileName, qint64 fileSize, qint64 resumeOffset,
                        const QDateTime &expiresAtUtc, QObject *parent = nullptr);

    QString controllerName() const { return m_controllerName; }
    QString transferId() const { return m_transferId; }
    QString fileName() const { return m_fileName; }
    qint64 fileSize() const { return m_fileSize; }
    qint64 resumeOffset() const { return m_resumeOffset; }
    bool isResume() const { return m_resumeOffset > 0; }
    QDateTime expiresAtUtc() const { return m_expiresAtUtc; }
    bool autoAcceptForSession() const { return m_autoAcceptForSession; }
    bool isCompleted() const { return m_completed; }
    bool timedOut() const { return m_timedOut; }

    void accept(bool autoAcceptForSession = false);
    void decline();
    void expire();
    void cancel();

signals:
    void decided(bool accepted);

private:
    void complete(bool accepted, bool timedOut);

    QString m_controllerName;
    QString m_transferId;
    QString m_fileName;
    qint64 m_fileSize = 0;
    qint64 m_resumeOffset = 0;
    QDateTime m_expiresAtUtc;
    bool m_autoAcceptForSession = false;
    bool m_completed = false;
    bool m_timedOut = false;
};

struct HostFileOffer {
    QString sessionId;
    QString transferId;
    QString fileName;
    qint64 fileSize = 0;
    qint64 resumeOffset = 0;
};

struct ControllerOptions {
    QString controllerName;
    QString relayUrl = QStringLiteral("ws://127.0.0.1:47800");
    QString proxyUrl;
    bool enableP2P = true;
    int p2pTimeoutMs = 3000;
    int approvalTimeoutMs = 90000;
    int jpegQuality = 72;
    int maxFps = 18;
    double scale = 1.0;
    bool enableAudioAdpcm = true;
    QString receivedFilesDirectory;
    IInputSink *input = nullptr;
    IClipboardAccess *clipboard = nullptr;
};

QString defaultReceivedFilesDirectory();

} // namespace drishti

Q_DECLARE_METATYPE(drishti::ActiveHostSession)
Q_DECLARE_METATYPE(drishti::HostFileOffer)
Q_DECLARE_METATYPE(drishti::ConsentPrompt *)
Q_DECLARE_METATYPE(drishti::HostFileOfferPrompt *)
