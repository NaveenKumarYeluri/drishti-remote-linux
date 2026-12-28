#include "xdg_autostart.h"
#include "linux_paths.h"

#include <QFile>
#include <QFileInfo>
#include <QTextStream>

namespace drishti {

bool XdgAutostart::isEnabled()
{
    return QFileInfo::exists(LinuxPaths::autostartFilePath());
}

bool XdgAutostart::setEnabled(bool enabled)
{
    const QString path = LinuxPaths::autostartFilePath();
    if (!enabled) {
        if (QFileInfo::exists(path)) {
            return QFile::remove(path);
        }
        return true;
    }

    LinuxPaths::ensureDirectories();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    QTextStream out(&file);
    out << "[Desktop Entry]\n"
        << "Type=Application\n"
        << "Name=Drishti Remote\n"
        << "Comment=Secure Remote Desktop and Support\n"
        << "Exec=drishti-remote\n"
        << "Icon=drishti\n"
        << "Terminal=false\n"
        << "Categories=Network;RemoteAccess;\n"
        << "X-GNOME-Autostart-enabled=true\n";
    file.close();
    return true;
}

} // namespace drishti
