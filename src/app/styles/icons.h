#pragma once

#include <QIcon>
#include <QPixmap>
#include <QString>

namespace drishti {

/// Generates line-style icons in the style of the Windows edition's Segoe MDL2 glyphs,
/// tinted to match the active theme.
class Icons {
public:
    enum class Name {
        Home,
        Connect,
        Sessions,
        Settings,
        About,
        Lock,
        Shield,
        Copy,
        Refresh,
        Monitor,
        Globe,
        Chat,
        File,
        Send,
        Speaker,
        Record,
        Recordings,
        Info,
        Warning,
    };

    static QPixmap pixmap(Name name, const QString &color, int size);
    static QIcon appIcon();
};

} // namespace drishti
