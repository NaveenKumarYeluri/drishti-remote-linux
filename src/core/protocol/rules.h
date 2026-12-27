#pragma once

#include <QString>
#include <QList>

namespace drishti {

/// Limits and validation for clipboard sync beyond plain text.
struct ClipboardRules {
    static constexpr int kMaxImageBytes = 12 * 1024 * 1024;
    static constexpr int kMaxFiles = 8;
    static constexpr qint64 kMaxFileBytes = 16LL * 1024 * 1024;
    static constexpr qint64 kMaxFilesTotalBytes = 32LL * 1024 * 1024;

    static bool isPng(const QByteArray &data);
    static bool isValidImage(const QByteArray &png);
};

/// Wire format and limits for host-to-controller audio streaming.
struct AudioRules {
    static constexpr int kSampleRate = 48000;
    static constexpr int kChannels = 2;
    static constexpr int kBitsPerSample = 16;
    static constexpr int kFrameBytes = kChannels * (kBitsPerSample / 8);
    static constexpr int kBytesPerSecond = kSampleRate * kFrameBytes;
    static constexpr int kChunkMilliseconds = 20;
    static constexpr int kChunkBytes = kBytesPerSecond * kChunkMilliseconds / 1000;
    static constexpr int kMaxChunkBytes = 16 * 1024;
    static constexpr int kMinVolume = 0;
    static constexpr int kMaxVolume = 100;
    static constexpr int kDefaultVolume = 80;

    static bool isValidChunk(const QByteArray &pcm);
};

/// Limits and naming rules shared by file senders and receivers.
struct FileTransferRules {
    static constexpr int kChunkSize = 64 * 1024;
    static constexpr qint64 kMaxFileSize = 2LL * 1024 * 1024 * 1024; // 2 GiB
    static constexpr int kMaxFileNameLength = 120;

    static QString sanitizeFileName(const QString &name);
};

/// Validation and normalization rules shared by both chat peers.
struct ChatRules {
    static constexpr int kMaxMessageChars = 2000;
    static constexpr int kMaxHistoryEntries = 200;

    /// Normalizes line endings, strips control characters, trims, and enforces max length.
    static bool normalize(const QString &raw, QString &message, QString &error);
};

/// Tiny STUN-like UDP reflection protocol constants and helpers.
struct UdpReflection {
    static constexpr int kNonceSize = 16;
    static constexpr int kRequestSize = 4 + kNonceSize;
    static constexpr int kResponseSize = 4 + kNonceSize + 4 + 2;

    static QByteArray buildRequest(const QByteArray &nonce);
    static bool parseRequest(const QByteArray &data, QByteArray &nonce);
    static QByteArray buildResponse(const QByteArray &nonce, quint32 ipv4, quint16 port);
    static bool parseResponse(const QByteArray &data, const QByteArray &expectedNonce, quint32 &ipv4, quint16 &port);
};

/// Loopback-only lifecycle control endpoint for the relay server.
struct RelayControl {
    static constexpr const char *kTokenHeader = "X-Drishti-Control-Token";
    static constexpr const char *kTokenEnvVar = "DRISHTI_CONTROL_TOKEN";
    static constexpr const char *kPath = "/internal/control";
    static constexpr const char *kActionPause = "pause";
    static constexpr const char *kActionResume = "resume";
    static constexpr const char *kActionShutdown = "shutdown";
};

} // namespace drishti
