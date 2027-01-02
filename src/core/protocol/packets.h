#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace drishti {

/// Packet kind identifiers used after AES-GCM sealing.
enum class PacketKind : quint8 {
    VideoFrame = 1,
    Control = 2,
    Clipboard = 3,
    FileChunk = 4,
    ClipboardImage = 5,
    Audio = 6,
    AudioAdpcm = 7,
};

/// Well-known values for ControlMessage::type.
struct ControlTypes {
    // Controller -> Host
    static constexpr const char *kHello = "hello";
    static constexpr const char *kSelectDisplay = "select_display";
    static constexpr const char *kSetStream = "set_stream";
    static constexpr const char *kMouseMove = "mouse_move";
    static constexpr const char *kMouseButton = "mouse_button";
    static constexpr const char *kMouseWheel = "mouse_wheel";
    static constexpr const char *kKey = "key";
    static constexpr const char *kText = "text";
    static constexpr const char *kClipboardGet = "clipboard_get";
    static constexpr const char *kClipboardSet = "clipboard_set";
    static constexpr const char *kPing = "ping";
    static constexpr const char *kDisconnect = "disconnect";
    static constexpr const char *kFileStart = "file_start";
    static constexpr const char *kFileComplete = "file_complete";
    static constexpr const char *kFileCancel = "file_cancel";

    // Controller <-> Host
    static constexpr const char *kChat = "chat";

    // Host -> Controller
    static constexpr const char *kAccepted = "accepted";
    static constexpr const char *kRejected = "rejected";
    static constexpr const char *kSessionInfo = "session_info";
    static constexpr const char *kPong = "pong";
    static constexpr const char *kClipboard = "clipboard";
    static constexpr const char *kNotice = "notice";
    static constexpr const char *kError = "error";
    static constexpr const char *kFileAccept = "file_accept";
    static constexpr const char *kFileDone = "file_done";
    static constexpr const char *kFileError = "file_error";

    // Host -> Controller: host-initiated file transfer
    static constexpr const char *kHostFileStart = "host_file_start";
    static constexpr const char *kHostFileComplete = "host_file_complete";
    static constexpr const char *kHostFileCancel = "host_file_cancel";

    // Controller -> Host: responses to a host-initiated file transfer
    static constexpr const char *kHostFileAccept = "host_file_accept";
    static constexpr const char *kHostFileReject = "host_file_reject";
    static constexpr const char *kHostFileDone = "host_file_done";
    static constexpr const char *kHostFileError = "host_file_error";

    static constexpr const char *kAuthCode = "code";
    static constexpr const char *kAuthPassword = "password";
};

struct MouseButtons {
    static constexpr const char *kLeft = "left";
    static constexpr const char *kRight = "right";
    static constexpr const char *kMiddle = "middle";
};

struct DisplayInfo {
    int index = 0;
    QString name;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool primary = false;

    QString label() const;
};

/// A flat, nullable-field control DTO used for every JSON control message.
struct ControlMessage {
    QString type;

    // hello / session_info / generic identity
    QString name;
    QString version;
    QString hostName;
    QString platform;
    QString auth;

    // session_info
    QList<DisplayInfo> displays;
    bool viewOnly = false;
    bool supportsClipboard = false;
    bool supportsFileTransfer = false;
    bool supportsAudio = false;
    QString audioCodec;
    int protocolVersion = 0;

    // display + stream control
    int display = 0;
    int maxFps = 0;
    int quality = 0;
    double scale = 0.0;
    bool paused = false;

    // input
    double nx = 0.0;
    double ny = 0.0;
    QString button;
    bool down = false;
    int vk = 0;
    bool extended = false;
    QString textValue;
    int delta = 0;

    // ping / pong
    int id = 0;
    qint64 timestampMs = 0;
    qint64 hostTimeMs = 0;

    // clipboard / notice / error / rejection
    QString reason;
    QString message;
    QString level;

    // file transfer
    QString transferId;
    QString fileName;
    qint64 fileSize = 0;
    QString resumeKey;
    qint64 resumeOffset = 0;

    // clipboard file sync
    QString clipboardGroup;
    bool clipboardLast = false;

    // in-session chat
    QString chatText;

    // Serialization
    QByteArray serialize() const;
    static ControlMessage deserialize(const QByteArray &utf8);
    static ControlMessage deserialize(const QString &json);
};

struct VideoFramePacket {
    static constexpr quint8 kFormatJpeg = 0;
    static constexpr int kHeaderSize = 29; // 4+4+4+4+1+4+8

    int width = 0;
    int height = 0;
    int x = 0;
    int y = 0;
    quint8 format = kFormatJpeg;
    int frameId = 0;
    qint64 timestampMs = 0;
    QByteArray data;

    QByteArray encode() const;
    static bool decode(const QByteArray &payload, VideoFramePacket &frame);
};

struct FileChunkPacket {
    static constexpr int kHeaderSize = 24; // 16-byte transfer GUID + 8-byte offset

    QByteArray transferId; // 16 bytes (binary GUID)
    qint64 offset = 0;
    QByteArray data;

    QByteArray encode() const;
    static bool decode(const QByteArray &payload, FileChunkPacket &chunk);
};

/// All session packet kinds as a variant-like union.
struct SessionPacket {
    enum class Type { Video, Control, ClipboardText, ClipboardImage, Audio, AudioAdpcm, FileChunk, Invalid };

    Type type = Type::Invalid;
    VideoFramePacket videoFrame;
    ControlMessage controlMessage;
    QString clipboardText;
    QByteArray clipboardImage;
    QByteArray audioData;
    QByteArray audioAdpcmData;
    FileChunkPacket fileChunk;

    static SessionPacket decode(const QByteArray &plaintext);
};

/// Serialization helpers for session packets.
class SessionPacketCodec {
public:
    static constexpr int kMaxPlaintextBytes = 16 * 1024 * 1024;

    static QByteArray encode(const ControlMessage &message);
    static QByteArray encodeClipboard(const QString &text);
    static QByteArray encodeClipboardImage(const QByteArray &png);
    static QByteArray encodeAudio(const QByteArray &pcm);
    static QByteArray encodeAudioAdpcm(const QByteArray &adpcm);
    static QByteArray encode(const VideoFramePacket &frame);
    static QByteArray encode(const FileChunkPacket &chunk);
};

} // namespace drishti
