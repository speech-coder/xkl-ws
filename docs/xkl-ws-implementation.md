# xkl-ws — Design Plan (v0.6)

**Status:** decided on the Arrow schema and the API tiering; open on the items
listed below. `xkl-ws` is the in-progress C++ acoustic-analysis web service,
developed with Claude Code. This document is a delta against a service that
already builds, not a greenfield plan.

> **Section numbering.** §0, §1 and §7 now live in
> [`xkl-arrow-schema.md`](xkl-arrow-schema.md) — the Arrow encoding, the layer
> catalogue and the persistence/KV design. References to them anywhere in this
> document resolve there. §2–§6 and §8–§9 are here.

**Changes in v0.6**
- Split the Arrow schema (§0, §1) and persistence (§7) into
  [`xkl-arrow-schema.md`](xkl-arrow-schema.md). The schema is a project-wide
  interchange contract managed by `xkl-concierge`, not an xkl-ws implementation
  detail; keeping it here made a shared format look like one service's private
  business.
- Recorded the proposal to move text annotations into the Arrow header, plus
  the `nb-ws` service, as an open question with a recommendation — see
  [`xkl-arrow-schema.md`](xkl-arrow-schema.md) §8.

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
| C10 | **Superseded by C16.** ~~Canonical rate defaults to 10 kHz~~, matching the legacy system, explicitly overridable per request via `source.resample_to`. Comparability against the original xkl is the priority: a resampler sitting between the port and its reference would muddy exactly the thing the golden fixtures test. A 5 kHz band also covers F5 (~4.5 kHz), which `lspecto/lsp.h:101` — *"Number of formants in 5 kHz"*, `nfcascade = 5` — was designed around. See §1.2. |
| C11 | **HTTP caching is by `ETag: "<content_hash>"`**, not by URL path — analysis params live in the body, so the path cannot be a correct cache key. |
| C12 | **Arrow C++ is an apt dependency**, not a source build: `libarrow-dev` / `libparquet-dev` 23.0.1 on Ubuntu 26.04 (verified). |
| C13 | **JSON with no `output.uri` returns layers inline, under `limits.inline_bytes`**, and `400` above it. The limit separates scalar tracks (f0+energy+zcr for 10 s ≈ 12 KB) from spectrograms (wideband 10 s ≈ 2.6 MB quantized); anywhere between the two works, so it is not a delicate number. |
| C14 | **xkl-ws holds no S3 credentials.** The concierge owns bucket credentials and mints presigned PUT/GET URLs; xkl-ws does plain HTTP against them and is never a credential boundary. The existing `S3Client` (SigV4) stays for standalone/CLI use and is **off by default**. See §5. |
| C16 | **Supersedes C10. The canonical rate defaults to the source's native rate**; `source.resample_to` is explicit and optional. Three reasons. (a) C10's own primary argument — *"a resampler sitting between the port and its reference would muddy exactly the thing the golden fixtures test"* — is an argument for **not resampling**, and that is what was actually done: the fixtures pass at `xkl-caldo-ghiaccio.wav`'s native 16 kHz with no resampler in the path (§9.2 already carved this out). (b) C10's second argument, that a 5 kHz band covers F5, holds for formants and not for fricatives; Italian sibilants carry real energy above 5 kHz, and the target corpora have it — **LaMIT is 44.1 kHz**, TIMIT is 16 kHz, and downsampling either to 10 kHz discards it irreversibly. (c) Decisive: choosing a canonical rate for a corpus is the judgement *"these files should be comparable to each other"*, which is a project-level concern and therefore **the concierge's under C8**, not xkl-ws's. xkl-ws resamples when told to and records what it did. **10 kHz remains the documented choice for comparison against the legacy Motif output**, which is a real use case — just not the default one. |
| C15 | **`file://` is localhost-only.** Permitted only when the peer address is loopback — the Tauri desktop case, where UI and service share a machine, and local Python tests. Rejected with `403` otherwise, before any path resolution. Still confined to configured roots on top of that. See §5. |
| C17 | **The Klatt-native container is legacy, and supported.** It differs from a standard RIFF WAV in the header only — the PCM payload is identical, proved rather than assumed: `heavens.wav` and `heavens_standard.wav` are the same recording in the two containers and now serve the same `X-Xkl-Pcm-Sha256`, `93d6b557…`. Support stays because the corpus contains real artefacts of the original system and converting them on disk would edit primary material to suit a viewer. Two consequences. (a) **Container knowledge lives in xkl-ws alone**, because it owns the analysis: a second implementation anywhere else can drift from the one the numbers come from, and then the waveform a client draws and the measurements under it are different signals. `POST /audio` exists so no other component needs to parse a header. (b) **"Only the header" does not mean "strip the header and keep the rest."** The header also declares the sample count, and the file may carry more than it declares — `heavens.wav` has four trailing samples past its 22500. The declared count is what `readWavHeader` honours and therefore what the analysis sees, so it is what is served; the naive reading would hand a client 22504 samples for a 22500-sample signal. New material should be written as RIFF. The format is specified in full in `docs/klatt-wav-format.md` — it is documented nowhere public, and its only normative description was a C function. |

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

## 0-1. Arrow schema — moved

The Arrow encoding (the tall layer table, decision A', the layer catalogue,
sizing, chunking, alignment and the pivot helpers) now lives in its own
document: **[`xkl-arrow-schema.md`](xkl-arrow-schema.md)**.

It moved because the schema is a project-wide interchange contract managed by
`xkl-concierge`, not an xkl-ws implementation detail. References to §0, §1 and
§7 elsewhere in this document point there. The decision table above remains the
master record; the schema document cites decisions by ID.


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

**`syn/` (upstream xkl only; not in this repository) is a different story, and it is not on the M1–M4 path.** The Klatt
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
superseded by `POST /analyze` plus `output.uri` and should be removed, not
extended.

**Removal is gated on `output.uri`, not on `/analyze` existing.** `POST
/analyze` landed in M2, but `output.uri` is M5 — so removing these now would
delete the only end-to-end coverage of the S3 write path with nothing to
replace it, and would break `smoketest/run.sh`. They stay, unextended, until
M5. This is a clarification of the sentence above rather than a reversal of
it.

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

## 7. Persistence and corpora — moved

KV reassembly, the concierge key design, annotation search, Parquet corpora and
the DuckDB views are in
**[`xkl-arrow-schema.md`](xkl-arrow-schema.md)** §7, alongside the schema they
depend on.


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
made the right inclusion choice by taking `common/`, `lspecto/`, and `syn/` (the last since removed, unused) while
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
   dependency (**C5**), and `common/`, `lspecto/`, `syn/` were copied into
   `legacy/` (`syn/` has since been removed: nothing built it) with `xkl/` (Motif throughout) excluded. The LPC entry point is
   `pcode()` in `common/spectrum.c`, not a function named `lpc()`. What remains
   genuinely unknown is **reentrancy**, not portability: the file-scope-globals
   audit in §3 is still the largest single unknown in this plan and is what M1
   exists to resolve.

2. **Golden fixtures from sample `.wav` files** — *answered, with a catch that
   changes the plan.* **Most legacy `.wav` files are not RIFF WAV.** Of the 15
   surveyed, only four are: `heavens_standard.wav` and `heavens_ms.wav`
   (10 kHz), `xkl-caldo-ghiaccio.wav` (16 kHz), and `LDN_II_1.wav` (44.1 kHz).
   The rest — `heavens.wav`, every `*_kl.wav`, and the synthesiser's `.wav` outputs — use the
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
