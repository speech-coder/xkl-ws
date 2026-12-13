# Continuing this project

Written for picking the work up in a fresh session, with no memory of previous
ones. Read this first; it points at everything else.

## Where things stand

The chain the project is building:

```
legacy algorithm  →  our port  →  Arrow emit  →  HTTP stream  →  client
    ✅ runs         ✅ verified    ✅ proven      ✅ built        ✅ proven
```

**The chain is closed.** `POST /spectral-slice` reproduces all five Motif
readings over HTTP, and the setup recipe is shared with `characterize` on
purpose — the golden fixtures drive that binary, so if the service set
`XSPECTRO` up differently the fixtures would prove nothing about the service.

**The port reproduces the Motif application exactly.** All five readings in
`tests/fixtures/golden-motif-xkl.json` — f0, RMS, every peak frequency,
amplitude and hidden flag — via `characterize <wav> slice <t_ms>`. That is
M4's exit criterion, and it is what the C5 reversal was for.

**Proven.** `libxkl-core` builds from the legacy analysis sources and runs.
Analysis output is emitted as Arrow schema v2 and read back by a Python client
(`examples/analyze_to_arrow.cpp` → `examples/read_layers.py`). 45 tests pass,
guarded by a numeric baseline plus property tests.

**Not proven.** The port does not reproduce the Motif application's readings,
because it was built from the wrong tree — see `port-xklspec.md`. And there is
no HTTP in the loop: the client reads files, not a service.

## The three open threads, in priority order

### 1. Port `xklspec.c`'s analysis  ← recommended next

Fully specified in **[`port-xklspec.md`](port-xklspec.md)**. Sources already
staged in `legacy/xkl/`. ~1,050 lines, nine functions, zero X11, and **no
unresolved dependencies** — `makefbank` was thought missing but is
`legacy/lspecto/lspfbank.c:78` with the pre-refactor signature; the first task
is adapting it to `xkl_makefbank(XSPECTRO *)`, not finding it (§3).

This is the highest-value work: it makes the golden fixtures achievable, which
is what turns "reuses the legacy numerics" from a claim into a tested fact.

### 2. Finish M1's reentrancy work

- ~~**Task 12 — `common/spectrum.c`'s function-local statics.**~~ **Done.**
  21 in `pcode()` and 15 in `srsolv()`, all f2c artifacts, all made automatic.
  Verified by the numeric baseline being **unchanged** — that is what proves
  none carried state between calls. `spectrum.c.o` goes 17 → 0.
- **Task 15 — thread `lspecto`'s 14 config globals into an `XklCtx`.**
  **Do not start this.** It becomes unnecessary if thread 1 proceeds, because
  `xklspec.c` already takes a context pointer.
- **Task 14 — reentrancy test.** After 12.

### 3. M2 onward — the service

Arrow sink inside the service, then `POST /analyze`. See
`xkl-ws-implementation.md` §4 for the route design (already settled) and §8 for
milestones.

## Decisions already made — do not relitigate

| | |
|---|---|
| C1–C15 | `xkl-ws-implementation.md`, "Confirmed" table |
| Arrow schema v2 | `xkl-arrow-schema.md` — one row per frame, `int64` canonical samples, no `hop`, no `t1`, waveform by URL |
| V2.4 | one Arrow stream **per layer**, not one type-erased stream |
| annotations | stay as rows; `nb-ws` owns them (Postgres on server, SQLite on desktop) |
| §2.0 | project and version ids are UUIDs — **v7 or ULID, never v4** (the KV key depends on lexicographic ordering) |

**Still undecided:** `nb-ws-collaboration.md` §2.1–§2.5. Of these, **§2.1
(per-annotation UUIDs) is the only one that cannot be retrofitted** — without
it, merging local and remote annotations is undecidable, not merely difficult.

## Facts that cost effort to establish

Worth not rediscovering:

- **A negative formant frequency marks a *hidden* formant**
  (`lspformant.c:137`), rendered `*` in the Motif UI. Take `abs()` for the
  value; the sign records how it was found. ~1.4% of frames.
- **`f0 = 0` is a real reading** (unvoiced), not a null.
- **soxr dithers int16 output by default, and its RNG is per-thread.**
  `SOXR_TPDF` is flag 0 and applies *only* when `otype` is int16 — so choosing
  int16 out to avoid a quantisation step opts into a **randomised** one.
  Measured: 16 threads produced 16 different results, one LSB apart from about
  sample 6. Serial runs were perfectly deterministic, which is why nothing
  noticed. `SOXR_NO_DITHER` is mandatory here: `xkl.pcm.sha256` is what V2.1
  calls the field that "turns probably reproducible into verifiable", and a
  digest that varies between identical requests is worse than none.
  `tests/resample-determinism.cpp` guards it — and it **must** be C++, because
  every `resample_probe` run is a separate process and no Python test can
  exercise shared in-process state.
- **`lspecto`'s `getf0` segfaults on `samrat <= 0`** — `nmax` is assigned only
  inside `if (samrat > 0)`, and the else branch prints and falls through to a
  loop bounded by it. The xkl port returns 0 instead.
- **The two trees report f0 in different units.** `lspecto/lspgetf0.c` computes
  `(sum_f * 10) / sum_nharm` — its own comment says *"Ten times f0"* — while
  `xkl/xklspec.c` computes `sum_f / sum_nharm`. **lspecto is tenths of a Hz;
  xkl is Hz.** The Motif app links the xkl tree, so Hz is what every golden
  fixture reading is in. `lspecto / 10 == xkl` holds exactly.
- **Most legacy `.wav` files are not RIFF** — they use a native Klatt-lineage
  container. `wavio.c`'s `getWavWaveform()` dispatches all three formats; do not
  assume RIFF from the extension.
- **`makefbank` is at `xkl/xklspec.c:1609`**, already taking `XSPECTRO *`. It
  was twice believed absent because `port-xklspec.md` §1 gave `quickspec` the
  span 1382–1756 while it actually ends at 1600 — so `makefbank` sat inside
  another function's declared span. It still has to be renamed
  (`#define makefbank xkl_makefbank`) or it collides with `lspfbank.o`.
- **`spatfilt` is dead code.** `xklspec.c` lines 1852–1876 are one block
  comment; the inner comments were rewritten to `c:` so they would not close
  it. Not compiled upstream either.
- **§1's span table was an input, not a measurement.** Compiling the extraction
  found both errors above in a single pass. Do that before trusting spans.
- **`lspecto` cannot produce `CRIT_BAND`.** `getspec()` has no branch and
  `sizfft` is a `static` local, so it runs a zero-point FFT — measured 0
  non-zero values across 116,352 rows. **True, but it is not the reason the
  port needed the xkl tree** — see the next item.
- **`CRIT_BAND` is *not* the Motif app's "Smoothed spectrum".** The UI menu
  (`xkl/xkl.c:381-384`) lists `"s Smoothed spectrum"` and `"c Critical-band"`
  as separate items; `'s'` maps to **`SPECTROGRAM`** (`xklspec.c:337`). Earlier
  notes conflated them. The golden readings are `SPECTROGRAM` at 25.6 ms, and
  the port reproduces them exactly.
- **The real bar `lspecto` fails** is the window. 25.6 ms at 16 kHz is **410
  samples**, and `lsp.c:458` clamps that path to 256 — so `lspecto` cannot run
  the reference analysis at the reference window at all. `xklspec.c` folds
  instead of truncating and keeps `sizwin`/`sizfft` independent.
- **The two trees ship different parameter defaults**, and `xkl_core_config.c`
  copied `lsp.h`'s. From `xkl/xkl.c:219-235`: first CB centre freq **100** (not
  200), second **124** (not 248), CB bandwidth at lowest freq **70** (not 210),
  at 1000 Hz **180** (not 250). `lsp.h` has no equivalent of `params[SG]`,
  spectrum gain, default **450**.
- **`fltr[]` and `foramp[]` are dB times ten.** `xklspec.c:655` renders RMS as
  `fltr[lenfltr]/10`. This plus `params[SG]` is the whole of the "amplitude
  gap" — the port reporting ~500 where the app showed ~62.
- **f0 comes from the DFT spectrum, not the displayed representation.**
  `getf0` is called only in the `option == 'd'` branch (`xklspec.c:654`); the
  UI's `'S'` mode runs `savdft()` over the same window first. A slice must
  analyse twice: `DFT_MAG` for f0, then the requested representation.
- **`quickspec` read out of bounds above `sizfft` 512, and still does
  upstream.** It resets `lenfltr` to `nchan` after `makefbank` for `CRIT_BAND`
  but not for `SPECTROGRAM`, leaving it at `sizfft/2` while the summing loop
  indexes `nstart[NFMAX]`. At `sizfft` 1024 that returns **silently wrong
  numbers**; at 2048 it segfaults. Fixed in `xklspec_analysis.c` (the only body
  edit in that file) and it is a **no-op at or below 512**, so the golden
  fixtures are unaffected. `xkl.c`'s 512 cap on the DFT size is therefore
  **load-bearing, not stale** - 512 is the largest value that stayed in bounds.
- **`NFMAX` bounds the filter bank, and 257 is a 10-16 kHz number.** For
  `SPECTROGRAM` each channel is one DFT bin, so coverage is
  `NFMAX * (rate/2) / nsdftmag`: full Nyquist at 10 and 16 kHz, but only the
  lowest ~5.5 kHz at 44.1 kHz. Raised to 2049, which is a no-op below 16 kHz
  because `makefbank` breaks on `fcenter >= nsdftmag` first.
- **`sizfft` must scale with the sample rate.** It is the window in
  milliseconds resolved against the file's own rate, so a constant cannot
  serve 10, 16 and 44.1 kHz. `characterize` picks the next power of two at
  least as large as the window.
- **Window limits are real.** `lsp.c:458` caps the LPC/spectrogram path at 256
  samples, `:626` caps DFT at 512, because `getspec()` truncates rather than
  folds for `LPC_SPECT`; exceeding them makes `pcode()` read stale memory.
- **`float32` milliseconds cannot address this corpus.** Past 17.5 minutes two
  adjacent 16 kHz samples collapse onto the same value. Hence `int64` samples.
- **Canonical rate is 10 kHz** to match the legacy system, overridable per
  request.

## How to verify anything still works

```sh
./tests/run-all.sh          # build + numeric baseline + 45 property tests
```

Two complementary layers: `tests/capture-baseline.sh` answers *did anything
change* (SHA-256 per waveform/mode), `tests/python/` answers *is it still
valid*. A behaviour-preserving change keeps both green; a deliberate numeric
change fails the baseline only — review the new numbers, then
`./tests/capture-baseline.sh capture`.

The Arrow examples need `-DXKL_WS_BUILD_ARROW_EXAMPLE=ON`; their tests skip
cleanly without it.

## The work pool, and what it fixed

The handler used to run the DSP **synchronously on Drogon's event loop
thread**, which `xkl-ws-implementation.md` section 5 opens by forbidding.
Measured on 22 cores, before and after moving it to a bounded work pool:

| | before | after |
|---|---|---|
| `GET /health` idle | 0.69 ms | 0.34 ms |
| `GET /health` under 8 concurrent analyses | **547 ms** (max 1.3 s) | **0.37 ms** (max 4.4 ms) |
| head-of-line blocking factor | **794x** | **1.1x** |
| throughput at 1 / 4 / 16 / 64 workers | 555 / 1135 / 1189 / 1023 req/s | 916 / 2149 / 2508 / 1940 req/s |

The throughput ceiling was the mild symptom - it plateaued at four because
four event loops were all there were, however many clients waited. The severe
one was that a loop running DSP could not service *anything else*: a liveness
probe with a one-second timeout would fail under ordinary load and an
orchestrator would restart a service that was working perfectly.

**The queue is bounded on purpose.** An unbounded queue turns overload into
unbounded memory and unbounded latency - the request still runs, just long
after anyone wanted the answer. Past `limits.queue_depth` the service returns
`503` with `Retry-After` and a body naming the actual state. Verified end to
end: one worker with a queue of two accepted exactly three requests from a
32-way burst and refused the other 57.

`work_pool_threads` and `queue_depth` live in `config/config.yaml`; `0` means
`hardware_concurrency()` and `threads * 4` respectively.

## Set aside, with a plan

**[`synthesis-alignment.md`](synthesis-alignment.md)** — label a recording by
synthesising a labelled reference from its known text and warping it on with
DTW. Not scheduled. Written down because the key finding is easy to lose:
`syn/` (upstream xkl, `src/xkl_linux/syn/`; no longer copied here) is KLSYN88/93 *parameters to waveform only*, with no text front
end, and the plan turns on DTW absorbing duration error so no front end is
needed.

## Working notes

- **Git from Windows PowerShell**, not WSL — mixing them caused problems. Build
  and run commands go through `wsl -d Ubuntu`.
- **Editing a shell script through the Windows path clears its executable
  bit.** `chmod +x` afterwards.
- The repo is `speech-coder/xkl-ws`. The legacy original is
  `speech-coder/xkl`, read-only reference.
