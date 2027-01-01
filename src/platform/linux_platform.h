#pragma once

#include <QString>
#include <QStringList>

namespace drishti {

/// Human-readable platform capability summary used at startup and in About → Environment.
class LinuxPlatform {
public:
    static QStringList diagnosticLines();
    static QString diagnostics();
};

} // namespace drishti
