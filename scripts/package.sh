#!/usr/bin/env bash
set -e

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

VERSION="${2:-0.1.0}"
DIST_DIR="$ROOT_DIR/dist"
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR"

echo "==> Building release binaries..."
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DDRISHTI_BUILD_APP=ON -DDRISHTI_BUILD_SERVER=ON
cmake --build build -j2

# 1. Package Relay
RELAY_STAGING="$DIST_DIR/DrishtiRelay-linux-x64"
mkdir -p "$RELAY_STAGING"
cp build/src/server/DrishtiRelay "$RELAY_STAGING/"
cp README.md NOTICE.md LICENSE "$RELAY_STAGING/"
tar -czf "$DIST_DIR/DrishtiRelay-linux-x64.tar.gz" -C "$DIST_DIR" DrishtiRelay-linux-x64
sha256sum "$DIST_DIR/DrishtiRelay-linux-x64.tar.gz" | awk '{print $1}' > "$DIST_DIR/DrishtiRelay-linux-x64.tar.gz.sha256"

# 2. Package App Bundle
APP_STAGING="$DIST_DIR/DrishtiRemote-linux-x64"
mkdir -p "$APP_STAGING/bin" "$APP_STAGING/relay" "$APP_STAGING/share/applications" "$APP_STAGING/share/icons"
cp build/src/app/DrishtiRemote "$APP_STAGING/bin/"
cp build/src/server/DrishtiRelay "$APP_STAGING/relay/"
cp README.md NOTICE.md LICENSE "$APP_STAGING/"

# Write desktop entry
cat << 'EOF' > "$APP_STAGING/share/applications/drishti-remote.desktop"
[Desktop Entry]
Type=Application
Name=Drishti Remote
Comment=Secure Remote Desktop and Support
Exec=DrishtiRemote
Icon=drishti
Terminal=false
Categories=Network;RemoteAccess;
EOF

tar -czf "$DIST_DIR/DrishtiRemote-linux-x64.tar.gz" -C "$DIST_DIR" DrishtiRemote-linux-x64
sha256sum "$DIST_DIR/DrishtiRemote-linux-x64.tar.gz" | awk '{print $1}' > "$DIST_DIR/DrishtiRemote-linux-x64.tar.gz.sha256"

echo "==> Packaging complete in $DIST_DIR:"
ls -lh "$DIST_DIR"
