# Continuing this project

Written for picking the work up in a fresh session, with no memory of previous
ones. Read this first; it points at everything else.

## Where things stand

The chain the project is building:

```
legacy algorithm  →  our port  →  Arrow emit  →  HTTP stream  →  client
    ✅ runs         ⚠️ wrong tree   ✅ proven      ❌ not built    ✅ proven
```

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

- **Task 12 — `common/spectrum.c`'s 17 function-local statics.** Needed
  regardless of which tree wins, since both call `pcode()`. All 17 are
  function-local statics inside `pcode()`/`srsolv()` with f2c-style names
  (`dpiv`, `dsum`, `idiag`, `kpiv`, plus loop counters held `static`); the fix
  is to make them automatic, and the work is *verifying* none carries state
  between calls.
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
- **Most legacy `.wav` files are not RIFF** — they use a native Klatt-lineage
  container. `wavio.c`'s `getWavWaveform()` dispatches all three formats; do not
  assume RIFF from the extension.
- **`makefbank` is not missing.** It is `lspecto/lspfbank.c:78`, taking an
  `int` mode and writing to file-scope arrays; `xklspec.c` calls the
  post-refactor `XSPECTRO *` form. Same function, two eras — the mode constants
  are byte-identical across both trees and `lspspec.c:135` / `xklspec.c:1438`
  carry the same `/* Actually just set nfr[] */` comment. `XSPECTRO` already has
  `nfr`/`nbw`/`nstart`/`ntot`. It is **not** in `xspec_util.c` — checked.
  Rename the port to `xkl_makefbank` or it collides with `lspfbank.o`.
- **`lspecto` cannot produce `CRIT_BAND`.** `getspec()` has no branch and
  `sizfft` is a `static` local, so it runs a zero-point FFT — measured 0
  non-zero values across 116,352 rows.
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

## Working notes

- **Git from Windows PowerShell**, not WSL — mixing them caused problems. Build
  and run commands go through `wsl -d Ubuntu`.
- **Editing a shell script through the Windows path clears its executable
  bit.** `chmod +x` afterwards.
- The repo is `speech-coder/xkl-ws` (private). The legacy original is
  `speech-coder/xkl`, read-only reference.
