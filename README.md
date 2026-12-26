[![Drishti Remote icon](assets/branding/drishti-icon.svg)](assets/branding/drishti-icon.svg)

# Drishti Remote — Linux edition

**दृष्टि** (Drishti) means *vision*. Drishti Remote is an open-source remote desktop application for Linux built with **C++20 and Qt 6**. It lets you view and control another PC over your local network or across the internet, with end-to-end encryption and an optional self-hosted relay server.

It is wire-compatible with the [Windows edition](https://github.com/NaveenKumarYeluri/drishti-remote) (built with .NET and Avalonia): a Linux controller can drive a Windows host, a Windows controller can drive a Linux host, and both can use the same self-hosted relay server — same protocol, same 9-digit device IDs, same encryption.

> **Status:** early preview (v0.1.0). The Linux app, relay server, and test suite build in CI, but the project has not yet had an external security audit. Treat it as a promising preview rather than a production replacement for your current remote-access tool.

## Why this stack

- **Native, not memory-hungry:** a Qt Widgets desktop app (no Electron, no managed runtime). Typical idle footprint is well under 150 MB.
- **One language end to end:** C++20 for the protocol core, the relay server, the platform layer, and the UI.
- **Boring, proven plumbing:** Qt Network (TCP/UDP/WebSockets), OpenSSL (SRP-6a, HKDF, AES-256-GCM), X11/XTest, PipeWire/PulseAudio, `xdg-desktop-portal`, uinput.

## Features

- **Remote screen viewing and control** — mouse, wheel, keyboard shortcuts, Unicode text, multi-monitor selection, fullscreen viewer.
- **View-only sessions** — turn on **View only** on the Connect page to watch the remote screen without mouse/keyboard control, clipboard sync, or file transfer. The host ignores input and file requests for that session, the consent dialog says the request is view only, and the viewer shows a `VIEW ONLY` badge.
- **Hybrid connectivity**
  - **LAN discovery** — nearby Drishti Remote PCs appear automatically on the This PC page.
  - **Direct TCP** — connect straight to a host (`host` or `host:port`) with no server involved.
  - **Self-hosted relay** — connect across networks using a 9-digit device ID through your own lightweight relay/rendezvous server. The server forwards encrypted packets and never sees your screen, input, code, or password.
- **Direct P2P (UDP hole punching)** — when both peers and the relay server support it, relayed sessions upgrade to a reliable encrypted direct UDP path before the handshake; if hole punching fails the session falls back to the relay. Enabled by default and can be turned off with **Settings → Hosting & network → Direct peer-to-peer (UDP hole punching)**.
- **Security**
  - End-to-end encryption using **SRP-6a** (PAKE) to derive **AES-256-GCM** directional session keys. The relay cannot read or modify session content.
  - **Attended sessions** use a rotating 8-character one-time code (every 5 minutes and after each session) plus explicit host approval with a 60-second countdown. Deny is the default, and incoming requests bring the app forward.
  - **View-only enforcement** is applied by the host for the whole session and again locally by the controller.
  - **Unattended access** is opt-in and stores only a salted SRP verifier — never the plaintext password.
  - Counter-based AES-GCM nonces; a mismatched or tampered frame terminates the session.
- **Modern viewer** — live stream presets (Balanced, High quality, Text & office, Low bandwidth), resolution/FPS/ping stats, clipboard sync, encrypted in-session chat, remote notice toasts, connection-lost overlay, F11 fullscreen.
- **Clipboard sync (text, images, and copied files)** — clipboard text (UTF-8), PNG images (up to 12 MB), and copied file lists (up to 8 files, 16 MB each, 32 MB total) sync in both directions with content-signature echo suppression.
- **File transfer (both directions)** — send files between controller and host over the encrypted session (2 GB limit, 64 KB chunks, resumable staged partials, progress shown in the viewer). Received files land in `~/Downloads/DrishtiRemote`.
- **In-session chat** — end-to-end encrypted text messages over the active session, with unread counts and an in-memory transcript that is never written to disk.
- **System audio (host opt-in)** — when **Settings → Hosting & network → Share system audio** is on, the host streams its desktop sound (PipeWire/PulseAudio monitor capture, 48 kHz, 16-bit stereo PCM) to connected viewers inside the encrypted session. The viewer toolbar shows **Mute / Unmute**.
- **Session recording** — record incoming viewer video locally from the viewer toolbar to a `.drishtirec` file with a `REC` indicator, and play recordings in the built-in player from **Settings → Recordings**.
- **Address book** — saved computers keep a custom display name, favorites, groups, and an optional per-device relay server URL; search, filter, and reconnect with one click.
- **Desktop app** — dark/light/system Fluent-inspired theme, sidebar navigation (This PC, Connect, Sessions, Settings, About), session history, start-at-login via XDG autostart, privacy-safe rotating logs with export in **Settings → Diagnostics & logs**.
- **In-app local relay** — in **Settings → Local relay server**, start, pause/resume, stop, or force-close the bundled relay server on this PC.
- **In-app updates** — **Settings → Updates** checks GitHub Releases for a newer Linux version, verifies the download against the release SHA-256 checksum, and installs with a **Restart and install** action that keeps your settings, saved devices, and history.
- **Open source** — licensed under **AGPL-3.0-or-later**, derived from the Windows edition of Drishti Remote (see [NOTICE.md](NOTICE.md)).

## How connections work

| Route | When to use it | Requirements |
| --- | --- | --- |
| **Direct TCP** | Same LAN, or across the internet if you forward the TCP port | Host reachable at `host:port` (default `47821`) |
| **Relay** | Different networks without port forwarding | Host and controller both reach the same relay server (default `ws://127.0.0.1:47800` during local testing) |
| **LAN discovery** | Finding nearby hosts | UDP broadcast/multicast on `47825`; selecting a discovered host fills in its direct address |

Both direct and relayed sessions run the exact same end-to-end handshake and encryption. The relay is a rendezvous and forwarding service only.

## Quick start (Linux)

Requirements: x86-64 Linux desktop with X11 or Wayland (see the compatibility table below), glibc 2.28 or newer. The release bundles its Qt libraries, so no Qt installation is needed.

1. Download the latest `DrishtiRemote-linux-x64.tar.gz` from the [releases page](https://github.com/NaveenKumarYeluri/drishti-remote-linux/releases) and extract it:

   ```bash
   mkdir -p ~/Apps/DrishtiRemote
   tar -xzf DrishtiRemote-linux-x64.tar.gz -C ~/Apps/DrishtiRemote
   ```

2. Run `./DrishtiRemote` on both PCs.

3. **On the PC you want to control (host):** open Drishti Remote and look at **This PC**. Share the 9-digit **Device ID** and the current **Security code**. Use **Settings → Local relay server** to start a relay on this PC, or use direct/LAN as appropriate.

4. **On the PC you are connecting from:** open **Connect**, choose **Internet · Device ID** (or **Local network · Direct**), enter the target and the one-time code, optionally turn on **View only** to watch without controlling, and select **Connect**.

5. **On the host:** review the connection request showing the controller's name, authentication type, connection route, and whether it is view only, then select **Allow** (or **Deny**). Nothing is shared until you allow it.

6. The viewer window opens. Use the toolbar to change stream quality, switch monitors, toggle fullscreen, or disconnect.

To allow connections without anyone at the host, enable **Unattended access** in **Settings** and set a password of at least 8 characters.

### Desktop integration (optional)

The release tarball includes `drishti-remote.desktop` and icons under `share/`. To add the app to your application menu:

```bash
./install-desktop-entry.sh          # copies the .desktop file and icons into ~/.local
```

and remove it later with `./uninstall-desktop-entry.sh`. The app itself never needs to be installed as root.

### Linux display and device support

| Capability | X11 session | Wayland session |
| --- | --- | --- |
| Screen capture (host) | Full (X11 root capture with cursor) | Best-effort via `xdg-desktop-portal` ScreenCast + PipeWire (the desktop shows a share prompt) |
| Mouse/keyboard input (host) | Full (XTest) | Best-effort via `uinput` (needs write access to `/dev/uinput`, e.g. the `input` group or the udev rule in `deploy/udev/`); XTest through XWayland covers X11 apps only |
| Clipboard | Full (Qt clipboard on X11, bridged to the desktop clipboard under XWayland) | Full (Qt clipboard is Wayland-native) |
| System audio capture/playback | PipeWire/PulseAudio monitor capture and playback (libpulse) | Same as X11 (audio is desktop-session independent) |
| Viewer window | Fullscreen, stats, chat, recording | Same |

Details, dependency packages per distribution, and troubleshooting: [docs/LINUX_PLATFORM.md](docs/LINUX_PLATFORM.md).

### In-app updates (Linux)

Open **Settings → Updates** to see the installed version and the last check time.

- **Check now** always works, even with automatic checks off. Drishti Remote queries the public GitHub Releases list for `NaveenKumarYeluri/drishti-remote-linux` with no credentials or device identifiers; it offers a release only when it is newer, matches the selected channel, and includes both `DrishtiRemote-linux-x64.tar.gz` and `DrishtiRemote-linux-x64.tar.gz.sha256`.
- **Check for updates automatically** is off by default (daily, weekly, monthly, or custom every-N-days). **Beta channel (pre-releases)** is off by default.
- **Download** streams the tarball, verifies its SHA-256, and extracts it to `~/.local/share/drishti-remote/updates/<version>/payload`. You still choose when to install.
- **Restart and install** launches a detached helper script that waits for Drishti Remote to exit, copies the staged files over the app folder, and starts `DrishtiRemote` again. Settings, saved devices, and history live under `~/.config/drishti-remote/` and are kept.
- Keep the app in a folder your Linux user can write to; builds run from source cannot self-update.

### System audio

System audio forwarding is **off by default**. On the host PC, open **Settings → Hosting & network** and turn on **Share system audio**; the host then captures its default output device (PipeWire/PulseAudio monitor) for each connected session and sends it encrypted to the viewer. The viewer toolbar shows **Mute / Unmute** while audio is available.

### Session recording

While connected to a remote PC, select **Record** in the viewer toolbar. A red `REC 00:12` indicator appears over the video (and remains visible in fullscreen). Recordings capture the incoming remote **video frames only** and are written as `session-YYYYMMDD-HHMMSS.drishtirec` in `~/Videos/DrishtiRemote/Recordings`. Open **Settings → Recordings** to play recordings in the built-in player.

## Relay server: beginner's step-by-step

The relay server lets another device connect to your 9-digit Device ID from a different network. It is self-hosted — there is no Drishti hosted service. The release tarball bundles a relay binary under `relay/`, so the in-app **Local relay server** controls work out of the box.

### Option A — Use the in-app relay (recommended)

1. On the host PC, open **Settings** in Drishti Remote.
2. Confirm **Register on the relay server** is turned on and **Relay URL** is `ws://127.0.0.1:47800`. If you change either value, click **Save settings**.
3. In the **Local relay server** card, click **Start** and wait for the chip to read **Running**.
4. If your firewall asks, allow inbound TCP `47800` (and UDP `47800` if you want direct P2P hole punching) on your LAN.
5. Optional check: open `http://127.0.0.1:47800/healthz` in a browser on the host PC. You should see `"status":"ok"` and `"paused":false`.
6. On **This PC** in Drishti Remote, confirm **Accept connections** is on, and note the 9-digit **Device ID** and the current **Security code**.
7. On the other PC or phone, set its relay URL to `ws://<this-PC-IP>:47800` (use the LAN IP shown on **This PC → Your direct addresses**, not `127.0.0.1`), enter the device ID and one-time code, and connect.
8. On the host PC, select **Allow** in the connection request dialog.
9. When you finish, click **Stop** in **Settings → Local relay server**. Closing Drishti Remote also stops the in-app relay.
   - **Pause** stops new devices from connecting while an existing remote session keeps working; **Resume** accepts new connections again.
   - **Close** force-stops the relay and disconnects active sessions immediately.

### Option B — Run the relay from a terminal

1. Download `DrishtiRelay-linux-x64.tar.gz` from the same release (or use the bundled `relay/DrishtiRelay` from the app tarball).
2. Extract it to a folder, for example `~/Apps/DrishtiRelay`.
3. Run `./DrishtiRelay`. A console stays open while the relay runs; stop it with `Ctrl+C`.
4. Check `http://127.0.0.1:47800/healthz` — `"status":"ok"` means the relay is ready.
5. Point Drishti Remote at the relay as in Option A.

For systemd, Docker, TLS reverse proxies, and firewall details see [docs/SELF_HOSTING.md](docs/SELF_HOSTING.md). A one-command helper is included in the repository:

```bash
scripts/relay.sh            # foreground; Ctrl+C stops it
scripts/relay.sh -b         # background (PID + logs under ~/.local/state/drishti-remote)
scripts/relay.sh -s         # status
scripts/relay.sh -x         # stop
```

## Build from source

Requirements: **C++20 compiler (GCC 12+ or Clang 15+), CMake 3.24+, Qt 6.5+** (Core, Gui, Widgets, Network, WebSockets, DBus, Svg, Test) and **OpenSSL 3** dev packages. Local builds are intentionally resource-capped; GitHub Actions is the authoritative full build.

```bash
# Configure and build (capped: max 2 compile jobs)
scripts/build.sh

# Run tests
scripts/build.sh test

# Run the desktop app (dev build)
scripts/build.sh run-app

# Run the relay server (dev build)
scripts/build.sh run-server
```

Without the helper:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_JOB_POOLS="compile=2;link=2"
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

Arch Linux: `sudo pacman -S --needed base-devel cmake qt6-base qt6-svg qt6-websockets qt6-test openssl` — everything else is already on a desktop system.
Debian/Ubuntu: `sudo apt install build-essential cmake qt6-base-dev qt6-svg-dev libqt6websockets6-dev libgl1-mesa-dev libssl-dev`.

GitHub Actions is the authoritative full build. Releases are produced by `.github/workflows/release.yml`: the tag version (for example `v0.2.0`) is stamped into the app build, and each release includes `DrishtiRemote-linux-x64.tar.gz.sha256` beside the app tarball for in-app update verification.

## Where data is stored

| Data | Location |
| --- | --- |
| **App settings, address book, history, unattended verifier** | `~/.config/drishti-remote/settings.json` (`$XDG_CONFIG_HOME`) |
| **Rotating app logs** | `~/.local/state/drishti-remote/logs/` (`$XDG_STATE_HOME`) |
| **In-app update staging** | `~/.local/share/drishti-remote/updates/<version>/` (`$XDG_DATA_HOME`) |
| **Received files** | `~/Downloads/DrishtiRemote` (XDG download dir when available) |
| **Session recordings** | `~/Videos/DrishtiRemote/Recordings/` (XDG videos dir when available) |
| **Start at login** | `~/.config/autostart/drishti-remote.desktop` |
| **Relay server** | Stateless; no database or persistent storage |

## Repository layout

```
src/
  core/                            C++20 protocol core (static lib `drishti_core`): SRP, AES-GCM channel,
                                   transports (TCP, relay WebSocket, reliable UDP), P2P negotiation, relay
                                   client, LAN discovery, handshake, host/controller services, settings
  platform/                        Linux platform layer (static lib `drishti_platform`): X11 capture/input,
                                   Wayland portal capture, uinput input, clipboard, PulseAudio/PipeWire
                                   audio, XDG paths, autostart
  server/                          DrishtiRelay: Qt-based console relay/rendezvous server (WebSockets)
  app/                             DrishtiRemote: Qt Widgets desktop UI
tests/                             QtTest suites: crypto, protocol, transports, relay server,
                                   host/controller integration, settings/rules, app logic
docs/                              Architecture, protocol, self-hosting, security, Linux platform,
                                   build/CI, roadmap, contributing
assets/branding/                   Canonical app/relay icon (SVG, multi-size ICO, 256px PNG)
scripts/build.sh                   Resource-capped local build helper
scripts/relay.sh                   One-command local relay server (foreground/background/status/stop)
scripts/package.sh                 Release bundle builder (bundled libs, desktop entry, icons)
deploy/                            systemd unit, desktop entry, udev rule, Caddy example, AppImage config
Dockerfile, docker-compose.yml     Relay server container build
```

## Documentation

- [AGENTS.md](AGENTS.md) — project state and handoff notes (read this first if you are an AI or a new contributor)
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — components, threading, session flow
- [docs/PROTOCOL.md](docs/PROTOCOL.md) — handshake, frames, control messages, relay signaling
- [docs/LINUX_PLATFORM.md](docs/LINUX_PLATFORM.md) — X11/Wayland capture, input, clipboard, audio, paths
- [docs/SELF_HOSTING.md](docs/SELF_HOSTING.md) — deploying the relay server with Docker, binaries, TLS
- [docs/SECURITY.md](docs/SECURITY.md) — threat model, cryptography, reporting vulnerabilities
- [docs/ROADMAP.md](docs/ROADMAP.md) — what is done and what comes next
- [docs/CONTRIBUTING.md](docs/CONTRIBUTING.md) — build rules, coding style, commit conventions
- [docs/BUILD_AND_CI.md](docs/BUILD_AND_CI.md) — GitHub Actions builds, local capped builds, releases

## Roadmap highlights

Planned/implemented: SRP-6a + AES-256-GCM end-to-end sessions, rotating OTP with host approval, unattended verifier, direct TCP, LAN discovery, self-hosted relay with optional UDP hole punching and direct P2P fallback, multi-monitor, adaptive JPEG streaming, clipboard sync (text, images, copied files), resumable file transfer in both directions, encrypted in-session chat, opt-in host system-audio forwarding with viewer mute, fullscreen, history, settings, theme, X11 capture/input/clipboard, Wayland portal capture + uinput input, opt-in in-app updates with verified downloads, local session recording with in-app playback.

Later: IPv6 and HTTP proxy support, NAT traversal refinements, Flatpak packaging, hardware video encoding, audio compression/bidirectional audio, Wayland RemoteDesktop (libei) input, SPAKE2/Noise and an external security audit. See [docs/ROADMAP.md](docs/ROADMAP.md).

## License

Drishti Remote — Linux edition is free software licensed under the **GNU Affero General Public License v3.0 or later (AGPL-3.0-or-later)**. See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md) for upstream attribution.

This program is distributed in the hope that it will be useful, but **WITHOUT ANY WARRANTY**; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
