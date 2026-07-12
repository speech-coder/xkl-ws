#!/usr/bin/env bash
# Starts the local S2 S3-compatible dev server for xkl-ws.
# Credentials/bucket here must match custom_config.s3 in config/config.yaml.
# Override any of these by exporting them before running this script, e.g.:
#   S2_SERVER_ROOT=/somewhere/else ./scripts/start-s2-server.sh
set -euo pipefail

S2_SERVER_USER="${S2_SERVER_USER:-devkey}"
S2_SERVER_PASSWORD="${S2_SERVER_PASSWORD:-devsecret123}"
S2_SERVER_BUCKETS="${S2_SERVER_BUCKETS:-xkl-dev}"
S2_SERVER_ROOT="${S2_SERVER_ROOT:-/mnt/d/Officina/data}"
S2_BIN="${S2_BIN:-$HOME/go/bin/s2-server}"
LOG_FILE="${LOG_FILE:-/tmp/s2-server.log}"

if [ ! -x "$S2_BIN" ]; then
    echo "s2-server not found at $S2_BIN" >&2
    echo "Install it with: go install github.com/mojatter/s2/cmd/s2-server@latest" >&2
    exit 1
fi

if pgrep -x s2-server > /dev/null; then
    echo "s2-server is already running (pid $(pgrep -x s2-server))"
    exit 0
fi

mkdir -p "$S2_SERVER_ROOT"

S2_SERVER_USER="$S2_SERVER_USER" \
S2_SERVER_PASSWORD="$S2_SERVER_PASSWORD" \
S2_SERVER_BUCKETS="$S2_SERVER_BUCKETS" \
S2_SERVER_ROOT="$S2_SERVER_ROOT" \
    nohup "$S2_BIN" > "$LOG_FILE" 2>&1 &
disown

sleep 1
if pgrep -x s2-server > /dev/null; then
    echo "s2-server started (pid $(pgrep -x s2-server))"
    echo "  S3 API:      http://localhost:9000  (bucket: $S2_SERVER_BUCKETS)"
    echo "  Web console: http://localhost:9001"
    echo "  Data root:   $S2_SERVER_ROOT"
    echo "  Log:         $LOG_FILE"
else
    echo "s2-server failed to start - check $LOG_FILE" >&2
    exit 1
fi
