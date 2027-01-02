#include "core/session/secure_session.h"

#include "core/protocol/audio_adpcm_codec.h"
#include "core/protocol/rules.h"

#include <QPointer>

namespace drishti {

SecureSession::SecureSession(Transport *transport, SecureChannel channel, QObject *parent)
    : QObject(parent)
    , m_transport(transport)
    , m_channel(std::move(channel))
{
    if (m_transport) {
        connect(m_transport, &Transport::frameReceived, this, &SecureSession::onFrameReceived);
        connect(m_transport, &Transport::closed, this, &SecureSession::onTransportClosed);
    }
}

SecureSession::~SecureSession()
{
    if (m_transport) {
        disconnect(m_transport, nullptr, this, nullptr);
    }
}

TransportKind SecureSession::transportKind() const
{
    return m_transport ? m_transport->kind() : TransportKind::DirectTcp;
}

bool SecureSession::sendPlaintext(const QByteArray &plaintext)
{
    if (m_closed || !m_transport || !m_transport->isOpen()) {
        return false;
    }
    if (plaintext.size() > SessionPacketCodec::kMaxPlaintextBytes) {
        return false;
    }
    QByteArray sealed;
    if (!m_channel.seal(plaintext, sealed)) {
        return false;
    }
    return m_transport->sendBinary(sealed);
}

bool SecureSession::sendControl(const ControlMessage &message)
{
    return sendPlaintext(SessionPacketCodec::encode(message));
}

bool SecureSession::sendVideoFrame(const VideoFramePacket &frame)
{
    return sendPlaintext(SessionPacketCodec::encode(frame));
}

bool SecureSession::sendClipboard(const QString &text)
{
    return sendPlaintext(SessionPacketCodec::encodeClipboard(text));
}

bool SecureSession::sendClipboardImage(const QByteArray &png)
{
    return sendPlaintext(SessionPacketCodec::encodeClipboardImage(png));
}

bool SecureSession::sendFileChunk(const FileChunkPacket &chunk)
{
    return sendPlaintext(SessionPacketCodec::encode(chunk));
}

bool SecureSession::sendAudio(const QByteArray &pcm)
{
    if (!AudioRules::isValidChunk(pcm)) {
        return false;
    }
    return sendPlaintext(SessionPacketCodec::encodeAudio(pcm));
}

bool SecureSession::sendAudioAdpcm(const QByteArray &adpcm)
{
    if (!AudioAdpcmCodec::isValidEncodedChunk(adpcm)) {
        return false;
    }
    return sendPlaintext(SessionPacketCodec::encodeAudioAdpcm(adpcm));
}

void SecureSession::onFrameReceived(const TransportFrame &frame)
{
    if (m_closed || frame.kind != TransportFrame::Kind::Binary) {
        return;
    }
    QByteArray plaintext;
    if (!m_channel.open(frame.binary, plaintext)) {
        markClosed(QStringLiteral("security_error"));
        if (m_transport) {
            m_transport->close(QStringLiteral("security_error"));
        }
        return;
    }
    const SessionPacket packet = SessionPacket::decode(plaintext);
    if (packet.type == SessionPacket::Type::Invalid) {
        return;
    }
    emit packetReceived(packet);
}

void SecureSession::onTransportClosed(const QString &reason)
{
    markClosed(reason);
}

void SecureSession::markClosed(const QString &reason)
{
    m_closed = true;
    if (m_closedEmitted) {
        return;
    }
    m_closedEmitted = true;
    emit closed(reason);
}

void SecureSession::close(const QString &reason)
{
    if (m_closed) {
        return;
    }
    if (m_transport && m_transport->isOpen()) {
        ControlMessage msg;
        msg.type = QString::fromLatin1(ControlTypes::kDisconnect);
        msg.reason = reason;
        sendControl(msg);
    }
    m_closed = true;
    if (m_transport) {
        m_transport->close(reason);
    }
    if (!m_closedEmitted) {
        m_closedEmitted = true;
        emit closed(reason);
    }
}

void SecureSession::abort(const QString &reason)
{
    m_closed = true;
    if (m_transport) {
        m_transport->close(reason);
    }
    if (!m_closedEmitted) {
        m_closedEmitted = true;
        emit closed(reason);
    }
}

} // namespace drishti
