# Drishti Remote Linux — Project State & AI Handoff

> **This file is the single source of truth for the project.** Update it whenever architecture, status, commands, or decisions change. Other AIs/developers should read this first, then [docs/](docs/).

Last updated: 2027-01-02

## 1. What we are building

**Drishti Remote — Linux edition** (दृष्टि = "vision/sight") is the Linux port of the open-source remote desktop application Drishti Remote.

- **Now:** Qt Widgets controller with remote mouse/keyboard control and an opt-in view-only toggle, address book and session history, encrypted in-session chat, clipboard sync for text/images/copied files in both directions, viewer file transfer (queued sends with drag-and-drop, host offer Receive/Decline with session auto-accept, progress, pause/cancel/retry, shared-file history), host-side file sending from the Sessions page (per-viewer **Send file** queue with progress, Pause/Resume send, Cancel send, Retry send, and Dismiss), host-side incoming controller file offers (Receive/Decline prompt with 60-second timeout, optional per-session auto-accept, and **Settings → Hosting & network → Auto-accept files from controllers**), remote system-audio playback with Mute/Unmute (negotiated IMA ADPCM compression with PCM fallback for older peers), local session recording and playback (`.drishtirec`, Record/Stop + `REC mm:ss`, Recordings page with confirmed delete and 1–500 list limit, built-in playback window, Motion JPEG AVI and variable-frame-rate QuickTime MOV export with optional MOV resolution re-encode, progress/cancel, atomic `.part` output), optional HTTP/HTTPS proxy support for relay WebSocket connections (host registration and controller connections through HTTP CONNECT, validated in Settings without credentials or paths), IPv6 direct connectivity (dual-stack host listeners, bracketed IPv6 hints, happy-eyeballs IPv6/IPv4 address racing), LAN discovery with a **Nearby devices** list on This PC (Connect prefills the direct address), wired **Settings → Hosting & network** toggles (allow attended sessions, register on relay, direct TCP listener and port, local network discovery, direct P2P/UDP hole punching) applied to host and controller options, rotating privacy-safe logs with diagnostic export, Start at login XDG autostart, in-app local relay controls, SHA-256-verified GitHub Releases updates with explicit Restart and install, an **Unattended** page that enables/disables unattended access and sets or changes the password (minimum 8 characters, applied immediately to a running host, only a PBKDF2-SHA256 verifier stored), and opt-in X11 hosting (XTest control, or view-only fallback when input injection is unavailable, plus opt-in system-audio sharing) over direct TCP or shared relay with attended approval or unattended password access, plus the self-hosted relay, and self-contained Linux release assets (bundled-libraries tarball and AppImage with desktop entry/icons and tag-stamped versions). Pre-release `v0.1.0-rc.1` is published and its downloadable assets were re-verified with `scripts/smoke-package.sh`. Interactive cross-edition verification on clean systems is pending.
- **Interoperability (hard requirement):** wire-compatible with the Windows edition (`https://github.com/NaveenKumarYeluri/drishti-remote`, .NET 11 + Avalonia) — same protocol v1, same 9-digit device IDs, same relay server, Linux ⇄ Windows sessions in both directions.
- **Derivation:** the protocol design, relay behavior, feature set, tests structure, branding, and docs are adapted from the upstream Windows edition (AGPL-3.0-or-later). All C++ code in this repo is a from-scratch implementation of the same wire protocol; the Linux platform layer, packaging, scripts, and CI are new. See [NOTICE.md](NOTICE.md).
- **License:** GNU Affero General Public License v3.0 or later (AGPL-3.0-or-later).
- **Repository:** public GitHub repository `NaveenKumarYeluri/drishti-remote-linux`, with CI and release workflows under `.github/workflows/`.

### Product goals (feature parity with the Windows edition, adapted to Linux)

- Remote screen viewing and mouse/keyboard control over LAN or internet.
- Hybrid connectivity: LAN discovery (UDP), direct TCP, optional self-hosted relay for 9-digit-ID connections (with optional HTTP/HTTPS proxy for relay WebSockets), direct UDP hole punching with relay fallback.
- Security: end-to-end encryption (SRP-6a PAKE + AES-256-GCM), rotating one-time code, host approval by default, opt-in unattended mode (stored PBKDF2-SHA256 SRP verifier only; legacy `sha256-v1` verifiers still accepted).
- Multi-monitor selection with live display-layout refresh, adaptive JPEG streaming, clipboard sync (text/images/copied files), encrypted in-session chat, view-only sessions, resumable bidirectional file transfer, host system audio (opt-in, IMA ADPCM when negotiated with PCM fallback), session recording/playback/AVI-MOV export, address book, history, light/dark theme, rotating privacy-safe logs, in-app local relay controls, in-app updates.

## 2. Agreed decisions (Q&A with the owner)

| Topic | Decision |
|---|---|
| Stack | **C++20 + Qt 6 (Widgets) + OpenSSL + native Linux APIs.** No .NET (owner rejected it), no Electron, no memory-hungry runtimes. Protocol core, relay server, platform layer and UI all in C++. |
| Why Qt | Toolchain already on the dev machine (qt6-base 6.12.1, gcc 16, CMake 4.5, gtest), low memory, `QClipboard` covers X11+Wayland clipboard natively, `QWebSocket`/`QTcpSocket`/`QUdpSocket` for networking, QSS theming for a modern look. |
| Interop | **Full** with the Windows edition: protocol v1 unchanged, same relay. Linux reports platform `linux` on the wire. `docs/PROTOCOL.md` (ported from upstream) is the wire reference. |
| Repo | `~/Videos/drishti-remote-linux`, public GitHub repo `NaveenKumarYeluri/drishti-remote-linux`, pushed via the owner's `gh` login **after the build/tests are green**. |
| Git identity | Repo-local `Drishti Contributors <drishti-contributors@users.noreply.github.com>`. **Never** use the owner's personal name/email. |
| Builds | **GitHub Actions is the authoritative build** (release packaging: bundled-libs tar.gz **and** AppImage, relay tar.gz, Docker). Local builds are allowed **only for less intensive tasks** (dev builds, tests) and must be resource-capped (`scripts/build.sh`: 2 compile jobs). |
| Packaging | **Both** `DrishtiRemote-linux-x64.tar.gz` (bundled Qt/OpenSSL libs, desktop entry, icons, relay) **and** `DrishtiRemote-linux-x64.AppImage`, each with `.sha256`; plus relay-only `DrishtiRelay-linux-x64.tar.gz`. In-app updater consumes the tar.gz. |
| Linux display support | **X11 full + Wayland best-effort**: X11 hosts through XRandR/XTest; Wayland hosts through `xdg-desktop-portal` ScreenCast + PipeWire capture with `/dev/uinput` keyboard/pointer input (view-only fallback when `/dev/uinput` is not writable). The dev machine has no root, so uinput/udev-dependent and portal permission paths degrade gracefully with clear diagnostics. |
| Names | **Use Indian names wherever possible** in examples, sample data, and test fixtures (Aarav, Meera, Kabir, Ananya, Rohan, Lakshmi, …). The project name itself is Indian (Drishti). |

## 3. Resource rules for AI/developers

- Local machine: Arch Linux, KDE Plasma on **Wayland** (XWayland available, `DISPLAY=:1`), 4 cores, ~8 GB RAM (other apps running), ~9 GB free disk. **No root/sudo.**
- Installed toolchain (system packages): gcc/g++ 16, CMake 4.5, Qt 6.12.1 (Widgets/Network/WebSockets/DBus/Test/Svg/Multimedia), OpenSSL 3 headers, X11/Xtst/Xfixes/Xrandr headers, PipeWire 1.6.12 headers, libpulse headers, dbus-1 headers, gtest 1.18.
- **Only run resource-capped local builds** via `scripts/build.sh` (or `-j2` directly). Self-contained packaging, AppImage builds, and Docker image builds belong in GitHub Actions — do not run them locally.
- Tests must not require a real display server, audio devices, or admin rights; hardware-dependent Linux integration tests are opt-in via `DRISHTI_LINUX_E2E=1` and skip otherwise.
- Never install large toolchains without asking the owner first.

## 4. Privacy and git rules (non-negotiable)

- **No personal data in git.** Never commit real names, personal email addresses, local user paths (`/home/<user>`), device IDs, app settings/history, credentials, or certificates. Commits use the repo-local identity from section 2; `.gitignore` blocks build output, app runtime data, local config/secrets, and certificates.
- **Small, meaningful commits.** One feature or bug fix per commit with conventional prefixes: `feat(core):`, `feat(app):`, `feat(platform):`, `feat(server):`, `fix(...)`, `test(...)`, `build:`, `ci:`, `docs:`, `chore:`. Never squash unrelated work. Commit only after the related build/tests pass (or clearly note WIP in the body).
- The upstream repository URL and its GitHub account name appear only where attribution/docs require it (README, NOTICE, updater constants) — that is a public project reference, not personal data.

## 5. Target repository layout

```
CMakeLists.txt                          Root build (Qt6, OpenSSL, ctest)
cmake/                                  Helper modules (warnings, Qt setup)
AGENTS.md                               This file
README.md, NOTICE.md, LICENSE, docs/    User/developer documentation
assets/branding/                        Canonical brand icon: drishti-icon.svg, drishti.ico, drishti-256.png
scripts/build.sh                        Resource-capped local build/test/run helper
scripts/relay.sh                        Local relay helper (foreground/background/status/stop)
scripts/package.sh                      Release builder: self-contained app/relay tar.gz + AppImage + SHA-256
scripts/bundle-runtime.sh               Copies Qt plugins + shared libraries, writes qt.conf, sets RPATH
scripts/build-appimage.sh               Stages an AppDir and builds AppImage with pinned appimagetool
scripts/install-desktop-entry.sh        Installs/removes per-user desktop entry and icons
scripts/smoke-package.sh                Headless checks for release assets, checksums, bundling, version and startup
deploy/                                 systemd unit, desktop entry, udev rule, Caddy example, AppImage config
src/
  core/                                 Static lib `drishti_core` (Qt6::Core/Network/Gui, OpenSSL):
    crypto/                             Srp (OpenSSL BIGNUM SRP-6a, sha256-v1 + pbkdf2-sha256-v1 KDF
                                        negotiation), SrpVerifier, OneTimeCode,
                                        SecureChannel (AES-256-GCM, HKDF-SHA256, counter nonces)
    protocol/                           Packet codecs (kinds 1–7), ControlMessage (JSON), ChatRules,
                                        AudioRules, AudioAdpcmCodec, ClipboardRules, FileTransferRules, UdpReflection, RelaySignal
    transport/                          Transport interface, TcpTransport (length-prefixed framing),
                                        RelayClient + RelaySessionTransport (QWebSocket), ProxyRules,
                                        UdpTransport (reliable DRU1), P2PNegotiator
    session/                            SessionHandshake (host + controller state machines), HandshakeErrors
    services/                           HostService, HostOptions, HostSessionRunner, ControllerService,
                                        ConsentPrompt, ChatModels, ConnectionQuality
    storage/                            AppSettings, AddressBook, SessionHistoryRules,
                                        SettingsStore (XDG paths, same camelCase JSON schema)
    net/                                LanDiscovery (UDP 47825), EndpointParser
    platform/                           AudioPcmConverter (48 kHz stereo conversion/resampling)
  platform/                             Static lib `drishti_platform` (new in this repo):
    LinuxPaths, LinuxSession            XDG paths, session detection (X11/Wayland/Headless)
    LinuxPlatform                       Startup/About capability diagnostics (session/display/input/audio)
    X11ScreenCapture                    XRandR monitors, XGetImage, XFixes cursor, QImage resize/JPEG
    PortalScreenCapture                 xdg-desktop-portal ScreenCast + PipeWire stream (async, runtime QLibrary)
    X11InputSink                        XTest mouse/wheel/keys, Win-VK → keysym/keycode mapping, Unicode text
    UinputInputSink                     /dev/uinput virtual keyboard + absolute mouse (Wayland)
    LinuxClipboard                      QClipboard wrapper: text, PNG image, file URL list
    LinuxAudioCapture/Playback          libpulse (PulseAudio simple API) monitor capture + playback,
                                        48 kHz/16-bit/stereo, software volume
    XdgAutostart                        ~/.config/autostart/drishti-remote.desktop management (absolute quoted Exec, error reporting)
  server/                               Executable `DrishtiRelay` (Qt console app):
    RelayHub, WebSocket endpoints /ws/host + /ws/control, /healthz, /api/info,
    landing page, favicon, pause mode, loopback control endpoint, RelayUdpReflector
  app/                                  Executable `DrishtiRemote` (Qt Widgets):
    main.cpp, MainWindow                Sidebar shell + pages (Home, Connect, Sessions, Recordings, Settings, Unattended, About)
    ConsentDialog, ViewerWindow, HostChatDialog, ChatPanel, RecordingWindow
    viewmodels/                         Headless-testable QObject view models + commands (planned)
    services/                           AppLog/RotatingLogWriter (sanitized rotating logs, export),
                                        VirtualKeys (Avalonia-equivalent VK map), UpdateManifest/Transport/
                                        Archive/Stager/Service, RelayControlClient/LocalRelayManager,
                                        SessionRecorder/Player, RecordingAviExporter/RecordingMovExporter
                                        (MJPEG AVI / VFR MOV export), RecordingsLibrary, ViewerRecordingController
    styles/                             QSS theme (dark/light), vector icon resources (QtSvg)
tests/                                  QtTest suites mirroring upstream test areas:
    crypto, protocol codecs/rules, TCP framing, UDP transport/P2P, handshake,
    relay server, host/controller integration (loopback), settings/storage,
    Linux platform logic (paths, key maps, capture geometry, autostart, updater)
.github/workflows/                      ci.yml, release.yml
Dockerfile, docker-compose.yml          Relay server container build
```

## 6. Architecture summary

The architecture mirrors the upstream Windows edition ([docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), [docs/PROTOCOL.md](docs/PROTOCOL.md)):

- `core` depends only on Qt (Core/Network/Gui) + OpenSSL. `platform` and `server` depend on `core`. `app` depends on `core` + `platform`.
- Transports: direct TCP (1-byte kind + 4-byte big-endian length + payload, port 47821; dual-stack IPv4+IPv6 host listeners, bracketed IPv6 direct addresses, `EndpointParser::localIPv6Addresses`/`formatDirectEndpoints`, and `TcpTransport::connectToHost`/`connectToAddresses` racing resolved IPv6/IPv4 candidates with a 250 ms happy-eyeballs stagger and cancelling losers), relay WebSockets (`/ws/host`, `/ws/control`, port 47800), reliable UDP (`DRU1`) for direct P2P with relay fallback before the SRP handshake (P2P UDP/reflection remains IPv4-only).
- Relay proxy: `ProxyRules` (`core/transport/proxy_rules.*`) accepts empty (direct) or an `http://`/`https://` proxy URL with optional port (bare `host[:port]` becomes `http://`), rejects credentials, paths (except `/`), queries, fragments, control characters, and values over 512 characters, and maps valid values to Qt's HTTP CONNECT proxy. `RelayClient` applies it to its `QWebSocket` (explicit `NoProxy` when blank) and rejects an invalid proxy with `invalid_request` before connecting. `AppSettings.proxyUrl` is normalized on load/save; **Settings → Hosting & network → HTTP proxy (optional)** validates and persists it; `HostOptions.proxyUrl` and `ControllerOptions.proxyUrl` pass it to host registration and controller relay connections, and saving while hosting restarts the host when it changes. Direct TCP, LAN discovery, P2P UDP, and the local relay bypass it.
- Handshake: SRP-6a (RFC 3526 group 14, SHA-256, identity `drishti`) with `supportedKdfs` negotiation: controllers advertise `pbkdf2-sha256-v1` + `sha256-v1`; attended codes use legacy `sha256-v1`; new unattended passwords store a `pbkdf2-sha256-v1` verifier (210,000 iterations, `pbkdf2-sha256-v1:<iterations>:<base64>` in `unattendedVerifier`) with bare-Base64 legacy fallback, and PBKDF2 hosts reject legacy controllers with `version_unsupported`. Then AES-256-GCM with directional HKDF keys and counter nonces. In the controller `hello`, `supportsAdpcmAudio` (default `false`) opts in to IMA ADPCM system audio; the host advertises `session_info.audioCodec = "adpcm"` only when audio capture starts and ADPCM was negotiated, otherwise it sends legacy PCM. Plaintext packets: `[kind:1][payload]` — 1 video, 2 control JSON, 3 clipboard text, 4 file chunk, 5 clipboard image, 6 audio PCM, 7 audio IMA ADPCM.
- Host service: dual-stack direct listener (IPv6 + IPv4 listeners on the same port when bound to a wildcard address, or a specific address when configured), LAN discovery (UDP 47825 listener excluding this device plus announcer when the direct listener is enabled; `HostStatus.lanDevices` refreshed on listener changes and a 3 s poll for expiry), relay loop with backoff (advertising P2P only when `enableP2P` is on), 5-minute OTP rotation, consent prompts (60 s, Deny default; attended approval gated by `allowAttended`), unattended connections when `unattendedVerifier` is valid (live-updated through `updateOptions` without restart), per-session runners with view-only enforcement, XTest (X11) or uinput (Wayland) input injection (view-only fallback when unavailable), clipboard polling (~700 ms) for text/images/copied files, per-session system-audio capture (opt-in `shareAudio` via `audioCaptureFactory`; `supportsAudio` advertised only when `tryStart` succeeds; sends packet kind 7 IMA ADPCM when the controller advertised support, PCM kind 6 otherwise), ~2 s display-layout polling that re-sends `session_info` with refreshed `displays` (clamping selection and resetting frame-skip/capture generation), host→controller file transfer (`HostService::sendFile`, `setFileSendPaused`, `cancelFileSend`; `HostSessionRunner` emits `hostFileSendProgress`/`hostFileSendFinished` and sends `host_file_cancel` on cancel, and the Sessions page drives a multi-file queue with progress, Pause/Resume send, Cancel send, Retry send, and Dismiss), and controller→host regular file offers: `HostSessionRunner` creates a `HostFileOfferPrompt` (60 s expiry, staged resume offset, controller name) and raises `HostService::fileOfferRequested` unless `HostOptions.autoAcceptFiles` or a per-session auto-accept grant is set; clipboard batches still bypass the prompt; no connected handler declines automatically; `accept(true)` grants auto-accept for the rest of the session.
- Controller service: connect (direct/relay), handshake, viewer events, input/clipboard/file/chat helpers (chat stays available in view-only), view-only local enforcement, outgoing file pause/resume/cancel (`setFileSendPaused`, `cancelFileSend`), host-file offers with Receive/Decline (60 s timeout) and progress/completion/cancel events, automatic clipboard file batches with per-group limits and echo suppression, and validated `audioReceived` PCM chunks when the host advertises audio (kind 7 decoded with IMA ADPCM only when `session_info.audioCodec` is `"adpcm"`; `ControllerOptions.enableAudioAdpcm` defaults true for legacy-compatibility tests). Initial and later `session_info` display lists are normalized (positive size, primary then x/y, re-indexed from 0, 1920×1080 fallback); later `session_info` updates only displays and emits `displaysChanged` without repeating `connected`/notice. The app passes `LinuxClipboard` to both host and controller, shows viewer notices for clipboard files/errors, and marks copied diagnostics as already seen. The Qt viewer forwards keyboard/mouse/wheel/text over the letterboxed screen surface, maps Qt keys to Windows VKs (`src/app/services/virtual_keys`), and releases all held inputs on focus loss, chat focus, or close. `ViewerWindow` owns the shared right-side pane (Chat and Files tabs via `FileTransferPanel`), the top-of-screen host offer banner, compact transfer progress, drag-and-drop/multi-select send queue, shared-file history, the live display selector (`updateDisplays` rebuilds choices on `displaysChanged` while preserving the selected display index), and viewer system-audio playback (`ViewerAudioController`: lazy start, Mute/Unmute at volume 80/0, one-time unavailable notice, stop on close/dispose).
- Session recording: `ViewerRecordingController` wraps `SessionRecorder` to write received JPEG frames to local `.drishtirec` files (video only, local-only, allowed in view-only). `ViewerWindow` adds a Record/Stop button and `REC mm:ss` chip, stopping on session close, viewer dispose, or size/frame limits. `SessionRecordingFile` validates magic/version, monotonic frames, footer count/duration, and no trailing data; `.part` files are renamed atomically on stop or removed when empty/failed. `RecordingPlayer` owns validated playback state, coalesced `QtConcurrent` frame decode, and background exports; `RecordingWindow` renders the letterboxed frame with seek/play controls plus **Export AVI**/**Export MOV**, resolution selector (`Original`, `1920 px`, `1280 px`, `720 px`), progress bar, status row, and **Cancel export**. `RecordingAviExporter` writes constant-rate Motion JPEG AVI (frames unchanged, `avih`/`strh` timing averaged from duration/frame count, `movi`/`idx1` index); `RecordingMovExporter` writes variable-frame-rate QuickTime MOV (MJPEG `jpeg` sample entry, `stts` from frame timestamp gaps) and optionally decodes/scales/re-encodes frames to an even capped longest side via Qt (`RecordingExportOptions::maxDimension`, JPEG quality 1–100, 16 MP decode cap). Both create parent folders, write `<output>.part`, reject output equal to the input recording, atomically replace the target only on success, and remove the partial on cancel/error; exports include video only. `RecordingsLibrary` lists valid files newest-first up to `recordingListLimit` (default 10, clamped 1–500) and deletes only confirmed `.drishtirec` files strictly inside the recordings folder; `MainWindow` wires the Recordings page, folder opening, status messages, and confirmation dialog.
- Wayland hosting: `MainWindow` waits for `PortalScreenCapture::started()` (after the desktop portal permission dialog and first PipeWire frame) before constructing/starting `HostService`; `failed()` resets the **Accept connections** toggle with the reason, and turning sharing off stops the capture and closes the portal session. `UinputInputSink` is initialized only for control; if `/dev/uinput` is unavailable the host logs the diagnostic and sets `HostOptions.forceViewOnly`. The portal ScreenCast handshake (cursor-mode query, predicted/returned request paths, CreateSession/SelectSources/Start/OpenPipeWireRemote) and helper paths live in `portal_screen_capture.*`/`portal_screencast_helpers.*`; PipeWire symbols are resolved from `libpipewire-0.3.so.0` at runtime using headers found optionally via pkg-config (`DRISHTI_PIPEWIRE_FOUND` → `DRISHTI_HAVE_PIPEWIRE`).
- Maintenance and diagnostics: `MainWindow` creates `LocalRelayManager` and `UpdateService` (with a production `QtUpdateTransport`). `AppLog`/`RotatingLogWriter` write sanitized single-line UTC logs under `~/.local/state/drishti-remote/logs` (512 KiB × 5) and export a combined text report; `main.cpp` initializes them, logs startup/exit plus `LinuxPlatform::diagnosticLines()`, and shuts them down. Settings **Hosting & network** wires allow attended sessions, relay registration, direct TCP listener and port (1024–65535), LAN discovery, direct P2P (both host and controller), **Auto-accept files from controllers** (`autoAcceptFiles`, off by default, propagated via `HostOptions.autoAcceptFiles`), and the optional **HTTP proxy** URL (validated by `ProxyRules`, saved as `proxyUrl`); saving updates active hosting. The **Unattended** page shows the on/off state (also summarized on This PC), validates matching passwords of at least 8 characters, stores only the PBKDF2-SHA256 SRP verifier, supports disabling access, and applies changes to active hosting; no password is logged. Settings also adds **Start at login** (via `XdgAutostart`, reporting write failures without losing saved settings), **Updates** (auto-check off by default, Daily/Weekly/Monthly/Custom days, pre-releases, auto-download, Check now, Download update, Restart and install, Skip this version), **Local relay server** (Start/Pause/Resume/Stop, Open relay logs), and **Diagnostics & logs** (Export logs, Open logs folder). About shows the environment diagnostics.
- Updater: `UpdateManifest` strictly parses semantic versions and filters public GitHub Releases (drafts ignored, pre-release opt-in, HTTPS allow-listed `github.com`/GitHub content hosts, requires both `DrishtiRemote-linux-x64.tar.gz` and `.sha256`). `QtUpdateTransport` enforces the allow-list (API path only for the releases endpoint), manual validated redirects, metadata/download size caps, and HTTPS. `UpdateService` checks, fetches the checksum, streams to `updates/<version>/DrishtiRemote-linux-x64.tar.gz.part`, verifies SHA-256, extracts via bounded `UpdateArchive` (rejects traversal, absolute/backslash/`.`/`..` segments, links/devices, corrupt/truncated archives, and entry/size caps), validates a root with executable `bin/DrishtiRemote`, writes `ready.txt`, and prunes old staging. **Restart and install** verifies the app folder is writable and launches detached `/bin/sh apply-update.sh <pid> <payload> <appDir> <log>`; the helper waits for the app to exit, retries `cp -a`, logs, and restarts. AppImage builds are detected via `APPIMAGE` or runtime mount paths; Settings labels the action **Open release page**, and `restartAndInstall` refuses in-app installation with a clear manual-update message because the AppImage mount is read-only. Startup prunes stale staging, preserving the newest ready version. `LocalRelayManager` resolves the bundled `relay/DrishtiRelay` or dev build, sets `DRISHTI_CONTROL_TOKEN` to a random 64-hex token, redirects stdout/stderr to state logs, writes/removes `relay.pid`, and sends loopback-only control requests via `RelayControlClient` (`http://127.0.0.1:<port>/internal/control`, rejecting non-loopback URLs, redirects, and bad tokens); the app stops the relay on exit.
- Packaging and desktop integration: `scripts/package.sh <version>` builds a Release with `DRISHTI_VERSION` stamped into the app, relay health/landing page, and desktop entry. `scripts/bundle-runtime.sh` copies Qt plugins, Qt/OpenSSL and related shared libraries from `ldd` into `lib/`, writes `bin/qt.conf`, and sets `$ORIGIN` RPATHs with `patchelf`; both the app tarball and standalone relay tarball are self-contained. `scripts/build-appimage.sh` builds `DrishtiRemote-linux-x64.AppImage` from the same bundle using pinned appimagetool 1.9.1. `deploy/drishti-remote.desktop` and `assets/branding/` icons are installed per-user by `scripts/install-desktop-entry.sh` (or bundled for AppImage integration). `DrishtiRemote` sets desktop file name `drishti-remote`; desktop Exec paths are quoted and `%` escaped.

### C++/Qt implementation model (differs from upstream's async/await)

- Networking runs on Qt's event loop (async, non-blocking). Each session is a QObject state machine driven by readyRead/socket signals. Session teardown waits briefly for an in-flight capture worker to finish.
- The viewer decodes JPEG off the GUI thread with Qt Concurrent, keeping at most one pending frame. Host capture and JPEG encoding run on a per-session worker via `QThreadPool` with at most one capture in flight; session shutdown joins the worker before releasing the capture object.
- The current widgets use the controller service directly; separate view models are planned.
- All protocol structs use explicit little-endian encode/decode helpers (no reliance on host byte order).

### Linux-specific design

| Concern | Design |
|---|---|
| Session detection | `LinuxSession` reads `XDG_SESSION_TYPE` / `WAYLAND_DISPLAY` / `DISPLAY` → `X11`, `Wayland`, or `Headless`. Platform factories pick backends per capability and log the chosen combination at startup. |
| Screen capture (X11) | `X11ScreenCapture`: XRandR monitor enumeration (Xinerama/root fallback), `XGetImage` per monitor, BGRA→RGBA conversion, cursor composited from `XFixesGetCursorImage`, `QImage::scaled` (smooth) resize, JPEG encode, frame hash to skip unchanged frames. |
| Screen capture (Wayland) | `PortalScreenCapture`: xdg-desktop-portal ScreenCast handshake over QtDBus (cursor-mode query, CreateSession → SelectSources (`types=MONITOR`, `multiple=false`) → Start → OpenPipeWireRemote fd), PipeWire stream via runtime-resolved `libpipewire-0.3` on the portal's remote fd, raw BGRx/BGRA/RGBx/RGBA frames copied on a `pw_thread_loop` and converted into the same resize/JPEG/hash path. `started()` fires after the first frame; `failed()` carries clear reasons for missing portal/bus/PipeWire, cancelled permission, timeouts, or stream errors. `isSupported()`/`portalScreenCastPrerequisiteIssue()` disable hosting with a diagnostic when prerequisites are missing. `displays()` reflects the current portal stream size/position. |
| Display layout refresh | `HostSessionRunner` polls `IScreenCapture::displays()` about every 2 s; a change updates/relayouts the list, clamps selection, resets frame-skip/generation, and re-sends `session_info`. Controllers normalize lists and emit `displaysChanged`; `ViewerWindow::updateDisplays` rebuilds the combo without signaling and preserves the selected index when still valid. |
| Input (X11) | `X11InputSink`: XTest. Win-VK (wire format) → keysym → keycode mapping; `extended` flag selects numpad variants; Unicode text via per-character keysym with scratch-keycode remapping for unmapped characters (xdotool-style). |
| Input (Wayland) | `UinputInputSink`: `/dev/uinput` virtual keyboard + absolute pointer (0..65535 ABS axes, buttons, wheel, `INPUT_PROP_POINTER`). Needs write access (`input` group or `deploy/udev/99-drishti-uinput.rules`); missing/unwritable `/dev/uinput` gives a readable diagnostic and view-only fallback. VK→evdev mapping and US-layout text strokes live in `evdev_key_map.*`; `text()` preserves/respects held Shift; non-ASCII/unmapped text is skipped because evdev follows the host compositor's active layout. Pointer maps through Qt screen layout geometry. |
| Clipboard | `LinuxClipboard` wraps `QClipboard` (Wayland-native and X11-bridged): text via `QString`, images via PNG round-trip, copied files via `text/uri-list` URLs. |
| Audio | `LinuxAudioCapture`: default sink **monitor** capture via libpulse (`pa_simple`) → 48 kHz/16-bit/stereo 3840-byte (20 ms) chunks with synchronous start/lastError handshake; `LinuxAudioPlayback`: queued libpulse playback thread with ~500 ms bounded buffer and software volume 0–100. Settings → Share system audio is off by default; capture starts per session and `supportsAudio` is true only when capture starts. Controller hello advertises `supportsAdpcmAudio`; the host encodes sessions to IMA ADPCM (packet kind 7, `audioCodec = "adpcm"`) only when negotiated, otherwise sends PCM kind 6, and the controller decodes ADPCM to PCM before playback. Viewer uses `ViewerAudioController` (Mute/Unmute, one-time unavailable notice). Missing audio server → capture/playback unavailable, session continues (same as upstream). |
| Startup | `XdgAutostart` writes/removes `~/.config/autostart/drishti-remote.desktop` with an absolute, desktop-entry-quoted `Exec=` path (literal `%` doubled, control characters rejected) and returns failure on write errors so Settings can report them. |
| Paths | `LinuxPaths` (XDG Base Directory): config `~/.config/drishti-remote`, logs `~/.local/state/drishti-remote/logs`, updates `~/.local/share/drishti-remote/updates`, downloads `~/Downloads/DrishtiRemote`, recordings `~/Videos/DrishtiRemote/Recordings` (XDG user dirs when available). |
| Updater | GitHub Releases for `NaveenKumarYeluri/drishti-remote-linux`, asset `DrishtiRemote-linux-x64.tar.gz` + `.sha256` (HTTPS allow-listed hosts, size capped, SHA-256 verified), safe bounded in-process tar.gz extraction (rejects links/devices, absolute/traversal paths), staged under `~/.local/share/drishti-remote/updates/<version>` with `ready.txt` and `apply-update.sh` (waits for PID, retries `cp -a`, logs, restarts); install only after explicit **Restart and install**. AppImage builds detect the runtime and open the release page for manual replacement instead of installing into the read-only mount. |
| Packaging | Self-contained `DrishtiRemote-linux-x64.tar.gz` (`bin/DrishtiRemote`, `relay/DrishtiRelay`, `lib/`, `plugins/`, `bin/qt.conf`, desktop entry, icons, install script), `DrishtiRemote-linux-x64.AppImage` with `AppRun`, and self-contained `DrishtiRelay-linux-x64.tar.gz` (`DrishtiRelay`, `lib/`, systemd unit, docs), each with `.sha256`. Qt/OpenSSL libraries are bundled; glibc, graphics/X11/Wayland client, PulseAudio/PipeWire, and other base host libraries come from the system. |
| Local relay | Bundled `relay/DrishtiRelay` binary (release tarball) or dev build output (`../server/DrishtiRelay`). `LocalRelayManager` launches/pauses/resumes/stops it with a per-process random loopback control token (`DRISHTI_CONTROL_TOKEN`, `/internal/control`), logs to state `relay.log`/`relay.err.log`, manages `relay.pid`, and stops the relay on app exit. |
| Diagnostics & logs | `LinuxPlatform::diagnostics()` reports session/capture/input/clipboard/audio capabilities (About → Environment and startup log). `AppLog`/`RotatingLogWriter` keep sanitized operational logs in `~/.local/state/drishti-remote/logs` (5 × 512 KiB) with export; secrets and user content are never logged. |
| Window attention | `WindowAttention`: restore + `activateWindow()` + X11 urgency hint when available. No Windows taskbar flashing on Linux. |
| Capture exclusion | Not available on Linux (no portable equivalent of `WDA_EXCLUDEFROMCAPTURE`); documented limitation — same-PC loopback testing should use the localhost relay or a second PC. |
| Icons | No Segoe MDL2 font on Linux: theme uses QtSvg-rendered vector icon resources; brand PNG/SVG for window/desktop icons. |
| Fonts | Default system sans; UI avoids Windows-only font families. |

### Deliberate deviations from upstream wire defaults

- Host display-name default and LAN discovery defaults are platform-neutral (`Drishti PC`, platform `linux`) instead of `Windows PC`/`windows`; the platform string is informational only.
- Settings live at `~/.config/drishti-remote/settings.json` (XDG) instead of `%APPDATA%\DrishtiRemote`, but the JSON schema (camelCase keys) matches upstream so documentation stays aligned.
- Everything else stays wire-identical to the Windows edition.

## 7. Build / test commands (resource-capped)

```bash
scripts/build.sh              # configure + build (capped, Debug)
scripts/build.sh test         # build + ctest (QtTest)
scripts/build.sh run-app      # run the desktop app (dev build)
scripts/build.sh run-server   # run the relay server (dev build)

# Directly, when needed:
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

- App data: `~/.config/drishti-remote/settings.json`.
- Relay dev run: `./build/src/server/DrishtiRelay` → `http://127.0.0.1:47800`, `curl /healthz` to verify.
- Local relay logs/PID (background helper): `~/.local/state/drishti-remote/relay.log`, `relay.err.log`, `relay.pid`.

## 8. CI/CD

- The relay container builds with `DRISHTI_BUILD_APP=OFF` and `DRISHTI_BUILD_TESTS=OFF`, so it does not require desktop or QtTest build dependencies.

- ZLIB (`find_package(ZLIB)`) is required when building the app or tests for in-process update archive extraction; it is gated off for relay-only builds (`DRISHTI_BUILD_APP=OFF`, `DRISHTI_BUILD_TESTS=OFF`).
- `.github/workflows/ci.yml`: Ubuntu Debug build and CTest, Alpine relay image build with HTTP `/healthz` smoke test, plus a `package-smoke` job that runs `scripts/package.sh` and `scripts/smoke-package.sh` (bundled libs, desktop entry, version stamping, AppImage/tarball startup, relay health/landing).
- `.github/workflows/release.yml`: tag-triggered Release build, smoke test, and GitHub Release upload of the self-contained app tarball, AppImage, and relay tarball with `.sha256` files; tags containing `-` are marked as prereleases. `v0.1.0-rc.1` has been published and its downloaded assets re-verified with `scripts/smoke-package.sh`.
- See [docs/BUILD_AND_CI.md](docs/BUILD_AND_CI.md) for details and the release checklist.

## 9. Status checklist

### Phase 0 — Skeleton
- [x] Create repo, git identity, license/attribution, gitignore/attributes, CMake root
- [x] Docs first: README, AGENTS.md, docs/* (see below)
- [x] Build skeleton: core/platform/server/app/tests targets compile

### Phase 1 — Core (crypto, protocol, transports, services)
- [x] SRP-6a (OpenSSL BIGNUM), SecureChannel (AES-256-GCM + HKDF), OneTimeCode
- [x] Packet codecs (kinds 1–7), ControlMessage JSON, Chat/Audio/Clipboard/FileTransfer rules, IMA ADPCM audio codec (with deterministic upstream vector and negotiation tests)
- [x] TcpTransport framing, RelayClient + RelaySessionTransport, UdpTransport (DRU1), P2PNegotiator
- [x] Optional HTTP/HTTPS proxy for relay WebSockets (`ProxyRules`, `RelayClient` HTTP CONNECT, settings/options propagation, proxy-rule and loopback CONNECT-proxy tests)
- [x] IPv6 direct connectivity: bracketed IPv6 addresses/hints, IPv6 unique-local/global discovery, dual-stack host listener, and happy-eyeballs TCP address racing
- [x] SessionHandshake host/controller state machines, view-only negotiation
- [x] HostService, HostSessionRunner, ControllerService (loopback-integration tested)
- [x] AppSettings/SettingsStore (XDG), LanDiscovery, EndpointParser, AudioPcmConverter

### Phase 2 — Server
- [x] RelayHub + WebSocket endpoints + healthz/info/landing/favicon
- [x] Pause mode + loopback control endpoint + UDP reflector (DRR1/DRA1)

### Phase 3 — Linux platform layer
- [x] LinuxPaths, LinuxSession, XdgAutostart helpers
- [x] Initial X11 capture, XTest input, Qt clipboard, and PulseAudio implementations
- [x] Bound X11 frame capture and wire attended X11 hosting (control with view-only fallback) into the app
- [x] Move host screen capture and JPEG encoding off the GUI thread
- [x] Wire XTest mouse/keyboard/text injection and release-all-keys cleanup into hosting
- [x] System-audio capture (monitor source, start/lastError handshake, 20 ms chunks) and playback queue, wired into host sessions and the viewer, with negotiated IMA ADPCM compression and PCM fallback
- [ ] Complete keyboard mapping refinements (layout-specific remapping)
- [x] Wayland portal capture (xdg-desktop-portal ScreenCast + runtime PipeWire) and uinput input with view-only fallback
- [ ] Verify Wayland portal/uinput hosting interactively across compositors (and refine layout-aware uinput text input)

### Phase 4 — App (Qt Widgets)
- [x] Windows-style MainWindow with seven scrollable pages (including Recordings and Unattended), branded sidebar, vector glyphs, and Dark/Light/System palettes
- [x] Direct and relay controller with remote mouse/keyboard control, per-session view-only toggle, live JPEG viewer, fullscreen and disconnect
- [x] Opt-in host sharing controls, rotating code, route status and timed host consent dialog
- [x] Viewer display selection with live display-layout refresh, streaming presets, ping quality and copyable diagnostics
- [x] Encrypted in-session chat in the viewer side panel and host chat window
- [x] Address book (search, groups, favorites, per-device relay override) and clearable session history
- [x] Clipboard sync wiring for text, images, and copied files in both directions, with viewer notices and diagnostics-copy suppression
- [x] Viewer file transfer UI: Send file (multi-select/drag-and-drop), host offer banner with Receive/Decline and session auto-accept, compact and side-panel progress, Pause/Resume/Cancel/Retry/Dismiss, shared-file history, and viewer notices
- [x] Host incoming file offers: Receive/Decline dialog with 60 s countdown, per-session auto-accept checkbox, Settings auto-accept toggle, clipboard batch bypass, and prompt lifecycle tests
- [x] Host file sending UI: Sessions page **Send file** per active control viewer, multi-file queue, progress, Pause/Resume send, Cancel send, Retry send, and Dismiss, backed by `HostService::sendFile`/`setFileSendPaused`/`cancelFileSend`, separate host-send progress signal, and pause/cancel/retry loopback test
- [x] Viewer system-audio playback with Mute/Unmute, one-time unavailable notice, and Host Settings **Share system audio** control
- [x] Session recording UI (viewer Record/Stop + REC chip, Recordings page with list limit/delete/open folder, built-in playback window, AVI/MOV export with MOV resolution re-encode, progress/cancel, and atomic `.part` output)
- [x] Diagnostics, local relay controls, autostart and updater UI
- [x] Hosting & network settings toggles (attended sessions, relay, direct listener/port, LAN discovery, P2P) and This PC Nearby devices with direct-address prefilling
- [x] Unattended access page (status, set/change password, disable, live host updates) and This PC unattended status summary

### Phase 5 — Packaging, CI, docs, release
- [x] Capped build helper, relay helper, tarball script, systemd and udev files
- [x] Public GitHub repository, Ubuntu CI, relay container and `/healthz` smoke test
- [x] Bundled libraries, AppImage, complete desktop integration, version stamping
- [x] Publish pre-release `v0.1.0-rc.1` and verify downloaded release assets with `scripts/smoke-package.sh`
- [ ] Verify published assets interactively on clean Linux machines
- [ ] Interactive Linux-to-Linux and Linux-to-Windows verification

### Phase 6 — later
- [ ] Flatpak packaging, distro packages
- [ ] Wayland RemoteDesktop (libei) input, portal pointer/keyboard without uinput
- [ ] IPv6 P2P/relay transport support, NAT traversal refinements, mid-session P2P fallback
- [ ] Hardware video encoding, additional/bidirectional audio codecs
- [ ] SPAKE2/Noise upgrade, external security audit

## 10. Coding and testing rules

- C++20; Qt idioms: signals/slots over callbacks, `QString` for text, `QJsonDocument` for control JSON, explicit little-endian codecs for the wire. Header/impl split; `PIMPL` only where helpful.
- Formatting: `.clang-format` (LLVM-derived, 4-space indent, 120 cols) — run `clang-format` on touched files when available.
- Memory: no raw `new` outside Qt parented objects; `std::unique_ptr`/`std::shared_ptr`/`QPointer` as appropriate. Avoid blocking the GUI thread — use signals and `QThreadPool`.
- Security: never log passwords, one-time codes, SRP material, clipboard contents, chat contents, screen contents, or file bytes. All wire parsing must be bounded (limits in `docs/PROTOCOL.md`); reject instead of truncate where upstream rejects.
- Tests: QtTest, headless (`QT_QPA_PLATFORM=offscreen` when a QApplication is needed). Suite areas mirror section 5. Hardware-gated tests skip unless `DRISHTI_LINUX_E2E=1`.
- Sample/test names use Indian names (Aarav, Meera, Kabir, Ananya, Rohan, Lakshmi, Chitra, Dhruv, …); device names like `Meera-PC`, `Aarav-Laptop`.
- Protocol changes must update `docs/PROTOCOL.md` and stay wire-compatible with the Windows edition or bump the protocol version (never without owner approval).
- UI: pages inside scroll areas, DynamicResource-equivalent QSS variables only (no hard-coded dark-only colors), vector icons via QtSvg resources.

## 11. Notes for the next AI

- Read section 6 + `docs/PROTOCOL.md` before touching the wire; read `docs/LINUX_PLATFORM.md` before touching `src/platform`.
- The Avalonia-era upstream code (.NET) is the behavioral reference for protocol details — the clone at `/tmp/opencode/drishti-remote-ref` (or fetch it fresh) mirrors the Windows implementation; when in doubt about a wire detail, check it there and mirror the behavior exactly.
- The app can be smoke-run locally on this Wayland/XWayland machine; rely on headless logic/view-model tests for UI behavior.
- Wayland portal capture and uinput input are best-effort: always code the "not available" path first, log the reason, and keep the session usable without the capability (matching upstream's behavior for missing audio). Portal D-Bus requests use async calls and predicted/returned object paths; PipeWire is loaded with `QLibrary` and is never linked. Headless tests must not require a real portal, PipeWire daemon, or `/dev/uinput`; helper mapping/path/prerequisite logic is unit tested. Local `/dev/uinput` is not writable and portal prompts need desktop interaction, so live Wayland hosting remains interactively unverified.
- Update this file (status, decisions, commands) in the same commit as the change it describes.
- Do not run heavy packaging/AppImage/Docker builds locally; let CI do them.
