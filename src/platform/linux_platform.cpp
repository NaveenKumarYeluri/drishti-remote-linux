#include "linux_platform.h"

#include "linux_session.h"
#include "portal_screencast_helpers.h"

#include <QFileInfo>

namespace drishti {

QStringList LinuxPlatform::diagnosticLines()
{
    QStringList lines;
    const LinuxSessionType session = LinuxSession::detect();
    lines.append(QStringLiteral("Session: %1").arg(LinuxSession::typeName(session)));

    const bool hasDisplay = !qEnvironmentVariable("DISPLAY").isEmpty();
    const bool hasWaylandDisplay = !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty();
    const QFileInfo uinput(QStringLiteral("/dev/uinput"));
    const bool uinputWritable = uinput.exists() && uinput.isWritable();

    switch (session) {
    case LinuxSessionType::X11:
        lines.append(QStringLiteral("Display: X11 (%1)")
                         .arg(hasDisplay ? QStringLiteral("DISPLAY available")
                                         : QStringLiteral("DISPLAY not set")));
        lines.append(QStringLiteral("Screen capture: X11 (XRandR/XGetImage)"));
        lines.append(QStringLiteral("Input injection: XTest (host falls back to view-only when unavailable)"));
        lines.append(QStringLiteral("Clipboard: Qt clipboard (X11 selection)"));
        break;
    case LinuxSessionType::Wayland: {
        lines.append(QStringLiteral("Display: Wayland (%1; %2)")
                         .arg(hasWaylandDisplay ? QStringLiteral("WAYLAND_DISPLAY available")
                                                : QStringLiteral("WAYLAND_DISPLAY not set"),
                              hasDisplay ? QStringLiteral("XWayland DISPLAY available")
                                         : QStringLiteral("no XWayland DISPLAY")));
        const QString portalIssue = portalScreenCastPrerequisiteIssue();
        if (portalIssue.isEmpty()) {
            lines.append(QStringLiteral("Screen capture: Wayland (xdg-desktop-portal ScreenCast + PipeWire; "
                                        "the system dialog asks which display to share)"));
        } else {
            lines.append(QStringLiteral("Screen capture: Wayland portal capture unavailable — %1").arg(portalIssue));
        }
        if (uinputWritable) {
            lines.append(QStringLiteral("Input injection: uinput virtual keyboard and pointer "
                                        "(/dev/uinput writable)"));
        } else {
            lines.append(QStringLiteral("Input injection: unavailable — /dev/uinput %1 "
                                        "(hosting falls back to view-only; grant write access via the input "
                                        "group or the Drishti udev rule)")
                             .arg(uinput.exists() ? QStringLiteral("is not writable") : QStringLiteral("was not found")));
        }
        lines.append(QStringLiteral("Clipboard: Qt clipboard (Wayland)"));
        break;
    }
    case LinuxSessionType::Headless:
        lines.append(QStringLiteral("Display: none detected"));
        lines.append(QStringLiteral("Screen capture: unavailable — no X11 or Wayland display"));
        lines.append(QStringLiteral("Input injection: unavailable — no display session"));
        lines.append(QStringLiteral("Clipboard: unavailable"));
        break;
    }
    lines.append(QStringLiteral("Audio: PulseAudio/PipeWire via libpulse "
                                "(capture and playback when an audio server is available)"));
    lines.append(QStringLiteral("Paths: XDG config, state logs, data updates, and autostart"));
    return lines;
}

QString LinuxPlatform::diagnostics()
{
    return diagnosticLines().join(QLatin1Char('\n'));
}

} // namespace drishti
