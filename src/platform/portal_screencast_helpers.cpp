#include "portal_screencast_helpers.h"

#include "linux_session.h"

#include <QFileInfo>
#include <QLibrary>
#include <QtGlobal>

#include <unistd.h>

namespace drishti {
namespace {

QString sanitizeToken(const QString &token)
{
    QString result;
    result.reserve(token.size());
    for (const QChar ch : token) {
        const bool safe = (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
            || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
            || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) || ch == QLatin1Char('_');
        result.append(safe ? ch : QLatin1Char('_'));
    }
    return result;
}

} // namespace

QString sanitizePortalBusName(const QString &uniqueName)
{
    QString name = uniqueName;
    if (name.startsWith(QLatin1Char(':'))) {
        name.remove(0, 1);
    }
    name = sanitizeToken(name);
    return name.isEmpty() ? QStringLiteral("unknown") : name;
}

QString portalRequestPath(const QString &busUniqueName, const QString &token)
{
    return QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2")
        .arg(sanitizePortalBusName(busUniqueName), sanitizeToken(token));
}

QString portalSessionPath(const QString &busUniqueName, const QString &token)
{
    return QStringLiteral("/org/freedesktop/portal/desktop/session/%1/%2")
        .arg(sanitizePortalBusName(busUniqueName), sanitizeToken(token));
}

QString portalScreenCastPrerequisiteIssue()
{
    if (LinuxSession::isHeadless()) {
        return QStringLiteral("no Wayland or X11 display session was detected");
    }
    if (qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) {
        const QString systemBusSocket = QStringLiteral("/run/user/%1/bus").arg(static_cast<qulonglong>(::getuid()));
        if (!QFileInfo::exists(systemBusSocket)) {
            return QStringLiteral("the desktop session bus is not reachable");
        }
    }
#ifdef DRISHTI_HAVE_PIPEWIRE
    static const bool pipewireAvailable = []() {
        QLibrary pipewire(QStringLiteral("libpipewire-0.3.so.0"));
        return pipewire.load();
    }();
    if (!pipewireAvailable) {
        return QStringLiteral("the PipeWire runtime library (libpipewire-0.3.so.0) is not installed");
    }
    return {};
#else
    return QStringLiteral("PipeWire headers were not available when Drishti Remote was built");
#endif
}

} // namespace drishti
