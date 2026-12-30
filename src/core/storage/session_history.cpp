#include "core/storage/session_history.h"

#include "core/session/handshake.h"

#include <QLocale>

namespace drishti {

SessionHistoryView SessionHistoryRules::describe(const SessionHistoryEntry &entry)
{
    SessionHistoryView view;
    view.incoming = entry.direction.compare(QStringLiteral("incoming"), Qt::CaseInsensitive) == 0;
    view.peerName = entry.peerName.trimmed().isEmpty() ? QStringLiteral("Unknown device") : entry.peerName.trimmed();
    view.directionLabel = view.incoming ? QStringLiteral("Incoming") : QStringLiteral("Outgoing");
    view.modeLabel = modeLabel(entry.mode);
    view.authLabel = authLabel(entry.authMode);
    view.outcomeLabel = outcomeLabel(entry.outcome, &view.success, &view.failure);
    view.durationText = formatDuration(entry.durationSeconds);
    const QDateTime local = entry.timestampUtc.isValid() ? entry.timestampUtc.toLocalTime()
                                                         : QDateTime::currentDateTime();
    view.whenText = QLocale().toString(local, QStringLiteral("MMM d, HH:mm"));
    view.detailLine = QStringLiteral("%1 · %2 · %3").arg(view.directionLabel, view.modeLabel, view.authLabel);
    return view;
}

QString SessionHistoryRules::formatDuration(int seconds)
{
    if (seconds <= 0) {
        return {};
    }
    if (seconds < 60) {
        return QStringLiteral("%1s").arg(seconds);
    }
    const int minutes = seconds / 60;
    const int remainder = seconds % 60;
    if (minutes < 60) {
        return remainder == 0 ? QStringLiteral("%1m").arg(minutes)
                              : QStringLiteral("%1m %2s").arg(minutes).arg(remainder);
    }
    const int hours = minutes / 60;
    const int remainingMinutes = minutes % 60;
    return remainingMinutes == 0 ? QStringLiteral("%1h").arg(hours)
                                 : QStringLiteral("%1h %2m").arg(hours).arg(remainingMinutes);
}

QString SessionHistoryRules::modeLabel(const QString &mode)
{
    if (mode.compare(QStringLiteral("direct"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("Direct");
    }
    if (mode.compare(QStringLiteral("p2p"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("Direct P2P");
    }
    return QStringLiteral("Relay");
}

QString SessionHistoryRules::authLabel(const QString &authMode)
{
    return authMode.compare(QStringLiteral("password"), Qt::CaseInsensitive) == 0
        ? QStringLiteral("Password") : QStringLiteral("One-time code");
}

QString SessionHistoryRules::outcomeLabel(const QString &outcome, bool *success, bool *failure)
{
    struct Mapping {
        const char *token;
        const char *label;
        bool success;
        bool failure;
    };
    const QString code = outcome.trimmed().isEmpty() ? QStringLiteral("completed") : outcome.trimmed();
    if (code == QLatin1String(HandshakeErrors::kRejected)) {
        if (success) *success = false;
        if (failure) *failure = true;
        return QStringLiteral("Declined");
    }
    if (code == QLatin1String(HandshakeErrors::kApprovalTimeout)) {
        if (success) *success = false;
        if (failure) *failure = true;
        return QStringLiteral("Timed out");
    }
    if (code == QLatin1String(HandshakeErrors::kAuthFailed)) {
        if (success) *success = false;
        if (failure) *failure = true;
        return QStringLiteral("Wrong credentials");
    }
    if (code == QLatin1String(HandshakeErrors::kConnectionClosed)) {
        if (success) *success = true;
        if (failure) *failure = false;
        return QStringLiteral("Disconnected");
    }
    if (code == QLatin1String(HandshakeErrors::kUnattendedDisabled)) {
        if (success) *success = false;
        if (failure) *failure = true;
        return QStringLiteral("Unattended off");
    }
    if (code == QLatin1String(HandshakeErrors::kConnectionsDisabled)) {
        if (success) *success = false;
        if (failure) *failure = true;
        return QStringLiteral("Host not accepting");
    }
    const Mapping mappings[] = {
        {"completed", "Completed", true, false},
        {"closed", "Closed", true, false},
        {"disconnected", "Disconnected", true, false},
        {"error", "Failed", false, true},
        {"connection_lost", "Connection lost", false, true},
        {"security_error", "Security error", false, true},
    };
    for (const Mapping &mapping : mappings) {
        if (code == QLatin1String(mapping.token)) {
            if (success) *success = mapping.success;
            if (failure) *failure = mapping.failure;
            return QString::fromLatin1(mapping.label);
        }
    }
    if (success) *success = false;
    if (failure) *failure = false;
    return code;
}

QString SessionHistoryRules::outcomeForCloseReason(const QString &reason)
{
    const QString clean = reason.trimmed().toLower();
    if (clean == QLatin1String("security_error")) {
        return QStringLiteral("security_error");
    }
    if (clean == QLatin1String("disconnect") || clean == QLatin1String("disconnected")
        || clean == QLatin1String("closed") || clean == QLatin1String("host_closed")
        || clean == QLatin1String("hosting_stopped") || clean == QLatin1String("disposed")
        || clean == QLatin1String("connection_closed")) {
        return QStringLiteral("completed");
    }
    return QStringLiteral("connection_lost");
}

} // namespace drishti
