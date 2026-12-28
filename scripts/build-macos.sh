#!/usr/bin/env bash
#
# Builds xkl-ws on macOS and checks that it runs. A first attempt: it is meant to be run on a Mac,
# once, by a person, who then sends back the log it writes.
#
# What you need first
#   - macOS 15 or later, Intel or Apple Silicon (the script says which it is).
#   - The Xcode command line tools:   xcode-select --install     (a window opens; wait for it)
#   - Homebrew, from https://brew.sh (the script stops and says so if `brew` is not found).
#
# How to run it (from a Terminal window, in a copy of this repository)
#     git clone https://github.com/speech-coder/xkl-ws.git && cd xkl-ws
#     ./scripts/build-macos.sh
#
# It takes a while (Homebrew builds or downloads Drogon and Arrow: 5 to 30 minutes, then the build
# itself, a few minutes). It does not use sudo and changes nothing outside Homebrew's own folders,
# this repository's `build-macos/` folder and /tmp.
#
# Where it writes
#     build-macos.log      in this repository: everything below, plus what each step printed.
# Send that file back whatever happens; a failed step is the most useful result. The script goes on
# after a failure where it can (a missing package does not stop it from reporting what else is
# wrong), and ends with a summary of each step: ok, FAILED or skipped.
#
# What it checks, in order
#   1 the machine           (system, chip, compiler, cmake)
#   2 the dependencies      brew install: cmake drogon yaml-cpp curl openssl@3 jsoncpp libsoxr apache-arrow
#                           (the formula names are my best knowledge, not yet verified: if one is
#                           wrong, the log says which)
#   3 configure             cmake, with Homebrew's prefix on the search path
#   4 build                 the service, xkl-ws, only
#   5 start it              on 127.0.0.1:3911, so it cannot clash with a running copy on :3000
#   6 ask it                /health, then a spectral slice of a 1-second tone this script writes
#                           (needs python3, which comes with the command line tools)
#   7 stop it
#
# What it does not check: the numeric regression gate (tests/run-all.sh uses Linux's `nproc`) and the
# S3 storage the service can talk to (not needed for analysis; a warning about it is expected).
set -u

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO" || exit 1
LOG="$REPO/build-macos.log"
BUILD="$REPO/build-macos"
PORT=3911
SUMMARY=()

: > "$LOG"
say() { printf '%s\n' "$*" | tee -a "$LOG"; }
# step NAME CMD...: run CMD with its output going to the log (and a short tail to the screen).
step() {
    local name="$1"; shift
    say ""
    say "=== $name ==="
    say "\$ $*"
    "$@" >>"$LOG" 2>&1
    local rc=$?
    if [ "$rc" -eq 0 ]; then
        say "ok"
        SUMMARY+=("ok       $name")
        return 0
    fi
    say "FAILED (exit $rc) - the last lines:"
    tail -n 15 "$LOG" | sed 's/^/    /'
    SUMMARY+=("FAILED   $name")
    return 1
}
skip() { say ""; say "=== $1 ==="; say "skipped: $2"; SUMMARY+=("skipped  $1 ($2)"); }
finish() {
    say ""
    say "=========== summary ==========="
    for line in "${SUMMARY[@]}"; do say "$line"; done
    say ""
    say "Send back: $LOG"
    if [ -n "${SERVER_PID:-}" ] && kill -0 "$SERVER_PID" 2>/dev/null; then
        kill "$SERVER_PID" 2>/dev/null
        for _ in 1 2 3 4 5; do kill -0 "$SERVER_PID" 2>/dev/null || break; sleep 1; done
        kill -0 "$SERVER_PID" 2>/dev/null && { kill -9 "$SERVER_PID" 2>/dev/null; say "xkl-ws did not stop when asked and was killed"; }
    fi
    exit 0
}
trap finish EXIT

# 1 -----------------------------------------------------------------------------------------------
say "=== the machine ==="
{
    echo "date:      $(date)"
    echo "system:    $(sw_vers 2>&1 | tr '\n' ' ')"
    echo "chip:      $(uname -m)  ($(sysctl -n machdep.cpu.brand_string 2>&1))"
    echo "compiler:  $(cc --version 2>&1 | head -n 1)"
    echo "cmake:     $(cmake --version 2>&1 | head -n 1)"
    echo "brew:      $(brew --version 2>&1 | head -n 1)"
    echo "python3:   $(python3 --version 2>&1)"
    echo "repo:      $(git rev-parse --short HEAD 2>&1) on $(git branch --show-current 2>&1)"
} | tee -a "$LOG"

if [ "$(uname -s)" != "Darwin" ]; then
    say "This script is for macOS; this is $(uname -s)."
    SUMMARY+=("FAILED   not macOS")
    exit 0
fi
if ! xcode-select -p >/dev/null 2>&1; then
    say "The Xcode command line tools are missing. Run:  xcode-select --install   then run this script again."
    SUMMARY+=("FAILED   command line tools missing")
    exit 0
fi
if ! command -v brew >/dev/null 2>&1; then
    say "Homebrew is missing. Install it from https://brew.sh, open a new Terminal window, then run this script again."
    SUMMARY+=("FAILED   Homebrew missing")
    exit 0
fi
SUMMARY+=("ok       the machine")

# 2 -----------------------------------------------------------------------------------------------
# With XKL_VCPKG_ROOT set (a vcpkg checkout), the libraries come from vcpkg.json instead of Homebrew,
# and are linked into xkl-ws itself, as releases need. (Homebrew no longer ships ready-made packages
# for Intel Macs.)
if [ "$(uname -m)" = arm64 ]; then ARCH=arm64; else ARCH=x64; fi
TRIPLET="${XKL_VCPKG_TRIPLET:-$ARCH-osx-release}"
if [ -n "${XKL_VCPKG_ROOT:-}" ]; then
    CMAKE_DEPS=(-DCMAKE_TOOLCHAIN_FILE="$XKL_VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
        -DVCPKG_TARGET_TRIPLET="$TRIPLET" -DVCPKG_HOST_TRIPLET="$TRIPLET"
        -DVCPKG_INSTALLED_DIR="$BUILD/vcpkg_installed")
    say ""
    say "=== dependencies ==="
    say "from vcpkg at $XKL_VCPKG_ROOT ($TRIPLET), installed while configuring"
    SUMMARY+=("ok       dependencies (vcpkg)")
elif step "dependencies (brew install)" brew install cmake drogon yaml-cpp curl openssl@3 jsoncpp libsoxr apache-arrow; then
    :
else
    # Carry on to configure anyway: the log then shows everything that is wrong at once, with the
    # failed formulas named first. One at a time, so the log says which formula is the wrong one
    for f in cmake drogon yaml-cpp curl openssl@3 jsoncpp libsoxr apache-arrow; do
        if brew install "$f" >>"$LOG" 2>&1; then say "  $f: ok"; else say "  $f: FAILED"; fi
    done
fi
if [ -z "${XKL_VCPKG_ROOT:-}" ]; then
    PREFIX="$(brew --prefix)"
    say "brew prefix: $PREFIX"
    say "versions: $(brew list --versions drogon yaml-cpp jsoncpp libsoxr apache-arrow openssl@3 2>&1 | tr '\n' ';')"
    CMAKE_DEPS=(-DCMAKE_PREFIX_PATH="$PREFIX;$(brew --prefix openssl@3)"
        -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)")
fi

# 3 -----------------------------------------------------------------------------------------------
if step "configure (cmake)" cmake -S . -B "$BUILD" \
        -DCMAKE_BUILD_TYPE=Release \
        "${CMAKE_DEPS[@]}"; then
    CONFIGURED=1
else
    CONFIGURED=0
fi

# 4 -----------------------------------------------------------------------------------------------
if [ "$CONFIGURED" = 1 ]; then
    step "build (xkl-ws)" cmake --build "$BUILD" --target xkl-ws -j "$(sysctl -n hw.ncpu)" && BUILT=1 || BUILT=0
else
    skip "build (xkl-ws)" "configure failed"
    BUILT=0
fi

# 5 -----------------------------------------------------------------------------------------------
if [ "$BUILT" = 1 ] && [ -x "$BUILD/xkl-ws" ]; then
    say ""
    say "=== start xkl-ws on 127.0.0.1:$PORT ==="
    if curl -s --max-time 5 "http://127.0.0.1:$PORT/health" >/dev/null 2>&1; then
        say "something already answers on 127.0.0.1:$PORT (an earlier xkl-ws?). Stop it, or change PORT at the top of this script."
        SUMMARY+=("FAILED   start xkl-ws (port $PORT is taken)")
        exit 0
    fi
    "$BUILD/xkl-ws" --config config/config.yaml --listen "127.0.0.1:$PORT" >"$REPO/build-macos-service.log" 2>&1 &
    SERVER_PID=$!
    ANSWERED=0
    deadline=$((SECONDS + 30))   # a wall-clock bound: each curl below is also limited to 5 seconds
    while [ "$SECONDS" -lt "$deadline" ]; do
        curl -s --max-time 5 "http://127.0.0.1:$PORT/health" >/dev/null 2>&1 && { ANSWERED=1; break; }
        kill -0 "$SERVER_PID" 2>/dev/null || break
        sleep 1
    done
    if [ "$ANSWERED" = 1 ] && kill -0 "$SERVER_PID" 2>/dev/null; then
        say "running (pid $SERVER_PID)"
        SUMMARY+=("ok       start xkl-ws")
        STARTED=1
    else
        say "it exited, or did not answer within 20 seconds. Its own output:"
        tail -n 20 "$REPO/build-macos-service.log" | tee -a "$LOG" | sed 's/^/    /'
        SUMMARY+=("FAILED   start xkl-ws")
        STARTED=0
    fi
else
    skip "start xkl-ws" "no binary"
    STARTED=0
fi

# 6 -----------------------------------------------------------------------------------------------
if [ "$STARTED" = 1 ]; then
    say ""
    say "=== ask it ==="
    health="$(curl -s --max-time 5 -w ' [status %{http_code}]' "http://127.0.0.1:$PORT/health")"
    say "GET /health -> $health"
    case "$health" in *'"status":"ok"'*'[status 200]'*) SUMMARY+=("ok       GET /health");; *) SUMMARY+=("FAILED   GET /health");; esac

    # A folder made exclusively for this run, so no name in a shared /tmp can have been planted. The file keeps a
    # .wav name: the decoder wants one.
    TONE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/xklws-tone.XXXXXX")"
    TONE="$TONE_DIR/tone.wav"
    trap_cleanup_tone() { rm -rf "$TONE_DIR"; }
    if python3 - "$TONE" >>"$LOG" 2>&1 <<'PY'
import math, struct, sys, wave
rate, f0 = 16000, 120.0
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate)
    w.writeframes(b"".join(struct.pack("<h", int(8000 * sum(math.sin(2 * math.pi * f0 * k * i / rate) / k for k in range(1, 9)))) for i in range(rate)))
PY
    then
        body="{\"source\":{\"uri\":\"file://$TONE\"},\"t0_ms\":400,\"window_ms\":25.6,\"representation\":\"smoothed\"}"
        slice="$(curl -s --max-time 5 -w ' [status %{http_code}]' -X POST -H 'Content-Type: application/json' -d "$body" "http://127.0.0.1:$PORT/spectral-slice")"
        say "POST /spectral-slice (a 120 Hz tone) -> ${slice:0:300} ..."
        f0="$(printf '%s' "$slice" | grep -o '"f0_hz":[^,}]*' | head -n 1)"
        say "pitch it found: ${f0:-none} (the tone is 120 Hz)"
        case "$slice" in *'[status 200]'*) SUMMARY+=("ok       POST /spectral-slice answered 200, ${f0:-no f0_hz in the answer}");; *) SUMMARY+=("FAILED   POST /spectral-slice");; esac
    else
        skip "POST /spectral-slice" "python3 could not write the tone (see the log)"
    fi
    trap_cleanup_tone
else
    skip "ask it" "it is not running"
fi

# 7: the trap stops it, writes the summary and says what to send back.
