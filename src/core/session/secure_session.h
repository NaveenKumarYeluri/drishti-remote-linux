#pragma once

#include "core/crypto/secure_channel.h"
#include "core/protocol/packets.h"
#include "core/transport/transport.h"

#include <QObject>
#include <QPointer>
#include <memory>

namespace drishti {

/// Authenticated end-to-end encrypted session on top of a Transport.
/// All sends are serialized so the AES-GCM nonce counter order always matches frame order.
class SecureSession : public QObject {
    Q_OBJECT

public:
    SecureSession(Transport *transport, SecureChannel channel, QObject *parent = nullptr);
    ~SecureSession() override;

    TransportKind transportKind() const;
    Transport *transport() const { return m_transport; }
    bool isClosed() const { return m_closed; }

    bool sendControl(const ControlMessage &message);
    bool sendVideoFrame(const VideoFramePacket &frame);
    bool sendClipboard(const QString &text);
    bool sendClipboardImage(const QByteArray &png);
    bool sendFileChunk(const FileChunkPacket &chunk);
    bool sendAudio(const QByteArray &pcm);
    bool sendAudioAdpcm(const QByteArray &adpcm);
    bool sendPlaintext(const QByteArray &plaintext);

    /// Best-effort graceful close: sends an encrypted disconnect notice, then closes the transport.
    void close(const QString &reason = QStringLiteral("disconnect"));
    /// Immediately closes the transport and marks the session closed.
    void abort(const QString &reason = QStringLiteral("closed"));

signals:
    void packetReceived(const SessionPacket &packet);
    void closed(const QString &reason);

private slots:
    void onFrameReceived(const TransportFrame &frame);
    void onTransportClosed(const QString &reason);

private:
    void markClosed(const QString &reason);

    QPointer<Transport> m_transport;
    SecureChannel m_channel;
    bool m_closed = false;
    bool m_closedEmitted = false;
};

} // namespace drishti

Q_DECLARE_METATYPE(drishti::SessionPacket)
