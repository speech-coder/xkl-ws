#!/usr/bin/env bash
# Capture / verify a numeric baseline for the legacy analysis core.
#
#   ./tests/capture-baseline.sh capture   # record current output as the baseline
#   ./tests/capture-baseline.sh verify    # fail if any output has changed
#
# Rationale (docs/xkl-ws-implementation.md §3): the global-state refactor edits
# 1990s DSP C that has no test coverage. This gives a before/after guard so a
# `legacy(port):` commit can be shown to change nothing numerically.
#
# Full spectrogram output is megabytes of CSV, so the baseline stores a SHA-256
# per (file, mode) rather than the CSV itself. Formant output is small and
# human-inspectable, so it is stored verbatim.
set -uo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="$REPO/build/characterize"
FIXTURES="$REPO/tests/fixtures"
WAVEDIR="${WAVEDIR:-$HOME/xkl/src/xkl_linux/WAVEFORMS}"

# One file per container format - RIFF and the native Klatt-lineage header
# (see docs/xkl-ws-implementation.md §9.2). Both must stay covered.
WAVES=(
    "heavens_standard.wav"   # RIFF, 10 kHz
    "heavens.wav"            # native Klatt container, same utterance
)
MODES=(specto dft lpc)

[ -x "$BIN" ] || { echo "build the 'characterize' target first" >&2; exit 1; }

action="${1:-verify}"
mkdir -p "$FIXTURES"
sums="$FIXTURES/baseline.sha256"
tmp=$(mktemp); trap 'rm -f "$tmp"' EXIT
: > "$tmp"
fail=0

found=()
for w in "${WAVES[@]}"; do
    # Both heavens recordings are kept in the repository (tests/fixtures/waves), so CI
    # verifies them without the xkl corpus; anything else comes from $WAVEDIR.
    src="$FIXTURES/waves/$w"
    [ -f "$src" ] || src="$WAVEDIR/$w"
    if [ ! -f "$src" ]; then
        echo "SKIP  $w (not in $FIXTURES/waves or $WAVEDIR)" >&2
        continue
    fi
    found+=("$w")
    for m in "${MODES[@]}"; do
        h=$("$BIN" "$src" "$m" 2>/dev/null | sha256sum | cut -d' ' -f1)
        printf '%s  %s %s\n' "$h" "$w" "$m" >> "$tmp"
    done
    # formants stored in full - small, and the numbers are meaningful on sight
    "$BIN" "$src" formants 2>/dev/null > "$FIXTURES/${w%.wav}.formants.csv.new"
done

if [ "$action" = "capture" ]; then
    # A capture without every waveform would drop its lines from the baseline.
    if [ "${#found[@]}" -ne "${#WAVES[@]}" ]; then
        echo "capture needs every waveform: found ${#found[@]} of ${#WAVES[@]}" >&2
        exit 1
    fi
    mv "$tmp" "$sums"; trap - EXIT
    for f in "$FIXTURES"/*.formants.csv.new; do
        [ -e "$f" ] && mv "$f" "${f%.new}"
    done
    echo "baseline captured:"
    sed 's/^/  /' "$sums"
    exit 0
fi

# verify
if [ ! -f "$sums" ]; then
    echo "no baseline at $sums - run: $0 capture" >&2
    exit 1
fi
# Compare only the lines of the waveforms that were found; the missing ones were
# reported as SKIP above. Nothing found at all is a failure, not a pass.
if [ "${#found[@]}" -eq 0 ]; then
    echo "FAIL no waveform found: nothing was verified" >&2
    exit 1
fi
expected=$(mktemp); trap 'rm -f "$tmp" "$expected"' EXIT
for w in "${found[@]}"; do
    grep -F "  $w " "$sums" >> "$expected"
done
if diff -u "$expected" "$tmp" > /dev/null; then
    echo "OK   spectral output unchanged ($(wc -l < "$expected") of $(wc -l < "$sums") checks)"
else
    echo "FAIL spectral output changed:"
    diff -u "$expected" "$tmp" | sed 's/^/  /'
    fail=1
fi
for f in "$FIXTURES"/*.formants.csv.new; do
    [ -e "$f" ] || continue
    base="${f%.new}"
    if diff -q "$base" "$f" > /dev/null 2>&1; then
        echo "OK   $(basename "$base") unchanged"
    else
        echo "FAIL $(basename "$base") changed:"
        diff -u "$base" "$f" | head -20 | sed 's/^/  /'
        fail=1
    fi
    rm -f "$f"
done
exit $fail
