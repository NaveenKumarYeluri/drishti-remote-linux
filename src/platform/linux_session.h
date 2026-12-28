#pragma once

#include <QString>

namespace drishti {

enum class LinuxSessionType {
    X11,
    Wayland,
    Headless
};

class LinuxSession {
public:
    static LinuxSessionType detect();
    static QString typeName(LinuxSessionType type);
    static bool isWayland();
    static bool isX11();
    static bool isHeadless();
};

} // namespace drishti
