# Build and CI

Drishti Remote — Linux edition follows one rule: **GitHub Actions is the authoritative builder**. Local builds are for quick feedback only and must stay resource-capped.

## Toolchain

| Component | Minimum | Used in CI |
|---|---|---|
| C++ | C++20 (GCC 12+, Clang 15+) | Ubuntu 24.04 GCC |
| CMake | 3.22 | Ubuntu runner |
| Qt | 6.4 (Core, Gui, Widgets, Network, WebSockets, DBus, Svg, Concurrent, Test) | Ubuntu Qt 6.4 |
| OpenSSL | 3.x | distro OpenSSL 3 |
| zlib | 1.x (app/tests only; update archive extraction) | distro zlib |
| Linux headers | X11/Xtst/Xfixes/Xrandr, libpulse | runner packages |
| Packaging tools | patchelf, desktop-file-utils, curl, python3 | Ubuntu runner packages |

## Local (capped) builds

`scripts/build.sh` configures a `build/` directory and builds with **2 parallel jobs**, no ccache assumption, and no packaging:

```bash
scripts/build.sh              # configure + build (Debug)
scripts/build.sh test         # build + ctest
scripts/build.sh run-app      # run build/src/app/DrishtiRemote (dev)
scripts/build.sh run-server   # run build/src/server/DrishtiRelay (dev)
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

## Packaging and release assets

Release packaging is scripted and validated in CI:

- `scripts/package.sh <version>` validates the semantic version (or reads a `v*` tag), configures a Release build with `-DDRISHTI_VERSION=<version>` (stamped into the app, relay `/healthz`, `/api/info`, landing page, and desktop entry), and produces three artifacts plus `.sha256` files under `dist/`.
- `scripts/bundle-runtime.sh` copies the Qt platform/imageformat/iconengine/Wayland plugins and the shared libraries reported by `ldd` into `lib/`, writes `bin/qt.conf`, and rewrites RPATHs with `patchelf` so both the app and relay resolve their bundled Qt/OpenSSL libraries. Host base libraries (glibc, X11/Wayland client, graphics drivers, PulseAudio/PipeWire) are deliberately not bundled. `libpipewire-0.3` is loaded at runtime via `QLibrary` for Wayland portal capture and is intentionally not bundled; only the PipeWire headers are optional at build time (`pkg-config libpipewire-0.3`).
- `scripts/build-appimage.sh` stages an AppDir with `AppRun` from the same bundle and builds `DrishtiRemote-linux-x64.AppImage` with pinned appimagetool `1.9.1` (verified SHA-256, extracted to avoid needing FUSE on runners).
- `scripts/install-desktop-entry.sh` installs the tarball's desktop entry and icons under `$XDG_DATA_HOME` with quoted absolute `Exec=`/`TryExec=` paths and updates desktop/icon caches; `--uninstall` removes them.
- `scripts/smoke-package.sh dist <version>` verifies checksums, archive layout, desktop entry validation/stamping, bundled-library resolution, offscreen startup and version logging for both tarball and AppImage, relay `/healthz` and landing-page version, and desktop entry install/uninstall.

AppImage builds cannot install updates into their read-only mount; the app detects the runtime and directs the user to the release page for manual replacement. Tarball installs keep the verified `Restart and install` flow. Published assets are downloaded without the executable bit, so the AppImage must be made executable (`chmod +x`) before launch.

## CI (`.github/workflows/ci.yml`)

Triggered by pushes and pull requests targeting `main` or `master`. It configures a Debug build on Ubuntu 24.04, builds with two jobs, runs CTest, builds the Alpine relay image and checks `/healthz`, and runs a `package-smoke` job that builds the release tarballs/AppImage and runs `scripts/smoke-package.sh`.

## Release (`.github/workflows/release.yml`)

Pushing a `v*` tag triggers a Release build with the tag version (without the leading `v`), smoke tests the artifacts, and uploads the following files to the GitHub Release (tags containing `-` are marked as prereleases):

- `DrishtiRemote-linux-x64.tar.gz` — self-contained bundle with `bin/DrishtiRemote`, `relay/DrishtiRelay`, `lib/`, `plugins/`, `bin/qt.conf`, desktop entry, icons, and `install-desktop-entry.sh`, plus `.sha256`.
- `DrishtiRemote-linux-x64.AppImage` — single-file app built from the same bundle, plus `.sha256`. In-app installation is disabled for AppImage runs; updates are manual.
- `DrishtiRelay-linux-x64.tar.gz` — self-contained relay with `DrishtiRelay`, `lib/`, `systemd/drishti-relay.service`, and docs, plus `.sha256`.

The `v0.1.0-rc.1` prerelease was published and its downloaded assets re-verified with `scripts/smoke-package.sh`; interactive verification on clean Linux machines remains pending. See [ROADMAP.md](ROADMAP.md).

## Troubleshooting

- **CMake cannot find Qt6:** install the distro `qt6-base-dev` (Debian/Ubuntu) or `qt6-base` (Arch); ensure `CMAKE_PREFIX_PATH` includes the Qt install prefix.
- **Missing `Qt6WebSockets`:** install `libqt6websockets6-dev` / `qt6-websockets`.
- **OpenSSL not found:** install `libssl-dev` / `openssl`; CMake needs the `OpenSSL::SSL` and `OpenSSL::Crypto` targets.
- **Desktop build dependencies missing:** on Ubuntu 24.04, install `qt6-base-dev qt6-websockets-dev qt6-svg-dev libssl-dev zlib1g-dev libx11-dev libxtst-dev libxfixes-dev libxrandr-dev libpulse-dev` along with `cmake` and `g++`. Disable `DRISHTI_BUILD_APP` for a relay-only build (that build does not need zlib).
- **Tests fail to start with "could not connect to display":** run with `QT_QPA_PLATFORM=offscreen`; tests that truly need a display are gated by `DRISHTI_LINUX_E2E`.
- **Packaging cannot find Qt plugins or `patchelf`:** install `patchelf` and Qt base/SVG/Wayland dev packages (or set `QT_PLUGIN_DIR`); `scripts/bundle-runtime.sh` fails loudly if no X11/Wayland platform plugin is available.
- **Bundled binary reports missing libraries:** `ldd ./bin/DrishtiRemote | grep "not found"`; bundled Qt/OpenSSL resolve from `lib/`, while host base libraries (glibc, X11/Wayland client, graphics drivers, PulseAudio/PipeWire) must be installed on the target system.
- **AppImage does not start:** install FUSE, or run `APPIMAGE_EXTRACT_AND_RUN=1 ./DrishtiRemote-linux-x64.AppImage`; **Settings → Updates** offers **Open release page** instead of in-app installation.
