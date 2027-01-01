#!/usr/bin/env bash
# Validates release archives, checksums, desktop integration, version stamping,
# bundled runtime libraries, and headless startup of the app, AppImage, and relay.
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 ]]; then
    echo "Usage: $0 <dist-directory> [expected-version]" >&2
    exit 1
fi

DIST_DIR="$(cd "$1" && pwd)"
EXPECTED_VERSION="${2:-}"
APP_TAR="$DIST_DIR/DrishtiRemote-linux-x64.tar.gz"
APP_CHECKSUM="$APP_TAR.sha256"
RELAY_TAR="$DIST_DIR/DrishtiRelay-linux-x64.tar.gz"
RELAY_CHECKSUM="$RELAY_TAR.sha256"
APPIMAGE="$DIST_DIR/DrishtiRemote-linux-x64.AppImage"
APPIMAGE_CHECKSUM="$APPIMAGE.sha256"

for file in "$APP_TAR" "$APP_CHECKSUM" "$RELAY_TAR" "$RELAY_CHECKSUM" \
    "$APPIMAGE" "$APPIMAGE_CHECKSUM"; do
    if [[ ! -f "$file" ]]; then
        echo "Missing release artifact: $file" >&2
        exit 1
    fi
done

verify_checksum() {
    local artifact="$1"
    local checksum_file="$2"
    local expected actual
    expected="$(tr -d '[:space:]' < "$checksum_file")"
    actual="$(sha256sum "$artifact" | awk '{print $1}')"
    if [[ ${#expected} -ne 64 || "$expected" != "$actual" ]]; then
        echo "Checksum mismatch for $artifact" >&2
        exit 1
    fi
}
verify_checksum "$APP_TAR" "$APP_CHECKSUM"
verify_checksum "$RELAY_TAR" "$RELAY_CHECKSUM"
verify_checksum "$APPIMAGE" "$APPIMAGE_CHECKSUM"

WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/drishti-smoke.XXXXXX")"
RELAY_PID=""
cleanup() {
    if [[ -n "$RELAY_PID" ]]; then
        kill "$RELAY_PID" 2>/dev/null || true
        wait "$RELAY_PID" 2>/dev/null || true
    fi
    rm -rf "$WORK_DIR"
}
trap cleanup EXIT

mkdir -p "$WORK_DIR/app dir" "$WORK_DIR/relay"
tar -xzf "$APP_TAR" -C "$WORK_DIR/app dir"
tar -xzf "$RELAY_TAR" -C "$WORK_DIR/relay"
BUNDLE="$WORK_DIR/app dir/DrishtiRemote-linux-x64"
RELAY_BUNDLE="$WORK_DIR/relay/DrishtiRelay-linux-x64"
RELAY_BIN="$RELAY_BUNDLE/DrishtiRelay"

for path in \
    "$BUNDLE/bin/DrishtiRemote" \
    "$BUNDLE/bin/qt.conf" \
    "$BUNDLE/relay/DrishtiRelay" \
    "$BUNDLE/lib/libQt6Core.so.6" \
    "$BUNDLE/plugins/platforms/libqxcb.so" \
    "$BUNDLE/share/applications/drishti-remote.desktop" \
    "$BUNDLE/share/icons/hicolor/256x256/apps/drishti-remote.png" \
    "$BUNDLE/share/icons/hicolor/scalable/apps/drishti-remote.svg" \
    "$BUNDLE/install-desktop-entry.sh" \
    "$RELAY_BIN" \
    "$RELAY_BUNDLE/lib/libQt6Core.so.6" \
    "$RELAY_BUNDLE/systemd/drishti-relay.service"; do
    if [[ ! -e "$path" ]]; then
        echo "Release archive is missing $path" >&2
        exit 1
    fi
done
for executable in "$BUNDLE/bin/DrishtiRemote" "$BUNDLE/relay/DrishtiRelay" \
    "$BUNDLE/install-desktop-entry.sh" "$RELAY_BIN"; do
    if [[ ! -x "$executable" ]]; then
        echo "Release file is not executable: $executable" >&2
        exit 1
    fi
done

grep -q '@VERSION@' "$BUNDLE/share/applications/drishti-remote.desktop" && {
    echo "Desktop entry still has an unstamped version placeholder." >&2
    exit 1
}
if [[ -n "$EXPECTED_VERSION" ]]; then
    grep -qF "X-DrishtiRemote-Version=$EXPECTED_VERSION" \
        "$BUNDLE/share/applications/drishti-remote.desktop" || {
        echo "Desktop entry version was not stamped as $EXPECTED_VERSION." >&2
        exit 1
    }
fi
if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "$BUNDLE/share/applications/drishti-remote.desktop"
fi

check_bundled_elf() {
    local elf="$1"
    local output
    if ! output="$(ldd "$elf" 2>&1)"; then
        echo "Could not inspect bundled executable: $elf" >&2
        printf '%s\n' "$output" >&2
        exit 1
    fi
    if grep -q 'not found' <<<"$output"; then
        echo "Bundled executable has unresolved libraries: $elf" >&2
        printf '%s\n' "$output" >&2
        exit 1
    fi
}
loads_bundled_qt() {
    local elf="$1" lib_dir="$2" line="" path="" resolved=""
    while IFS= read -r line; do
        if [[ "$line" != *libQt6Core.so* || "$line" != *"=>"* ]]; then
            continue
        fi
        path="${line#*=> }"
        if [[ "$path" =~ ^(.+)[[:space:]]+\(0x[0-9a-fA-F]+\)$ ]]; then
            path="${BASH_REMATCH[1]}"
        fi
        resolved="$(readlink -f -- "$path" 2>/dev/null || true)"
        if [[ "$(dirname -- "$resolved")" == "$lib_dir" ]]; then
            return 0
        fi
    done < <(ldd "$elf" 2>/dev/null || true)
    return 1
}
check_bundled_elf "$BUNDLE/bin/DrishtiRemote"
check_bundled_elf "$BUNDLE/relay/DrishtiRelay"
check_bundled_elf "$RELAY_BIN"
loads_bundled_qt "$BUNDLE/bin/DrishtiRemote" "$BUNDLE/lib" || {
    echo "Bundled app does not resolve Qt from its own lib folder." >&2
    exit 1
}
loads_bundled_qt "$BUNDLE/relay/DrishtiRelay" "$BUNDLE/lib" || {
    echo "Bundled relay does not resolve Qt from its own lib folder." >&2
    exit 1
}
loads_bundled_qt "$RELAY_BIN" "$RELAY_BUNDLE/lib" || {
    echo "Release relay does not resolve Qt from its own lib folder." >&2
    exit 1
}

stop_process_group() {
    local pid="$1"
    kill -TERM -- "-$pid" 2>/dev/null || true
    for _ in $(seq 1 20); do
        if ! kill -0 "$pid" 2>/dev/null; then
            break
        fi
        sleep 0.1
    done
    kill -KILL -- "-$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
}

run_startup_check() {
    local home_dir="$1"
    shift
    rm -rf "$home_dir"
    mkdir -p "$home_dir/tmp"
    local log_file="$home_dir/.local/state/drishti-remote/logs/drishti.log"
    # Start in a new session so an AppImage's runtime and its AppRun child can be
    # terminated together instead of leaving an orphaned GUI process behind.
    setsid env -u DISPLAY -u WAYLAND_DISPLAY -u XDG_CONFIG_HOME -u XDG_DATA_HOME -u XDG_STATE_HOME \
        HOME="$home_dir" TMPDIR="$home_dir/tmp" QT_QPA_PLATFORM=offscreen APPIMAGE_EXTRACT_AND_RUN=1 "$@" \
        >"$home_dir/startup.out" 2>&1 &
    local pid=$!
    local deadline=$((SECONDS + 10))
    while (( SECONDS < deadline )); do
        if ! kill -0 "$pid" 2>/dev/null; then
            wait "$pid" 2>/dev/null || true
            echo "Packaged app exited during startup." >&2
            cat "$home_dir/startup.out" >&2 || true
            exit 1
        fi
        if [[ -f "$log_file" ]]; then
            if [[ -z "$EXPECTED_VERSION" ]] \
                || grep -qF "Drishti Remote $EXPECTED_VERSION starting" "$log_file"; then
                break
            fi
        fi
        sleep 0.2
    done
    sleep 1
    if ! kill -0 "$pid" 2>/dev/null; then
        wait "$pid" 2>/dev/null || true
        echo "Packaged app did not stay running under offscreen QPA." >&2
        cat "$home_dir/startup.out" >&2 || true
        exit 1
    fi
    if [[ ! -f "$log_file" ]]; then
        stop_process_group "$pid"
        echo "Packaged app did not write its startup log." >&2
        cat "$home_dir/startup.out" >&2 || true
        exit 1
    fi
    if [[ -n "$EXPECTED_VERSION" ]] \
        && ! grep -qF "Drishti Remote $EXPECTED_VERSION starting" "$log_file"; then
        stop_process_group "$pid"
        echo "Packaged app did not report version $EXPECTED_VERSION." >&2
        cat "$log_file" >&2
        exit 1
    fi
    stop_process_group "$pid"
}

run_startup_check "$WORK_DIR/home-tarball" "$BUNDLE/bin/DrishtiRemote"
run_startup_check "$WORK_DIR/home-appimage" "$APPIMAGE"

# Run the self-contained relay and verify its health endpoint and stamped version.
if ! command -v python3 >/dev/null 2>&1; then
    echo "python3 is required to pick a loopback port for the relay smoke test." >&2
    exit 1
fi
RELAY_PORT="$(python3 - <<'PY'
import socket
s = socket.socket()
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
)"
DRISHTI_URLS="http://127.0.0.1:$RELAY_PORT" DRISHTI_UDP_PORT=0 \
    "$RELAY_BIN" >"$WORK_DIR/relay-smoke.out" 2>&1 &
RELAY_PID=$!
HEALTH=""
for _ in $(seq 1 50); do
    if HEALTH="$(curl --fail --silent --show-error --max-time 2 \
        "http://127.0.0.1:$RELAY_PORT/healthz" 2>/dev/null)"; then
        break
    fi
    if ! kill -0 "$RELAY_PID" 2>/dev/null; then
        echo "Packaged relay exited during startup." >&2
        cat "$WORK_DIR/relay-smoke.out" >&2 || true
        exit 1
    fi
    sleep 0.1
done
if [[ -z "$HEALTH" ]]; then
    echo "Packaged relay did not answer /healthz." >&2
    cat "$WORK_DIR/relay-smoke.out" >&2 || true
    exit 1
fi
grep -qF '"service":"drishti-relay"' <<<"$HEALTH" || {
    echo "Packaged relay health response was unexpected: $HEALTH" >&2
    exit 1
}
if [[ -n "$EXPECTED_VERSION" ]]; then
    grep -qF "\"version\":\"$EXPECTED_VERSION\"" <<<"$HEALTH" || {
        echo "Packaged relay version was not stamped as $EXPECTED_VERSION: $HEALTH" >&2
        exit 1
    }
    LANDING="$(curl --fail --silent --show-error --max-time 2 "http://127.0.0.1:$RELAY_PORT/")" || {
        echo "Packaged relay landing page was unavailable." >&2
        exit 1
    }
    grep -qF "v$EXPECTED_VERSION" <<<"$LANDING" || {
        echo "Packaged relay landing page was not stamped as $EXPECTED_VERSION." >&2
        exit 1
    }
    if grep -qF '%VERSION%' <<<"$LANDING"; then
        echo "Packaged relay landing page still contains the version placeholder." >&2
        exit 1
    fi
fi
kill "$RELAY_PID" 2>/dev/null || true
wait "$RELAY_PID" 2>/dev/null || true
RELAY_PID=""

DESKTOP_HOME="$WORK_DIR/desktop-home"
mkdir -p "$DESKTOP_HOME"
env -u XDG_DATA_HOME HOME="$DESKTOP_HOME" "$BUNDLE/install-desktop-entry.sh" >/dev/null
DESKTOP_FILE="$DESKTOP_HOME/.local/share/applications/drishti-remote.desktop"
[[ -f "$DESKTOP_FILE" ]] || { echo "Desktop entry was not installed." >&2; exit 1; }
grep -qF "$BUNDLE/bin/DrishtiRemote" "$DESKTOP_FILE" || {
    echo "Installed desktop entry does not reference the bundle executable." >&2
    exit 1
}
[[ -f "$DESKTOP_HOME/.local/share/icons/hicolor/256x256/apps/drishti-remote.png" ]] || {
    echo "Desktop icons were not installed." >&2
    exit 1
}
if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "$DESKTOP_FILE"
fi
env -u XDG_DATA_HOME HOME="$DESKTOP_HOME" "$BUNDLE/install-desktop-entry.sh" --uninstall >/dev/null
if [[ -e "$DESKTOP_FILE" ]]; then
    echo "Desktop entry was not removed by --uninstall." >&2
    exit 1
fi

echo "Package smoke test passed."
