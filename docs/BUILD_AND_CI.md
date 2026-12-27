# Build and CI

Drishti Remote — Linux edition follows one rule: **GitHub Actions is the authoritative builder**. Local builds are for quick feedback only and must stay resource-capped.

## Toolchain

| Component | Minimum | Used in CI |
|---|---|---|
| C++ | C++20 (GCC 12+, Clang 15+) | Ubuntu 24.04 GCC |
| CMake | 3.24 | latest on runner |
| Qt | 6.5 (Core, Gui, Widgets, Network, WebSockets, DBus, Svg, Test) | distro Qt 6 |
| OpenSSL | 3.x | distro OpenSSL 3 |
| Linux headers | X11/Xtst/Xfixes/Xrandr, PipeWire, libpulse, dbus-1 | runner packages |

## Local (capped) builds

`scripts/build.sh` configures a `build/` directory and builds with **2 parallel jobs**, no ccache assumption, and no packaging:

```bash
scripts/build.sh              # configure + build (Debug)
scripts/build.sh test         # build + ctest
scripts/build.sh run-app      # run build/app/DrishtiRemote (dev)
scripts/build.sh run-server   # run build/server/DrishtiRelay (dev)
scripts/build.sh clean        # remove build/
```

Direct commands:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

Test binaries are QtTest executables. They run headless (no display required); set `QT_QPA_PLATFORM=offscreen` when a `QApplication` is created. Hardware-gated tests skip unless `DRISHTI_LINUX_E2E=1`.

Do **not** run `scripts/package.sh`, AppImage tooling, or Docker builds locally on the constrained dev machine — CI does these.

## CI (`.github/workflows/ci.yml`)

Triggered on pushes to `main`, pull requests, and manual dispatch.

1. Checkout, install Qt 6 + OpenSSL + X11/PipeWire/libpulse/dbus dev packages.
2. `cmake` configure (Release), capped build.
3. `ctest` with JUnit XML output; upload the results artifact.
4. Build the relay Docker image and smoke test `GET /healthz` (TCP 47800, plus the UDP port published).
5. Packaging smoke: run `scripts/package.sh --no-appimage` and verify the tarball contains `DrishtiRemote`, `relay/DrishtiRelay`, and `share/drishti-remote.desktop`.

Concurrency cancels superseded runs on the same ref.

## Release (`.github/workflows/release.yml`)

Triggered by tags `v*` and manual dispatch.

1. Build + test (same as CI).
2. Resolve the app version from the tag (`v0.2.0` → `0.2.0`; manual dispatch → `0.1.0-dev`), stamp it into the build (`-DDRISHTI_VERSION=<version>`).
3. Build the desktop app (Release), the relay, and the packaging tree with bundled libraries.
4. Assemble:
   - `DrishtiRemote-linux-x64.tar.gz` (app + `lib/` + `share/` + `relay/` + install scripts) and `.sha256`;
   - `DrishtiRemote-linux-x64.AppImage` and `.sha256`;
   - `DrishtiRelay-linux-x64.tar.gz` (self-contained relay + bundled libs) and `.sha256`.
5. Attach everything to the GitHub release (pre-release when the tag contains a hyphen, e.g. `v0.2.0-preview.1`).

The in-app updater only offers a release that includes **both** the app tarball and its `.sha256`.

## Packaging details (`scripts/package.sh`)

- Builds Release binaries into a staging tree: `DrishtiRemote`, `relay/DrishtiRelay`, `share/applications/drishti-remote.desktop`, `share/icons/hicolor/{16..256}/apps/drishti-remote.png`, `lib/`, and the install/uninstall desktop-entry scripts.
- Copies the non-system dependencies reported by `ldd` (Qt, OpenSSL, xcb/X11 helpers, PipeWire/PulseAudio client libs as needed) into `lib/`, preserving their names, and sets `RUNPATH=$ORIGIN/../lib` (app) / `$ORIGIN/../lib` (relay) with `patchelf`.
- Excludes glibc, libpthread, libdl, librt, libm, and the dynamic loader (never bundle glibc).
- The AppImage step runs only in CI (`linuxdeploy` + `appimagetool`); it reuses the same staged tree and a `.desktop` file.
- `share/` paths follow the XDG menu/icon conventions so `install-desktop-entry.sh` can copy them to `~/.local`.

## Version stamping

`CMakeLists.txt` reads `DRISHTI_VERSION` (default `0.1.0-dev` for local builds) and generates `build_info.h` with the version and git revision. `AppInfo::version()` exposes it to the About page, logs, relay `User-Agent`, and the updater. Release CI passes the tag version; never hand-edit version strings in code.

## Release checklist

1. All tests green locally (capped) and in CI.
2. Update `CHANGELOG` section in the release notes (generated notes plus highlights).
3. Update `docs/ROADMAP.md` and `AGENTS.md` status.
4. Tag `vX.Y.Z` (or `vX.Y.Z-preview.N`) and push the tag.
5. Verify the release assets: tarball + checksum + AppImage + relay archive; download and smoke-run the app tarball and relay in a clean folder.
6. Test the in-app update path on the previous version if feasible.
7. Announce with the protocol compatibility note (Windows edition version tested).

## Troubleshooting

- **CMake cannot find Qt6:** install the distro `qt6-base-dev` (Debian/Ubuntu) or `qt6-base` (Arch); ensure `CMAKE_PREFIX_PATH` includes the Qt install prefix.
- **Missing `Qt6WebSockets`:** install `libqt6websockets6-dev` / `qt6-websockets`.
- **OpenSSL not found:** install `libssl-dev` / `openssl`; CMake needs the `OpenSSL::SSL` and `OpenSSL::Crypto` targets.
- **X11/PipeWire headers missing:** install `libx11-dev libxtst-dev libxfixes-dev libxrandr-dev libpipewire-0.3-dev libpulse-dev libdbus-1-dev`; the platform layer is required for the full build (only the core library can be built without them).
- **Tests fail to start with "could not connect to display":** run with `QT_QPA_PLATFORM=offscreen`; tests that truly need a display are gated by `DRISHTI_LINUX_E2E`.
- **AppImage fails to launch:** check the AppImage's bundled Qt plugins (platform themes, image formats); `QT_DEBUG_PLUGINS=1` shows what is missing.
- **Bundled binary reports missing libraries:** `ldd ./DrishtiRemote | grep "not found"`; the packaging script must include them under `lib/`.
