# Architecture

Drishti Remote — Linux edition is split into a reusable C++20 protocol core, Linux platform backends, a relay server, and a Qt Widgets app. The current app provides a controller with remote mouse/keyboard control and opt-in view-only sessions, plus attended X11 hosting with XTest control (and automatic view-only fallback when input injection is unavailable). The project targets the Windows edition's protocol v1. Sections below also describe the planned full desktop app; see [ROADMAP.md](ROADMAP.md) for implementation status.

## Targets

| Target | Type | Responsibility |
|---|---|---|
| `drishti_core` (`src/core`) | static library | Protocol, cryptography, transports (TCP, relay WebSocket, reliable UDP), P2P hole-punch negotiation, relay client, LAN discovery, handshake, host/controller session services, clipboard rules/sync logic, resumable bidirectional file transfer, encrypted in-session chat, host-to-controller audio rules/PCM conversion, view-only enforcement, settings/history/address-book helpers, connection quality |
| `drishti_platform` (`src/platform`) | static library | Linux-specific capture (X11 + Wayland portal), input injection (XTest + uinput), clipboard (Qt), audio capture/playback (libpulse), XDG paths and autostart, session detection |
| `DrishtiRelay` (`src/server`) | executable | Qt console relay/rendezvous server: WebSockets, optional UDP endpoint reflection + P2P signaling, health/info endpoints, landing page, pause mode and loopback lifecycle control |
| `DrishtiRemote` (`src/app`) | executable | Qt Widgets UI: pages, consent dialog, viewer, host chat, recording player, updater, local relay controls, rotating logs |
| `DrishtiTests` (`tests`) | executable | QtTest suites: SRP/channel/codecs, reliable UDP transport and P2P negotiation, relay server, LAN discovery, file transfer/clipboard/chat/audio rules, host/controller integration with fake platform services, settings, Linux platform logic, app view-model logic |

`core` depends only on Qt Core/Network/Gui and OpenSSL. `platform` and `server` depend on `core`. `app` depends on `core` and `platform`.

## Runtime view

```
┌──────────────────────────── Host PC ────────────────────────────┐        ┌──────────────────── Controller PC ──────────────────┐
│  Qt Widgets (MainWindow, ConsentDialog, ViewerWindow)           │        │  Qt Widgets (MainWindow, ViewerWindow, Chat)         │
│      │ signals / slots                                        │        │      │ signals / slots                              │
│  MainWindowViewModel ──► HostService                            │        │  ConnectViewModel ──► ControllerService              │
│                             │                                   │        │          │                                         │
│              ┌──────────────┼────────────────┐                  │        │          │ direct TCP / relay WS / P2P UDP      │
│          direct TCP     relay loop        LAN discovery         │        │          │                                         │
│          listener       (RelayClient)     (UDP announce/listen)│        │          │                                         │
│              │              │                  │                │        │          │                                         │
│         TcpTransport     RelaySessionTransport (WebSocket)      │        │          │                                         │
│              └──────────────┴──────────────────┴──► SessionHandshake (SRP-6a) ──► SecureChannel (AES-256-GCM)           │
└─────────────────────────────────────────────────────────────────┘        └──────────────────────────────────────────────────────┘
                                    │  direct: TCP 47821
                                    │  relay: WebSocket /ws/host + /ws/control on port 47800
                                    ▼
                       ┌──────────────────────────────────────┐
                       │  DrishtiRelay (RelayHub)             │
                       │  registers host IDs, pairs callers,  │
                       │  forwards text + binary frames       │
                       │  cannot decrypt session traffic      │
                       └──────────────────────────────────────┘
```

## Host lifecycle

1. `main.cpp` initializes `AppLog` (`~/.local/state/drishti-remote/logs`), logs startup/exit, and installs a Qt message handler; then `App` loads `SettingsStore` (`~/.config/drishti-remote/settings.json`), creates the Linux capture/input/clipboard services and audio capture factory, `HostService`, `MainWindowViewModel`, and `MainWindow`.
2. When the window opens, `MainWindowViewModel::start()` saves settings, applies the theme, builds `HostOptions` from settings, and calls `HostService::start()`.
3. `HostService` runs:
   - a **direct TCP listener** on `directPort` (default `47821`, all interfaces),
   - a **LAN discovery announcer/listener** on UDP `47825` (if enabled),
   - a **relay loop** (`RelayClient` → `ws://…/ws/host`, advertising `supportsP2P` when `enableP2P` is on) with exponential backoff while enabled.
4. A 5-minute QTimer rotates the attended one-time code and raises `stateChanged`. The code also rotates after each successful attended session.
5. Each accepted direct connection or relay `incoming` offer starts a host session object:
   - For a relay session where the server signalled `p2p: true` + `udpPort` and `HostOptions.enableP2P` is true, `HostService::handleIncoming` runs `P2PNegotiator::tryUpgrade(...)` before SRP while holding the handshake gate. On success the relay session is closed and the `UdpTransport` replaces it; on failure the negotiator returns the relay transport (or a `ReplayTransport` wrapping any early application frame it consumed), so the handshake continues cleanly over the relay.
   - `HostService` creates a `ConsentPrompt` for attended requests (with `viewOnly` copied from the controller's `hello` and `transportKind` reflecting the upgraded transport) and emits `consentRequested`; the UI restores/foregrounds the main window and shows a queued modal `ConsentDialog` with a 60-second countdown. The dialog title, subtitle, and explanation state when the request is view only; the transport line says "Direct P2P (hole-punched)" for `DirectUdp`. The prompt's decision completes on Allow/Deny, dialog close (Deny), timeout (Deny), or host stop.
   - `SessionHandshake::acceptAsHost(...)` runs SRP, verifies the controller proof, waits for approval (recording `viewOnly` on the handshake result for both attended and unattended paths), then sends encrypted `accepted { viewOnly }`.
   - `HostService` creates `ActiveHostSession` (exposing `viewOnly` and `canOfferFiles = !viewOnly`) and `HostSessionRunner` with the view-only flag. When `HostOptions.shareAudio` is enabled it creates an `AudioCapture` per session via the injected factory and passes it to the runner. The runner starts audio capture (if any), waits for encrypted `hello`, sends `session_info` advertising `viewOnly`, `supportsClipboard = false`/`supportsFileTransfer = false` for view-only, and `supportsAudio` when capture started, and only then starts the video pump and command loop.
   - The session records history on exit (`completed`, `rejected`, `approval_timeout`, `auth_failed`, `connection_lost`, …) via `historyRecorded`.

Host status (`HostStatus`) exposes relay state/message, direct listener state/error, LAN state, active sessions, discovered LAN devices, device ID, and current code for the Home page.

## Controller lifecycle

1. `ConnectViewModel` validates input, builds a `ControllerConnectRequest` (mode, target, auth mode, secret, controller name, view-only flag, relay URL, direct port) and creates a `ControllerService`. For relay targets, the relay URL uses the saved device's per-device relay server override when one is set, otherwise the app's default relay URL; `relayRouteHint` displays the override on the Connect page.
2. `ControllerService::connect`:
   - **Direct:** parses `host[:port]` with `EndpointParser`, opens `TcpTransport::connect(host, port)`, then runs `SessionHandshake::connectAsController(..., viewOnly)`.
   - **Relay:** opens a controller WebSocket to `/ws/control`, sends `connect { targetId, requestId, controllerName, supportsP2P? }`, waits for `session_created` (or `connect_failed` with a code such as `offline`, `host_busy`, `rate_limited`), then wraps the WebSocket in a `RelaySessionTransport` whose text frames ride inside base64 `relay` JSON messages and binary frames are prefixed with the 16-byte session GUID. When the session created message advertises `p2p: true` + `udpPort` and `request.enableP2P` is true, `ControllerService` runs `P2PNegotiator::tryUpgrade(...)` before the SRP handshake; on success it disposes the relay session and uses the returned `UdpTransport`, otherwise it uses the returned relay/`ReplayTransport` and continues over the relay.
   - Failed or canceled connection attempts dispose the local transport so a rejected or timed-out P2P UDP socket is released.
   - After `accepted`, sends encrypted `hello`, then waits for `session_info` while buffering any video frames that arrive early.
   - Computes `viewOnly = request.viewOnly || handshake.viewOnly || sessionInfo.viewOnly` and exposes `isViewOnly` for local enforcement. It also records `supportsAudio = sessionInfo.supportsAudio`, so legacy hosts never trigger audio playback.
3. On success, `MainWindowViewModel` creates a `ViewerViewModel`, opens a non-modal `ViewerWindow`, saves/moves the target to the front of `savedDevices` (preserving any custom name, group, favorite flag, and relay URL override; storing the override when it differs from the app relay URL), and returns. On failure the controller is disposed and the error message is shown inline.
4. `ViewerWindow` decodes JPEG frames on a worker, displays stats, runs ping and clipboard timers, forwards input, and owns the shared right-side pane (Chat and Files tabs backed by `FileTransferPanel`). Clipboard polling (`ClipboardRules::read`) synchronizes text (`clipboard_set`), PNG images (packet kind 5), and copied files (a sequential batch of resumable transfers sharing one `clipboardGroup`); content signatures suppress echoes. Host clipboard copied-file batches arrive via `ControllerService::clipboardFilesReceived` and are saved automatically under the receive folder before the viewer sets the local clipboard and shows a notice. For view-only sessions it suppresses input, clipboard polling/images/files, host-file offers, and file sending. The **Send file** toolbar button (and drag-and-drop onto the screen) queues one or more files through `ControllerService::sendFile`, showing compact and side-panel progress, Pause/Resume/Cancel/Retry controls, final notices, and shared-file history. Host offers appear in a banner with Receive/Decline and an optional session auto-accept; `ControllerService::hostFileProgress`/`hostFileReceiveFinished` drive the incoming progress row and history. When the host advertises audio, `ControllerService` emits `audioReceived` only for valid chunks, and the viewer's `ViewerAudioController` lazily starts `LinuxAudioPlayback` on the first chunk, handles the **Mute/Unmute** toolbar button by switching between volume 0 and 80, shows `Audio playback is unavailable on this PC.` once if playback cannot start, and stops playback when the session closes or the viewer is disposed. `transportLabel` shows "Direct P2P connection" when `info.transportKind == DirectUdp`; outgoing history records mode `p2p`. Outgoing history is recorded once when the session ends or the viewer closes.

## Direct P2P (UDP hole punching)

- `UdpTransport` (`transport/UdpTransport`): `Transport` with `kind = DirectUdp` over a single IPv4 UDP socket (`QUdpSocket`/`QAbstractSocket`), testable with an injectable datagram socket. Datagram layout: 16-byte header (`DRU1` magic, type, flags, reserved, 64-bit session token BE) + data fragment header (seq u32, messageId u32, fragmentIndex u16, fragmentCount u16) + up to 1172 bytes payload (≤ 1200-byte datagrams; frames up to 16 MiB). Receiver reassembles by messageId/fragment index, drops duplicate seq/fragments, delivers messages strictly in order, caps assemblies at 64 messages ahead / 32 MiB, and acknowledges every data packet with a cumulative `ackSeq` + 128-bit SACK bitmap. Sender keeps up to 128 in-flight fragments, retransmits with 180 ms initial RTO doubling to 1 s, and sends keepalives every 5 s; 30 s without a valid packet from the peer endpoint ends the transport (`connection_lost`). Graceful `close()` sends a `bye` packet.
- `UdpReflection` (`protocol/UdpReflection`): `DRR1` + 16-byte nonce request (20 bytes) → `DRA1` + nonce + observed IPv4 (4 bytes) + port (2 bytes BE) response (26 bytes); validates sizes/nonces and normalizes IPv4-mapped IPv6 addresses.
- `P2PNegotiator` (`transport/P2PNegotiator`): capability-gated handshake upgrade over the paired relay's text channel before SRP. Binds an ephemeral IPv4 UDP socket, reflects on the relay server's advertised UDP port (up to 25% of timeout, clamped 80–800 ms), builds candidates (public endpoint first + local IPv4 addresses at the socket port, max 8), sends `drishti-p2p:{"type":"offer","version":1,"nonce":"<hex>","candidates":[...]}`, waits for the peer offer, derives the 64-bit token as SHA-256(`drishti/p2p/v1` + hostNonce + controllerNonce)[0..8], sends `DRP1` probe (`'P'`) / ack (`'A'`) packets every 70 ms, replies ack to probes, marks ready on ack, and sends `{"type":"commit"}`. Both ready+committed after a 35 ms abort grace → return `UdpTransport`; otherwise send/echo `{"type":"abort"}`, wait up to 600 ms for the peer abort, and return the original relay transport (or a `ReplayTransport` replaying any non-P2P frames the reader consumed during negotiation). Timeout is `HostOptions.p2pTimeout` / `ControllerConnectRequest.p2pTimeout` (default 3 s).
- Signaling: relay messages add `supportsP2P` (host register / controller connect), `p2p` + `udpPort` (registered/incoming/session_created), and `udpPort` in `/api/info`/`/healthz`. `RelayHub` advertises `p2p: true` only when the UDP reflector is bound, the host registered `supportsP2P`, and the controller sent `supportsP2P`.
- Server `RelayUdpReflector`: binds IPv4 UDP (port from `DRISHTI_UDP_PORT`, else the HTTP listen port, else 47800; bind failure logs and leaves relay-only mode), answers `DRR1` requests with the observed endpoint; stateless and best-effort.
- Configuration/UI: `AppSettings.enableP2P` / `HostOptions.enableP2P` default true (Settings toggle); `ControllerConnectRequest.enableP2P` default true and `p2pTimeout`; `TransportKind::DirectUdp` renders as "Direct P2P" in host active sessions, "Direct P2P (hole-punched)" in the consent dialog, "Direct P2P connection" in the viewer, "direct P2P" in logs, and history mode `p2p`. No mid-session fallback to relay; reconnect starts a new session.

## Session pump

- **Host video:** `ScreenCapture::capture` produces a JPEG for the selected display (cursor composited, optional resize, frame hash to skip unchanged frames). The runner targets `defaultMaxFps`, runs capture and JPEG encoding on a single-worker `QThreadPool` (at most one capture in flight), sends video packets, and responds to `set_stream` (quality 30–95, max FPS 5–30, scale 0.25–1.0) and `select_display`.
- **Host input:** `InputSink` maps normalized screen coordinates to the monitor rectangle and injects mouse buttons/wheel; maps the wire's Windows virtual-key code to the Linux key layer and sends Unicode text.
- **Clipboard:** `ClipboardRules` defines limits (PNG image ≤ 12 MiB; copied files ≤ 8 files, ≤ 16 MiB each, ≤ 32 MiB total), validates existing regular files, selects one clipboard type per snapshot (files → image → text), and derives SHA-256 content signatures (`t:`/`i:`/`f:`) for echo suppression. The host polls ~700 ms and pushes changes; it answers `clipboard_get` with the highest-precedence local type.
- **Chat:** both directions send encrypted `chat { chatText }` control messages. Messages are normalized (CRLF/CR → LF, control characters other than tab/newline stripped, outer whitespace trimmed) and capped at 2000 characters; blank/oversized/malformed messages are rejected or ignored. The viewer side panel and host chat window keep up to 200 messages and unread counts in memory only; `HostService::markChatRead` clears unread counts, and nothing is saved or logged. Chat remains available in view-only sessions because it does not control the remote PC.
- **Audio (host → controller, opt-in):** `AudioRules` defines 48 kHz, 16-bit stereo little-endian PCM, 20 ms chunks (`chunkBytes` = 3840), a 16 KiB maximum chunk, and volume bounds 0–100 (default 80). Each session runner with an `AudioCapture` starts it before `session_info`; chunks flow through a bounded 32-slot drop-oldest queue drained only after `infoSent` and are sent as packet kind 6.
- **Ping:** controllers send `ping { id }` every 2 seconds; the host replies `pong { id, hostTimeMs }` to display round-trip latency.
- **File transfer:** both directions use encrypted packet-kind-4 chunks (64 KiB), `resumeKey` = SHA-256 of the file, staged partials under `<receive folder>/.drishti-partials/<hash>.part`, `resumeOffset` in accept replies, and sanitized collision-free final names allocated on completion. Regular host→controller offers require Receive/Decline (60 s timeout); clipboard copied-file batches are auto-accepted within the stricter clipboard limits. Outgoing sends can be paused between chunks (`file_cancel` cancels the active transfer) and emit `fileSendProgress`/`fileSendFinished` for the viewer queue.
- **View-only sessions:** when negotiated, the host runner ignores mouse/button/wheel/key/text controls, clipboard get/set controls, binary clipboard text/image packets, clipboard-file batches, and file chunks; it skips clipboard polling, rejects `file_start` with `file_error`, and refuses `sendFile`. Video, `set_stream`, `select_display`, ping/pong, encrypted chat, and host-to-controller audio remain available. `ControllerService` independently blocks its typed input/clipboard/image/file helpers and rejects host file offers. The consent dialog labels view-only requests; the viewer shows a `VIEW ONLY` badge.
- **Shutdown:** `disconnect`, socket close, or a security error aborts the receive/send pumps, disposes the channel, removes the session, and emits UI events.

## Threading model

- Qt widgets and view models live on the GUI thread. `HostService`/`ControllerService` signals may fire from worker threads only through queued connections; the view models marshal with `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
- Host sessions each own async work for receive, video pump, clipboard polling, and (when audio sharing is active) an audio forwarder. A `UdpTransport` owns its own receive/reassembly and send/retransmit logic driven by Qt socket signals and QTimers.
- `SecureChannel` serializes encrypt and decrypt with separate mutexes; frames must be sent/received in the same order (counter-based nonce).
- `ViewerWindow` keeps only the newest pending frame and decodes on a worker, applying decoded images on the GUI thread.
- The relay loop reconnects with backoff after disconnects and never blocks the UI.

## Relay server

`RelayHub` tracks connected hosts by 9-digit device ID and controllers by socket. Controllers ask to connect to a host; the server creates a random session GUID, notifies the host with an `incoming` offer and the controller with `session_created`. From then on:

- Text `relay` messages are forwarded only between the two paired sockets.
- Binary frames are `[16-byte session GUID][ciphertext]`; the server routes by GUID and forwards bytes unchanged.
- Relay attempts from sockets not paired for that session GUID are rejected (`forbidden`).
- Limits: 8 sessions per host, 30 pending connects per minute per host, 16 MiB WebSocket messages, 2 MiB base64 text relay payloads.
- `RelayHub` exposes a paused mode: when paused, new host registrations fail with `register_failed: relay_paused` and new controller connect requests fail with `connect_failed: relay_paused`, while already paired sessions keep relaying. `/healthz` reports `paused`.
- Optional P2P support: `RelayUdpReflector` binds an IPv4 UDP socket and answers `DRR1` nonce requests with the observed endpoint (`DRA1`); a bind failure disables reflection and P2P while keeping the relay running.
- When launched by the desktop app, the server receives `DRISHTI_CONTROL_TOKEN` and maps a loopback-only `POST /internal/control` endpoint (`pause`, `resume`, `shutdown`), authorized by the matching `X-Drishti-Control-Token` header with constant-time comparison. Without the environment variable the endpoint is not mapped.
- The server keeps no database; restarting it drops registrations and active sessions (clients reconnect).

## Security boundaries

- The relay is untrusted for confidentiality/integrity: session keys come from SRP-6a between endpoints, and all post-handshake content is AES-256-GCM sealed.
- Pre-handshake text frames travel in plaintext and contain only public SRP values and a controller display name. They never contain the secret.
- Attended codes are 40-bit one-time values valid for at most 5 minutes (and single successful use). Unattended mode stores only `salt` + SRP verifier; the password is not persisted.
- Host approval is required by default and Deny is the default action and focus.
- View-only sessions are enforced on the host for the whole session and locally on the controller as a safeguard against older hosts.
- Direct TCP is unauthenticated at the network layer but the SRP handshake authenticates the session before any screen data leaves the host.

## Platform abstractions

`ScreenCapture`, `InputSink`, `ClipboardAccess`, `StartupManager`, `AudioCapture`, `AudioPlayback`, and `Transport` isolate OS-specific code. `HostService` and `ControllerService` depend only on the abstractions, which is why integration tests run them with in-memory fakes. `AudioPcmConverter` lives in `core/platform` because it is pure format conversion shared by future platform captures.

## App composition

- `MainWindow` ports the Windows edition's Avalonia layout into Qt Widgets: a branded sidebar, a session banner, and scrollable This PC, Connect, Sessions, Settings, and About pages. The QSS resource resolves the Windows theme's light and dark brush colors at runtime.
- Connect uses `ControllerService` for direct and relay connections with remote control by default and an opt-in **View only** toggle. The current session can be ended from the banner, Sessions page, or viewer. Successful connections are merged into the Address book through `AddressBook::recordConnection` (preserving custom names, groups, favorites, and per-device relay overrides); the Address book card supports search, group/favorite filters, inline editing, favoriting, removal, and reuse. Per-device relay overrides are shown as a hint under the device ID and used for the connection. Settings persists device names, the relay URL, the theme choice, and the opt-in **Share system audio** setting through `SettingsStore`; saving while hosting restarts hosting when host options such as audio sharing change.
- **This PC** starts `HostService` only after sharing is enabled and X11 is available. It uses `X11ScreenCapture` and, when `X11InputSink` can open XTest, passes the input sink so attended requests can control the PC; if XTest is unavailable it sets `HostOptions.forceViewOnly` and accepts view-only requests only. When the **Share system audio** setting is enabled, it passes a `LinuxAudioCapture` factory so each host session gets its own monitor capture. The consent dialog states whether the request is view-only or asks for keyboard and mouse control. Host capture and JPEG encoding run on a capture worker thread; `X11ScreenCapture` serializes Xlib access with a mutex, and `HostSessionRunner` calls `IInputSink::releaseAll()` when a control session closes.
- `ViewerWindow` decodes JPEG off the GUI thread. Its toolbar shows the host identity, transport and authentication, a `CONTROL` or `VIEW ONLY` chip, a display selector for multi-monitor hosts, four stream-quality presets (Balanced, High quality, Text & office, Low bandwidth), a ping quality/stats chip that copies a `SessionDiagnostics` report, an encrypted chat toggle with unread count (F9), a **Files** toggle, a **Mute/Unmute** button when the host advertises audio, fullscreen (F11), and disconnect. Chat opens a right-hand side panel hidden in fullscreen and uses `ChatPanel`, shared with `HostChatDialog`. `ControllerService` handles the encrypted `ping`/`pong` probe and exposes `authMode` and transport in `ControllerSessionInfo`. The screen surface forwards pointer moves, button press/release, accumulated wheel notches, keys, and Unicode text through `ControllerService` using `VirtualKeys` (Qt key → Windows VK, numpad and shifted punctuation aware); printable text without a Ctrl/Alt/Meta shortcut travels via `sendText`, shortcuts and navigation keys use `sendKey`. Held keys and buttons are released when focus leaves the surface, when the window deactivates, when chat is focused, and on close; Escape exits fullscreen rather than closing the dialog, and F9/F11 remain local.
- **Sessions** lists active host viewers with controller name, transport/auth labels, a `VIEW ONLY` or `CONTROL` chip, unread chat count, chat, and disconnect, plus a clearable session history. Host chat transcripts live in `HostSessionRunner::chatHistory()`; `HostService::markChatRead()` clears unread counts when the chat window is visible or activated. Outgoing sessions are recorded when the viewer or connection ends (classified by `SessionHistoryRules::outcomeForCloseReason`), incoming sessions when `HostService::sessionRemoved` fires, and `SessionHistoryRules::describe` formats peer, direction, mode, authentication, outcome, duration, and local time for the history rows. History and saved devices are stored in `settings.json` (up to 100 history entries and 50 saved devices).

## System audio

- `AudioRules` (`core/protocol`): 48 kHz, 16-bit signed little-endian stereo (`frameBytes` = 4), 20 ms `chunkBytes` = 3840, `maxChunkBytes` = 16 KiB, volume 0–100 with default 80; `isValidChunk` requires a non-empty, frame-aligned payload within the cap.
- `AudioPcmConverter` (`core/platform`): stateful conversion from float32 or signed 16/24/32-bit PCM at 1–16 channels and 1–384 kHz to 48 kHz stereo 16-bit with linear interpolation sample-rate conversion, mono duplication, non-finite/clamping handling, and trailing partial-frame discard.
- `LinuxAudioCapture` (`platform`): libpulse monitor capture of the default sink's `<sink>.monitor` source; a worker thread requests 48 kHz/16-bit/stereo frames in 20 ms (3840-byte) chunks, invokes the callback outside the capture lock, and reports start failure through `tryStart`/`lastError`. `AudioPcmConverter` remains available for backends that need format conversion.
- `LinuxAudioPlayback`: libpulse playback stream (48 kHz/16-bit/stereo) fed by a queued worker thread with a bounded ~500 ms buffer (drop-oldest on overflow), volume 0–100 applied in software, idempotent start/stop.
- `HostService` accepts an optional audio-capture factory; the factory is invoked per session only when `shareAudio` is true and the exception path falls back to no audio. `HostSessionRunner` takes ownership of the capture, advertises `supportsAudio` in `session_info` only when capture actually starts, drops capture chunks if the encoded queue is full (oldest chunk discarded to keep latency bounded), and stops/releases the capture when the session ends.
- `ViewerWindow` owns a `ViewerAudioController` that auto-starts playback on the first valid chunk (not muted), sets volume 80/0 for Mute/Unmute, treats start failure as one-time (`Audio playback is unavailable on this PC.`), and stops playback on session close or viewer dispose. Audio is never written to recordings or logs.

## Session recording

- `.drishtirec` format (same as the Windows edition): 8-byte magic `DRIREC01`, metadata record (kind 0, little-endian length + camelCase JSON with format version, app version, host name, started UTC), frame records (kind 1: int64 elapsedMs, int32 width, int32 height, int32 length, JPEG bytes), footer (kind 2: int64 endedUtcMs, int64 durationMs, int32 frameCount). Limits: 16 MiB frame, 500,000 frames, 4 GiB file, 64 KiB metadata. The reader validates magic, metadata/format, monotonic timestamps, frame headers/ranges, footer count/duration and no trailing bytes.
- `SessionRecorder::start` creates the folder, writes a unique `session-YYYYMMDD-HHMMSS.drishtirec.part`, writes metadata immediately, buffers frame records (flushes every 2 s or frames ≥ 512 KiB), clamps timestamps to be monotonic, and returns `limitReached` before exceeding caps. `stop()` is idempotent, writes the footer, and atomically renames `.part` to the final name (no frames deletes the partial).
- `ViewerViewModel` recording: Record/Stop command, `REC mm:ss` indicator, saved/limit/no-frames/failure messages, auto-stop on session close and viewer dispose, local-only (no protocol/host notification), allowed in view-only sessions, records video frames only.
- `RecordingPlayerViewModel` opens/validates a `.drishtirec`, exposes play/pause/seek and frame info, and decodes frames on a coalesced worker. `RecordingsViewModel` lists up to 50 recent valid recordings newest-first with error reporting.

## In-app updates

- `UpdateService` checks the public GitHub Releases API (`GET /repos/NaveenKumarYeluri/drishti-remote-linux/releases?per_page=20`, no credentials or identifiers, `User-Agent: DrishtiRemote-Linux/<version>`). It ignores drafts, includes pre-releases only when the beta channel is enabled, orders tags with semantic versioning, and offers a release only when it is newer and carries both `DrishtiRemote-linux-x64.tar.gz` and `DrishtiRemote-linux-x64.tar.gz.sha256` assets over HTTPS on `github.com`/GitHub content hosts.
- Downloading streams the tarball to `~/.local/share/drishti-remote/updates/<version>/DrishtiRemote-linux-x64.tar.gz.part` with progress, verifies the SHA-256 from the release checksum asset, and safely extracts (path-traversal/segment/symlink checks, entry count/size caps) to `payload` with a `ready.txt` marker. Old staged versions and stale `.part` files are pruned on startup.
- **Restart and install** verifies the app folder is writable, writes `apply-update.sh` next to the payload, and launches `/bin/sh apply-update.sh <pid> <payload> <appDir> <log>` detached. The helper waits for the app process to exit, copies the payload over the app folder (`cp -a`, retries), logs to `apply-update.log`, and restarts `DrishtiRemote`. User data in `~/.config` is untouched.

## Logging and log export

- `RotatingLogWriter` (`app/services`) emits one sanitized line per entry: `[ISO-8601 UTC] [LEVEL] [Category] message [| ExceptionType: message]`. Control characters/newlines become spaces; level ≤ 5, category ≤ 32, message ≤ 2000, exception detail ≤ 500 characters. It rolls the active file at 512 KB, keeping at most 5 files (`drishti.log` + `drishti.1.log` … `drishti.4.log`), deleting the oldest. IO failures are swallowed so logging never breaks a session or the UI.
- `AppLog` writes to `~/.local/state/drishti-remote/logs` and builds/exports a combined text report containing a header (export UTC timestamp, app version, file count) and each retained file.
- Privacy rule: operational metadata only — never passwords, one-time codes, SRP verifiers/ephemeral values, clipboard contents (text, images, or copied file lists), chat message contents, screen contents, or file bytes.
- Settings page **Diagnostics & logs** shows the log folder path, offers **Export logs** and **Open logs folder**, with inline success/error status.
