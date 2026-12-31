#include "app/services/virtual_keys.h"

#include <Qt>

namespace drishti {

bool VirtualKeys::tryGetVirtualKey(int key, Qt::KeyboardModifiers modifiers, int &virtualKey, bool &extended)
{
    extended = false;
    if (modifiers & Qt::KeypadModifier) {
        if (key >= Qt::Key_0 && key <= Qt::Key_9) {
            virtualKey = 0x60 + (key - Qt::Key_0);
            return true;
        }
        switch (key) {
        case Qt::Key_Asterisk: virtualKey = 0x6A; return true;
        case Qt::Key_Plus: virtualKey = 0x6B; return true;
        case Qt::Key_Comma: virtualKey = 0x6C; return true;
        case Qt::Key_Minus: virtualKey = 0x6D; return true;
        case Qt::Key_Period: virtualKey = 0x6E; return true;
        case Qt::Key_Slash: virtualKey = 0x6F; return true;
        case Qt::Key_Enter: virtualKey = 0x0D; extended = true; return true;
        default:
            break;
        }
    }
    return tryGetVirtualKey(key, virtualKey, extended);
}

bool VirtualKeys::tryGetVirtualKey(int key, int &virtualKey, bool &extended)
{
    extended = false;

    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        virtualKey = 0x41 + (key - Qt::Key_A);
        return true;
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        virtualKey = 0x30 + (key - Qt::Key_0);
        return true;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        virtualKey = 0x70 + (key - Qt::Key_F1);
        return true;
    }

    switch (key) {
    case Qt::Key_Backspace: virtualKey = 0x08; return true;
    case Qt::Key_Tab: virtualKey = 0x09; return true;
    case Qt::Key_Backtab: virtualKey = 0x09; return true;
    case Qt::Key_Return: virtualKey = 0x0D; return true;
    case Qt::Key_Enter: virtualKey = 0x0D; extended = true; return true;
    case Qt::Key_Pause: virtualKey = 0x13; return true;
    case Qt::Key_CapsLock: virtualKey = 0x14; return true;
    case Qt::Key_Escape: virtualKey = 0x1B; return true;
    case Qt::Key_Space: virtualKey = 0x20; return true;
    case Qt::Key_PageUp: virtualKey = 0x21; extended = true; return true;
    case Qt::Key_PageDown: virtualKey = 0x22; extended = true; return true;
    case Qt::Key_End: virtualKey = 0x23; extended = true; return true;
    case Qt::Key_Home: virtualKey = 0x24; extended = true; return true;
    case Qt::Key_Left: virtualKey = 0x25; extended = true; return true;
    case Qt::Key_Up: virtualKey = 0x26; extended = true; return true;
    case Qt::Key_Right: virtualKey = 0x27; extended = true; return true;
    case Qt::Key_Down: virtualKey = 0x28; extended = true; return true;
    case Qt::Key_Print:
    case Qt::Key_SysReq: virtualKey = 0x2C; extended = true; return true;
    case Qt::Key_Insert: virtualKey = 0x2D; extended = true; return true;
    case Qt::Key_Delete: virtualKey = 0x2E; extended = true; return true;
    case Qt::Key_Help: virtualKey = 0x2F; return true;
    case Qt::Key_Meta:
    case Qt::Key_Super_L: virtualKey = 0x5B; extended = true; return true;
    case Qt::Key_Super_R: virtualKey = 0x5C; extended = true; return true;
    case Qt::Key_Menu: virtualKey = 0x5D; extended = true; return true;
    case Qt::Key_Sleep: virtualKey = 0x5F; return true;
    case Qt::Key_NumLock: virtualKey = 0x90; extended = true; return true;
    case Qt::Key_ScrollLock: virtualKey = 0x91; return true;
    case Qt::Key_Shift: virtualKey = 0xA0; return true;
    case Qt::Key_Control: virtualKey = 0xA2; return true;
    case Qt::Key_Alt: virtualKey = 0xA4; return true;
    case Qt::Key_AltGr: virtualKey = 0xA5; extended = true; return true;
    case Qt::Key_VolumeMute: virtualKey = 0xAD; extended = true; return true;
    case Qt::Key_VolumeDown: virtualKey = 0xAE; extended = true; return true;
    case Qt::Key_VolumeUp: virtualKey = 0xAF; extended = true; return true;
    case Qt::Key_MediaNext: virtualKey = 0xB0; extended = true; return true;
    case Qt::Key_MediaPrevious: virtualKey = 0xB1; extended = true; return true;
    case Qt::Key_MediaStop: virtualKey = 0xB2; extended = true; return true;
    case Qt::Key_MediaPlay:
    case Qt::Key_MediaTogglePlayPause: virtualKey = 0xB3; extended = true; return true;
    case Qt::Key_LaunchMail: virtualKey = 0xB4; extended = true; return true;
    case Qt::Key_LaunchMedia: virtualKey = 0xB5; extended = true; return true;
    case Qt::Key_Back: virtualKey = 0xA6; return true;
    case Qt::Key_Forward: virtualKey = 0xA7; return true;
    case Qt::Key_Refresh: virtualKey = 0xA8; return true;
    case Qt::Key_Stop: virtualKey = 0xA9; return true;
    case Qt::Key_Search: virtualKey = 0xAA; return true;
    case Qt::Key_Favorites: virtualKey = 0xAB; return true;
    case Qt::Key_HomePage: virtualKey = 0xAC; return true;
    case Qt::Key_Semicolon: virtualKey = 0xBA; return true;
    case Qt::Key_Equal: virtualKey = 0xBB; return true;
    case Qt::Key_Comma: virtualKey = 0xBC; return true;
    case Qt::Key_Minus: virtualKey = 0xBD; return true;
    case Qt::Key_Period: virtualKey = 0xBE; return true;
    case Qt::Key_Slash: virtualKey = 0xBF; return true;
    case Qt::Key_QuoteLeft: virtualKey = 0xC0; return true;
    case Qt::Key_BracketLeft: virtualKey = 0xDB; return true;
    case Qt::Key_Backslash: virtualKey = 0xDC; return true;
    case Qt::Key_BracketRight: virtualKey = 0xDD; return true;
    case Qt::Key_Apostrophe: virtualKey = 0xDE; return true;
    // Shifted punctuation arrives as the shifted symbol in Qt key events; map back to the base key.
    case Qt::Key_Exclam: virtualKey = 0x31; return true;
    case Qt::Key_At: virtualKey = 0x32; return true;
    case Qt::Key_NumberSign: virtualKey = 0x33; return true;
    case Qt::Key_Dollar: virtualKey = 0x34; return true;
    case Qt::Key_Percent: virtualKey = 0x35; return true;
    case Qt::Key_AsciiCircum: virtualKey = 0x36; return true;
    case Qt::Key_Ampersand: virtualKey = 0x37; return true;
    case Qt::Key_Asterisk: virtualKey = 0x38; return true;
    case Qt::Key_ParenLeft: virtualKey = 0x39; return true;
    case Qt::Key_ParenRight: virtualKey = 0x30; return true;
    case Qt::Key_Underscore: virtualKey = 0xBD; return true;
    case Qt::Key_Plus: virtualKey = 0xBB; return true;
    case Qt::Key_BraceLeft: virtualKey = 0xDB; return true;
    case Qt::Key_Bar: virtualKey = 0xDC; return true;
    case Qt::Key_BraceRight: virtualKey = 0xDD; return true;
    case Qt::Key_Colon: virtualKey = 0xBA; return true;
    case Qt::Key_QuoteDbl: virtualKey = 0xDE; return true;
    case Qt::Key_Less: virtualKey = 0xBC; return true;
    case Qt::Key_Greater: virtualKey = 0xBE; return true;
    case Qt::Key_Question: virtualKey = 0xBF; return true;
    case Qt::Key_AsciiTilde: virtualKey = 0xC0; return true;
    default:
        break;
    }
    virtualKey = 0;
    return false;
}

bool VirtualKeys::isModifierKey(int key)
{
    return isControlKey(key) || isShiftKey(key) || isAltKey(key) || isWindowsKey(key);
}

bool VirtualKeys::isControlKey(int key)
{
    return key == Qt::Key_Control;
}

bool VirtualKeys::isAltKey(int key)
{
    return key == Qt::Key_Alt || key == Qt::Key_AltGr;
}

bool VirtualKeys::isShiftKey(int key)
{
    return key == Qt::Key_Shift;
}

bool VirtualKeys::isWindowsKey(int key)
{
    return key == Qt::Key_Meta || key == Qt::Key_Super_L || key == Qt::Key_Super_R;
}

QString VirtualKeys::printableText(const QString &text)
{
    QString filtered;
    filtered.reserve(text.size());
    for (const QChar ch : text) {
        const char16_t code = ch.unicode();
        if (code >= 0x20 && code != 0x7F && ch.category() != QChar::Other_Control) {
            filtered.append(ch);
        }
    }
    return filtered;
}

} // namespace drishti
