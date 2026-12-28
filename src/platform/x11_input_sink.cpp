#include "x11_input_sink.h"

#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>

namespace drishti {

class X11InputSink::Private {
public:
    Display *display = nullptr;
    bool initialized = false;
};

X11InputSink::X11InputSink(QObject *parent)
    : QObject(parent)
    , d(new Private())
{
}

X11InputSink::~X11InputSink()
{
    if (d->display) {
        XCloseDisplay(d->display);
    }
    delete d;
}

bool X11InputSink::initialize()
{
    if (d->initialized) {
        return true;
    }
    d->display = XOpenDisplay(nullptr);
    if (!d->display) {
        return false;
    }
    int eventBase, errorBase, majorVersion, minorVersion;
    if (!XTestQueryExtension(d->display, &eventBase, &errorBase, &majorVersion, &minorVersion)) {
        XCloseDisplay(d->display);
        d->display = nullptr;
        return false;
    }
    d->initialized = true;
    return true;
}

void X11InputSink::mouseMove(double nx, double ny, const DisplayInfo &display)
{
    if (!initialize() || !d->display) {
        return;
    }
    int absX = display.x + static_cast<int>(nx * display.width);
    int absY = display.y + static_cast<int>(ny * display.height);
    XTestFakeMotionEvent(d->display, DefaultScreen(d->display), absX, absY, CurrentTime);
    XFlush(d->display);
}

void X11InputSink::mouseButton(const QString &button, bool down, double nx, double ny,
                               const DisplayInfo &display)
{
    if (!initialize() || !d->display) {
        return;
    }
    mouseMove(nx, ny, display);
    int x11Button = 1;
    const QString b = button.toLower();
    if (b == QStringLiteral("right") || b == QStringLiteral("secondary")) {
        x11Button = 3;
    } else if (b == QStringLiteral("middle")) {
        x11Button = 2;
    }
    XTestFakeButtonEvent(d->display, x11Button, down ? True : False, CurrentTime);
    XFlush(d->display);
}

void X11InputSink::mouseWheel(int delta)
{
    if (!initialize() || !d->display) {
        return;
    }
    int button = delta > 0 ? 4 : 5;
    int count = qAbs(delta) / 120;
    if (count < 1) count = 1;
    for (int i = 0; i < count; ++i) {
        XTestFakeButtonEvent(d->display, button, True, CurrentTime);
        XTestFakeButtonEvent(d->display, button, False, CurrentTime);
    }
    XFlush(d->display);
}

void X11InputSink::key(int virtualKey, bool down, bool extended)
{
    Q_UNUSED(extended);
    if (!initialize() || !d->display) {
        return;
    }
    KeySym keysym = XK_VoidSymbol;
    if (virtualKey >= 'A' && virtualKey <= 'Z') {
        keysym = XK_a + (virtualKey - 'A');
    } else if (virtualKey >= '0' && virtualKey <= '9') {
        keysym = XK_0 + (virtualKey - '0');
    } else if (virtualKey == 0x0D) {
        keysym = XK_Return;
    } else if (virtualKey == 0x08) {
        keysym = XK_BackSpace;
    } else if (virtualKey == 0x20) {
        keysym = XK_space;
    } else if (virtualKey == 0x1B) {
        keysym = XK_Escape;
    } else if (virtualKey == 0x09) {
        keysym = XK_Tab;
    } else if (virtualKey >= 0x70 && virtualKey <= 0x7B) {
        keysym = XK_F1 + (virtualKey - 0x70);
    } else {
        keysym = XStringToKeysym(QChar(virtualKey).toLatin1() != '\0' ? QByteArray(1, QChar(virtualKey).toLatin1()).constData() : "space");
    }

    if (keysym != XK_VoidSymbol) {
        KeyCode keycode = XKeysymToKeycode(d->display, keysym);
        if (keycode != 0) {
            XTestFakeKeyEvent(d->display, keycode, down ? True : False, CurrentTime);
            XFlush(d->display);
        }
    }
}

void X11InputSink::text(const QString &value)
{
    for (QChar ch : value) {
        key(ch.unicode(), true, false);
        key(ch.unicode(), false, false);
    }
}

} // namespace drishti
