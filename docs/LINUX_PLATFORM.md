# Linux platform layer

This document describes `src/platform` (`drishti_platform`): how Drishti Remote captures the screen, injects input, synchronizes the clipboard, captures/plays audio, and stores data on Linux. For the wire protocol see [PROTOCOL.md](PROTOCOL.md); for the overall design see [ARCHITECTURE.md](ARCHITECTURE.md).

The desktop app uses `X11ScreenCapture` and `X11InputSink` for attended hosting with remote control on X11, falling back to view-only hosting when XTest input is unavailable. On Wayland it uses `PortalScreenCapture` (`xdg-desktop-portal` ScreenCast + PipeWire) and `UinputInputSink` (`/dev/uinput` virtual keyboard and absolute pointer), also falling back to view-only hosting when `/dev/uinput` is not writable. Wayland sessions can connect as controllers with full mouse/keyboard control and remote system-audio playback. PulseAudio capture is wired to the **Share system audio** setting on X11 and Wayland hosts, and playback is wired to the viewer's **Mute/Unmute** control. See [ROADMAP.md](ROADMAP.md) for current status.

## Capability detection

At startup `LinuxSession` reads `XDG_SESSION_TYPE`, `WAYLAND_DISPLAY`, and `DISPLAY` and classifies the session:

| Session | Detection | Preferred backends |
|---|---|---|
| X11 | `XDG_SESSION_TYPE=x11` or only `DISPLAY` set | X11 capture, XTest input, Qt clipboard |
| Wayland | `XDG_SESSION_TYPE=wayland` or `WAYLAND_DISPLAY` set | Portal ScreenCast capture (`xdg-desktop-portal` + PipeWire), uinput keyboard/pointer when `/dev/uinput` is writable, Qt clipboard, libpulse audio |
| Headless | neither display nor compositor | capture/input unavailable; the app stays usable for settings/history and gives a clear error |

`LinuxPlatform::diagnostics()` returns a human-readable summary of the chosen backends and the reason for any unavailable capability. It is logged at startup and shown in About → Environment.

On X11 the host degrades independently: no audio server still allows video-only sessions, and missing XTest still allows view-only hosting. On Wayland the host degrades the same way: if the desktop portal or PipeWire runtime is unavailable, the **Accept connections** checkbox is disabled with a diagnostic and hosting is unavailable; if the portal works but `/dev/uinput` is missing or not writable, sessions fall back to view-only. The portal permission dialog always asks which display to share before hosting starts.

## Screen capture (X11)

`X11ScreenCapture` enumerates connected outputs with XRandR and falls back to root geometry. It checks capture dimensions against the current root before `XGetImage`, and skips the frame if a display change invalidated the rectangle. The optional XFixes cursor is composited before resizing and JPEG encoding. The host skips unchanged frames. Capture and JPEG encoding run on a capture worker thread; Xlib calls are serialized with a mutex after one-time `XInitThreads()`. `HostSessionRunner` re-enumerates `displays()` about every 2 seconds and, when a monitor is added, removed, resized, or rotated, re-sends `session_info` with the updated layout so controllers refresh their display selector and frames continue at the new geometry.

## Screen capture (Wayland)

`PortalScreenCapture` implements the standard ScreenCast handshake with `org.freedesktop.portal.Desktop` over QtDBus:

- Queries `AvailableCursorModes` briefly (falling back to cursor mode 1), then sends `CreateSession` → `SelectSources` (`types=MONITOR`, `multiple=false`, `cursor_mode` 2 when embedded cursor is supported, else 1) → `Start` → `OpenPipeWireRemote`. Requests subscribe to predicted and returned request object paths; responses of 0 proceed, 1 reports cancellation ("Screen sharing permission was cancelled."), and 2 reports an ended session.
- Consumes the returned PipeWire node on a dedicated `pw_thread_loop` via `pw_context_connect_fd` on the portal fd. PipeWire is resolved at runtime through `QLibrary("libpipewire-0.3.so.0")`, so the app still launches when a system has no PipeWire runtime or was built without PipeWire headers; only the headers are needed at build time.
- Negotiates raw `BGRx`/`BGRA`/`RGBx`/`RGBA` video up to 16384×16384, maps buffers (`MemPtr`/`MemFd`), throttles frame copies to about 25 fps, and reuses the same smooth resize, JPEG encode, and frame-hash skipping path as X11. Display metadata uses the portal stream `size`/`position` when provided, otherwise the first frame dimensions.
- `started()` fires after the first captured frame is available; the app then starts `HostService` with the capture backend. `displays()` reports the current portal stream size/position, so the session runner's ~2 second layout poll re-announces `session_info` if the stream geometry changes. `failed(QString)` carries a user-facing reason for portal unavailability, cancellation, timeout (120 s permission waiting, 15 s stream startup), or PipeWire errors, and resets the **Accept connections** checkbox with the message shown on **This PC**. Stopping sharing (or closing the app) closes the portal session and tears down the PipeWire stream. The portal dialog is the OS-level permission boundary.
- `PortalScreenCapture::isSupported()` and `LinuxPlatform::diagnostics()` report missing session bus, Wayland/display session, or PipeWire runtime before offering hosting, so the checkbox is disabled with a clear reason instead of prompting and failing in a loop.

## Input injection

### X11 (`X11InputSink`, full support)

- Mouse move: `XTestFakeMotionEvent` with absolute coordinates computed from the display rectangle and normalized (0..1) values. The pointer is clamped to the display bounds.
- Buttons: `XTestFakeButtonEvent` (1=left, 2=middle, 3=right), press/release; the optional coordinates move first.
- Wheel: `XTestFakeButtonEvent` 4/5 (vertical) and 6/7 (horizontal) repeated `delta/120` times.
- Keys: the wire sends Windows virtual-key codes plus an `extended` flag. `VirtualKeyMap` maps VK → X11 keysym (`XK_*`) and then `XKeysymToKeycode` on the current keyboard mapping. Numpad/`extended` variants map to `KP_*` keysyms (e.g. `VK_RETURN`+extended → `XK_KP_Enter`). Unknown VKs are ignored (logged once at debug level).
- Text: for each Unicode code point, try the keysym (ASCII/Latin-1 direct, otherwise `0x01000000 | codepoint`). If a keycode exists, press/release it (with Shift when the keysym is not in the first level). If not, remap a scratch keycode (`XChangeKeyboardMapping`, one unused keycode) to the keysym, press/release, and restore the mapping. This is the same technique `xdotool` uses and works for any Unicode character.
- All X11 calls are serialized on the input worker; `XSync` flushes after each control message batch.

### Wayland (`UinputInputSink`)

- Opens `/dev/uinput` without root (requires the `uinput` module and write access, granted through the `input` group and `deploy/udev/99-drishti-uinput.rules`). A failure returns a readable diagnostic naming the permission or missing-device problem; the app logs it and hosts view-only sessions instead of failing the whole host.
- Creates two separate virtual devices: a keyboard (all mapped evdev key codes) and an absolute pointer (`ABS_X`/`ABS_Y` 0..65535, `BTN_LEFT`/`BTN_RIGHT`/`BTN_MIDDLE`, `REL_WHEEL`, `INPUT_PROP_POINTER`). Both use `UI_DEV_SETUP`/`UI_DEV_CREATE`, wait briefly for compositor pickup, and are destroyed with `UI_DEV_DESTROY` on teardown.
- Maps Windows VK codes to evdev `KEY_*`/`BTN_*` codes (`evdev_key_map`), including letters, digits, numpad (with the `extended` flag, e.g. Keypad Enter), function keys, navigation, modifiers, punctuation/OEM keys, media keys, and volume controls.
- Pointer coordinates are normalized within the selected display rectangle and mapped into the combined desktop layout reported by `QGuiApplication::screens()` (falling back to the display itself), matching Qt logical geometry. Wheel notches map to `REL_WHEEL` steps of 120.
- `text()` types characters using a US-layout evdev stroke table (`evdevTextStroke`): printable ASCII plus tab/newline/enter. It temporarily lifts and restores a viewer-held Shift when typing literal characters. Characters outside the US layout (including non-ASCII text) are skipped because evdev injection follows the host compositor's active layout and has no input-method/remapping path; full layout-aware remapping is a roadmap item.
- `releaseAll()` releases all tracked keys and mouse buttons on session close, matching the X11 behaviour.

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
- Emits one callback per chunk on the capture thread. A capture failure (no server, no monitor, permission denied, timeout) sets `lastError`, returns false from `tryStart`, and the session continues without advertising audio. Capture always produces PCM; `HostSessionRunner` negotiates IMA ADPCM per controller (packet kind 7) with legacy PCM fallback, and the controller decodes it back to PCM before playback.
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

`XdgAutostart` writes a desktop entry with `Type=Application`, `Name=Drishti Remote`, `Exec=<absolute path to DrishtiRemote>` (double-quoted/escaped per the desktop-entry Exec rules when needed; literal `%` doubled; control characters rejected), `X-GNOME-Autostart-enabled=true`, and removes it when the "Start at login" setting is turned off. Writes use `QSaveFile`; failure (read-only home, missing folder, invalid path) is reported in Settings and never crashes the app. The saved `startWithWindows` setting is only updated when the desktop entry change succeeds.

## Local relay control

**Settings → Local relay server** manages an app-local `DrishtiRelay` process through `LocalRelayManager` and `RelayControlClient`:

- Binary resolution checks `../relay/DrishtiRelay` (release bundle layout `bin/` + `relay/`), `relay/DrishtiRelay`, `../server/DrishtiRelay` (dev build), then `DrishtiRelay` next to the app.
- Starting requires a regular executable file and a writable state folder (`$XDG_STATE_HOME/drishti-remote`, default `~/.local/state/drishti-remote`). The relay's stdout/stderr are appended to `relay.log` / `relay.err.log`, and its PID is written to `relay.pid` and removed on a matching clean exit.
- Each manager generates a random 64-hex control token at startup and passes it to the child only through `DRISHTI_CONTROL_TOKEN`; the token is never logged. Pause/Resume/Stop send `POST /internal/control` to an HTTP loopback URL (`127.0.0.1`/`localhost`/`::1` on the configured port, default `47800`). Non-loopback URLs, query/fragment URLs, redirects, bad tokens, and non-200 responses are rejected.
- Stop requests `shutdown` over the control endpoint and falls back to `terminate` then `kill` if the child does not exit; `MainWindow` calls `shutdownNow()` on app exit.

## Application logs and diagnostics

`AppLog`/`RotatingLogWriter` write sanitized, single-line UTC logs under `$XDG_STATE_HOME/drishti-remote/logs` (default `~/.local/state/drishti-remote/logs`), rotating at 512 KiB with at most 5 files. `LinuxPlatform::diagnostics()` is logged at startup and shown in About → Environment. Settings → **Diagnostics & logs** opens the folder and exports a combined report. Operational metadata only: never passwords, one-time codes, SRP values, clipboard/chat/screen contents, or file bytes.

## Session recordings

Viewer session recording is implemented in the Qt app (`src/app/services/session_recording.*`, `recording_player.*`, `recordings_library.*`, `recording_controller.*`) and needs no Linux-specific capture backend: it saves the remote JPEG frames received over the session rather than capturing the local screen. Files use the cross-platform `.drishtirec` format and live in the XDG videos-based recordings folder above; the app creates the folder on first use. Incomplete `.part` files are removed or renamed atomically when recording stops, and the **Recordings** page lists, plays, and deletes local files without touching the platform layer.

## Window behavior

- `WindowAttention::request(window)` restores a minimized window, calls `activateWindow()`, and sets the X11 `_NET_WM_STATE_DEMANDS_ATTENTION` hint when available. Taskbar flashing is a Windows-only concept.
- `WindowSizing::fitToWorkingArea` uses `QScreen::availableGeometry()` and scales with the screen's device pixel ratio; on small screens the window is maximized.
- No capture exclusion on Linux: the viewer window may appear in local recordings/screenshots (documented limitation). Use a second machine for clean same-account self-tests.

## Packaging integration

- GitHub release assets are built by `scripts/package.sh` in CI and stamp the release version into the app, relay responses/landing page, and desktop entry:
  - `DrishtiRemote-linux-x64.tar.gz` contains `bin/DrishtiRemote`, `bin/qt.conf`, `relay/DrishtiRelay`, `lib/`, `plugins/`, `share/applications/drishti-remote.desktop`, `share/icons/hicolor/{16..256,scalable}`, and `install-desktop-entry.sh`, plus docs and a `.sha256` file.
  - `DrishtiRemote-linux-x64.AppImage` is built from the same layout with an `AppRun` that sets `APPDIR`, `QT_PLUGIN_PATH`, and `QT_QPA_PLATFORM_PLUGIN_PATH`, plus a `.sha256` file.
  - `DrishtiRelay-linux-x64.tar.gz` contains self-contained `DrishtiRelay` + `lib/`, `systemd/drishti-relay.service`, docs, and a `.sha256` file.
- `scripts/bundle-runtime.sh` copies Qt plugins (XCB/XWayland, Wayland when installed, offscreen, image formats, SVG icon engine, XCB GL integrations) and shared libraries from `ldd` into `lib/`, writes `bin/qt.conf`, and rewrites RPATHs with `patchelf`. Qt/OpenSSL and related libraries are bundled; glibc, graphics/X11/Wayland client, audio server, PipeWire runtime, and other base host libraries come from the system. `libpipewire-0.3` is loaded dynamically at runtime for Wayland portal capture and is intentionally not bundled.
- `scripts/install-desktop-entry.sh` installs the application-menu entry with a quoted absolute `Exec=`/`TryExec=`, installs SVG/PNG icons into `$XDG_DATA_HOME/icons/hicolor`, refreshes desktop/icon caches when available, and supports `--uninstall`. `DrishtiRemote` sets its desktop file name to `drishti-remote` so window/compositor association matches the entry. AppImage builds carry the desktop entry and `.DirIcon` for AppImage integration tools.
- The app updater still consumes the release tarball and verifies SHA-256. For AppImage runs (`APPIMAGE` or AppImage mount path detected), Settings labels the action **Open release page** and `UpdateService::restartAndInstall` refuses in-app installation with a clear manual-update message because the AppImage mount is read-only; download and replace the AppImage manually. Tarball installs keep `Restart and install`.
- The dev build is dynamically linked against the distro Qt; do not copy distro Qt libraries into the source tree.

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| Hosting unavailable on Wayland | The system `xdg-desktop-portal` ScreenCast service, a reachable session bus, or the PipeWire runtime (`libpipewire-0.3.so.0`) is missing, or the app was built without PipeWire headers. Install `xdg-desktop-portal` and PipeWire for your desktop; About → Environment logs the reason. |
| Wayland host sessions are view-only | `/dev/uinput` is missing or not writable. Load the `uinput` module, install `deploy/udev/99-drishti-uinput.rules`, and add your user to the `input` group (log out/in after the group change). |
| Portal permission dialog does not appear or sharing never starts | Another modal dialog or a cancelled prompt can block the portal; check the **This PC** status text and logs. A missing portal backend for your compositor (for example some minimal window managers) prevents capture. |
| Text does not match on a Wayland host | uinput injects key codes interpreted by the host compositor's active layout; the built-in text stroke table assumes US layout and skips non-ASCII/unmapped characters. |
| Black or partial capture from XWayland | On an X11 session, capture is limited to what the X server exposes. On Wayland, capture is limited to the display the user selected in the portal dialog. |
| Audio button never appears | The host did not enable **Share system audio**, or no audio server/monitor is available. Check `pactl info` and `pactl list short sources` for the default sink's `.monitor` source. |
| "Audio playback is unavailable on this PC." | The controller has no PulseAudio/PipeWire playback server. Check `pactl info`; the rest of the session continues normally. |
| Clipboard images fail | The desktop clipboard does not expose images while unfocused; focus the host app once, or copy text instead. |
| "Start at login" is refused | The home directory or `~/.config/autostart` is not writable, or the app path is invalid. Create the folder with write access or disable the setting. |
| Local relay will not start | The relay binary is missing/not executable, the state folder is unwritable, or port `47800` is already in use. Check the error text and `~/.local/state/drishti-remote/relay.err.log`. |
| High CPU on 4K multi-monitor | Lower FPS/scale or capture a single monitor in the viewer's display selector; each frame still performs a full synchronous XGetImage on the capture worker. |
| Qt platform plugin errors on startup | Tarballs and AppImages bundle Qt plugins and libraries under `plugins/` and `lib/`; run the bundled binary directly (not a copied executable outside its folder) and check `ldd bin/DrishtiRemote`. Dev builds use the system Qt, so install the distro Qt platform packages (XCB/Wayland) there. |
