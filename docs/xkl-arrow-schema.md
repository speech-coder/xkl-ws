# The xkl Arrow Schema

**Current: v2.** One row per frame, `int64` canonical samples, no `hop`, no
`t1`, waveform referenced by URL. Annotations stay as rows, owned by `nb-ws`
(§8.5). **One decision remains open: V2.4**, single type-erased stream versus
one stream per layer.

v1 (§0–§1) is retained below — the constraint §0 identifies still governs the
format, and v1 is the design that implements the single-stream side of V2.4.

This is the interchange format for acoustic analysis across the whole *officina
della voce* project. It is **not** an xkl-ws document. `xkl-ws` produces data in
this format, `xkl-concierge` stores, versions and composes it, `nb-ws` will
own the annotation side (§8), and `xkl-svelte-ui` reads it — but the format
outlives any of them and is meant to be readable by `pyarrow`, `arrow-js` and
DuckDB with no project-specific code.

Split out of `xkl-ws-implementation.md` for that reason: the schema is a shared
contract, and burying it in one service's implementation plan made it look like
that service's private business.

Decision IDs (**C7**, **C9**, **C10**, **C13** …) refer to the master decision
table in [`xkl-ws-implementation.md`](xkl-ws-implementation.md), which remains
the project's single record of what has been settled.

## Contents

| Section | |
|---|---|
| **V2** | **The current schema** — header, layers, time, and the open V2.4 question |
| §0 | Why an Arrow stream constrains the encoding — still governs v2 |
| §1 | v1's tall-chunk schema, layer catalogue, sizing (superseded; see V2.4) |
| §7 | Persistence: KV reassembly, Parquet corpora, DuckDB views |
| §8 | Annotations stay as rows; `nb-ws` owns them — Postgres on the server, SQLite on the desktop |

## A short Arrow primer

Worth stating plainly, because two different things get called "chunk".

**Arrow is columnar.** A table of 1,000 rows × 3 columns is stored as three
contiguous arrays of 1,000 values, not as 1,000 records of 3 fields. Reading
every `t0` touches one tight array rather than striding over interleaved data.

**A `RecordBatch` is a group of rows** — all columns, some row count, held
together. A table is a sequence of RecordBatches that share one Schema. This is
Arrow's own chunking, and it exists whatever we do.

**An IPC stream is: one Schema message, then RecordBatch messages, then
end-of-stream.** The single-Schema rule is what §0 is about, and why V2.4 is
still open.

So there were two unrelated "chunks" in v1: Arrow's RecordBatch (above), and
v1's own trick of packing many *frames* into a single *row*. v2 removes the
second. Rows are now one frame each, and batching is left to Arrow, where it
belongs — a 2,000-frame spectrogram is 2,000 rows, delivered as one RecordBatch
or several, and the KV store stores one RecordBatch per value (§7.1).

---

# Schema v2 — current

v2 is a deliberate simplification of v1 (§0–§1, retained below as the design it
replaced). Four decisions drive it, each removing something rather than adding:

| | v1 | v2 | why |
|---|---|---|---|
| row granularity | one row = a *chunk* of N frames | **one row = one frame** | removes the `values`/`n`/`dim` reshape |
| `hop` | required, to place frames within a chunk | **gone** | each row states its own `t0` |
| `t1` | explicit end per row | **gone** | derivable — see §V2.3 |
| waveform | embedded as a layer | **referenced by URL** | removes the only chunked layer |

The waveform decision is what makes the rest work. It was the one layer whose
rows are individual samples rather than frames, so it was the only layer that
*had* to be chunked, and chunking was the only reason `hop` existed. Take it out
and the model is uniform: **every layer is one row per frame, and every row
carries its own time.**

## V2.1 The header

String key/value pairs in Arrow schema metadata.

### Source and PCM

```
xkl.format.version       "2"
xkl.source.uri           original recording as delivered
xkl.source.sha256
xkl.source.capture_rate  Hz, as recorded

xkl.pcm.uri              canonical-rate PCM - what the analysis actually ran on
xkl.pcm.sha256           lets a consumer prove it has the exact signal
xkl.pcm.sample_rate      Hz
xkl.pcm.encoding         "pcm_s16le" | "pcm_f32le"
xkl.pcm.duration_samples
xkl.resampler            implementation + version + quality, e.g. "soxr/0.1.3/VHQ"
```

`xkl.pcm.uri` must reference the **canonical-rate** PCM, not only the original.
Pointing at a 44.1 kHz source and expecting consumers to resample would
reintroduce exactly the non-determinism §2.1 of the implementation plan exists
to prevent: the resampler is part of the analysis, so its output has to be an
addressable artifact. `xkl.pcm.sha256` is what turns "probably reproducible"
into "verifiable".

The waveform may still be embedded as a layer for self-contained archival or
for the v1.5 export step in
[`nb-ws-collaboration.md`](nb-ws-collaboration.md) — layers are optional, so a
reader takes the layer if present and follows `xkl.pcm.uri` otherwise. Reference
is the default because it is 11% smaller for a full working file and **62%**
smaller for the scalar-only corpus case (§7), and because it separates audio
from derived data, which the consent rules in that document require: a licence
often permits sharing measurements while forbidding redistribution of the
recording.

### Corpus and provenance

```
xkl.corpus.name
xkl.corpus.id                UUID (nb-ws-collaboration.md §2.0)
xkl.recording.date           RFC3339
xkl.recording.language       BCP-47, e.g. "it-IT"
xkl.speaker.id               pseudonymous, stable within a corpus
xkl.speaker.attributes       JSON: age band, sex, dialect - as consented
xkl.transcription            plain text, the whole utterance
xkl.licence                  SPDX identifier or free text
xkl.consent                  what the speaker agreed to
xkl.attribution              who to credit
```

### The type registry

Each layer names a type, and each type resolves to an external parameter
schema:

```
types.formants.lpc.klatt_v1  = /parameters/formants.klatt.yaml
types.formants.lpc.klatt_v2  = /parameters/formants.klatt_v2.yaml
types.spectrogram.dft.wb_v1  = /parameters/spectrogram.dft.wideband.yaml
types.annotation.words.v1    = /parameters/annotation.words.yaml

layers.formants              = formants.lpc.klatt_v2
layers.spectrogram           = spectrogram.dft.wb_v1
layers.words                 = annotation.words.v1
```

This replaces v1's inline `xkl.layer.<id>.params` JSON, and is better in three
ways: the algorithm carries a **version** (`klatt_v1` vs `klatt_v2`) rather than
being implied by a parameter set; parameter schemas are external, so they can be
shared, cited and diffed; and layer names become legible —
`formants.lpc.klatt_v2` rather than `spec.stft.n1024.h256`.

The referenced YAML holds everything needed to reproduce or interpret the layer:
window type and size, hop, algorithm parameters, units, dB conversion formula,
band edges, and for annotation types the parsing grammar and tier rules.

> Note that **hop lives here**, in the type's parameter schema, as a *property
> of the analysis* — not as a column. It describes how the layer was produced;
> it is no longer needed to locate rows.

## V2.2 Layers

| layer type | columns | notes |
|---|---|---|
| `spectrogram.{dft,lpc}.*` | `fixed_size_list<int16, nbins>` | 128/256/512 bins, dB × scale; formula in the type schema |
| `spectrum-slice.{dft,lpc}.*` | same as spectrogram | same shape, arbitrary `t0`, usually finer parameters |
| `formants.*` | `n_peaks: int32`, `freq_hz: fixed_size_list<int32,8>`, `amp_db: fixed_size_list<int32,8>` | **8**, not 5 — see below; **negative freq = hidden formant** |
| `pitch.*` | `fixed_size_list<int32, 2>` | (f0, amplitude); f0 = 0 means unvoiced/not detected |
| `energy.*` | `int32` | dB |
| `zero-crossing.*` | `int32` | |
| `annotation.{tier}.*` | `utf8` | variable length; the type schema gives the parsing grammar |

Two conventions carried over from the legacy code, both verified against the
Motif application (see `tests/fixtures/golden-motif-xkl.json`):

- **A negative formant frequency marks a *hidden* formant** — one inferred from
  a same-sign slope max/min pair rather than located as a spectral peak
  (`lspformant.c:137`). The magnitude is the estimate either way. The Motif UI
  renders these with a `*` prefix. Consumers must take `abs()` to read a
  frequency.
- **`f0 = 0` is a legitimate reading**, not a null: it means no pitch was
  detected. The reference frame at 836.94 ms reports it while still returning
  seven formant peaks.

**The formant width is 8, not 5.** An earlier draft of this table said "up to
5 pairs", which the reference data contradicts: the frames at 836.94 ms and
2838.19 ms carry seven and six peaks. Eight is the right bound because it is
the legacy array bound — `lspformant.c` declares `forfreq[8]`/`foramp[8]` with
`MAX_INDEX = 8`, and the tracker will fill all of them.

`n_peaks` is authoritative; slots beyond it are zero-padded. Zero works as the
sentinel because it is not a possible formant frequency and is distinct from a
negative (hidden) one — a padding scheme of `-1` would have collided with the
hidden-formant convention.

Demonstrated end to end in `examples/` — the writer emits these three layers
from the golden readings and the reader reproduces the Motif display exactly,
`*` markers and all.

## V2.3 Time

**`t0` is an `int64` count of canonical samples**, not float milliseconds.

The alternative in `simplified-arrow-schema.md` was `float32` milliseconds, and
it does not survive the corpus:

| elapsed | float32 ULP | still resolvable |
|---|---|---|
| 10 s | 0.001 ms | samples and 1 ms |
| 10 min | 0.0625 ms | samples and 1 ms |
| **17.5 min** | — | **sample resolution ends** |
| 1 h | 0.25 ms | 1 ms only |
| 90 min | 0.5 ms | 1 ms only |

Past 17.5 minutes two adjacent 16 kHz samples collapse onto the same `float32`,
so the "1 ms **or less**" requirement fails — and sub-millisecond is exactly
what the spectrum slice needs; the golden readings sit at 847.19 and 849.12 ms.
`int64` samples are exact for 18 million years, make equality a bit comparison
(which annotation merge depends on —
[`nb-ws-collaboration.md`](nb-ws-collaboration.md) §4.4), and make cross-layer
alignment integer arithmetic.

`xkl.pcm.sample_rate` converts to seconds when a human needs to see one.

### Why there is no `t1`

Derivable in every case, given three rules — all of them Praat conventions, so
they aid TextGrid interop rather than fighting it:

1. **Interval tiers tile gaplessly.** Silence is an explicit empty-label
   interval. Without this, a word ending at 800 ms followed by one starting at
   1200 ms would silently absorb 400 ms of pause, and every duration
   measurement taken from it would be wrong.
2. **Tier extent is in the header**, so the final interval has an end.
3. **The type declares point vs interval.** Otherwise a landmark is
   indistinguishable from an interval running to the next landmark. This is
   Praat's `TextTier` / `IntervalTier` split.

Frames need no `t1` at all: a spectrogram frame or spectrum slice is *centred*
on its `t0`, and its extent is the window size in the type's parameter schema.

## V2.4 The one thing v2 does not resolve: one stream or many

§0 established the constraint that shapes everything: **an Arrow IPC stream
carries exactly one Schema, and every batch in it must match.** v2's layers have
genuinely different column types — `fixed_size_list<int16,257>` for a
spectrogram, `fixed_size_list<int32,10>` for formants, `utf8` for annotations —
so they cannot share one schema without erasing types.

`simplified-arrow-schema.md` describes a single `data` column ranging over
floats, integers and text. That is not expressible in Arrow, and choosing how to
resolve it *is* the remaining design decision.

**Option 1 — one stream, type-erased payload (v1's A′).**
`data: large_list<float32>`, one schema for everything, pivot helpers shipped so
consumers see natural shapes. Single self-contained file; standard readers; but
type erasure and a pivot library to maintain in Python, JS and SQL.

**Option 2 — one stream per layer (recommended).**
Each layer gets its own schema and natural types. A spectrogram becomes a real
`int16` matrix that `pyarrow` hands back as a 2D array with no reshaping.

Reasons to prefer it now, which did not apply when §0 was written:

- **The KV store already works this way.** §7.1 stores a Schema per
  `(project, layer)` — per-layer schemas are already the storage reality, so
  Option 1 type-erases on the wire only to re-separate at rest.
- **It deletes the pivot-helper deliverable** (§1.8), roughly two days across
  three languages, plus its ongoing maintenance.
- **The corpus is already per-layer.** §7 partitions Parquet by `layer_id`.
- **Bundling is a packaging problem, not a schema problem.** A multi-layer
  document is a directory or a tar of per-layer `.arrow` files with a manifest —
  which is §0's option D, rejected then for not being a single file, but the
  intervening KV and Parquet designs both made per-layer the natural grain.

The cost is that "one `.arrow` file per analysis" becomes "one per layer", so
the single-artifact story moves up to the container. That is the trade to weigh.

---

> **Superseded by v2 above.** §0 and §1 describe the original tall-chunk
> encoding. They are retained because the constraint §0 identifies still governs
> the format (an Arrow stream carries one Schema), and because V2.4 is still
> open — if the single-stream option wins, this is the design that implements
> it. The layer catalogue, sizing tables and conventions below remain accurate
> for that variant.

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

**"Never compute it whole" means never *materialize* it whole — not that the
API refuses long spectrograms.** Producing a complete whole-file spectrogram is
a legitimate request; corpus export for training data is the obvious case. The
path for it is streaming, not inlining: the planner computes one grid-aligned
chunk, emits it as a RecordBatch, releases it, and repeats, with `output.uri`
receiving the stream. RSS stays bounded by one chunk (~64 KB) regardless of file
length, and the output is complete. What is refused is holding 1.4 GB in memory
or returning it inline — which is what `limits.max_output_bytes` exists to
catch.

So the same `range` mechanism serves two consumers with different chunk-sizing
policies:

| | Chunk size driven by | Destination |
|---|---|---|
| **Interactive** | the client's visible span at the current zoom | inline, or a short-lived fetch |
| **Batch export** | fixed ~64 KB rows, walked end to end | `output.uri` → Arrow/Parquet |

Both land on the same absolute grid, so a chunk computed for a viewport and the
same chunk computed during an export are byte-identical and interchangeable in
the cache.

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
<project_id>\0<layer_id>\0<version:16B>\0<t0:u64 BE>   ->  serialized RecordBatch
<project_id>\0<layer_id>\0<version:16B>\0__schema__    ->  serialized Schema
```

`project_id` and `version` are UUIDs — see
[`nb-ws-collaboration.md`](nb-ws-collaboration.md) §2.0. The version **must** be
UUIDv7 or ULID rather than UUIDv4: everything below depends on the version
component sorting lexicographically in creation order, and v4 is random. Both
v7 and ULID put a timestamp in their high bits and preserve that property.

Given BadgerDB's ordered iteration, this yields directly:

| Operation | Implementation |
|---|---|
| read a viewport | range scan `[.. version, t0_start]` → `[.. version, t0_end]` |
| replace a layer | write a new `version`; the old one stays until eviction |
| undo | read the previous version id; still present while within the retention window |
| retain last N (N=3) | after each write, scan the `(project, layer)` prefix in reverse and delete everything past the third version id — plus never the last synced base, see [`nb-ws-collaboration.md`](nb-ws-collaboration.md) §2.4 |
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

> **§8 supersedes the ownership question here.** The inverted index described
> above is right, but it should belong to `nb-ws` rather than sit inside the
> concierge's store — see §8.4. The index design itself is unchanged.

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

---

## 8. Annotations and `nb-ws`

**Proposal that prompted this section.** Move the `tier.*` text-annotation layer
out of the rows and into the schema metadata as a serialized JSON string, so
that a tool reading only the header learns the file's full content:
transcription, every analysis layer's parameters, and labels indexed by time.
Add a service, `nb-ws` (*nota bene*), that owns the header, exposes endpoints to
modify it, and searches waveforms by annotation text.

**Outcome:** the service is adopted, the header change is not — the same goal is
met by a derived summary (§8.3). Decisions in §8.5.

### 8.1 The need is real

Three things motivate this and all of them are legitimate:

- **Header-only reads are genuinely cheap in Arrow.** The Schema message is the
  first message in an IPC stream, so a reader can learn everything in the
  metadata without touching a single RecordBatch. Getting "what is in this
  file?" for the price of a few KB is worth designing for.
- **Annotations are tiny** — ~0.1 KB/s against ~370 KB/s for everything else
  (§1.4). Their size is never the constraint.
- **Analysis parameters already live in the header** (`xkl.layer.<id>.params`),
  so there is an existing precedent for "descriptive things go in metadata."

And the observation behind it is correct: annotations and spectral slices sit
at arbitrary times, not on any grid. 835.5 ms is a real cursor position (and at
16 kHz it is exactly sample 13368 — see §1.9 and the golden fixture at
`tests/fixtures/golden-motif-xkl.json`, where five readings land on
non-round millisecond values).

### 8.2 Five problems with putting the annotations themselves there

**1. It contradicts the streaming design.** §1's `_manifest` row exists
precisely because *the schema is written before any analyzer runs* — that is
why per-layer status could not go in the header. Annotations are not always an
input: the landmark-proposal route **computes** them. If they must be in the
header, any route that produces annotations cannot stream at all; it has to
buffer the entire response to write the schema. That is a real regression, not
a technicality.

**2. It puts the most-mutable data in the least-mutable place.** Annotations
are the one layer humans edit constantly — correct a boundary, retype a word.
Arrow schema metadata cannot be partially updated: changing one label means
rewriting the whole schema blob. Worse, a stream carries *one* Schema for
*all* layers (§0), so an annotation edit rewrites the object every analysis
batch depends on. Compare §7.1, where a row-based annotation layer is replaced
by writing one new `(project, layer, version)` prefix and touching nothing else.

**3. It removes the mechanism that makes annotation search work.** This is the
most serious one, because search is the motivation. As rows, annotations are
queryable directly:

```sql
SELECT * FROM words WHERE label = 'hello';
SELECT * FROM words JOIN f0 ON f0.t_samples BETWEEN words.t0 AND words.t1;
```

As an opaque JSON string in metadata they are invisible to SQL, and the whole
Parquet/DuckDB corpus story in §7.1 stops working. Every consumer would have to
extract, parse and re-index the JSON itself.

**4. JSON re-introduces floating-point timing.** §1.3 argues at length for
canonical integer samples because float timestamps cause one-frame drift.
JSON numbers are doubles. `835.5` round-trips as a float that must be converted
back with rounding — exactly the failure the integer convention was chosen to
prevent. Rows keep `t0`/`t1` as `int64`.

**5. Header growth is unbounded in the case that matters.** A 20–50 word
sentence is a few KB. But annotations include syllables, phonemes, landmarks
and parse trees, and for a 90-minute recording that is megabytes of JSON that
**every reader must parse before reaching any data** — including readers that
only wanted the F0 track. The cheap-header-read benefit inverts precisely for
the largest files.

### 8.3 What to do instead: a derived summary

Keep the authoritative annotations as rows. Add a **derived** summary to the
header that serves the read-the-header-alone use case:

```
xkl.summary   JSON: {
                schema_version, time_extent_samples, sample_rate,
                layers: [{layer_id, kind, n_chunks, t0, t1}],
                transcription: "caldo ghiaccio ...",
                tiers: [{name, n_intervals, terms: ["caldo","ghiaccio",...]}]
              }
```

This is a *projection* of the rows, never edited directly and always
regenerable from them. It gives every benefit of the proposal — one cheap read
tells you the transcription, the layer inventory and the searchable terms —
while keeping rows as the single source of truth. Duplication is one-directional
and cheap, which is the sustainable kind.

Where it is written depends on whether the annotations are known in advance:

| Context | Summary goes in |
|---|---|
| Stored document (concierge/`nb-ws` writes a complete file) | schema metadata — annotations are known, so the header is authoritative-looking and cheap |
| Streaming response (annotations may be computed by this very request) | the `_manifest` row, which already exists for exactly this "not known until the end" reason |

### 8.4 On `nb-ws`

The service is a good idea; the reasoning for it is stronger than the
header change it was proposed alongside.

**Why it earns its own boundary:** annotation traffic has a completely
different shape from analysis traffic — small, frequent, human-driven,
latency-sensitive, and constantly edited, versus large, computed, immutable
once produced. §7.1 already concluded that a KV store cannot search values and
that an inverted index is needed. `nb-ws` is the natural owner of that index,
and giving it its own store means annotation edits never touch an analysis
blob.

**One trap to avoid.** If annotations live in the Arrow header *and* `nb-ws`
edits headers while the concierge writes analysis batches, two services become
writers to one object, and every label correction has to be serialized against
analysis writes. That is a distributed-systems problem with no upside.

**Recommended shape** — which also removes any need for the header change:

```
nb-ws        owns annotations outright: its own store, its own inverted index,
             its own versioning. The authority for "what was said, and when."
concierge    owns analysis: KV batches, versions, composition.
Arrow        the interchange format where the two meet. Annotation rows are
             merged in when a document is exported or snapshotted - a
             rendering of nb-ws state, not the source of truth.
```

Under this split there is exactly one writer per kind of data, `nb-ws` can
serve text search from an index designed for it rather than from Arrow
metadata, and the Arrow file stays a clean, self-contained artifact that
happens to include the annotations that were current when it was written.

Suggested `nb-ws` surface, mirroring the tiering in
`xkl-ws-implementation.md` §4.1 (namespaced and stateful, because unlike
xkl-ws it genuinely owns state):

| Route | Purpose |
|---|---|
| `GET /projects/{pid}/annotations` | current tiers for a waveform |
| `PUT /projects/{pid}/annotations/{tier}` | replace a tier; new version |
| `PATCH /projects/{pid}/annotations/{tier}` | edit intervals in place |
| `GET /search?term=hello&tier=words` | inverted-index lookup across the corpus |
| `GET /projects/{pid}/summary` | the §8.3 projection, for header embedding |

### 8.5 Decisions

- **A1. Annotations stay as rows.** The header carries `xkl.summary`, a derived
  projection (§8.3), never the authoritative annotation data.
- **A2. `nb-ws` owns annotations outright**, exactly as `xkl-ws` owns acoustic
  analysis — its own store, its own indexes, its own versioning. It does not own
  the Arrow header.
- **A3. `nb-ws` uses Postgres** on the server, not the concierge's KV store —
  see §8.6 — and **SQLite in the desktop profile**, with one API and one schema
  across both (§8.8).

### 8.6 Why Postgres for the annotation store

A KV store *can* serve as an inverted index. The §7.1 key design answers the
motivating question directly — prefix-scanning
`idx\0phones\0ae\0` enumerates every /ae/ token and its position, and that
works well.

It runs out at the query shapes that follow immediately after:

| Want | KV | Postgres |
|---|---|---|
| "every /ae/ and where" | prefix scan | index lookup |
| "F1/F2 at every /ae/" | app-side join against the formants layer | one SQL join |
| "/ae/ within 50 ms of *apple*" | manual set intersection | range overlap predicate |
| "mean F1 for /ae/ by speaker" | write a query engine | `GROUP BY` |
| a new query shape | design + backfill + maintain a new index | add an index, or don't |

**Scale is not an argument for anything specialised.** Annotations run about
0.1 KB/s (§1.4): ~1 KB for a 10 s utterance, ~10 MB for 10,000 utterances, ~1 GB
for a million. Any of these stores would hold the data; the question is purely
which one makes the queries natural.

Postgres fits this problem for one reason that is easy to miss:

**`int8range` over canonical samples, indexed with GiST, makes time-overlap a
native operation.**

```sql
CREATE TABLE annotations (
  project_id  text        NOT NULL,
  tier        text        NOT NULL,
  label       text        NOT NULL,
  span        int8range   NOT NULL,     -- canonical samples, half-open [t0, t1)
  version     int         NOT NULL,
  attrs       jsonb,
  EXCLUDE USING gist (project_id WITH =, tier WITH =, span WITH &&)
                WHERE (tier LIKE 'phones%')   -- optional: no overlap within a tier
);
CREATE INDEX ON annotations USING gist (span);
CREATE INDEX ON annotations USING gin  (label gin_trgm_ops);

-- everything overlapping the current viewport
SELECT * FROM annotations
WHERE project_id = $1 AND span && int8range($2, $3);
```

That viewport query is the one the UI issues on every scroll, and it is exactly
what a KV store forces you to hand-roll. `int8range` also keeps §1.3's integer
sample convention end to end — no float timestamps anywhere in the store.

The rest follows: GIN for term lookup (trigram ops give partial and fuzzy
matching for free), real joins, transactions and MVCC for concurrent human
editing, and an `EXCLUDE` constraint if a tier should be non-overlapping by
construction. Postgres may also already be in the stack for River, the
scheduled-job runner.

### 8.7 One query surface without one datastore

The wish for a single backend is reasonable but points at the wrong layer. What
is actually wanted is a single *query surface*, and DuckDB provides that by
attaching Postgres and joining it against the Parquet corpus in one statement:

```sql
ATTACH 'dbname=nb' AS nb (TYPE postgres);

SELECT a.label, f.f1_hz, f.f2_hz
FROM 'corpus/layer_id=formants/*.parquet' f
JOIN nb.annotations a ON f.t_samples <@ a.span
WHERE a.tier = 'phones' AND a.label = 'ae';
```

So each kind of data sits where it belongs and one language reaches all of it:

| Data | Store | Why |
|---|---|---|
| annotations | Postgres | small, transactional, heavily edited, range + text indexed |
| analysis batches (hot) | concierge KV | blob writes, versioned, §7.1 key design |
| analysis corpus (cold) | Parquet on S3/Garage | columnar scans, partitioned by `layer_id` |
| *any* analytical question | DuckDB | attaches Postgres, reads Parquet, joins both |

**Do not put the numeric layers in Postgres.** Quantized spectrograms at
2.6 MB per 10 s (§1.5) across 10,000 utterances is ~26 GB of `bytea` — Postgres
will store it and every query over it will be slow. Parquet exists for that.

### 8.8 Two deployment profiles: desktop and server

The workshop has to run two ways — a Tauri desktop app for a single annotator,
and Linux services in the cloud — and requiring Postgres on the desktop is an
unacceptable install burden for one person annotating their own recordings.

**`nb-ws` therefore ships in two profiles with one API.**

| | Desktop (Tauri, single user) | Server (cloud, shared) |
|---|---|---|
| annotation store | **SQLite** — one file, no install | **Postgres** |
| text search | FTS5 | GIN (+ `pg_trgm`) |
| range query | compound index on `(t0, t1)` | GiST on a generated `int8range` |
| corpus scope | the user's **local** corpus | shared, multi-user corpora |
| concurrency | one writer, one user | MVCC, many writers |

#### Scope the split correctly

The dividing line is **single-user-local versus multi-user-shared, not one
waveform versus many.** It is tempting to limit the desktop build to "search the
current waveform only," but that would cripple it for its central use case: an
annotator with 500 recordings on a laptop asking *where are all my /ae/ tokens?*

The numbers say there is no need to restrict it. A sentence carries on the order
of 400 annotations across words, syllables, phonemes and landmarks, so a
personal corpus of 1,000 recordings is ~400k rows — well inside what SQLite
indexes comfortably. Desktop gets **local** corpus search; only *shared* corpora
require the server.

#### Keeping the two from drifting

Two implementations that answer the same question differently would be
poisonous in a research tool, where reproducibility is the point. Three rules
prevent it.

**1. The schemas are literally identical.** Store `t0` and `t1` as plain
`BIGINT` in both. Postgres adds a *generated* column purely to hang the GiST
index on, so neither side has a column the other lacks and migrating a desktop
corpus to the server is a straight table copy:

```sql
-- both engines
t0 BIGINT NOT NULL,          -- canonical samples, inclusive
t1 BIGINT NOT NULL,          -- canonical samples, exclusive

-- Postgres only: an index-bearing projection of the columns above
span int8range GENERATED ALWAYS AS (int8range(t0, t1, '[)')) STORED
```

**2. Overlap is defined by a predicate both engines express identically.**

```sql
WHERE t0 < :range_end AND t1 > :range_start
```

Postgres may additionally use `span && int8range(:start, :end)` as a faster
path, but the plain predicate above is the *semantic definition*. The engines
cannot diverge on the viewport query — the one issued on every scroll — because
both are specified in terms of the same comparison.

**3. Same API, strict subset.** The desktop profile implements a subset of the
server's routes; it never implements one *differently*. Routes needing shared
corpora return `501 Not Implemented` and are omitted from `/capabilities`.
Absent is discoverable by a client; present-but-subtly-different is not.

#### The symmetry this buys

The single-query-surface story (§8.7) holds in both profiles, because DuckDB
attaches SQLite as readily as Postgres:

```sql
-- desktop
ATTACH 'nb.sqlite'    AS nb (TYPE sqlite);
-- server
ATTACH 'dbname=nb'    AS nb (TYPE postgres);

-- identical from here on
SELECT a.label, f.f1_hz, f.f2_hz
FROM 'corpus/layer_id=formants/*.parquet' f
JOIN nb.annotations a ON f.t_samples >= a.t0 AND f.t_samples < a.t1
WHERE a.tier = 'phones' AND a.label = 'ae';
```

An analyst's query ports unchanged between a laptop and the cluster, which is
the property that makes the desktop build a genuine first-class deployment
rather than a demo.

#### v1 is local; sharing is v2

The desktop profile above, plus BadgerDB for analysis batches, is **v1**:
single user, local corpus, no accounts and no sync. Multi-user shared corpora —
and the merging of local annotations with remote ones that the project is
ultimately for — is **v2**, specified in
[`nb-ws-collaboration.md`](nb-ws-collaboration.md).

That document exists because a handful of v1 choices cannot be retrofitted.
Chiefly: **every annotation needs a stable UUID from the start**, without which
merge is undecidable rather than merely difficult; annotations need provenance;
and the N=3 undo window (§7.1) must not evict the version a client last synced
from, or long offline periods silently degrade three-way merges into lossy
two-way ones. Those must land in v1 even though nothing in v1 uses them.
