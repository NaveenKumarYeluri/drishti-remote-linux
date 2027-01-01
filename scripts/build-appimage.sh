#!/usr/bin/env bash
# Builds an AppImage from a self-contained DrishtiRemote-linux-x64 bundle.
set -euo pipefail

if [[ $# -lt 2 || $# -gt 3 ]]; then
    echo "Usage: $0 <bundle-directory> <output.AppImage> [version]" >&2
    exit 1
fi

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SOURCE_DIR="$(cd "$1" && pwd)"
OUTPUT_DIR="$(cd "$(dirname "$2")" && pwd)"
OUTPUT="$OUTPUT_DIR/$(basename "$2")"
VERSION="${3:-0.1.0}"
APPIMAGETOOL_VERSION="1.9.1"
APPIMAGETOOL_SHA256="ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0"
APPIMAGETOOL_URL="https://github.com/AppImage/appimagetool/releases/download/${APPIMAGETOOL_VERSION}/appimagetool-x86_64.AppImage"

if [[ ! -x "$SOURCE_DIR/bin/DrishtiRemote" || ! -f "$SOURCE_DIR/bin/qt.conf" || ! -d "$SOURCE_DIR/lib" ]]; then
    echo "The source bundle is not self-contained: $SOURCE_DIR" >&2
    exit 1
fi

WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/drishti-appimage.XXXXXX")"
trap 'rm -rf "$WORK_DIR"' EXIT
APPDIR="$WORK_DIR/DrishtiRemote.AppDir"
mkdir -p "$APPDIR"
cp -a "$SOURCE_DIR"/. "$APPDIR"/
rm -f "$APPDIR/install-desktop-entry.sh"

# AppImage tools expect the desktop entry and matching icon at the AppDir root.
cp "$APPDIR/share/applications/drishti-remote.desktop" "$APPDIR/drishti-remote.desktop"
cp "$APPDIR/share/icons/hicolor/256x256/apps/drishti-remote.png" "$APPDIR/drishti-remote.png"

cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$(readlink -f -- "$0")")" && pwd)"
export APPDIR="${APPDIR:-$HERE}"
export QT_PLUGIN_PATH="$HERE/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="$HERE/plugins/platforms"
exec "$HERE/bin/DrishtiRemote" "$@"
EOF
chmod 0755 "$APPDIR/AppRun"

TOOL="${APPIMAGETOOL:-}"
if [[ -z "$TOOL" ]]; then
    CACHE_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/drishti-remote"
    TOOL="$CACHE_DIR/appimagetool-${APPIMAGETOOL_VERSION}-x86_64.AppImage"
    mkdir -p "$CACHE_DIR"
    if [[ ! -f "$TOOL" ]]; then
        echo "==> Downloading appimagetool ${APPIMAGETOOL_VERSION}..."
        curl --fail --location --retry 3 --silent --show-error -o "$TOOL.tmp" "$APPIMAGETOOL_URL"
        printf '%s  %s\n' "$APPIMAGETOOL_SHA256" "$TOOL.tmp" | sha256sum --check --status -
        mv "$TOOL.tmp" "$TOOL"
    fi
    if ! printf '%s  %s\n' "$APPIMAGETOOL_SHA256" "$TOOL" | sha256sum --check --status -; then
        echo "Cached appimagetool failed SHA-256 verification; remove $TOOL and retry." >&2
        exit 1
    fi
fi
chmod 0755 "$TOOL"

# Extract the tool instead of relying on FUSE, which is unavailable on most CI runners.
TOOL_DIR="$WORK_DIR/tool"
mkdir -p "$TOOL_DIR"
(
    cd "$TOOL_DIR"
    "$TOOL" --appimage-extract >/dev/null
)
TOOL_RUN="$TOOL_DIR/squashfs-root/AppRun"
if [[ ! -x "$TOOL_RUN" ]]; then
    echo "appimagetool extraction did not produce AppRun." >&2
    exit 1
fi

rm -f "$OUTPUT"
echo "==> Building AppImage ${VERSION}..."
ARCH=x86_64 VERSION="$VERSION" "$TOOL_RUN" --no-appstream "$APPDIR" "$OUTPUT"
chmod 0755 "$OUTPUT"
