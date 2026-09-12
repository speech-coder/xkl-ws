"""End-to-end test: legacy analysis -> Arrow, with no transcribed numbers.

test_arrow_v2_example.py checks that the *format* carries reference values.
This checks the whole chain: libxkl-core computes over a real waveform,
examples/analyze_to_arrow emits schema v2, and pyarrow reads it back.

Also covers the window-size parameter, including that changing it actually
changes the result - which is the point of exposing it, since examining how
results move with the analysis window is a core feature of the original app.

Requires the tool to have been built:

    cmake -S . -B build -DXKL_WS_BUILD_ARROW_EXAMPLE=ON
    cmake --build build --target analyze_to_arrow
"""
from __future__ import annotations

import json
import subprocess
import tempfile
import unittest
from pathlib import Path

from xklws_test_support import FIXTURES, REPO, WAVE_CALDO

ANALYZE = REPO / "build" / "analyze_to_arrow"

try:
    import pyarrow as pa
except ImportError:  # pragma: no cover
    pa = None

GOLDEN = json.loads((FIXTURES / "golden-motif-xkl.json").read_text())
RATE = GOLDEN["source"]["sample_rate_hz"]

HOP_MS = 10.0            # keeps the suite fast; 1 ms is ~10x the frames
MAX_WIN_LPC = 256        # lsp.c:458


def analyze(dest: Path, window_ms: float, hop_ms: float = HOP_MS) -> dict:
    """Run the tool and return {layer_name: pyarrow.Table}."""
    proc = subprocess.run(
        [str(ANALYZE), str(WAVE_CALDO), str(dest), str(window_ms), str(hop_ms)],
        capture_output=True, text=True, timeout=300,
    )
    if proc.returncode != 0:
        raise AssertionError(f"analyze_to_arrow failed: {proc.stderr.strip()}")
    out = {}
    for name, fn in (("formants", "formants.lpc.v1.arrow"),
                     ("spectrum", "spectrum.lpc.v1.arrow")):
        with pa.ipc.open_stream(dest / fn) as r:
            out[name] = r.read_all()
    out["_stderr"] = proc.stderr
    return out


def meta(table) -> dict[str, str]:
    return {k.decode(): v.decode() for k, v in (table.schema.metadata or {}).items()}


@unittest.skipIf(pa is None, "pyarrow not installed")
@unittest.skipUnless(
    ANALYZE.exists(), "analyze_to_arrow not built (-DXKL_WS_BUILD_ARROW_EXAMPLE=ON)"
)
@unittest.skipUnless(WAVE_CALDO.exists(), f"waveform not found: {WAVE_CALDO}")
class AnalyzeToArrow(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._tmp = tempfile.TemporaryDirectory()
        cls.out = analyze(Path(cls._tmp.name), window_ms=16.0)

    @classmethod
    def tearDownClass(cls) -> None:
        cls._tmp.cleanup()

    def test_produces_frames_in_both_layers(self) -> None:
        self.assertGreater(self.out["formants"].num_rows, 100)
        self.assertEqual(self.out["formants"].num_rows,
                         self.out["spectrum"].num_rows)

    def test_header_records_how_the_numbers_were_produced(self) -> None:
        """Provenance is the point: a consumer must be able to tell."""
        md = meta(self.out["formants"])
        self.assertEqual(md["xkl.format.version"], "2")
        self.assertIn("libxkl-core", md["xkl.producer"])
        self.assertAlmostEqual(float(md["xkl.analysis.window_ms"]), 16.0)
        self.assertAlmostEqual(float(md["xkl.analysis.hop_ms"]), HOP_MS)
        self.assertEqual(int(md["xkl.analysis.window_samples"]), 256)
        self.assertEqual(int(md["xkl.analysis.lpc_order"]), 14)
        self.assertEqual(int(md["xkl.pcm.sample_rate"]), RATE)

    def test_pcm_referenced_not_embedded(self) -> None:
        md = meta(self.out["formants"])
        self.assertTrue(md["xkl.pcm.uri"].startswith("file://"))
        names = {f.name for f in self.out["formants"].schema}
        self.assertNotIn("waveform", names)

    def test_frames_land_on_the_hop_grid(self) -> None:
        hop = round(HOP_MS * RATE / 1000)
        t0s = self.out["formants"].column("t0").to_pylist()
        self.assertEqual(t0s, sorted(t0s))
        for t in t0s:
            with self.subTest(t0=t):
                self.assertEqual(t % hop, 0)

    def test_spectrum_width_matches_noutchan(self) -> None:
        self.assertEqual(
            self.out["spectrum"].schema.field("values").type.list_size, 128)

    def test_formant_invariants_hold_on_computed_output(self) -> None:
        """Same properties asserted for the CSV path, now over Arrow."""
        nyquist = RATE // 2
        for row in self.out["formants"].to_pylist():
            n = row["n_peaks"]
            with self.subTest(t0=row["t0"]):
                self.assertGreaterEqual(n, 0)
                self.assertLessEqual(n, 8)
                freqs = [abs(f) for f in row["freq_hz"][:n]]
                self.assertEqual(freqs, sorted(freqs), "peaks out of order")
                for f in freqs:
                    self.assertGreater(f, 0)
                    self.assertLess(f, nyquist)
                # slots past n_peaks are the 0 sentinel
                for i in range(n, 8):
                    self.assertEqual(row["freq_hz"][i], 0)

    def test_hidden_formant_sign_survives_the_round_trip(self) -> None:
        """At least one negative frequency should appear over a whole file."""
        any_hidden = any(
            f < 0
            for row in self.out["formants"].to_pylist()
            for f in row["freq_hz"][: row["n_peaks"]]
        )
        self.assertTrue(any_hidden, "no hidden formants found in the whole file")


@unittest.skipIf(pa is None, "pyarrow not installed")
@unittest.skipUnless(ANALYZE.exists(), "analyze_to_arrow not built")
@unittest.skipUnless(WAVE_CALDO.exists(), f"waveform not found: {WAVE_CALDO}")
class WindowSizeParameter(unittest.TestCase):
    """The window is a parameter, and it demonstrably changes the analysis."""

    def test_window_changes_the_result(self) -> None:
        with tempfile.TemporaryDirectory() as a, tempfile.TemporaryDirectory() as b:
            narrow = analyze(Path(a), window_ms=6.4)
            wide = analyze(Path(b), window_ms=16.0)

        self.assertEqual(int(meta(narrow["formants"])["xkl.analysis.window_samples"]),
                         round(6.4 * RATE / 1000))
        self.assertEqual(int(meta(wide["formants"])["xkl.analysis.window_samples"]), 256)

        n_spec = narrow["spectrum"].column("values").to_pylist()
        w_spec = wide["spectrum"].column("values").to_pylist()
        self.assertNotEqual(
            n_spec, w_spec,
            "a 6.4 ms and a 16 ms window produced identical spectra")

    def test_oversized_window_is_clamped_with_a_note(self) -> None:
        """25.6 ms is 410 samples at 16 kHz - past the LPC limit.

        getspec() truncates rather than folds for LPC_SPECT: it fills
        dftmag[0..255] and then calls pcode(dftmag, sizwin, ...), so a window
        above 256 makes pcode read values left over from the previous call.
        The tool must clamp and say so rather than compute from stale memory.
        """
        with tempfile.TemporaryDirectory() as d:
            out = analyze(Path(d), window_ms=25.6)
        md = meta(out["formants"])
        self.assertEqual(int(md["xkl.analysis.window_samples"]), MAX_WIN_LPC)
        self.assertIn("clamping", out["_stderr"])
        # the requested value is still recorded, so the clamp is visible
        self.assertAlmostEqual(float(md["xkl.analysis.window_ms"]), 25.6)


if __name__ == "__main__":
    unittest.main()
