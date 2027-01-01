# Roadmap

## Available now

- **Linux controller preview:** sessions over direct TCP or a shared WebSocket relay with remote mouse and keyboard control and an opt-in **View only** toggle. The Qt app supports security codes and unattended passwords, renders JPEG video, forwards pointer moves/buttons/wheel, keys, and Unicode text with release-on-focus-loss, provides monitor selection, stream-quality presets, ping-based connection quality, copyable diagnostics, fullscreen, disconnect, encrypted in-session chat, clipboard sync for text, images, and copied files in both directions, resumable file transfer (Send file/drag-and-drop, host offer Receive/Decline with session auto-accept, progress, pause/cancel/retry, shared-file history), remote system-audio playback with Mute/Unmute and a one-time unavailable notice, local session recording with a viewer **Record/Stop** control and `REC mm:ss` indicator, a **Recordings** page (list limit 1–500, play, confirmed delete, open folder), a built-in playback window, an address book with search/group/favorite controls and per-device relay overrides, and a clearable session history. The Windows-style desktop shell includes Dark, Light, and System themes. Settings saves the display name, controller name, relay URL, theme, the opt-in **Share system audio** choice, and the recordings list limit.
- **Self-hosted relay:** device-ID pairing, forwarding, health/info endpoints, loopback lifecycle controls, and a UDP reflector. GitHub Actions builds the relay container and checks `/healthz`.
- **Protocol core:** host and controller services, direct TCP, relay and reliable UDP transports, authentication, session codecs and settings. Automated coverage includes Linux core loopback and relay sessions. A live Linux–Windows session matrix has not yet been run.
- **Attended X11 hosting:** opt-in sharing over direct TCP or the relay, a rotating security code, a timed approval prompt that distinguishes view-only from control requests, remote control through XTest input injection, per-session encrypted chat, and incoming session history from the Sessions page. The host enforces view-only access when requested and automatically falls back to view-only when XTest input is unavailable. Screen capture and JPEG encoding run on a worker thread. Clipboard sync and viewer file transfer use the Qt clipboard and receive folder on the host. When **Share system audio** is enabled in Settings, each session captures the default PulseAudio/PipeWire output monitor and advertises audio only if capture starts.

## Next: verify interactive sessions

- Exercise real X11 capture and interactive Linux-to-Linux and Linux-to-Windows direct and relayed sessions, including rejection, timeout, and disconnect.

## After hosting

- **Session tools:** recording/playback, clipboard sync, file transfer (send file, receive/decline offers, progress and history), and system-audio playback/sharing are wired end to end. Remaining: keyboard-layout-aware X11 key translation.
- **Wayland hosting:** portal and PipeWire capture, then permission-aware input integration.
- **Distribution:** bundled libraries, AppImage, verified release assets, desktop integration, and in-app updates. The current tag workflow only builds tarballs with system dependencies.
- **Later:** proxy and IPv6 support, P2P refinements, hardware encoding, Flatpak and distro packages.
