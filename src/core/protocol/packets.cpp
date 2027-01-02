#include "core/protocol/packets.h"

#include "core/protocol/audio_adpcm_codec.h"
#include "core/protocol/rules.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>
#include <QDataStream>
#include <QIODevice>
#include <QBuffer>
#include <QStringList>
#include <QtEndian>
#include <cstring>
#include <stdexcept>

namespace drishti {

// ---- DisplayInfo ----

QString DisplayInfo::label() const
{
    return (primary ? QStringLiteral("Primary")
                    : QStringLiteral("Display %1").arg(index + 1))
        + QStringLiteral(" — %1×%2").arg(width).arg(height);
}

// ---- ControlMessage ----

QByteArray ControlMessage::serialize() const
{
    QJsonObject obj;
    if (!type.isEmpty()) { obj[QStringLiteral("type")] = type; }
    if (!name.isEmpty()) { obj[QStringLiteral("name")] = name; }
    if (!version.isEmpty()) { obj[QStringLiteral("version")] = version; }
    if (!hostName.isEmpty()) { obj[QStringLiteral("hostName")] = hostName; }
    if (!platform.isEmpty()) { obj[QStringLiteral("platform")] = platform; }
    if (!auth.isEmpty()) { obj[QStringLiteral("auth")] = auth; }

    if (!displays.isEmpty()) {
        QJsonArray arr;
        for (const auto &d : displays) {
            QJsonObject dobj;
            dobj[QStringLiteral("index")] = d.index;
            dobj[QStringLiteral("name")] = d.name;
            dobj[QStringLiteral("x")] = d.x;
            dobj[QStringLiteral("y")] = d.y;
            dobj[QStringLiteral("width")] = d.width;
            dobj[QStringLiteral("height")] = d.height;
            dobj[QStringLiteral("primary")] = d.primary;
            arr.append(dobj);
        }
        obj[QStringLiteral("displays")] = arr;
    }

    if (viewOnly) { obj[QStringLiteral("viewOnly")] = viewOnly; }
    if (supportsClipboard) { obj[QStringLiteral("supportsClipboard")] = supportsClipboard; }
    if (supportsFileTransfer) { obj[QStringLiteral("supportsFileTransfer")] = supportsFileTransfer; }
    if (supportsAudio) { obj[QStringLiteral("supportsAudio")] = supportsAudio; }
    if (!audioCodec.isEmpty()) { obj[QStringLiteral("audioCodec")] = audioCodec; }
    if (protocolVersion > 0) { obj[QStringLiteral("protocolVersion")] = protocolVersion; }
    if (display > 0 || maxFps > 0 || quality > 0 || scale > 0.0) {
        if (display > 0) { obj[QStringLiteral("display")] = display; }
        if (maxFps > 0) { obj[QStringLiteral("maxFps")] = maxFps; }
        if (quality > 0) { obj[QStringLiteral("quality")] = quality; }
        if (scale > 0.0) { obj[QStringLiteral("scale")] = scale; }
    }
    if (paused) { obj[QStringLiteral("paused")] = paused; }

    if (nx != 0.0 || ny != 0.0) {
        obj[QStringLiteral("nx")] = nx;
        obj[QStringLiteral("ny")] = ny;
    }
    if (!button.isEmpty()) { obj[QStringLiteral("button")] = button; }
    if (down) { obj[QStringLiteral("down")] = down; }
    if (vk > 0) { obj[QStringLiteral("vk")] = vk; }
    if (extended) { obj[QStringLiteral("extended")] = extended; }
    if (!textValue.isEmpty()) { obj[QStringLiteral("text")] = textValue; }
    if (delta != 0) { obj[QStringLiteral("delta")] = delta; }

    if (id > 0) { obj[QStringLiteral("id")] = id; }
    if (timestampMs > 0) { obj[QStringLiteral("timestampMs")] = timestampMs; }
    if (hostTimeMs > 0) { obj[QStringLiteral("hostTimeMs")] = hostTimeMs; }

    if (!reason.isEmpty()) { obj[QStringLiteral("reason")] = reason; }
    if (!message.isEmpty()) { obj[QStringLiteral("message")] = message; }
    if (!level.isEmpty()) { obj[QStringLiteral("level")] = level; }

    if (!transferId.isEmpty()) { obj[QStringLiteral("transferId")] = transferId; }
    if (!fileName.isEmpty()) { obj[QStringLiteral("fileName")] = fileName; }
    if (fileSize > 0) { obj[QStringLiteral("fileSize")] = fileSize; }
    if (!resumeKey.isEmpty()) { obj[QStringLiteral("resumeKey")] = resumeKey; }
    if (resumeOffset > 0) { obj[QStringLiteral("resumeOffset")] = resumeOffset; }
    if (!clipboardGroup.isEmpty()) { obj[QStringLiteral("clipboardGroup")] = clipboardGroup; }
    if (clipboardLast) { obj[QStringLiteral("clipboardLast")] = clipboardLast; }
    if (!chatText.isEmpty()) { obj[QStringLiteral("chatText")] = chatText; }

    QJsonDocument doc(obj);
    return doc.toJson(QJsonDocument::Compact);
}

static QString jsonString(const QJsonObject &obj, const QString &key)
{
    return obj.value(key).toString();
}

static qint64 jsonInt64(const QJsonObject &obj, const QString &key)
{
    return static_cast<qint64>(obj.value(key).toDouble());
}

ControlMessage ControlMessage::deserialize(const QByteArray &utf8)
{
    ControlMessage msg;
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(utf8, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return msg;
    }

    const auto obj = doc.object();
    msg.type = jsonString(obj, QStringLiteral("type"));
    msg.name = jsonString(obj, QStringLiteral("name"));
    msg.version = jsonString(obj, QStringLiteral("version"));
    msg.hostName = jsonString(obj, QStringLiteral("hostName"));
    msg.platform = jsonString(obj, QStringLiteral("platform"));
    msg.auth = jsonString(obj, QStringLiteral("auth"));

    if (obj.contains(QStringLiteral("displays"))) {
        const auto arr = obj.value(QStringLiteral("displays")).toArray();
        for (const auto &v : arr) {
            const auto dobj = v.toObject();
            DisplayInfo d;
            d.index = dobj.value(QStringLiteral("index")).toInt();
            d.name = jsonString(dobj, QStringLiteral("name"));
            d.x = dobj.value(QStringLiteral("x")).toInt();
            d.y = dobj.value(QStringLiteral("y")).toInt();
            d.width = dobj.value(QStringLiteral("width")).toInt();
            d.height = dobj.value(QStringLiteral("height")).toInt();
            d.primary = dobj.value(QStringLiteral("primary")).toBool();
            msg.displays.append(d);
        }
    }

    msg.viewOnly = obj.value(QStringLiteral("viewOnly")).toBool();
    msg.supportsClipboard = obj.value(QStringLiteral("supportsClipboard")).toBool();
    msg.supportsFileTransfer = obj.value(QStringLiteral("supportsFileTransfer")).toBool();
    msg.supportsAudio = obj.value(QStringLiteral("supportsAudio")).toBool();
    msg.audioCodec = jsonString(obj, QStringLiteral("audioCodec"));
    msg.protocolVersion = obj.value(QStringLiteral("protocolVersion")).toInt();
    msg.display = obj.value(QStringLiteral("display")).toInt();
    msg.maxFps = obj.value(QStringLiteral("maxFps")).toInt();
    msg.quality = obj.value(QStringLiteral("quality")).toInt();
    msg.scale = obj.value(QStringLiteral("scale")).toDouble();
    msg.paused = obj.value(QStringLiteral("paused")).toBool();

    msg.nx = obj.value(QStringLiteral("nx")).toDouble();
    msg.ny = obj.value(QStringLiteral("ny")).toDouble();
    msg.button = jsonString(obj, QStringLiteral("button"));
    msg.down = obj.value(QStringLiteral("down")).toBool();
    msg.vk = obj.value(QStringLiteral("vk")).toInt();
    msg.extended = obj.value(QStringLiteral("extended")).toBool();
    msg.textValue = jsonString(obj, QStringLiteral("text"));
    msg.delta = obj.value(QStringLiteral("delta")).toInt();

    msg.id = obj.value(QStringLiteral("id")).toInt();
    msg.timestampMs = jsonInt64(obj, QStringLiteral("timestampMs"));
    msg.hostTimeMs = jsonInt64(obj, QStringLiteral("hostTimeMs"));

    msg.reason = jsonString(obj, QStringLiteral("reason"));
    msg.message = jsonString(obj, QStringLiteral("message"));
    msg.level = jsonString(obj, QStringLiteral("level"));

    msg.transferId = jsonString(obj, QStringLiteral("transferId"));
    msg.fileName = jsonString(obj, QStringLiteral("fileName"));
    msg.fileSize = jsonInt64(obj, QStringLiteral("fileSize"));
    msg.resumeKey = jsonString(obj, QStringLiteral("resumeKey"));
    msg.resumeOffset = jsonInt64(obj, QStringLiteral("resumeOffset"));
    msg.clipboardGroup = jsonString(obj, QStringLiteral("clipboardGroup"));
    msg.clipboardLast = obj.value(QStringLiteral("clipboardLast")).toBool();
    msg.chatText = jsonString(obj, QStringLiteral("chatText"));

    return msg;
}

ControlMessage ControlMessage::deserialize(const QString &json)
{
    return deserialize(json.toUtf8());
}

// ---- VideoFramePacket ----

QByteArray VideoFramePacket::encode() const
{
    QByteArray out(kHeaderSize + data.size(), '\0');
    auto it = out.data();
    qint32 v;
    v = qToLittleEndian(static_cast<qint32>(width));
    std::memcpy(it, &v, 4); it += 4;
    v = qToLittleEndian(static_cast<qint32>(height));
    std::memcpy(it, &v, 4); it += 4;
    v = qToLittleEndian(static_cast<qint32>(x));
    std::memcpy(it, &v, 4); it += 4;
    v = qToLittleEndian(static_cast<qint32>(y));
    std::memcpy(it, &v, 4); it += 4;
    *it++ = format;
    v = qToLittleEndian(static_cast<qint32>(frameId));
    std::memcpy(it, &v, 4); it += 4;
    qint64 t = qToLittleEndian(static_cast<qint64>(timestampMs));
    std::memcpy(it, &t, 8); it += 8;
    std::memcpy(it, data.constData(), data.size());
    return out;
}

bool VideoFramePacket::decode(const QByteArray &payload, VideoFramePacket &frame)
{
    if (payload.size() < kHeaderSize) {
        return false;
    }

    const auto *data = payload.constData();
    qint32 v;
    std::memcpy(&v, data, 4); frame.width = qFromLittleEndian(v); data += 4;
    std::memcpy(&v, data, 4); frame.height = qFromLittleEndian(v); data += 4;
    std::memcpy(&v, data, 4); frame.x = qFromLittleEndian(v); data += 4;
    std::memcpy(&v, data, 4); frame.y = qFromLittleEndian(v); data += 4;
    frame.format = static_cast<quint8>(*data++);
    std::memcpy(&v, data, 4); frame.frameId = qFromLittleEndian(v); data += 4;
    qint64 t;
    std::memcpy(&t, data, 8); frame.timestampMs = qFromLittleEndian(t); data += 8;

    if (frame.width <= 0 || frame.height <= 0 || frame.width > 32768 || frame.height > 32768) {
        return false;
    }

    frame.data = QByteArray(data, payload.size() - kHeaderSize);
    return true;
}

// ---- FileChunkPacket ----

QByteArray FileChunkPacket::encode() const
{
    QByteArray out(kHeaderSize + data.size(), '\0');
    std::memcpy(out.data(), transferId.constData(), qMin(transferId.size(), 16));
    qint64 v = qToLittleEndian(offset);
    std::memcpy(out.data() + 16, &v, 8);
    std::memcpy(out.data() + kHeaderSize, data.constData(), data.size());
    return out;
}

bool FileChunkPacket::decode(const QByteArray &payload, FileChunkPacket &chunk)
{
    if (payload.size() < kHeaderSize) {
        return false;
    }

    const auto *data = payload.constData();
    chunk.transferId = QByteArray(data, 16);
    qint64 v;
    std::memcpy(&v, data + 16, 8);
    chunk.offset = qFromLittleEndian(v);

    if (chunk.offset < 0) {
        return false;
    }

    chunk.data = QByteArray(data + kHeaderSize, payload.size() - kHeaderSize);
    if (chunk.data.isEmpty() || chunk.data.size() > 65536) {
        return false;
    }

    return true;
}

// ---- SessionPacket ----

SessionPacket SessionPacket::decode(const QByteArray &plaintext)
{
    if (plaintext.size() < 1 || plaintext.size() > SessionPacketCodec::kMaxPlaintextBytes) {
        return {};
    }

    const auto kind = static_cast<PacketKind>(static_cast<quint8>(plaintext[0]));
    const auto payload = plaintext.mid(1);

    switch (kind) {
    case PacketKind::Control: {
        const auto msg = ControlMessage::deserialize(payload);
        if (msg.type.isEmpty()) { return {}; }
        SessionPacket p;
        p.type = Type::Control;
        p.controlMessage = msg;
        return p;
    }
    case PacketKind::Clipboard: {
        SessionPacket p;
        p.type = Type::ClipboardText;
        p.clipboardText = QString::fromUtf8(payload);
        return p;
    }
    case PacketKind::ClipboardImage: {
        SessionPacket p;
        p.type = Type::ClipboardImage;
        p.clipboardImage = payload;
        return p;
    }
    case PacketKind::Audio: {
        if (!AudioRules::isValidChunk(payload)) {
            return {};
        }
        SessionPacket p;
        p.type = Type::Audio;
        p.audioData = payload;
        return p;
    }
    case PacketKind::AudioAdpcm: {
        if (!AudioAdpcmCodec::isValidEncodedChunk(payload)) {
            return {};
        }
        SessionPacket p;
        p.type = Type::AudioAdpcm;
        p.audioAdpcmData = payload;
        return p;
    }
    case PacketKind::VideoFrame: {
        VideoFramePacket frame;
        if (!VideoFramePacket::decode(payload, frame)) { return {}; }
        SessionPacket p;
        p.type = Type::Video;
        p.videoFrame = frame;
        return p;
    }
    case PacketKind::FileChunk: {
        FileChunkPacket chunk;
        if (!FileChunkPacket::decode(payload, chunk)) { return {}; }
        SessionPacket p;
        p.type = Type::FileChunk;
        p.fileChunk = chunk;
        return p;
    }
    default:
        return {};
    }
}

// ---- SessionPacketCodec ----

QByteArray SessionPacketCodec::encode(const ControlMessage &message)
{
    const auto json = message.serialize();
    QByteArray out(1 + json.size(), '\0');
    out[0] = static_cast<char>(PacketKind::Control);
    std::memcpy(out.data() + 1, json.constData(), json.size());
    return out;
}

QByteArray SessionPacketCodec::encodeClipboard(const QString &text)
{
    const auto bytes = text.toUtf8();
    QByteArray out(1 + bytes.size(), '\0');
    out[0] = static_cast<char>(PacketKind::Clipboard);
    std::memcpy(out.data() + 1, bytes.constData(), bytes.size());
    return out;
}

QByteArray SessionPacketCodec::encodeClipboardImage(const QByteArray &png)
{
    QByteArray out(1 + png.size(), '\0');
    out[0] = static_cast<char>(PacketKind::ClipboardImage);
    std::memcpy(out.data() + 1, png.constData(), png.size());
    return out;
}

QByteArray SessionPacketCodec::encodeAudio(const QByteArray &pcm)
{
    if (!AudioRules::isValidChunk(pcm)) {
        return {};
    }
    QByteArray out(1 + pcm.size(), '\0');
    out[0] = static_cast<char>(PacketKind::Audio);
    std::memcpy(out.data() + 1, pcm.constData(), pcm.size());
    return out;
}

QByteArray SessionPacketCodec::encodeAudioAdpcm(const QByteArray &adpcm)
{
    if (!AudioAdpcmCodec::isValidEncodedChunk(adpcm)) {
        return {};
    }
    QByteArray out(1 + adpcm.size(), '\0');
    out[0] = static_cast<char>(PacketKind::AudioAdpcm);
    std::memcpy(out.data() + 1, adpcm.constData(), adpcm.size());
    return out;
}

QByteArray SessionPacketCodec::encode(const VideoFramePacket &frame)
{
    const auto payload = frame.encode();
    QByteArray out(1 + payload.size(), '\0');
    out[0] = static_cast<char>(PacketKind::VideoFrame);
    std::memcpy(out.data() + 1, payload.constData(), payload.size());
    return out;
}

QByteArray SessionPacketCodec::encode(const FileChunkPacket &chunk)
{
    const auto payload = chunk.encode();
    QByteArray out(1 + payload.size(), '\0');
    out[0] = static_cast<char>(PacketKind::FileChunk);
    std::memcpy(out.data() + 1, payload.constData(), payload.size());
    return out;
}

} // namespace drishti
