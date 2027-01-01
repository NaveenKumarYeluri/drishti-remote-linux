#pragma once

#include <QString>

namespace drishti {

/// Converts a D-Bus unique bus name (for example ":1.354") to the escaped element used
/// in xdg-desktop-portal request and session object paths ("1_354").
QString sanitizePortalBusName(const QString &uniqueName);

QString portalRequestPath(const QString &busUniqueName, const QString &token);
QString portalSessionPath(const QString &busUniqueName, const QString &token);

/// Returns an empty string when the basic runtime prerequisites for Wayland screen capture
/// (a graphical session, a reachable session bus, and the PipeWire runtime) look available;
/// otherwise returns a short user-facing reason. Does not contact the portal service.
QString portalScreenCastPrerequisiteIssue();

} // namespace drishti
