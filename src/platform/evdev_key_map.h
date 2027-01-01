#pragma once

#include <QChar>
#include <QRect>

namespace drishti {

/// One key press/release sequence used to enter a Unicode character through evdev.
struct EvdevTextStroke {
    int keyCode = 0;
    bool shift = false;
};

/// Maps a Windows virtual-key code from the wire protocol to a Linux evdev key code.
/// Returns 0 when the key is not mapped. `extended` selects numpad/keypad variants.
int evdevKeyForVirtualKey(int virtualKey, bool extended);

/// Maps a character to an evdev key stroke for the common US layout. Returns false for
/// characters that cannot be typed without an input-method or layout-aware remapping.
bool evdevTextStroke(QChar character, EvdevTextStroke &stroke);

/// Maps normalized coordinates within `displayRect` to the 0..65535 absolute pointer
/// range over `layoutRect` (the combined desktop layout).
void mapPointerToUinput(double nx, double ny, const QRect &displayRect, const QRect &layoutRect,
                        int &absX, int &absY);

} // namespace drishti
