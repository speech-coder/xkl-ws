#!/usr/bin/env bash
# Run every check that does not need a running service.
#
#   ./tests/run-all.sh
#
# Two complementary layers, and it is worth knowing which one fired:
#
#   capture-baseline.sh  exact regression. Says *something* changed.
#   tests/python/        property tests. Say *what* is wrong.
#
# A refactor that is supposed to be behaviour-preserving must keep both green.
# A deliberate numeric change makes the baseline fail while the properties stay
# green - re-capture with `./tests/capture-baseline.sh capture` once the new
# numbers have actually been reviewed.
#
# The HTTP smoke test is separate (smoketest/run.sh) because it needs xkl-ws
# and s2-server running.
set -uo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO" || exit 1
fail=0

echo "=== build ==="
if ! cmake --build build --target xkl-core characterize -j "$(nproc)" 2>&1 | tail -3; then
    echo "FAIL build" >&2
    exit 1
fi

echo
echo "=== numeric baseline (exact regression) ==="
./tests/capture-baseline.sh verify || fail=1

echo
echo "=== property tests ==="
if python3 -m unittest discover -s tests/python -t tests/python 2>&1 | tail -5; then
    :
else
    fail=1
fi

echo
echo "=== reentrancy audit (informational) ==="
./tests/audit-globals.sh 2>/dev/null | head -16

echo
if [ "$fail" -eq 0 ]; then
    echo "ALL CHECKS PASSED"
else
    echo "SOME CHECKS FAILED" >&2
fi
exit "$fail"
