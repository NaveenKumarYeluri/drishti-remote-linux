# Contributing to Drishti Remote — Linux edition

Thanks for helping improve Drishti Remote! The project is an early preview; small, focused contributions are easiest to review and merge.

## Ground rules

- By contributing, you agree your contributions are licensed under **AGPL-3.0-or-later**.
- Be respectful and constructive. Do not test remote-access features against machines you do not own or have explicit permission to control.
- Never commit secrets, personal device IDs from others, personal names/emails, local user paths, or generated certificates.
- Keep the relay model honest: the server must never need or receive plaintext session content, secrets, or screen data.
- Wire compatibility with the Windows edition is a hard requirement. Any protocol change needs documentation (`docs/PROTOCOL.md`) and owner approval.

## Development environment

- **C++20 compiler** (GCC 12+ or Clang 15+), **CMake 3.24+**, **Ninja or Make**.
- **Qt 6.5+**: Core, Gui, Widgets, Network, WebSockets, DBus, Svg, Test. `qt6-multimedia` is optional (audio uses libpulse directly).
- **OpenSSL 3** and **zlib** development headers (zlib is used by the in-app updater's archive extraction); X11/Xtst/Xfixes/Xrandr, PipeWire, libpulse and dbus-1 development headers for the platform layer.
- Arch Linux: `sudo pacman -S --needed base-devel cmake qt6-base qt6-svg qt6-websockets qt6-test openssl`
- Debian/Ubuntu: `sudo apt install build-essential cmake qt6-base-dev qt6-svg-dev libqt6websockets6-dev libssl-dev zlib1g-dev libpulse-dev libpipewire-0.3-dev libx11-dev libxtst-dev libxfixes-dev libxrandr-dev libdbus-1-dev`
- Optional for hardware-gated integration tests: an X11/XWayland display, PipeWire/PulseAudio, `/dev/uinput` access.
- No Node, Rust, .NET or Visual Studio workload is required.

## Build and test

The owner's machine is resource-constrained, so prefer the capped helper script:

```bash
# Build everything (max 2 compile jobs)
scripts/build.sh

# Build + run tests
scripts/build.sh test

# Run the app / relay from the dev build
scripts/build.sh run-app
scripts/build.sh run-server
```

Without the script:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

GitHub Actions is the authoritative full build (`.github/workflows/ci.yml`). Packaging and release builds happen only in CI.

## Commit conventions

Commits should be **small and meaningful**: one feature or bug fix per commit. Do not squash unrelated changes together. Use conventional prefixes:

- `feat(core):`, `feat(app):`, `feat(platform):`, `feat(server):` — new behavior
- `fix(core):`, `fix(app):`, `fix(platform):`, `fix(server):` — bug fixes
- `test(core):` / `test:` — test-only changes
- `build:` — CMake, dependencies, packaging scripts
- `ci:` — GitHub Actions workflows
- `docs:` — documentation and `AGENTS.md`

Commit only after the related build and tests pass. If a commit is intentionally WIP, say so in the commit body. Use the repository identity (`Drishti Contributors`) — never the owner's personal identity.

## Code style

- C++20, 4-space indentation, 120-column soft limit (`.clang-format`).
- Prefer clear names over abbreviations. Keep comments focused on *why*, not *what*.
- Use Qt types in the app/platform layers (`QString`, `QByteArray`, `QImage`); core wire codecs use explicit little-endian helpers and `std::vector<uint8_t>`/`QByteArray` consistently within a file.
- No raw owning pointers: `std::unique_ptr`, Qt parent ownership, or value types. Use `QPointer` for cross-object references that can outlive the target.
- Async networking only: never block the GUI thread. Use signals/slots, `QTimer`, and `QThreadPool`.
- Library code (`core`, `platform`, `server`) must not depend on widgets.
- Security-sensitive parsing must be bounded and reject invalid input (see `docs/PROTOCOL.md` limits).
- XAML-era naming from the Windows edition (e.g. `session_info`) is preserved in JSON; C++ identifiers use camelCase.

## Testing

- Tests use **QtTest** and run headless (`QT_QPA_PLATFORM=offscreen` where a QApplication is needed).
- Put core/protocol tests under `tests/`; service-level integration tests use the fakes (in-memory screen capture, input sink, clipboard, audio) and real loopback TCP/WebSocket servers on free ports.
- Tests must not require a display, real screen capture, audio devices, or admin rights.
- Hardware-dependent Linux tests (real X11 capture/input, PipeWire audio, uinput, portal) are opt-in: check `DRISHTI_LINUX_E2E=1` and skip otherwise.
- Add or update tests for bug fixes when practical. Note manual verification in the PR description if it cannot be automated.
- Use Indian names in test fixtures and sample data (Aarav, Meera, Kabir, Ananya, …).

## Pull requests / patches

1. Fork the repository and create a topic branch.
2. Keep the change scoped to one feature or fix with clear commits.
3. Run the build and tests before opening the PR.
4. Describe what changed, how it was verified (commands, manual steps), and any security implications.
5. Update `AGENTS.md` and `docs/` if architecture, commands, protocol, or status changed.

## Security issues

Do **not** open a public issue for vulnerabilities. Follow [SECURITY.md](SECURITY.md) and use GitHub private security advisories.

## Adding UI

- Follow the QSS theme (`src/app/styles/`) for cards, chips, labels, buttons, and typography. Use the vector icon resources rather than bitmap icons.
- Keep pages inside a `QScrollArea` with consistent margins and maximum width.
- Add new pages by creating a view model (plain `QObject`, signals/slots) plus a widget, then register it in `MainWindow` navigation.
- Ensure new settings validate input, save through `SettingsStore`, and restart hosting only when host options change.
- Every user-visible string that says "Windows" in the Windows edition must say "Linux" (or be platform-neutral) in this edition; update the About page.

## Working with AI agents

`AGENTS.md` is the canonical handoff document. Update it in the same commit as architectural or status changes, and keep the "Notes for the next AI" section accurate. Other AI tooling should read `AGENTS.md`, `docs/ARCHITECTURE.md`, and `docs/PROTOCOL.md` before editing code.
