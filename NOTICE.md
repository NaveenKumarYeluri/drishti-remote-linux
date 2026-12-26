# Notices and upstream attribution

Drishti Remote — Linux edition is free software licensed under the
**GNU Affero General Public License v3.0 or later (AGPL-3.0-or-later)**.
See [LICENSE](LICENSE) for the full license text.

## Upstream project

The Linux edition is derived from **Drishti Remote** (Windows edition):

- Repository: <https://github.com/NaveenKumarYeluri/drishti-remote>
- License: AGPL-3.0-or-later
- Copyright (C) 2026 Drishti Remote Contributors

The protocol core (`src/DrishtiRemote.Core`), the relay server
(`src/DrishtiRemote.Server`), the Avalonia desktop UI (`src/DrishtiRemote.App`),
the test suite (`tests/DrishtiRemote.Tests`), the brand assets
(`assets/branding`) and the protocol/security documentation are adapted from
that project. The Linux platform layer (`src/DrishtiRemote.Platform.Linux`),
the Linux packaging, scripts, CI workflows and Linux-specific documentation
are new work for this repository and are released under the same license.

Modifications relative to upstream are recorded in the git history (one
focused commit per change) and summarised in [AGENTS.md](AGENTS.md) and
[docs/ROADMAP.md](docs/ROADMAP.md).

## Third-party components

| Component | Use | License |
|---|---|---|
| .NET 11 runtime / SDK | Platform and toolchain | MIT |
| Avalonia 12 | Desktop UI framework | MIT |
| SkiaSharp | Image scaling and JPEG/PNG encoding | MIT |
| xUnit.net v3 (Microsoft Testing Platform) | Tests | Apache-2.0 |
| `Microsoft.Testing.Extensions.TrxReport` | CI test reports | MIT |

Linux system services used at runtime (not bundled): X11 (`libX11`,
`libXtst`, `libXfixes`, `libXrandr`), PipeWire / PulseAudio command-line tools
(`parec`/`paplay` or `pw-cat`/`pw-play`), `wl-clipboard` (`wl-copy`/`wl-paste`)
or X11 clipboard support, and `xdg-desktop-portal` for Wayland screen capture.
All are dynamically loaded or invoked from the host system under their own
licenses.

## Branding

The Drishti Remote name, icon and brand assets originate from the upstream
project and are used under the same AGPL-3.0-or-later license.
