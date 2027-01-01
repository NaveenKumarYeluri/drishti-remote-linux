#pragma once

#include <QString>

namespace drishti {

class XdgAutostart {
public:
    static bool isEnabled();
    /// Writes or removes the XDG autostart entry. When enabling, `executablePath`
    /// defaults to the current application's absolute executable path.
    static bool setEnabled(bool enabled, const QString &executablePath = QString());
};

} // namespace drishti
