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

# --- POST /analyze and GET /capabilities (section 4.7) ---------------------
#
# WAVEFORM defaults to a file in the legacy corpus; override to run elsewhere.
# file:// is loopback-only (C15), which is satisfied here by construction.

WAVEFORM="${WAVEFORM:-$HOME/xkl/src/xkl_linux/WAVEFORMS/heavens.wav}"

resp=$(curl -s -w '\n%{http_code}' "$BASE_URL/capabilities")
status=$(printf '%s' "$resp" | tail -n1)
body=$(printf '%s' "$resp" | sed '$d')
check_status   "GET /capabilities" "200" "$status"
check_contains "GET /capabilities lists energy" '"type":"energy"' "$body"

if [ -f "$WAVEFORM" ]; then
    ANALYZE_BODY="{\"source\":{\"uri\":\"file://$WAVEFORM\"},\"analyses\":[{\"type\":\"energy\"}]}"

    resp=$(curl -s -w '\n%{http_code}' -X POST "$BASE_URL/analyze" \
        -H 'Content-Type: application/json' -d "$ANALYZE_BODY")
    status=$(printf '%s' "$resp" | tail -n1)
    body=$(printf '%s' "$resp" | sed '$d')
    check_status   "POST /analyze (json)" "200" "$status"
    check_contains "POST /analyze manifest" '"_manifest"' "$body"
    check_contains "POST /analyze layer id" '"energy.rms.v1"' "$body"
    check_contains "POST /analyze records the resampler" '"resampler"' "$body"

    # Arrow. Note the IPC *stream* format has no "ARROW" magic - that belongs
    # to the file format - so check the negotiated content type and that the
    # body is not JSON. Together those catch an error page served with the
    # wrong type, which a length check alone would not.
    arrow_ct=$(curl -s -D - -o /dev/null -X POST "$BASE_URL/analyze" \
        -H 'Content-Type: application/json' \
        -H 'Accept: application/vnd.apache.arrow.stream' \
        -d "$ANALYZE_BODY" | grep -i '^content-type' | tr -d '\r')
    check_contains "POST /analyze (arrow) negotiates the IPC type" \
        "application/vnd.apache.arrow.stream" "$arrow_ct"

    first=$(curl -s -X POST "$BASE_URL/analyze" \
        -H 'Content-Type: application/json' \
        -H 'Accept: application/vnd.apache.arrow.stream' \
        -d "$ANALYZE_BODY" | head -c 1)
    if [ "$first" = "{" ]; then
        echo "FAIL POST /analyze (arrow) returned JSON, not an IPC stream"
        failures=$((failures + 1))
    else
        echo "OK   POST /analyze (arrow) body is binary, not JSON"
    fi

    etag=$(curl -s -D - -o /dev/null -X POST "$BASE_URL/analyze" \
        -H 'Content-Type: application/json' -d "$ANALYZE_BODY" \
        | grep -i '^etag' | tr -d '\r' | cut -d' ' -f2)
    status=$(curl -s -o /dev/null -w '%{http_code}' -X POST "$BASE_URL/analyze" \
        -H 'Content-Type: application/json' -H "If-None-Match: $etag" \
        -d "$ANALYZE_BODY")
    check_status "POST /analyze honours If-None-Match (C11)" "304" "$status"

    for bad in \
        '{"source":{"uri":"https://example.invalid/x.wav"},"analyses":[{"type":"energy"}]}' \
        "{\"source\":{\"uri\":\"file://$WAVEFORM\"},\"analyses\":[{\"type\":\"nosuch\"}]}" \
        "{\"source\":{\"uri\":\"file://$WAVEFORM\"},\"analyses\":[{\"type\":\"energy\",\"params\":{\"hop_ms\":99}}]}" \
        "{\"source\":{\"uri\":\"file://$WAVEFORM\"},\"analyses\":[]}"
    do
        status=$(curl -s -o /dev/null -w '%{http_code}' -X POST "$BASE_URL/analyze" \
            -H 'Content-Type: application/json' -d "$bad")
        check_status "POST /analyze rejects: $(printf '%s' "$bad" | cut -c1-46)" \
            "400" "$status"
    done
else
    echo "SKIP  POST /analyze - no waveform at $WAVEFORM"
fi

if [ "$failures" -eq 0 ]; then
    echo "ALL CHECKS PASSED"
    exit 0
else
    echo "$failures CHECK(S) FAILED"
    exit 1
fi
