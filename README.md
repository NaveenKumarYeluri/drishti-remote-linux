[![Drishti Remote icon](assets/branding/drishti-icon.svg)](assets/branding/drishti-icon.svg)

# Drishti Remote — Linux edition

**दृष्टि** (Drishti) means *vision*. Drishti Remote for Linux is an open-source C++20 and Qt 6 project with a **desktop controller** (remote mouse and keyboard control, or opt-in view-only, plus encrypted chat, clipboard and file transfer, optional remote audio with Mute/Unmute, and local session recording, playback, and export), **X11 and Wayland hosting** with attended approval or opt-in unattended password access, optional system-audio sharing, and a **self-hosted relay**. Relay WebSocket connections can optionally use an HTTP/HTTPS proxy (HTTP CONNECT).

The controller uses protocol v1 from the [Windows edition](https://github.com/NaveenKumarYeluri/drishti-remote). The Linux build and relay are tested in CI; interactive Linux–Windows testing is still pending. See the [roadmap](docs/ROADMAP.md) for remaining hosting and viewer features.

## Install a release build

Each GitHub release provides self-contained Linux x64 assets (built and smoke-tested by CI) with matching `.sha256` files:

- `DrishtiRemote-linux-x64.AppImage` — single-file app. Run `chmod +x DrishtiRemote-linux-x64.AppImage` and launch it; the AppImage mount is read-only, so updates are downloaded and replaced manually from the release page. It needs FUSE (or run with `APPIMAGE_EXTRACT_AND_RUN=1`).
- `DrishtiRemote-linux-x64.tar.gz` — extract it and run `./install-desktop-entry.sh` to add the application-menu entry and icons, then launch `bin/DrishtiRemote`. The in-app updater can install tarball updates when the extracted folder is writable.
- `DrishtiRelay-linux-x64.tar.gz` — self-contained relay server with its `lib/` folder and systemd unit; see [Self-hosting](docs/SELF_HOSTING.md).

The app and relay archives bundle Qt, OpenSSL, and related runtime libraries; core desktop libraries (glibc, X11/Wayland client, graphics drivers, PulseAudio/PipeWire) are provided by the host system.

## Try the Linux controller

Build from source using the dependencies in [Build and CI](docs/BUILD_AND_CI.md):

```bash
scripts/build.sh
scripts/build.sh run-app
```

1. On a host that supports Drishti Remote protocol v1, enable hosting and get its current security code or unattended password.
2. In Linux **Connect**, choose **Direct address** and enter `host`, `host:port`, or a bracketed IPv6 address such as `[2001:db8::5]:47821` (default TCP port `47821`). Hosts listen on both IPv4 and IPv6 when bound to all interfaces, and controllers race resolved IPv6/IPv4 addresses with a 250 ms happy-eyeballs stagger. To use a shared relay, save its URL in **Settings**, choose **Device ID through relay**, and enter the host's 9-digit ID.
3. Choose the authentication type and select **Connect**. The host may need to approve the request.
4. The window shows live video with connection quality, resolution, frame rate, and round-trip latency. By default you can move the remote pointer, click, scroll, and type on the screen surface; use the Connect page's **View only** toggle to request a session without remote input, clipboard, or file access. When the host shares system audio, the viewer plays it locally and adds a **Mute/Unmute** toolbar button. Use the display selector for multi-monitor hosts (it updates live when the host's monitor layout changes), choose a stream-quality preset, click the stats chip to copy diagnostics, open encrypted **Chat** (or press **F9**), press **F11** for fullscreen, or select **Disconnect** in the viewer or **End session** on the Sessions page. The viewer releases all held keys and mouse buttons when it loses focus, when chat receives focus, and when the session ends.

The Linux interface follows the Windows edition’s layout. Select Dark, Light, or System under **Settings**. Successful connections are saved to the **Address book**, where you can search, group, favorite, edit, or remove devices and give a 9-digit ID its own relay server. **Sessions** keeps a clearable history of outgoing and incoming sessions (up to 100 entries).

The **View only** toggle on Connect defaults to off; turn it on when you only want to watch the remote screen. Encrypted in-session chat stays available in view-only sessions and is kept in memory only; messages are not saved. Clipboard sync for text, images, and copied files runs automatically in both directions during control sessions, with notices in the viewer for received clipboard files; copying diagnostics does not overwrite the remote clipboard. File transfer is available in the viewer: send one or more files from the **Send file** toolbar button or by dragging them onto the remote screen, accept or decline host offers with an optional **Auto-accept for this session**, and follow progress, Pause/Resume, Cancel, Retry, and shared-file history in the **Files** side tab. On the host, each active control session on **Sessions** has a **Send file** button that queues one or more files to that viewer, with progress, **Pause send**/**Resume send**, **Cancel send**, **Retry send**, and **Dismiss** controls. Regular files sent by a controller ask **Receive**/**Decline** (with an option to auto-accept files from that controller for the rest of the session); clipboard copied-file batches still sync automatically. Remote system audio plays locally when the host shares it (with **Mute/Unmute** available in control and view-only sessions); when both peers support it the host compresses audio with IMA ADPCM, falling back to PCM for older clients. If playback is unavailable on this PC, the viewer shows a notice once. Session recording is available from the viewer toolbar: choose **Record** to save the remote video stream locally as a `.drishtirec` file (video only; no audio, chat, clipboard, or files), with a `REC mm:ss` indicator while recording. Open **Recordings** to play, delete, or open the recordings folder, and to choose how many recent recordings to list (1–500; default 10). The built-in player can export a recording as a Motion JPEG **AVI** (constant frame timing, frames copied unchanged) or a variable-frame-rate QuickTime **MOV**; MOV export can re-encode frames to **Original**, **1920 px**, **1280 px**, or **720 px** on the longest side. Exports run in the background with progress and **Cancel export**, write a temporary `.part` file, and replace the destination only on success. Recording and export are local-only, allowed in view-only sessions, and recording stops automatically when the session ends or the recording reaches its size/frame limit. A Linux desktop can run the controller on X11 or Wayland, and can host on X11 or Wayland (Wayland hosting uses the system screen-sharing portal and `/dev/uinput` for remote input).

Under **Settings → Hosting & network**, you can choose whether to allow attended sessions, register on the relay server (with the **Relay URL** for self-hosted relays), enable the direct TCP listener and its **Direct port** (1024–65535, default `47821`), enable **Local network discovery**, enable **Direct peer-to-peer (UDP hole punching)**, and choose whether to **Auto-accept files from controllers** (off by default; when off, each regular file offer asks before saving). Hosting changes apply immediately while sharing is active. The **Unattended** page enables or disables unattended access and sets or changes its password (at least 8 characters); changes apply immediately while sharing is active, and only a salted PBKDF2-SHA256 SRP verifier is stored. **This PC** shows whether unattended access is on. The optional **HTTP proxy** field routes host relay registration and controller relay connections through an `http://` or `https://` proxy (HTTP CONNECT, no credentials or paths; leave blank for a direct connection). Direct TCP, LAN discovery, P2P UDP, and the local relay bypass the proxy. When **Local network discovery** is enabled, **This PC → Nearby devices** lists other Drishti Remote PCs discovered on the same network; **Connect** fills in their direct address on the Connect page. Under **Settings**, **Start at login** creates or removes an XDG autostart entry. **Updates** checks public GitHub Releases (automatic checks are off by default; choose a frequency or **Check now**), downloads `DrishtiRemote-linux-x64.tar.gz`, verifies its SHA-256 checksum, and stages it safely under the XDG data directory; installing starts only when you choose **Restart and install**, and **Skip this version** hides that release. When running from an AppImage, **Open release page** is offered instead because the mounted AppDir is read-only; download and replace the AppImage manually. **Local relay server** starts, pauses, resumes, and stops the bundled or app-local `DrishtiRelay` with a random loopback-only control token and stops it when the app exits. **Diagnostics & logs** opens the rotating log folder or exports a sanitized text report, and **About → Environment** shows capture/input/audio capability diagnostics. Logs never contain passwords, one-time codes, SRP values, clipboard or chat contents, screen contents, or file bytes.

## Share your screen

Open **This PC** and turn on **Accept connections**. Give the viewer the direct address, select their PC under **Nearby devices** on the same network, or share the 9-digit device ID if the relay is online. Share the current security code with them and approve their request when prompted. The consent dialog states whether the incoming request is view-only or asks for keyboard and mouse control, and Deny remains the default. For access without per-connection approval, set a password on the **Unattended** page; controllers choose **Unattended password** on Connect. Disable unattended access there to return to one-time codes and approval for every connection. Active sessions appear in **Sessions**, where you can see a **VIEW ONLY** or **CONTROL** chip, chat with the viewer, or disconnect, and completed or closed sessions are recorded in the session history. In **Settings**, opt in to **Share system audio** to send this PC's speaker output to connected controllers (off by default; the viewer's audio button appears only when capture starts). Turn sharing off to disconnect viewers and stop accepting requests.

- **X11:** hosting works directly. When XTest control is available, X11 hosts accept both view-only and control requests; if input injection is unavailable, the host falls back to view-only automatically.
- **Wayland:** the first time you enable **Accept connections**, the desktop's screen-sharing portal asks which display to share. Capture uses that approval through PipeWire (the `libpipewire-0.3` runtime must be installed). Remote keyboard and pointer control uses `/dev/uinput`: if it is missing or not writable, the host still shares the screen but accepts view-only requests only and shows the reason in **This PC** and **About → Environment**. Grant access with `deploy/udev/99-drishti-uinput.rules` and the `input` group; see [docs/LINUX_PLATFORM.md](docs/LINUX_PLATFORM.md) for details and limitations (text injection follows the host layout).

## Run the relay

```bash
scripts/build.sh run-server
curl --fail http://127.0.0.1:47800/healthz
```

Set the same relay URL on the two PCs when connecting by device ID. `127.0.0.1` is only reachable on the machine running the relay. See [Self-hosting](docs/SELF_HOSTING.md) for environment settings, Docker, and TLS deployment.

## Project layout

| Path | Purpose |
| --- | --- |
| `src/app/` | Qt Widgets controller, hosted sessions, recordings, updater, local relay controls, and logs |
| `src/core/` | Protocol, transports, host/controller services, and settings |
| `src/platform/` | Linux X11/Wayland capture and input, clipboard, audio, XDG paths/autostart, and diagnostics |
| `src/server/` | Relay, HTTP status, and UDP reflector |
| `tests/` | QtTest protocol, core integration, and relay tests |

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

## License

Drishti Remote — Linux edition is free software licensed under the **GNU Affero General Public License v3.0 or later (AGPL-3.0-or-later)**. See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md) for upstream attribution.

This program is distributed in the hope that it will be useful, but **WITHOUT ANY WARRANTY**; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
