# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Start here

**Read [`docs/CONTINUING.md`](docs/CONTINUING.md) first.** It is the project's
running state: what is proven, what is not, the three open threads in priority
order, and the facts that were expensive to establish. This file covers commands
and architecture; that one covers *what to work on next and why*.

The design record is [`docs/xkl-ws-implementation.md`](docs/xkl-ws-implementation.md)
— its "Confirmed" table (C1–C15) holds decisions that are settled. Do not
relitigate them; supersede them with a new entry if they need to change.

## Commands

Assumes Ubuntu (WSL2) with build dependencies already installed — see
`CMakeLists.txt` for what is needed and why.

```sh
cmake -S . -B build && cmake --build build -j    # configure + build
./tests/run-all.sh                               # the verification gate
```

`run-all.sh` is what "still works" means here. It builds, then runs two
complementary layers offline (no running service needed):

| Layer | Question it answers |
|---|---|
| `tests/capture-baseline.sh` | *Did anything change?* SHA-256 per (waveform, mode) |
| `tests/python/` | *Is the output still valid?* Property tests |

`run-all.sh` also runs `s3_live_test`, which talks to a real S3 server only when the `XKLWS_S3_*` variables are exported
(CI does; otherwise it prints SKIP). Unset them for a purely offline run.

A behaviour-preserving change must keep **both** green. A *deliberate* numeric
change fails the baseline while the properties stay green — review the new
numbers, then re-record:

```sh
./tests/capture-baseline.sh capture
```

CI is `.github/workflows/ci.yml`: `run-all.sh` in an `ubuntu:26.04` container (every dependency an apt package),
Debug with the Arrow examples like the development build, against the Garage test bucket set up in
`tiny-proxy-ws/docs/garage-ci-bucket.md`. It has no xkl corpus: `heavens.wav` and `heavens_standard.wav` are kept in
`tests/fixtures/waves/` so the baseline verifies both there, and the baseline and the Python tests SKIP the
waveforms that live only in `~/xkl/src/xkl_linux/WAVEFORMS`. A capture still needs them all.

Python tests are stdlib `unittest`, so they need no install. Run one file, or
one test:

```sh
python3 -m unittest discover -s tests/python -t tests/python -p 'test_formants.py'
cd tests/python && python3 -m unittest test_golden_caldo_ghiaccio -v
```

Run the service and its dependencies:

```sh
./scripts/start-xkl-ws.sh        # builds first unless SKIP_BUILD=1; listens :3000
./smoketest/run.sh               # HTTP smoke test (needs the service above, and `XKLWS_S3_*` exported for its state steps, which SKIP otherwise)
```

`smoketest/requests.http` is the same sequence for interactive use via the VS
Code REST Client. Stop scripts use `pkill -x` (exact name) deliberately —
`pkill -f` matches full command lines and can kill the invoking shell.

The Arrow examples are behind a build flag, because the service does not link
Arrow yet:

```sh
cmake -S . -B build -DXKL_WS_BUILD_ARROW_EXAMPLE=ON
cmake --build build --target arrow_v2_writer analyze_to_arrow -j
./build/analyze_to_arrow <wav> <outdir> [window_ms] [hop_ms]
```

`tests/audit-globals.sh` reports the reentrancy audit per object file, splitting
function-local `static` from true file-scope symbols. `run-all.sh` prints it as
information, not as a pass/fail gate.

### Request logging

`custom_config.log.level` in `config/config.yaml`, overridden by
`XKL_LOG_LEVEL`. It filters **request** lines only — startup, including the line
saying which level was resolved and from where, is logged at every level. A
request's severity comes from the request: `error` for status ≥ 400, `warn` for
over 500 ms or over 1 MiB, `info` otherwise, with the level as the floor.

The rule is `src/service/log_policy.h`, kept separate from the Drogon wiring in
`src/service/access_log.cpp` so `./build/log_policy_test` can exercise it with
no server and no port. It replaced `drogon::plugin::AccessLogger`, which can
only log every request or none — and "every request" meant a `/capabilities`
line every five seconds for as long as the orchestrator was up. `xkl-workshop`
implements the same rule for the same reason; see its W29.

## Architecture

Three layers, one binary. **The boundary that matters is that no legacy C is
compiled into anything that knows about HTTP.**

```
xkl-ws            Drogon handlers, content negotiation, URI I/O, cache, Arrow emission
   |
libxkl-analysis   C++: RAII, typed params, analyzer registry     (not built yet)
   |
libxkl-core       original xkl C, minimally modified, pure computation, no I/O
```

`libxkl-core` must not open files, read argv, print, or exit.

### This service is one tier of two

`xkl-ws` is a **pure function of `(source_uri, analyses[], params, range)`**. It
has no concept of a project, a version, or a user — those belong to the
orchestrator (`xkl-workshop`, a separate repository). This is C8, and it is what
makes "every route is stateless" true rather than aspirational.

```
UI  ->  xkl-workshop                        ->  xkl-ws
        owns: identity, versions, corpora,      owns: source.uri -> Arrow
              annotations, search               no identity of its own
```

Analysis requests carry an **envelope in the body**, not parameters in the path,
because one request for formants + F0 + spectrogram must decode and resample
**once** and share `wave.pcm` across all three. Caching is therefore keyed by
`ETag: "<content_hash>"`, never by URL. See §4 of the implementation doc for the
route surface, the planner, and content negotiation.

The existing `GET`/`PUT /v1/waveforms/{id}/state` routes predate that design.
They were the walking skeleton that proved the S3 path end-to-end; they are
superseded by `POST /analyze` and should be **removed when it lands, not
extended**.

### The Arrow schema is a shared contract, not an implementation detail

It lives in [`docs/xkl-arrow-schema.md`](docs/xkl-arrow-schema.md): tall layer
table, one IPC stream **per layer**, one row per frame, `int64` canonical
samples, no `hop`, no `t1`, waveform referenced by URL. Consumers include
`pyarrow`, `arrow-js` and DuckDB with no project-specific code.

`xkl-ws` is **authoritative** where this and the downstream `xkl-workshop`
disagree about analysis data.

### Two legacy analysis trees, and which one is right

`legacy/lspecto/` and `legacy/xkl/xklspec.c` are parallel implementations of the
same algorithm lineage. `libxkl-core` currently builds from `lspecto/`, **and
that is the wrong choice**:

- **`lspecto/` cannot produce the smoothed `CRIT_BAND` spectrum at all** — the
  representation the Motif application displays and reads its formant peak list
  from, and therefore the source of every reference reading in
  `tests/fixtures/golden-motif-xkl.json`. Its `getspec()` has no branch for it
  and `sizfft` is a `static` local, so the call runs a zero-point FFT: measured
  0 non-zero values across 116,352 rows.
- `xkl/xklspec.c` has the branch, takes a context struct rather than 74 mutable
  globals, keeps window and FFT size independent, and folds rather than
  truncates oversized windows. Its analysis functions contain no X11 at all.

The port is complete and specified in
[`docs/port-xklspec.md`](docs/port-xklspec.md). Both trees compile into
`libxkl-core`; the xkl entry points are prefixed `xkl_*` through macros so they
link side by side. **The xkl path reproduces the Motif application exactly** —
every reading in `tests/fixtures/golden-motif-xkl.json`, via
`./build/characterize <wav> slice <t_ms>`.

Two things that will otherwise cost you a day:
**"Smoothed spectrum" in the UI is `SPECTROGRAM`, not `CRIT_BAND`** — they are
separate menu items (`xkl/xkl.c:381-384`). And **`fltr[]`/`foramp[]` are dB
times ten**; f0 comes from a `DFT_MAG` pass, not the displayed
representation. Provenance for every legacy file is in
`legacy/*/PROVENANCE.md` — keep it accurate when files move.

The repository, `legacy/` included, is **MIT** (see `LICENSE`): the upstream
`xkl` relicensed from GPLv2 on 2026-12 and this fork followed — see
`xkl-workshop/docs/decisions.md` W20. The relicense does *not* reopen the
decision to keep the DSP a separate process: licensing was one of three
reasons, and the other two stand on their own. Still open: provenance of the
f2c-translated `pcode()`/`srsolv()` in `common/spectrum.c` (W20).

## Facts that cost effort to establish

Do not rediscover these:

- **A negative formant frequency marks a *hidden* formant**
  (`lspformant.c:137`), rendered `*` in the Motif UI. Take `abs()` for the
  value; the sign records how it was found. ~1.4% of frames.
- **`f0 = 0` is a real reading** (unvoiced), not a null. `xkl.f0.v1` emits it as
  a value; a consumer that treats it as missing draws a pitch contour through
  silence, and one that treats it as a pitch draws it on the floor of the lane.
- **F0's DFT size must match the slice's.** `XklSizfftFor` is shared between
  `xkl_spectrum.cpp` and `f0.cpp` because `getf0` reads harmonic spacing off a
  magnitude spectrum: a different bin width is a different answer from the same
  samples, and the UI shows the contour and the cursor's reading together.
  `test_f0_matches_slice.py` runs at two rates for this reason — 25.6 ms takes a
  256-point DFT at 10 kHz and a 512-point one at 16 kHz, so a single-rate test
  passes against a hardcoded 512.
- **Most legacy `.wav` files are not RIFF** — they use a native Klatt-lineage
  container. `wavio.c`'s `getWavWaveform()` dispatches all three formats. Do not
  infer format from the extension.
- **Window limits are real.** `lsp.c:458` caps the LPC/spectrogram path at 256
  samples, `:626` caps DFT at 512, because `getspec()` truncates rather than
  folds for `LPC_SPECT`; exceeding them makes `pcode()` read stale memory.
- **There is no `lpc()`.** The LPC routine is `pcode()` in `common/spectrum.c`.
- **`makefbank` lives at `xkl/xklspec.c:1609`**, already taking `XSPECTRO *`.
  It must be renamed (`#define makefbank xkl_makefbank`) or it collides with
  `lspfbank.o`, which is still compiled into `libxkl-core`.
- **`spatfilt` (`xklspec.c:1860`) is dead code** — inside the block comment
  1852–1876, with its inner comments rewritten to `c:` so they would not close
  it early.
- **`float32` milliseconds cannot address this corpus.** Past 17.5 minutes two
  adjacent 16 kHz samples collapse onto the same value. Hence `int64` samples.
- **Canonical rate is 10 kHz**, matching the legacy system, overridable per
  request. Not 8 kHz — that value was inherited and no legacy file uses it.

## Reentrancy is the largest open risk

**The xkl path is reentrant; the `lspecto` path is not.**

`legacy/xkl/xklspec_analysis.o` and `common/spectrum.o` both measure **zero
mutable globals**, and the extracted functions read no config globals — only
`spectro->`. So that path is safe to run concurrently: one `XSPECTRO` per
request, heap-allocated (585 KB, never on the stack), no lock.

The `lspecto` sources still carry ~80 mutable globals across `lspdft`,
`lspfbank`, `lspformant`, `lspgetf0` and `lspspec`, and must not be called
concurrently until retired. `AnalyzerSpec`'s `serialized` flag exists for that.

`libxkl-core` must also never print or exit — under Drogon, `exit()` in a
worker thread kills every in-flight request, and `lspecto`'s `exit(0)` does it
with a success status a supervisor reads as a clean shutdown. The xkl path
reports through `spectro->status` / `status_detail` / `warnings` instead.

**DSP never runs on an event loop thread.** The two POST routes admit or
refuse on the loop and do everything else on a bounded work pool (section 5).
Running it inline took `GET /health` from 0.69 ms to 547 ms median under eight
concurrent analyses. A new route that does real work goes through the pool.

**Determinism is part of the contract, not just thread-safety.** `xkl-ws` is
stateless (C8) and everything it needs between requests travels in the payload,
so identical requests must give byte-identical answers however they interleave.
That is stronger than "no crashes": soxr's default int16 dither passed every
serial test while making `xkl.pcm.sha256` differ per thread.
`./build/resample_determinism` and the smoketest's concurrency check guard it.

`tests/audit-globals.sh` measures all of this. It reads the objects CMake
built, not the stale `legacy/*/*.o` from an older Makefile build.

## Working notes

- **Run git from Windows PowerShell, not WSL** — mixing them caused problems.
  Build and run commands go through `wsl -d Ubuntu`.
- **Editing a shell script through the Windows path clears its executable bit.**
  `chmod +x` afterwards. `core.fileMode` is false here, so git does not see the bit either: a new
  script needs `git update-index --chmod=+x <file>`, or CI gets "Permission denied".
- The repo is `speech-coder/xkl-ws`. `speech-coder/xkl` (upstream `lucadn/xkl`) is the
  read-only legacy original.
