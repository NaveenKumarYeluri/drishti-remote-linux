#pragma once

#include <QString>

namespace drishti {

class XdgAutostart {
public:
    static bool isEnabled();
    static bool setEnabled(bool enabled);
};

} // namespace drishti
