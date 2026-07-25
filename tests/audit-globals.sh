#!/usr/bin/env bash
# Reentrancy audit for the legacy analysis core (see docs/xkl-ws-implementation.md §3).
#
# Counts mutable globals per object file, splitting GCC's `name.N` mangling
# (function-local `static`) from true file-scope symbols. Function-local statics
# and file-scope globals are both reentrancy hazards for a concurrent service,
# but they need different fixes: the former usually become automatic variables,
# the latter get threaded into a context struct.
#
# Requires compiled .o files. Re-run after moving or rebuilding legacy sources.
set -uo pipefail

LEGACY_DIR="${LEGACY_DIR:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/legacy}"

if ! ls "$LEGACY_DIR"/*/*.o > /dev/null 2>&1; then
    echo "No .o files under $LEGACY_DIR - build the legacy sources first." >&2
    exit 1
fi

printf '%-30s %8s %10s %11s\n' OBJECT TOTAL fn-static file-scope
total_all=0
for o in "$LEGACY_DIR"/*/*.o; do
    syms=$(nm --defined-only "$o" 2>/dev/null | grep -E ' [BbDdCc] ' | awk '{print $3}')
    total=$(printf '%s' "$syms" | grep -c . || true)
    fnstatic=$(printf '%s' "$syms" | grep -cE '\.[0-9]+$' || true)
    printf '%-30s %8s %10s %11s\n' "${o#"$LEGACY_DIR"/}" "$total" "$fnstatic" "$((total - fnstatic))"
    total_all=$((total_all + total))
done
echo
echo "total mutable globals across tree: $total_all"

echo
echo "=== static declarations in headers (one private copy per translation unit) ==="
grep -nE '^[[:space:]]*static ' "$LEGACY_DIR"/*/*.h 2>/dev/null | sed "s|$LEGACY_DIR/||" || echo "none"

echo
echo "=== I/O and exit calls in analysis sources (should reach 0 in libxkl-core) ==="
for c in "$LEGACY_DIR"/*/*.c; do
    n=$(grep -cE 'printf|fopen|fprintf|exit\(|scanf' "$c" 2>/dev/null || true)
    [ "$n" -gt 0 ] && printf '%-30s %s\n' "${c#"$LEGACY_DIR"/}" "$n"
done
exit 0
