#!/usr/bin/env bash
# Builds (if needed) and starts xkl-ws.
# Set SKIP_BUILD=1 to skip the build step and just (re)start the existing
# binary. BUILD_DIR and LOG_FILE are overridable the same way.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO_ROOT"  # xkl-ws loads config/config.yaml via a path relative to CWD

BUILD_DIR="${BUILD_DIR:-build}"
BINARY="$BUILD_DIR/xkl-ws"
LOG_FILE="${LOG_FILE:-/tmp/xkl-ws.log}"

if pgrep -x xkl-ws > /dev/null; then
    echo "xkl-ws is already running (pid $(pgrep -x xkl-ws))"
    exit 0
fi

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    if [ ! -d "$BUILD_DIR" ]; then
        cmake -S . -B "$BUILD_DIR"
    fi
    cmake --build "$BUILD_DIR" -j
fi

if [ ! -x "$BINARY" ]; then
    echo "$BINARY not found - run without SKIP_BUILD=1 first" >&2
    exit 1
fi

if ! curl -s -o /dev/null --max-time 1 http://localhost:9000/ 2>/dev/null; then
    echo "warning: s2-server doesn't seem reachable on :9000 - waveform state reads/writes will fail" >&2
    echo "  start it with: ./scripts/start-s2-server.sh" >&2
fi

nohup "$BINARY" > "$LOG_FILE" 2>&1 &
disown

sleep 1
if pgrep -x xkl-ws > /dev/null; then
    echo "xkl-ws started (pid $(pgrep -x xkl-ws))"
    echo "  API:  http://localhost:3000  (port set in config/config.yaml)"
    echo "  Log:  $LOG_FILE"
else
    echo "xkl-ws failed to start - check $LOG_FILE" >&2
    exit 1
fi
