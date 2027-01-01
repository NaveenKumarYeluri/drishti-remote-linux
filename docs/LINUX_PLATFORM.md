# Linux platform layer

This document describes `src/platform` (`drishti_platform`): how Drishti Remote captures the screen, injects input, synchronizes the clipboard, captures/plays audio, and stores data on Linux. For the wire protocol see [PROTOCOL.md](PROTOCOL.md); for the overall design see [ARCHITECTURE.md](ARCHITECTURE.md).

The desktop app uses `X11ScreenCapture` and `X11InputSink` for attended hosting with remote control on X11, falling back to view-only hosting when XTest input is unavailable. Wayland sessions can connect as controllers with full mouse/keyboard control and remote system-audio playback. PulseAudio capture is wired to the **Share system audio** setting on X11 hosts, and playback is wired to the viewer's **Mute/Unmute** control. This document also describes planned behavior, including the Wayland portal and uinput backends. See [ROADMAP.md](ROADMAP.md) for current status.

## Capability detection

At startup `LinuxSession` reads `XDG_SESSION_TYPE`, `WAYLAND_DISPLAY`, and `DISPLAY` and classifies the session:

| Session | Detection | Preferred backends |
|---|---|---|
| X11 | `XDG_SESSION_TYPE=x11` or only `DISPLAY` set | X11 capture, XTest input, Qt clipboard |
| Wayland | `XDG_SESSION_TYPE=wayland` or `WAYLAND_DISPLAY` set | Portal capture + uinput input; X11 fallbacks where they still work (XWayland) |
| Headless | neither display nor compositor | capture/input unavailable; the app stays usable for settings/history and gives a clear error |

`LinuxPlatform::diagnostics()` returns a human-readable summary of the chosen backends and the reason for any unavailable capability. It is logged at startup and shown in About → Environment.

Every capability degrades independently: a host with no audio server, no portal, or no uinput access still hosts video sessions and logs why the other features are off.

## Screen capture (X11)

`X11ScreenCapture` enumerates connected outputs with XRandR and falls back to root geometry. It checks capture dimensions against the current root before `XGetImage`, and skips the frame if a display change invalidated the rectangle. The optional XFixes cursor is composited before resizing and JPEG encoding. The host skips unchanged frames. Capture and JPEG encoding run on a capture worker thread; Xlib calls are serialized with a mutex after one-time `XInitThreads()`.

## Screen capture (Wayland, best-effort)

`PortalScreenCapture` performs the standard ScreenCast handshake with `org.freedesktop.portal.Desktop` over QtDBus:

1. `CreateSession` with a unique handle token and a restore token from the previous run when available (the portal may ask the user to confirm once).
2. `SelectSources` with `types = MONITOR` (v1+) and `cursor_mode = EMBEDDED` where supported.
3. `Start` and read the returned `streams` list `(node_id, properties)`.
4. `OpenPipeWireRemote` and receive a PipeWire file descriptor.

The stream is consumed in-process with `libpipewire-0.3` (`pw_init`, `pw_context_connect_fd`, `pw_stream_new`, `pw_stream_connect` to the portal node, `SPA_FORMAT_VIDEO` parameters, `add_buffer`/`process` callbacks). Frames are copied out of the mapped buffer, converted to `QImage::Format_RGBA8888`, then run through the same resize/JPEG/hash pipeline as the X11 backend. The portal's cursor metadata is used when available; otherwise the compositor's rendered cursor is whatever the share includes.

If any step fails (no portal, unsupported version, user cancels, PipeWire error) the capture object reports `lastError` and the app offers X11 capture when `DISPLAY` is available (XWayland windows only) or shows "Screen sharing is unavailable on this desktop." The app never retries a cancelled prompt in a loop.

Wayland capture requires the desktop's portal implementation and PipeWire; on KDE Plasma, GNOME, and wlroots compositors with `xdg-desktop-portal-*` installed it is expected to work. It is labelled **best-effort**: behavior across compositor versions is validated over time.

## Input injection

### X11 (`X11InputSink`, full support)

- Mouse move: `XTestFakeMotionEvent` with absolute coordinates computed from the display rectangle and normalized (0..1) values. The pointer is clamped to the display bounds.
- Buttons: `XTestFakeButtonEvent` (1=left, 2=middle, 3=right), press/release; the optional coordinates move first.
- Wheel: `XTestFakeButtonEvent` 4/5 (vertical) and 6/7 (horizontal) repeated `delta/120` times.
- Keys: the wire sends Windows virtual-key codes plus an `extended` flag. `VirtualKeyMap` maps VK → X11 keysym (`XK_*`) and then `XKeysymToKeycode` on the current keyboard mapping. Numpad/`extended` variants map to `KP_*` keysyms (e.g. `VK_RETURN`+extended → `XK_KP_Enter`). Unknown VKs are ignored (logged once at debug level).
- Text: for each Unicode code point, try the keysym (ASCII/Latin-1 direct, otherwise `0x01000000 | codepoint`). If a keycode exists, press/release it (with Shift when the keysym is not in the first level). If not, remap a scratch keycode (`XChangeKeyboardMapping`, one unused keycode) to the keysym, press/release, and restore the mapping. This is the same technique `xdotool` uses and works for any Unicode character.
- All X11 calls are serialized on the input worker; `XSync` flushes after each control message batch.

### Wayland (`UinputInputSink`, best-effort)

- Opens `/dev/uinput` (non-blocking). Requires write access: add the user to the `input` group and install `deploy/udev/99-drishti-uinput.rules`, or grant access explicitly. The app never runs as root.
- Creates one virtual keyboard (`EV_KEY` with the full key set, `EV_SYN`) and one virtual absolute pointer (`EV_ABS` `ABS_X/ABS_Y` 0..65535, `EV_KEY` buttons, `EV_SYN`). Devices are created lazily on first use and destroyed on exit.
- Maps Windows VK → Linux evdev `KEY_*`/`BTN_*` codes (`VirtualKeyMap::toEvdev`), including modifiers, navigation, function keys, numpad, and media keys where defined. Text is typed by mapping each character through a US layout table plus Shift/AltGr synthesis; characters without a mapping fall back to a synthesized Unicode keysym path when the compositor supports it, otherwise they are skipped with a debug log.
- Pointer coordinates use the full virtual desktop (combined monitor layout) because a single uinput pointer is global; `DisplayInfo` offsets are applied before writing.
- If `/dev/uinput` is unavailable, `tryStart()` fails with a readable reason and the app falls back to XTest when `DISPLAY` exists (documented: only X11/XWayland apps receive input).

### Key mapping tests

The VK → keysym and VK → evdev tables live in plain data (`VirtualKeyMap`) and are unit tested for letters, digits, numpad, function keys, navigation, modifiers, punctuation/OEM keys, and the `extended` flag. This mirrors the upstream `VirtualKeys` tests.

## Clipboard

`LinuxClipboard` wraps `QClipboard` on the GUI thread and is safe to call from the clipboard worker through queued calls:

- **Text:** `QClipboard::text()` / `setText()` (UTF-8 on the wire).
- **Images:** read `QClipboard::image()` and encode PNG (8-byte signature, ≤ 12 MiB) via `QBuffer`; apply incoming PNG by decoding and `setImage()`. Invalid or oversized images are rejected by `ClipboardRules` before touching the clipboard.
- **Copied files:** read `QClipboard::mimeData()->urls()` for local files (validated by `ClipboardRules`: ≤ 8 files, ≤ 16 MiB each, ≤ 32 MiB total, existing regular files); write with `QMimeData::setUrls()` (`text/uri-list` plus `x-special/gnome-copied-files` where the desktop expects it).
- **Echo suppression:** `ClipboardRules` computes `t:`/`i:`/`f:` SHA-256 signatures; applied remote updates record the signature and a short timestamp window so the local poller does not echo them back.
- Under Wayland, Qt's clipboard is native; under X11 it is the X11 selection (and XWayland bridges it both ways in mixed sessions). No helper tools (`xclip`, `wl-copy`) are required.

Limitations: some desktops only expose clipboard contents while an application is focused; the poller handles empty/denied reads gracefully. Clipboard images are normalized to PNG, so exotic image formats are converted on write.

## System audio

### Capture (`LinuxAudioCapture`)

- Uses libpulse (`pa_simple_new` with `PA_STREAM_RECORD`), targeting the default sink's **monitor** source (`<default-sink>.monitor`, discovered via `pa_context_get_server_info`/`pactl get-default-sink` fallback). PipeWire's PulseAudio compatibility layer (`pipewire-pulse`) implements the same API, so it works on both PulseAudio and PipeWire desktops.
- Requests 48 kHz, signed 16-bit little-endian, 2 channels from libpulse and reads 3840-byte (`AudioRules::kChunkBytes`, 20 ms) chunks on a worker thread. The audio server resamples if the device runs at another rate; `AudioPcmConverter` is available for backends that need conversion in-process.
- Emits one callback per chunk on the capture thread. A capture failure (no server, no monitor, permission denied, timeout) sets `lastError`, returns false from `tryStart`, and the session continues without advertising audio.
- `stop()` signals the read loop to exit and joins the worker; normal teardown completes within one 20 ms read. The host calls it when the session ends and releases the capture object.

### Playback (`LinuxAudioPlayback`)

- libpulse playback stream at 48 kHz/16-bit/stereo driven by a queued writer thread with a bounded software buffer (~500 ms); when full, the oldest chunks are dropped to keep latency bounded, and `addPcm` never blocks the GUI thread.
- Volume 0–100 is applied in software (sample scaling) so mute/unmute is instant and does not touch global mixer state. `volume = 0` writes silence. Start/stop are idempotent and restart cleanly.
- `start()` returns false when no audio server is available; the viewer then shows the one-time unavailable notice. The viewer starts playback lazily on the first valid chunk unless muted and stops it on session close or viewer disposal.

### Desktop notes

- PipeWire is the default audio server on modern distros; the PulseAudio API compatibility layer is provided by `pipewire-pulse`. On systems without it, a plain PulseAudio daemon also works.
- No microphone capture and no controller→host audio (same as the Windows edition).

## Paths and startup

`LinuxPaths` follows the XDG Base Directory specification:

| Data | Path |
|---|---|
| Config (settings, history, verifier) | `$XDG_CONFIG_HOME/drishti-remote` (default `~/.config/drishti-remote`) |
| Logs | `$XDG_STATE_HOME/drishti-remote/logs` (default `~/.local/state/drishti-remote/logs`) |
| Update staging | `$XDG_DATA_HOME/drishti-remote/updates` (default `~/.local/share/drishti-remote/updates`) |
| Received files | `~/Downloads/DrishtiRemote` (XDG download dir via user-dirs when available) |
| Recordings | `~/Videos/DrishtiRemote/Recordings` (XDG videos dir when available) |
| Autostart entry | `~/.config/autostart/drishti-remote.desktop` |

`XdgAutostart` writes a desktop entry with `Type=Application`, `Name=Drishti Remote`, `Exec=<absolute path to DrishtiRemote>`, `X-GNOME-Autostart-enabled=true`, and removes it when the "Start at login" setting is turned off. Failure (read-only home, missing folder) is reported in Settings and never crashes the app.

## Session recordings

Viewer session recording is implemented in the Qt app (`src/app/services/session_recording.*`, `recording_player.*`, `recordings_library.*`, `recording_controller.*`) and needs no Linux-specific capture backend: it saves the remote JPEG frames received over the session rather than capturing the local screen. Files use the cross-platform `.drishtirec` format and live in the XDG videos-based recordings folder above; the app creates the folder on first use. Incomplete `.part` files are removed or renamed atomically when recording stops, and the **Recordings** page lists, plays, and deletes local files without touching the platform layer.

## Window behavior

- `WindowAttention::request(window)` restores a minimized window, calls `activateWindow()`, and sets the X11 `_NET_WM_STATE_DEMANDS_ATTENTION` hint when available. Taskbar flashing is a Windows-only concept.
- `WindowSizing::fitToWorkingArea` uses `QScreen::availableGeometry()` and scales with the screen's device pixel ratio; on small screens the window is maximized.
- No capture exclusion on Linux: the viewer window may appear in local recordings/screenshots (documented limitation). Use a second machine for clean same-account self-tests.

## Packaging integration

- The release tarball ships `DrishtiRemote`, `lib/` (bundled Qt/OpenSSL and other non-system libraries), `share/` (desktop entry + icons), `relay/DrishtiRelay`, `install-desktop-entry.sh`, `uninstall-desktop-entry.sh`.
- `scripts/package.sh` is run by CI: it builds a Release binary, collects non-system libraries with `ldd`, rewrites RUNPATHs to `$ORIGIN/../lib`, and assembles the tarball. The AppImage is built from the same staging tree with `linuxdeploy`-style tooling.
- The dev build is dynamically linked against the distro Qt; do not copy distro Qt libraries into the source tree.

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| "Screen sharing is unavailable on this desktop." (Wayland) | Install/enable `xdg-desktop-portal` plus your desktop's backend (`xdg-desktop-portal-kde`/`-gnome`/`-wlr`), keep PipeWire running, and retry. The portal prompt must be approved. |
| Black or partial capture on Wayland | XWayland root capture only sees X11 windows; use the portal backend (default when `WAYLAND_DISPLAY` is set) or run an X11 session. |
| Remote input does nothing on Wayland | `/dev/uinput` is not writable. Add your user to the `input` group and install the udev rule, then re-login. XTest fallback only reaches X11 apps. |
| Audio button never appears | The host did not enable **Share system audio**, or no audio server/monitor is available. Check `pactl info` and `pactl list short sources` for the default sink's `.monitor` source. |
| "Audio playback is unavailable on this PC." | The controller has no PulseAudio/PipeWire playback server. Check `pactl info`; the rest of the session continues normally. |
| Clipboard images fail | The desktop clipboard does not expose images while unfocused; focus the host app once, or copy text instead. |
| "Start at login" is refused | The home directory or `~/.config/autostart` is not writable. Create it manually or disable the setting. |
| High CPU on 4K multi-monitor | Lower FPS/scale or capture a single monitor in the viewer's display selector; each frame still performs a full synchronous XGetImage on the capture worker. |
| Qt platform plugin errors on startup | The bundled AppImage/tarball must point `QT_QPA_PLATFORM_PLUGIN_PATH` at its own `plugins/` directory (handled by the launch scripts); dev builds use the system Qt. |
