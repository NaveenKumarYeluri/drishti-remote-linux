#include "core/services/session_diagnostics.h"

#include <QStringList>

namespace drishti {

namespace {

QString valueOrUnknown(const QString &value)
{
    return value.trimmed().isEmpty() ? QStringLiteral("unknown") : value.trimmed();
}

} // namespace

ConnectionQuality SessionDiagnostics::quality() const
{
    return ConnectionQualityRules::classify(roundTripMs);
}

QString SessionDiagnostics::toText() const
{
    const ConnectionQuality qualityValue = quality();
    QStringList lines;
    lines.append(QStringLiteral("Drishti Remote session diagnostics"));
    lines.append(QStringLiteral("Generated: ")
                 + generatedAtUtc.toUTC().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss 'UTC'")));
    lines.append(QStringLiteral("App version: ") + valueOrUnknown(appVersion));
    lines.append(QStringLiteral("Status: ")
                 + (connected ? QStringLiteral("Connected") : QStringLiteral("Disconnected")));
    lines.append(QStringLiteral("Host: ") + valueOrUnknown(hostName));
    lines.append(QStringLiteral("Transport: ") + valueOrUnknown(transport));
    lines.append(QStringLiteral("Authentication: ") + valueOrUnknown(authentication));
    if (roundTripMs > 0) {
        lines.append(QStringLiteral("Quality: %1 (RTT %2 ms)")
                         .arg(ConnectionQualityRules::label(qualityValue))
                         .arg(roundTripMs));
    } else {
        lines.append(QStringLiteral("Quality: Unknown (no ping response yet)"));
    }
    if (frameWidth > 0 && frameHeight > 0) {
        lines.append(QStringLiteral("Stream: %1x%2 at %3 fps").arg(frameWidth).arg(frameHeight).arg(fps));
    } else {
        lines.append(QStringLiteral("Stream: waiting for video"));
    }
    lines.append(QStringLiteral("Received: %1 frames, %2").arg(framesReceived).arg(formatBytes(bytesReceived)));
    lines.append(QStringLiteral("Duration: ") + formatDuration(durationMs));
    return lines.join(QLatin1Char('\n'));
}

QString SessionDiagnostics::formatBytes(qint64 bytes)
{
    if (bytes <= 0) {
        return QStringLiteral("0 B");
    }
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    static const char *const units[] = {"KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes) / 1024.0;
    int unit = 0;
    while (value >= 1024.0 && unit < 3) {
        value /= 1024.0;
        ++unit;
    }
    return QStringLiteral("%1 %2").arg(value, 0, 'f', 1).arg(QString::fromLatin1(units[unit]));
}

QString SessionDiagnostics::formatDuration(qint64 durationMs)
{
    if (durationMs < 0) {
        durationMs = 0;
    }
    const qint64 totalSeconds = durationMs / 1000;
    const qint64 hours = totalSeconds / 3600;
    const qint64 minutes = (totalSeconds / 60) % 60;
    const qint64 seconds = totalSeconds % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'));
}

} // namespace drishti
