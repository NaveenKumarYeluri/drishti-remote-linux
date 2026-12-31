#include "x11_input_sink.h"

#include <X11/XF86keysym.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>

#include <QSet>
#include <QVector>
#include <QtGlobal>
#include <utility>

namespace drishti {

namespace {

KeySym keysymForVirtualKey(int vk)
{
    if (vk >= 0x41 && vk <= 0x5A) {
        return XK_a + (vk - 0x41);
    }
    if (vk >= 0x30 && vk <= 0x39) {
        return XK_0 + (vk - 0x30);
    }
    if (vk >= 0x70 && vk <= 0x87) {
        return XK_F1 + (vk - 0x70);
    }
    if (vk >= 0x60 && vk <= 0x69) {
        return XK_KP_0 + (vk - 0x60);
    }
    if (vk >= 0x10 && vk <= 0x12) {
        switch (vk) {
        case 0x10: return XK_Shift_L;
        case 0x11: return XK_Control_L;
        default: return XK_Alt_L;
        }
    }
    switch (vk) {
    case 0x08: return XK_BackSpace;
    case 0x09: return XK_Tab;
    case 0x0D: return XK_Return;
    case 0x13: return XK_Pause;
    case 0x14: return XK_Caps_Lock;
    case 0x1B: return XK_Escape;
    case 0x20: return XK_space;
    case 0x21: return XK_Prior;
    case 0x22: return XK_Next;
    case 0x23: return XK_End;
    case 0x24: return XK_Home;
    case 0x25: return XK_Left;
    case 0x26: return XK_Up;
    case 0x27: return XK_Right;
    case 0x28: return XK_Down;
    case 0x2C: return XK_Print;
    case 0x2D: return XK_Insert;
    case 0x2E: return XK_Delete;
    case 0x2F: return XK_Help;
    case 0x5B: return XK_Super_L;
    case 0x5C: return XK_Super_R;
    case 0x5D: return XK_Menu;
    case 0x6A: return XK_KP_Multiply;
    case 0x6B: return XK_KP_Add;
    case 0x6C: return XK_KP_Separator;
    case 0x6D: return XK_KP_Subtract;
    case 0x6E: return XK_KP_Decimal;
    case 0x6F: return XK_KP_Divide;
    case 0x90: return XK_Num_Lock;
    case 0x91: return XK_Scroll_Lock;
    case 0xA0: return XK_Shift_L;
    case 0xA1: return XK_Shift_R;
    case 0xA2: return XK_Control_L;
    case 0xA3: return XK_Control_R;
    case 0xA4: return XK_Alt_L;
    case 0xA5: return XK_Alt_R;
    case 0xA6: return XF86XK_Back;
    case 0xA7: return XF86XK_Forward;
    case 0xA8: return XF86XK_Refresh;
    case 0xA9: return XF86XK_Stop;
    case 0xAA: return XF86XK_Search;
    case 0xAB: return XF86XK_Favorites;
    case 0xAC: return XF86XK_HomePage;
    case 0xAD: return XF86XK_AudioMute;
    case 0xAE: return XF86XK_AudioLowerVolume;
    case 0xAF: return XF86XK_AudioRaiseVolume;
    case 0xB0: return XF86XK_AudioNext;
    case 0xB1: return XF86XK_AudioPrev;
    case 0xB2: return XF86XK_AudioStop;
    case 0xB3: return XF86XK_AudioPlay;
    case 0xB4: return XF86XK_Mail;
    case 0xB5: return XF86XK_AudioMedia;
    case 0xBA: return XK_semicolon;
    case 0xBB: return XK_equal;
    case 0xBC: return XK_comma;
    case 0xBD: return XK_minus;
    case 0xBE: return XK_period;
    case 0xBF: return XK_slash;
    case 0xC0: return XK_grave;
    case 0xDB: return XK_bracketleft;
    case 0xDC: return XK_backslash;
    case 0xDD: return XK_bracketright;
    case 0xDE: return XK_apostrophe;
    default:
        return NoSymbol;
    }
}

} // namespace

class X11InputSink::Private {
public:
    Display *display = nullptr;
    bool initialized = false;
    KeyCode scratchKeycode = 0;
    int keysymsPerKeycode = 0;
    KeySym scratchKeysym = NoSymbol;
    QSet<int> pressedKeys;
};

X11InputSink::X11InputSink(QObject *parent)
    : QObject(parent)
    , d(new Private())
{
}

X11InputSink::~X11InputSink()
{
    if (d->display) {
        if (d->scratchKeycode != 0) {
            QVector<KeySym> symbols(d->keysymsPerKeycode, NoSymbol);
            XChangeKeyboardMapping(d->display, d->scratchKeycode, d->keysymsPerKeycode, symbols.data(), 1);
            XSync(d->display, False);
        }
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
    const int maxX = qMax(0, display.width - 1);
    const int maxY = qMax(0, display.height - 1);
    const int absX = display.x + qBound(0, static_cast<int>(nx * display.width), maxX);
    const int absY = display.y + qBound(0, static_cast<int>(ny * display.height), maxY);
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
    if (count < 1) {
        count = 1;
    }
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
    const KeySym keysym = keysymForVirtualKey(virtualKey);
    if (keysym == NoSymbol) {
        return;
    }
    const KeyCode keycode = XKeysymToKeycode(d->display, keysym);
    if (keycode == 0) {
        return;
    }
    if (down) {
        d->pressedKeys.insert(virtualKey);
    } else {
        d->pressedKeys.remove(virtualKey);
    }
    XTestFakeKeyEvent(d->display, keycode, down ? True : False, CurrentTime);
    XFlush(d->display);
}

void X11InputSink::text(const QString &value)
{
    if (!initialize() || !d->display || value.isEmpty()) {
        return;
    }
    if (d->scratchKeycode == 0) {
        int minKeycode = 8;
        int maxKeycode = 255;
        XDisplayKeycodes(d->display, &minKeycode, &maxKeycode);
        int perKeycode = 0;
        KeySym *mapping = XGetKeyboardMapping(d->display, static_cast<KeyCode>(minKeycode),
                                              maxKeycode - minKeycode + 1, &perKeycode);
        if (mapping && perKeycode > 0) {
            for (int keycode = qMax(minKeycode, 8); keycode <= maxKeycode; ++keycode) {
                bool unused = true;
                for (int column = 0; column < perKeycode; ++column) {
                    if (mapping[(keycode - minKeycode) * perKeycode + column] != NoSymbol) {
                        unused = false;
                        break;
                    }
                }
                if (unused) {
                    d->scratchKeycode = static_cast<KeyCode>(keycode);
                    d->keysymsPerKeycode = perKeycode;
                    break;
                }
            }
        }
        if (mapping) {
            XFree(mapping);
        }
    }
    if (d->scratchKeycode == 0 || d->keysymsPerKeycode <= 0) {
        return;
    }

    for (int i = 0; i < value.size(); ++i) {
        char32_t codepoint = value.at(i).unicode();
        if (codepoint >= 0xD800 && codepoint <= 0xDBFF && i + 1 < value.size()) {
            const char32_t low = value.at(i + 1).unicode();
            if (low >= 0xDC00 && low <= 0xDFFF) {
                codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (low - 0xDC00);
                ++i;
            }
        }
        if (codepoint < 0x20 || codepoint == 0x7F) {
            continue;
        }
        const KeySym keysym = codepoint <= 0xFF ? static_cast<KeySym>(codepoint)
                                                : (0x01000000u | static_cast<KeySym>(codepoint));
        if (keysym != d->scratchKeysym) {
            QVector<KeySym> symbols(d->keysymsPerKeycode, keysym);
            XChangeKeyboardMapping(d->display, d->scratchKeycode, d->keysymsPerKeycode, symbols.data(), 1);
            XSync(d->display, False);
            d->scratchKeysym = keysym;
        }
        XTestFakeKeyEvent(d->display, d->scratchKeycode, True, CurrentTime);
        XTestFakeKeyEvent(d->display, d->scratchKeycode, False, CurrentTime);
        XFlush(d->display);
    }
}

void X11InputSink::releaseAll()
{
    if (!d->display || d->pressedKeys.isEmpty()) {
        return;
    }
    const QSet<int> pressed = std::exchange(d->pressedKeys, {});
    for (const int virtualKey : pressed) {
        key(virtualKey, false, false);
    }
}

} // namespace drishti
