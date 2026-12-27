#include "core/protocol/rules.h"

#include <QByteArray>
#include <QString>
#include <QtEndian>
#include <cstring>

namespace drishti {

// ---- ClipboardRules ----

static constexpr unsigned char kPngSignature[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

bool ClipboardRules::isPng(const QByteArray &data)
{
    return data.size() >= 8 && std::memcmp(data.constData(), kPngSignature, 8) == 0;
}

bool ClipboardRules::isValidImage(const QByteArray &png)
{
    return !png.isEmpty() && png.size() <= kMaxImageBytes && isPng(png);
}

// ---- AudioRules ----

bool AudioRules::isValidChunk(const QByteArray &pcm)
{
    return pcm.size() > 0 && pcm.size() <= kMaxChunkBytes && pcm.size() % kFrameBytes == 0;
}

// ---- FileTransferRules ----

QString FileTransferRules::sanitizeFileName(const QString &name)
{
    if (name.trimmed().isEmpty()) {
        return {};
    }

    auto result = name;
    // Remove path separators
    result.replace(QStringLiteral("\\"), QStringLiteral("/"));
    const int lastSlash = result.lastIndexOf(QLatin1Char('/'));
    if (lastSlash >= 0) {
        result = result.mid(lastSlash + 1);
    }

    result = result.trimmed();
    if (result == QStringLiteral(".") || result == QStringLiteral("..")) {
        return {};
    }

    // Replace invalid characters
    const QString invalid = QStringLiteral("<>:\"|?*");
    for (int i = 0; i < result.size(); ++i) {
        const QChar c = result[i];
        if (c.unicode() < 32 || invalid.contains(c)) {
            result[i] = QLatin1Char('_');
        }
    }

    // Trim trailing dots and spaces
    while (result.endsWith(QLatin1Char('.')) || result.endsWith(QLatin1Char(' '))) {
        result.chop(1);
    }

    if (result.isEmpty() || result == QStringLiteral(".") || result == QStringLiteral("..")) {
        return {};
    }

    // Truncate
    if (result.size() > kMaxFileNameLength) {
        result = result.left(kMaxFileNameLength);
    }

    return result;
}

// ---- ChatRules ----

bool ChatRules::normalize(const QString &raw, QString &message, QString &error)
{
    if (raw.trimmed().isEmpty()) {
        error = QStringLiteral("Enter a message to send.");
        return false;
    }

    // Normalize line endings: CRLF → LF, CR → LF
    auto normalized = raw;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    // Strip control characters other than tab/newline
    QString cleaned;
    cleaned.reserve(normalized.size());
    for (const QChar c : normalized) {
        if (c.category() != QChar::Other_Control || c == QLatin1Char('\n') || c == QLatin1Char('\t')) {
            cleaned.append(c);
        }
    }

    cleaned = cleaned.trimmed();
    if (cleaned.isEmpty()) {
        error = QStringLiteral("Enter a message to send.");
        return false;
    }

    if (cleaned.size() > kMaxMessageChars) {
        error = QStringLiteral("Chat messages are limited to %1 characters.").arg(kMaxMessageChars);
        return false;
    }

    message = cleaned;
    error.clear();
    return true;
}

// ---- UdpReflection ----

QByteArray UdpReflection::buildRequest(const QByteArray &nonce)
{
    QByteArray packet(kRequestSize, '\0');
    std::memcpy(packet.data(), "DRR1", 4);
    std::memcpy(packet.data() + 4, nonce.constData(), qMin(nonce.size(), kNonceSize));
    return packet;
}

bool UdpReflection::parseRequest(const QByteArray &data, QByteArray &nonce)
{
    if (data.size() != kRequestSize || std::memcmp(data.constData(), "DRR1", 4) != 0) {
        return false;
    }

    nonce = QByteArray(data.constData() + 4, kNonceSize);
    return true;
}

QByteArray UdpReflection::buildResponse(const QByteArray &nonce, quint32 ipv4, quint16 port)
{
    QByteArray packet(kResponseSize, '\0');
    std::memcpy(packet.data(), "DRA1", 4);
    std::memcpy(packet.data() + 4, nonce.constData(), qMin(nonce.size(), kNonceSize));
    auto ipBytes = qToBigEndian(ipv4);
    std::memcpy(packet.data() + 20, &ipBytes, 4);
    auto portBe = qToBigEndian(port);
    std::memcpy(packet.data() + 24, &portBe, 2);
    return packet;
}

bool UdpReflection::parseResponse(const QByteArray &data, const QByteArray &expectedNonce, quint32 &ipv4, quint16 &port)
{
    if (data.size() != kResponseSize || std::memcmp(data.constData(), "DRA1", 4) != 0
        || expectedNonce.size() != kNonceSize
        || std::memcmp(data.constData() + 4, expectedNonce.constData(), kNonceSize) != 0) {
        return false;
    }

    std::memcpy(&ipv4, data.constData() + 20, 4);
    quint16 portBe;
    std::memcpy(&portBe, data.constData() + 24, 2);
    port = qFromBigEndian(portBe);
    ipv4 = qFromBigEndian(ipv4);
    return port != 0;
}

} // namespace drishti
