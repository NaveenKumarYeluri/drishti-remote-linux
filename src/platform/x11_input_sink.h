#pragma once

#include "core/platform/abstractions.h"
#include <QObject>

namespace drishti {

class X11InputSink : public QObject, public IInputSink {
    Q_OBJECT
public:
    explicit X11InputSink(QObject *parent = nullptr);
    ~X11InputSink() override;

    bool initialize();
    void mouseMove(double nx, double ny, const DisplayInfo &display) override;
    void mouseButton(const QString &button, bool down, double nx, double ny,
                     const DisplayInfo &display) override;
    void mouseWheel(int delta) override;
    void key(int virtualKey, bool down, bool extended) override;
    void text(const QString &value) override;
    void releaseAll() override;

private:
    class Private;
    Private *d = nullptr;
};

} // namespace drishti
