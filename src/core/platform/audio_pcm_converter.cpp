#include "core/platform/audio_pcm_converter.h"

#include "core/protocol/rules.h"

#include <QtEndian>
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace drishti {

AudioPcmConverter::AudioPcmConverter(const AudioInputFormat &input)
    : m_input(input)
{
    if (input.sampleRate < 1 || input.sampleRate > 384000) {
        throw std::invalid_argument("Unsupported sample rate.");
    }
    if (input.channels < 1 || input.channels > 16) {
        throw std::invalid_argument("Unsupported channel count.");
    }
    if (input.isFloat && input.bitsPerSample != 32) {
        throw std::invalid_argument("Floating-point input must be 32-bit.");
    }
    if (!input.isFloat && input.bitsPerSample != 16 && input.bitsPerSample != 24
        && input.bitsPerSample != 32) {
        throw std::invalid_argument("Unsupported PCM sample size.");
    }
    m_bytesPerSample = input.bitsPerSample / 8;
    m_frameBytes = m_bytesPerSample * input.channels;
    m_step = static_cast<double>(input.sampleRate) / static_cast<double>(AudioRules::kSampleRate);
}

float AudioPcmConverter::decodeSample(const char *frame, int channel) const
{
    const char *p = frame + channel * m_bytesPerSample;
    if (m_input.isFloat) {
        qint32 bits = 0;
        std::memcpy(&bits, p, 4);
        float value = 0.0f;
        std::memcpy(&value, &bits, 4);
        return std::isfinite(value) ? value : 0.0f;
    }
    if (m_input.bitsPerSample == 16) {
        return static_cast<float>(qFromLittleEndian<qint16>(reinterpret_cast<const uchar *>(p))) / 32768.0f;
    }
    if (m_input.bitsPerSample == 24) {
        qint32 value = static_cast<quint8>(p[0]) | (static_cast<qint32>(static_cast<quint8>(p[1])) << 8)
            | (static_cast<qint32>(static_cast<quint8>(p[2])) << 16);
        if (value & 0x800000) {
            value |= ~0xFFFFFF;
        }
        return static_cast<float>(value) / 8388608.0f;
    }
    return static_cast<float>(qFromLittleEndian<qint32>(reinterpret_cast<const uchar *>(p))) / 2147483648.0f;
}

void AudioPcmConverter::emitSample(float value)
{
    const float clamped = std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
    const qint32 scaled = static_cast<qint32>(std::lround(clamped * 32767.0f));
    const qint16 sample = static_cast<qint16>(std::clamp(scaled, -32768, 32767));
    uchar bytes[2];
    qToLittleEndian<qint16>(sample, bytes);
    m_output.append(reinterpret_cast<const char *>(bytes), 2);
}

QByteArray AudioPcmConverter::convert(const QByteArray &input)
{
    m_output.clear();
    if (m_frameBytes <= 0 || input.size() < m_frameBytes) {
        return {};
    }
    const int frames = input.size() / m_frameBytes;
    for (int i = 0; i < frames; ++i) {
        const char *frame = input.constData() + i * m_frameBytes;
        const float left = decodeSample(frame, 0);
        const float right = m_input.channels > 1 ? decodeSample(frame, 1) : left;
        if (!m_hasPrevious) {
            m_previousLeft = left;
            m_previousRight = right;
            m_hasPrevious = true;
            m_position = 0.0;
            continue;
        }
        while (m_position < 1.0) {
            const float t = static_cast<float>(m_position);
            emitSample(m_previousLeft + (left - m_previousLeft) * t);
            emitSample(m_previousRight + (right - m_previousRight) * t);
            m_position += m_step;
        }
        m_position -= 1.0;
        m_previousLeft = left;
        m_previousRight = right;
    }
    return m_output;
}

} // namespace drishti
