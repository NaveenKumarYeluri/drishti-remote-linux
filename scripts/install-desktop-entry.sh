#!/usr/bin/env bash
# Installs (or removes) a per-user application-menu entry and icons for an
# extracted DrishtiRemote-linux-x64 bundle.
set -euo pipefail

MODE="${1:-install}"
case "$MODE" in
    install|--uninstall) ;;
    *)
        echo "Usage: $0 [--uninstall]" >&2
        exit 2
        ;;
esac

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"
APP_DESKTOP="$DATA_HOME/applications/drishti-remote.desktop"
ICON_ROOT="$DATA_HOME/icons/hicolor"
APP_BIN="$SCRIPT_DIR/bin/DrishtiRemote"

remove_caches() {
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$DATA_HOME/applications" >/dev/null 2>&1 || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        gtk-update-icon-cache -q -t "$ICON_ROOT" >/dev/null 2>&1 || true
    fi
}

if [[ "$MODE" == "--uninstall" ]]; then
    rm -f "$APP_DESKTOP"
    rm -f "$ICON_ROOT/scalable/apps/drishti-remote.svg"
    for size in 16 24 32 48 64 128 256; do
        rm -f "$ICON_ROOT/${size}x${size}/apps/drishti-remote.png"
    done
    remove_caches
    echo "Removed Drishti Remote desktop entry and icons."
    exit 0
fi

if [[ ! -x "$APP_BIN" ]]; then
    echo "DrishtiRemote was not found at $APP_BIN." >&2
    exit 1
fi
if [[ "$APP_BIN" =~ [[:cntrl:]] ]]; then
    echo "The application path contains control characters and cannot be used in a desktop entry." >&2
    exit 1
fi

SOURCE_DESKTOP="$SCRIPT_DIR/share/applications/drishti-remote.desktop"
if [[ ! -f "$SOURCE_DESKTOP" ]]; then
    echo "The bundle is missing $SOURCE_DESKTOP." >&2
    exit 1
fi

desktop_quote() {
    local value="$1"
    local output="" needs_quotes=0 ch i
    case "$value" in
        *[[:space:]\"\'\\\$\`\>\<\~\|\&\;\(\)\*\?\#]*) needs_quotes=1 ;;
    esac
    if ((needs_quotes)); then
        output='"'
    fi
    for ((i = 0; i < ${#value}; i++)); do
        ch="${value:i:1}"
        if [[ "$ch" == "%" ]]; then
            # Percent starts a desktop-entry field code; a literal percent is doubled.
            output+="%%"
            continue
        fi
        if ((needs_quotes)) && [[ "$ch" == '"' || "$ch" == '\' || "$ch" == '$' || "$ch" == '`' ]]; then
            output+='\'
        fi
        output+="$ch"
    done
    if ((needs_quotes)); then
        output+='"'
    fi
    printf '%s' "$output"
}

QUOTED_BIN="$(desktop_quote "$APP_BIN")"
mkdir -p "$DATA_HOME/applications" "$ICON_ROOT"
TEMP_DESKTOP="$(mktemp "${TMPDIR:-/tmp}/drishti-desktop.XXXXXX")"
trap 'rm -f "$TEMP_DESKTOP"' EXIT

while IFS= read -r line || [[ -n "$line" ]]; do
    case "$line" in
        Exec=*)
            printf 'Exec=%s\n' "$QUOTED_BIN"
            printf 'TryExec=%s\n' "$QUOTED_BIN"
            ;;
        TryExec=*)
            ;;
        Icon=*)
            printf 'Icon=drishti-remote\n'
            ;;
        *)
            printf '%s\n' "$line"
            ;;
    esac
done < "$SOURCE_DESKTOP" > "$TEMP_DESKTOP"
install -m 0644 "$TEMP_DESKTOP" "$APP_DESKTOP"

install -Dm 0644 "$SCRIPT_DIR/share/icons/hicolor/scalable/apps/drishti-remote.svg" \
    "$ICON_ROOT/scalable/apps/drishti-remote.svg"
for size in 16 24 32 48 64 128 256; do
    source_icon="$SCRIPT_DIR/share/icons/hicolor/${size}x${size}/apps/drishti-remote.png"
    if [[ -f "$source_icon" ]]; then
        install -Dm 0644 "$source_icon" "$ICON_ROOT/${size}x${size}/apps/drishti-remote.png"
    fi
done
remove_caches
echo "Installed Drishti Remote desktop entry for $APP_BIN"
