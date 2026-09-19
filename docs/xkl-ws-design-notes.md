### The Xkl More Workshop User Experience

When all the components of Xkl More Workshop are completed, we would like to support the following functions. Some of them are now part of the original legacy XKL Motif based application.

1. Record waveform from the microphone or upload a waveform file, or select the waveform to use from the file system or via a URL.

2. Display the waveform. A 50-ms segment of the current waveform buffer is displayed. A variable knob is used to select the desired portion of the waveform for viewing.
 
3. Listen. The contents of the current waveform buffer are played out through the digital-to-analog converter. Listen to a section of the waveform by moving the waveform cursor.
 
5. Listen to all. The contents the waveform buffers are played out.

6. Edit waveform beginning time. Chop off that portion of the current waveform before a centrally displayed waveform cursor, i.e., redefine the beginning of the waveform buffer. Use the knob to position the wave­form relative to the fixed central waveform cursor be­fore executing this command. 

8. Edit waveform ending time. Chop off that portion. of the current waveform after a centrally displayed 
cursor. 

9. Generate LP spectrum. Compute and display the magnitude of the linear prediction spectrum of a segment of waveform centered about the waveform display cursor (see below for details). Also list estimates of the five lowest formant frequencies. 

10. Generate the waveform spectrogram for the current waveform buffer, or a section. 

11. Plot estimated fundamental frequency contour. Use the autocorrelation method to plot fundamental frequency versus time for the contents of the current waveform buffer. 

12. Plot intensity contour. Compute rms intensity every 10 ms using a smooth time weighting window, and plot in decibels as a function of time for the contents of the current waveform buffer. 

13. Annotate a section of the waveform with a user-defined schema of layered text labels. Annotate a landmark (start_time = end_time), or an interval (start_time < end_time). Annotate arbitrary landmarks or events by dragging the waveform cursor. Support Praat-style annotation tiers, and linguistic annotations, including parse trees. 

14. Synthesize a waveform. Compute corresponding synthetic waveform from the control parameters drawn on the waveform display.

### Components of the Xkl More Workshop


```mermaid
graph LR
    xkl_ws["xkl-ws service"]
    concierge["xkl-concierge service"]
    nb_ws["nb-ws (nota bene)<br/>annotations"]
    svelte_ui["xkl-svelte-ui"]
    tests["xkl-test scripts"]
    kvstore["xkl-key-value store"]
    nbstore["annotation store<br/>+ inverted index"]
    storage["S2 or Garage storage service"]

    xkl_ws <--> concierge
    concierge <--> svelte_ui
    concierge <--> kvstore
    concierge <--> nb_ws
    nb_ws <--> nbstore
    xkl_ws <--> storage
    tests -.-> xkl_ws
    tests -.-> concierge
    tests -.-> nb_ws
    tests -.-> storage
```
xkl-ws service: Perform acoustic analysis on waveform data, including LP spectrum, spectrogram, and fundamental frequency contour.

xkl-concierge service: Provide reverse proxy service, user authentication, session management, and combination of analysis results from multiple registered web service sources into a single Arrow IPC response, retrieval and storage of analysis results using an embedded key-value store (e.g. BadgerDB), and persistence of analysis results to/from S3 backends (S2 or Garage).

xkl-svelte-ui: a collection of connected Svelte web components for interacting with the acousic analysis results, that can be integrated in a Python streamlit app or a SvelteKit web app, exchanging data with the "xkl-concierge" proxy service using JSON and Arrow IPC.

nb-ws (*nota bene*) service: owns text annotations — transcription, tiers,
landmarks, parse trees — in its own store with an inverted index, and serves
text search across the corpus ("which waveforms contain this word or phoneme?").
Annotation traffic is small, frequent and human-driven, where analysis traffic
is large, computed and immutable once produced; separating them means a label
correction never rewrites an analysis blob. See
[`xkl-arrow-schema.md`](xkl-arrow-schema.md) §8 for the ownership boundary and
why annotations stay as Arrow *rows* rather than moving into the file header.

xkl-test scripts: a collection of Python unit test suites, and http Rest client files, as well as Vitest JavaScript end-to-end browser tests for the xkl-ws and xkl-concierge services.


The xkl-ws acoustic analysis web service can be used stand-alone, with a cli, and also part of a larger analysis pipeline or workflow. 

xkl-ws is part of a larger project called "officina della voce" (voice workshop). 

We will design an elegant and scalable architecture that divides clearly the responsibilities of each component (xkl-ws, xkl-concierge, xkl-svelte-ui, s2, garage) Each component should be able to scale independently, and should be able to handle a large number of concurrent requests without crashing or becoming unresponsive, and be able to be tested with Python unit test suite, and http Rest client files, as well as Vitest JavaScript end-to-end browser tests.

The complete "Xkl More Workshop" project should be released as a stand-alone installable application running on the user computer via Tauri, or distributed like a typical hosted web application. 

We will start by developing the xkl-ws core analysis service and test it via the xkl-test scripts.

# Xkl Ws Service Specification

- Configuration via environment variables or configuration file in YAML.

- read and write files using URLs using the file://, http:// or https:// protocols.

- accepts as input binary file format either .wav or .arrow

- writes as output file format either .wav (e.g. for speech synthesis output) 
  or .arrow for acoustic analysis output.

- Accepts input request payload as JSON.

- If input request JSON include reference to URLs for input data, then downloads and reads either json or the .arrow input file format.

- HTTP response can be either JSON, if the request accepts JSON, or streamed binary Arrow IPC if the request accepts Arrow IPC binary data. If the response Arrow IPC payload is very small, it can be translated into JSON. If the response Arrow IPC payload is very large, and the client requests JSON, we will return an appropriate HTTP status code and error message, to prompt the client to request Arrow IPC binary data instead.

- If the request accepts JSON, then POST the arrow IPC data to the requested output URL indicated in the JSON request, e.g. to the file system, or via the S3 client, posting to any S3 bucket server like S2 or Garage, and return the output URL in the JSON response.

- If the request accepts Arrow IPC binary data, then return the arrow IPC data as a streamed binary response.

- Supports the universal .arrow ARROW IPC format for data response and storage. The ARROW IPC response file from Xkl Ws will include metadata, and the result of the analysis, including, but not limited to:

  - speech waveform
  - PCM encoded audio
  - spectral analysis, either as spectral slices for a specific time window or a sequence of spectral slices over time that constitute a spectrogram with time stamps, and fixed size floating point data array for each slice. 
  - spectrogram analysis can be DFT, Mel spectrogram, or LPC 
  - pitch (FO) and formant trajectories 
  - energy
  - zero crossing rate
  - machine learning feature analysis, e.g. vector embeddings 
  - rich text annotations (tiers): from_time, to_time, Json text. Annotations can span multiple time windows and are associated with specific tiers or layers of the analysis, and may include phonetic or linguistic landmarks, prosodic information, or other linguistic or acoustic features, including syntax and semantic information.

  The metadata header will include all configuration and context information for the analysis, including the input file name, analysis parameters, and any other relevant metadata, by column, using the ARROW IPC metadata schema.

  Every route of the xkl web service is stateless. Optionally use request input session IDs included in the request URL to cache responses, acoustic analysis or input waveform data. Maintain session storage using TTL (time-to-live) to automatically expire cached data.


### xkl-ws Development Rules

Use drogon http framework, arrow library, libcurl, json and yaml libraries. 

Implement each route a stateless functions. 
Cache waveform data locally as appropriate using TTL and request session-ids.

Use as much as possible of the xkl library legacy codebase. When including legacy xkl C code, include all the original comments, and the original function names, to provide context and breadcrumbs for provenance and attribution. 

You can fix bugs in legacy C code in individual commits, asking me for approval. If you notice a possible improvement or opportunity to improve performance, do it in individual commits, clearly marking the code changes for review. 

Enable logging and tracing in YAML configuration parameters.

Test all routes using the requests.http VS Code Rest Client extension format.

Also provide Python test suite using the requests library, and duckdb to examine and validate numeric results. 

### Initial API Routes For Proof Of Concept

#### Health Check

GET /health

Returns a simple health check response, indicating the service is running, the current version, and the number of requests served, started at timestamp. 


### Analysis Routes

**There are two URL schemas, at two different tiers, and they are not the same.**
Conflating them was the main correction to an earlier draft of this document.

#### Tier 1 — xkl-concierge (UI-facing, stateful)

This is where `project_id`, `version`, and time-interval indexing belong. The
concierge owns a namespace, a KV store, and revision history, so its URLs are
addressable, cacheable resources, for example:

```
GET  /projects/{project_id}/layers/{layer_id}/{version}/...
```

#### Tier 2 — xkl-ws (compute, stateless)

xkl-ws has **no** concept of a project, a version, or a user. It is a pure
function of `(source_uri, analyses[], params, range)`. The concierge translates
a UI request into the appropriate xkl-ws call and owns everything xkl-ws
deliberately does not remember:

```
POST /analyze                  the generic engine; request envelope in the body
POST /waveform                 preset: analyses: [wave.pcm]
POST /spectral-slice           preset: single frame centered at t0
GET  /results/{content_hash}   fetch a previously computed result from cache
GET  /capabilities             analyzer registry + JSON Schema per analyzer
GET  /health                   version, uptime, requests served, queue depth
```

Why the analysis parameters cannot live in the path: `n_fft=512` and
`n_fft=2048` would collide on the same URL. Rather than pushing every parameter
into a query string, xkl-ws returns `ETag: "<content_hash>"` and honours
`If-None-Match`, which keys HTTP caching on exactly the thing that determines
the bytes.

Identity mapping across the tiers is two-level, which gives deduplication for
free — re-running an identical analysis produces a new version pointing at the
same blob:

```
concierge:  project/layer/version  ->  content_hash
xkl-ws:     content_hash           ->  arrow bytes
```

#### Time interval semantics

Frame grids are **absolute**: anchored at sample 0 of the source, never at the
`t0` of a request. A request selects which grid points to compute; it never
defines the grid. Two request shapes:

| Request | Meaning |
|---|---|
| single `t0` | one analysis frame **centered at** `t0` (cursor slice: LP spectrum, spectral slice) |
| `t1`..`t2` | every analysis frame on the absolute grid whose center falls within `[t1, t2)` |

Because the grid is absolute, any two overlapping range requests return
byte-identical frames for the overlap, which is what makes the concierge's
stitching of cached chunks safe. Analyzers read `context_samples` before and
after the requested range (window/2 plus any lookahead) so that frames near a
range edge are computed from real signal rather than zero-padding — a
range-scoped result is then indistinguishable from a slice of the whole-file
result.

Times are accepted in **milliseconds** at the API boundary, because a client
does not know the canonical sample rate before it asks. The server resolves them
to canonical samples using one documented rounding rule and echoes the resolved
sample range back in the `_manifest`. Clients must never derive frame indices
from the milliseconds they sent.

Plan a common API route framework that supports multiple analysis types, caching, and rich data output in Arrow IPC record batches. We want to support the following time aligned analysis types, organized in Arrow record batches:

- the original waveform
- PCM or intermediate waveform to speed up analysis 
- zero crossing rate
- pitch F0 
- formant frequencies
- spectral slices and spectrogram of different type, e.g. STFT, Mel spectrogram,spectrogram with different window sizes, LPC spectral estimation
- energy 
- LPC coefficients
- machine learning model predictions
- machine learning vector embeddings
- rich text transcription and tiered text annotations for landmarks and intervals (Praat TextGrid, phonemes, syllables, words, sentences, syntactic units, semantic units). 

We should support returning a single arrow IPC response with all the analysis parameters record batches that includes all the requested analysis results and rich data annotations, including any additional metadata. 

Since all requests and responses go through the xkl-concierge service, we will rely on the xkl-concierge service to combine all analysis results and rich data annotations into a single Arrow IPC response, store them in a key-value store (BadgerDB) and eventually persist them to S2/Garage storage.
