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
# running.
set -uo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO" || exit 1
fail=0

echo "=== build ==="
targets="xkl-core characterize xkl_vs_lspecto decode_probe analyze_probe resample_probe resample_determinism cache_test s3_env_test s3_client_test s3_live_test work_pool_test log_policy_test cli_test"
# The Arrow examples are opt-in; include them only if already configured, so
# the tests that cover them run instead of skipping.
if [ -e build/CMakeCache.txt ] && grep -q '^XKL_WS_BUILD_ARROW_EXAMPLE:.*=ON' build/CMakeCache.txt; then
    targets="$targets arrow_v2_writer analyze_to_arrow"
fi
if ! cmake --build build --target $targets -j "$(nproc)" 2>&1 | tail -3; then
    echo "FAIL build" >&2
    exit 1
fi

echo
echo "=== numeric baseline (exact regression) ==="
./tests/capture-baseline.sh verify || fail=1

echo
echo "=== tree equivalence (xkl vs lspecto) ==="
# No pipe here: piping would hide a crash behind tail's exit status, and this
# harness has already caught one SEGV in lspecto.
if ! ./build/xkl_vs_lspecto > /tmp/xkl-equiv.$$ 2>&1; then
    cat /tmp/xkl-equiv.$$
    fail=1
else
    tail -2 /tmp/xkl-equiv.$$
fi
rm -f /tmp/xkl-equiv.$$

echo
echo "=== work pool ==="
./build/work_pool_test | tail -3 || fail=1

echo
echo "=== command line (--listen / --config) ==="
./build/cli_test | tail -3 || fail=1

echo
echo "=== cache ==="
./build/cache_test | tail -3 || fail=1

echo
echo "=== S3 settings from the environment ==="
./build/s3_env_test | tail -7 || fail=1

echo
echo "=== S3 client without a server ==="
./build/s3_client_test | tail -12 || fail=1

echo
echo "=== S3 round trip (SKIPs without XKLWS_S3_* variables) ==="
./build/s3_live_test | tail -7 || fail=1

echo
echo "=== request log policy ==="
./build/log_policy_test | tail -3 || fail=1

echo
echo "=== resampler determinism under threads ==="
./build/resample_determinism | tail -4 || fail=1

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
