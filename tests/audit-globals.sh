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

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# Prefer the objects CMake actually built. legacy/*/*.o are leftovers from an
# older Makefile build: they persist, they are not rebuilt, and reading them
# reports numbers for code that is no longer what compiles. Override
# LEGACY_DIR to audit a different tree.
CMAKE_OBJS="$REPO/build/CMakeFiles/xkl-core.dir/legacy"
if [ -z "${LEGACY_DIR:-}" ] && ls "$CMAKE_OBJS"/*/*.o > /dev/null 2>&1; then
    LEGACY_DIR="$CMAKE_OBJS"
fi
LEGACY_DIR="${LEGACY_DIR:-$REPO/legacy}"

# Objects and sources live in different trees once CMake is in play. The
# symbol audit needs the former; the header and I/O scans need the latter.
SRC_DIR="${SRC_DIR:-$REPO/legacy}"

if ! ls "$LEGACY_DIR"/*/*.o > /dev/null 2>&1; then
    echo "No .o files under $LEGACY_DIR - build the legacy sources first." >&2
    exit 1
fi

# Audit the ARCHIVES, not a directory of object files. CMake does not delete
# objects for sources removed from a target, so globbing the build tree reports
# code that is no longer linked - it showed lspecto's 80 globals for a build
# that had already dropped it. `ar t` is authoritative about what ships.
# Audit the ARCHIVES, not a directory of object files. CMake does not delete
# objects for sources removed from a target, so globbing the build tree reports
# code that is no longer linked - it showed lspecto's 80 globals for a build
# that had already dropped it.
#
# `nm` on an archive prints one "member.o:" header per object, so parse that.
# (An earlier version piped `ar p` into `nm -`; nm does not read stdin, it
# failed silently, and every count came back 0 - a green audit that measured
# nothing.)
audit_archive() {
    lib="$1"; label="$2"
    if [ ! -f "$lib" ]; then printf '%s: not built\n' "$label"; return; fi
    printf '\n%s\n' "$label"
    # Seed every archive member at zero so objects with no mutable globals
    # still appear - a table showing only offenders looks like a broken table.
    { ar t "$lib" 2>/dev/null | sed 's/$/:/'; nm --defined-only "$lib" 2>/dev/null; } | awk '
        /^[^ ].*:$/         { obj = substr($0, 1, length($0)-1)
                              if (!(obj in n)) n[obj] = 0
                              next }
        $2 ~ /^[BbDdCc]$/   { n[obj]++; total++
                              if ($3 ~ /\.[0-9]+$/) f[obj]++ }
        END {
            printf "  %-28s %8s %10s %11s\n", "OBJECT", "TOTAL", "fn-static", "file-scope"
            for (o in n) printf "  %-28s %8d %10d %11d\n", o, n[o], f[o], n[o] - f[o]
            printf "  %-28s %8d\n", "TOTAL", total + 0
        }' | sort -k2 -r | sort -sk1,1
    printf '%s\n' ""
}

audit_archive "$REPO/build/libxkl-core.a" \
    "SHIPPED   libxkl-core  -  must stay at 0: Drogon runs these concurrently"
audit_archive "$REPO/build/libxkl-lspecto-reference.a" \
    "REFERENCE lspecto  -  never linked into the service, not reentrant"

total_all=$(nm --defined-only "$REPO/build/libxkl-core.a" 2>/dev/null \
            | grep -cE ' [BbDdCc] ' || true)
total_all=${total_all:-0}

echo "mutable globals in the SHIPPED library: ${total_all:-0}"

echo
echo "=== static declarations in headers (one private copy per translation unit) ==="
grep -nE '^[[:space:]]*static ' "$SRC_DIR"/*/*.h 2>/dev/null | sed "s|$SRC_DIR/||" || echo "none"

echo
echo "=== I/O and exit calls in analysis sources (should reach 0 in libxkl-core) ==="
for c in "$SRC_DIR"/*/*.c; do
    [ -f "$c" ] || continue
    n=$(grep -cE 'printf|fopen|fprintf|exit\(|scanf' "$c" 2>/dev/null || echo 0)
    [ "${n:-0}" -gt 0 ] && printf '%-30s %s\n' "${c#"$SRC_DIR"/}" "$n"
done
exit 0
