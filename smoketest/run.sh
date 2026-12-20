#!/usr/bin/env bash
# Headless end-to-end smoke test for xkl-ws. Assumes xkl-ws is already running
# (see README.md in this directory for how to start it). Exits 0 if all checks
# pass, 1 otherwise.
#
# Steps 2, 3 and 5 store and read waveform state in S3. They run only when the
# XKLWS_S3_* variables (ENDPOINT, BUCKET, ACCESS_KEY, SECRET_KEY; see README.md)
# are exported here, and they must be the same ones xkl-ws was started with.
# Otherwise they print SKIP. The state of "smoketest-1" is overwritten on each
# run, so the bucket does not accumulate objects.
set -u

s3_configured=0
if [ -n "${XKLWS_S3_ENDPOINT:-}" ] && [ -n "${XKLWS_S3_BUCKET:-}" ] \
    && [ -n "${XKLWS_S3_ACCESS_KEY:-}" ] && [ -n "${XKLWS_S3_SECRET_KEY:-}" ]; then
    s3_configured=1
fi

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

if [ "$s3_configured" = 1 ]; then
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
else
    echo "SKIP 2-3. PUT/GET waveform state - XKLWS_S3_* not set"
fi

echo "=== 4. PUT invalid doc (missing schema) ==="
resp=$(curl -s -w '\n%{http_code}' -X PUT "$BASE_URL/v1/waveforms/smoketest-2/state" \
    -H 'Content-Type: application/yaml' \
    --data-binary $'foo: bar\n')
status="${resp##*$'\n'}"
body="${resp%$'\n'*}"
check_status "PUT invalid state" "400" "$status"
check_contains "PUT invalid state error message" "missing required top-level 'schema' field" "$body"

if [ "$s3_configured" = 1 ]; then
    echo "=== 5. GET a nonexistent waveform state ==="
    resp=$(curl -s -w '\n%{http_code}' "$BASE_URL/v1/waveforms/does-not-exist/state")
    status="${resp##*$'\n'}"
    body="${resp%$'\n'*}"
    check_status "GET missing state" "404" "$status"
    check_contains "GET missing state error message" "waveform state not found" "$body"
else
    echo "SKIP 5. GET missing waveform state - XKLWS_S3_* not set"
fi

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
    # 1.9: the layer id carries the salient params as resolved SAMPLES, so two
    # analyses with different windows cannot share a cache key or an ETag.
    check_contains "POST /analyze layer id encodes the params (1.9)" \
        '"energy.rms.v1.w250.h100"' "$body"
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

    # Range: the resolved sample range is echoed (4.3), the grid is absolute,
    # and a range-scoped result is a slice of the whole-file one (1.9). The
    # offline suite proves the equivalence exhaustively; this checks the
    # property survives the HTTP path.
    range_body="{\"source\":{\"uri\":\"file://$WAVEFORM\"},\"analyses\":[{\"type\":\"energy\"}],\"range\":{\"t0_ms\":500,\"t1_ms\":1000}}"
    resp=$(curl -s -w '\n%{http_code}' -X POST "$BASE_URL/analyze" \
        -H 'Content-Type: application/json' -d "$range_body")
    status=$(printf '%s' "$resp" | tail -n1)
    body=$(printf '%s' "$resp" | sed '$d')
    check_status   "POST /analyze with a range" "200" "$status"
    check_contains "POST /analyze echoes the resolved range (4.3)" \
        '"range_from_samples":5000' "$body"
    check_contains "POST /analyze range ends where asked" \
        '"range_to_samples":10000' "$body"
    # First frame at 5000, not at 0 and not at some request-relative offset:
    # the grid is anchored at sample 0 of the source (C9).
    check_contains "POST /analyze frames sit on the absolute grid (C9)" \
        '"t0":[5000,5100' "$body"

    status=$(curl -s -o /dev/null -w '%{http_code}' -X POST "$BASE_URL/analyze" \
        -H 'Content-Type: application/json' \
        -d "{\"source\":{\"uri\":\"file://$WAVEFORM\"},\"analyses\":[{\"type\":\"energy\"}],\"range\":{\"t0_ms\":900,\"t1_ms\":100}}")
    check_status "POST /analyze rejects an inverted range" "400" "$status"

    # Planner: several analyses share one decode (4.1), dependencies are
    # expanded, and each node carries a content-addressed key (4.6).
    multi="{\"source\":{\"uri\":\"file://$WAVEFORM\"},\"analyses\":[{\"type\":\"energy\"},{\"type\":\"zcr\"}]}"
    resp=$(curl -s -w '\n%{http_code}' -X POST "$BASE_URL/analyze" \
        -H 'Content-Type: application/json' -d "$multi")
    status=$(printf '%s' "$resp" | tail -n1)
    body=$(printf '%s' "$resp" | sed '$d')
    check_status   "POST /analyze with two analyses" "200" "$status"
    check_contains "POST /analyze expands wave.pcm as a dependency" \
        '"type":"wave.pcm"' "$body"
    check_contains "POST /analyze returns the energy layer" \
        '"energy.rms.v1' "$body"
    check_contains "POST /analyze returns the zcr layer" \
        '"zero-crossing.rate.v1' "$body"

    # V2.4: an Arrow stream carries one schema, so several layers cannot share
    # one. Directed at JSON rather than given an invented packaging.
    status=$(curl -s -o /dev/null -w '%{http_code}' -X POST "$BASE_URL/analyze" \
        -H 'Content-Type: application/json' \
        -H 'Accept: application/vnd.apache.arrow.stream' -d "$multi")
    check_status "POST /analyze refuses multi-layer Arrow (V2.4)" "406" "$status"

    # POST /spectral-slice against a golden Motif reading.
    #
    # This is the check that ties the HTTP surface to the reference data: the
    # values below are transcribed from a screenshot of the Motif application
    # (tests/fixtures/golden-motif-xkl.json, t = 836.94 ms), and the offline
    # suite proves all five readings. If this passes, the service reproduces
    # the original application over HTTP.
    #
    # It needs the 16 kHz reference file specifically, not $WAVEFORM.
    GOLDEN="${GOLDEN:-$HOME/xkl/src/xkl_linux/WAVEFORMS/xkl-caldo-ghiaccio.wav}"
    if [ -f "$GOLDEN" ]; then
        slice_body="{\"source\":{\"uri\":\"file://$GOLDEN\"},\"t0_ms\":836.94,\"window_ms\":25.6,\"representation\":\"smoothed\"}"
        resp=$(curl -s -w '\n%{http_code}' -X POST "$BASE_URL/spectral-slice" \
            -H 'Content-Type: application/json' -d "$slice_body")
        status=$(printf '%s' "$resp" | tail -n1)
        body=$(printf '%s' "$resp" | sed '$d')
        check_status   "POST /spectral-slice" "200" "$status"
        # f0 0 is a REAL reading here - unvoiced, not a missing value.
        check_contains "slice f0 matches the Motif reading"  '"f0_hz":0' "$body"
        check_contains "slice rms matches the Motif reading" '"rms_db":65' "$body"
        # A hidden formant: inferred from the derivative, rendered "*" in the UI.
        # jsoncpp emits object keys alphabetically, hence amp before freq_hz.
        check_contains "slice reports the hidden formant at 2233 Hz" \
            '"amp":54,"freq_hz":2233,"hidden":true' "$body"
        check_contains "slice echoes the resolved sample (4.3)" \
            '"t0_samples":13391' "$body"

        status=$(curl -s -o /dev/null -w '%{http_code}' -X POST "$BASE_URL/spectral-slice" \
            -H 'Content-Type: application/json' \
            -d "{\"source\":{\"uri\":\"file://$GOLDEN\"},\"t0_ms\":836.94,\"representation\":\"nosuch\"}")
        check_status "POST /spectral-slice rejects an unknown representation" "400" "$status"

        status=$(curl -s -o /dev/null -w '%{http_code}' -X POST "$BASE_URL/spectral-slice" \
            -H 'Content-Type: application/json' \
            -d "{\"source\":{\"uri\":\"file://$GOLDEN\"}}")
        check_status "POST /spectral-slice requires t0_ms" "400" "$status"
    else
        echo "SKIP  POST /spectral-slice - no reference waveform at $GOLDEN"
    fi

    # Cache and GET /results/{key}. Each layer is one Arrow stream at its own
    # URL, which is how a multi-layer request gets Arrow without inventing a
    # packaging for several layers in one response (V2.4 is open on that).
    key=$(curl -s -X POST "$BASE_URL/analyze" -H 'Content-Type: application/json' \
        -d "$multi" | sed 's/.*"layers":\[{//' | tr ',' '\n' \
        | grep '"key"' | head -1 | cut -d'"' -f4)
    if [ -n "$key" ]; then
        hdrs=$(curl -s -D - -o /dev/null "$BASE_URL/results/$key")
        check_contains "GET /results serves an Arrow stream" \
            "application/vnd.apache.arrow.stream" "$(printf '%s' "$hdrs" | tr -d '\r')"
        # 4.2: the key is derived from everything that determines the bytes, so
        # the response can never go stale.
        check_contains "GET /results is immutable (4.2)" \
            "immutable" "$(printf '%s' "$hdrs" | tr -d '\r')"
    else
        echo "FAIL could not extract a layer key from the analyze response"
        failures=$((failures + 1))
    fi

    status=$(curl -s -o /dev/null -w '%{http_code}' "$BASE_URL/results/0000000000")
    check_status "GET /results with an unknown key" "404" "$status"

    # The same request twice must give identical bytes whether or not it was
    # served from cache - 4.6: the cache is an optimisation, never a
    # correctness requirement.
    a=$(curl -s -X POST "$BASE_URL/analyze" -H 'Content-Type: application/json' -d "$multi" | md5sum)
    b=$(curl -s -X POST "$BASE_URL/analyze" -H 'Content-Type: application/json' -d "$multi" | md5sum)
    if [ "$a" = "$b" ]; then
        echo "OK   a cache hit returns the same bytes as a miss"
    else
        echo "FAIL cached response differs from the uncached one"
        failures=$((failures + 1))
    fi

    # The work pool keeps DSP off the event loop (section 5). The property to
    # check is not throughput but that an unrelated request stays fast while
    # analyses run: before the pool, GET /health went from 0.69 ms median to
    # 547 ms under load, which would fail a one-second liveness probe.
    for n in 1 2 3 4 5 6; do
        curl -s -o /dev/null -X POST "$BASE_URL/analyze" \
            -H 'Content-Type: application/json' \
            -d "{\"source\":{\"uri\":\"file://$WAVEFORM\"},\"analyses\":[{\"type\":\"energy\",\"params\":{\"window_ms\":50,\"hop_ms\":1}}],\"source_n\":$n}" &
    done
    health_ms=$( { /usr/bin/time -f %e curl -s -o /dev/null "$BASE_URL/health"; } 2>&1 )
    wait
    # One second is the threshold that matters - it is a common probe timeout.
    if awk "BEGIN{exit !($health_ms < 1.0)}"; then
        echo "OK   GET /health stays responsive during analysis (${health_ms}s)"
    else
        echo "FAIL GET /health took ${health_ms}s while analyses ran - the DSP is blocking the event loop"
        failures=$((failures + 1))
    fi

    # Concurrency. The service is stateless (C8) and libxkl-core measures zero
    # mutable globals, so heterogeneous requests running at once must give
    # byte-identical answers to the same requests run one at a time.
    #
    # This is not theoretical: it caught soxr's default TPDF dither, whose RNG
    # is per-thread, making xkl.pcm.sha256 differ between identical requests.
    conc_dir=$(mktemp -d)
    i=0
    for w in 25 40 15; do
        for rate in 0 8000; do
            i=$((i + 1))
            body="{\"source\":{\"uri\":\"file://$WAVEFORM\"$( [ "$rate" != 0 ] && printf ',\\"resample_to\\":%s' "$rate")},\"analyses\":[{\"type\":\"energy\",\"params\":{\"window_ms\":$w,\"hop_ms\":5}}]}"
            printf '%s\n' "$body" > "$conc_dir/req.$i"
            curl -s -X POST "$BASE_URL/analyze" -H 'Content-Type: application/json' \
                -d "$body" | md5sum | cut -d' ' -f1 > "$conc_dir/serial.$i"
        done
    done

    seq 1 "$i" | xargs -P 12 -I{} sh -c \
        "curl -s -X POST '$BASE_URL/analyze' -H 'Content-Type: application/json' \
         --data-binary @'$conc_dir/req.{}' | md5sum | cut -d' ' -f1 > '$conc_dir/conc.{}'"

    conc_bad=0
    for n in $(seq 1 "$i"); do
        if [ "$(cat "$conc_dir/serial.$n")" != "$(cat "$conc_dir/conc.$n")" ]; then
            conc_bad=$((conc_bad + 1))
        fi
    done
    if [ "$conc_bad" -eq 0 ]; then
        echo "OK   POST /analyze is deterministic under concurrency ($i requests)"
    else
        echo "FAIL POST /analyze differs under concurrency ($conc_bad of $i)"
        failures=$((failures + 1))
    fi
    rm -rf "$conc_dir"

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
