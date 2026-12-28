#pragma once

#include "core/platform/abstractions.h"
#include <QObject>

namespace drishti {

class X11ScreenCapture : public QObject, public IScreenCapture {
    Q_OBJECT
public:
    explicit X11ScreenCapture(QObject *parent = nullptr);
    ~X11ScreenCapture() override;

    bool initialize();
    QList<DisplayInfo> displays() override;
    bool capture(const DisplayInfo &display, int jpegQuality, double scale, bool includeCursor,
                 CapturedScreen &out) override;
    bool isAvailable() const;

private:
    class Private;
    Private *d = nullptr;
};

} // namespace drishti
