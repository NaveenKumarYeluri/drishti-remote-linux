#include "evdev_key_map.h"

#include <QtGlobal>

#include <linux/input-event-codes.h>

namespace drishti {
namespace {

int letterKey(int vk)
{
    switch (vk) {
    case 'A': return KEY_A;
    case 'B': return KEY_B;
    case 'C': return KEY_C;
    case 'D': return KEY_D;
    case 'E': return KEY_E;
    case 'F': return KEY_F;
    case 'G': return KEY_G;
    case 'H': return KEY_H;
    case 'I': return KEY_I;
    case 'J': return KEY_J;
    case 'K': return KEY_K;
    case 'L': return KEY_L;
    case 'M': return KEY_M;
    case 'N': return KEY_N;
    case 'O': return KEY_O;
    case 'P': return KEY_P;
    case 'Q': return KEY_Q;
    case 'R': return KEY_R;
    case 'S': return KEY_S;
    case 'T': return KEY_T;
    case 'U': return KEY_U;
    case 'V': return KEY_V;
    case 'W': return KEY_W;
    case 'X': return KEY_X;
    case 'Y': return KEY_Y;
    case 'Z': return KEY_Z;
    default: return 0;
    }
}

int digitKey(int vk)
{
    switch (vk) {
    case '0': return KEY_0;
    case '1': return KEY_1;
    case '2': return KEY_2;
    case '3': return KEY_3;
    case '4': return KEY_4;
    case '5': return KEY_5;
    case '6': return KEY_6;
    case '7': return KEY_7;
    case '8': return KEY_8;
    case '9': return KEY_9;
    default: return 0;
    }
}

int functionKey(int vk)
{
    switch (vk) {
    case 0x70: return KEY_F1;
    case 0x71: return KEY_F2;
    case 0x72: return KEY_F3;
    case 0x73: return KEY_F4;
    case 0x74: return KEY_F5;
    case 0x75: return KEY_F6;
    case 0x76: return KEY_F7;
    case 0x77: return KEY_F8;
    case 0x78: return KEY_F9;
    case 0x79: return KEY_F10;
    case 0x7A: return KEY_F11;
    case 0x7B: return KEY_F12;
    case 0x7C: return KEY_F13;
    case 0x7D: return KEY_F14;
    case 0x7E: return KEY_F15;
    case 0x7F: return KEY_F16;
    case 0x80: return KEY_F17;
    case 0x81: return KEY_F18;
    case 0x82: return KEY_F19;
    case 0x83: return KEY_F20;
    case 0x84: return KEY_F21;
    case 0x85: return KEY_F22;
    case 0x86: return KEY_F23;
    case 0x87: return KEY_F24;
    default: return 0;
    }
}

int numpadKey(int vk, bool extended)
{
    if (extended && vk == 0x0D) {
        return KEY_KPENTER;
    }
    switch (vk) {
    case 0x60: return KEY_KP0;
    case 0x61: return KEY_KP1;
    case 0x62: return KEY_KP2;
    case 0x63: return KEY_KP3;
    case 0x64: return KEY_KP4;
    case 0x65: return KEY_KP5;
    case 0x66: return KEY_KP6;
    case 0x67: return KEY_KP7;
    case 0x68: return KEY_KP8;
    case 0x69: return KEY_KP9;
    case 0x6A: return KEY_KPASTERISK;
    case 0x6B: return KEY_KPPLUS;
    case 0x6C: return KEY_KPCOMMA;
    case 0x6D: return KEY_KPMINUS;
    case 0x6E: return KEY_KPDOT;
    case 0x6F: return KEY_KPSLASH;
    default: return 0;
    }
}

} // namespace

int evdevKeyForVirtualKey(int virtualKey, bool extended)
{
    if (const int code = letterKey(virtualKey)) {
        return code;
    }
    if (const int code = digitKey(virtualKey)) {
        return code;
    }
    if (const int code = functionKey(virtualKey)) {
        return code;
    }
    if (const int code = numpadKey(virtualKey, extended)) {
        return code;
    }

    switch (virtualKey) {
    case 0x08: return KEY_BACKSPACE;
    case 0x09: return KEY_TAB;
    case 0x0D: return KEY_ENTER;
    case 0x10: return KEY_LEFTSHIFT;
    case 0x11: return KEY_LEFTCTRL;
    case 0x12: return KEY_LEFTALT;
    case 0x13: return KEY_PAUSE;
    case 0x14: return KEY_CAPSLOCK;
    case 0x1B: return KEY_ESC;
    case 0x20: return KEY_SPACE;
    case 0x21: return KEY_PAGEUP;
    case 0x22: return KEY_PAGEDOWN;
    case 0x23: return KEY_END;
    case 0x24: return KEY_HOME;
    case 0x25: return KEY_LEFT;
    case 0x26: return KEY_UP;
    case 0x27: return KEY_RIGHT;
    case 0x28: return KEY_DOWN;
    case 0x2C: return KEY_SYSRQ;
    case 0x2D: return KEY_INSERT;
    case 0x2E: return KEY_DELETE;
    case 0x2F: return KEY_HELP;
    case 0x5B: return KEY_LEFTMETA;
    case 0x5C: return KEY_RIGHTMETA;
    case 0x5D: return KEY_COMPOSE;
    case 0x5F: return KEY_SLEEP;
    case 0x90: return KEY_NUMLOCK;
    case 0x91: return KEY_SCROLLLOCK;
    case 0xA0: return KEY_LEFTSHIFT;
    case 0xA1: return KEY_RIGHTSHIFT;
    case 0xA2: return KEY_LEFTCTRL;
    case 0xA3: return KEY_RIGHTCTRL;
    case 0xA4: return KEY_LEFTALT;
    case 0xA5: return KEY_RIGHTALT;
    case 0xA6: return KEY_BACK;
    case 0xA7: return KEY_FORWARD;
    case 0xA8: return KEY_REFRESH;
    case 0xA9: return KEY_STOP;
    case 0xAA: return KEY_SEARCH;
    case 0xAB: return KEY_BOOKMARKS;
    case 0xAC: return KEY_HOMEPAGE;
    case 0xAD: return KEY_MUTE;
    case 0xAE: return KEY_VOLUMEDOWN;
    case 0xAF: return KEY_VOLUMEUP;
    case 0xB0: return KEY_NEXTSONG;
    case 0xB1: return KEY_PREVIOUSSONG;
    case 0xB2: return KEY_STOPCD;
    case 0xB3: return KEY_PLAYPAUSE;
    case 0xB4: return KEY_MAIL;
    case 0xB5: return KEY_MEDIA;
    case 0xBA: return KEY_SEMICOLON;
    case 0xBB: return KEY_EQUAL;
    case 0xBC: return KEY_COMMA;
    case 0xBD: return KEY_MINUS;
    case 0xBE: return KEY_DOT;
    case 0xBF: return KEY_SLASH;
    case 0xC0: return KEY_GRAVE;
    case 0xDB: return KEY_LEFTBRACE;
    case 0xDC: return KEY_BACKSLASH;
    case 0xDD: return KEY_RIGHTBRACE;
    case 0xDE: return KEY_APOSTROPHE;
    case 0xE2: return KEY_102ND;
    default: return 0;
    }
}

bool evdevTextStroke(QChar character, EvdevTextStroke &stroke)
{
    stroke = {};
    const ushort ch = character.unicode();
    if (ch >= 'a' && ch <= 'z') {
        stroke.keyCode = evdevKeyForVirtualKey('A' + (ch - 'a'), false);
        return stroke.keyCode != 0;
    }
    if (ch >= 'A' && ch <= 'Z') {
        stroke.keyCode = evdevKeyForVirtualKey(ch, false);
        stroke.shift = true;
        return stroke.keyCode != 0;
    }
    if (ch >= '0' && ch <= '9') {
        stroke.keyCode = evdevKeyForVirtualKey(ch, false);
        return stroke.keyCode != 0;
    }

    switch (ch) {
    case ' ': stroke.keyCode = KEY_SPACE; return true;
    case '\t': stroke.keyCode = KEY_TAB; return true;
    case '\n':
    case '\r': stroke.keyCode = KEY_ENTER; return true;
    case '!': stroke.keyCode = KEY_1; stroke.shift = true; return true;
    case '@': stroke.keyCode = KEY_2; stroke.shift = true; return true;
    case '#': stroke.keyCode = KEY_3; stroke.shift = true; return true;
    case '$': stroke.keyCode = KEY_4; stroke.shift = true; return true;
    case '%': stroke.keyCode = KEY_5; stroke.shift = true; return true;
    case '^': stroke.keyCode = KEY_6; stroke.shift = true; return true;
    case '&': stroke.keyCode = KEY_7; stroke.shift = true; return true;
    case '*': stroke.keyCode = KEY_8; stroke.shift = true; return true;
    case '(': stroke.keyCode = KEY_9; stroke.shift = true; return true;
    case ')': stroke.keyCode = KEY_0; stroke.shift = true; return true;
    case '-': stroke.keyCode = KEY_MINUS; return true;
    case '_': stroke.keyCode = KEY_MINUS; stroke.shift = true; return true;
    case '=': stroke.keyCode = KEY_EQUAL; return true;
    case '+': stroke.keyCode = KEY_EQUAL; stroke.shift = true; return true;
    case '[': stroke.keyCode = KEY_LEFTBRACE; return true;
    case '{': stroke.keyCode = KEY_LEFTBRACE; stroke.shift = true; return true;
    case ']': stroke.keyCode = KEY_RIGHTBRACE; return true;
    case '}': stroke.keyCode = KEY_RIGHTBRACE; stroke.shift = true; return true;
    case '\\': stroke.keyCode = KEY_BACKSLASH; return true;
    case '|': stroke.keyCode = KEY_BACKSLASH; stroke.shift = true; return true;
    case ';': stroke.keyCode = KEY_SEMICOLON; return true;
    case ':': stroke.keyCode = KEY_SEMICOLON; stroke.shift = true; return true;
    case '\'': stroke.keyCode = KEY_APOSTROPHE; return true;
    case '"': stroke.keyCode = KEY_APOSTROPHE; stroke.shift = true; return true;
    case ',': stroke.keyCode = KEY_COMMA; return true;
    case '<': stroke.keyCode = KEY_COMMA; stroke.shift = true; return true;
    case '.': stroke.keyCode = KEY_DOT; return true;
    case '>': stroke.keyCode = KEY_DOT; stroke.shift = true; return true;
    case '/': stroke.keyCode = KEY_SLASH; return true;
    case '?': stroke.keyCode = KEY_SLASH; stroke.shift = true; return true;
    case '`': stroke.keyCode = KEY_GRAVE; return true;
    case '~': stroke.keyCode = KEY_GRAVE; stroke.shift = true; return true;
    default:
        return false;
    }
}

void mapPointerToUinput(double nx, double ny, const QRect &displayRect, const QRect &layoutRect,
                        int &absX, int &absY)
{
    const double clampedX = qBound(0.0, nx, 1.0);
    const double clampedY = qBound(0.0, ny, 1.0);
    const int localX = qBound(0, static_cast<int>(clampedX * qMax(0, displayRect.width())),
                              qMax(0, displayRect.width() - 1));
    const int localY = qBound(0, static_cast<int>(clampedY * qMax(0, displayRect.height())),
                              qMax(0, displayRect.height() - 1));
    const int globalX = displayRect.x() + localX;
    const int globalY = displayRect.y() + localY;
    const QRect layout = layoutRect.isValid() && !layoutRect.isEmpty() ? layoutRect : displayRect;
    const double spanX = qMax(1, layout.width() - 1);
    const double spanY = qMax(1, layout.height() - 1);
    absX = qBound(0, qRound((globalX - layout.x()) * 65535.0 / spanX), 65535);
    absY = qBound(0, qRound((globalY - layout.y()) * 65535.0 / spanY), 65535);
}

} // namespace drishti
