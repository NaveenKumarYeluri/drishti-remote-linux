#pragma once

#include "core/protocol/rules.h"

#include <QByteArray>

namespace drishti {

/// IMA ADPCM compression for host-to-controller audio chunks (4:1 vs 16-bit PCM).
/// Each packet is an independently decodable block of 48 kHz stereo frames.
/// Negotiated through the controller hello and session_info.audioCodec; peers that
/// do not advertise support keep receiving legacy PCM packets.
class AudioAdpcmCodec {
public:
    static constexpr const char *kCodecPcm = "pcm";
    static constexpr const char *kCodecAdpcm = "adpcm";
    static constexpr int kHeaderBytes = 12;
    static constexpr int kMinFrames = 1;
    static constexpr int kMaxFrames = AudioRules::kMaxChunkBytes / AudioRules::kFrameBytes;
    static constexpr int kMaxEncodedBytes = kHeaderBytes + 2 * (kMaxFrames / 2);

    static bool isValidEncodedChunk(const QByteArray &adpcm);

    /// Compresses a valid PCM chunk. Returns an empty array for invalid input.
    static QByteArray encodeChunk(const QByteArray &pcm);

    /// Decodes a compressed chunk to 48 kHz/16-bit stereo PCM. Returns false for invalid input.
    static bool decodeChunk(const QByteArray &adpcm, QByteArray &pcm);
};

} // namespace drishti
