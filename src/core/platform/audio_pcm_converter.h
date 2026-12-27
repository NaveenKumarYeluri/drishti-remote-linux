#pragma once

#include <QByteArray>
#include <cmath>

namespace drishti {

/// Describes a platform audio mix format before conversion to the wire format.
struct AudioInputFormat {
    int sampleRate = 48000;
    int channels = 2;
    int bitsPerSample = 16;
    bool isFloat = false;
};

/// Streaming converter from float/integer PCM in the platform mix format to
/// 48 kHz, 16-bit stereo little-endian PCM. Uses linear interpolation and drops trailing partial frames.
class AudioPcmConverter {
public:
    explicit AudioPcmConverter(const AudioInputFormat &input);

    QByteArray convert(const QByteArray &input);

    int inputFrameBytes() const { return m_frameBytes; }

private:
    float decodeSample(const char *frame, int channel) const;
    void emitSample(float value);

    AudioInputFormat m_input;
    int m_bytesPerSample;
    int m_frameBytes;
    double m_step;
    float m_previousLeft = 0.0f;
    float m_previousRight = 0.0f;
    bool m_hasPrevious = false;
    double m_position = 0.0;
    QByteArray m_output;
};

} // namespace drishti
