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

## CI (`.github/workflows/ci.yml`)

Triggered by pushes and pull requests targeting `main` or `master`. The workflow configures a Debug build on Ubuntu 24.04, builds with two jobs, runs CTest, then builds the Alpine relay image and checks `/healthz`.

## Release (`.github/workflows/release.yml`)

Pushing a `v*` tag triggers a Release build and uploads the following archives with SHA-256 files:

- `DrishtiRemote-linux-x64.tar.gz` contains `bin/DrishtiRemote`, `relay/DrishtiRelay`, and a desktop entry under `share/applications/`.
- `DrishtiRelay-linux-x64.tar.gz` contains `DrishtiRelay`.

These archives currently depend on system libraries. The workflow does not stamp the tag version into the binaries or produce an AppImage. Those items and a clean-system release smoke test are pending; see [ROADMAP.md](ROADMAP.md).

## Troubleshooting

- **CMake cannot find Qt6:** install the distro `qt6-base-dev` (Debian/Ubuntu) or `qt6-base` (Arch); ensure `CMAKE_PREFIX_PATH` includes the Qt install prefix.
- **Missing `Qt6WebSockets`:** install `libqt6websockets6-dev` / `qt6-websockets`.
- **OpenSSL not found:** install `libssl-dev` / `openssl`; CMake needs the `OpenSSL::SSL` and `OpenSSL::Crypto` targets.
- **Desktop build dependencies missing:** on Ubuntu 24.04, install `qt6-base-dev qt6-websockets-dev qt6-svg-dev libssl-dev zlib1g-dev libx11-dev libxtst-dev libxfixes-dev libxrandr-dev libpulse-dev` along with `cmake` and `g++`. Disable `DRISHTI_BUILD_APP` for a relay-only build (that build does not need zlib).
- **Tests fail to start with "could not connect to display":** run with `QT_QPA_PLATFORM=offscreen`; tests that truly need a display are gated by `DRISHTI_LINUX_E2E`.
- **Bundled binary reports missing libraries:** `ldd ./DrishtiRemote | grep "not found"`; install the corresponding runtime libraries.
