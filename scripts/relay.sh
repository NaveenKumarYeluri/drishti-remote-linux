#!/usr/bin/env bash
set -e

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
STATE_DIR="$HOME/.local/state/drishti-remote"
PID_FILE="$STATE_DIR/relay.pid"
LOG_FILE="$STATE_DIR/relay.log"
ERR_FILE="$STATE_DIR/relay.err.log"
RELAY_BIN="$ROOT_DIR/build/src/server/DrishtiRelay"

mkdir -p "$STATE_DIR"
ACTION="${1:-foreground}"

case "$ACTION" in
    foreground)
        if [ ! -x "$RELAY_BIN" ]; then
            echo "Relay binary not found at $RELAY_BIN. Run ./scripts/build.sh build first."
            exit 1
        fi
        echo "Starting DrishtiRelay in foreground (http://127.0.0.1:47800)..."
        exec "$RELAY_BIN"
        ;;
    background)
        if [ ! -x "$RELAY_BIN" ]; then
            echo "Relay binary not found at $RELAY_BIN."
            exit 1
        fi
        if [ -f "$PID_FILE" ] && kill -0 "$(cat "$PID_FILE")" 2>/dev/null; then
            echo "Relay is already running with PID $(cat "$PID_FILE")."
            exit 0
        fi
        echo "Starting DrishtiRelay in background..."
        nohup "$RELAY_BIN" >"$LOG_FILE" 2>"$ERR_FILE" &
        echo $! > "$PID_FILE"
        echo "Relay started with PID $(cat "$PID_FILE"). Logs: $LOG_FILE"
        ;;
    stop)
        if [ -f "$PID_FILE" ]; then
            PID="$(cat "$PID_FILE")"
            if kill -0 "$PID" 2>/dev/null; then
                echo "Stopping DrishtiRelay (PID $PID)..."
                kill "$PID"
                rm -f "$PID_FILE"
                echo "Stopped."
            else
                echo "Relay process $PID not running."
                rm -f "$PID_FILE"
            fi
        else
            echo "No relay PID file found."
        fi
        ;;
    status)
        if [ -f "$PID_FILE" ] && kill -0 "$(cat "$PID_FILE")" 2>/dev/null; then
            echo "DrishtiRelay is running (PID $(cat "$PID_FILE"))."
            curl -s http://127.0.0.1:47800/healthz || true
            echo ""
        else
            echo "DrishtiRelay is not running."
        fi
        ;;
    *)
        echo "Usage: $0 {foreground|background|stop|status}"
        exit 1
        ;;
esac
