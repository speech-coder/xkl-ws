#!/usr/bin/env bash
# Stops xkl-ws. Uses -x (exact process name), not -f,
# which can match the invoking shell command itself.
set -euo pipefail

if pgrep -x xkl-ws > /dev/null; then
    pkill -x xkl-ws
    echo "xkl-ws stopped"
else
    echo "xkl-ws is not running"
fi
