# Arrow schema v2 examples

Two programs, answering two different questions about
[`../docs/xkl-arrow-schema.md`](../docs/xkl-arrow-schema.md).

| | Question | Data source |
|---|---|---|
| `arrow_v2_writer` | Does the *format* carry the data faithfully? | reference values transcribed from the Motif screenshots |
| `analyze_to_arrow` | Does the *whole chain* work? | computed live by `libxkl-core` |

The first proves the pipe, the second proves there is something real coming
through it.

## Build

Both need Arrow C++, which the service itself does not link yet, so they are
behind a flag:

```sh
sudo apt install -y libarrow-dev libparquet-dev python3-pyarrow   # once
cmake -S . -B build -DXKL_WS_BUILD_ARROW_EXAMPLE=ON
cmake --build build --target arrow_v2_writer analyze_to_arrow -j
```

## 1. Format round trip

```sh
mkdir -p /tmp/xkl-example
./build/arrow_v2_writer /tmp/xkl-example
python3 examples/read_layers.py /tmp/xkl-example
```

Writes three layers — formants, pitch, and a word tier — as three separate
Arrow IPC streams, then reads them back.

What to look for in the output:

- **Three irreconcilable schemas.** A fixed-size `int32` matrix, plain scalars,
  and variable-length text. An Arrow stream carries one Schema, so these cannot
  share a stream without erasing types — which is the whole argument for one
  stream per layer (schema doc §V2.4).
- **The Motif display, reproduced.** The `*` hidden-formant markers land on the
  same peaks as in the screenshots, and the 836.94 ms frame shows F0 absent
  while still returning seven peaks.
- **The header read alone.** Transcription, licence, consent and the PCM URL
  print before a single row is decoded.

## 2. End to end

```sh
mkdir -p /tmp/xkl-e2e
./build/analyze_to_arrow \
    ~/xkl/src/xkl_linux/WAVEFORMS/xkl-caldo-ghiaccio.wav \
    /tmp/xkl-e2e  16.0  1.0
```

Arguments are `<wav> <outdir> [window_ms] [hop_ms]`. That command analyses the
whole 5.7 s file with a 16 ms window every 1 ms — 5,672 frames — and writes:

```
formants.lpc.v1.arrow    t0, n_peaks, freq_hz[8], amp_db[8]
spectrum.lpc.v1.arrow    t0, values[128]
```

Nothing here is transcribed: `libxkl-core` computes every number, and the
header records how (`xkl.analysis.window_ms`, `hop_ms`, `window_samples`,
`lpc_order`, `producer`) so a consumer can tell what produced them.

### Playing with the window

Window size is a parameter because comparing results across windows is a core
feature of the original application:

```sh
./build/analyze_to_arrow $WAV /tmp/narrow  6.4  10.0    # 102 samples @ 16 kHz
./build/analyze_to_arrow $WAV /tmp/wide   16.0  10.0    # 256 samples
```

It is given in **milliseconds** and resolved against each file's own rate, so
the same request means different sample counts across a mixed corpus — 25.6 ms
is 410 samples at 16 kHz but 256 at 10 kHz.

**Windows are clamped**, with a note on stderr. The legacy driver caps the
LPC/spectrogram path at 256 samples (`lsp.c:458`) and DFT at 512 (`lsp.c:626`),
because `getspec()` folds the waveform for `SPECTROGRAM` when the window
exceeds 256 but *truncates* for `LPC_SPECT`: it fills `dftmag[0..255]` and then
calls `pcode(dftmag, sizwin, ...)`, so a larger window makes `pcode` read
values left over from the previous call. Requesting 25.6 ms therefore yields a
256-sample analysis, and the header records both the request and the result.

## Reading the output

`read_layers.py` is written against the first example's layer names. For the
end-to-end output, `pyarrow` in a few lines:

```python
import pyarrow as pa
with pa.ipc.open_stream("/tmp/xkl-e2e/formants.lpc.v1.arrow") as r:
    t = r.read_all()

md = {k.decode(): v.decode() for k, v in t.schema.metadata.items()}
print(md["xkl.producer"], md["xkl.analysis.window_samples"], "samples")

for row in t.to_pylist()[:5]:
    n = row["n_peaks"]
    peaks = [f"{'*' if f < 0 else ''}{abs(f)}" for f in row["freq_hz"][:n]]
    print(row["t0"], peaks)     # t0 is canonical samples, not ms
```

Two conventions to respect on read, both carried over from the legacy code:
a **negative frequency marks a hidden formant** (take `abs()` for the value,
the sign tells you how it was found), and **`n_peaks` is authoritative** —
slots beyond it hold the `0` sentinel.

## What is still missing

The chain is `legacy algorithm → port → Arrow → client`, and only part of it is
proven here:

- The port does **not** reproduce the Motif reference readings. Those come from
  the smoothed (critical-band) spectrum in `xkl/xklspec.c`, a separate
  implementation that `lspecto` does not link. `lspecto`'s `getspec()` has no
  `CRIT_BAND` branch at all — asking for one yields a zero-point FFT and all
  zeros, which is why `characterize` now refuses that mode outright.
- There is **no HTTP in the loop**. The client reads files from disk, not a
  stream from `xkl-ws`. That arrives with M2's Arrow sink and the `/analyze`
  route.

Both are tracked in [`../docs/xkl-ws-implementation.md`](../docs/xkl-ws-implementation.md).
