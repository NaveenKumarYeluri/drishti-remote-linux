#pragma once

#include "core/storage/app_settings.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace drishti {

/// Helpers for the saved-device address book, matching the Windows edition's behavior.
class AddressBook {
public:
    static QString allFilter() { return QStringLiteral("All"); }
    static QString favoritesFilter() { return QStringLiteral("Favorites"); }
    static QString ungroupedFilter() { return QStringLiteral("Ungrouped"); }

    /// Accepts "123456789" and common formatted variants such as "123 456 789" or "123-456-789".
    static QString normalizeDeviceIdInput(const QString &input);
    /// Canonical "host:port" (bracketing IPv6 hosts) stored in the address book.
    static QString canonicalDirectTarget(const QString &host, int port);

    static QString modeOf(const SavedDevice &device);
    static QString targetOf(const SavedDevice &device);
    static QString displayNameOf(const SavedDevice &device);

    static SavedDevice *find(AppSettings &settings, const QString &mode, const QString &target);
    static const SavedDevice *find(const AppSettings &settings, const QString &mode, const QString &target);
    static bool remove(AppSettings &settings, const QString &mode, const QString &target);

    /// Per-device relay override for a 9-digit ID, or empty when the default relay is used.
    static QString relayOverride(const AppSettings &settings, const QString &deviceId);
    static QString resolvedRelayUrl(const AppSettings &settings, const QString &deviceId);

    /// Records a successful connection, merging name/group/favorite/relay override with an existing entry.
    static void recordConnection(AppSettings &settings, const QString &mode, const QString &target,
                                 const QString &hostName, const QString &usedRelayUrl);

    /// Distinct non-empty group names sorted case-insensitively.
    static QStringList groups(const AppSettings &settings);
    /// Saves the normalized address book.
    static bool applyEdit(AppSettings &settings, const QString &mode, const QString &target,
                          const QString &name, const QString &group, bool favorite,
                          const QString &relayUrl, QString *error = nullptr);
    static QList<SavedDevice> filtered(const AppSettings &settings, const QString &search,
                                       const QString &groupFilter);
};

} // namespace drishti
