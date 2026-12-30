# Roadmap

## Available now

- **Linux controller preview:** view-only sessions over direct TCP or a shared WebSocket relay. The Qt app supports security codes and unattended passwords, renders JPEG video, provides monitor selection, stream-quality presets, ping-based connection quality, copyable diagnostics, fullscreen, disconnect, encrypted in-session chat, an address book with search/group/favorite controls and per-device relay overrides, and a clearable session history. The Windows-style desktop shell includes Dark, Light, and System themes. Settings saves the display name, controller name, and relay URL.
- **Self-hosted relay:** device-ID pairing, forwarding, health/info endpoints, loopback lifecycle controls, and a UDP reflector. GitHub Actions builds the relay container and checks `/healthz`.
- **Protocol core:** host and controller services, direct TCP, relay and reliable UDP transports, authentication, session codecs and settings. Automated coverage includes Linux core loopback and relay sessions. A live Linux–Windows session matrix has not yet been run.
- **Attended X11 hosting:** opt-in sharing over direct TCP or the relay, a rotating security code, a timed approval prompt, per-session encrypted chat, and incoming session history from the Sessions page. The host enforces view-only access and runs screen capture and JPEG encoding on a worker thread. X11 input, Qt clipboard, and PulseAudio are not wired into the desktop UI.

## Next: verify interactive sessions

- Exercise real X11 capture and interactive Linux-to-Linux and Linux-to-Windows direct and relayed sessions, including rejection, timeout, and disconnect.

## After hosting

- **Session tools:** remote input, clipboard, file transfer, audio, and recording.
- **Wayland hosting:** portal and PipeWire capture, then permission-aware input integration.
- **Distribution:** bundled libraries, AppImage, verified release assets, desktop integration, and in-app updates. The current tag workflow only builds tarballs with system dependencies.
- **Later:** proxy and IPv6 support, P2P refinements, hardware encoding, Flatpak and distro packages.
