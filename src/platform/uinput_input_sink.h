#pragma once

#include "core/platform/abstractions.h"

#include <QObject>
#include <QString>

namespace drishti {

/// Wayland-friendly input injection through /dev/uinput: a virtual keyboard and an absolute
/// pointer. Requires write access to /dev/uinput (uinput kernel module, input group or udev rule).
class UinputInputSink : public QObject, public IInputSink {
    Q_OBJECT
public:
    explicit UinputInputSink(QObject *parent = nullptr);
    ~UinputInputSink() override;

    bool initialize();
    bool isInitialized() const;
    QString lastError() const;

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
