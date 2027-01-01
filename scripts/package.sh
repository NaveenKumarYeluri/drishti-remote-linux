#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

if [[ $# -gt 1 ]]; then
    echo "Usage: $0 [version]" >&2
    exit 1
fi

VERSION="${1:-${DRISHTI_VERSION:-}}"
if [[ -z "$VERSION" ]]; then
    VERSION="$(git describe --tags --exact-match 2>/dev/null || true)"
fi
if [[ -z "$VERSION" ]]; then
    VERSION="$(sed -n 's/^project(DrishtiRemote VERSION \([0-9][0-9.]*\).*/\1/p' CMakeLists.txt | head -n 1)"
fi
VERSION="${VERSION#v}"
if [[ ! "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?(\+[0-9A-Za-z.-]+)?$ ]]; then
    echo "Invalid release version: $VERSION" >&2
    exit 1
fi

BUILD_DIR="${DRISHTI_PACKAGE_BUILD_DIR:-$ROOT_DIR/build}"
DIST_DIR="$ROOT_DIR/dist"
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR"

echo "==> Building Drishti Remote $VERSION..."
cmake -S . -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE=Release \
    -DDRISHTI_BUILD_APP=ON \
    -DDRISHTI_BUILD_SERVER=ON \
    -DDRISHTI_BUILD_TESTS=OFF \
    -DDRISHTI_VERSION="$VERSION"
cmake --build "$BUILD_DIR" -j2

# 1. Package self-contained Relay
RELAY_STAGING="$DIST_DIR/DrishtiRelay-linux-x64"
mkdir -p "$RELAY_STAGING/systemd"
cp "$BUILD_DIR/src/server/DrishtiRelay" "$RELAY_STAGING/DrishtiRelay"
cp deploy/systemd/drishti-relay.service "$RELAY_STAGING/systemd/drishti-relay.service"
cp README.md NOTICE.md LICENSE "$RELAY_STAGING/"
chmod 0755 "$RELAY_STAGING/DrishtiRelay"
./scripts/bundle-runtime.sh "$RELAY_STAGING"
tar -czf "$DIST_DIR/DrishtiRelay-linux-x64.tar.gz" -C "$DIST_DIR" DrishtiRelay-linux-x64
sha256sum "$DIST_DIR/DrishtiRelay-linux-x64.tar.gz" | awk '{print $1}' > "$DIST_DIR/DrishtiRelay-linux-x64.tar.gz.sha256"

# 2. Package self-contained App Bundle
APP_STAGING="$DIST_DIR/DrishtiRemote-linux-x64"
mkdir -p "$APP_STAGING/bin" "$APP_STAGING/relay" "$APP_STAGING/share/applications" "$APP_STAGING/share/icons/hicolor"
cp "$BUILD_DIR/src/app/DrishtiRemote" "$APP_STAGING/bin/DrishtiRemote"
cp "$BUILD_DIR/src/server/DrishtiRelay" "$APP_STAGING/relay/DrishtiRelay"
chmod 0755 "$APP_STAGING/bin/DrishtiRemote" "$APP_STAGING/relay/DrishtiRelay"
cp README.md NOTICE.md LICENSE "$APP_STAGING/"
cp scripts/install-desktop-entry.sh "$APP_STAGING/install-desktop-entry.sh"
chmod 0755 "$APP_STAGING/install-desktop-entry.sh"

sed "s/@VERSION@/${VERSION}/g" deploy/drishti-remote.desktop \
    > "$APP_STAGING/share/applications/drishti-remote.desktop"
install -Dm 0644 assets/branding/drishti-icon.svg \
    "$APP_STAGING/share/icons/hicolor/scalable/apps/drishti-remote.svg"
for size in 16 24 32 48 64 128 256; do
    install -Dm 0644 "assets/branding/drishti-${size}.png" \
        "$APP_STAGING/share/icons/hicolor/${size}x${size}/apps/drishti-remote.png"
done

./scripts/bundle-runtime.sh "$APP_STAGING"

tar -czf "$DIST_DIR/DrishtiRemote-linux-x64.tar.gz" -C "$DIST_DIR" DrishtiRemote-linux-x64
sha256sum "$DIST_DIR/DrishtiRemote-linux-x64.tar.gz" | awk '{print $1}' > "$DIST_DIR/DrishtiRemote-linux-x64.tar.gz.sha256"

# 3. Build AppImage from the same self-contained layout
./scripts/build-appimage.sh "$APP_STAGING" "$DIST_DIR/DrishtiRemote-linux-x64.AppImage" "$VERSION"
sha256sum "$DIST_DIR/DrishtiRemote-linux-x64.AppImage" | awk '{print $1}' > "$DIST_DIR/DrishtiRemote-linux-x64.AppImage.sha256"

echo "==> Packaging complete in $DIST_DIR:"
ls -lh "$DIST_DIR"
