#pragma once

#include "core/services/connection_quality.h"

#include <QDateTime>
#include <QString>

namespace drishti {

/// Snapshot of a viewer session's connection and stream health for clipboard reports.
struct SessionDiagnostics {
    QString appVersion = QStringLiteral("unknown");
    QString hostName = QStringLiteral("unknown");
    QString transport = QStringLiteral("unknown");
    QString authentication = QStringLiteral("unknown");
    bool connected = false;
    int roundTripMs = 0;
    int frameWidth = 0;
    int frameHeight = 0;
    int fps = 0;
    qint64 framesReceived = 0;
    qint64 bytesReceived = 0;
    qint64 durationMs = 0;
    QDateTime generatedAtUtc = QDateTime::currentDateTimeUtc();

    ConnectionQuality quality() const;
    QString toText() const;

    static QString formatBytes(qint64 bytes);
    static QString formatDuration(qint64 durationMs);
};

} // namespace drishti
