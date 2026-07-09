#!/usr/bin/env bash
# Headless end-to-end smoke test for xkl-ws. Assumes s2-server and xkl-ws
# are already running (see README.md in this directory for how to start
# them). Exits 0 if all checks pass, 1 otherwise.
set -u

BASE_URL="${BASE_URL:-http://localhost:3000}"
failures=0

check_status() {
    local description="$1" expected="$2" actual="$3"
    if [ "$actual" = "$expected" ]; then
        echo "OK   $description (status $actual)"
    else
        echo "FAIL $description (expected $expected, got $actual)"
        failures=$((failures + 1))
    fi
}

check_contains() {
    local description="$1" needle="$2" haystack="$3"
    if [[ "$haystack" == *"$needle"* ]]; then
        echo "OK   $description"
    else
        echo "FAIL $description (expected to find: $needle)"
        echo "     got: $haystack"
        failures=$((failures + 1))
    fi
}

echo "=== 1. GET /health ==="
resp=$(curl -s -w '\n%{http_code}' "$BASE_URL/health")
status="${resp##*$'\n'}"
body="${resp%$'\n'*}"
check_status "GET /health" "200" "$status"
check_contains "GET /health body" '"status":"ok"' "$body"

echo "=== 2. PUT valid waveform state ==="
resp=$(curl -s -w '\n%{http_code}' -X PUT "$BASE_URL/v1/waveforms/smoketest-1/state" \
    -H 'Content-Type: application/yaml' \
    --data-binary $'schema:\n  name: xyz\n  version: 1\nlabels:\n  - {time_ms: 120.5, text: b1}\n')
status="${resp##*$'\n'}"
body="${resp%$'\n'*}"
check_status "PUT valid state" "201" "$status"
check_contains "PUT valid state body" '"key":"waveforms/smoketest-1/state.yaml"' "$body"

echo "=== 3. GET the state back ==="
resp=$(curl -s -w '\n%{http_code}' "$BASE_URL/v1/waveforms/smoketest-1/state")
status="${resp##*$'\n'}"
body="${resp%$'\n'*}"
check_status "GET stored state" "200" "$status"
check_contains "GET stored state body" 'name: xyz' "$body"
check_contains "GET stored state body" 'time_ms: 120.5' "$body"

echo "=== 4. PUT invalid doc (missing schema) ==="
resp=$(curl -s -w '\n%{http_code}' -X PUT "$BASE_URL/v1/waveforms/smoketest-2/state" \
    -H 'Content-Type: application/yaml' \
    --data-binary $'foo: bar\n')
status="${resp##*$'\n'}"
body="${resp%$'\n'*}"
check_status "PUT invalid state" "400" "$status"
check_contains "PUT invalid state error message" "missing required top-level 'schema' field" "$body"

echo "=== 5. GET a nonexistent waveform state ==="
resp=$(curl -s -w '\n%{http_code}' "$BASE_URL/v1/waveforms/does-not-exist/state")
status="${resp##*$'\n'}"
body="${resp%$'\n'*}"
check_status "GET missing state" "404" "$status"
check_contains "GET missing state error message" "waveform state not found" "$body"

echo
if [ "$failures" -eq 0 ]; then
    echo "ALL CHECKS PASSED"
    exit 0
else
    echo "$failures CHECK(S) FAILED"
    exit 1
fi
