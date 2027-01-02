# Protocol (version 1)

This document describes the Drishti Remote wire protocol as implemented in `src/core` of this Linux edition. It is the same protocol as the Windows edition (`DrishtiRemote.Core`), and is the reference for client implementations and for reviewing security behavior. When the two editions disagree, the Windows implementation and the test suite in this repository are the tie-breakers — fix the bug, do not fork the protocol.

## Conventions

- **Text frames** are UTF-8 JSON objects with camelCase property names. Null properties are omitted.
- **Binary frames** carry session packets. All integer fields inside binary structures are little-endian unless explicitly stated.
- **Base64** is standard base64 with padding.
- All handshake and control message names are case-sensitive.
- Session protocol version: **1**.
- Limits: direct TCP frame ≤ 16 MiB, relay WebSocket message ≤ 16 MiB, base64 relay text ≤ 2 MiB, plaintext session packet ≤ 16 MiB, video dimensions ≤ 32768.
- Key input on the wire uses **Windows virtual-key codes** (plus an `extended` flag) regardless of the sender's platform, so every client must translate to its own key layer. Unicode text travels through the `text` control and is platform-independent.

## Direct TCP transport

Direct and LAN connections use a length-prefixed TCP stream on the host's direct port (default **47821**). Every frame is:

| Field | Size | Description |
|---|---|---|
| kind | 1 byte | `1` = UTF-8 text (handshake/signaling), `2` = binary (sealed session packet) |
| length | 4 bytes | Payload length, unsigned big-endian |
| payload | `length` bytes | Frame content |

The TCP stream is ordered and reliable. Before the handshake completes, text frames are plaintext SRP messages; they contain no secret. After `ok`, all session content is sent in binary frames containing AES-GCM ciphertext.

Hosts bound to a wildcard listen address open IPv4 and IPv6 listeners on the same direct port. Controllers accept `host[:port]` or bracketed `[ipv6]:port`, resolve host names to all IPv4/IPv6 addresses, and try candidates with a 250 ms happy-eyeballs stagger, cancelling losing attempts once one connects. The framing and handshake are identical over both address families; direct P2P UDP reflection remains IPv4-only.

## Relay transport

The relay uses two WebSocket endpoints on the server (default HTTP/WS port **47800**):

- `/ws/host` — a persistent connection per hosting app.
- `/ws/control` — a persistent connection per controlling app.

JSON text messages use the `SignalMessage` envelope (`type` plus optional fields).

### Host registration

1. Host connects to `/ws/host` and sends:

```json
{ "type": "register", "deviceId": "123456789", "name": "Office PC", "platform": "linux", "version": "0.1.0" }
```

2. Server replies `registered` (with `deviceId`, `serverName`, `protocolVersion`, optional `udpPort`) or `register_failed` with a code (`id_taken`, `invalid_request`, `message_too_large`, …). The host may set `"supportsP2P": true` (present only when enabled) to advertise UDP hole-punching capability.
3. Host keeps the socket open, receives `incoming` offers, `relay` text messages, `peer_left` notifications, and `error` messages.

### Controller connect

1. Controller connects to `/ws/control` and sends:

```json
{ "type": "connect", "targetId": "123456789", "requestId": "<client-generated id>", "controllerName": "Ananya" }
```

2. Server replies either:
   - `session_created` with `requestId`, `sessionId` (32 hex chars), `hostName`, and optionally `p2p`/`udpPort`; or
   - `connect_failed` with `requestId`, `code`, `message`. Codes include `offline`, `host_busy`, `host_unreachable`, `rate_limited`, `server_busy`, `invalid_request`, `message_too_large`.
3. On success the server also sends the host an `incoming` message with `sessionId`, `controllerName`, and optionally `p2p`/`udpPort`. Both sides now begin the end-to-end handshake over the relay session.

The controller may set `"supportsP2P": true` in `connect` (present when enabled). The server sets `p2p: true` on both `incoming` and `session_created` only when the reflector is running (`udpPort` advertised), the host registered `supportsP2P: true`, and the controller sent `supportsP2P: true`. In all other cases `p2p` is false/omitted and peers skip P2P negotiation, preserving compatibility with older servers and clients. `udpPort` is also returned by `GET /api/info` and `GET /healthz` when reflection is available.

### Session frames over the relay

Once paired, each side sends:

- **Text handshake:** `{ "type": "relay", "sessionId": "<id>", "data": "<base64 of the text frame>" }`. The server forwards it to the peer as `{ "type": "relay", "sessionId": "...", "from": "host"|"controller", "data": "..." }`.
- **Binary session packets:** `[16-byte session GUID][opaque sealed packet]`. The server routes by GUID and forwards the bytes unchanged. The GUID is the session ID (`Guid.ToString("N")` on the text channel, 16 raw bytes in binary).
- **Close:** `{ "type": "close_session", "sessionId": "..." }`; the peer receives `peer_left` with `sessionId` and `reason`.

The server only forwards between the two sockets registered for that session GUID. Frames for unknown sessions or from unpaired sockets are rejected. Limits: 8 active sessions per host, 30 pending connects per minute per host.

### Direct P2P upgrade (UDP hole punching)

When both peers and the server signalled `p2p: true` and `udpPort`, the paired peers first try to switch from the relay WebSocket to a direct reliable UDP transport. This negotiation uses only `drishti-p2p:` prefixed text frames over the relay session channel (base64 inside `relay` JSON messages) before the SRP handshake:

1. **Reflection:** each peer resolves the relay host to IPv4, binds an ephemeral IPv4 UDP socket, and sends a 20-byte reflection request `DRR1` + 16-byte random nonce to the server's UDP reflector port (`udpPort`). The server replies with a 26-byte `DRA1` + echoed nonce + observed IPv4 address (4 bytes) + observed port (2 bytes, big-endian). Malformed requests are ignored. Reflection is attempted for up to 25% of the P2P timeout (80–800 ms).
2. **Offer:** each peer builds candidates (observed public `ip:port` first, then local IPv4 interface addresses at its socket's local port, deduplicated, max 8) and sends `drishti-p2p:{"type":"offer","version":1,"nonce":"<32 hex chars>","candidates":["ip:port",...]}` over the relay text channel. If reflection failed, the offer has no public candidate but may still include local candidates.
3. **Validation:** each peer waits for the peer offer (or abort). The combined 64-bit UDP session token is the first 8 bytes (big-endian) of `SHA-256("drishti/p2p/v1" || hostNonce || controllerNonce)`. Empty/invalid candidate lists or missing sockets trigger the abort flow.
4. **Probing:** peers send 13-byte UDP probes `DRP1` + opcode (`'P'` probe, `'A'` ack) + token to all peer candidates every 70 ms. Receiving a valid probe causes an ack to be sent to the probe's source endpoint; receiving a valid ack marks the local peer ready and records the ack source as the peer endpoint. Tokens and endpoint checks reject stray datagrams.
5. **Commit/abort:** once locally ready, each peer sends `drishti-p2p:{"type":"commit"}`. If both peers are ready and both commits have been received (after a 35 ms grace to observe a racing abort), the relay session is closed and the session continues over direct UDP. On timeout, validation failure, or a peer `abort`, the peer sends/echoes `drishti-p2p:{"type":"abort"}`, waits up to 600 ms for the peer's abort, and falls back to the relay transport. Any non-P2P frames consumed by the negotiation reader while waiting (for example a handshake message sent immediately after abort) are replayed before the relay's remaining frames, so the fallback handshake is not disrupted.

The existing SRP handshake, host approval, `hello`/`session_info`, encryption, and all session packets run unchanged over the selected transport (`TransportKind::DirectUdp`, shown as **Direct P2P**). The server cannot read the session even if it helps with reflection/signaling.

#### Reliable UDP transport (`DRU1`)

Each UDP datagram is ≤ 1200 bytes and starts with a 16-byte header: magic `DRU1`, type (1 data, 2 ack, 3 bye, 4 keepalive), flags, 2 reserved bytes, and the 64-bit session token (big-endian).

- **Data (type 1):** 12-byte fragment header after the common header: sequence number (uint32 BE), message id (uint32 BE), fragment index (uint16 BE), fragment count (uint16 BE), then up to 1172 bytes of payload. Flags bit 0 selects text (0) or binary (1); fragments of one frame repeat the same flags. Empty frames use one zero-length fragment. A frame is limited to 16 MiB (at most 14,314 fragments).
- **Acknowledgement (type 2):** 4-byte cumulative `ackSeq` (next expected sequence) + 128-bit selective ACK bitmap (`sackLow`, `sackHigh`, uint64 BE each) covering `ackSeq..ackSeq+127`. Receivers ack every data fragment (including duplicates) and re-ack duplicate sequence numbers so senders stop retransmitting.
- **Reliability:** senders keep up to 128 unacknowledged fragments in flight, retransmit unacked fragments after an initial 180 ms RTO with exponential backoff up to 1 s, and deliver reassembled messages strictly in message-id order (up to 64 messages ahead of the next deliverable message; buffered data is capped at 32 MiB). Duplicate fragments, sequences, and messages are ignored. Frames larger than the window are streamed across multiple windows.
- **Liveness:** both peers send a keepalive every 5 s; if no valid datagram from the peer endpoint arrives within 30 s, the transport closes and the session ends (`connection_lost`). `bye` (type 3) notifies the peer during a graceful close.
- **Limits:** IPv4 UDP only; datagrams with a wrong magic/token/remote endpoint or invalid fragment metadata are dropped. There is no mid-session fallback to the relay once the UDP path is active; reconnect creates a new session.

## End-to-end handshake (SRP-6a)

The same handshake runs over direct TCP and relayed sessions. `I` is the SRP identity `"drishti"`. The secret is either the current 8-character one-time code (normalized, case-insensitive, dashes/spaces ignored) or the unattended password.

### 1. Controller → host: `hello`

```json
{ "t": "hello", "v": 1, "auth": "code", "name": "Controller name", "viewOnly": false, "supportsAdpcmAudio": true, "supportedKdfs": ["pbkdf2-sha256-v1", "sha256-v1"] }
```

- `auth` is `"code"` (attended) or `"password"` (unattended).
- `name` is trimmed to 64 characters; empty becomes `"Controller"`.
- `viewOnly` is optional (default `false`). When `true`, the controller requests a view-only session: no remote input, clipboard sync, or file transfer for the whole session. Older hosts ignore the unknown field.
- `supportsAdpcmAudio` is optional (default `false`). New controllers send `true`; the host may then encode system audio with IMA ADPCM (packet kind 7, `session_info.audioCodec = "adpcm"`). Older hosts ignore the field and keep sending PCM.
- `supportedKdfs` is optional (defaults to `["sha256-v1"]` when omitted). New controllers advertise `["pbkdf2-sha256-v1", "sha256-v1"]`.

### 2. Host → controller: `challenge`

```json
{ "t": "challenge", "salt": "<base64 16 bytes>", "b": "<base64 256-byte SRP B>", "kdf": "pbkdf2-sha256-v1", "kdfIterations": 210000 }
```

For attended sessions the host derives a fresh verifier from the current one-time code with a fresh random salt using legacy `sha256-v1` (omitting `kdf`/`kdfIterations`). For unattended sessions it uses the stored salt/verifier; newly saved unattended passwords use `pbkdf2-sha256-v1` (default `210,000` iterations, accepted range `10,000..1,000,000`). `kdf` and `kdfIterations` are included in the challenge only when the verifier uses PBKDF2. Legacy unprefixed Base64 verifiers remain supported as `sha256-v1`. If a legacy controller does not advertise `pbkdf2-sha256-v1` against a PBKDF2 host verifier, the host replies with `version_unsupported` and asks the user to update the client.

If the host is not accepting connections, or unattended access is disabled, it sends:

```json
{ "t": "error", "code": "connections_disabled" | "unattended_disabled", "message": "..." }
```

### 3. Controller → host: `proof`

```json
{ "t": "proof", "a": "<base64 256-byte SRP A>", "m1": "<base64 32-byte M1>" }
```

The host verifies M1. On failure it sends `{ "t": "error", "code": "auth_failed", ... }` and closes.

### 4. Host → controller: `ok`

```json
{ "t": "ok", "m2": "<base64 32-byte M2>" }
```

The controller verifies M2. Both sides derive session keys and immediately switch to encrypted session packets.

### SRP parameters

- Group: RFC 3526 2048-bit MODP (group 14), generator `g = 2`, SHA-256.
- `k = SHA256(N | PAD(g))`
- `x = SHA256(salt | SHA256(I | ":" | P))` (`sha256-v1`), or `PBKDF2-HMAC-SHA256(ascii(hex_lower(SHA256(I | ":" | P))), salt, iterations, 32)` (`pbkdf2-sha256-v1`, default `210,000` iterations)
- `v = g^x mod N`
- `A = g^a`, `B = k·v + g^b`
- `u = SHA256(PAD(A) | PAD(B))`
- `S = (B − k·g^x)^(a + u·x) mod N` (controller side; host computes the matching value)
- `K = SHA256(PAD(S))`
- `M1 = SHA256((SHA256(N) XOR SHA256(g)) | SHA256(I) | salt | PAD(A) | PAD(B) | K)`
- `M2 = SHA256(PAD(A) | M1 | K)`
- Directional AES-256 keys: `HKDF-SHA256(ikm=K, info="drishti/c2h/v1")` (controller→host) and `info="drishti/h2c/v1"` (host→controller).

The one-time code is 8 characters from `ABCDEFGHJKLMNPQRSTUVWXYZ23456789` (40 bits), displayed as `XXXX-XXXX`, rotated every 5 minutes and after each successful attended session.

On Linux the SRP math uses OpenSSL `BIGNUM`; the encoding above (big-endian padded values) is byte-for-byte identical to the Windows edition.

### View-only negotiation and enforcement

View-only is negotiated inside the authenticated handshake and then enforced by both endpoints:

1. The controller sends `hello { ..., "viewOnly": true }`. The host records it as `AuthContext::viewOnly`. A host may also require view-only access even if the request omits the flag; the Linux desktop host does so when XTest input injection is unavailable. The host shows it in the attended consent prompt (view-only vs. keyboard and mouse control, and the request log appends `(view only)`), and carries it on unattended auto-accept as well.
2. After approval the host sends encrypted `accepted { viewOnly: true }` and `session_info { viewOnly: true, supportsClipboard: false, supportsFileTransfer: false, ... }`. Both handshake result types expose the negotiated `viewOnly` flag.
3. The host's session pump treats the session as read-only: `mouse_*`, `key`, `text`, `clipboard_get`, `clipboard_set`, binary clipboard text/image packets, and clipboard/file chunks are ignored, no clipboard polling runs, `file_start` (including clipboard file batches) is answered with `file_error` ("File transfer is disabled in view-only sessions."), and `HostService::sendFile` is rejected. `set_stream`, `select_display`, `ping`/`pong`, encrypted `chat`, and host-to-controller audio (when sharing is enabled) remain available so the viewer can still watch and listen comfortably.
4. The controller applies a local safeguard as well: `ControllerService` computes view-only as `request.viewOnly || handshake.viewOnly || sessionInfo.viewOnly`, forces `supportsClipboard`/`supportsFileTransfer` off, makes typed input/clipboard/image/file helpers return `false` or a failure result, ignores incoming clipboard text/image packets and `FileChunk` packets, and rejects host `host_file_start` offers with `host_file_error`. This keeps the viewer safe even when talking to an older host that does not understand `viewOnly`.
- **The app UI reflects view-only everywhere:** the Connect page has a **View only** toggle (off by default for remote control), the host's consent dialog distinguishes view-only from keyboard/mouse control requests and active sessions carry a `VIEW ONLY` or `CONTROL` chip, and the viewer shows a `VIEW ONLY` or `CONTROL` chip, suppresses pointer/keyboard/text forwarding in view-only sessions, and keeps stream controls, fullscreen (F11/Esc), Disconnect, in-session chat, and audio playback/mute available. Chat and host audio stay allowed because they do not control the remote PC.

## Secure session packets

Each binary frame payload is the AES-256-GCM encryption of:

```
[ kind:1 ][ payload ]
```

with a 16-byte authentication tag appended. Nonces are implicit and must match exactly:

```
nonce = 4 zero bytes || 8-byte big-endian send counter
```

Each direction has its own key and counter starting at 0. Frames must be delivered in order; a counter mismatch, tamper, or truncation raises a security error and closes the session. There is no separate nonce on the wire.

### Packet kind 1 — video frame

Payload layout (little-endian):

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | width (int32, > 0) |
| 4 | 4 | height (int32, > 0) |
| 8 | 4 | display x (int32) |
| 12 | 4 | display y (int32) |
| 16 | 1 | format (`0` = JPEG) |
| 17 | 4 | frame id (int32) |
| 21 | 8 | timestamp milliseconds (int64) |
| 29 | … | JPEG bytes |

### Packet kind 2 — control

UTF-8 JSON `ControlMessage`, camelCase, nulls omitted.

### Packet kind 3 — clipboard text

UTF-8 plain text. Limited to the plaintext packet maximum.

### Packet kind 4 — file chunk

Payload layout (little-endian):

| Offset | Size | Field |
|---|---|---|
| 0 | 16 | transfer GUID |
| 16 | 8 | file offset (int64, ≥ 0) |
| 24 | … | chunk bytes (1 to 65536) |

Chunks travel in either direction (controller → host for controller-initiated transfers, host → controller for host-initiated transfers) and must arrive in exact offset order without gaps or overlap. The receiver rejects offsets that do not match the bytes written so far, chunks beyond the announced size, and chunks larger than 64 KiB. For offers carrying `resumeKey`, bytes are written into a staged partial at `<receive folder>/.drishti-partials/<resumeKey>.part`; the partial is moved to a sanitized, collision-free final name only after the full byte count is verified. Protocol/write errors delete the staged partial, while cancellation or session teardown preserves a non-empty resumable partial (empty ones are deleted). Legacy offers without `resumeKey` write directly to a unique final name and delete the unfinished file on failure. Staged partials older than 14 days are pruned.

### Packet kind 5 — clipboard image

PNG image bytes: the payload must start with the 8-byte PNG signature and be at most 12 MiB (`ClipboardRules::maxImageBytes`). Sent in either direction for clipboard image sync; invalid or oversized packets are ignored by the decoder. Older peers ignore unknown packet kinds, so text sync remains compatible.

### Packet kind 6 — audio PCM (host → controller)

Raw PCM: 48 kHz, 16-bit signed little-endian, 2 channels (4 bytes per stereo frame). The payload must be non-empty, aligned to whole stereo frames, and at most 16 KiB (`AudioRules::maxChunkBytes`); normal capture chunks are 20 ms = 3840 bytes. Sent only by the host, only after `session_info` advertised `supportsAudio: true` (the host user enabled **Share system audio** and capture started), and only when the session is still active. Invalid, misaligned, empty, or oversized packets are dropped by the decoder. Audio remains available in view-only sessions; older peers ignore the unknown packet kind. On Linux the host captures the default sink monitor via PipeWire/PulseAudio; on Windows the host captures the default playback device via WASAPI loopback. The wire format is identical.

### Packet kind 7 — audio ADPCM (host → controller)

IMA ADPCM compressed audio is sent by the host only when the controller advertised `"supportsAdpcmAudio": true` in its pre-session `hello` and the host advertised `"audioCodec": "adpcm"` together with `"supportsAudio": true` in `session_info`. Otherwise the host sends legacy PCM (packet kind 6) for compatibility.

Each packet is an independently decodable block of 1–4096 stereo frames (~4:1 vs PCM):

- bytes 0–1: frame count (uint16 LE)
- bytes 2–3: reserved (0)
- bytes 4–7: channel 0 header: initial predictor (int16 LE), step index (uint8, 0–88), reserved (0)
- bytes 8–11: channel 1 header (same layout)
- then `frames / 2` nibble bytes for channel 0 followed by `frames / 2` nibble bytes for channel 1 (low nibble first; 4-bit IMA codes).

Payload length must be `12 + 2 * (frames / 2)`; invalid frame counts, lengths, or step indices (> 88) are dropped by the decoder. The controller decodes each block to 48 kHz/16-bit/stereo PCM before raising `audioReceived`, so playback is unchanged. A normal 20 ms stereo chunk (3840 PCM bytes) becomes 972 bytes. Legacy controllers ignore unknown packet kind 7, and new controllers ignore kind 7 unless `session_info.audioCodec` is `"adpcm"`. Audio remains available in view-only sessions.

## Control messages

Controller → host:

| `type` | Fields | Meaning |
|---|---|---|
| `hello` | `name`, `version`, `platform` | Start the session; host replies with `session_info` |
| `select_display` | `display` (index) | Switch captured monitor |
| `set_stream` | `quality` 30–95, `maxFps` 5–30, `scale` 0.25–1.0, `paused?` | Change stream settings |
| `mouse_move` | `nx`, `ny` (0..1 normalized to the display) | Move pointer |
| `mouse_button` | `button` (`left`/`right`/`middle`), `down`, `nx?`, `ny?` | Press/release; coordinates optional |
| `mouse_wheel` | `delta` (multiples of 120) | Scroll |
| `key` | `vk` (Windows VK), `down`, `extended` | Key press/release |
| `text` | `text` | Unicode text input |
| `clipboard_get` | — | Request the host clipboard (text, image, or copied-file batch); ignored in view-only sessions |
| `clipboard_set` | `text` | Set the host clipboard to plain text; images use packet kind 5 and copied files use `file_start` with `clipboardGroup` |
| `ping` | `id` | Latency probe |
| `disconnect` | — | End the session |
| `chat` | `chatText` | End-to-end encrypted in-session chat message (1–2000 chars after normalization); allowed in view-only sessions |
| `file_start` | `transferId`, `fileName`, `fileSize`, `resumeKey?`, `clipboardGroup?`, `clipboardLast?` | Offer a file (max 2 GiB for regular files; clipboard batches max 16 MiB per file, 8 files and 32 MiB total per group); `resumeKey` is the file's SHA-256 hex hash so the host can resume a staged partial; `clipboardGroup` marks a copied-file clipboard batch and `clipboardLast` marks its final file; host replies `file_accept` or `file_error` |
| `file_complete` | `transferId`, `fileSize` | Finish after all chunks; host verifies size, then replies `file_done` or `file_error` |
| `file_cancel` | `transferId` | Cancel the transfer; resumable staged partial is kept for a retry, legacy partials are deleted |
| `host_file_accept` | `transferId`, `fileName`, `resumeOffset?` | Controller accepted the host's file offer and staged/created its destination file; `resumeOffset` tells the host where to resume |
| `host_file_reject` | `transferId`, `message` | Controller declined the host's file offer |
| `host_file_done` | `transferId`, `fileName`, `fileSize` | Host-sent file saved successfully on the controller |
| `host_file_error` | `transferId`, `message` | Error receiving the host's file; staged partial removed |

Host → controller:

| `type` | Fields | Meaning |
|---|---|---|
| `session_info` | `hostName`, `platform`, `version`, `displays[]`, `supportsClipboard`, `supportsFileTransfer`, `supportsAudio`, `audioCodec?`, `viewOnly`, `protocolVersion` | Session metadata; video starts after this; may be re-sent during a session with an updated `displays` list when the display layout or rotation changes (controllers replace their display list live); `supportsAudio` is omitted/false unless the host enabled system-audio sharing and capture started; `audioCodec` is `"adpcm"` only when compressed audio was negotiated, otherwise omitted (PCM) |
| `accepted` | `viewOnly` | Approval succeeded (sent before `session_info`) |
| `rejected` | `reason` | Approval denied/timed out (`rejected`, `approval_timeout`) |
| `pong` | `id`, `hostTimeMs` | Latency response |
| `clipboard` | `text` | Clipboard contents |
| `chat` | `chatText` | End-to-end encrypted in-session chat message (1–2000 chars after normalization); allowed in view-only sessions |
| `notice` | `message`, `level?` | Transient UI notice |
| `error` | `code`, `message` | Fatal or recoverable error |
| `file_accept` | `transferId`, `fileName`, `resumeOffset?` | Host opened its destination/staged partial and is ready for chunks; `resumeOffset` is how many bytes are already staged |
| `file_done` | `transferId`, `fileName`, `fileSize` | File saved successfully on the host under the final unique name |
| `file_error` | `transferId`, `message` | Offer/chunk/completion rejected; staged partial removed |
| `host_file_start` | `transferId`, `fileName`, `fileSize`, `resumeKey?`, `clipboardGroup?`, `clipboardLast?` | Offer a file from the host (max 2 GiB for regular files; clipboard batches max 16 MiB per file, 8 files and 32 MiB total per group); `resumeKey` is the file's SHA-256 hex hash for resuming; a `clipboardGroup` batch is accepted automatically without a Receive/Decline prompt; controller replies `host_file_accept`, `host_file_reject`, or `host_file_error` |
| `host_file_complete` | `transferId`, `fileSize` | Finish after all chunks; controller verifies size, then replies `host_file_done` or `host_file_error` |
| `host_file_cancel` | `transferId` | Cancel the transfer; resumable staged partial is kept for a retry, legacy partials are deleted |

### Clipboard sync flow

Clipboard sync runs in both directions and supports plain text, PNG images, and copied files. Each poll reads the clipboard with precedence **files → image → text** and derives a content signature (`t:` / `i:` / `f:` prefix + SHA-256 hash) used for echo suppression; remote clipboard updates record the applied signature and a short timestamp window so the local poller does not echo them back.

- **Text:** controller viewer sends `clipboard_set { text }`; host sends `clipboard { text }`, and answers `clipboard_get` with `clipboard`. Text limits are unchanged (viewer skips text longer than 512K characters; host sends at most 1M characters).
- **Images:** sent as packet kind 5 (PNG, ≤ 12 MiB) in either direction; host answers `clipboard_get` with a clipboard image packet when the clipboard holds an image. Otherwise the receiver applies it.
- **Copied files:** the sender validates up to 8 existing regular files, each ≤ 16 MiB and ≤ 32 MiB total (`ClipboardRules`). The files are sent sequentially through the ordinary encrypted resumable file transfer (packet kind 4) with a shared `clipboardGroup` GUID and `clipboardLast: true` on the final file. The receiver stores each file in its receive folder as usual, collects the saved paths, and applies them to its clipboard only when the last file of the group completes. Host → controller clipboard batches are auto-accepted without a prompt and suppress per-file progress/completion toasts; controller → host batches are covered by session approval and the host applies the final paths when the last file completes. A failed/rejected/cancelled transfer clears the pending group; earlier saved files remain in the receive folder and resumable partials are preserved on cancellation. Receivers enforce the per-file, count, and cumulative group limits independently.
- **`clipboard_get`:** host answers plain text/image immediately; for copied files it updates its signature and starts a background host → controller clipboard batch so it never blocks the receive loop.
- **View-only:** `clipboard_get`, `clipboard_set`, packet kind 3, packet kind 5, clipboard file batches, and all clipboard polling are ignored/blocked in view-only sessions on both sides.
- **Legacy peers:** optional `clipboardGroup`/`clipboardLast` fields are ignored by older hosts/controllers and unknown packet kind 5 is skipped, so plain-text sync keeps working.

### Audio streaming (host → controller, opt-in)

When the host user enables **Settings → Hosting & network → Share system audio** (off by default), the host captures its default output device for each session: the PipeWire/PulseAudio monitor source on Linux, WASAPI loopback on Windows. `AudioPcmConverter` converts the device mix format (float or integer PCM at the device rate and channel count) to 48 kHz, 16-bit stereo little-endian PCM. Capture is cut into 20 ms chunks (`AudioRules::chunkBytes` = 3840 bytes) and forwarded through a bounded 32-slot drop-oldest queue after `session_info` has been sent. If the controller hello advertised `supportsAdpcmAudio: true`, the host sends each chunk as an IMA ADPCM block in packet kind 7 (~972 bytes for 20 ms) and advertises `audioCodec: "adpcm"` in `session_info`; otherwise it sends packet kind 6 PCM unchanged. Capture stops when the session ends; any start failure simply leaves `supportsAudio` false and the session continues without audio. There is no controller → host audio.

`ControllerService` raises `audioReceived` with PCM only when the connected host advertised `supportsAudio: true`; ADPCM blocks are decoded (`AudioAdpcmCodec`, max 4096 frames/block) and malformed packets are ignored, and unadvertised audio from an older or misbehaving host is ignored after decoding. Legacy controllers never advertise ADPCM and keep receiving PCM; new controllers ignore kind 7 unless `session_info.audioCodec` is `"adpcm"`. The viewer starts playback on the first valid chunk at volume 80 (`AudioRules::defaultVolume`), and the **Mute / Unmute** toolbar toggle switches volume between 0 and 80. If playback cannot start, the viewer shows `Audio playback is unavailable on this PC.` once and ignores further audio for that session. Playback stops when the session closes or the viewer is disposed. Audio is never written to session recordings or logs.

### In-session chat

Chat messages travel as `chat { chatText }` control messages (packet kind 2) in either direction over the same end-to-end encrypted session. `ChatRules::tryNormalize` converts CRLF/CR to LF, strips control characters other than tab/newline, trims outer whitespace, rejects empty/whitespace-only messages, and enforces a 2000-character limit; both senders validate before sending and receivers validate again, silently ignoring invalid or oversized messages.

- **View-only:** chat remains available in view-only sessions because it is communication, not remote control; input, clipboard, and file transfer stay blocked.
- **Host state:** `HostService` retains an ephemeral per-session transcript (last 200 entries) and an unread count for messages sent by the controller. The transcript and unread counters are cleared when the session ends and are never persisted to settings or logs.
- **Controller state:** `ControllerService` raises `chatMessageReceived` for valid host `chat` controls; the viewer keeps the transcript in memory and tracks unread messages while the chat panel is closed or in fullscreen.
- **Legacy peers:** older clients ignore the unknown `chat` control type and optional `chatText` field, so existing sessions continue to work. Chat messages are never written to disk or the rotating application log.

### File transfer flow (controller → host)

1. Controller sends `file_start` with a random transfer GUID, the base file name, total size (≤ 2 GiB), and `resumeKey` (SHA-256 of the file contents). Only one transfer per session is allowed; another offer while one is active gets `file_error`. Clipboard batches also set `clipboardGroup` (≤ 16 MiB per file, max 8 files and 32 MiB accumulated per group).
2. Host sanitizes the name (strips directories and control characters; keeps a POSIX-safe name, truncates to 120 chars). For regular files, when neither `HostOptions.autoAcceptFiles` nor a per-session auto-accept grant (given earlier in this session) is in effect, the host emits a file offer prompt with controller name, file name, size, and the staged resume offset. The prompt has a 60-second expiry; **Receive** accepts (optionally granting auto-accept for the rest of the session), while **Decline** or expiry replies `file_error` with `The file transfer was declined.` or `The file offer timed out.`. Clipboard copied-file batches (`clipboardGroup` set) bypass the prompt and are accepted automatically. While an offer is pending or a transfer is active, another `file_start` gets `Another file transfer is already in progress on the host.`. If `resumeKey` matches an existing staged partial under `<receive folder>/.drishti-partials/<hash>.part` with a valid length ≤ file size, acceptance opens that partial and replies `file_accept` with `resumeOffset` = staged byte count; otherwise it starts a new staged partial at offset 0. The final collision-free file name in `~/Downloads/DrishtiRemote` is allocated when the transfer completes (unique suffixes like ` (1)`), and `file_done` reports it.
3. Controller seeks to `resumeOffset` when > 0 and streams packet-kind-4 chunks (64 KiB) sequentially, sending `file_complete` when the announced number of bytes has been sent. Progress updates carry `resumed` and start at the resume offset. At least one progress update is delivered at completion.
4. Host verifies the byte count, flushes/closes the partial, and moves it to the unique final name, then replies `file_done`. Any protocol/write error replies `file_error` and deletes the staged partial. Controller cancellation sends `file_cancel`; a resumable staged partial is preserved (and deleted if empty) so sending the same file again resumes; session termination preserves the partial too. Legacy senders that omit `resumeKey` keep the old direct-to-final-file behavior and their partials are deleted on cancel/error/disconnect. Partial files older than 14 days are pruned. Final paths never escape the receive folder because filenames are sanitized and resume keys must be 64 hex characters.

### File transfer flow (host → controller)

1. Host sends `host_file_start` with a random transfer GUID, the base file name, total size (≤ 2 GiB), and `resumeKey` (SHA-256 of the file contents). Only one host-initiated transfer per session is allowed. The controller sanitizes the name, checks for a valid staged partial, and raises `hostFileOffered` (including `resumeOffset`) so the viewer shows a Receive/Decline prompt; if resuming, the banner notes the resume percentage. If nobody responds within 60 seconds, the offer is declined. Clipboard copied-file batches (`clipboardGroup` set) are validated against the same limits and accepted automatically instead, without raising `hostFileOffered`/per-file completion events; the viewer is notified once all files are saved (`clipboardFilesReceived`) and applies them to its clipboard.
2. On accept, the controller either opens the matching staged partial under `<receive folder>/.drishti-partials/<hash>.part` at its stored length or creates a new partial, and replies `host_file_accept` with its candidate name and `resumeOffset` = staged byte count. On decline, timeout, or save failure it replies `host_file_reject` or `host_file_error`.
3. The host seeks to `resumeOffset` and streams packet-kind-4 chunks sequentially, sending `host_file_complete`. The host may pause between chunks (local to the host; no control message is sent); cancelling sends `host_file_cancel` and clears the outgoing transfer. The controller verifies offset order and byte count, flushes/closes the partial, moves it to a unique final name in its receive folder (allocated at completion), replies `host_file_done` with that final name, and raises `hostFileCompleted` (including `resumed`; progress is raised via `hostFileProgress` with `resumed` at the start). Protocol/write errors reply `host_file_error` and delete the staged partial; `host_file_cancel` preserves a non-empty resumable partial for the next attempt; session teardown preserves it too. Legacy senders without `resumeKey` use the old direct-to-final-file behavior and delete partials on cancel/error/disconnect. Staged partials older than 14 days are pruned.

`session_info.displays[]` entries: `{ index, name, x, y, width, height, primary }`. Hosts re-send `session_info` (same session, same capabilities) with a refreshed `displays` list when the display layout or rotation changes; Linux hosts poll display enumeration about every 2 seconds. Controllers replace their display list in place while preserving the selected display index when still valid (the host clamps its selection if the list shrinks); no new handshake is needed. Later `session_info` messages update only the display list and do not repeat connection state notifications.

## Timing and failure behavior

- SRP handshake timeout: 20 seconds (host and controller).
- Host approval timeout: 60 seconds in the app (the handshake layer defaults to 90 seconds); denial or timeout sends encrypted `rejected` with `reason` = `rejected` / `approval_timeout`.
- Controller waits up to the approval timeout for `accepted`.
- Relay reconnect uses exponential backoff and reports state on the Home page.
- Invalid messages, oversized frames, failed decryption, or unexpected packets close the session; history records a failure reason.

## Handshake error codes

`invalid_request`, `version_unsupported`, `connections_disabled`, `unattended_disabled`, `auth_failed`, `rejected`, `approval_timeout`, `timeout`, `protocol_error`, `connection_closed`, `missing_credentials`.

User-facing text is centralized in `HandshakeErrors::toUserMessage`.
