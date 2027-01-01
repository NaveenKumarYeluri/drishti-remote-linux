#include "uinput_input_sink.h"

#include "evdev_key_map.h"

#include <QGuiApplication>
#include <QRect>
#include <QScreen>
#include <QSet>
#include <QThread>
#include <QtGlobal>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <linux/input-event-codes.h>
#include <linux/input.h>
#include <linux/uinput.h>

namespace drishti {
namespace {

QString describeErrno(const QString &action, int errorCode)
{
    const QString detail = QString::fromLocal8Bit(std::strerror(errorCode));
    if (errorCode == EACCES || errorCode == EPERM) {
        return QStringLiteral("%1 (%2). Grant write access to /dev/uinput (for example add your "
                              "user to the input group or install the Drishti udev rule).")
            .arg(action, detail);
    }
    if (errorCode == ENOENT) {
        return QStringLiteral("%1 (%2). The uinput kernel module may not be loaded.").arg(action, detail);
    }
    return QStringLiteral("%1 (%2).").arg(action, detail);
}

int openUinput(QString &error)
{
    const int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        error = describeErrno(QStringLiteral("Could not open /dev/uinput"), errno);
    }
    return fd;
}

bool writeEvent(int fd, quint16 type, quint16 code, qint32 value)
{
    if (fd < 0) {
        return false;
    }
    struct input_event event {};
    event.type = type;
    event.code = code;
    event.value = value;
    const auto *data = reinterpret_cast<const char *>(&event);
    size_t remaining = sizeof(event);
    while (remaining > 0) {
        const ssize_t written = ::write(fd, data, remaining);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (written == 0) {
            return false;
        }
        data += written;
        remaining -= static_cast<size_t>(written);
    }
    return true;
}

void syncDevice(int fd)
{
    writeEvent(fd, EV_SYN, SYN_REPORT, 0);
}

bool setupDevice(int fd, const char *name, quint16 product, QString &error)
{
    struct uinput_setup setup {};
    setup.id.bustype = BUS_USB;
    setup.id.vendor = 0x1209;
    setup.id.product = product;
    setup.id.version = 1;
    std::strncpy(setup.name, name, sizeof(setup.name) - 1);
    if (::ioctl(fd, UI_DEV_SETUP, &setup) < 0) {
        error = describeErrno(QStringLiteral("Could not configure the virtual input device"), errno);
        return false;
    }
    if (::ioctl(fd, UI_DEV_CREATE) < 0) {
        error = describeErrno(QStringLiteral("Could not create the virtual input device"), errno);
        return false;
    }
    return true;
}

bool configureKeyboard(int fd, QString &error)
{
    if (::ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0 || ::ioctl(fd, UI_SET_EVBIT, EV_SYN) < 0) {
        error = describeErrno(QStringLiteral("Could not configure the virtual keyboard"), errno);
        return false;
    }
    QSet<int> codes;
    for (int vk = 1; vk < 256; ++vk) {
        for (const bool extended : { false, true }) {
            const int code = evdevKeyForVirtualKey(vk, extended);
            if (code > 0 && code < BTN_MISC) {
                codes.insert(code);
            }
        }
    }
    for (const int code : codes) {
        if (::ioctl(fd, UI_SET_KEYBIT, code) < 0) {
            error = describeErrno(QStringLiteral("Could not configure the virtual keyboard"), errno);
            return false;
        }
    }
    return setupDevice(fd, "Drishti Remote Keyboard", 0x0001, error);
}

bool configurePointer(int fd, QString &error)
{
    if (::ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0 || ::ioctl(fd, UI_SET_EVBIT, EV_SYN) < 0
        || ::ioctl(fd, UI_SET_EVBIT, EV_REL) < 0 || ::ioctl(fd, UI_SET_EVBIT, EV_ABS) < 0) {
        error = describeErrno(QStringLiteral("Could not configure the virtual pointer"), errno);
        return false;
    }
    for (const int code : { BTN_LEFT, BTN_RIGHT, BTN_MIDDLE }) {
        if (::ioctl(fd, UI_SET_KEYBIT, code) < 0) {
            error = describeErrno(QStringLiteral("Could not configure the virtual pointer"), errno);
            return false;
        }
    }
    if (::ioctl(fd, UI_SET_RELBIT, REL_WHEEL) < 0) {
        error = describeErrno(QStringLiteral("Could not configure the virtual pointer"), errno);
        return false;
    }
    for (const int axis : { ABS_X, ABS_Y }) {
        if (::ioctl(fd, UI_SET_ABSBIT, axis) < 0) {
            error = describeErrno(QStringLiteral("Could not configure the virtual pointer"), errno);
            return false;
        }
        struct uinput_abs_setup absSetup {};
        absSetup.code = static_cast<__u16>(axis);
        absSetup.absinfo.minimum = 0;
        absSetup.absinfo.maximum = 65535;
        absSetup.absinfo.fuzz = 0;
        absSetup.absinfo.flat = 0;
        absSetup.absinfo.resolution = 0;
        if (::ioctl(fd, UI_ABS_SETUP, &absSetup) < 0) {
            error = describeErrno(QStringLiteral("Could not configure the virtual pointer"), errno);
            return false;
        }
    }
    if (::ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_POINTER) < 0) {
        error = describeErrno(QStringLiteral("Could not configure the virtual pointer"), errno);
        return false;
    }
    return setupDevice(fd, "Drishti Remote Pointer", 0x0002, error);
}

QRect desktopLayout(const DisplayInfo &display)
{
    QRect layout;
    if (QGuiApplication::instance()) {
        const auto screens = QGuiApplication::screens();
        for (const QScreen *screen : screens) {
            if (screen) {
                layout = layout.united(screen->geometry());
            }
        }
    }
    const QRect displayRect(display.x, display.y, display.width, display.height);
    if (layout.isEmpty() || !layout.intersects(displayRect)) {
        layout = displayRect;
    }
    return layout;
}

} // namespace

class UinputInputSink::Private {
public:
    void closeDevices()
    {
        if (keyboardFd >= 0) {
            if (keyboardCreated) {
                ::ioctl(keyboardFd, UI_DEV_DESTROY);
            }
            ::close(keyboardFd);
            keyboardFd = -1;
        }
        keyboardCreated = false;
        if (pointerFd >= 0) {
            if (pointerCreated) {
                ::ioctl(pointerFd, UI_DEV_DESTROY);
            }
            ::close(pointerFd);
            pointerFd = -1;
        }
        pointerCreated = false;
        pressedKeys.clear();
        pressedButtons.clear();
    }

    void emitKey(int fd, int code, bool down)
    {
        if (fd < 0 || code <= 0) {
            return;
        }
        writeEvent(fd, EV_KEY, static_cast<quint16>(code), down ? 1 : 0);
        syncDevice(fd);
    }

    int heldShiftCode() const
    {
        if (pressedKeys.contains(KEY_LEFTSHIFT)) {
            return KEY_LEFTSHIFT;
        }
        if (pressedKeys.contains(KEY_RIGHTSHIFT)) {
            return KEY_RIGHTSHIFT;
        }
        return 0;
    }

    void tapKey(int code, bool needsShift)
    {
        if (keyboardFd < 0 || code <= 0) {
            return;
        }
        const int heldShift = heldShiftCode();
        if (needsShift) {
            if (heldShift != 0) {
                emitKey(keyboardFd, code, true);
                emitKey(keyboardFd, code, false);
                return;
            }
            emitKey(keyboardFd, KEY_LEFTSHIFT, true);
            emitKey(keyboardFd, code, true);
            emitKey(keyboardFd, code, false);
            emitKey(keyboardFd, KEY_LEFTSHIFT, false);
            return;
        }
        if (heldShift != 0) {
            // Type the literal character without disturbing the viewer-held Shift state.
            emitKey(keyboardFd, heldShift, false);
            emitKey(keyboardFd, code, true);
            emitKey(keyboardFd, code, false);
            emitKey(keyboardFd, heldShift, true);
            return;
        }
        emitKey(keyboardFd, code, true);
        emitKey(keyboardFd, code, false);
    }

    int keyboardFd = -1;
    int pointerFd = -1;
    bool keyboardCreated = false;
    bool pointerCreated = false;
    QSet<int> pressedKeys;
    QSet<int> pressedButtons;
    QString lastError;
};

UinputInputSink::UinputInputSink(QObject *parent)
    : QObject(parent)
    , d(new Private())
{
}

UinputInputSink::~UinputInputSink()
{
    d->closeDevices();
    delete d;
}

bool UinputInputSink::initialize()
{
    if (d->keyboardFd >= 0 && d->pointerFd >= 0) {
        return true;
    }
    d->closeDevices();
    d->lastError.clear();

    QString error;
    const int keyboard = openUinput(error);
    if (keyboard < 0) {
        d->lastError = error;
        return false;
    }
    d->keyboardFd = keyboard;
    if (!configureKeyboard(keyboard, error)) {
        d->lastError = error;
        d->closeDevices();
        return false;
    }
    d->keyboardCreated = true;

    const int pointer = openUinput(error);
    if (pointer < 0) {
        d->lastError = error;
        d->closeDevices();
        return false;
    }
    d->pointerFd = pointer;
    if (!configurePointer(pointer, error)) {
        d->lastError = error;
        d->closeDevices();
        return false;
    }
    d->pointerCreated = true;

    // Give the compositor a moment to pick up the new devices before the first event.
    QThread::msleep(30);
    return true;
}

bool UinputInputSink::isInitialized() const
{
    return d->keyboardFd >= 0 && d->pointerFd >= 0;
}

QString UinputInputSink::lastError() const
{
    return d->lastError;
}

void UinputInputSink::mouseMove(double nx, double ny, const DisplayInfo &display)
{
    if (!isInitialized()) {
        return;
    }
    const QRect displayRect(display.x, display.y, display.width, display.height);
    const QRect layout = desktopLayout(display);
    int absX = 0;
    int absY = 0;
    mapPointerToUinput(nx, ny, displayRect, layout, absX, absY);
    writeEvent(d->pointerFd, EV_ABS, ABS_X, absX);
    writeEvent(d->pointerFd, EV_ABS, ABS_Y, absY);
    syncDevice(d->pointerFd);
}

void UinputInputSink::mouseButton(const QString &button, bool down, double nx, double ny,
                                  const DisplayInfo &display)
{
    if (!isInitialized()) {
        return;
    }
    mouseMove(nx, ny, display);
    int code = BTN_LEFT;
    const QString name = button.toLower();
    if (name == QStringLiteral("right") || name == QStringLiteral("secondary")) {
        code = BTN_RIGHT;
    } else if (name == QStringLiteral("middle")) {
        code = BTN_MIDDLE;
    }
    if (down) {
        d->pressedButtons.insert(code);
    } else {
        d->pressedButtons.remove(code);
    }
    d->emitKey(d->pointerFd, code, down);
}

void UinputInputSink::mouseWheel(int delta)
{
    if (!isInitialized() || delta == 0) {
        return;
    }
    int count = qAbs(delta) / 120;
    if (count < 1) {
        count = 1;
    }
    const int value = delta > 0 ? count : -count;
    writeEvent(d->pointerFd, EV_REL, REL_WHEEL, value);
    syncDevice(d->pointerFd);
}

void UinputInputSink::key(int virtualKey, bool down, bool extended)
{
    if (!isInitialized()) {
        return;
    }
    const int code = evdevKeyForVirtualKey(virtualKey, extended);
    if (code <= 0) {
        return;
    }
    if (down) {
        d->pressedKeys.insert(code);
    } else {
        d->pressedKeys.remove(code);
    }
    d->emitKey(d->keyboardFd, code, down);
}

void UinputInputSink::text(const QString &value)
{
    if (!isInitialized() || value.isEmpty()) {
        return;
    }
    for (const QChar ch : value) {
        EvdevTextStroke stroke;
        if (!evdevTextStroke(ch, stroke)) {
            continue;
        }
        d->tapKey(stroke.keyCode, stroke.shift);
    }
}

void UinputInputSink::releaseAll()
{
    if (d->keyboardFd >= 0 && !d->pressedKeys.isEmpty()) {
        const QSet<int> keys = d->pressedKeys;
        d->pressedKeys.clear();
        for (const int code : keys) {
            writeEvent(d->keyboardFd, EV_KEY, static_cast<quint16>(code), 0);
        }
        syncDevice(d->keyboardFd);
    }
    if (d->pointerFd >= 0 && !d->pressedButtons.isEmpty()) {
        const QSet<int> buttons = d->pressedButtons;
        d->pressedButtons.clear();
        for (const int code : buttons) {
            writeEvent(d->pointerFd, EV_KEY, static_cast<quint16>(code), 0);
        }
        syncDevice(d->pointerFd);
    }
}

} // namespace drishti
