#include "core/services/controller_service.h"

#include "core/platform/abstractions.h"
#include "core/protocol/audio_adpcm_codec.h"
#include "core/protocol/guid.h"
#include "core/protocol/rules.h"
#include "core/session/handshake.h"
#include "core/transport/p2p_negotiator.h"
#include "core/transport/relay_client.h"
#include "core/transport/tcp_transport.h"

#include <QCryptographicHash>
#include <algorithm>
#include <cmath>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>

namespace drishti {

namespace {

QString sha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QString filesSignature(const QStringList &files)
{
    return QStringLiteral("f:") + sha256Hex(files.join(QLatin1Char('\n')).toUtf8());
}

bool isValidDeviceId(const QString &deviceId)
{
    if (deviceId.size() != 9) {
        return false;
    }
    for (const QChar ch : deviceId) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
            return false;
        }
    }
    return true;
}

QString uniqueFinalPath(const QString &directory, const QString &rawName)
{
    QString name = FileTransferRules::sanitizeFileName(rawName);
    if (name.isEmpty()) {
        name = QStringLiteral("file");
    }
    const QDir dir(directory);
    QString candidate = dir.filePath(name);
    if (!QFileInfo::exists(candidate)) {
        return candidate;
    }
    const QFileInfo info(name);
    const QString stem = info.completeBaseName().isEmpty() ? name : info.completeBaseName();
    const QString suffix = info.suffix();
    for (int i = 1; i < 100000; ++i) {
        const QString numbered = suffix.isEmpty()
            ? QStringLiteral("%1 (%2)").arg(stem).arg(i)
            : QStringLiteral("%1 (%2).%3").arg(stem).arg(i).arg(suffix);
        candidate = dir.filePath(numbered);
        if (!QFileInfo::exists(candidate)) {
            return candidate;
        }
    }
    return dir.filePath(QStringLiteral("%1-%2").arg(guidKey(newGuid()).left(8), name));
}

QList<DisplayInfo> normalizeDisplays(const QList<DisplayInfo> &raw)
{
    QList<DisplayInfo> displays;
    for (const DisplayInfo &display : raw) {
        if (display.width > 0 && display.height > 0) {
            displays.append(display);
        }
    }
    if (displays.isEmpty()) {
        DisplayInfo fallback;
        fallback.index = 0;
        fallback.name = QStringLiteral("DISPLAY1");
        fallback.width = 1920;
        fallback.height = 1080;
        fallback.primary = true;
        displays.append(fallback);
    }
    std::stable_sort(displays.begin(), displays.end(), [](const DisplayInfo &a, const DisplayInfo &b) {
        if (a.primary != b.primary) {
            return a.primary && !b.primary;
        }
        if (a.x != b.x) {
            return a.x < b.x;
        }
        return a.y < b.y;
    });
    for (int i = 0; i < displays.size(); ++i) {
        displays[i].index = i;
    }
    return displays;
}

} // namespace

ControllerService::ControllerService(const ControllerOptions &options, QObject *parent)
    : QObject(parent)
    , m_options(options)
{
    m_info.viewOnly = false;
    m_clipboardTimer = new QTimer(this);
    m_clipboardTimer->setInterval(700);
    connect(m_clipboardTimer, &QTimer::timeout, this, &ControllerService::onClipboardPoll);
    m_outgoingTimer = new QTimer(this);
    m_outgoingTimer->setInterval(0);
    connect(m_outgoingTimer, &QTimer::timeout, this, &ControllerService::onOutgoingTick);
    m_offerTimer = new QTimer(this);
    m_offerTimer->setInterval(1000);
    connect(m_offerTimer, &QTimer::timeout, this, &ControllerService::onHostOfferTimeout);
}

ControllerService::~ControllerService()
{
    disconnectFromHost();
}

void ControllerService::connectDirect(const QString &host, int port, const QString &secret,
                                      const QString &authMode, bool viewOnly)
{
    disconnectFromHost();
    if (host.trimmed().isEmpty() || port < 1 || port > 65535) {
        fail(QStringLiteral("invalid_address"), QStringLiteral("Enter a valid host address and port."));
        return;
    }
    m_requestedViewOnly = viewOnly;
    m_requestedAuthMode = authMode;
    m_state = State::Connecting;
    emit connecting();
    TcpTransport *transport = TcpTransport::connectToHost(host.trimmed(), port, this);
    m_transport = transport;
    QPointer<ControllerService> self(this);
    connect(transport, &TcpTransport::connected, this, [this, secret, authMode, viewOnly]() {
        beginHandshake(m_transport.data(), secret, authMode, viewOnly);
    });
    connect(transport, &Transport::closed, this, [self](const QString &reason) {
        if (!self || self->m_state == State::Connected) {
            return;
        }
        self->m_state = State::Idle;
        self->cleanupTransport();
        emit self->failed(QStringLiteral("connection_closed"),
                          reason.isEmpty() ? QStringLiteral("The connection was closed.") : reason);
    });
}

void ControllerService::connectRelay(const QString &relayUrl, const QString &targetDeviceId,
                                     const QString &secret, const QString &authMode, bool viewOnly)
{
    disconnectFromHost();
    if (!isValidDeviceId(targetDeviceId)) {
        fail(QStringLiteral("invalid_device_id"), QStringLiteral("Enter a valid 9-digit device ID."));
        return;
    }
    if (m_options.controllerName.trimmed().isEmpty()) {
        m_options.controllerName = QStringLiteral("Controller");
    }
    m_requestedViewOnly = viewOnly;
    m_requestedAuthMode = authMode;
    m_pendingTargetId = targetDeviceId;
    m_relayUrl = relayUrl;
    m_state = State::Connecting;
    emit connecting();
    m_relayClient = new RelayClient(relayUrl, RelayClientRole::Controller, QString(),
                                    m_options.controllerName, QStringLiteral("linux"),
                                    QStringLiteral("0.1.0"), m_options.enableP2P,
                                    m_options.proxyUrl, this);
    QPointer<ControllerService> self(this);
    connect(m_relayClient, &RelayClient::connectFailed, this,
            [this](const QString &code, const QString &message) {
                m_state = State::Idle;
                emit failed(code, message);
            });
    connect(m_relayClient, &RelayClient::connected, this, [this]() {
        if (!m_relayClient) {
            return;
        }
        m_relayClient->openSession(m_pendingTargetId, m_options.controllerName,
                                   m_options.enableP2P);
    });
    connect(m_relayClient, &RelayClient::sessionCreated, this,
            [this, secret, authMode, viewOnly](RelaySessionTransport *relayTransport) {
                if (!relayTransport) {
                    return;
                }
                relayTransport->setParent(this);
                m_state = State::AwaitingHandshake;
                if (m_options.enableP2P && relayTransport->supportsP2P()
                    && relayTransport->udpReflectorPort() > 0) {
                    auto *negotiator = new P2PNegotiator(relayTransport, false,
                                                         QUrl(m_relayUrl),
                                                         relayTransport->udpReflectorPort(),
                                                         m_options.p2pTimeoutMs, this);
                    QPointer<ControllerService> self(this);
                    connect(negotiator, &P2PNegotiator::finished, this,
                            [self, secret, authMode, viewOnly](bool, Transport *result) {
                                if (!self || !result) {
                                    return;
                                }
                                self->beginHandshake(result, secret, authMode, viewOnly);
                            });
                    negotiator->start();
                } else {
                    beginHandshake(relayTransport, secret, authMode, viewOnly);
                }
            });
    connect(m_relayClient, &RelayClient::connectionClosed, this, [this](const QString &reason) {
        if (m_state == State::Connected && m_session) {
            return;
        }
        if (m_state != State::Idle) {
            m_state = State::Idle;
            emit failed(QStringLiteral("relay_closed"), reason);
        }
    });
    m_relayClient->connectController();
}

void ControllerService::beginHandshake(Transport *transport, const QString &secret, const QString &authMode,
                                       bool viewOnly)
{
    if (!transport) {
        return;
    }
    m_transport = transport;
    m_state = State::AwaitingHandshake;
    const QString name = m_options.controllerName.trimmed().isEmpty() ? QStringLiteral("Controller")
                                                                      : m_options.controllerName.trimmed();
    QPointer<ControllerService> self(this);
    SessionHandshake *handshake = SessionHandshake::connectAsController(
        transport, secret, authMode, name, viewOnly, SessionHandshake::kDefaultHandshakeTimeoutMs,
        m_options.approvalTimeoutMs, m_options.enableAudioAdpcm, this);
    connect(handshake, &SessionHandshake::controllerFinished, this,
            [self](const ControllerHandshakeResult &result) {
                if (self && self->m_state == State::AwaitingHandshake) {
                    self->onHandshakeFinished(result);
                }
            });
}

void ControllerService::onHandshakeFinished(const ControllerHandshakeResult &result)
{
    if (!result.success || !result.session) {
        m_state = State::Idle;
        cleanupTransport();
        emit failed(result.errorCode.isEmpty() ? QStringLiteral("handshake_failed") : result.errorCode,
                    result.errorMessage);
        return;
    }
    m_session = result.session;
    m_info = ControllerSessionInfo {};
    m_info.viewOnly = result.viewOnly || m_requestedViewOnly;
    m_info.authMode = m_requestedAuthMode;
    m_info.transportKind = m_session->transportKind();
    m_state = State::Connected;
    m_sessionInfoReceived = false;
    m_supportsClipboard = false;
    connect(m_session.get(), &SecureSession::packetReceived, this, &ControllerService::onSessionPacket);
    connect(m_session.get(), &SecureSession::closed, this, &ControllerService::onSessionClosed);
    if (m_options.clipboard) {
        m_clipboardTimer->start();
    }
}

void ControllerService::cleanupTransport()
{
    m_sessionInfoReceived = false;
    if (m_clipboardTimer) {
        m_clipboardTimer->stop();
    }
    if (m_outgoingTimer) {
        m_outgoingTimer->stop();
    }
    if (m_offerTimer) {
        m_offerTimer->stop();
    }
    if (m_incoming.file && m_incoming.file->isOpen()) {
        m_incoming.file->close();
    }
    m_incoming = IncomingHostFile {};
    if (m_outgoing.file && m_outgoing.file->isOpen()) {
        m_outgoing.file->close();
    }
    m_outgoing = OutgoingFile {};
    m_clipboardFileQueue.clear();
    m_clipboardFileGroup.clear();
    m_hostOffers.clear();
    m_hostClipboardGroups.clear();
    if (m_session) {
        m_session->disconnect(this);
        m_session.reset();
    }
    const QPointer<Transport> transport = m_transport;
    m_transport.clear();
    if (transport) {
        transport->disconnect(this);
        if (transport->isOpen()) {
            transport->close(QStringLiteral("closed"));
        }
        if (transport) {
            transport->deleteLater();
        }
    }
    if (m_relayClient) {
        m_relayClient->disconnect(this);
        m_relayClient->disconnectFromRelay(QStringLiteral("closed"));
        m_relayClient->deleteLater();
        m_relayClient = nullptr;
    }
}

void ControllerService::disconnectFromHost()
{
    const bool wasActive = m_state != State::Idle;
    m_state = State::Idle;
    if (m_session && !m_session->isClosed()) {
        m_session->close(QStringLiteral("disconnect"));
    }
    cleanupTransport();
    if (wasActive) {
        emit closed(QStringLiteral("disconnect"));
    }
}

void ControllerService::fail(const QString &code, const QString &message)
{
    m_state = State::Idle;
    cleanupTransport();
    emit failed(code, message);
}

void ControllerService::onSessionClosed(const QString &reason)
{
    if (m_state == State::Idle) {
        return;
    }
    m_state = State::Idle;
    const QString why = reason.isEmpty() ? QStringLiteral("disconnected") : reason;
    cleanupTransport();
    emit closed(why);
}

bool ControllerService::sendControl(const ControlMessage &message)
{
    if (!m_session || m_session->isClosed()) {
        return false;
    }
    return m_session->sendControl(message);
}

void ControllerService::onSessionPacket(const SessionPacket &packet)
{
    switch (packet.type) {
    case SessionPacket::Type::Control:
        handleControl(packet.controlMessage);
        break;
    case SessionPacket::Type::Video:
        emit videoFrameReceived(packet.videoFrame);
        break;
    case SessionPacket::Type::Audio:
        if (m_info.supportsAudio && AudioRules::isValidChunk(packet.audioData)) {
            emit audioReceived(packet.audioData);
        }
        break;
    case SessionPacket::Type::AudioAdpcm:
        if (m_info.supportsAudio && m_info.supportsAdpcmAudio()) {
            QByteArray pcm;
            if (AudioAdpcmCodec::decodeChunk(packet.audioAdpcmData, pcm)) {
                emit audioReceived(pcm);
            }
        }
        break;
    case SessionPacket::Type::ClipboardText:
        if (m_info.supportsClipboard && !m_info.viewOnly) {
            applyRemoteText(packet.clipboardText);
            emit clipboardTextReceived(packet.clipboardText);
        }
        break;
    case SessionPacket::Type::ClipboardImage:
        if (m_info.supportsClipboard && !m_info.viewOnly) {
            applyRemoteImage(packet.clipboardImage);
            emit clipboardImageReceived(packet.clipboardImage);
        }
        break;
    case SessionPacket::Type::FileChunk:
        if (!m_info.viewOnly) {
            handleFileChunk(packet.fileChunk);
        }
        break;
    case SessionPacket::Type::Invalid:
        break;
    }
}

void ControllerService::handleControl(const ControlMessage &message)
{
    const QString &type = message.type;
    if (type == QLatin1String(ControlTypes::kSessionInfo)) {
        if (m_sessionInfoReceived) {
            const QList<DisplayInfo> displays = normalizeDisplays(message.displays);
            m_info.displays = displays;
            emit displaysChanged(displays);
            return;
        }
        m_sessionInfoReceived = true;
        m_info.hostName = message.hostName;
        m_info.platform = message.platform;
        m_info.version = message.version;
        m_info.displays = normalizeDisplays(message.displays);
        m_info.viewOnly = message.viewOnly || m_requestedViewOnly;
        m_info.supportsClipboard = message.supportsClipboard;
        m_info.supportsFileTransfer = message.supportsFileTransfer;
        m_info.supportsAudio = message.supportsAudio;
        m_info.audioCodec = message.supportsAudio
                && message.audioCodec.compare(QLatin1String(AudioAdpcmCodec::kCodecAdpcm), Qt::CaseInsensitive) == 0
            ? QString::fromLatin1(AudioAdpcmCodec::kCodecAdpcm)
            : QString::fromLatin1(AudioAdpcmCodec::kCodecPcm);
        m_supportsClipboard = message.supportsClipboard;
        if (!m_info.viewOnly && m_supportsClipboard && m_options.clipboard) {
            snapshotLocalClipboard();
        }
        if (m_requestedViewOnly) {
            ControlMessage stream;
            stream.type = QString::fromLatin1(ControlTypes::kSetStream);
            stream.quality = m_options.jpegQuality;
            stream.maxFps = m_options.maxFps;
            stream.scale = m_options.scale;
            sendControl(stream);
        }
        emit connected(m_info);
        emit notice(QStringLiteral("Connected to %1.").arg(m_info.hostName.isEmpty()
                                                               ? QStringLiteral("host")
                                                               : m_info.hostName));
        return;
    }
    if (type == QLatin1String(ControlTypes::kPong)) {
        emit pongReceived(message.id);
        return;
    }
    if (type == QLatin1String(ControlTypes::kChat)) {
        QString normalized;
        QString error;
        if (ChatRules::normalize(message.chatText, normalized, error)) {
            emit chatMessageReceived(normalized);
        }
        return;
    }
    if (type == QLatin1String(ControlTypes::kClipboard)) {
        if (m_info.supportsClipboard && !m_info.viewOnly) {
            applyRemoteText(message.textValue);
            emit clipboardTextReceived(message.textValue);
        }
        return;
    }
    if (type == QLatin1String(ControlTypes::kNotice)) {
        if (!message.message.isEmpty()) {
            emit notice(message.message);
        }
        return;
    }
    if (type == QLatin1String(ControlTypes::kError)) {
        emit notice(message.message.isEmpty() ? QStringLiteral("The host reported an error.")
                                              : message.message);
        return;
    }
    if (type == QLatin1String(ControlTypes::kFileAccept)) {
        if (m_outgoing.active && guidKey(m_outgoing.transferId) == guidKey(message.transferId)) {
            const qint64 offset = qBound<qint64>(0, message.resumeOffset, m_outgoing.fileSize);
            if (!m_outgoing.file->seek(offset)) {
                clearOutgoing(QStringLiteral("Could not seek the file."), false);
                return;
            }
            m_outgoing.offset = offset;
            if (!m_outgoing.paused) {
                m_outgoingTimer->start();
                onOutgoingTick();
            }
        }
        return;
    }
    if (type == QLatin1String(ControlTypes::kFileError)) {
        if (m_outgoing.active && guidKey(m_outgoing.transferId) == guidKey(message.transferId)) {
            clearOutgoing(message.message.isEmpty() ? QStringLiteral("The host rejected the file.")
                                                    : message.message,
                          false);
        }
        return;
    }
    if (type == QLatin1String(ControlTypes::kFileDone)) {
        if (m_outgoing.active && guidKey(m_outgoing.transferId) == guidKey(message.transferId)) {
            clearOutgoing(QString(), true);
        }
        return;
    }
    if (type == QLatin1String(ControlTypes::kHostFileStart)) {
        handleHostFileStart(message);
        return;
    }
    if (type == QLatin1String(ControlTypes::kHostFileComplete)) {
        handleHostFileComplete(message);
        return;
    }
    if (type == QLatin1String(ControlTypes::kHostFileCancel)) {
        handleHostFileCancel(message);
        return;
    }
    if (type == QLatin1String(ControlTypes::kHostFileReject)) {
        finishHostOffer(message.transferId, false, message.message);
        return;
    }
    if (type == QLatin1String(ControlTypes::kHostFileError)) {
        if (m_incoming.active && m_incoming.transferId == canonicalGuid(message.transferId)) {
            failIncomingHostFile(message.message.isEmpty() ? QStringLiteral("This PC could not save the file.")
                                                           : message.message,
                                  false);
        }
        finishHostOffer(message.transferId, false, message.message);
        return;
    }
}

// ---- Input ----

bool ControllerService::sendMouseMove(double nx, double ny)
{
    if (m_info.viewOnly || !m_session || !std::isfinite(nx) || !std::isfinite(ny) || nx < 0.0 || nx > 1.0
        || ny < 0.0 || ny > 1.0) {
        return false;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kMouseMove);
    msg.nx = nx;
    msg.ny = ny;
    return sendControl(msg);
}

bool ControllerService::sendMouseButton(const QString &button, bool down, double nx, double ny)
{
    if (m_info.viewOnly || !m_session || !std::isfinite(nx) || !std::isfinite(ny) || nx < 0.0 || nx > 1.0
        || ny < 0.0 || ny > 1.0) {
        return false;
    }
    if (button != QLatin1String(MouseButtons::kLeft) && button != QLatin1String(MouseButtons::kRight)
        && button != QLatin1String(MouseButtons::kMiddle)) {
        return false;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kMouseButton);
    msg.button = button;
    msg.down = down;
    msg.nx = nx;
    msg.ny = ny;
    return sendControl(msg);
}

bool ControllerService::sendMouseWheel(int delta)
{
    if (m_info.viewOnly || !m_session || delta == 0 || (delta % 120) != 0) {
        return false;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kMouseWheel);
    msg.delta = delta;
    return sendControl(msg);
}

bool ControllerService::sendKey(int vk, bool down, bool extended)
{
    if (m_info.viewOnly || !m_session || vk <= 0 || vk >= 256) {
        return false;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kKey);
    msg.vk = vk;
    msg.down = down;
    msg.extended = extended;
    return sendControl(msg);
}

bool ControllerService::sendText(const QString &value)
{
    if (m_info.viewOnly || !m_session || value.isEmpty() || value.size() > 4096) {
        return false;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kText);
    msg.textValue = value;
    return sendControl(msg);
}

void ControllerService::selectDisplay(int index)
{
    if (!m_session || index < 0 || index >= m_info.displays.size()) {
        return;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kSelectDisplay);
    msg.display = index;
    sendControl(msg);
}

void ControllerService::setStreamSettings(int quality, int maxFps, double scale, bool paused)
{
    if (!m_session) {
        return;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kSetStream);
    msg.quality = qBound(30, quality, 95);
    msg.maxFps = qBound(5, maxFps, 30);
    msg.scale = qBound(0.25, scale, 1.0);
    msg.paused = paused;
    sendControl(msg);
}

bool ControllerService::sendPing(int id)
{
    if (!m_session || m_session->isClosed()) {
        return false;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kPing);
    msg.id = id;
    msg.timestampMs = QDateTime::currentMSecsSinceEpoch();
    return sendControl(msg);
}

// ---- Clipboard ----

void ControllerService::applyRemoteText(const QString &text)
{
    m_lastClipSignature = QStringLiteral("t:") + sha256Hex(text.toUtf8());
    if (m_options.clipboard) {
        m_options.clipboard->setText(text);
    }
}

void ControllerService::applyRemoteImage(const QByteArray &png)
{
    m_lastClipSignature = QStringLiteral("i:") + sha256Hex(png);
    if (m_options.clipboard) {
        m_options.clipboard->setImagePng(png);
    }
}

void ControllerService::applyRemoteFiles(const QStringList &paths)
{
    if (paths.isEmpty()) {
        return;
    }
    m_lastClipSignature = filesSignature(paths);
    if (m_options.clipboard) {
        m_options.clipboard->setFiles(paths);
    }
}

void ControllerService::snapshotLocalClipboard()
{
    if (!m_options.clipboard) {
        return;
    }
    const QStringList files = m_options.clipboard->files();
    if (!files.isEmpty()) {
        m_lastClipSignature = filesSignature(files);
        return;
    }
    const QByteArray png = m_options.clipboard->imagePng();
    if (!png.isEmpty() && ClipboardRules::isValidImage(png)) {
        m_lastClipSignature = QStringLiteral("i:") + sha256Hex(png);
        return;
    }
    const QString text = m_options.clipboard->text();
    if (!text.isEmpty() && text.size() <= 1024 * 1024) {
        m_lastClipSignature = QStringLiteral("t:") + sha256Hex(text.toUtf8());
    }
}

void ControllerService::markLocalClipboardText(const QString &text)
{
    if (text.isEmpty() || text.size() > 1024 * 1024) {
        return;
    }
    m_lastClipSignature = QStringLiteral("t:") + sha256Hex(text.toUtf8());
}

void ControllerService::pollClipboardNow()
{
    if (m_requestedViewOnly || m_info.viewOnly || !m_session || !m_supportsClipboard || !m_options.clipboard) {
        return;
    }
    const QStringList files = m_options.clipboard->files();
    if (!files.isEmpty()) {
        for (const QString &path : files) {
            const QFileInfo info(path);
            if (!info.exists() || !info.isFile() || info.size() < 0) {
                return;
            }
        }
        const QString signature = filesSignature(files);
        if (signature == m_lastClipSignature) {
            return;
        }
        if (m_outgoing.active || !m_clipboardFileQueue.isEmpty()) {
            // Retry on the next poll once the current file transfer finishes.
            return;
        }
        m_lastClipSignature = signature;
        if (!m_info.supportsFileTransfer) {
            emit notice(QStringLiteral("Clipboard files were not sent: file transfer is unavailable."));
            return;
        }
        QString error;
        if (!sendClipboardFiles(files, &error)) {
            emit notice(error.isEmpty() ? QStringLiteral("Clipboard files could not be sent.")
                                        : QStringLiteral("Clipboard files were not sent: %1").arg(error));
        }
        return;
    }
    const QByteArray png = m_options.clipboard->imagePng();
    if (!png.isEmpty() && ClipboardRules::isValidImage(png)) {
        const QString signature = QStringLiteral("i:") + sha256Hex(png);
        if (signature != m_lastClipSignature) {
            m_lastClipSignature = signature;
            m_session->sendClipboardImage(png);
        }
        return;
    }
    const QString text = m_options.clipboard->text();
    if (!text.isEmpty() && text.size() <= 1024 * 1024) {
        const QString signature = QStringLiteral("t:") + sha256Hex(text.toUtf8());
        if (signature != m_lastClipSignature) {
            m_lastClipSignature = signature;
            ControlMessage msg;
            msg.type = QString::fromLatin1(ControlTypes::kClipboardSet);
            msg.textValue = text;
            sendControl(msg);
        }
    }
}

void ControllerService::onClipboardPoll()
{
    pollClipboardNow();
}

void ControllerService::requestClipboard()
{
    if (m_info.viewOnly || !m_supportsClipboard || !m_session) {
        return;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kClipboardGet);
    sendControl(msg);
}

bool ControllerService::sendClipboardText(const QString &text)
{
    if (m_info.viewOnly || !m_supportsClipboard || !m_session || text.size() > 1024 * 1024) {
        return false;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kClipboardSet);
    msg.textValue = text;
    return sendControl(msg);
}

bool ControllerService::sendClipboardImage(const QByteArray &png)
{
    if (m_info.viewOnly || !m_supportsClipboard || !m_session || !ClipboardRules::isValidImage(png)) {
        return false;
    }
    return m_session->sendClipboardImage(png);
}

// ---- Chat ----

bool ControllerService::sendChat(const QString &raw, QString *error)
{
    // Chat stays available in view-only sessions because it does not control the remote PC.
    if (!m_session || m_session->isClosed()) {
        if (error) {
            *error = QStringLiteral("The session is closed.");
        }
        return false;
    }
    QString message;
    QString err;
    if (!ChatRules::normalize(raw, message, err)) {
        if (error) {
            *error = err;
        }
        return false;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kChat);
    msg.chatText = message;
    if (!sendControl(msg)) {
        if (error) {
            *error = QStringLiteral("The chat message could not be sent.");
        }
        return false;
    }
    return true;
}

// ---- File send (controller -> host) ----

bool ControllerService::sendFile(const QString &filePath, QString *error)
{
    if (m_info.viewOnly) {
        if (error) {
            *error = QStringLiteral("File transfer is disabled in view-only sessions.");
        }
        return false;
    }
    if (!m_session || m_session->isClosed()) {
        if (error) {
            *error = QStringLiteral("The session is closed.");
        }
        return false;
    }
    if (m_outgoing.active || !m_clipboardFileQueue.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Another file transfer is already active.");
        }
        return false;
    }
    return sendFileInternal(filePath, QString(), false, error);
}

bool ControllerService::sendClipboardFiles(const QStringList &files, QString *error)
{
    if (m_info.viewOnly) {
        if (error) {
            *error = QStringLiteral("File transfer is disabled in view-only sessions.");
        }
        return false;
    }
    if (!m_session || m_session->isClosed()) {
        if (error) {
            *error = QStringLiteral("The session is closed.");
        }
        return false;
    }
    if (m_outgoing.active || !m_clipboardFileQueue.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Another file transfer is already active.");
        }
        return false;
    }
    if (files.isEmpty() || files.size() > ClipboardRules::kMaxFiles) {
        if (error) {
            *error = QStringLiteral("Clipboard sync supports at most %1 files at a time.")
                         .arg(ClipboardRules::kMaxFiles);
        }
        return false;
    }
    QStringList valid;
    qint64 total = 0;
    for (const QString &path : files) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile()) {
            continue;
        }
        if (info.size() > ClipboardRules::kMaxFileBytes) {
            if (error) {
                *error = QStringLiteral("Clipboard files are limited to %1 MiB each.")
                             .arg(ClipboardRules::kMaxFileBytes / (1024 * 1024));
            }
            return false;
        }
        total += info.size();
        if (total > ClipboardRules::kMaxFilesTotalBytes) {
            if (error) {
                *error = QStringLiteral("Clipboard files are limited to %1 MiB in total.")
                             .arg(ClipboardRules::kMaxFilesTotalBytes / (1024 * 1024));
            }
            return false;
        }
        valid.append(path);
    }
    if (valid.isEmpty()) {
        if (error) {
            *error = QStringLiteral("The clipboard files are no longer available.");
        }
        return false;
    }
    m_clipboardFileGroup = newGuid();
    m_clipboardFileQueue = valid;
    if (!startNextClipboardFile(error)) {
        m_clipboardFileQueue.clear();
        m_clipboardFileGroup.clear();
        return false;
    }
    return true;
}

bool ControllerService::setFileSendPaused(bool paused)
{
    if (!m_outgoing.active || m_outgoing.clipboardBatch) {
        return false;
    }
    if (m_outgoing.paused == paused) {
        return true;
    }
    m_outgoing.paused = paused;
    if (paused) {
        m_outgoingTimer->stop();
    } else if (!m_session || m_session->isClosed()) {
        return false;
    } else if (m_outgoing.offset < m_outgoing.fileSize) {
        m_outgoingTimer->start();
        onOutgoingTick();
    }
    return true;
}

bool ControllerService::isFileSendPaused() const
{
    return m_outgoing.active && m_outgoing.paused;
}

bool ControllerService::cancelFileSend(QString *error)
{
    if (!m_outgoing.active) {
        if (error) {
            *error = QStringLiteral("No file transfer is active.");
        }
        return false;
    }
    ControlMessage cancel;
    cancel.type = QString::fromLatin1(ControlTypes::kFileCancel);
    cancel.transferId = m_outgoing.transferId;
    sendControl(cancel);
    const bool clipboardBatch = m_outgoing.clipboardBatch;
    if (clipboardBatch) {
        m_clipboardFileQueue.clear();
        m_clipboardFileGroup.clear();
        clearOutgoing(QStringLiteral("File transfer canceled."), false);
        return true;
    }
    clearOutgoing(QStringLiteral("Transfer canceled."), false);
    return true;
}

bool ControllerService::startNextClipboardFile(QString *error)
{
    if (m_clipboardFileQueue.isEmpty()) {
        m_clipboardFileGroup.clear();
        return true;
    }
    const QString path = m_clipboardFileQueue.takeFirst();
    const bool last = m_clipboardFileQueue.isEmpty();
    if (!sendFileInternal(path, m_clipboardFileGroup, last, error)) {
        m_clipboardFileQueue.clear();
        m_clipboardFileGroup.clear();
        return false;
    }
    return true;
}

bool ControllerService::sendFileInternal(const QString &filePath, const QString &clipboardGroup,
                                         bool clipboardLast, QString *error)
{
    const bool clipboardBatch = !clipboardGroup.isEmpty();
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        if (error) {
            *error = QStringLiteral("The file does not exist.");
        }
        return false;
    }
    const qint64 maxSize = clipboardBatch ? ClipboardRules::kMaxFileBytes : FileTransferRules::kMaxFileSize;
    if (info.size() > maxSize) {
        if (error) {
            *error = clipboardBatch
                ? QStringLiteral("Clipboard files are limited to %1 MiB each.")
                      .arg(ClipboardRules::kMaxFileBytes / (1024 * 1024))
                : QStringLiteral("File exceeds the 2 GiB transfer limit.");
        }
        return false;
    }
    auto file = std::make_unique<QFile>(filePath);
    if (!file->open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("The file could not be opened.");
        }
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file->atEnd()) {
        const QByteArray chunk = file->read(64 * 1024);
        if (chunk.isEmpty() && file->error() != QFileDevice::NoError) {
            if (error) {
                *error = QStringLiteral("The file could not be read.");
            }
            return false;
        }
        hash.addData(chunk);
    }
    file->seek(0);

    OutgoingFile outgoing;
    outgoing.active = true;
    outgoing.clipboardBatch = clipboardBatch;
    outgoing.clipboardGroup = clipboardGroup;
    outgoing.clipboardLast = clipboardLast;
    outgoing.transferId = newGuid();
    outgoing.transferIdWire = guidToWireBytes(outgoing.transferId);
    outgoing.fileName = info.fileName();
    outgoing.fileSize = info.size();
    outgoing.file = std::move(file);

    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kFileStart);
    msg.transferId = outgoing.transferId;
    msg.fileName = outgoing.fileName;
    msg.fileSize = outgoing.fileSize;
    msg.resumeKey = QString::fromLatin1(hash.result().toHex());
    if (clipboardBatch) {
        msg.clipboardGroup = clipboardGroup;
        msg.clipboardLast = clipboardLast;
    }
    if (!sendControl(msg)) {
        const QString message = QStringLiteral("The connection was lost.");
        if (error) {
            *error = message;
        }
        if (!clipboardBatch) {
            emit fileSendFinished(outgoing.fileName, false, message);
        }
        return false;
    }
    m_outgoing = std::move(outgoing);
    return true;
}

void ControllerService::onOutgoingTick()
{
    if (!m_outgoing.active || m_outgoing.paused || !m_session || m_session->isClosed()) {
        return;
    }
    for (int i = 0; i < 16; ++i) {
        if (m_outgoing.offset >= m_outgoing.fileSize) {
            break;
        }
        const QByteArray data = m_outgoing.file->read(FileTransferRules::kChunkSize);
        if (data.isEmpty()) {
            clearOutgoing(QStringLiteral("The file could not be read."), false);
            return;
        }
        FileChunkPacket chunk;
        chunk.transferId = m_outgoing.transferIdWire;
        chunk.offset = m_outgoing.offset;
        chunk.data = data;
        if (!m_session->sendFileChunk(chunk)) {
            clearOutgoing(QStringLiteral("The connection was lost."), false);
            return;
        }
        m_outgoing.offset += data.size();
        if (!m_outgoing.clipboardBatch) {
            emit fileSendProgress(m_outgoing.transferId, m_outgoing.offset, m_outgoing.fileSize);
        }
    }
    if (m_outgoing.offset >= m_outgoing.fileSize) {
        m_outgoingTimer->stop();
        ControlMessage complete;
        complete.type = QString::fromLatin1(ControlTypes::kFileComplete);
        complete.transferId = m_outgoing.transferId;
        complete.fileSize = m_outgoing.fileSize;
        if (!sendControl(complete)) {
            clearOutgoing(QStringLiteral("The connection was lost."), false);
        }
    }
}

void ControllerService::clearOutgoing(const QString &message, bool ok)
{
    if (!m_outgoing.active) {
        return;
    }
    const QString name = m_outgoing.fileName;
    const bool clipboardBatch = m_outgoing.clipboardBatch;
    if (m_outgoing.file && m_outgoing.file->isOpen()) {
        m_outgoing.file->close();
    }
    m_outgoingTimer->stop();
    m_outgoing = OutgoingFile {};
    if (clipboardBatch) {
        if (ok) {
            QString error;
            if (!startNextClipboardFile(&error)) {
                emit notice(error.isEmpty() ? QStringLiteral("Clipboard files could not be sent.")
                                            : QStringLiteral("Clipboard files were not sent: %1").arg(error));
            }
        } else {
            m_clipboardFileQueue.clear();
            m_clipboardFileGroup.clear();
            emit notice(message.isEmpty() ? QStringLiteral("Clipboard files were not sent.")
                                          : QStringLiteral("Clipboard files were not sent: %1").arg(message));
        }
        return;
    }
    emit fileSendFinished(name, ok, message);
}

// ---- Receiver: host -> controller offers and incoming files ----

QString ControllerService::receiveDirectory() const
{
    const QString configured = m_options.receivedFilesDirectory.trimmed();
    if (!configured.isEmpty()) {
        return configured;
    }
    return defaultReceivedFilesDirectory();
}

QString ControllerService::partialDirectory() const
{
    return QDir(receiveDirectory()).filePath(QStringLiteral(".drishti-partials"));
}

bool ControllerService::startIncomingHostFile(const HostFileOffer &offer, bool clipboardBatch,
                                              bool clipboardLast, const QString &clipboardGroup,
                                              QString *error)
{
    if (m_incoming.active) {
        if (error) {
            *error = QStringLiteral("Another file transfer is already active.");
        }
        return false;
    }
    const QString receiveDir = receiveDirectory();
    if (!QDir().mkpath(receiveDir)) {
        if (error) {
            *error = QStringLiteral("Could not create the receive folder.");
        }
        return false;
    }
    IncomingHostFile incoming;
    incoming.active = true;
    incoming.transferId = offer.transferId;
    incoming.fileName = offer.fileName;
    incoming.expectedSize = offer.fileSize;
    incoming.clipboardBatch = clipboardBatch;
    incoming.clipboardGroup = clipboardGroup;
    incoming.clipboardLast = clipboardLast;
    incoming.file = std::make_unique<QFile>();
    const QString partialDir = partialDirectory();
    QDir().mkpath(partialDir);
    incoming.resumeKey = sha256Hex(offer.fileName.toUtf8() + QByteArray::number(offer.fileSize));
    incoming.partialPath = QDir(partialDir).filePath(incoming.resumeKey + QStringLiteral(".part"));
    incoming.file->setFileName(incoming.partialPath);
    if (!incoming.file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = QStringLiteral("Could not create the partial file.");
        }
        return false;
    }
    m_incoming = std::move(incoming);
    ControlMessage acceptMsg;
    acceptMsg.type = QString::fromLatin1(ControlTypes::kHostFileAccept);
    acceptMsg.transferId = m_incoming.transferId;
    acceptMsg.resumeOffset = 0;
    if (!sendControl(acceptMsg)) {
        clearIncoming();
        if (error) {
            *error = QStringLiteral("The connection was lost.");
        }
        return false;
    }
    if (!clipboardBatch) {
        emit hostFileProgress(m_incoming.transferId, m_incoming.fileName, 0, m_incoming.expectedSize, false);
    }
    return true;
}

bool ControllerService::isHex64(const QString &value)
{
    if (value.size() != 64) {
        return false;
    }
    for (const QChar ch : value) {
        const ushort c = ch.unicode();
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!ok) {
            return false;
        }
    }
    return true;
}

QList<HostFileOffer> ControllerService::pendingHostFileOffers() const
{
    QList<HostFileOffer> result;
    for (const PendingHostOffer &pending : m_hostOffers) {
        result.append(pending.offer);
    }
    return result;
}

void ControllerService::handleHostFileStart(const ControlMessage &message)
{
    if (m_info.viewOnly) {
        ControlMessage reject;
        reject.type = QString::fromLatin1(ControlTypes::kHostFileReject);
        reject.transferId = message.transferId;
        reject.message = QStringLiteral("File transfer is disabled in view-only sessions.");
        sendControl(reject);
        return;
    }
    const QString transferId = canonicalGuid(message.transferId);
    const QString fileName = FileTransferRules::sanitizeFileName(message.fileName);
    if (transferId.isEmpty() || fileName.isEmpty() || message.fileSize < 0
        || message.fileSize > FileTransferRules::kMaxFileSize) {
        ControlMessage reject;
        reject.type = QString::fromLatin1(ControlTypes::kHostFileReject);
        reject.transferId = message.transferId;
        reject.message = QStringLiteral("The host offered an invalid file.");
        sendControl(reject);
        return;
    }
    if (!message.clipboardGroup.trimmed().isEmpty()) {
        const QString group = canonicalGuid(message.clipboardGroup);
        QString error;
        if (group.isEmpty()) {
            error = QStringLiteral("The clipboard file group is not valid.");
        } else if (message.fileSize > ClipboardRules::kMaxFileBytes) {
            error = QStringLiteral("Clipboard sync skips files larger than %1 MiB.")
                        .arg(ClipboardRules::kMaxFileBytes / (1024 * 1024));
        } else {
            const HostClipboardGroup batch = m_hostClipboardGroups.value(group);
            if (batch.paths.size() + 1 > ClipboardRules::kMaxFiles) {
                error = QStringLiteral("Clipboard sync supports at most %1 files at a time.")
                            .arg(ClipboardRules::kMaxFiles);
            } else if (batch.totalBytes + message.fileSize > ClipboardRules::kMaxFilesTotalBytes) {
                error = QStringLiteral("Clipboard sync skips more than %1 MiB of files at a time.")
                            .arg(ClipboardRules::kMaxFilesTotalBytes / (1024 * 1024));
            } else if (m_incoming.active || !m_hostOffers.isEmpty()) {
                error = QStringLiteral("Another file transfer is in progress.");
            }
        }
        if (!error.isEmpty()) {
            ControlMessage reject;
            reject.type = QString::fromLatin1(ControlTypes::kHostFileReject);
            reject.transferId = message.transferId;
            reject.message = error;
            sendControl(reject);
            return;
        }
        HostFileOffer offer;
        offer.transferId = transferId;
        offer.fileName = fileName;
        offer.fileSize = message.fileSize;
        // Clipboard file batches are accepted automatically after the limits above are checked.
        if (!startIncomingHostFile(offer, true, message.clipboardLast, group, &error) && !error.isEmpty()) {
            ControlMessage reject;
            reject.type = QString::fromLatin1(ControlTypes::kHostFileReject);
            reject.transferId = message.transferId;
            reject.message = error;
            sendControl(reject);
        }
        return;
    }
    PendingHostOffer pending;
    pending.offer.sessionId.clear();
    pending.offer.transferId = transferId;
    pending.offer.fileName = fileName;
    pending.offer.fileSize = message.fileSize;
    pending.offer.resumeOffset = 0;
    pending.expiresAtUtc = QDateTime::currentDateTimeUtc().addSecs(60);
    m_hostOffers.append(pending);
    if (!m_offerTimer->isActive()) {
        m_offerTimer->start();
    }
    emit hostFileOffersChanged();
    emit hostFileOfferReceived(pending.offer);
}

void ControllerService::finishHostOffer(const QString &transferId, bool accepted, const QString &message)
{
    const QString key = guidKey(canonicalGuid(transferId));
    bool removed = false;
    for (int i = m_hostOffers.size() - 1; i >= 0; --i) {
        if (guidKey(m_hostOffers.at(i).offer.transferId) == key) {
            m_hostOffers.removeAt(i);
            removed = true;
        }
    }
    if (!removed) {
        return;
    }
    if (!accepted && !message.isEmpty()) {
        emit notice(message);
    }
    if (m_hostOffers.isEmpty()) {
        m_offerTimer->stop();
    }
    emit hostFileOffersChanged();
}

void ControllerService::onHostOfferTimeout()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (int i = m_hostOffers.size() - 1; i >= 0; --i) {
        if (now >= m_hostOffers.at(i).expiresAtUtc) {
            const QString transferId = m_hostOffers.at(i).offer.transferId;
            ControlMessage reject;
            reject.type = QString::fromLatin1(ControlTypes::kHostFileReject);
            reject.transferId = transferId;
            reject.message = QStringLiteral("The offer expired.");
            sendControl(reject);
            m_hostOffers.removeAt(i);
            emit hostFileOffersChanged();
        }
    }
    if (m_hostOffers.isEmpty()) {
        m_offerTimer->stop();
    }
}

bool ControllerService::respondToHostFileOffer(const QString &transferId, bool accept, QString *error)
{
    if (!m_session || m_session->isClosed()) {
        if (error) {
            *error = QStringLiteral("The session is closed.");
        }
        return false;
    }
    if (m_info.viewOnly && accept) {
        if (error) {
            *error = QStringLiteral("File transfer is disabled in view-only sessions.");
        }
        return false;
    }
    const QString key = guidKey(canonicalGuid(transferId));
    int index = -1;
    for (int i = 0; i < m_hostOffers.size(); ++i) {
        if (guidKey(m_hostOffers.at(i).offer.transferId) == key) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        if (error) {
            *error = QStringLiteral("That file offer is no longer available.");
        }
        return false;
    }
    const HostFileOffer offer = m_hostOffers.takeAt(index).offer;
    if (m_hostOffers.isEmpty()) {
        m_offerTimer->stop();
    }
    if (!accept) {
        ControlMessage reject;
        reject.type = QString::fromLatin1(ControlTypes::kHostFileReject);
        reject.transferId = offer.transferId;
        reject.message = QStringLiteral("The file offer was declined.");
        sendControl(reject);
        emit hostFileOffersChanged();
        return true;
    }
    if (!startIncomingHostFile(offer, false, false, QString(), error)) {
        emit hostFileOffersChanged();
        return false;
    }
    emit hostFileOffersChanged();
    return true;
}

void ControllerService::handleFileChunk(const FileChunkPacket &chunk)
{
    if (!m_incoming.active) {
        return;
    }
    const QString key = canonicalGuid(guidFromWireBytes(chunk.transferId));
    if (key != m_incoming.transferId) {
        return;
    }
    if (chunk.offset != m_incoming.bytesWritten || chunk.data.isEmpty()
        || chunk.data.size() > FileTransferRules::kChunkSize
        || m_incoming.bytesWritten + chunk.data.size() > m_incoming.expectedSize) {
        const QString message = QStringLiteral("Invalid file chunk.");
        ControlMessage err;
        err.type = QString::fromLatin1(ControlTypes::kHostFileError);
        err.transferId = m_incoming.transferId;
        err.message = message;
        sendControl(err);
        failIncomingHostFile(message, false);
        return;
    }
    if (m_incoming.file->write(chunk.data) != chunk.data.size()) {
        const QString message = QStringLiteral("This PC could not save the file.");
        ControlMessage err;
        err.type = QString::fromLatin1(ControlTypes::kHostFileError);
        err.transferId = m_incoming.transferId;
        err.message = message;
        sendControl(err);
        failIncomingHostFile(message, false);
        return;
    }
    m_incoming.bytesWritten += chunk.data.size();
    if (!m_incoming.clipboardBatch) {
        emit hostFileProgress(m_incoming.transferId, m_incoming.fileName, m_incoming.bytesWritten,
                              m_incoming.expectedSize, false);
    }
}

void ControllerService::handleHostFileComplete(const ControlMessage &message)
{
    if (!m_incoming.active || canonicalGuid(message.transferId) != m_incoming.transferId) {
        return;
    }
    if (m_incoming.bytesWritten != m_incoming.expectedSize) {
        const QString message = QStringLiteral("The received file was incomplete.");
        ControlMessage err;
        err.type = QString::fromLatin1(ControlTypes::kHostFileError);
        err.transferId = m_incoming.transferId;
        err.message = QStringLiteral("File size did not match the announcement.");
        sendControl(err);
        failIncomingHostFile(message, false);
        return;
    }
    m_incoming.file->flush();
    m_incoming.file->close();
    const QString finalPath = uniqueFinalPath(receiveDirectory(), m_incoming.fileName);
    if (!QFile::rename(m_incoming.partialPath, finalPath)) {
        const QString message = QStringLiteral("This PC could not finish saving the file.");
        ControlMessage err;
        err.type = QString::fromLatin1(ControlTypes::kHostFileError);
        err.transferId = m_incoming.transferId;
        err.message = message;
        sendControl(err);
        failIncomingHostFile(message, false);
        return;
    }
    const QString transferId = m_incoming.transferId;
    const QString incomingName = m_incoming.fileName;
    const bool clipboardBatch = m_incoming.clipboardBatch;
    const bool clipboardLast = m_incoming.clipboardLast;
    const QString clipboardGroup = m_incoming.clipboardGroup;
    qint64 incomingSize = m_incoming.expectedSize;
    QStringList clipboardFiles;
    if (clipboardBatch) {
        HostClipboardGroup &batch = m_hostClipboardGroups[clipboardGroup];
        batch.paths.append(finalPath);
        batch.totalBytes += incomingSize;
        if (clipboardLast) {
            clipboardFiles = batch.paths;
            m_hostClipboardGroups.remove(clipboardGroup);
        }
    }
    m_incoming = IncomingHostFile {};
    ControlMessage done;
    done.type = QString::fromLatin1(ControlTypes::kHostFileDone);
    done.transferId = transferId;
    done.fileName = QFileInfo(finalPath).fileName();
    sendControl(done);
    if (clipboardBatch) {
        if (!clipboardFiles.isEmpty()) {
            applyRemoteFiles(clipboardFiles);
            emit clipboardFilesReceived(clipboardFiles);
        }
    } else {
        emit hostFileProgress(transferId, incomingName, incomingSize, incomingSize, false);
        emit fileReceived(finalPath);
        emit hostFileReceiveFinished(transferId, QFileInfo(finalPath).fileName(), finalPath, true, false,
                                     QString());
    }
}

void ControllerService::handleHostFileCancel(const ControlMessage &message)
{
    if (m_incoming.active && canonicalGuid(message.transferId) == m_incoming.transferId) {
        failIncomingHostFile(message.message.isEmpty() ? QStringLiteral("The file transfer was canceled.")
                                                        : message.message,
                             true);
    }
    finishHostOffer(message.transferId, false, message.message);
}

void ControllerService::clearIncoming()
{
    if (!m_incoming.active) {
        return;
    }
    if (m_incoming.clipboardBatch && !m_incoming.clipboardGroup.isEmpty()) {
        m_hostClipboardGroups.remove(m_incoming.clipboardGroup);
    }
    if (m_incoming.file && m_incoming.file->isOpen()) {
        m_incoming.file->close();
    }
    if (!m_incoming.partialPath.isEmpty()) {
        QFile::remove(m_incoming.partialPath);
    }
    m_incoming = IncomingHostFile {};
}

void ControllerService::failIncomingHostFile(const QString &message, bool canceled)
{
    if (!m_incoming.active) {
        return;
    }
    const QString transferId = m_incoming.transferId;
    const QString fileName = m_incoming.fileName;
    const bool clipboardBatch = m_incoming.clipboardBatch;
    clearIncoming();
    if (!clipboardBatch) {
        emit hostFileReceiveFinished(transferId, fileName, QString(), false, canceled, message);
    }
}

} // namespace drishti
