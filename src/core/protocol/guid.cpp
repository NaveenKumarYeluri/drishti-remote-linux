#include "core/protocol/guid.h"

#include <QUuid>
#include <algorithm>

namespace drishti {

namespace {

QByteArray hexBytes(const QString &hex)
{
    return QByteArray::fromHex(hex.toLatin1());
}

} // namespace

QString canonicalGuid(const QString &value)
{
    QString hex = value;
    hex.remove(QLatin1Char('{')).remove(QLatin1Char('}')).remove(QLatin1Char('-')).trimmed();
    if (hex.size() != 32) {
        return {};
    }

    for (const QChar ch : hex) {
        const ushort c = ch.unicode();
        const bool hexDigit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hexDigit) {
            return {};
        }
    }

    return QString::fromLatin1("%1-%2-%3-%4-%5")
        .arg(hex.mid(0, 8), hex.mid(8, 4), hex.mid(12, 4), hex.mid(16, 4), hex.mid(20, 12))
        .toLower();
}

QString guidKey(const QString &value)
{
    auto canonical = canonicalGuid(value);
    canonical.remove(QLatin1Char('-'));
    return canonical;
}

QString newGuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toLower();
}

QByteArray guidToWireBytes(const QString &value)
{
    const auto key = guidKey(value);
    if (key.size() != 32) {
        return {};
    }

    const auto canonical = hexBytes(key); // 16 bytes in textual order
    QByteArray wire(16, '\0');
    // Data1 (4 bytes LE)
    wire[0] = canonical[3];
    wire[1] = canonical[2];
    wire[2] = canonical[1];
    wire[3] = canonical[0];
    // Data2 (2 bytes LE)
    wire[4] = canonical[5];
    wire[5] = canonical[4];
    // Data3 (2 bytes LE)
    wire[6] = canonical[7];
    wire[7] = canonical[6];
    // Data4 (8 bytes as-is)
    for (int i = 8; i < 16; ++i) {
        wire[i] = canonical[i];
    }
    return wire;
}

QString guidFromWireBytes(const QByteArray &bytes)
{
    if (bytes.size() < 16) {
        return {};
    }

    QByteArray canonical(16, '\0');
    canonical[0] = bytes[3];
    canonical[1] = bytes[2];
    canonical[2] = bytes[1];
    canonical[3] = bytes[0];
    canonical[4] = bytes[5];
    canonical[5] = bytes[4];
    canonical[6] = bytes[7];
    canonical[7] = bytes[6];
    for (int i = 8; i < 16; ++i) {
        canonical[i] = bytes[i];
    }

    const auto hex = canonical.toHex();
    return canonicalGuid(QString::fromLatin1(hex));
}

} // namespace drishti
