# xkl-ws — Design Plan (v0.5)

**Status:** decided on the Arrow schema and the API tiering; open on the items
listed below. `xkl-ws` is the in-progress C++ acoustic-analysis web service,
developed with Claude Code. This document is a delta against a service that
already builds, not a greenfield plan.

**Changes in v0.5** — review pass against the codebase:
- Split the URL schema into two tiers; the path-based URL is the concierge's,
  not xkl-ws's (**C8**, §4.1). This resolved a three-way contradiction between
  the URL, the request envelope, and the content-addressed cache key.
- Made frame grids absolute and added `context_samples` (**C9**, §1.9) — the
  precondition for the concierge stitching independently-cached chunks.
- Canonical rate 8 kHz → 10 kHz, matching legacy so port-vs-original comparison
  needs no resampler; overridable per request (**C10**, §1.2). Sizing tables
  recomputed.
- HTTP caching by `ETag: <content_hash>`, not URL path (**C11**, §4.2).
- Added the `layer_id` derivation rule and collapsed four overlapping names to
  `type` + `layer_id` (§1.9).
- Answered the §9 questions on KV storage, annotation search, and time-interval
  retrieval (§7.1).
- Recorded that most legacy `.wav` files are not RIFF (§9.2) — affects
  `audio_decode` and the fixture set.

### Confirmed

| | Decision |
|---|---|
| C1 | The legacy C performs LPC, formants, F0, and spectrogram analysis **in software**. There was no DSP co-processor. The port reuses the legacy analysis code (§3) rather than reimplementing it. |
| C2 | Audio capture is **browser-based**, via the client microphone. xkl-ws performs no audio device I/O of any kind. |
| C3 | Spec functions 1, 3, and 5 (record, listen, listen-to-all) belong to `xkl-svelte-ui`, not to xkl-ws. |
| C4 | **The project keeps the name `xkl-ws`.** A rename to `xkl-ws` (bow, to Arrow's arrow) was considered and dropped: the service is already in active development under `xkl-ws`, and renaming mid-flight buys a pun at the cost of churn across the repo, config, and build. The design spec file remains `xkl-ws-design-notes.md`. |
| C5 | The analysis core is `lspecto/` + `common/spectrum.c` (~1,670 lines), **not** `xkl/`. `lspecto/` carries no X11 dependency; `xkl/` is Motif throughout. Confirmed by survey. |
| C6 | `xkl/src/{xkl_linux,xkl_macOs,xkl_windows}` are near-duplicate trees. Collapse to one; only `wavio.c` and `wavaudio.c` genuinely diverge, and the latter is dropped under C2. |
| C7 | **Arrow schema is decided: option A′** — tall layer table in Arrow IPC for wire and working file, Parquet for corpus, DuckDB as query engine only, pivot helpers and views shipped with the format. See §0 and §1. |
| C8 | **Two URL tiers, not one.** `project_id` / `version` / time-interval paths belong to xkl-concierge. xkl-ws is a pure function of `(source_uri, analyses[], params, range)` with no project, version, or user concept. The path-based URL in earlier drafts was the concierge's API written into the wrong document. See §4. |
| C9 | **Frame grids are absolute** — anchored at sample 0 of the source, never at a request's `t0`. A request selects grid points; it never defines the grid. Analyzers read `context_samples` around the requested range. This is what makes range-scoped results stitchable (§1.9). |
| C10 | **Canonical rate defaults to 10 kHz**, matching the legacy system, explicitly overridable per request via `source.resample_to`. Comparability against the original xkl is the priority: a resampler sitting between the port and its reference would muddy exactly the thing the golden fixtures test. A 5 kHz band also covers F5 (~4.5 kHz), which `lspecto/lsp.h:101` — *"Number of formants in 5 kHz"*, `nfcascade = 5` — was designed around. See §1.2. |
| C11 | **HTTP caching is by `ETag: "<content_hash>"`**, not by URL path — analysis params live in the body, so the path cannot be a correct cache key. |
| C12 | **Arrow C++ is an apt dependency**, not a source build: `libarrow-dev` / `libparquet-dev` 23.0.1 on Ubuntu 26.04 (verified). |
| C13 | **JSON with no `output.uri` returns layers inline, under `limits.inline_bytes`**, and `400` above it. The limit separates scalar tracks (f0+energy+zcr for 10 s ≈ 12 KB) from spectrograms (wideband 10 s ≈ 2.6 MB quantized); anywhere between the two works, so it is not a delicate number. |
| C14 | **xkl-ws holds no S3 credentials.** The concierge owns bucket credentials and mints presigned PUT/GET URLs; xkl-ws does plain HTTP against them and is never a credential boundary. The existing `S3Client` (SigV4) stays for standalone/CLI use and is **off by default**. See §5. |
| C15 | **`file://` is localhost-only.** Permitted only when the peer address is loopback — the Tauri desktop case, where UI and service share a machine, and local Python tests. Rejected with `403` otherwise, before any path resolution. Still confined to configured roots on top of that. See §5. |

### Still open

- How much of §4–§5 the existing controllers already implement.
  (Current state: `GET /health`, `GET`/`PUT /v1/waveforms/{id}/state`, a
  hand-rolled SigV4 `S3Client`, and a syntactic YAML `DocCheck`. None of the
  analysis surface exists yet; the waveform-state routes predate this design
  and are superseded by §4.)

### Resolved since v0.4

| Was open | Resolution |
|---|---|
| Where `lpc()` is defined | **There is no `lpc()`.** `common/spectrum.c` defines exactly two functions: `pcode()` (predictor coding — the LPC routine, declared in `spectrum.h:10`) and `srsolv()` (the linear solver it calls). |
| Canonical `xkl.sample_rate` — deliberate or inherited? | **Inherited, and wrong for this corpus.** No legacy file is at 8 kHz. See C10 and §1.2. |
| Is Arrow C++ available without a source build? | Yes — C12. |

---

## 0. The one thing to settle first

The spec says the Arrow IPC response should contain "all the analysis
parameters record batches." **An Arrow IPC stream cannot do that directly.** A
stream (and a file) carries exactly one Schema message, and every record batch in
it must conform to that schema. A waveform layer, a 257-bin spectrogram, an F0
track, and a word tier have four incompatible natural schemas.

So the single-file goal forces a choice. The rest of the design follows from it,
which is why it comes first.

### Options

| | Approach | Single file | Standard readers | Streamable | Partial/resumable |
|---|---|---|---|---|---|
| A | **Tall "layer chunk" table** — one schema, one row per chunk of one layer | yes | yes | yes | yes |
| B | Multiple IPC streams concatenated + manifest framing | yes | no (custom) | yes | yes |
| C | Wide schema, one column per layer | no (rate mismatch) | yes | poorly | no |
| D | One `.arrow` per layer + `manifest.json`, zipped | no | yes | yes | yes |

### Decision: A′

**A′ = option A on disk, plus pivot helpers and DuckDB views shipped with the
project so consumers see the natural per-layer schemas.**

Option A is the only one that satisfies "single persistent arrow IPC file that
can be reloaded, replayed, modified, extended, and shared" while still opening
cleanly in `pyarrow`, `arrow-js`, and DuckDB. The cost is that the payload is
type-erased into a `large_list<float32>`, and clients pivot a layer into its
natural shape on read.

The prime on A′ is not decoration. If the pivot is left to each consumer, every
one of them reinvents the reshape and gets row-major order wrong at least once.
The decoders and views are **part of the format deliverable**, not an exercise
for the reader — roughly two days of work across Python, JS, and SQL (§1.8).

DuckDB is the query engine over this, never the container. A `.duckdb` file is
the one format that could hold heterogeneous schemas in a single file, but its
forward compatibility is best-effort by design, it cannot be streamed
progressively down an HTTP response, and duckdb-wasm is a multi-megabyte bundle
whose HTTP layer does blocking sequential range reads. For an archive intended
to outlive the tool, an open specification with many independent implementations
is the right bet. A `.duckdb` file as disposable local scratch is fine —
`EXPORT DATABASE` round-trips to Parquet in one line, so nothing is locked in.

Use **Parquet, partitioned by `layer_id`**, for the corpus layer (§7). Same
logical schema, better for cross-file DuckDB queries.

---

## 1. Canonical Arrow schema

One schema, versioned, stable. All timing expressed in **canonical samples** —
integers referenced to a single `sample_rate` in schema metadata. This avoids
nanosecond rounding (1/44100 s is not integral in ns) and gives every layer,
including annotations, one exact timing convention.

```
layer_id  : dictionary<int32, utf8>   "wave.pcm", "f0.acf", "spec.stft.n1024.h256", "tier.words"
kind      : dictionary<int32, utf8>   samples | frames | points | intervals | coeffs | embedding
seq       : int32      chunk ordinal within layer, 0-based, contiguous
t0        : int64      start, canonical samples
t1        : int64      end, exclusive, canonical samples
hop       : int32      stride in canonical samples; 0 = irregular
n         : int32      frames in this chunk (samples for kind=samples; 1 for points/intervals)
dim       : int32      values per frame
values    : large_list<float32>   nullable; row-major, length n*dim
blob      : large_binary          nullable; lossless PCM, quantized embeddings, opaque payloads
text      : utf8                  nullable; JSON for annotation layers
```

Exactly one of `values` / `blob` / `text` is non-null per row. A union by
convention rather than by Arrow union type — simpler for every reader, and
`dim`/`n` already carry the shape.

**"Tall" means layers stacked as rows, not one row per sample.** Each row holds
an entire *chunk* — thousands of values in one `large_list<float32>` cell, stored
by Arrow as a contiguous buffer plus an offset, physically about as compact as a
raw C array. A one-second utterance with waveform, formants, F0, and a word tier
is six rows, not sixteen thousand.

### 1.1 Worked example

One second at the canonical 10 kHz, so 10,000 samples. Formants and F0 on a
10 ms hop (100 samples), giving 100 frames:

| layer_id | kind | seq | t0 | t1 | hop | n | dim | payload |
|---|---|---|---|---|---|---|---|---|
| `wave.pcm` | samples | 0 | 0 | 5000 | 1 | 5000 | 1 | `values` — 5000 floats |
| `wave.pcm` | samples | 1 | 5000 | 10000 | 1 | 5000 | 1 | `values` — 5000 floats |
| `formants` | frames | 0 | 0 | 10000 | 100 | 100 | 4 | `values` — 400 floats |
| `f0.acf` | frames | 0 | 0 | 10000 | 100 | 100 | 1 | `values` — 100 floats |
| `tier.words` | intervals | 0 | 1000 | 4000 | 0 | 1 | 0 | `text` — `{"label":"hello"}` |
| `tier.words` | intervals | 1 | 4000 | 9000 | 0 | 1 | 0 | `text` — `{"label":"world"}` |

Six rows, one schema. The formant row's 400 floats are row-major:
`f1,f2,f3,f4` for frame 0, then frame 1, and so on. Arrow stores that list as
one contiguous float buffer plus an offset — physically about as compact as a
raw C array.

**There is no timestamp column anywhere.** Timing is implied by `t0` and `hop`,
which is exactly why the same three columns describe a 10 kHz waveform, a
100 Hz frame track, and an irregular annotation without contradiction.

### 1.2 Analysis Layer catalogue

Every analysis layer type differs only in `hop`, `n`, and `dim`. Assuming the
canonical 10 kHz rate (0–5 kHz analysis band) and `n_fft = 512` → 257 bins at
19.5 Hz resolution:

| layer_id | kind | hop (samples) | n per second | dim | payload |
|---|---|---|---|---|---|
| `wave.capture` | samples | 1 | capture rate | 1 | `values` f32 |
| `wave.pcm` | samples | 1 | 10,000 | 1 | `values` f32 |
| `spec.stft.nb` | frames | 50 (5 ms) | 200 | 257 | `blob` u8 |
| `spec.stft.wb` | frames | 10 (1 ms) | 1,000 | 257 | `blob` u8 |
| `spec.reassigned` | frames | 10 | 1,000 | 257 | `blob` u8 |
| `fbank.mel` | frames | 100 | 100 | 40 | `values` f32 |
| `lpc.coef` | frames | 100 | 100 | order+1 | `values` f32 |
| `formants` | frames | 100 | 100 | 4–5 | `values` f32 |
| `f0.acf` | frames | 100 | 100 | 1 | `values` f32 |
| `energy.rms` | frames | 100 | 100 | 1 | `values` f32 |
| `zcr` | frames | 100 | 100 | 1 | `values` f32 |
| `slice.spectrum` | frames | 0 | 1 | 257 | `values` f32 |
| `tier.*` | intervals | 0 | — | 0 | `text` JSON |

Narrowband and wideband coexist as **separate layers with different hops** —
which matters for Klatt-lineage work, where the 45 Hz and 300 Hz analysis
bandwidths are read side by side. A wide schema could not hold both; here they
are two `layer_id` values and nothing special happens.

#### Choosing the canonical rate (C10)

The v0.4 draft assumed 8 kHz. Nothing in the corpus justifies that — surveying
the legacy waveform set gives 10 kHz (`heavens_ms`, `heavens_standard`),
16 kHz (`xkl-caldo-ghiaccio`), and 44.1 kHz (`LDN_II_1`). The legacy system was
built around **10 kHz**: `lspecto/lsp.h:101` sets `nfcascade = 5` with the
comment *"Number of formants in 5 kHz"*, i.e. five formants inside a 5 kHz
Nyquist band, the classic Klatt configuration.

**Default 10 kHz**, overridable per request via `source.resample_to`.

The decisive requirement is comparability with the original. The whole premise
of this port is that it reuses the legacy numerics, and the golden fixtures
(§6) are what make that claim verifiable rather than aspirational. Running the
port at a different canonical rate from the legacy binary would put a resampler
between the two sides of every comparison — muddying exactly the thing the test
exists to measure. Matching the legacy rate removes that variable entirely.

The 8 kHz assumption also had a real defect that 10 kHz does not: a 4 kHz band
puts F5 (~4.5 kHz) out of reach. At 10 kHz the 5 kHz band covers it, which is
what `nfcascade = 5` presumes.

The counter-argument for 16 kHz is modern interoperability — it is what browser
capture downsamples to cleanly and what speech ML models in the
embedding/prediction layers expect. That is a real need, but it is served by the
override rather than the default: `xkl.sample_rate` is per-file schema metadata,
so a corpus may legitimately hold files at several canonical rates, and
cross-file queries read the rate from metadata rather than assuming one. ML
layers can request 16 kHz explicitly; the comparison-against-legacy path, which
is on the critical path now, gets the default.

### 1.3 Alignment is arithmetic, not a join

To read the pitch value at wideband spectrogram frame 500:

```
t = spec.t0 + 500 * spec.hop      # 500 * 10  = 5000 samples = 500 ms
i = (t - f0.t0) / f0.hop          # 5000 / 100 = frame 50
```

Integer arithmetic, exact, no join and no floating-point timestamp comparison.
With `timestamp_ms` columns this becomes matching 62.5 ms against 62 ms, which is
the classic source of one-frame drift in cursor tracking. Nothing in the format
enforces alignment because nothing needs to: each layer states its own grid, and
grids relate by division.

### 1.4 Space requirements

Per second of audio, 10 kHz canonical, 257 bins, `float32` unless noted:

| Layer | Per second | Per 10 s |
|---|---|---|
| `wave.pcm` | 40 KB | 400 KB |
| `spec.stft.wb` f32 | 1,028 KB | 10.3 MB |
| `spec.stft.nb` f32 | 206 KB | 2.1 MB |
| `fbank.mel` (40 ch) | 16 KB | 160 KB |
| `lpc.coef` (order 14) | 6 KB | 60 KB |
| `formants` | 1.6 KB | 16 KB |
| `f0` / `energy` / `zcr` (each) | 0.4 KB | 4 KB |
| `tier.*` | ~0.1 KB | ~1 KB |
| **total, f32 throughout** | **~1.30 MB** | **~13.0 MB** |

Note that only `wave.pcm` scales with the canonical rate. Spectrogram size is
frames/second × bins, and frames/second is set by `hop_ms`, not by the sample
rate — so the choice of canonical rate barely moves the file total. What moves
it is `n_fft`.

Every table in §1.4–§1.6 and §7 is generated by `tests/sizing-model.py`; re-run
it rather than re-deriving by hand if the rate or `n_fft` changes:

```sh
python3 tests/sizing-model.py --rate 16000 --nfft 1024
```

**The two spectrograms are ~95% of the file. The three scalar tracks together
are 0.1%.** Every sizing decision that matters is about the spectrogram;
optimizing anything else is polishing a rounding error.

### 1.5 Quantize the spectrogram — and why that is not a compromise

Log-magnitude has perhaps 60–70 dB of useful range. `uint8` at 0.25 dB steps
covers 64 dB, is visually indistinguishable on screen, and is 4× smaller.

The reason this is safe rather than lossy-in-the-bad-sense:

> **The stored spectrogram is a display artifact, not an analysis product.**

When the user clicks a point and requests a spectral slice, `POST /spectral-slice`
recomputes that single frame from `wave.pcm` at full float precision. No
measurement is ever taken off the quantized image. The file therefore carries a
display-resolution spectrogram *plus* the full-precision waveform it came from,
and any measurement recomputes from source.

Layers where precision is the measurement — `f0`, `energy`, `formants`,
`lpc.coef`, `slice.spectrum` — stay `float32` in `values`. Only rendered
spectrograms use quantized `blob`.

| Layer | f32 per 10 s | u8 per 10 s |
|---|---|---|
| `spec.stft.wb` | 10.3 MB | 2.6 MB |
| `spec.stft.nb` | 2.1 MB | 0.5 MB |
| **file total** | **13.0 MB** | **3.7 MB** |

Encoding is declared per layer:

```
xkl.layer.spec.stft.wb.dtype     "u8_db"
xkl.layer.spec.stft.wb.db_floor  "-70"
xkl.layer.spec.stft.wb.db_step   "0.25"
```

### 1.6 Chunking and viewport scoping

**Chunk frame layers along time at ~256 frames.** For a spectrogram that is
256 × 257 × 1 byte ≈ 64 KB per row — small enough to stream and render as a
vertical strip on arrival, large enough that per-row overhead disappears. A
10-second wideband layer becomes 40 rows. (The target is the ~64 KB row, not
the frame count: at a different bin count, adjust frames per chunk to hold it.)

**Chunk boundaries are on the absolute grid** (§1.9), at frame indices that are
multiples of the chunk size counted from sample 0 — never from the request's
`t0`. Two requests covering overlapping ranges therefore emit byte-identical
rows for the overlap, which is the property the concierge relies on when it
stitches cached chunks (§7.1).

**Spectrograms are viewport-scoped for anything long.** At 257 KB/s quantized,
a 90-minute recording's wideband layer is ~1.4 GB — never compute it whole. Use
the `range` field in the request (§4) to compute the visible span, and let
`limits.max_output_bytes` reject the rest. Scalar tracks are cheap enough
(0.4 KB/s) to always compute whole-file; that asymmetry is the intended usage
pattern, not an edge case.

### 1.7 Two conventions worth stating explicitly

**Row-major means frame-contiguous.** All 257 bins for frame 0, then frame 1.
A time slice is one contiguous read, which is the common operation — cursor
moves, extract a column. Pulling one frequency bin across all time is strided
and rarer. Reversing this later is painful, so it belongs in the schema docs.

**Scalar tracks stay separate layers.** Pitch, energy, and ZCR share a hop and
could be packed as one layer with `dim=3`. Don't. They come from different
analyzers with different parameters, so they need different cache keys — you
want to recompute F0 with a new `min_hz` without invalidating energy. Row
overhead is a few hundred bytes against a multi-megabyte file; separate layers
cost nothing and buy independent invalidation and resume.

### Schema metadata (key/value)

```
xkl.format.version              "1"
xkl.sample_rate                 canonical analysis rate, Hz
xkl.source.uri                  original URL
xkl.source.sha256               content hash of decoded PCM
xkl.source.duration             canonical samples
xkl.source.capture_rate         rate as recorded, before resampling
xkl.source.codec                "pcm_f32" | "pcm_s16" | ... ; lossy codecs rejected
xkl.resampler                   implementation + version + quality, e.g. "soxr/0.1.3/VHQ"
xkl.request                     full JSON request, verbatim
xkl.created_at                  RFC3339
xkl.layer.<id>.params           JSON, the exact parameters that produced the layer
xkl.layer.<id>.units            "Hz" | "dB" | "s" | ...
xkl.layer.<id>.dtype            "f32" | "u8_db" | ...
xkl.layer.<id>.status           "complete" | "partial" | "failed:<reason>"
```

Per-layer params live in schema metadata, not in a row column — they are
per-layer, not per-chunk, and keeping them out of the rows avoids repeating a
JSON blob thousands of times.

### The `_manifest` row

**The final record batch of every response is a single row with
`layer_id = "_manifest"`, `text = <JSON>`.** This exists because in streaming
mode the schema (and therefore `xkl.layer.*.status`) is written before any
analyzer has run — a later failure can't retroactively edit it, and the HTTP
status is already sent. The manifest row carries the authoritative per-layer
status, cache keys, and timings.

It also doubles as the resume token: a client posts a previous manifest back and
the planner skips every node already present (§4).

### 1.8 Pivot helpers — part of the deliverable

Three routines cover every layer kind. Frame layers:

```python
def pivot_frames(rows, names):
    ts, vals = [], []
    for r in sorted(rows, key=lambda r: r["seq"]):
        m = np.asarray(r["values"], np.float32).reshape(r["n"], r["dim"])
        ts.append(r["t0"] + np.arange(r["n"]) * r["hop"])
        vals.append(m)
    t, m = np.concatenate(ts), np.concatenate(vals)
    return pa.table({"t_samples": t, **{n: m[:, i] for i, n in enumerate(names)}})
```

Sample layers skip the reshape and concatenate. Interval layers parse `text` and
use `t0`/`t1` directly. Quantized layers add
`db_floor + blob * db_step` before returning.

Ship all three in **Python** (`pyarrow` + `numpy`), **JS** (`arrow-js`, returning
`Float32Array` views suitable for `AudioBuffer` and canvas), and **SQL** (DuckDB
views, so `SELECT * FROM formants WHERE f1_hz > 500` works directly against the
Parquet corpus).

### 1.9 Absolute grids, context samples, and layer identity

Three rules that are cheap to state now and very expensive to retrofit, because
every cached chunk and every KV key depends on them.

**Grids are absolute.** Every frame layer's grid is anchored at sample 0 of the
source and defined entirely by `hop`. A request never defines a grid; it selects
which grid points to compute. Frame *k* is always centered at `k * hop`
regardless of what range was asked for.

**Analyzers read context beyond the requested range.** A frame centered near
`t0` needs signal before `t0` — half a window, plus any lookahead the analyzer
requires (autocorrelation F0 needs a full pitch period; LPC needs its window).
Each analyzer declares `context_samples`, the planner widens the decode span
accordingly, and only frames whose centers fall inside the request are emitted.

Without these two rules, `analyze(range=[1200,1750])` and
`analyze(whole)[1200:1750]` disagree at the seams — frames near a range edge
would be computed against zero-padding instead of real signal. With them, a
range-scoped result is indistinguishable from a slice of the whole-file result,
and that equivalence is exactly what makes the concierge's stitching of
independently-cached chunks correct rather than approximately correct.

**`layer_id` is derived deterministically from type plus salient params.**
`spec.stft` with `n_fft=1024, hop_ms=16` becomes `spec.stft.n1024.h256`. The
mapping must be canonical, because both the content-addressed cache key (§4) and
the concierge's KV key (§7.1) are built from it — two clients sending identical
params in different JSON key order must produce the same id. Rules:

- Each analyzer declares which of its params are *salient* (change the output
  shape or grid) versus merely *incidental*. Only salient params enter the id.
- Salient params are appended in the analyzer's declared order, never in JSON
  order, as `<shortname><value>` segments joined by `.`.
- Values are canonicalised first (integers as decimal, no leading zeros;
  enumerations lowercased) so `hamming` and `Hamming` cannot diverge.
- `/capabilities` publishes each analyzer's salient-param list and short names,
  so clients and the concierge can compute an expected `layer_id` without
  calling the service.

Note that `type` and `layer_id` are distinct and both are needed: `type` selects
the analyzer (`spec.stft`), `layer_id` names one parameterised output of it
(`spec.stft.n1024.h256`). Earlier drafts used four names for these two things —
`analysis_type`, `analysis_layer_id`, `layer_id`, `type` — which is why the KV
key in the design notes carried both `analysis_type` and `layer_id` redundantly.
Standardise on `type` and `layer_id`; the first is recoverable from the second.

### Why this shape wins

Adding a new analysis type means appending rows with a `layer_id` nobody has
seen. No schema migration, no rewrite, no coordination with existing layers —
old readers skip it, new readers use it, and last year's file still opens. That
single property is what makes "incrementally add analysis types" and "resume
partial analysis" fall out of the format instead of needing machinery on top of
it.

### Composing Arrow Responses via Xkl-Concierge

The A′ schema is compatible with KV-backed storage and reassembly, and in fact
that compatibility is one of its stronger arguments — see §7.1 for the key
design, the reassembly procedure, and annotation search.

## 2. Component layering

Three libraries, one binary. The boundary that matters is that **no legacy C is
compiled into anything that knows about HTTP.**

```
xkl-ws            Drogon handlers, content negotiation, URI I/O, cache, work pool, Arrow emission
   |
libxkl-analysis    C++: RAII, typed params, analyzer registry, Arrow emission
   |
libxkl-core        original xkl C, minimally modified, pure computation, no I/O
```

`libxkl-core` must not open files, read argv, print, or exit. Legacy DSP code
usually does all four — measured here (`grep -cE 'printf|fopen|fprintf|exit\(|scanf'`):
`spectrum.c` and `lspdft.c` are already clean at 0, while `lspformant.c` has 5,
`lspgetf0.c` 14, and `lspfbank.c` 17. Those are diagnostic prints and error
paths rather than data I/O, so the conversion is to a status return plus a
logging callback, not a redesign.

### Suggested Repo layout

```
xkl-ws/
  CMakeLists.txt
  cmake/                       FindDrogon, FindArrow, toolchain
    legacy/                original xkl C, original names + comments preserved
      PROVENANCE.md            file-by-file origin, upstream commit, local deltas
  src/
    core/                      extern "C" shims, context structs, global audit
    analysis/
      registry.{h,cc}
      planner.{h,cc}           DAG resolution + cache lookup
      arrow_sink.{h,cc}        LayerSink -> RecordBatch
      analyzers/
        waveform.cc  f0_acf.cc  lpc.cc  stft.cc  mel.cc  formants.cc
        energy.cc    zcr.cc     annotations.cc
    io/
      uri_reader.{h,cc}        file:// http:// https:// s3://
      uri_writer.{h,cc}
      audio_decode.{h,cc}
    service/
      controllers/             health.cc  analyze.cc  waveform.cc  spectral_slice.cc  capabilities.cc
      negotiation.{h,cc}
      cache.{h,cc}             TTL + LRU, content-addressed
      workpool.{h,cc}
      config.{h,cc}            YAML + env
  tests/
    http/                      *.http, VS Code REST Client
    python/                    pytest + pyarrow + duckdb
    fixtures/                  golden outputs captured from legacy xkl
  config/xkl-ws.example.yaml
```

### 2.1 Audio capture, transport, and playback (client side)

Capture is browser-based (**C2**), so xkl-ws links no audio device library and
opens no device node. This section defines the contract the UI must meet, because
several of its constraints are easy to get wrong and expensive to discover late.

**Capture must be raw PCM, not `MediaRecorder`.** `MediaRecorder` defaults to
WebM/Opus — a lossy perceptual codec at roughly 48–128 kbps. Opus reshapes the
spectral fine structure that LPC and formant estimation read, so analysis of an
Opus-transcoded signal partly measures the codec. Capture through an
`AudioWorkletNode`, take `Float32Array` frames off the worklet port, and never
let a perceptual codec into the pipeline. This is a hard requirement, not a
quality preference.

**Resample server-side.** Browsers run `AudioContext` at 48 kHz (sometimes
44.1), rarely at the analysis rate. Resampling in the browser makes the result a
function of the user's engine and version, which breaks reproducibility and
poisons the content-addressed cache key (§4). The server resamples with one
versioned implementation, and the resampler identity is part of the cache key.

**Nothing is discarded.** The capture-rate signal is retained as its own layer:

| Layer | Contents |
|---|---|
| `wave.capture` | PCM at the original capture rate, exactly as recorded |
| `wave.pcm` | resampled to the canonical analysis rate; all analysis derives from this |

`xkl.source.capture_rate` and `xkl.resampler` (name + version + quality setting)
go in schema metadata so any result can be traced back to the raw signal.

**Transport.** Client → `xkl-concierge` → object store → xkl-ws receives a
URI. This keeps xkl-ws's "the source is a URI" contract uniform, so the content
hash, cache, and resume logic have exactly one input path. A direct
`multipart/form-data` upload to xkl-ws stays available for CLI and standalone
use, and is treated internally as "write to temp URI, then proceed normally."

**Playback needs no new route.** The `wave.pcm` (or `wave.capture`) layer read
via `arrow-js` yields a `Float32Array` that goes straight into an `AudioBuffer`.
Spec functions 3 and 5 are Web Audio calls over data the UI already holds.

---

## 3. Legacy C integration

Put original names, original comments, provenance breadcrumbs,
bugfixes and improvements in separate reviewable commits.

### What gets ported, and what gets dropped

The analysis routines are the reason this port exists — LPC, formant
tracking, autocorrelation F0, spectrogram framing. Those are original xkl.

Three categories are **deleted, not ported**, and should be excluded during the
original xkl pass rather than carried in and disabled:

- **Audio device I/O** — anything touching `/dev/audio`, `/dev/dsp`, `SNDCTL_*`
  ioctls, or a original xkl audio library. Superseded by browser capture (**C2**).
- **Motif/X11 presentation** — widgets, callbacks, the knob control, drawing.
  Superseded by `xkl-svelte-ui`.
- **File-format and CLI plumbing** — argv parsing, bespoke header readers.
  Superseded by §5's URI layer.

The value being extracted is the numerics. Dropping the other three categories
removes most of what makes a 1990s Motif application hard to build today; the
survey grep for device and Motif references (§9) is what sizes this.

### original xkl discipline

- The `legacy/` subdirectory mirrors the original xkl directory structure.
- `PROVENANCE.md` records, per file: source path in `xkl`, date, and a list of
  local deltas with commit SHAs.
- Every local edit is wrapped:

```c
/* xkl-ws: <what and why> — see commit <sha> */
```

- Three commit prefixes, never mixed in one commit:
  - `legacy(port):` — mechanical changes required to compile/link (headers,
    `const`, K&R → prototypes). No behaviour change.
  - `legacy(fix):` — genuine bug. Requires your approval, includes a test that
    fails before and passes after.
  - `legacy(perf):` — optimisation. Includes a benchmark in the commit message
    and is separately revertible.

### Global state — the main hazard

Legacy DSP C typically holds file-scope buffers, cached window tables, and
"initialised?" flags. Any of those makes an analyzer non-reentrant, which is
fatal for a concurrent service.

Audit first, decide per-function:

```bash
nm -g --defined-only build/libxkl-core.a | grep -E ' [BbDdCc] '
```

Ladder, cheapest first:

1. **Read-only after init** (window tables, twiddle factors) — compute once at
   startup, mark `const`. Safe, no refactor.
2. **Few mutable globals** — thread them into an `XklCtx *` first argument.
   Mechanical, `legacy(port):`.
3. **Many, entangled, high-risk** — register the analyzer as `serialized: true`
   and take a per-analyzer mutex. Correct immediately, slow. File a TODO; fix
   later under `legacy(perf):`.

The registry carries the `serialized` flag so the work pool honours it without
the analyzer knowing.

#### First-pass audit results

Run against the prebuilt objects already in `legacy/`
(`nm --defined-only <obj> | grep -E ' [BbDdCc] '`), splitting GCC's
`name.N` mangling (function-local `static`) from true file-scope symbols:

| Object | Total | fn-local static | file-scope | Disposition |
|---|---:|---:|---:|---|
| `common/wavio.o` | 0 | 0 | 0 | **clean** — tier 1 |
| `common/wavdata.o` | 0 | 0 | 0 | **clean** — tier 1 |
| `common/getargs.o` | 0 | 0 | 0 | clean; dropped anyway (CLI) |
| `common/spectrum.o` | 17 | 17 | 0 | tier 2 — see below |
| `lspecto/lspgetf0.o` | 2 | 1 | 1 | tier 2, trivial |
| `lspecto/lspspec.o` | 8 | 1 | 7 | tier 2 |
| `lspecto/lspdft.o` | 13 | 11 | 2 | tier 1–2 (likely tables) |
| `lspecto/lspformant.o` | 16 | 0 | 16 | tier 2 — all true globals |
| `lspecto/lspfbank.o` | 18 | 10 | 8 | tier 2 |
| `lspecto/lsp.o` | 88 | 11 | 77 | **dropped** (driver/UI) |
| `lspecto/lspgrid.o` | 24 | 1 | 23 | **dropped** (X11 plotting) |
| `lspecto/lspscrip.o` | 16 | 0 | 16 | **dropped** (scripting/CLI) |
| `common/wavaudio.o` | 10 | 6 | 4 | **dropped** (device I/O, C2) |

**This materially de-risks M1.** Of the 212 mutable globals in `common/` +
`lspecto/`, 138 sit in the four objects that §3's delete list already excludes —
the driver, the X11 plotting layer, the script interpreter, and the audio device
code. The code actually being ported carries **74**, split 40 function-local
static / 34 file-scope. Nothing lands in tier 3; no analyzer looks like it needs
`serialized: true` on current evidence.

**`syn/` is a different story, and it is not on the M1–M4 path.** The Klatt
synthesizer adds 432 more mutable globals (`synparwav.o` alone has 233, all
file-scope; `syn.o` 115), which is characteristic of that codebase's design.
`POST /synthesize` is deferred, and when it arrives it is the one component that
should be expected to start life as `serialized: true` and stay there until
someone deliberately invests in threading a context through it. Sizing the
synthesis milestone off the analysis-core numbers above would badly underestimate
it.

Two specifics worth knowing before M1 starts:

- **`spectrum.c` — the LPC core — is non-reentrant, but mechanically so.** All
  17 of its mutable globals are function-local statics inside `pcode()` and
  `srsolv()`, with names (`dpiv`, `dsum`, `idiag`, `kpiv`, `phi00`, plus loop
  counters `i`, `j`, `k` held as `static`) that are the signature of a
  mechanically translated Fortran routine. The fix is to make them automatic;
  the work is verifying that none deliberately carries state between calls,
  which for f2c-style scratch variables is very unlikely but must be checked
  rather than assumed.
- **`lsp.h` and `lspscrip.h` declare 18 `static` variables in headers** — e.g.
  `lsp.h:101`, `static int nfcascade = 5;`. Each translation unit including
  those headers gets its own private copy, so "the" value is per-TU rather than
  per-program. These must become `const`, or context-struct fields, during the
  port; leaving them is a source of bugs that will not reproduce consistently.

The audit script is `tests/audit-globals.sh`; re-run it as files move or after
any `legacy(port):` commit that is supposed to reduce these counts.

---

## 4. The route framework

The spec asks for "a common API route framework that supports multiple analysis
layer types." Concretely: one generic engine, with the named routes as thin presets
over it.

### 4.1 Two tiers (C8)

Earlier drafts specified a single path-based URL carrying `project_id`,
`analysis_layer_id`, a time range, and `version`. That URL is real and useful —
but it is **xkl-concierge's** API, not xkl-ws's, and writing it into this
document produced a design that contradicted itself in three ways:

| Path-based URL implies | Request envelope (§4.3) implies |
|---|---|
| one `analysis_layer_id` per call | `analyses[]` — an array |
| `{project_id}` identifies the audio | `source.uri` identifies the audio |
| `{version}` chosen by the client | identity is `sha256(source ‖ type ‖ params ‖ deps)` |

The envelope wins, because the DAG planner (§4.4) is the whole point: one
request for formants + F0 + spectrogram decodes and resamples **once** and
shares `wave.pcm` across all three. One-layer-per-request either recomputes that
shared prefix on every call or rebuilds the sharing inside the cache anyway.
A `GET` also cannot carry the envelope — GET-with-body has no defined behaviour
across proxies and caches.

So:

```
xkl-svelte-ui  ->  xkl-concierge                                 ->  xkl-ws
                   GET /projects/{pid}/layers/{lid}/{version}/...     POST /analyze
                   owns: namespace, versions, KV store,               owns: source.uri -> Arrow
                         time index, annotation search                pure function, no identity
```

The concierge translates a UI request into the appropriate xkl-ws call. xkl-ws
has no concept of a project, a version, or a user, which is what makes "every
route is stateless" true rather than aspirational.

**Identity across the tiers is two-level**, which gives dedup for free —
re-running an identical analysis creates a new version pointing at the same
blob:

```
concierge:  project/layer/version  ->  content_hash
xkl-ws:     content_hash           ->  arrow bytes
```

This also dissolves the apparent conflict between content-addressing and
`{version}`. They are different things: the content hash answers *"have I
computed this exact thing before?"*; the version answers *"which revision does
the user want to see?"*. Both are needed, and they live in different services.

### 4.2 Caching, and why the path is not the key (C11)

Analysis params live in the body, so two requests to the same path with
`n_fft=512` and `n_fft=2048` would collide in any HTTP cache. Rather than
forcing every parameter into a query string, xkl-ws returns
`ETag: "<content_hash>"` on analysis responses and honours `If-None-Match`.
That keys HTTP caching on exactly the value that determines the bytes, and
`304 Not Modified` handling comes free.

`GET /results/{content_hash}` is the corresponding read route: immutable by
construction, so it can be served with `Cache-Control: immutable` and cached
indefinitely by any intermediary.

### 4.3 Time semantics

Two request shapes, matching how the analyses are actually used:

| Shape | Meaning |
|---|---|
| single `t0` | one frame **centered at** `t0` — the cursor case (LP spectrum, spectral slice) |
| `range: {t0_ms, t1_ms}` | every frame on the absolute grid (§1.9) whose center falls in `[t0, t1)` |

Times are **milliseconds at the API boundary**, because a client cannot know the
canonical sample rate before it asks. The server resolves ms to canonical
samples with one documented rounding rule and echoes the resolved sample range
back in the `_manifest`. Clients must never derive frame indices from the
milliseconds they sent — that is the one-frame-drift bug §1.3 exists to prevent.


### 4.4 Analyzer interface

```cpp
struct AnalyzerSpec {
  std::string              type;          // "f0.acf"
  std::vector<std::string> deps;          // {"wave.pcm"}
  bool                     serialized;    // legacy reentrancy escape hatch
  int                      context_samples; // signal needed either side of a range (§1.9)
  std::vector<std::string> salient_params;  // params that enter layer_id, in id order
  nlohmann::json           param_schema;  // JSON Schema; served by /capabilities
  ParamsPtr (*parse)(const nlohmann::json&);          // validate + defaults
  std::string (*layer_id)(const Params&);             // canonical, per §1.9
  std::string (*cache_key)(const Ctx&, const Params&);
  Status    (*run)(const Ctx&, const Params&, LayerSink&);
};
```

`LayerSink::emit(layer_id, kind, seq, t0, t1, hop, n, dim, span<float>)` is the
only way an analyzer produces output. It never sees Arrow, HTTP, or the cache.

### 4.5 Request body envelope

```json
{
  "source": { "uri": "file:///data/utt001.wav", "channel": 0, "resample_to": 16000 },
  "session_id": "s-8c1f",
  "resume_from": { "...previous _manifest..." },
  "analyses": [
    { "type": "wave.pcm" },
    { "type": "f0.acf",   "params": { "min_hz": 60, "max_hz": 400, "hop_ms": 10 } },
    { "type": "spec.stft","params": { "n_fft": 1024, "hop_ms": 5, "window": "hamming" } },
    { "type": "lpc",      "params": { "order": 14, "preemph": 0.97 } },
    { "type": "formants", "params": { "n": 5 } }
  ],
  "range": { "t0_ms": 1200, "t1_ms": 1750 },
  "output": { "uri": "s3://corpus/utt001.arrow", "if_exists": "replace" }
}
```

### 4.6 Planner

1. Expand requested analyses with transitive `deps` (`formants` → `lpc` →
   `wave.pcm`).
2. Topologically sort. Widen the decode span by the maximum `context_samples`
   over the resolved node set (§1.9), so range-scoped frames near an edge are
   computed from real signal.
3. Compute each node's **content-addressed key**:

   ```
   key = sha256( source_sha256 ‖ type ‖ canonical_json(params) ‖ sorted(dep_keys) )
   ```

   Deterministic and dependency-aware, so it is valid across replicas, gives free
   dedup, and makes `resume_from` a pure set difference. It also means the
   session cache is an optimisation, never a correctness requirement — which is
   what keeps the routes genuinely stateless as the spec demands.
4. Skip nodes present in cache or in `resume_from`; submit the rest to the work
   pool respecting topological order and the `serialized` flag.
5. Stream each layer to the sink as it completes; emit `_manifest` last.

### 4.7 Routes

The complete xkl-ws surface. Note there is no `project_id` and no `version`
anywhere in it — those are concierge concepts (§4.1).

| Route | Purpose |
|---|---|
| `GET /health` | version, uptime, requests served, started-at, queue depth |
| `GET /capabilities` | analyzer registry, JSON Schema and salient-param list per analyzer |
| `POST /analyze` | the generic engine above |
| `POST /waveform` | preset: `analyses: [wave.pcm]` |
| `POST /spectral-slice` | preset: single frame centered at `t0`, always f32 (§1.5) |
| `GET /results/{content_hash}` | fetch a previously computed result; immutable |
| `POST /synthesize` | later; returns `audio/wav` |

`/capabilities` is worth building early even though the spec doesn't list it —
it's what lets `xkl-svelte-ui` generate parameter forms instead of hardcoding
them, it's the contract the concierge validates against, and it's what lets both
compute an expected `layer_id` without calling the service (§1.9).

The existing `GET`/`PUT /v1/waveforms/{id}/state` routes predate this design.
They were the MVP walking skeleton that proved the S3 path end-to-end; they are
superseded by `POST /analyze` plus `output.uri` and should be removed once
`/analyze` lands, not extended.

### 4.8 Content negotiation

| `Accept` | Behaviour |
|---|---|
| `application/vnd.apache.arrow.stream` | stream IPC directly; `_manifest` last batch |
| `application/json` | write Arrow to `output.uri`, return JSON `{ manifest, output_uri, bytes, layers[] }` |
| `application/json` + no `output.uri` | return the manifest with layers inline **only** if under `limits.inline_bytes`; else `400` (**C13**) |
| `audio/wav` | synthesis routes only |

The inline rule (**C13**) resolves an asymmetry in the original spec, which
defined JSON responses as "write the Arrow somewhere and tell me where" and so
left a JSON request without an `output.uri` undefined. Inline is what the UI
wants for small results — an F0 track for a short utterance should not require
a round trip through object storage — and the size limit is what stops someone
inlining a spectrogram. The `400` should name the offending layers and their
byte counts, so the caller knows which one to move to `output.uri` rather than
having to guess.

---

## 5. Service internals

### Concurrency

Drogon's event loops must never block on DSP. Two pools:

- **I/O threads** — `app().setThreadNum(N)`, N ≈ cores. HTTP, libcurl, disk.
- **Work pool** — bounded queue, `hardware_concurrency()` workers, CPU-pinned
  DSP. Handlers are async and resume on the callback.

Backpressure is explicit: when the queue exceeds `limits.queue_depth`, return
`503` with `Retry-After` rather than accepting work you can't do. Per-request
deadline (`limits.deadline_ms`) cancels remaining nodes and returns a partial
manifest with `status: "partial"` — which the layer-status design already
supports for free.

Memory guards: `limits.max_input_duration_s`, `limits.max_output_bytes`,
`limits.max_layers`. A 90-minute WAV with a 5 ms hop and `n_fft=2048` is ~4 GB of
spectrogram; refuse it rather than OOM the box.

### Cache

Keyed by the content-addressed node key, not by session. `session_id` is a
*hint* that scopes eviction priority and nothing else.

- Sharded map, LRU + TTL, background sweeper.
- Cache decoded PCM aggressively — decode + resample is usually the single most
  expensive repeated step in interactive use (scrub the cursor, recompute a slice).
- Interface is `KvCache` with an in-process implementation now and room for Redis
  later, since the keys are already replica-safe.

### URI I/O

`UriReader` / `UriWriter` over `file://`, `http(s)://`, and (standalone only)
`s3://`. Non-obvious requirements that need to be in from the start:

- **SSRF defence.** The service fetches attacker-influenceable URLs. Block
  link-local (`169.254.169.254`), loopback, and private ranges by default;
  allowlist in config; re-validate after DNS resolution and on every redirect.
- Size cap before buffering; stream to temp file above a threshold.
- Connect/read timeouts, bounded redirects.
- **`file://` is loopback-only (C15).** Check the peer address *before*
  resolving the path, and return `403` for any non-loopback caller. The scheme
  exists for two specific cases — a Tauri desktop build where UI and service
  share a machine, and local Python tests — and in both the peer is loopback by
  construction. Path-root confinement applies on top of this, not instead of
  it: the two defend against different things (who is asking vs what they can
  reach).

**S3 (C14, decided):** the concierge owns bucket credentials and mints presigned
PUT/GET URLs; xkl-ws does a plain HTTP request against them and holds no
credentials. This keeps the analysis tier from being a security boundary it has
no reason to be, and keeps secrets in one service instead of two.

The existing hand-rolled SigV4 `S3Client` is **not deleted** — it stays for
standalone and CLI use, where there is no concierge to mint URLs, and is
**disabled by default** (`io.s3.enabled: false`). Enabling it is an explicit,
auditable config change rather than the default posture.

### Config

YAML file, env override (`XKL_WS__LIMITS__QUEUE_DEPTH=64`), CLI flag for path.
Sections: `server`, `limits`, `cache`, `io` (allowlists, timeouts, S3),
`analyzers` (per-analyzer defaults and enable flags), `logging` (level, format,
tracing on/off, sample rate).

---

## 6. Testing

Three layers, matching the spec's request:

1. **`tests/http/*.http`** — REST Client. One file per route, covering both
   `Accept` values, error paths, and resume.
2. **`tests/python/`** — pytest + `requests` + `pyarrow` + `duckdb`.
   - Schema conformance: every response parses, `_manifest` is last, exactly one
     payload column non-null per row, `seq` contiguous per layer.
   - Numeric validation in DuckDB against fixtures.
3. **Golden fixtures** — capture reference output from the legacy `xkl` binary
   for a small utterance set and assert new output matches within tolerance.
   This is what makes the "reuse the legacy codebase" claim verifiable rather
   than aspirational, and it's much easier to capture now, while you still have
   the Motif app running, than later.

   The set must span **both** container formats (§9.2) — at minimum one native
   Klatt-format file (`heavens.wav`, any `*_kl.wav`) and one RIFF file
   (`heavens_standard.wav`) — and each should run at its own native sample rate
   so no resampler sits between the port and the reference it is being compared
   against.

Add a reentrancy test: run every non-`serialized` analyzer from N threads
concurrently on distinct inputs and assert identical results to serial execution.
That's the test that catches the legacy-globals class of bug.

---

## 7. Persistence and corpora

- **Wire and single-analysis file:** Arrow IPC, schema of §1.
- **Corpus:** Parquet, same logical schema, partitioned `layer_id=.../`, one
  directory per corpus. DuckDB then queries across thousands of utterances
  directly, which is the "shared analysis corpora" goal in the spec.

### 7.1 KV storage and reassembly (the concierge side)

Three questions were open on this; all three have clean answers, and the first
is a point in A′'s favour.

**Can Arrow sections be stored in a KV store and the stream rebuilt later?**

Yes — *because* every batch shares one schema. Store the Schema message once per
`(project, layer)` and each RecordBatch as its own value. Reassembly is: emit
the schema, then concatenate batch messages in scan order. Under option B or D
(§0) this would not work, since each fragment would carry its own schema.

One implementation caveat: you cannot concatenate raw IPC **stream** bytes —
each stream has its own schema header and end-of-stream marker. Store serialized
`RecordBatch` messages, not streams, and re-frame on read.

Granularity: **one KV value = one RecordBatch holding chunks of exactly one
layer, contiguous in time.** That amortises per-batch overhead without coupling
layers together, so a single layer can be replaced or re-versioned on its own.

**Key design.** The v0.4 sketch was
`<project-id>\0<analysis_type>\0<layer_id>\0<timeinterval>\0<version>`. Two
corrections:

- **Drop `analysis_type`** — `layer_id` already determines it (§1.9).
- **Put `version` *before* the time interval**, not after. `version`-last
  interleaves every revision through the time range, so the common query
  ("current version of this layer over this viewport") has to filter on every
  read. `version`-before-time makes it a single contiguous scan.

  This ordering suits the intended version semantics: versions exist to give
  the user a **bounded undo — the last N revisions of a layer, N = 3** — not a
  full audit history. Under that model the dominant read is always "the current
  version over this viewport", with occasional whole-layer rollback to `N-1`.
  Both are contiguous prefix scans here. The reverse ordering would only pay
  off for per-chunk revision archaeology, which this design deliberately does
  not offer.
- **Encode `t0` fixed-width big-endian**, never as a decimal string —
  otherwise `"100" < "20"` lexicographically and range scans silently return
  the wrong rows. This is the classic LSM-key bug.

```
<project_id>\0<layer_id>\0<version:u32 BE>\0<t0:u64 BE>   ->  serialized RecordBatch
<project_id>\0<layer_id>\0<version:u32 BE>\0__schema__    ->  serialized Schema
```

Given BadgerDB's ordered iteration, this yields directly:

| Operation | Implementation |
|---|---|
| read a viewport | range scan `[.. version, t0_start]` → `[.. version, t0_end]` |
| replace a layer | write a new `version`; the old one stays until eviction |
| undo | read `version - 1`; it is still present while within the retention window |
| retain last N (N=3) | after each write, delete the `(project, layer)` prefix below `max_version - 2` |
| rebuild full stream | scan whole `(project, layer, version)` prefix in key order |

Reassembly is safe across independently-computed chunks only because grids are
absolute and analyzers read context beyond their range (§1.9) — without that,
chunks fetched from different original requests would disagree at the seams.

**Searching annotations** (find every utterance containing a word or phoneme)

A KV store scans keys, not values, so the tall table alone cannot answer this.
Annotations are tiny (~0.1 KB/s), so a secondary index is cheap:

- **Live/interactive** — an inverted index in the same BadgerDB:
  `idx\0<tier>\0<label>\0<project_id>\0<t0:u64 BE>` → empty. Prefix-scanning
  `idx\0words\0hello\0` enumerates every occurrence across the corpus.
- **Corpus analytics** — the Parquet + DuckDB path below already covers it in
  SQL, with joins against other layers.

Build both: they serve different latencies, and neither subsumes the other.

**Keeping every chart on one time axis** needs no URL or storage support. Each
layer carries `t0` and `hop` in canonical samples, so §1.3's integer arithmetic
puts any layer on any other layer's grid exactly. The UI holds one viewport in
canonical samples and derives per-layer frame indices from it — never by
comparing milliseconds.

### Corpus sizing

Partitioning by `layer_id` matters more here than it looks. From §1.4, the
spectrogram layers are ~95% of every file, so a query touching only pitch and
formants should never open them. At 10 kHz canonical with quantized
spectrograms (§1.5), a 10-second utterance is ~3.7 MB complete and ~0.65 MB
without `spec.*`:

| Corpus | Full (with `spec.*`) | Without `spec.*` |
|---|---|---|
| 1,000 utterances × 10 s | ~3.7 GB | ~0.65 GB |
| 10,000 utterances × 10 s | ~37 GB | ~6.5 GB |

`SELECT ... FROM 'corpus/layer_id=f0.acf/*.parquet'` reads the second column of
that table, not the first. For corpus-scale work, consider not persisting
`spec.stft.wb` at all — it is a display artifact (§1.5) and regenerating it from
`wave.pcm` costs a few hundred milliseconds.

### Browser access to the corpus

duckdb-wasm plus HTTP range requests lets the UI query a corpus without
downloading it: DuckDB combines Parquet metadata with range reads to fetch only
the row groups a query needs. Two practical constraints:

- **CORS must be configured or this silently degrades to full downloads.** The
  host must return `206` on `Range`, expose `Accept-Ranges`, `Content-Range`, and
  `Content-Length` to browser JS, and answer preflight with an ok status. This is
  a well-known failure mode across duckdb-wasm and parquet-wasm. Budget an
  afternoon for bucket CORS.
- duckdb-wasm's HTTP layer is not fully async — range reads are sequential and
  blocking, and on large files a whole-file download can beat them. Keep corpus
  Parquet files per-utterance or per-session rather than one giant file.

For the live session path, use Arrow IPC streaming over `fetch` with `arrow-js`
instead (§2.1) — a few hundred KB of dependency against multiple megabytes, and
genuinely progressive.

### DuckDB views

The views from §1.8 are what make the tall encoding invisible in SQL. Ship them
as a `.sql` file loaded on attach, so the corpus presents the schemas from the
original design sketch:

```sql
SELECT * FROM formants WHERE f1_hz > 500;
SELECT * FROM words JOIN f0 ON f0.t_samples BETWEEN words.t0 AND words.t1;
```

- **Round-trip requirement:** reading an `.arrow` back and posting it as
  `resume_from` must reproduce the file byte-identically when no new analyses are
  requested. Make this a test; it's the property that everything else in the
  edit/extend/share story rests on.

---

## 8. Milestones

A delta against the existing service (**C4**). M0 is largely standing already —
CMake, Drogon, a health controller, an S3 client, and a original xkl subset
all exist. There is no rename milestone: the project keeps its name.

| | Scope | Exit criterion |
|---|---|---|
| **M0′** | ~~Audit existing controllers; reconcile §4–§5 with the code~~ | **done in v0.5** — see "Still open" and §4.7 |
| **M1** | Collapse the three platform trees (**C6**); legacy `lspecto/` + `spectrum.c`; exclude device/Motif/CLI code; classify globals | audit doc + reentrancy test passing for tier-1/2 analyzers |
| **M2** | Arrow sink, registry, versioned resampler, `wave.capture`/`wave.pcm`, `POST /waveform`, both `Accept` modes; `audio_decode` over `getWavWaveform()` covering RIFF **and** native containers (§9.2) | round-trip test passes on one file of each container format |
| **M3** | Planner + DAG + content-addressed cache; absolute grids + `context_samples` (§1.9); `POST /spectral-slice`; `ETag`/`If-None-Match` | resume test passes; **range-equivalence test**: `analyze(range)` == `analyze(whole)[range]` byte-for-byte |
| **M4** | F0, energy, ZCR, LPC (`pcode()`), formants, mel | golden fixtures match legacy within tolerance |
| **M5** | Annotation layers, `/capabilities`, S3/presigned output | end-to-end with concierge stub |
| **M6** | Hardening: backpressure, limits, SSRF, load test | sustained load without RSS growth |

M1 is no longer archaeology. The survey put the analysis surface at roughly 1,670
lines of X11-free C (**C5**), and the existing `xkl-ws/legacy/` original xkl already
made the right inclusion choice by taking `common/`, `lspecto/`, and `syn/` while
leaving `xkl/` behind. The remaining risk there is reentrancy, not portability.

The **range-equivalence test in M3 is the load-bearing one** for everything the
concierge does later. If `analyze(range=[a,b])` and `analyze(whole)[a:b]` ever
diverge, chunk stitching (§7.1) silently produces discontinuities at seams that
will be extremely hard to diagnose from the UI. Write that test with M3, not
after.

One cross-team dependency worth scheduling early: the UI's `AudioWorklet` capture
path (§2.1) has to exist before M4's golden fixtures mean anything end-to-end. It
can be built in parallel with M1–M3 and is not on the xkl-ws critical path, but
if it slips to the end you will be validating the analysis chain against file
input only.

---

## 9. Questions About the Design

1. **Can the legacy analysis sources be integrated without Motif / microphone /
   speaker dependencies?** — *Partly answered.* `lspecto/` carries no X11
   dependency (**C5**), and `common/`, `lspecto/`, `syn/` are already copied into
   `legacy/` with `xkl/` (Motif throughout) excluded. The LPC entry point is
   `pcode()` in `common/spectrum.c`, not a function named `lpc()`. What remains
   genuinely unknown is **reentrancy**, not portability: the file-scope-globals
   audit in §3 is still the largest single unknown in this plan and is what M1
   exists to resolve.

2. **Golden fixtures from sample `.wav` files** — *answered, with a catch that
   changes the plan.* **Most legacy `.wav` files are not RIFF WAV.** Of the 15
   surveyed, only four are: `heavens_standard.wav` and `heavens_ms.wav`
   (10 kHz), `xkl-caldo-ghiaccio.wav` (16 kHz), and `LDN_II_1.wav` (44.1 kHz).
   The rest — `heavens.wav`, every `*_kl.wav`, and all of `syn/*.wav` — use the
   native Klatt-lineage container with a `.wav` extension.

   The reader survived the copy: `common/wavio.c` dispatches
   `readMSWavHeader()` (RIFF) → `readAIFFHeader()` → `readWavHeader()` (native,
   with a `version` field distinguishing the pre-1.0, 256-short, and
   float-sample-rate variants). Consequences:

   - `io/audio_decode` must wrap `getWavWaveform()` rather than assume RIFF.
     Extension-based format detection is wrong for this corpus.
   - The §6 fixture set must include **both** container formats, or the decode
     path is only half tested.
   - Fixtures should run at each file's native rate (**C10**) so comparison
     against the legacy binary involves no resampling.

3. **How does the Arrow schema combine with the concierge KV store and the UI?**
   — *answered in §7.1*: schema-once-per-layer plus one RecordBatch per KV
   value, `project\0layer\0version\0t0` keys with fixed-width big-endian `t0`,
   an inverted index for annotation search, and integer grid arithmetic (§1.3)
   for the shared UI time axis. Retrieval by time interval is a range scan;
   the reason independently-fetched chunks stitch correctly is the absolute-grid
   rule in §1.9.



## Note about the code

Here is a sample command to get the source tree and file sizes. You cand adapt it 
to search for the code you want in the original xkl/xkl_linux source tree, or the xkl_ws source tree.

```bash
cd ~
{
  echo "=== TREES ==="
  find xkl xkl-ws -maxdepth 2 -type d 2>/dev/null
  echo "=== FILE SIZES ==="
  find xkl xkl-ws -type f \( -name '*.c' -o -name '*.h' -o -name '*.js' -o -name '*.py' \) -exec wc -l {} + | sort -n
  echo "=== BUILD FILES ==="
  find xkl xkl-ws -maxdepth 2 \( -name 'Makefile*' -o -name 'CMakeLists.txt' -o -name 'package.json' \)
  echo "=== AUDIO DEVICE REFS (expect few; confirms C2) ==="
  grep -rniE 'dev/(audio|dsp)|SNDCTL|AUDIO_[A-Z]|alsa|libaudio' xkl xkl-ws --include=*.[ch] | head -40
  echo "=== ANALYSIS ENTRY POINTS (the code we are here for) ==="
  grep -rniE '\b(lpc|formant|spectro|pitch|f0|autocorr|fft|dft|cepstr|hamming)\w*[[:space:]]*\(' xkl --include=*.c | head -60
  echo "=== MOTIF FILES (drop list) ==="
  grep -rlE 'Xm/|XtVa|Widget ' xkl --include=*.[ch] | head -40
  echo "=== FILE-SCOPE ARRAYS (reentrancy risk, heuristic) ==="
  grep -rnE '^[a-zA-Z_][a-zA-Z0-9_ \*]*\[[0-9]+\][[:space:]]*;' xkl --include=*.c | head -40
} > ~/xkl-survey.txt
```
