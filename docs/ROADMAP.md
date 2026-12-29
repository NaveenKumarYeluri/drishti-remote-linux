# Roadmap

## Available now

- **Linux controller preview:** view-only sessions over direct TCP or a shared WebSocket relay. The Qt app supports security codes and unattended passwords, renders JPEG video, and provides fullscreen and disconnect controls. The Windows-style desktop shell includes Dark, Light, and System themes. Settings saves the display name, controller name, and relay URL.
- **Self-hosted relay:** device-ID pairing, forwarding, health/info endpoints, loopback lifecycle controls, and a UDP reflector. GitHub Actions builds the relay container and checks `/healthz`.
- **Protocol core:** host and controller services, direct TCP, relay and reliable UDP transports, authentication, session codecs and settings. Automated coverage includes Linux core loopback and relay sessions. A live Linux–Windows session matrix has not yet been run.
- **Linux backends in development:** X11 capture/input, Qt clipboard, PulseAudio and XDG helpers. These are not available through the desktop UI yet.

## Next: attended Linux hosting on X11

1. Make X11 capture safe when the display is missing or monitor geometry changes, then wire it into the desktop host service.
2. Add an explicit sharing toggle, connection status, a rotating security code, and an approval dialog with Deny as the default. Start with view-only sharing.
3. Test Linux-to-Linux and Linux-to-Windows direct and relayed sessions, including rejection, timeout, and disconnect.

## After hosting

- **Viewer and session tools:** monitor selection, streaming presets and connection diagnostics, remote input, clipboard, file transfer, chat, audio, history, address book, and recording.
- **Wayland hosting:** portal and PipeWire capture, then permission-aware input integration.
- **Distribution:** bundled libraries, AppImage, verified release assets, desktop integration, and in-app updates. The current tag workflow only builds tarballs with system dependencies.
- **Later:** proxy and IPv6 support, P2P refinements, hardware encoding, Flatpak and distro packages.
