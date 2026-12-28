#include "linux_session.h"

#include <cstdlib>

namespace drishti {

LinuxSessionType LinuxSession::detect()
{
    const QString xdgType = QString::fromLocal8Bit(std::getenv("XDG_SESSION_TYPE")).toLower();
    const QString waylandDisplay = QString::fromLocal8Bit(std::getenv("WAYLAND_DISPLAY"));
    const QString display = QString::fromLocal8Bit(std::getenv("DISPLAY"));

    if (xdgType == QStringLiteral("wayland") || !waylandDisplay.isEmpty()) {
        return LinuxSessionType::Wayland;
    }
    if (xdgType == QStringLiteral("x11") || !display.isEmpty()) {
        return LinuxSessionType::X11;
    }
    return LinuxSessionType::Headless;
}

QString LinuxSession::typeName(LinuxSessionType type)
{
    switch (type) {
    case LinuxSessionType::X11: return QStringLiteral("X11");
    case LinuxSessionType::Wayland: return QStringLiteral("Wayland");
    case LinuxSessionType::Headless: return QStringLiteral("Headless");
    }
    return QStringLiteral("Unknown");
}

bool LinuxSession::isWayland()
{
    return detect() == LinuxSessionType::Wayland;
}

bool LinuxSession::isX11()
{
    return detect() == LinuxSessionType::X11;
}

bool LinuxSession::isHeadless()
{
    return detect() == LinuxSessionType::Headless;
}

} // namespace drishti
