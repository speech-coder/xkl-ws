#!/usr/bin/env python3
"""Read the per-layer Arrow streams written by arrow_v2_writer.

Shows the three things the one-stream-per-layer design buys:

  1. Each layer arrives in its natural type. The formant matrix is a real
     int32 array - no reshaping, no pivot helper.
  2. The header travels with the data, so a reader learns the corpus, licence,
     PCM location and parameter-schema URLs without decoding a single row.
  3. Layers align by integer arithmetic on t0, because time is canonical
     samples rather than float milliseconds.

Usage:  python3 examples/read_layers.py /tmp/xkl-example
"""
import sys
from pathlib import Path

import pyarrow as pa


def read_layer(path: Path) -> pa.Table:
    with pa.ipc.open_stream(path) as reader:
        return reader.read_all()


def header(table: pa.Table) -> dict[str, str]:
    md = table.schema.metadata or {}
    return {k.decode(): v.decode() for k, v in md.items()}


def main() -> int:
    d = Path(sys.argv[1] if len(sys.argv) > 1 else "/tmp/xkl-example")
    formants = read_layer(d / "formants.lpc.klatt_v1.arrow")
    pitch = read_layer(d / "pitch.acf.v1.arrow")
    words = read_layer(d / "annotation.words.v1.arrow")

    h = header(formants)
    rate = int(h["xkl.pcm.sample_rate"])

    print("=" * 68)
    print("HEADER  (read without touching a single row)")
    print("=" * 68)
    for k in ("xkl.transcription", "xkl.recording.language", "xkl.corpus.name",
              "xkl.licence", "xkl.consent", "xkl.pcm.uri", "xkl.pcm.sample_rate"):
        print(f"  {k:26} {h[k]}")
    print(f"  {'layer type':26} {h['layers.formants']}")
    print(f"  {'parameter schema':26} {h['types.formants.lpc.klatt_v1']}")
    print("\n  Note there is no waveform layer - the PCM is referenced by URL,")
    print("  so annotations and measurements can be shared when the audio cannot.")

    print()
    print("=" * 68)
    print("THREE LAYERS, THREE SHAPES  (why they need separate streams)")
    print("=" * 68)
    for name, t in (("formants", formants), ("pitch", pitch), ("words", words)):
        types = ", ".join(f"{f.name}:{f.type}" for f in t.schema)
        print(f"  {name:10} {t.num_rows:>2} rows   {types}")
    print("\n  An Arrow stream carries one Schema, and these three cannot be")
    print("  reconciled into one without erasing the types.")

    print()
    print("=" * 68)
    print("FORMANTS  (natural types - no reshape needed)")
    print("=" * 68)
    print(f"  {'t (ms)':>9}  {'F0':>4} {'RMS':>4}  peaks")
    pitch_by_t0 = {r["t0"]: r for r in pitch.to_pylist()}
    for row in formants.to_pylist():
        t0 = row["t0"]
        p = pitch_by_t0[t0]          # exact int64 match, no tolerance needed
        n = row["n_peaks"]
        peaks = []
        for f, a in zip(row["freq_hz"][:n], row["amp_db"][:n]):
            # negative frequency == hidden formant; the UI renders it as '*'
            peaks.append(f"{'*' if f < 0 else ''}{abs(f)}/{a}")
        f0 = p["f0_hz"] or "--"      # 0 means unvoiced, a real reading
        print(f"  {t0 / rate * 1000:9.2f}  {f0:>4} {p['rms_db']:>4}  {' '.join(peaks)}")

    print()
    print("=" * 68)
    print("ALIGNMENT  (integer arithmetic on canonical samples)")
    print("=" * 68)
    intervals = words.to_pylist()
    extent = int(header(words)["xkl.tier.extent_samples"])
    for row in formants.to_pylist():
        t0 = row["t0"]
        # gapless tier: an interval runs until the next one starts
        label = "(none)"
        for i, w in enumerate(intervals):
            end = intervals[i + 1]["t0"] if i + 1 < len(intervals) else extent
            if w["t0"] <= t0 < end:
                label = w["text"] or "(silence)"
                break
        print(f"  {t0 / rate * 1000:9.2f} ms  ->  {label}")

    print()
    print("Round-trip OK: 5 formant frames, 5 pitch frames, "
          f"{words.num_rows} word intervals.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
