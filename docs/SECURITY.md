# Security

Drishti Remote — Linux edition is an early-preview remote-access tool. The design uses modern, standard cryptography and keeps the relay outside the trust boundary for session content, but **the code has not had an independent security audit**. Do not rely on it as the only control protecting highly sensitive systems.

The wire protocol, cryptography, and threat model are identical to the Windows edition; see [PROTOCOL.md](PROTOCOL.md).

## Reporting a vulnerability

Please use **GitHub private security advisories** on `https://github.com/NaveenKumarYeluri/drishti-remote-linux` ("Security" → "Report a vulnerability"). Do not open a public issue for an unpatched vulnerability.

Include:

- affected version/commit,
- steps to reproduce or a proof of concept,
- impact and any suggested fix.

You will get an acknowledgement as soon as possible. Please allow time for a fix and coordinated disclosure before publishing details.

## Supported versions

Only the latest release and `main` are supported with security fixes during the preview period.

## Threat model

### Protected against

- **Passive or active relay operators** trying to read or modify session traffic. The relay sees only SRP public values, a controller display name, session IDs, and opaque AES-GCM ciphertext.
- **Offline password guessing from disk** for unattended access. Only a random salt and SRP verifier are stored, derived with PBKDF2-HMAC-SHA256 (210,000 iterations by default) for new passwords; the password is never persisted.
- **Replay, reordering, truncation, and tampering** of session packets. AES-256-GCM uses per-direction counters and implicit nonces; a mismatch closes the session.
- **Unauthorized attended sessions.** A controller must know the current 8-character one-time code and the host user must explicitly approve the request.
- **Code reuse after a session.** The one-time code rotates every 5 minutes and after each successful attended session.
- **File transfer path traversal or overwrite (both directions).** Received names are reduced to a sanitized base file name, saved only inside the receiver's folder, and never overwrite existing files (unique suffixes are appended). Size is capped at 2 GiB (clipboard copied-file batches are stricter: ≤ 8 files, ≤ 16 MiB each, ≤ 32 MiB total), offsets are strictly sequential, and `resumeKey` is validated as exactly 64 hex characters before it is used as a staged-partial filename under the hidden `.drishti-partials` folder (the content hash prevents splicing a different file into an existing partial). Staged partials only become visible final files after the full byte count is verified; protocol/write errors delete the staged partial, abandoned staged partials are pruned after 14 days, and legacy non-resumable partials are deleted on failure. Regular host→controller transfers require an explicit Receive decision in the viewer (auto-declined after 60 seconds); regular controller→host transfers likewise ask Receive/Decline on the host by default (auto-declined after 60 seconds) unless the user enabled the **Auto-accept files from controllers** setting or granted auto-accept for that session. Clipboard copied-file batches are auto-accepted within the stricter clipboard limits in both directions.
- **Malformed or unbounded clipboard payloads.** Clipboard images must carry the 8-byte PNG signature and be ≤ 12 MiB; invalid or oversized packets are dropped by the packet decoder and receivers independently reject invalid images. Copied-file clipboard batches validate a GUID group, existing regular files, at most 8 files, ≤ 16 MiB per file, and ≤ 32 MiB accumulated per group on both sender and receiver; files flow through the ordinary resumable filename-sanitizing receive path, and the remote clipboard is updated only after the final file of the batch completes. View-only sessions ignore all clipboard image/file packets and batches.
- **Malformed in-session chat messages.** Chat text is normalized and capped at 2000 characters on both sender and receiver (`ChatRules`: CRLF/CR converted to LF, control characters other than tab/newline removed, blank messages rejected, oversized messages refused/ignored). Chat travels only inside encrypted control packets; host transcripts (max 200 lines) and unread counts are in-memory for the lifetime of the session, cleared on disconnect, never written to settings or logs. Chat remains available in view-only sessions because it cannot control the host.
- **Malformed or unexpected audio packets.** System audio sharing is opt-in on the host and off by default; the host captures only when enabled and reports `supportsAudio` in `session_info`. PCM payloads (packet kind 6) must be a non-empty multiple of 4 bytes (16-bit stereo frames) and ≤ 16 KiB; empty, misaligned, oversized, or unknown packets are dropped by the decoder. When the controller advertises `supportsAdpcmAudio` in the pre-session hello, the host may send IMA ADPCM blocks as packet kind 7 and advertise `audioCodec: "adpcm"`; blocks are validated (frame count 1–4096, exact payload length, step indices 0–88) and decoded to PCM, and invalid blocks are dropped. Controllers raise `audioReceived` only for hosts that advertised audio (and only decode ADPCM when the codec matches), so a legacy or misbehaving host cannot push audio into an unadvertised session. Audio travels only inside the end-to-end encrypted session, is never written to disk or session recordings, and remains available in view-only sessions because it is output from the host only.
- **Malicious or spoofed P2P/UDP traffic.** The direct P2P upgrade is attempted only when the relay (which itself is untrusted for content) signals that both peers and the reflector support it; the SRP-6a mutual authentication, host approval, and AES-256-GCM session then run unchanged over the UDP transport, so a server or network attacker cannot read or impersonate the session by influencing hole punching. UDP datagrams are accepted only from the negotiated peer endpoint with the exact `DRU1` magic and derived 64-bit token; malformed or misaligned fragments are dropped, reassembly is bounded (128-fragment sender window, 64-message reorder window, 16 MiB frame cap, 32 MiB buffered cap), and idle peers time out after 30 s. P2P negotiation abort/fallback consumes P2P messages cleanly and replays any handshake frame read early. The server's UDP reflection endpoint is stateless and unauthenticated: it echoes a 16-byte nonce with the requester's observed IPv4 endpoint (26-byte response to a 20-byte request), stores nothing, and exposes no host/session data. Hosts can disable P2P with `enableP2P` (default true).
- **Proxy configuration mistakes and credential leakage.** The optional HTTP proxy URL is stored locally in `settings.json` as a plain URL; credentials, paths, queries, and fragments are rejected so no proxy password is stored, and only `http://`/`https://` relay proxy URLs are accepted. The proxy sees relay WebSocket host/port metadata and forwarded traffic, but end-to-end session encryption still protects content; direct TCP, LAN discovery, and P2P UDP bypass the proxy. An invalid proxy passed to `RelayClient` fails with `Invalid proxy URL.` instead of silently falling back to a direct connection; invalid Settings input is rejected without saving, and invalid persisted values are cleared to a direct connection during settings normalization.
- **Accidental or unwanted control in a view-only session.** When the controller requests `viewOnly`, the host carries the flag through the SRP handshake and `accepted`/`session_info` messages, and the host session ignores mouse/keyboard/text controls, clipboard controls and text/image/copied-file packets, and file-transfer requests even if a modified controller sends them. The controller independently disables input, clipboard sync (including images and copied files), incoming host-file offers/batches, and file sending locally, so an older host that ignores the request still cannot receive input from the viewer. The consent dialog marks view-only requests and the viewer shows a `VIEW ONLY` badge. Chat and host-to-controller audio remain available in view-only sessions because they do not control the host.
- **Wrong-host / man-in-the-middle during the handshake.** SRP mutual proofs (M1/M2) authenticate both sides; the controller verifies the host's M2 before trusting the session.
- **Tampered or truncated in-app update downloads.** The updater only talks HTTPS to `api.github.com`/`github.com`/GitHub content hosts, requires the release to include `DrishtiRemote-linux-x64.tar.gz` and `DrishtiRemote-linux-x64.tar.gz.sha256`, verifies the downloaded tarball against that SHA-256 before extracting, rejects path traversal/absolute paths/symlinks that escape the payload, and installs only after the user chooses **Restart and install**. Automatic checks are opt-in and send no credentials or device identifiers. The checksum sidecar and binaries are not yet code-signed, so trust in the release still rests on HTTPS and the GitHub repository account.

### Not protected against

- **A compromised host or controller endpoint.** Malware, keyloggers, screen capture by other software, or an attacker with the user's OS session can observe or control everything. On Linux, a compromised `uinput`-capable process or an attacker with access to `/dev/uinput` can inject input.
- **A malicious host user** who approves a connection and then misuses it. Remote access is inherently consensual control.
- **Denial of service.** The relay has basic rate limits and size caps, but is not hardened against volumetric attacks. Put it behind a provider with DDoS protection if exposed publicly.
- **Traffic analysis.** The relay and network observers can see connection metadata (device IDs, timing, sizes), even though content is encrypted. Use `wss://` to protect metadata in transit.
- **Weak unattended passwords.** SRP slows online guessing and PBKDF2 raises the offline cost per guess, but a weak password can still be brute-forced. Use a long, unique password and enable unattended access only when necessary.
- **View-only mode as a security boundary against the host.** View-only restricts what the controller can do to the host; it does not hide the host's screen from the viewer or prevent the host user from granting a full-control session to someone else.
- **Wayland portal consent bypass.** The desktop's screen-share prompt is the user's consent boundary for capture; if the host user approves sharing, the app captures what the portal allows. Do not approve portal prompts you do not understand.
- **Screen-capture exclusion.** Linux has no portable equivalent of Windows `WDA_EXCLUDEFROMCAPTURE`; the viewer window can appear when this machine is captured locally (for example a same-PC host loopback test). Use a second machine or the localhost relay for clean self-tests, and do not assume the viewer is hidden from other capture tools.
- **Compromised dependencies or build pipeline.** The project builds from public sources in GitHub Actions, but supply-chain hardening (pinned actions by SHA, reproducible builds, code signing) is not complete.

## Cryptographic design

| Purpose | Primitive |
|---|---|
| Password-authenticated key exchange | SRP-6a, RFC 3526 2048-bit MODP group 14, SHA-256, identity `"drishti"` |
| Session key derivation | HKDF-SHA256 with distinct `drishti/c2h/v1` and `drishti/h2c/v1` info strings |
| Record encryption | AES-256-GCM, 16-byte tag, implicit nonce `00000000 || counter64_be`, separate keys/counters per direction |
| One-time codes | 8 chars from a 32-char unambiguous alphabet (40 bits), 5-minute rotation |
| Unattended verifier | SRP verifier `v = g^x mod N` with random 16-byte salt and PBKDF2-HMAC-SHA256 key derivation (210,000 iterations by default), stored in `settings.json` under `~/.config/drishti-remote/` |
| Randomness | OpenSSL `RAND_bytes` (`RAND_priv_bytes` where appropriate) |

The handshake is identical for direct and relayed sessions. Pre-handshake text frames are plaintext but contain no secret material; everything after `ok` is sealed. The C++ implementation uses OpenSSL 3 `EVP` for AES-GCM/HKDF/SHA-256 and `BN_mod_exp` for SRP modular arithmetic; constant-time comparisons are used for proofs and relay control tokens.

## Operational recommendations

- Keep your distribution and Drishti Remote updated. Automatic update checks are off by default; enable **Settings → Updates → Check for updates automatically** or use **Check now**. Updates are fetched only over HTTPS from allow-listed GitHub hosts, verified against the release SHA-256 before staging, and installed only after **Restart and install**, but the app and checksums are not code-signed yet.
- Application logs are operational metadata only and never include passwords, one-time codes, SRP material, clipboard or chat contents, screen contents, or file bytes. **Export logs** writes a local text report; review it before sharing.
- Local relay controls use a random token generated per app launch and sent only to an HTTP loopback `/internal/control` URL; non-loopback control URLs, redirects, and bad tokens are rejected. The relay endpoint is disabled when `DRISHTI_CONTROL_TOKEN` is not set.
- Use the relay only over `wss://` outside your LAN. If you configure an HTTP proxy, remember that the proxy URL is saved in plaintext in `~/.config/drishti-remote/settings.json` and the proxy can observe destination metadata (host/port and traffic timing/size) even though session content stays encrypted; leave the field blank when a direct connection is acceptable.
- Require approval for attended sessions and review the controller name, route, and whether the prompt asks for view-only or keyboard and mouse control before allowing.
- Clipboard sync transfers plain text, PNG images (≤ 12 MiB), and copied file lists (≤ 8 files, 16 MiB each, 32 MiB total) in both directions when not view-only. Avoid copying sensitive clipboard content while a session is active; use view-only when you do not want any clipboard sync.
- In-session chat messages are encrypted in transit and never written to disk or the app log, but the other participant can read them and copy them elsewhere. Do not send secrets you would not want the remote user to keep.
- Regular files sent by a connected controller ask **Receive**/**Decline** before anything is saved by default. Keep **Auto-accept files from controllers** off (and avoid the per-session auto-accept checkbox for untrusted controllers) unless you want them to save files into your Downloads folder without review; clipboard copied-file batches always sync automatically in control sessions.
- **Share system audio** is off by default. Enable it only when you want connected controllers to hear this PC's playback output. Remote audio is decrypted and played on the controller PC and is never written to disk or session recordings; mute or disable audio if you do not want listeners.
- **Direct peer-to-peer (UDP hole punching)** is enabled by default on hosts. Disable the **Settings → Hosting & network → Direct peer-to-peer (UDP hole punching)** toggle if you do not want direct peer traffic, and expose the relay's UDP port only if you want P2P across the internet.
- **Local network discovery** is enabled by default and advertises this PC's device ID, display name, platform/version, and direct port on UDP `47825` (multicast, broadcast, and loopback) so other Drishti Remote PCs on the same network can list it under **Nearby devices**. Disable **Settings → Hosting & network → Local network discovery** on networks where you do not want this announcement.
- Use **View only** on the Connect page when you only need to look at a remote screen; check that the host's consent dialog says view only before approving.
- Enable unattended access only on machines you physically control, with a long unique password (the **Unattended** page requires at least 8 characters), disk encryption, and automatic lock. Disable it there when you are not using it.
- Restrict who can reach the relay port (firewall, VPN, or TLS reverse proxy).
- Review **Sessions** history for unexpected incoming connections.
- The address book is local-only data in `~/.config/drishti-remote/settings.json`: saved device names, groups, favorites, targets, and optional per-device relay URLs are stored in plaintext (no codes or passwords are saved). They reveal which computers you connect to, so protect your user account and disk.
- Rotate the device ID (Settings → Generate new ID) if it has been shared too widely.
- Session recordings are local, video-only `.drishtirec` files written to `~/Videos/DrishtiRemote/Recordings` when the viewer user chooses **Record**. The recording player can also export them to local Motion JPEG AVI or QuickTime MOV video files at a user-chosen path; exports are likewise unencrypted and contain the remote screen, and no audio, chat, clipboard, or file-transfer data is included. Recording and export are not announced to the host and are not blocked in view-only sessions, so make sure you have consent to record or share; protect the files and delete any you no longer need.
- Do not run the app as root. On Wayland, grant `/dev/uinput` access only through a scoped udev rule (`deploy/udev/99-drishti-uinput.rules`) and the `input` group; do not run the whole app elevated.
- Approve `xdg-desktop-portal` screen-sharing prompts only for sessions you intend; the portal chooser is the OS-level guard for Wayland capture.

## Known limitations

- No independent audit or formal verification.
- No perfect forward secrecy for stored unattended verifiers beyond the per-session ephemeral SRP exchange; compromise of the verifier plus an active session could enable offline guessing.
- Direct UDP hole punching is implemented for IPv4 only, still uses the relay for rendezvous/signaling/reflection, may fail behind symmetric NAT, carrier-grade NAT, or firewalls that block UDP (it then falls back to the relay before the handshake), and does not switch back to the relay mid-session if the UDP path later drops.
- The relay has no account system or per-user authorization; access control is the device ID + SRP + host approval model.
- The optional HTTP/HTTPS proxy applies only to relay WebSocket connections (HTTP CONNECT without proxy authentication); it does not proxy direct TCP, LAN discovery, P2P UDP, or local relay control traffic, and does not support SOCKS or authenticated proxies. Although an `https://` proxy URL is accepted, Qt's HTTP proxy implementation connects with HTTP CONNECT without TLS to the proxy itself.
- Audio forwarding is host-to-controller only and limited to the default output device monitor; IMA ADPCM is the only negotiated compressed codec (PCM fallback for older peers), and microphone capture, controller-to-host audio, other/bidirectional audio codecs, and device selection are not implemented. Session recording and its AVI/MOV exports capture only the received remote video frames (no audio, chat, clipboard, or file-transfer data); exports are unencrypted local files chosen by the viewer user.
- Wayland host input depends on `/dev/uinput` access; XTest through XWayland only reaches X11 applications. Portal-based pointer/keyboard injection (libei) is planned.
- Wayland host capture depends on a working `xdg-desktop-portal` ScreenCast implementation for the desktop; some compositors may not provide it.

## Dependency and disclosure policy

- Dependencies: Qt 6 (LGPL-3.0/GPL-3.0/commercial; dynamically linked from the release bundle), OpenSSL 3 (Apache-2.0), system X11/PipeWire/PulseAudio libraries. The bundled release tarball ships the required Qt/OpenSSL shared libraries; the source build uses the distribution packages.
- Security fixes are released as patch versions with notes in the GitHub release.
- The project aims to follow coordinated disclosure and will credit reporters unless they prefer to remain anonymous.
