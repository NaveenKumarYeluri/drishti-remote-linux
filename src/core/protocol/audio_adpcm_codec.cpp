#include "core/protocol/audio_adpcm_codec.h"

#include <QtEndian>
#include <algorithm>
#include <cstring>

namespace drishti {

namespace {

constexpr int kStepTable[] = {
    7,    8,    9,    10,   11,   12,   13,   14,   16,   17,   19,   21,   23,   25,   28,   31,
    34,   37,   41,   45,   50,   55,   60,   66,   73,   80,   88,   97,   107,  118,  130,  143,
    157,  173,  190,  209,  230,  253,  279,  307,  337,  371,  408,  449,  494,  544,  598,  658,
    724,  796,  876,  963,  1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
    3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};
constexpr int kStepTableSize = static_cast<int>(sizeof(kStepTable) / sizeof(kStepTable[0]));

constexpr int kIndexTable[] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8,
};

quint16 readUInt16(const char *data)
{
    quint16 value = 0;
    std::memcpy(&value, data, sizeof(value));
    return qFromLittleEndian(value);
}

qint16 readInt16(const char *data)
{
    qint16 value = 0;
    std::memcpy(&value, data, sizeof(value));
    return qFromLittleEndian(value);
}

void writeUInt16(char *data, quint16 value)
{
    const quint16 le = qToLittleEndian(value);
    std::memcpy(data, &le, sizeof(le));
}

void writeInt16(char *data, qint16 value)
{
    const qint16 le = qToLittleEndian(value);
    std::memcpy(data, &le, sizeof(le));
}

int encodeSample(int sample, int &predictor, int &stepIndex)
{
    const int step = kStepTable[stepIndex];
    int diff = sample - predictor;
    int code = 0;
    if (diff < 0) {
        code = 8;
        diff = -diff;
    }

    int delta = step >> 3;
    if (diff >= step) {
        code |= 4;
        diff -= step;
        delta += step;
    }

    int halfStep = step >> 1;
    if (diff >= halfStep) {
        code |= 2;
        diff -= halfStep;
        delta += halfStep;
    }

    const int quarterStep = step >> 2;
    if (diff >= quarterStep) {
        code |= 1;
        delta += quarterStep;
    }

    if ((code & 8) != 0) {
        delta = -delta;
    }

    predictor = std::clamp(predictor + delta, -32768, 32767);
    stepIndex = std::clamp(stepIndex + kIndexTable[code], 0, kStepTableSize - 1);
    return code;
}

int decodeSample(int code, int &predictor, int &stepIndex)
{
    const int step = kStepTable[stepIndex];
    int delta = step >> 3;
    if ((code & 4) != 0) {
        delta += step;
    }
    if ((code & 2) != 0) {
        delta += step >> 1;
    }
    if ((code & 1) != 0) {
        delta += step >> 2;
    }
    if ((code & 8) != 0) {
        delta = -delta;
    }

    predictor = std::clamp(predictor + delta, -32768, 32767);
    stepIndex = std::clamp(stepIndex + kIndexTable[code & 0x0F], 0, kStepTableSize - 1);
    return predictor;
}

void writeNibble(char *output, int start, int sampleIndex, int code)
{
    const int offset = start + (sampleIndex >> 1);
    auto value = static_cast<unsigned char>(output[offset]);
    if ((sampleIndex & 1) == 0) {
        value = static_cast<unsigned char>((value & 0xF0) | (code & 0x0F));
    } else {
        value = static_cast<unsigned char>((value & 0x0F) | ((code & 0x0F) << 4));
    }
    output[offset] = static_cast<char>(value);
}

int readNibble(const QByteArray &input, int start, int sampleIndex)
{
    const auto value = static_cast<unsigned char>(input.at(start + (sampleIndex >> 1)));
    return (sampleIndex & 1) == 0 ? (value & 0x0F) : ((value >> 4) & 0x0F);
}

void writePcmSample(char *pcm, int frame, int channel, int sample)
{
    const int offset = frame * AudioRules::kFrameBytes + channel * 2;
    writeInt16(pcm + offset, static_cast<qint16>(sample));
}

} // namespace

bool AudioAdpcmCodec::isValidEncodedChunk(const QByteArray &adpcm)
{
    if (adpcm.size() < kHeaderBytes) {
        return false;
    }
    const int frames = readUInt16(adpcm.constData());
    if (frames < kMinFrames || frames > kMaxFrames) {
        return false;
    }
    if (adpcm.size() != kHeaderBytes + 2 * (frames / 2)) {
        return false;
    }
    for (int channel = 0; channel < AudioRules::kChannels; ++channel) {
        const int header = 4 + channel * 4;
        const int stepIndex = static_cast<unsigned char>(adpcm.at(header + 2));
        if (stepIndex >= kStepTableSize) {
            return false;
        }
    }
    return true;
}

QByteArray AudioAdpcmCodec::encodeChunk(const QByteArray &pcm)
{
    if (!AudioRules::isValidChunk(pcm)) {
        return {};
    }

    const int frames = pcm.size() / AudioRules::kFrameBytes;
    const int nibbleBytes = frames / 2;
    QByteArray output(kHeaderBytes + 2 * nibbleBytes, '\0');
    writeUInt16(output.data(), static_cast<quint16>(frames));
    writeUInt16(output.data() + 2, 0);

    for (int channel = 0; channel < AudioRules::kChannels; ++channel) {
        const int header = 4 + channel * 4;
        const int outNibbles = kHeaderBytes + channel * nibbleBytes;
        int predictor = readInt16(pcm.constData() + channel * 2);
        int stepIndex = 0;
        writeInt16(output.data() + header, static_cast<qint16>(predictor));
        output[header + 2] = static_cast<char>(stepIndex);
        output[header + 3] = '\0';

        for (int frame = 1; frame < frames; ++frame) {
            const int sampleOffset = frame * AudioRules::kFrameBytes + channel * 2;
            const int sample = readInt16(pcm.constData() + sampleOffset);
            const int code = encodeSample(sample, predictor, stepIndex);
            writeNibble(output.data(), outNibbles, frame - 1, code);
        }
    }

    return output;
}

bool AudioAdpcmCodec::decodeChunk(const QByteArray &adpcm, QByteArray &pcm)
{
    if (!isValidEncodedChunk(adpcm)) {
        return false;
    }

    const int frames = readUInt16(adpcm.constData());
    const int nibbleBytes = frames / 2;
    QByteArray decoded(frames * AudioRules::kFrameBytes, '\0');
    for (int channel = 0; channel < AudioRules::kChannels; ++channel) {
        const int header = 4 + channel * 4;
        const int inNibbles = kHeaderBytes + channel * nibbleBytes;
        int predictor = readInt16(adpcm.constData() + header);
        int stepIndex = static_cast<unsigned char>(adpcm.at(header + 2));
        writePcmSample(decoded.data(), 0, channel, predictor);

        for (int frame = 1; frame < frames; ++frame) {
            const int code = readNibble(adpcm, inNibbles, frame - 1);
            predictor = decodeSample(code, predictor, stepIndex);
            writePcmSample(decoded.data(), frame, channel, predictor);
        }
    }

    pcm = decoded;
    return true;
}

} // namespace drishti
