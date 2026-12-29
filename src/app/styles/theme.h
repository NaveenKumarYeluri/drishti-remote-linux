#pragma once

#include <QString>

class QApplication;

namespace drishti {

class Theme {
public:
    static void apply(QApplication &app, const QString &mode);
};

} // namespace drishti
