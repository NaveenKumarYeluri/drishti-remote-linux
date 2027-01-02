#include "core/services/host_session_runner.h"

#include "core/platform/abstractions.h"
#include "core/protocol/audio_adpcm_codec.h"
#include "core/protocol/guid.h"
#include "core/protocol/rules.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QRunnable>

namespace drishti {

namespace {

QString sha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QString textSignature(const QString &text)
{
    return QStringLiteral("t:") + sha256Hex(text.toUtf8());
}

QString imageSignature(const QByteArray &png)
{
    return QStringLiteral("i:") + sha256Hex(png);
}

QString filesSignature(const QStringList &files)
{
    return QStringLiteral("f:") + sha256Hex(files.join(QLatin1Char('\n')).toUtf8());
}

DisplayInfo fallbackDisplay()
{
    DisplayInfo display;
    display.index = 0;
    display.name = QStringLiteral("DISPLAY1");
    display.width = 1920;
    display.height = 1080;
    display.primary = true;
    return display;
}

bool displaysEqual(const QList<DisplayInfo> &first, const QList<DisplayInfo> &second)
{
    if (first.size() != second.size()) {
        return false;
    }
    for (int i = 0; i < first.size(); ++i) {
        const DisplayInfo &a = first.at(i);
        const DisplayInfo &b = second.at(i);
        if (a.index != b.index || a.name != b.name || a.x != b.x || a.y != b.y || a.width != b.width
            || a.height != b.height || a.primary != b.primary) {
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

bool isHex64(const QString &value)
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

class CaptureTask : public QRunnable {
public:
    using Complete = std::function<void(bool, CapturedScreen)>;

    CaptureTask(IScreenCapture *screen, DisplayInfo display, int quality, double scale, Complete complete)
        : m_screen(screen)
        , m_display(std::move(display))
        , m_quality(quality)
        , m_scale(scale)
        , m_complete(std::move(complete))
    {
    }

    void run() override
    {
        CapturedScreen captured;
        const bool ok = m_screen && m_screen->capture(m_display, m_quality, m_scale, true, captured)
                        && !captured.jpeg.isEmpty();
        if (m_complete) {
            m_complete(ok, std::move(captured));
        }
    }

private:
    IScreenCapture *m_screen = nullptr;
    DisplayInfo m_display;
    int m_quality = 72;
    double m_scale = 1.0;
    Complete m_complete;
};

} // namespace

HostSessionRunner::HostSessionRunner(const HostSessionContext &context,
                                     std::shared_ptr<SecureSession> session, const HostOptions &options,
                                     std::unique_ptr<IAudioCapture> audioCapture, QObject *parent)
    : QObject(parent)
    , m_context(context)
    , m_session(std::move(session))
    , m_options(options)
    , m_quality(qBound(30, options.defaultJpegQuality, 95))
    , m_maxFps(qBound(5, options.defaultMaxFps, 30))
    , m_scale(qBound(0.25, options.defaultScale, 1.0))
    , m_audioCapture(std::move(audioCapture))
{
    if (m_session) {
        connect(m_session.get(), &SecureSession::packetReceived, this, &HostSessionRunner::onPacket);
        connect(m_session.get(), &SecureSession::closed, this, &HostSessionRunner::onSessionClosed);
    }
    m_videoTimer = new QTimer(this);
    connect(m_videoTimer, &QTimer::timeout, this, &HostSessionRunner::onVideoTick);
    m_capturePool = new QThreadPool(this);
    m_capturePool->setMaxThreadCount(1);
    m_clipboardTimer = new QTimer(this);
    m_clipboardTimer->setInterval(700);
    connect(m_clipboardTimer, &QTimer::timeout, this, &HostSessionRunner::onClipboardPoll);
    m_outgoingTimer = new QTimer(this);
    m_outgoingTimer->setInterval(0);
    connect(m_outgoingTimer, &QTimer::timeout, this, &HostSessionRunner::onOutgoingTick);
    m_audioTimer = new QTimer(this);
    m_audioTimer->setInterval(20);
    connect(m_audioTimer, &QTimer::timeout, this, &HostSessionRunner::onAudioTick);
}

HostSessionRunner::~HostSessionRunner()
{
    cancelCapture();
    stopAudioCapture();
    if (m_incoming.file && m_incoming.file->isOpen()) {
        m_incoming.file->close();
    }
    if (m_outgoing.file && m_outgoing.file->isOpen()) {
        m_outgoing.file->close();
    }
}

void HostSessionRunner::start()
{
    if (m_closed || !m_session) {
        return;
    }
    m_displays = QList<DisplayInfo>();
    if (m_options.screen) {
        try {
            m_displays = m_options.screen->displays();
        } catch (...) {
            m_displays = QList<DisplayInfo>();
        }
    }
    if (m_displays.isEmpty()) {
        m_displays.append(fallbackDisplay());
    }
    m_displayIndex = 0;
    for (int i = 0; i < m_displays.size(); ++i) {
        if (m_displays.at(i).primary) {
            m_displayIndex = i;
            break;
        }
    }
    m_lastDisplayRefreshMs = QDateTime::currentMSecsSinceEpoch();
    m_supportsClipboard = m_options.clipboard != nullptr;
    m_supportsFileTransfer = true;

    if (m_options.shareAudio && m_audioCapture) {
        bool started = false;
        try {
            started = m_audioCapture->tryStart([this](const QByteArray &chunk) {
                QMetaObject::invokeMethod(
                    this,
                    [this, chunk]() {
                        if (m_closed || !m_supportsAudio) {
                            return;
                        }
                        if (m_audioQueue.size() >= 32) {
                            m_audioQueue.dequeue();
                        }
                        m_audioQueue.enqueue(chunk);
                    },
                    Qt::QueuedConnection);
            });
        } catch (...) {
            started = false;
        }
        m_supportsAudio = started;
        if (!started) {
            m_audioCapture.reset();
        }
    } else {
        m_audioCapture.reset();
    }

    sendSessionInfo();

    m_videoTimer->setInterval(1000 / qMax(5, m_maxFps));
    m_videoTimer->start();
    if (m_supportsClipboard && !m_context.viewOnly) {
        m_clipboardTimer->start();
    }
    if (m_supportsAudio) {
        m_audioTimer->start();
    }
}

void HostSessionRunner::sendSessionInfo()
{
    if (!m_session || m_session->isClosed()) {
        return;
    }
    ControlMessage info;
    info.type = QString::fromLatin1(ControlTypes::kSessionInfo);
    info.hostName = m_options.displayName;
    info.platform = m_options.platform;
    info.version = m_options.version;
    info.displays = m_displays;
    info.supportsClipboard = !m_context.viewOnly && m_supportsClipboard;
    info.supportsFileTransfer = !m_context.viewOnly && m_supportsFileTransfer;
    info.supportsAudio = m_supportsAudio;
    if (m_supportsAudio && m_context.controllerSupportsAdpcmAudio) {
        info.audioCodec = QString::fromLatin1(AudioAdpcmCodec::kCodecAdpcm);
    }
    info.viewOnly = m_context.viewOnly;
    info.protocolVersion = 1;
    m_session->sendControl(info);
}

void HostSessionRunner::refreshDisplaysIfChanged()
{
    if (!m_options.screen) {
        return;
    }
    QList<DisplayInfo> latest;
    try {
        latest = m_options.screen->displays();
    } catch (...) {
        return;
    }
    if (latest.isEmpty() || displaysEqual(m_displays, latest)) {
        return;
    }
    m_displays = latest;
    m_displayIndex = qBound(0, m_displayIndex, m_displays.size() - 1);
    m_hasLastFrame = false;
    ++m_captureGeneration;
    sendSessionInfo();
}

void HostSessionRunner::cancelCapture()
{
    ++m_captureGeneration;
    m_captureInFlight = false;
    if (m_capturePool) {
        m_capturePool->waitForDone();
    }
}

void HostSessionRunner::stopAudioCapture()
{
    if (m_audioCapture) {
        try {
            m_audioCapture->stop();
        } catch (...) {
            // Best-effort capture stop.
        }
        m_audioCapture.reset();
    }
    m_supportsAudio = false;
}

void HostSessionRunner::onVideoTick()
{
    if (m_closed || !m_session || m_session->isClosed() || !m_options.screen) {
        return;
    }
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs - m_lastDisplayRefreshMs >= 2000) {
        m_lastDisplayRefreshMs = nowMs;
        refreshDisplaysIfChanged();
    }
    if (m_paused || m_captureInFlight || m_displays.isEmpty() || m_displayIndex < 0
        || m_displayIndex >= m_displays.size()) {
        return;
    }
    const DisplayInfo display = m_displays.at(m_displayIndex);
    const int quality = m_quality;
    const double scale = m_scale;
    const quint64 generation = m_captureGeneration;
    IScreenCapture *screen = m_options.screen;
    m_captureInFlight = true;
    m_capturePool->start(new CaptureTask(
        screen, display, quality, scale,
        [this, generation](bool ok, CapturedScreen captured) {
            QMetaObject::invokeMethod(
                this,
                [this, generation, ok, captured = std::move(captured)]() mutable {
                    onCaptureFinished(generation, ok, std::move(captured));
                },
                Qt::QueuedConnection);
        }));
}

void HostSessionRunner::onCaptureFinished(quint64 generation, bool ok, CapturedScreen captured)
{
    m_captureInFlight = false;
    if (generation != m_captureGeneration || m_closed) {
        return;
    }
    if (!ok || captured.jpeg.isEmpty() || !m_session || m_session->isClosed()) {
        return;
    }
    if (m_hasLastFrame && captured.frameHash == m_lastFrameHash) {
        return;
    }
    m_hasLastFrame = true;
    m_lastFrameHash = captured.frameHash;

    VideoFramePacket frame;
    frame.width = captured.width;
    frame.height = captured.height;
    frame.x = captured.x;
    frame.y = captured.y;
    frame.format = VideoFramePacket::kFormatJpeg;
    frame.frameId = static_cast<int>(++m_frameId);
    frame.timestampMs = QDateTime::currentMSecsSinceEpoch();
    frame.data = std::move(captured.jpeg);
    m_session->sendVideoFrame(frame);
}

void HostSessionRunner::onClipboardPoll()
{
    if (m_closed || m_context.viewOnly || !m_supportsClipboard || !m_options.clipboard || !m_session
        || m_session->isClosed()) {
        return;
    }
    IClipboardAccess *clipboard = m_options.clipboard;
    const QStringList files = validClipboardFiles(clipboard->files());
    if (!files.isEmpty()) {
        const QString signature = filesSignature(files);
        if (signature == m_lastClipSignature) {
            return;
        }
        if (m_outgoing.active || !m_batchQueue.isEmpty()) {
            // Retry once the current transfer finishes.
            return;
        }
        if (startClipboardFileBatch(files)) {
            m_lastClipSignature = signature;
        }
        return;
    }
    const QByteArray png = clipboard->imagePng();
    if (!png.isEmpty() && ClipboardRules::isValidImage(png)) {
        const QString signature = imageSignature(png);
        if (signature == m_lastClipSignature) {
            return;
        }
        m_lastClipSignature = signature;
        m_session->sendClipboardImage(png);
        return;
    }
    const QString text = clipboard->text();
    if (!text.isEmpty() && text.size() <= 1024 * 1024) {
        const QString signature = textSignature(text);
        if (signature == m_lastClipSignature) {
            return;
        }
        m_lastClipSignature = signature;
        ControlMessage msg;
        msg.type = QString::fromLatin1(ControlTypes::kClipboard);
        msg.textValue = text;
        m_session->sendControl(msg);
    }
}

QStringList HostSessionRunner::validClipboardFiles(const QStringList &files) const
{
    if (files.isEmpty() || files.size() > ClipboardRules::kMaxFiles) {
        return {};
    }
    QStringList valid;
    qint64 total = 0;
    for (const QString &path : files) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile()) {
            continue;
        }
        if (info.size() > ClipboardRules::kMaxFileBytes) {
            return {};
        }
        total += info.size();
        if (total > ClipboardRules::kMaxFilesTotalBytes) {
            return {};
        }
        valid.append(path);
    }
    if (valid.size() > ClipboardRules::kMaxFiles) {
        return {};
    }
    return valid;
}

bool HostSessionRunner::startClipboardFileBatch(const QStringList &files)
{
    if (files.isEmpty() || m_context.viewOnly || m_outgoing.active || !m_batchQueue.isEmpty()) {
        return false;
    }
    m_batchQueue = files;
    m_batchGroup = newGuid();
    startNextBatchFile();
    return true;
}

void HostSessionRunner::startNextBatchFile()
{
    if (m_batchQueue.isEmpty()) {
        m_batchGroup.clear();
        return;
    }
    const QString path = m_batchQueue.takeFirst();
    const bool last = m_batchQueue.isEmpty();
    if (!sendHostFileOffer(path, true, m_batchGroup, last)) {
        m_batchQueue.clear();
        m_batchGroup.clear();
        m_clipboardBatchSaved.clear();
    }
}

bool HostSessionRunner::sendHostFileOffer(const QString &filePath, bool batch, const QString &group, bool last)
{
    if (m_closed || !m_session || m_session->isClosed() || m_outgoing.active) {
        return false;
    }
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        emit hostFileSendFinished(m_context.sessionId, info.fileName(), false,
                                  QStringLiteral("The file no longer exists."));
        return false;
    }
    const qint64 size = info.size();
    if (size < 0 || size > FileTransferRules::kMaxFileSize
        || (batch && size > ClipboardRules::kMaxFileBytes)) {
        emit hostFileSendFinished(m_context.sessionId, info.fileName(), false,
                                  QStringLiteral("The file is too large to send."));
        return false;
    }
    QString resumeKey;
    if (!computeFileSha256(filePath, resumeKey)) {
        emit hostFileSendFinished(m_context.sessionId, info.fileName(), false,
                                  QStringLiteral("The file could not be read."));
        return false;
    }

    m_outgoing = OutgoingFile {};
    m_outgoing.file = std::make_unique<QFile>(filePath);
    if (!m_outgoing.file->open(QIODevice::ReadOnly)) {
        emit hostFileSendFinished(m_context.sessionId, info.fileName(), false,
                                  QStringLiteral("The file could not be opened."));
        return false;
    }
    m_outgoing.active = true;
    m_outgoing.batch = batch;
    m_outgoing.transferId = newGuid();
    m_outgoing.transferIdWire = guidToWireBytes(m_outgoing.transferId);
    m_outgoing.filePath = filePath;
    m_outgoing.fileName = info.fileName();
    m_outgoing.resumeKey = resumeKey;
    m_outgoing.fileSize = size;
    m_outgoing.offset = 0;
    m_outgoing.accepted = false;
    m_outgoing.streaming = false;
    m_outgoing.clipboardGroup = batch ? group : QString();
    m_outgoing.clipboardLast = batch && last;

    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kHostFileStart);
    msg.transferId = m_outgoing.transferId;
    msg.fileName = m_outgoing.fileName;
    msg.fileSize = size;
    msg.resumeKey = resumeKey;
    if (batch) {
        msg.clipboardGroup = group;
        msg.clipboardLast = last;
    }
    if (!m_session->sendControl(msg)) {
        clearOutgoing(QStringLiteral("Connection lost."), true);
        return false;
    }
    return true;
}

bool HostSessionRunner::sendFile(const QString &filePath, QString *error)
{
    if (m_context.viewOnly) {
        if (error) {
            *error = QStringLiteral("File transfer is disabled in view-only sessions.");
        }
        return false;
    }
    if (m_closed || !m_session || m_session->isClosed()) {
        if (error) {
            *error = QStringLiteral("The session is closed.");
        }
        return false;
    }
    if (m_outgoing.active || !m_batchQueue.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Another file transfer is already active.");
        }
        return false;
    }
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        if (error) {
            *error = QStringLiteral("The file does not exist.");
        }
        return false;
    }
    if (info.size() > FileTransferRules::kMaxFileSize) {
        if (error) {
            *error = QStringLiteral("File exceeds the 2 GiB transfer limit.");
        }
        return false;
    }
    if (!sendHostFileOffer(filePath, false, QString(), false)) {
        if (error) {
            *error = QStringLiteral("The file offer could not be sent.");
        }
        return false;
    }
    return true;
}

bool HostSessionRunner::setFileSendPaused(bool paused)
{
    if (!m_outgoing.active || m_outgoing.batch) {
        return false;
    }
    if (m_outgoing.paused == paused) {
        return true;
    }
    m_outgoing.paused = paused;
    if (!m_outgoingTimer) {
        return true;
    }
    if (paused) {
        m_outgoingTimer->stop();
    } else if (m_outgoing.accepted && m_outgoing.streaming) {
        m_outgoingTimer->start();
        onOutgoingTick();
    }
    return true;
}

bool HostSessionRunner::isFileSendPaused() const
{
    return m_outgoing.active && !m_outgoing.batch && m_outgoing.paused;
}

bool HostSessionRunner::cancelFileSend(QString *error)
{
    if (!m_outgoing.active || m_outgoing.batch) {
        if (error) {
            *error = QStringLiteral("No file send is active.");
        }
        return false;
    }
    const QString transferId = m_outgoing.transferId;
    if (m_session && !m_session->isClosed()) {
        ControlMessage cancel;
        cancel.type = QString::fromLatin1(ControlTypes::kHostFileCancel);
        cancel.transferId = transferId;
        cancel.message = QStringLiteral("The file transfer was canceled.");
        m_session->sendControl(cancel);
    }
    clearOutgoing(QStringLiteral("The file transfer was canceled."), true);
    return true;
}

bool HostSessionRunner::computeFileSha256(const QString &path, QString &hex) const
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer;
    while (!file.atEnd()) {
        buffer = file.read(64 * 1024);
        if (buffer.isEmpty() && file.error() != QFileDevice::NoError) {
            return false;
        }
        hash.addData(buffer);
    }
    hex = QString::fromLatin1(hash.result().toHex());
    return true;
}

void HostSessionRunner::onOutgoingTick()
{
    if (!m_outgoing.active || !m_outgoing.streaming || m_outgoing.paused || m_closed || !m_session
        || m_session->isClosed()) {
        return;
    }
    for (int i = 0; i < 16; ++i) {
        if (m_outgoing.offset >= m_outgoing.fileSize) {
            break;
        }
        const QByteArray data = m_outgoing.file->read(FileTransferRules::kChunkSize);
        if (data.isEmpty()) {
            clearOutgoing(QStringLiteral("The file could not be read."), true);
            return;
        }
        FileChunkPacket chunk;
        chunk.transferId = m_outgoing.transferIdWire;
        chunk.offset = m_outgoing.offset;
        chunk.data = data;
        if (!m_session->sendFileChunk(chunk)) {
            clearOutgoing(QStringLiteral("The connection was lost."), true);
            return;
        }
        m_outgoing.offset += data.size();
        emit hostFileSendProgress(m_context.sessionId, m_outgoing.transferId, m_outgoing.offset,
                                  m_outgoing.fileSize);
    }
    if (m_outgoing.offset >= m_outgoing.fileSize) {
        m_outgoing.streaming = false;
        m_outgoing.file->close();
        ControlMessage complete;
        complete.type = QString::fromLatin1(ControlTypes::kHostFileComplete);
        complete.transferId = m_outgoing.transferId;
        complete.fileSize = m_outgoing.fileSize;
        if (!m_session->sendControl(complete)) {
            clearOutgoing(QStringLiteral("The connection was lost."), true);
            return;
        }
        m_outgoingTimer->stop();
    }
}

void HostSessionRunner::clearOutgoing(const QString &error, bool notify)
{
    if (!m_outgoing.active) {
        return;
    }
    const QString fileName = m_outgoing.fileName;
    const bool wasBatch = m_outgoing.batch;
    if (m_outgoing.file && m_outgoing.file->isOpen()) {
        m_outgoing.file->close();
    }
    m_outgoingTimer->stop();
    m_outgoing = OutgoingFile {};
    if (wasBatch) {
        m_batchQueue.clear();
        m_batchGroup.clear();
        m_clipboardBatchSaved.clear();
    }
    if (notify) {
        emit hostFileSendFinished(m_context.sessionId, wasBatch ? QStringLiteral("Copied files") : fileName,
                                  false, error);
    }
}

void HostSessionRunner::onPacket(const SessionPacket &packet)
{
    if (m_closed) {
        return;
    }
    if (packet.type == SessionPacket::Type::Control) {
        handleControl(packet.controlMessage);
    } else if (packet.type != SessionPacket::Type::Invalid) {
        handleBinary(packet);
    }
}

void HostSessionRunner::handleBinary(const SessionPacket &packet)
{
    if (m_context.viewOnly) {
        return;
    }
    switch (packet.type) {
    case SessionPacket::Type::ClipboardText:
        if (m_options.clipboard && packet.clipboardText.size() <= 1024 * 1024) {
            applyRemoteText(packet.clipboardText);
        }
        break;
    case SessionPacket::Type::ClipboardImage:
        if (m_options.clipboard && ClipboardRules::isValidImage(packet.clipboardImage)) {
            applyRemoteImage(packet.clipboardImage);
        }
        break;
    case SessionPacket::Type::FileChunk:
        handleFileChunk(packet.fileChunk);
        break;
    default:
        break;
    }
}

void HostSessionRunner::applyRemoteText(const QString &text)
{
    if (!m_options.clipboard) {
        return;
    }
    m_lastClipSignature = textSignature(text);
    m_options.clipboard->setText(text);
}

void HostSessionRunner::applyRemoteImage(const QByteArray &png)
{
    if (!m_options.clipboard) {
        return;
    }
    m_lastClipSignature = imageSignature(png);
    m_options.clipboard->setImagePng(png);
}

void HostSessionRunner::requestClipboardNow()
{
    if (!m_options.clipboard || !m_session) {
        return;
    }
    const QStringList files = validClipboardFiles(m_options.clipboard->files());
    if (!files.isEmpty()) {
        if (startClipboardFileBatch(files)) {
            m_lastClipSignature = filesSignature(files);
        }
        return;
    }
    const QByteArray png = m_options.clipboard->imagePng();
    if (!png.isEmpty() && ClipboardRules::isValidImage(png)) {
        m_lastClipSignature = imageSignature(png);
        m_session->sendClipboardImage(png);
        return;
    }
    const QString text = m_options.clipboard->text();
    if (!text.isEmpty() && text.size() <= 1024 * 1024) {
        m_lastClipSignature = textSignature(text);
        ControlMessage msg;
        msg.type = QString::fromLatin1(ControlTypes::kClipboard);
        msg.textValue = text;
        m_session->sendControl(msg);
    }
}

void HostSessionRunner::handleControl(const ControlMessage &msg)
{
    const QString &type = msg.type;
    if (type == QLatin1String(ControlTypes::kPing)) {
        ControlMessage pong;
        pong.type = QString::fromLatin1(ControlTypes::kPong);
        pong.id = msg.id;
        pong.hostTimeMs = QDateTime::currentMSecsSinceEpoch();
        if (m_session) {
            m_session->sendControl(pong);
        }
        return;
    }
    if (type == QLatin1String(ControlTypes::kChat)) {
        QString normalized;
        QString error;
        if (ChatRules::normalize(msg.chatText, normalized, error)) {
            appendTranscript(normalized, true);
            m_unread++;
            emit chatMessageReceived(m_context.sessionId, normalized);
            emit unreadChatCountChanged(m_context.sessionId, m_unread);
        }
        return;
    }
    if (type == QLatin1String(ControlTypes::kDisconnect)) {
        close();
        return;
    }
    if (type == QLatin1String(ControlTypes::kSelectDisplay)) {
        if (msg.display >= 0 && msg.display < m_displays.size()) {
            m_displayIndex = msg.display;
            m_hasLastFrame = false;
            ++m_captureGeneration;
        }
        return;
    }
    if (type == QLatin1String(ControlTypes::kSetStream)) {
        if (msg.quality > 0) {
            m_quality = qBound(30, msg.quality, 95);
        }
        if (msg.maxFps > 0) {
            m_maxFps = qBound(5, msg.maxFps, 30);
            if (m_videoTimer) {
                m_videoTimer->setInterval(1000 / m_maxFps);
            }
        }
        if (msg.scale > 0.0) {
            m_scale = qBound(0.25, msg.scale, 1.0);
        }
        m_paused = msg.paused;
        m_hasLastFrame = false;
        ++m_captureGeneration;
        return;
    }

    if (m_context.viewOnly) {
        if (type == QLatin1String(ControlTypes::kFileStart) && m_session) {
            ControlMessage err;
            err.type = QString::fromLatin1(ControlTypes::kFileError);
            err.transferId = msg.transferId;
            err.message = QStringLiteral("File transfer is disabled in view-only sessions.");
            m_session->sendControl(err);
        }
        return;
    }

    if (type == QLatin1String(ControlTypes::kMouseMove)) {
        if (m_options.input && !m_displays.isEmpty() && m_displayIndex < m_displays.size()
            && std::isfinite(msg.nx) && std::isfinite(msg.ny) && msg.nx >= 0.0 && msg.nx <= 1.0
            && msg.ny >= 0.0 && msg.ny <= 1.0) {
            m_options.input->mouseMove(msg.nx, msg.ny, m_displays.at(m_displayIndex));
        }
    } else if (type == QLatin1String(ControlTypes::kMouseButton)) {
        if (m_options.input && !m_displays.isEmpty() && m_displayIndex < m_displays.size()
            && (msg.button == QLatin1String(MouseButtons::kLeft)
                || msg.button == QLatin1String(MouseButtons::kRight)
                || msg.button == QLatin1String(MouseButtons::kMiddle))) {
            const double nx = qBound(0.0, msg.nx, 1.0);
            const double ny = qBound(0.0, msg.ny, 1.0);
            m_options.input->mouseButton(msg.button, msg.down, nx, ny, m_displays.at(m_displayIndex));
        }
    } else if (type == QLatin1String(ControlTypes::kMouseWheel)) {
        if (m_options.input && msg.delta != 0 && (msg.delta % 120) == 0) {
            m_options.input->mouseWheel(msg.delta);
        }
    } else if (type == QLatin1String(ControlTypes::kKey)) {
        if (m_options.input && msg.vk > 0 && msg.vk < 256) {
            m_options.input->key(msg.vk, msg.down, msg.extended);
        }
    } else if (type == QLatin1String(ControlTypes::kText)) {
        if (m_options.input && !msg.textValue.isEmpty() && msg.textValue.size() <= 4096) {
            m_options.input->text(msg.textValue);
        }
    } else if (type == QLatin1String(ControlTypes::kClipboardGet)) {
        requestClipboardNow();
    } else if (type == QLatin1String(ControlTypes::kClipboardSet)) {
        if (m_options.clipboard && msg.textValue.size() <= 1024 * 1024) {
            applyRemoteText(msg.textValue);
        }
    } else if (type == QLatin1String(ControlTypes::kFileStart)) {
        handleFileStart(msg);
    } else if (type == QLatin1String(ControlTypes::kFileComplete)) {
        handleFileComplete(msg);
    } else if (type == QLatin1String(ControlTypes::kFileCancel)) {
        handleFileCancel(msg);
    } else if (type == QLatin1String(ControlTypes::kHostFileAccept)) {
        if (m_outgoing.active && !m_outgoing.transferId.isEmpty()
            && guidKey(m_outgoing.transferId) == guidKey(msg.transferId)) {
            const qint64 offset = qBound<qint64>(0, msg.resumeOffset, m_outgoing.fileSize);
            if (!m_outgoing.file->seek(offset)) {
                clearOutgoing(QStringLiteral("Could not seek the file."), true);
                return;
            }
            m_outgoing.offset = offset;
            m_outgoing.accepted = true;
            m_outgoing.streaming = true;
            if (offset > 0) {
                emit hostFileSendProgress(m_context.sessionId, m_outgoing.transferId, offset, m_outgoing.fileSize);
            }
            if (!m_outgoing.paused) {
                m_outgoingTimer->start();
                onOutgoingTick();
            }
        }
    } else if (type == QLatin1String(ControlTypes::kHostFileReject)) {
        if (m_outgoing.active && guidKey(m_outgoing.transferId) == guidKey(msg.transferId)) {
            clearOutgoing(msg.message.isEmpty() ? QStringLiteral("The remote user declined the file.")
                                                : msg.message,
                          true);
        }
    } else if (type == QLatin1String(ControlTypes::kHostFileError)) {
        if (m_outgoing.active && guidKey(m_outgoing.transferId) == guidKey(msg.transferId)) {
            clearOutgoing(msg.message.isEmpty() ? QStringLiteral("The remote device could not save the file.")
                                                : msg.message,
                          true);
        }
    } else if (type == QLatin1String(ControlTypes::kHostFileDone)) {
        if (m_outgoing.active && guidKey(m_outgoing.transferId) == guidKey(msg.transferId)) {
            const QString fileName = m_outgoing.fileName;
            const bool batch = m_outgoing.batch;
            if (m_outgoing.file && m_outgoing.file->isOpen()) {
                m_outgoing.file->close();
            }
            m_outgoingTimer->stop();
            m_outgoing = OutgoingFile {};
            if (batch) {
                if (!m_batchQueue.isEmpty()) {
                    startNextBatchFile();
                } else {
                    m_batchGroup.clear();
                    emit hostFileSendFinished(m_context.sessionId, QStringLiteral("Copied files"), true,
                                              QString());
                }
            } else {
                emit hostFileSendFinished(m_context.sessionId, fileName, true, QString());
            }
        }
    }
}

// ---- Incoming file transfer (controller -> host) ----

QString HostSessionRunner::receiveDirectory() const
{
    const QString configured = m_options.receivedFilesDirectory.trimmed();
    if (!configured.isEmpty()) {
        return configured;
    }
    return defaultReceivedFilesDirectory();
}

QString HostSessionRunner::partialDirectory() const
{
    return QDir(receiveDirectory()).filePath(QStringLiteral(".drishti-partials"));
}

void HostSessionRunner::pruneOldPartials()
{
    if (m_partialsPruned) {
        return;
    }
    m_partialsPruned = true;
    QDir dir(partialDirectory());
    if (!dir.exists()) {
        return;
    }
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addDays(-14);
    const auto entries = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        if (entry.lastModified().toUTC() < cutoff) {
            QFile::remove(entry.absoluteFilePath());
        }
    }
}

void HostSessionRunner::sendFileError(const QString &transferId, const QString &message)
{
    if (!m_session || m_session->isClosed()) {
        return;
    }
    ControlMessage err;
    err.type = QString::fromLatin1(ControlTypes::kFileError);
    err.transferId = transferId;
    err.message = message;
    m_session->sendControl(err);
}

void HostSessionRunner::clearPendingIncomingOffer(bool cancelPrompt)
{
    if (!m_pendingOffer.active && !m_pendingOffer.prompt && !m_pendingOffer.timer) {
        return;
    }
    const PendingIncomingOffer pending = std::move(m_pendingOffer);
    m_pendingOffer = PendingIncomingOffer {};
    if (pending.timer) {
        pending.timer->stop();
        pending.timer->deleteLater();
    }
    if (pending.prompt) {
        if (cancelPrompt && !pending.prompt->isCompleted()) {
            pending.prompt->cancel();
        }
        pending.prompt->deleteLater();
    }
}

void HostSessionRunner::setAutoAcceptFiles(bool autoAccept)
{
    m_options.autoAcceptFiles = autoAccept;
}

void HostSessionRunner::handleFileStart(const ControlMessage &msg)
{
    if (!m_session) {
        return;
    }
    const QString transferId = canonicalGuid(msg.transferId);
    if (transferId.isEmpty()) {
        sendFileError(msg.transferId, QStringLiteral("Invalid transfer ID."));
        return;
    }
    if (m_incoming.active || m_pendingOffer.active) {
        sendFileError(transferId, QStringLiteral("Another file transfer is already in progress on the host."));
        return;
    }
    const QString fileName = FileTransferRules::sanitizeFileName(msg.fileName);
    if (fileName.isEmpty()) {
        sendFileError(transferId, QStringLiteral("Invalid file name."));
        return;
    }
    if (msg.fileSize < 0 || msg.fileSize > FileTransferRules::kMaxFileSize) {
        sendFileError(transferId, QStringLiteral("File exceeds the 2 GiB transfer limit."));
        return;
    }
    const bool clipboardBatch = !msg.clipboardGroup.trimmed().isEmpty();
    const QString groupKey = clipboardBatch ? guidKey(msg.clipboardGroup) : QString();
    if (clipboardBatch) {
        if (msg.fileSize > ClipboardRules::kMaxFileBytes) {
            sendFileError(transferId, QStringLiteral("Clipboard files are limited to 16 MiB per file."));
            return;
        }
        const GroupTotals totals = m_groupTotals.value(groupKey);
        if (totals.count + 1 > ClipboardRules::kMaxFiles
            || totals.bytes + msg.fileSize > ClipboardRules::kMaxFilesTotalBytes) {
            sendFileError(transferId, QStringLiteral("Clipboard file batch exceeds its limit."));
            return;
        }
    }
    const QString resumeKey = msg.resumeKey.trimmed();
    if (!resumeKey.isEmpty() && !isHex64(resumeKey)) {
        sendFileError(transferId, QStringLiteral("Invalid resume key."));
        return;
    }

    // Clipboard copied-file batches always sync automatically. Regular controller file offers
    // ask the host unless auto-accept is enabled or was granted for the rest of this session.
    if (!clipboardBatch && !m_options.autoAcceptFiles && !m_sessionAutoAcceptFiles) {
        qint64 resumeOffset = 0;
        if (!resumeKey.isEmpty()) {
            const QString partialPath = QDir(partialDirectory()).filePath(resumeKey.toLower()
                                                                          + QStringLiteral(".part"));
            const QFileInfo info(partialPath);
            if (info.exists() && info.isFile() && info.size() <= msg.fileSize) {
                resumeOffset = info.size();
            }
        }
        const QDateTime expiresAt = QDateTime::currentDateTimeUtc().addMSecs(60000);
        auto *prompt = new HostFileOfferPrompt(m_context.controllerName, transferId, fileName, msg.fileSize,
                                               resumeOffset, expiresAt, this);
        auto *timer = new QTimer(this);
        timer->setSingleShot(true);
        m_pendingOffer.active = true;
        m_pendingOffer.transferId = transferId;
        m_pendingOffer.fileName = fileName;
        m_pendingOffer.expectedSize = msg.fileSize;
        m_pendingOffer.resumeKey = resumeKey.toLower();
        m_pendingOffer.prompt = prompt;
        m_pendingOffer.timer = timer;
        connect(timer, &QTimer::timeout, prompt, &HostFileOfferPrompt::expire);
        connect(prompt, &HostFileOfferPrompt::decided, this, [this, prompt](bool accepted) {
            if (!m_pendingOffer.active || m_pendingOffer.prompt != prompt) {
                return;
            }
            const PendingIncomingOffer pending = std::move(m_pendingOffer);
            m_pendingOffer = PendingIncomingOffer {};
            const bool timedOut = prompt->timedOut();
            const bool autoAcceptForSession = prompt->autoAcceptForSession();
            if (pending.timer) {
                pending.timer->stop();
                pending.timer->deleteLater();
            }
            prompt->deleteLater();
            if (m_closed || !m_session || m_session->isClosed()) {
                return;
            }
            if (accepted) {
                if (autoAcceptForSession) {
                    m_sessionAutoAcceptFiles = true;
                }
                beginIncomingFile(pending.transferId, pending.fileName, pending.expectedSize,
                                  pending.resumeKey, false, QString(), false);
            } else {
                sendFileError(pending.transferId,
                              timedOut ? QStringLiteral("The file offer timed out.")
                                       : QStringLiteral("The file transfer was declined."));
            }
        });
        timer->start(60000);
        emit fileOfferRequested(prompt);
        return;
    }

    beginIncomingFile(transferId, fileName, msg.fileSize, resumeKey.toLower(), clipboardBatch, groupKey,
                      msg.clipboardLast);
}

void HostSessionRunner::beginIncomingFile(const QString &transferId, const QString &fileName,
                                          qint64 fileSize, const QString &resumeKey, bool clipboardBatch,
                                          const QString &clipboardGroup, bool clipboardLast)
{
    if (!m_session || m_closed) {
        return;
    }
    if (m_incoming.active) {
        sendFileError(transferId, QStringLiteral("Another file transfer is already in progress on the host."));
        return;
    }
    const QString resumeKeyNormalized = resumeKey.trimmed().toLower();
    const QString receiveDir = receiveDirectory();
    if (!QDir().mkpath(receiveDir)) {
        sendFileError(transferId, QStringLiteral("Could not create the receive folder."));
        return;
    }
    pruneOldPartials();

    IncomingFile incoming;
    incoming.active = true;
    incoming.transferId = transferId;
    incoming.fileName = fileName;
    incoming.expectedSize = fileSize;
    incoming.resumable = !resumeKeyNormalized.isEmpty();
    incoming.resumeKey = resumeKeyNormalized;
    incoming.clipboardBatch = clipboardBatch;
    incoming.clipboardGroup = clipboardGroup;
    incoming.clipboardLast = clipboardLast;
    incoming.groupCounted = clipboardBatch;
    incoming.bytesWritten = 0;

    if (incoming.resumable) {
        const QString partialDir = partialDirectory();
        if (!QDir().mkpath(partialDir)) {
            sendFileError(transferId, QStringLiteral("Could not create the partials folder."));
            return;
        }
        incoming.partialPath = QDir(partialDir).filePath(incoming.resumeKey + QStringLiteral(".part"));
        incoming.file = std::make_unique<QFile>(incoming.partialPath);
        const QFileInfo partialInfo(incoming.partialPath);
        if (partialInfo.exists() && partialInfo.isFile() && partialInfo.size() <= incoming.expectedSize) {
            if (!incoming.file->open(QIODevice::ReadWrite)) {
                sendFileError(transferId, QStringLiteral("Could not open the staged partial."));
                return;
            }
            incoming.bytesWritten = incoming.file->size();
            if (!incoming.file->seek(incoming.bytesWritten)) {
                incoming.file->close();
                sendFileError(transferId, QStringLiteral("Could not seek the staged partial."));
                return;
            }
        } else {
            if (partialInfo.exists()) {
                QFile::remove(incoming.partialPath);
            }
            if (!incoming.file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                sendFileError(transferId, QStringLiteral("Could not create the staged partial."));
                return;
            }
            incoming.bytesWritten = 0;
        }
    } else {
        incoming.legacy = true;
        incoming.finalTargetPath = uniqueFinalPath(receiveDir, fileName);
        incoming.file = std::make_unique<QFile>(incoming.finalTargetPath);
        if (!incoming.file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            sendFileError(transferId, QStringLiteral("Could not create the destination file."));
            return;
        }
        incoming.bytesWritten = 0;
    }

    if (clipboardBatch) {
        GroupTotals totals = m_groupTotals.value(clipboardGroup);
        totals.count++;
        totals.bytes += incoming.expectedSize;
        m_groupTotals.insert(clipboardGroup, totals);
    }
    m_incoming = std::move(incoming);

    ControlMessage accept;
    accept.type = QString::fromLatin1(ControlTypes::kFileAccept);
    accept.transferId = m_incoming.transferId;
    accept.fileName = m_incoming.fileName;
    accept.fileSize = m_incoming.expectedSize;
    accept.resumeOffset = m_incoming.bytesWritten;
    m_session->sendControl(accept);
}

void HostSessionRunner::handleFileChunk(const FileChunkPacket &chunk)
{
    if (!m_incoming.active) {
        return;
    }
    const QString key = canonicalGuid(guidFromWireBytes(chunk.transferId));
    if (key != m_incoming.transferId) {
        return;
    }
    if (chunk.offset < 0 || chunk.offset != m_incoming.bytesWritten) {
        failIncoming(QStringLiteral("Unexpected file chunk offset."));
        return;
    }
    if (chunk.data.isEmpty() || chunk.data.size() > FileTransferRules::kChunkSize) {
        failIncoming(QStringLiteral("Invalid file chunk size."));
        return;
    }
    if (m_incoming.bytesWritten + chunk.data.size() > m_incoming.expectedSize) {
        failIncoming(QStringLiteral("File chunk exceeds the announced size."));
        return;
    }
    if (m_incoming.file->write(chunk.data) != chunk.data.size()) {
        failIncoming(QStringLiteral("Could not write the file."));
        return;
    }
    m_incoming.bytesWritten += chunk.data.size();
    if (!m_incoming.clipboardBatch) {
        emit fileProgress(m_context.sessionId, m_incoming.transferId, m_incoming.bytesWritten,
                          m_incoming.expectedSize);
    }
}

void HostSessionRunner::handleFileComplete(const ControlMessage &msg)
{
    if (!m_incoming.active) {
        return;
    }
    const QString key = canonicalGuid(msg.transferId);
    if (key != m_incoming.transferId) {
        return;
    }
    if (m_incoming.bytesWritten != m_incoming.expectedSize) {
        failIncoming(QStringLiteral("File size did not match the announcement."));
        return;
    }
    if (!m_incoming.file->flush()) {
        failIncoming(QStringLiteral("Could not flush the file."));
        return;
    }
    m_incoming.file->close();

    if (m_incoming.resumable) {
        const QString finalPath = uniqueFinalPath(receiveDirectory(), m_incoming.fileName);
        if (!QFile::rename(m_incoming.partialPath, finalPath)) {
            failIncoming(QStringLiteral("Could not finalize the received file."));
            return;
        }
        m_incoming.finalTargetPath = finalPath;
    }

    const QString finalPath = m_incoming.finalTargetPath;
    const QString finalName = QFileInfo(finalPath).fileName();
    ControlMessage done;
    done.type = QString::fromLatin1(ControlTypes::kFileDone);
    done.transferId = m_incoming.transferId;
    done.fileName = finalName;
    done.fileSize = m_incoming.expectedSize;
    if (m_session) {
        m_session->sendControl(done);
    }
    if (!m_incoming.clipboardBatch) {
        emit fileProgress(m_context.sessionId, m_incoming.transferId, m_incoming.bytesWritten,
                          m_incoming.expectedSize);
        emit fileReceived(m_context.sessionId, finalPath);
    }

    if (m_incoming.clipboardBatch) {
        m_clipboardBatchSaved.append(finalPath);
        if (m_incoming.clipboardLast) {
            if (m_options.clipboard) {
                m_options.clipboard->setFiles(m_clipboardBatchSaved);
                m_lastClipSignature = filesSignature(m_clipboardBatchSaved);
            }
            m_clipboardBatchSaved.clear();
            m_groupTotals.remove(m_incoming.clipboardGroup);
        }
    }
    m_incoming = IncomingFile {};
}

void HostSessionRunner::handleFileCancel(const ControlMessage &msg)
{
    if (!m_incoming.active) {
        return;
    }
    const QString key = canonicalGuid(msg.transferId);
    if (key != m_incoming.transferId) {
        return;
    }
    if (m_incoming.file && m_incoming.file->isOpen()) {
        m_incoming.file->close();
    }
    if (m_incoming.resumable) {
        // Preserve non-empty resumable partials for a later retry; remove empty ones.
        const QFileInfo info(m_incoming.partialPath);
        if (info.exists() && info.size() == 0) {
            QFile::remove(m_incoming.partialPath);
        }
    } else if (!m_incoming.finalTargetPath.isEmpty()) {
        QFile::remove(m_incoming.finalTargetPath);
    }
    clearGroupForIncoming();
    m_incoming = IncomingFile {};
}

void HostSessionRunner::failIncoming(const QString &message, bool sendError)
{
    if (!m_incoming.active) {
        return;
    }
    if (sendError && m_session) {
        ControlMessage err;
        err.type = QString::fromLatin1(ControlTypes::kFileError);
        err.transferId = m_incoming.transferId;
        err.message = message;
        m_session->sendControl(err);
    }
    if (m_incoming.file && m_incoming.file->isOpen()) {
        m_incoming.file->close();
    }
    if (m_incoming.resumable) {
        QFile::remove(m_incoming.partialPath);
    } else if (!m_incoming.finalTargetPath.isEmpty()) {
        QFile::remove(m_incoming.finalTargetPath);
    }
    clearGroupForIncoming();
    m_incoming = IncomingFile {};
}

void HostSessionRunner::finishIncoming()
{
    // Placeholder kept for symmetry; completion is implemented in handleFileComplete().
}

void HostSessionRunner::clearGroupForIncoming()
{
    if (!m_incoming.clipboardBatch) {
        return;
    }
    m_groupTotals.remove(m_incoming.clipboardGroup);
    m_clipboardBatchSaved.clear();
}

void HostSessionRunner::onSessionClosed(const QString &reason)
{
    if (m_closed) {
        return;
    }
    m_closed = true;
    cancelCapture();
    if (m_videoTimer) {
        m_videoTimer->stop();
    }
    if (m_clipboardTimer) {
        m_clipboardTimer->stop();
    }
    if (m_outgoingTimer) {
        m_outgoingTimer->stop();
    }
    if (m_audioTimer) {
        m_audioTimer->stop();
    }
    clearPendingIncomingOffer(true);
    stopAudioCapture();
    if (m_options.input && !m_context.viewOnly) {
        m_options.input->releaseAll();
    }
    if (m_incoming.active) {
        if (m_incoming.file && m_incoming.file->isOpen()) {
            m_incoming.file->close();
        }
        if (m_incoming.resumable) {
            const QFileInfo info(m_incoming.partialPath);
            if (info.exists() && info.size() == 0) {
                QFile::remove(m_incoming.partialPath);
            }
        } else if (!m_incoming.finalTargetPath.isEmpty()) {
            QFile::remove(m_incoming.finalTargetPath);
        }
        m_incoming = IncomingFile {};
    }
    if (m_outgoing.file && m_outgoing.file->isOpen()) {
        m_outgoing.file->close();
    }
    m_outgoing = OutgoingFile {};
    m_batchQueue.clear();
    m_audioQueue.clear();
    if (!m_closedEmitted) {
        m_closedEmitted = true;
        emit closed(m_context.sessionId, reason);
    }
}

void HostSessionRunner::close()
{
    if (m_closed) {
        return;
    }
    if (m_session && !m_session->isClosed()) {
        m_session->close(QStringLiteral("disconnect"));
    }
    onSessionClosed(QStringLiteral("disconnect"));
}

void HostSessionRunner::appendTranscript(const QString &text, bool fromController)
{
    HostChatMessage entry;
    entry.text = text;
    entry.fromController = fromController;
    entry.timestampUtc = QDateTime::currentDateTimeUtc();
    m_transcript.append(entry);
    while (m_transcript.size() > ChatRules::kMaxHistoryEntries) {
        m_transcript.removeFirst();
    }
}

void HostSessionRunner::markChatRead()
{
    if (m_unread == 0) {
        return;
    }
    m_unread = 0;
    emit unreadChatCountChanged(m_context.sessionId, 0);
}

bool HostSessionRunner::sendChat(const QString &raw, QString *error)
{
    QString message;
    QString err;
    if (!ChatRules::normalize(raw, message, err)) {
        if (error) {
            *error = err;
        }
        return false;
    }
    if (m_closed || !m_session || m_session->isClosed()) {
        if (error) {
            *error = QStringLiteral("The session is closed.");
        }
        return false;
    }
    ControlMessage msg;
    msg.type = QString::fromLatin1(ControlTypes::kChat);
    msg.chatText = message;
    if (!m_session->sendControl(msg)) {
        if (error) {
            *error = QStringLiteral("The chat message could not be sent.");
        }
        return false;
    }
    appendTranscript(message, false);
    return true;
}

void HostSessionRunner::onAudioTick()
{
    if (m_closed || !m_supportsAudio || !m_session || m_session->isClosed() || m_audioQueue.isEmpty()) {
        return;
    }
    const QByteArray chunk = m_audioQueue.dequeue();
    if (chunk.isEmpty()) {
        return;
    }
    if (m_context.controllerSupportsAdpcmAudio) {
        const QByteArray adpcm = AudioAdpcmCodec::encodeChunk(chunk);
        if (!adpcm.isEmpty()) {
            m_session->sendAudioAdpcm(adpcm);
        }
    } else {
        m_session->sendAudio(chunk);
    }
}

} // namespace drishti
