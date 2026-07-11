#!/usr/bin/env bash
# Stops the local S2 dev server. Uses -x (exact process name) rather than
# -f (which matches full command lines, including whatever shell command
# you used to invoke it - a real trap encountered while building this).
set -euo pipefail

if pgrep -x s2-server > /dev/null; then
    pkill -x s2-server
    echo "s2-server stopped"
else
    echo "s2-server is not running"
fi
