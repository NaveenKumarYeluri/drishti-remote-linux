[![Drishti Remote icon](assets/branding/drishti-icon.svg)](assets/branding/drishti-icon.svg)

# Drishti Remote — Linux edition

**दृष्टि** (Drishti) means *vision*. Drishti Remote for Linux is an open-source C++20 and Qt 6 project with a **view-only desktop controller**, **attended X11 hosting**, and a **self-hosted relay**.

The controller uses protocol v1 from the [Windows edition](https://github.com/NaveenKumarYeluri/drishti-remote). The Linux build and relay are tested in CI; interactive Linux–Windows testing is still pending. See the [roadmap](docs/ROADMAP.md) for remaining hosting and viewer features.

## Try the Linux controller

Build from source using the dependencies in [Build and CI](docs/BUILD_AND_CI.md):

```bash
scripts/build.sh
scripts/build.sh run-app
```

1. On a host that supports Drishti Remote protocol v1, enable hosting and get its current security code or unattended password.
2. In Linux **Connect**, choose **Direct address** and enter `host` or `host:port` (default TCP port `47821`). To use a shared relay, save its URL in **Settings**, choose **Device ID through relay**, and enter the host's 9-digit ID.
3. Choose the authentication type and select **Connect**. The host may need to approve the request.
4. The window shows live video with connection quality, resolution, frame rate, and round-trip latency. Use the display selector for multi-monitor hosts, choose a stream-quality preset, click the stats chip to copy diagnostics, open encrypted **Chat** (or press **F9**), press **F11** for fullscreen, or select **Disconnect** in the viewer or **End session** on the Sessions page.

The Linux interface follows the Windows edition’s layout. Select Dark, Light, or System under **Settings**. Successful connections are saved to the **Address book**, where you can search, group, favorite, edit, or remove devices and give a 9-digit ID its own relay server. **Sessions** keeps a clearable history of outgoing and incoming sessions (up to 100 entries).

The app requests view-only access for every session. Encrypted in-session chat stays available in view-only sessions and is kept in memory only; messages are not saved. Input, clipboard, file transfer, and audio controls are not exposed in this preview. A Linux desktop can run the controller on X11 or Wayland.

## Share your screen on X11

On an X11 desktop, open **This PC** and turn on **Accept connections**. Give the viewer the direct address or, if the relay is online, the device ID. Share the current security code with them and approve their request when prompted. Every incoming session is view-only. Active viewers appear in **Sessions**, where you can chat with them or disconnect them, and completed or closed sessions are recorded in the session history. Turn sharing off to disconnect viewers and stop accepting requests. Hosting on Wayland is still planned.

## Run the relay

```bash
scripts/build.sh run-server
curl --fail http://127.0.0.1:47800/healthz
```

Set the same relay URL on the two PCs when connecting by device ID. `127.0.0.1` is only reachable on the machine running the relay. See [Self-hosting](docs/SELF_HOSTING.md) for environment settings, Docker, and TLS deployment.

## Project layout

| Path | Purpose |
| --- | --- |
| `src/app/` | Qt Widgets controller, session status, and viewer |
| `src/core/` | Protocol, transports, host/controller services, and settings |
| `src/platform/` | In-development Linux platform backends and XDG helpers |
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
