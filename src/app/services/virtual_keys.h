#pragma once

#include <QString>
#include <Qt>

namespace drishti {

/// Maps Qt key codes to Windows virtual-key codes for the protocol's `key` control message,
/// mirroring the Windows edition's VirtualKeys table.
class VirtualKeys {
public:
    static bool tryGetVirtualKey(int key, int &virtualKey, bool &extended);
    /// Modifier-aware mapping: keypad digits/operators map to their numpad VKs instead of the main row.
    static bool tryGetVirtualKey(int key, Qt::KeyboardModifiers modifiers, int &virtualKey, bool &extended);
    static bool isModifierKey(int key);
    static bool isControlKey(int key);
    static bool isAltKey(int key);
    static bool isShiftKey(int key);
    static bool isWindowsKey(int key);
    /// Removes control characters so only printable text is forwarded with `text`.
    static QString printableText(const QString &text);
};

} // namespace drishti
