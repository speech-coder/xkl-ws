# xkl-ws

An HTTP web service that exposes xkl's core acoustic analysis functionality
(and eventually synthesis) over a modern REST/WebSocket API, backed by an
S3-compatible object store for waveform and analysis-state persistence.

This is a standalone service, developed separately from the original
[xkl](https://github.com/speech-coder/xkl) desktop application.

## Start here

**[`docs/CONTINUING.md`](docs/CONTINUING.md)** — where the project stands, what
is decided, what is open, and the facts that were expensive to establish. Read
it first when picking the work up.

To work on a feature in private before proposing it, see
[docs/incubating-features.md](docs/incubating-features.md).

## `legacy/`

Working DSP source copied from `speech-coder/xkl` (`src/xkl_linux/`), kept
here as the reference material this service's C++ code is being distilled
from:

- `common/` — spectrum analysis and WAV I/O primitives — **built**
- `lspecto/` — formant/LPC spectrum/F0 analysis — **built**
- `syn/` — the KLSYN93 synthesizer — **not included** (never built); it is in [xkl](https://github.com/lucadn/xkl) under `src/xkl_linux/syn/`
- `xkl/` — the Motif app's own analysis — **staged, not built**, see below

Licensed MIT (see `LICENSE`), same as the original xkl repository, which
relicensed from GPLv2 to MIT upstream (https://github.com/lucadn/xkl).
The libraries used, and their licences, are in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

### Two analysis implementations, and why

`lspecto/` and `xkl/xklspec.c` are parallel implementations of the same
algorithm lineage; the Motif application links the second and no part of the
first. `libxkl-core` currently builds from `lspecto/`, and that turns out to be
the wrong choice:

**`lspecto/` cannot produce the smoothed (`CRIT_BAND`) spectrum at all** — the
representation the Motif app displays and reads its formant peak list from,
and therefore the source of every reference reading in
`tests/fixtures/golden-motif-xkl.json`. Its `getspec()` has no branch for it
and `sizfft` is a `static` local, so the call runs a zero-point FFT: measured
0 non-zero values across 116,352 rows.

`xkl/xklspec.c` has the branch, takes an explicit context struct rather than 74
mutable globals, keeps window and FFT size as independent user parameters, and
folds rather than truncates oversized windows. Its analysis functions contain
no X11 at all — measured across all nine.

The port is staged and fully specified in
**[`docs/port-xklspec.md`](docs/port-xklspec.md)**; sources and rationale are in
[`legacy/xkl/PROVENANCE.md`](legacy/xkl/PROVENANCE.md). Nothing in `legacy/xkl/`
is compiled yet.

## Local development

Assumes build dependencies are already installed (see `CMakeLists.txt` for
what's needed) and you're working from a WSL Ubuntu shell.

### S3 storage

The waveform-state endpoints (`/v1/waveforms/.../state`) read and write an S3-compatible server, with path-style
requests (`<endpoint>/<bucket>/<key>`) signed with SigV4. The values in `custom_config.s3` of `config/config.yaml`
are placeholders. Set the real ones in the environment, so that keys never sit in a file:

| Variable | Replaces |
|---|---|
| `XKLWS_S3_ENDPOINT` | `endpoint`, e.g. `https://garage.example.org` (no bucket in it) |
| `XKLWS_S3_REGION` | `region`, the server's region name (Garage's default is `garage`) |
| `XKLWS_S3_BUCKET` | `bucket` |
| `XKLWS_S3_ACCESS_KEY` | `access_key` |
| `XKLWS_S3_SECRET_KEY` | `secret_key` |

A variable that is set and not empty wins over the file; an empty one is ignored (a CI secret that is not available
to pull requests from forks arrives empty). Export them in the shell that starts `xkl-ws`, and in the one that runs
`smoketest/run.sh`, whose state steps (2, 3 and 5) print SKIP without them. `tests/run-all.sh` runs `s3_live_test`,
a PUT/GET/404/DELETE round trip with a unique key that it removes afterwards; it too prints SKIP without the
variables. The analysis endpoints do not use S3, and `GET /health` answers without it.

### Build and run xkl-ws

```sh
./scripts/start-xkl-ws.sh
./scripts/stop-xkl-ws.sh
```

Listens on `127.0.0.1:3000`, loopback only (see `config/config.yaml`; port `8080` is reserved for a
future web client).

`start-xkl-ws.sh` is a no-op if it's already running. It otherwise runs
`cmake --build` first (configuring `build/` if it doesn't exist yet), so
you're never accidentally running stale code — skip that with `SKIP_BUILD=1`
if you just want to (re)start the existing binary. Override
`BUILD_DIR`/`LOG_FILE` if needed. `stop-xkl-ws.sh` uses `pkill -x` (exact
process-name match), not `-f`, which would match the full command line of
every process, including the shell command you just typed.

### Run the offline tests

```sh
./tests/run-all.sh
```

Builds `libxkl-core` + the characterization harness, then runs two
complementary layers over the legacy analysis code. Neither needs a running
service (the HTTP smoke test below is separate).

| Layer | Question it answers |
|---|---|
| `tests/capture-baseline.sh` | *Did anything change?* SHA-256 per (waveform, mode), plus formant CSVs stored verbatim. |
| `tests/python/` | *Is the output still valid?* Property tests — formants ordered and below Nyquist, `nforfreq` consistent with row count, channel counts uniform, the three spectral modes distinct, both container formats decoding identically. |

The split matters when refactoring 1990s DSP C that has no other coverage. A
behaviour-preserving change must keep both green. A *deliberate* numeric change
fails the baseline while the properties stay green — review the new numbers,
then re-record with:

```sh
./tests/capture-baseline.sh capture
```

Python tests are stdlib `unittest`, so they run with no install. They are
written as `unittest.TestCase` classes, which pytest discovers unchanged once
it is available — installing it needs `sudo apt install python3.14-venv` first,
and is not required until M2 brings in `pyarrow`/`duckdb`.

`tests/audit-globals.sh` reports the reentrancy audit (see
`docs/xkl-ws-implementation.md` §3); `run-all.sh` prints it as information
rather than a pass/fail gate.

### Run the analysis end to end (legacy C → Arrow → Python)

The Arrow examples are behind a build flag because the service does not link
Arrow yet:

```sh
sudo apt install -y libarrow-dev libparquet-dev python3-pyarrow
cmake -S . -B build -DXKL_WS_BUILD_ARROW_EXAMPLE=ON
cmake --build build --target arrow_v2_writer analyze_to_arrow -j
```

Then analyse a real waveform and read the result back:

```sh
mkdir -p /tmp/xkl-e2e
./build/analyze_to_arrow ~/xkl/src/xkl_linux/WAVEFORMS/xkl-caldo-ghiaccio.wav \
    /tmp/xkl-e2e  16.0  1.0
python3 -c "
import pyarrow as pa
with pa.ipc.open_stream('/tmp/xkl-e2e/formants.lpc.v1.arrow') as r: t = r.read_all()
md = {k.decode(): v.decode() for k, v in t.schema.metadata.items()}
print(t.num_rows, 'frames,', md['xkl.analysis.window_samples'], 'sample window')
"
```

Arguments are `<wav> <outdir> [window_ms] [hop_ms]`. Every number is computed
by `libxkl-core` — nothing is transcribed — and the header records the window,
hop, LPC order and producer so a consumer can tell what produced them.

**Window size is a parameter**, in milliseconds, resolved against each file's
own rate. Comparing results across windows is a core feature of the original
application, so it is exposed rather than fixed:

```sh
./build/analyze_to_arrow $WAV /tmp/narrow  6.4 10.0    # 102 samples @ 16 kHz
./build/analyze_to_arrow $WAV /tmp/wide   16.0 10.0    # 256 samples
```

Requests above the legacy per-path limits are clamped with a note on stderr —
see [`examples/README.md`](examples/README.md) for why, and for the format
round-trip example that runs against the Motif reference readings.

Both examples are covered by the Python suite above
(`test_arrow_v2_example.py`, `test_analyze_to_arrow.py`), which skips cleanly
when they have not been built.

### Run the smoke test

Two equivalent ways to exercise the same request sequence (health check, PUT
a valid waveform state, read it back, PUT an invalid one and confirm `400`,
GET a missing one and confirm `404`):

**Headless, via the script** — good for CI or a quick pass/fail check:

```sh
./smoketest/run.sh
```

Runs everything via `curl`, prints `OK`/`FAIL` per assertion, and exits
non-zero if anything fails. Point it at a different host/port with
`BASE_URL=http://localhost:3000 ./smoketest/run.sh`.

**Interactively, via the `.http` file** — good for exploring or debugging one
request at a time:

Open `smoketest/requests.http` in an editor with the VS Code [REST
Client](https://marketplace.visualstudio.com/items?itemName=humao.rest-client)
extension, or in a JetBrains IDE (built-in HTTP Client support). Each `###`
block shows a "Send Request" link/gutter icon — click it to fire that request
and see the live response inline, without needing the other requests to run
first.

### Adding new requests to `smoketest/requests.http`

The file format:

```http
### <short description, shown as the block's name in the editor>
# Expect: <status code>, <what the body should look like>
<METHOD> {{baseUrl}}/<path>
<Header-Name>: <value>

<body, if any (blank line above it separates headers from body)>
```

- `@baseUrl = http://localhost:3000` is defined once at the top of the file —
  always reference it as `{{baseUrl}}` in new requests rather than
  hardcoding the host, so repointing the whole file at a different port only
  means editing that one line.
- The `# Expect: ...` line is our own convention (not enforced by the
  tooling) — keep adding one so the file stays readable as a spec, not just
  a request log.
- `###` is what separates requests — anything between one `###` line and the
  next is a single, independently-runnable request.

Example — adding a check for a second waveform id:

```http
### 6. Store a second waveform's state
# Expect: 201, {"key":"waveforms/demo-3/state.yaml"}
PUT {{baseUrl}}/v1/waveforms/demo-3/state
Content-Type: application/yaml

schema:
  name: xyz
  version: 1
labels:
  - {time_ms: 80.0, text: onset}
```

If you add a check here that should also be part of the automated pass/fail
run, add the matching `check_status`/`check_contains` calls to
`smoketest/run.sh` too — the two files cover the same sequence but aren't
auto-synced.

## Status

MVP in progress: Drogon-based HTTP service reading/writing waveform analysis
state documents to an S3-compatible endpoint (configured in
`config/config.yaml`).

## Command line

```
xkl-ws [--config PATH] [--listen HOST:PORT]
```

- `--listen HOST:PORT` listens there, replacing the listeners in the configuration file, with the address always
  spelled out: `--listen 127.0.0.1:3000` for this machine only (what a desktop shell or a server behind a proxy
  wants), `--listen 0.0.0.0:3000` for every interface when that is meant. `HOST` may also be a name or `[::1]`.
  There is deliberately no port-only form that would leave the address to a default.
- `--config PATH` is the configuration file (default `config/config.yaml` relative to where the service runs, as
  before), so a unit file does not need a working directory for it.
- Without `--listen` the file is loaded exactly as it always was. With it, the file is read here (YAML, types kept)
  and everything but `listeners` is passed on unchanged.
- Bad usage (an unknown flag, a missing value, a malformed address, a port outside 1 to 65535) exits 2 with a message;
  an unreadable configuration exits 1.

This is for the caller that has to choose: a desktop shell starting its own copy on a free loopback port, or a
deployment that puts the address and port in the unit that starts the service.
