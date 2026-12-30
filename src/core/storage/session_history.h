#pragma once

#include "core/storage/app_settings.h"

#include <QString>

namespace drishti {

/// Presentation-friendly view of a SessionHistoryEntry, shared by the Sessions page and tests.
struct SessionHistoryView {
    QString peerName;
    QString directionLabel;
    QString modeLabel;
    QString authLabel;
    QString outcomeLabel;
    QString detailLine;
    QString durationText;
    QString whenText;
    bool incoming = false;
    bool success = false;
    bool failure = false;
};

/// Formatting and outcome helpers for the session history list.
class SessionHistoryRules {
public:
    static SessionHistoryView describe(const SessionHistoryEntry &entry);
    static QString formatDuration(int seconds);
    static QString modeLabel(const QString &mode);
    static QString authLabel(const QString &authMode);
    static QString outcomeLabel(const QString &outcome, bool *success = nullptr, bool *failure = nullptr);
    /// Maps a transport/session close reason to a stored outcome token.
    static QString outcomeForCloseReason(const QString &reason);
};

} // namespace drishti
