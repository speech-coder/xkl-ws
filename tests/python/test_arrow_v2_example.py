"""Round-trip test for the schema v2 example (examples/).

Asserts that the per-layer Arrow streams carry the golden Motif readings
without loss - which is the claim the example exists to demonstrate.

Skips unless both the writer has been built and pyarrow is installed:

    cmake -S . -B build -DXKL_WS_BUILD_ARROW_EXAMPLE=ON
    cmake --build build --target arrow_v2_writer
"""
from __future__ import annotations

import json
import subprocess
import tempfile
import unittest
from pathlib import Path

from xklws_test_support import FIXTURES, REPO

WRITER = REPO / "build" / "arrow_v2_writer"

try:
    import pyarrow as pa
except ImportError:  # pragma: no cover
    pa = None

GOLDEN = json.loads((FIXTURES / "golden-motif-xkl.json").read_text())
SAMPLE_RATE = GOLDEN["source"]["sample_rate_hz"]


def _emit(dest: Path) -> None:
    proc = subprocess.run([str(WRITER), str(dest)], capture_output=True, text=True)
    if proc.returncode != 0:
        raise AssertionError(f"writer failed: {proc.stderr.strip()}")


@unittest.skipIf(pa is None, "pyarrow not installed")
@unittest.skipUnless(
    WRITER.exists(), "arrow_v2_writer not built (-DXKL_WS_BUILD_ARROW_EXAMPLE=ON)"
)
class ArrowV2RoundTrip(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._tmp = tempfile.TemporaryDirectory()
        d = Path(cls._tmp.name)
        _emit(d)
        cls.layers = {}
        for name, fn in (
            ("formants", "formants.lpc.klatt_v1.arrow"),
            ("pitch", "pitch.acf.v1.arrow"),
            ("words", "annotation.words.v1.arrow"),
        ):
            with pa.ipc.open_stream(d / fn) as r:
                cls.layers[name] = r.read_all()

    @classmethod
    def tearDownClass(cls) -> None:
        cls._tmp.cleanup()

    def test_each_layer_is_its_own_schema(self) -> None:
        """The V2.4 argument: these shapes cannot be reconciled into one schema."""
        types = {
            name: {f.name: str(f.type) for f in t.schema}
            for name, t in self.layers.items()
        }
        self.assertEqual(types["pitch"]["f0_hz"], "int32")
        self.assertEqual(types["words"]["text"], "string")
        self.assertTrue(types["formants"]["freq_hz"].startswith("fixed_size_list"))
        # all three agree on t0 - that is what makes them alignable
        for name in self.layers:
            with self.subTest(layer=name):
                self.assertEqual(types[name]["t0"], "int64")

    def test_header_carries_provenance_and_pcm_reference(self) -> None:
        md = {k.decode(): v.decode() for k, v in self.layers["formants"].schema.metadata.items()}
        self.assertEqual(md["xkl.format.version"], "2")
        self.assertEqual(int(md["xkl.pcm.sample_rate"]), SAMPLE_RATE)
        for key in ("xkl.pcm.uri", "xkl.pcm.sha256", "xkl.licence",
                    "xkl.consent", "xkl.transcription"):
            with self.subTest(key=key):
                self.assertTrue(md.get(key), f"{key} missing or empty")

    def test_no_waveform_layer_is_embedded(self) -> None:
        """v2 references the PCM rather than embedding it."""
        md = {k.decode(): v.decode() for k, v in self.layers["formants"].schema.metadata.items()}
        self.assertTrue(md["xkl.pcm.uri"])
        self.assertNotIn("waveform", {f.name for f in self.layers["formants"].schema})

    def test_timestamps_round_trip_to_the_reference_milliseconds(self) -> None:
        """int64 samples must reproduce the reference ms to display precision."""
        got = [r["t0"] / SAMPLE_RATE * 1000 for r in self.layers["formants"].to_pylist()]
        want = [r["t_ms"] for r in GOLDEN["readings"]]
        self.assertEqual(len(got), len(want))
        for g, w in zip(got, want):
            with self.subTest(t_ms=w):
                # one sample at 16 kHz is 0.0625 ms; rounding to the nearest
                # sample can move a value by at most half of that
                self.assertLess(abs(g - w), 0.0313)

    def test_formant_peaks_survive_including_hidden_markers(self) -> None:
        for row, ref in zip(self.layers["formants"].to_pylist(), GOLDEN["readings"]):
            n = row["n_peaks"]
            with self.subTest(t_ms=ref["t_ms"]):
                self.assertEqual(n, len(ref["peaks"]))
                for i, want in enumerate(ref["peaks"]):
                    signed = row["freq_hz"][i]
                    self.assertEqual(abs(signed), want["freq_hz"])
                    self.assertEqual(row["amp_db"][i], want["amp"])
                    # sign is the hidden-formant marker, i.e. the UI's '*'
                    self.assertEqual(signed < 0, want["hidden"])

    def test_padding_beyond_n_peaks_is_zero(self) -> None:
        """0 is the sentinel; -1 would collide with the hidden-formant sign."""
        for row in self.layers["formants"].to_pylist():
            with self.subTest(t0=row["t0"]):
                for i in range(row["n_peaks"], len(row["freq_hz"])):
                    self.assertEqual(row["freq_hz"][i], 0)
                    self.assertEqual(row["amp_db"][i], 0)

    def test_f0_zero_is_preserved_as_a_reading(self) -> None:
        pitch = {r["t0"]: r for r in self.layers["pitch"].to_pylist()}
        for ref in GOLDEN["readings"]:
            t0 = round(ref["t_ms"] * SAMPLE_RATE / 1000)
            with self.subTest(t_ms=ref["t_ms"]):
                self.assertEqual(pitch[t0]["f0_hz"], ref["f0_hz"])
                self.assertEqual(pitch[t0]["rms_db"], ref["rms_db"])
        # the 836.94 ms frame is the unvoiced one
        self.assertIn(0, [p["f0_hz"] for p in pitch.values()])

    def test_word_tier_is_gapless_and_ordered(self) -> None:
        """v2 derives interval ends from the next start, so tiling must hold."""
        rows = self.layers["words"].to_pylist()
        times = [r["t0"] for r in rows]
        self.assertEqual(times, sorted(times))
        self.assertEqual(len(times), len(set(times)))
        md = {k.decode(): v.decode() for k, v in self.layers["words"].schema.metadata.items()}
        self.assertEqual(md["xkl.tier.kind"], "interval")
        self.assertGreater(int(md["xkl.tier.extent_samples"]), times[-1])
        self.assertTrue(any(r["text"] == "" for r in rows), "no silence intervals")


if __name__ == "__main__":
    unittest.main()
