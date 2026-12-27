# Roadmap

Drishti Remote — Linux edition is at **v0.1.0 preview**: the Linux app, self-hosted relay, and tests build in CI, and the wire protocol is shared with the Windows edition. The roadmap below tracks what is done and what comes next.

## Done

### Core security and protocol
- SRP-6a (RFC 3526 group 14, SHA-256) client/host sessions and stored verifiers, using OpenSSL BIGNUM.
- AES-256-GCM `SecureChannel` with directional HKDF keys and counter nonces.
- One-time codes (40 bits, 5-minute rotation + rotate after use).
- Control message JSON codec, video frame codec, session packet codec (video, control, clipboard text/image, file chunk, host-to-controller audio).
- Host-to-controller system audio streaming: packet kind 6 (48 kHz, 16-bit stereo little-endian PCM, 20 ms / 3840-byte chunks, 16 KiB max) guarded by `session_info.supportsAudio`; host opt-in only.
- Direct P2P UDP hole punching: `UdpTransport` reliable ordered datagram transport (1200-byte datagrams, fragmentation, 128-fragment window, cumulative + 128-bit selective ACKs, retransmission with backoff, keepalives, 30 s idle timeout, token validation), `UdpReflection` (`DRR1`/`DRA1` endpoint discovery) and `P2PNegotiator` (relay-mediated offer/probe/commit/abort with handshake-safe fallback replay).
- Host and controller handshakes with mutual proofs, approval flow, and user-facing errors.
- View-only session negotiation (`hello.viewOnly`, `accepted.viewOnly`, `session_info.viewOnly`) with host-side enforcement and controller-side defense-in-depth.
- Direct TCP transport with length-prefixed text/binary framing.
- WebSocket relay client and relay session transport.

### Relay server
- Qt console server with `/ws/host`, `/ws/control`, `/healthz`, `/api/info`, landing page and favicon.
- Host registration by 9-digit ID, controller connect pairing, text and binary forwarding keyed by session GUID.
- Authorization: rejects relay attempts from unpaired sockets; size and rate limits.
- Pause mode (`relay_paused`) and loopback-only token-authenticated lifecycle control endpoint (`/internal/control`), used by the app's local relay controls.
- Optional UDP reflection endpoint (default same numeric port as HTTP, `DRISHTI_UDP_PORT` override) for P2P endpoint discovery; capability signaling only enables hole punching when the reflector and both peers support it.
- Docker, docker-compose (publishes TCP and UDP 47800), Caddy example, systemd unit.

### LAN and Linux platform
- UDP LAN discovery announcer/listener (broadcast + multicast, port 47825).
- X11 screen capture: XRandR monitor enumeration, XGetImage, XFixes cursor compositing, QImage resize, JPEG encoding, frame hashing to skip unchanged frames.
- Wayland screen capture through `xdg-desktop-portal` ScreenCast + PipeWire (best-effort, desktop-dependent).
- X11 input injection via XTest: normalized mouse, wheel, Windows-VK→X11 mapping, Unicode text with scratch-keycode remapping.
- Wayland input via `/dev/uinput` virtual keyboard + absolute pointer (best-effort; udev rule included).
- Clipboard sync through `QClipboard`: text, PNG images, and copied-file URI lists, bridged to X11 and Wayland desktops.
- System audio: PipeWire/PulseAudio monitor capture and playback through libpulse, stateful PCM conversion/resampling to 48 kHz 16-bit stereo, software volume/mute.
- XDG autostart (`~/.config/autostart/drishti-remote.desktop`), XDG config/state/data paths.

### Host/controller services (Core)
- `HostService`: direct listener, LAN discovery, relay loop with backoff, OTP rotation, consent prompts, active sessions, history events, unattended handling.
- `ControllerService`: direct/relay connect, handshake, hello/session_info, frame/control/clipboard events, typed send helpers, file-transfer API with progress.
- Persistent settings, address book (custom names, favorites, groups, optional per-device relay URL override, normalized and capped at 50), history, stored unattended verifier.
- Controller→host and host→controller file transfer: encrypted 64 KiB chunks, 2 GiB cap, sanitized unique filenames in `~/Downloads/DrishtiRemote`, resumable staged partials (SHA-256 `resumeKey`, `resumeOffset`, cancel/disconnect preservation, 14-day pruning), size verification.
- Clipboard sync: plain text, PNG images (packet kind 5, ≤ 12 MiB), and copied file batches (≤ 8 files, ≤ 16 MiB each, ≤ 32 MiB total) with content-signature echo suppression.
- In-session chat: normalization/2000-character limit, ephemeral 200-line host transcripts, unread counts, available in view-only sessions.
- Host-to-controller system audio: opt-in, per-session capture lifecycle, bounded queue, viewer playback/mute.
- Direct P2P upgrade before SRP with relay fallback and frame replay.
- View-only sessions: host ignores input/clipboard/file messages and rejects file offers; controller blocks typed input/clipboard/file helpers.

### Qt desktop app
- Dark/light/system theme with QSS palettes, sidebar shell, five pages.
- This PC: formatted device ID, rotating security code, copy/rotate, relay/direct/LAN chips, accept toggle, unattended status, active sessions with per-session Chat and Send file, chat unread counts and app-wide banner, host chat window, nearby LAN devices, local direct addresses.
- Connect: relay vs direct, code vs password, View only toggle, validation, Enter to connect, address book with favorites/groups/search/inline editing and per-device relay URLs.
- Sessions: history with direction, mode, auth, outcome, duration.
- Settings: names, regenerate device ID, hosting toggles (P2P, share audio), relay URL + port validation, local relay card, stream defaults, theme, start at login, unattended password, recordings card, diagnostics/log export, in-app updates card.
- Consent dialog with 60-second countdown and Deny default; view-only requests are labeled; incoming requests restore/foreground the main window.
- Viewer window: background JPEG decode with frame coalescing, stats chip with connection quality and copyable diagnostics, presets, display selection, clipboard sync, encrypted chat side panel, input/fullscreen/disconnect overlays, Send file queue with resume/cancel, host file offer prompt, view-only badge and suppression.
- System audio playback with Mute/Unmute and one-time unavailable notice.
- Session recording: local `.drishtirec` files, fullscreen-visible `REC` chip, Settings Recordings card with built-in player.
- In-app updates: GitHub Releases check with opt-in scheduling, optional beta channel, SHA-256 verified tarball download, safe staging, skip-version, and `apply-update.sh` restart installer.
- Privacy-safe rotating logs with export/open-folder actions.

### Tests and tooling
- QtTest coverage: SRP, OTP, SecureChannel, codecs (including clipboard image and audio packets), audio rules/PCM conversion, reliable UDP transport (fragmentation, ordering, duplicate/reorder/loss retransmission, close, idle timeout, token/endpoint filtering), UDP reflection protocol and server reflector/signaling, P2P negotiator abort/replay, TCP framing, handshake (including view-only negotiation), relay server (including pause mode and control-endpoint auth), relay client, LAN discovery, endpoint parsing, settings, file-transfer rules (resume keys, partial pruning, collisions), clipboard rules (PNG validation, file limits, signatures/precedence), chat rules, host/controller integration with fake platform services (file transfer both ways, clipboard images/copied files, chat, audio, view-only, P2P upgrade/fallback), and Linux platform logic (paths, session detection, key mapping, capture geometry, autostart, updater args).
- Resource-capped `scripts/build.sh`.
- GitHub Actions CI (Ubuntu build + tests, relay Docker image + `/healthz` smoke, packaging smoke) and release workflow (bundled-libs tar.gz + AppImage + relay archives + checksums).

## Next (post-preview priorities)

1. **Cross-edition verification:** run a Linux⇄Windows session matrix (viewer input, clipboard text/images/files, bidirectional file transfer, chat, audio, view-only, relay + direct + P2P) and add any compatibility fixes.
2. **Wayland hardening:** test portal capture on KDE/GNOME/Sway; add libei/RemoteDesktop input so uinput is not required; document portal versions and fallbacks.
3. **Interactive self-test matrix** on multiple distros (Arch, Ubuntu LTS, Fedora), display scaling setups (100–200% DPI, multi-monitor, mixed monitors), and X11/Wayland combinations.
4. **UX polish:** first-run guidance, clearer capability diagnostics (why capture/input/audio is unavailable), HiDPI polish.
5. **Hardening:** pin GitHub Actions by commit SHA, code-sign releases/checksums, dependency review, fuzzing of parsers and relay server, and an external security audit.
6. **Networking:** NAT traversal refinements for direct P2P (port prediction, IPv6 UDP, mid-session fallback to relay), IPv6 support, HTTP proxy support.
7. **Packaging:** Flatpak (portal-friendly sandbox), AppImage auto-update integration, distro packages (AUR, .deb, .rpm), and a headless relay package.

## Later / ideas

- Bidirectional audio / microphone capture and compressed audio codecs.
- H.264/AV1/hardware encoding and WebRTC transport.
- Multiple simultaneous viewers on one host, controller-to-controller sessions.
- Custom themes and localization (Hindi, Telugu, and other Indian languages first).
- SPAKE2/Noise upgrade path and post-quantum key exchange exploration.
- Android client sharing the same protocol.

## How items get prioritized

Security and correctness first (audit issues, crypto, relay authorization). Then real-world connectivity (NAT traversal, stability, reconnect). Then feature breadth (file transfer, audio, Wayland input). Small, well-tested commits with conventional messages keep each step reviewable.
