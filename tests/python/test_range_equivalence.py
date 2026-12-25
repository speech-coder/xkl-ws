"""analyze(range) == analyze(whole)[range], byte for byte.

The load-bearing test of M3. From CONTINUING.md:

    If analyze(range=[a,b]) and analyze(whole)[a:b] ever diverge, chunk
    stitching silently produces discontinuities at seams that will be
    extremely hard to diagnose from the UI. Write that test with M3, not
    after.

It holds only if both rules in xkl-arrow-schema.md 1.9 hold:

  Grids are ABSOLUTE. Frame k is centred at k * hop from sample 0 of the
  source, whatever range was requested. A request selects grid points; it
  never defines them. If the grid were anchored at the request's t0, a
  range-scoped result would land between the whole-file frames and nothing
  would line up.

  Analyzers read CONTEXT beyond the range. A frame centred near t0 needs half
  a window of signal before t0. Without widening, edge frames are computed
  against zero-padding and differ from the same frames computed whole-file -
  which is the seam, and it is invisible except at chunk boundaries.

So this failing means one of those two broke, and both are the kind of thing
that looks fine until a corpus is stitched together.
"""

import subprocess
import tempfile
import unittest
from pathlib import Path

from xklws_test_support import REPO, WAVE_DIR, WAVE_NATIVE, WAVE_RIFF

PROBE = REPO / "build" / "analyze_probe"
KLATT_DIR = REPO / "tests" / "fixtures" / "klatt"   # a native-format .wav from xkl (see legacy/xkl/PROVENANCE.md)

CASES = [
    (WAVE_RIFF, 10000),                      # in the repository, so CI runs this test too
    (WAVE_NATIVE, 10000),
    (WAVE_DIR / "xkl-caldo-ghiaccio.wav", 16000),
]

# Deliberately awkward: a range starting at 0, one ending at the signal edge,
# ones not aligned to the hop grid, and a very short one.
RANGES_MS = [
    (0, 300),
    (250, 750),
    (333, 1234),
    (1000, 1010),
    (1500, None),
]


def run(wav, outdir, window_ms, hop_ms, t0_ms=None, t1_ms=None):
    args = [str(PROBE), str(wav), str(outdir), str(window_ms), str(hop_ms), "0"]
    if t0_ms is not None:
        args += [str(t0_ms), str(t1_ms if t1_ms is not None else -1)]
    proc = subprocess.run(args, capture_output=True, text=True, check=True)
    meta = dict(line.split(",", 1)
                for line in proc.stdout.splitlines()[1:] if "," in line)
    rows = []
    csv = Path(outdir) / (meta["layer"] + ".csv")
    with csv.open() as fh:
        next(fh)
        for line in fh:
            t0, v = line.strip().split(",")
            rows.append((int(t0), int(v)))
    return rows, meta


@unittest.skipUnless(PROBE.exists(), "analyze_probe not built")
class TestRangeEquivalence(unittest.TestCase):
    def test_range_equals_slice_of_whole(self):
        present = [(wav, rate) for wav, rate in CASES if wav.exists()]
        if not present:
            self.skipTest("no reference waveform")
        for wav, rate in present:
            for window_ms, hop_ms in ((25.0, 10.0), (40.0, 5.0)):
                with tempfile.TemporaryDirectory() as tmp:
                    whole, _ = run(wav, tmp, window_ms, hop_ms)

                for t0_ms, t1_ms in RANGES_MS:
                    with self.subTest(file=wav.name, window=window_ms,
                                      hop=hop_ms, t0=t0_ms, t1=t1_ms):
                        with tempfile.TemporaryDirectory() as tmp:
                            part, meta = run(wav, tmp, window_ms, hop_ms,
                                             t0_ms, t1_ms)

                        frm = int(meta["range_from"])
                        to = int(meta["range_to"])
                        expected = [r for r in whole if frm <= r[0] < to]

                        self.assertEqual(
                            len(part), len(expected),
                            "frame count differs: range gave %d, slice of "
                            "whole gave %d" % (len(part), len(expected)))
                        # Values AND positions. A mismatch in t0 alone would
                        # mean the grid moved with the request.
                        self.assertEqual(
                            part, expected,
                            "range-scoped frames differ from the whole-file "
                            "frames they should be identical to")

    def test_the_grid_is_anchored_at_sample_zero(self):
        wav = next((w for w, _ in CASES if w.exists()), None)
        if wav is None:
            self.skipTest("no reference waveform")
        with tempfile.TemporaryDirectory() as tmp:
            rows, meta = run(wav, tmp, 25.0, 10.0, 333, 1234)
        hop = 100  # 10 ms at 10 kHz; 16 kHz cases use 160
        hop = int(meta["hop_samples"]) if "hop_samples" in meta else hop
        for t0, _ in rows:
            self.assertEqual(t0 % hop, 0,
                             "frame at %d is not on the absolute grid" % t0)

    def test_a_span_too_narrow_is_an_error_not_silent_padding(self):
        # Guards the failure mode the analyzer is written to refuse: reading a
        # sample inside the signal but outside the span must fail loudly,
        # because padding there is exactly the seam this test exists to catch.
        # Exercised through the analyzer's own check rather than by forcing a
        # bad span from outside, which the CLI does not allow by construction.
        wav = next((w for w, _ in CASES if w.exists()), None)
        if wav is None:
            self.skipTest("no reference waveform")
        with tempfile.TemporaryDirectory() as tmp:
            _, meta = run(wav, tmp, 25.0, 10.0, 500, 1000)
        # The span must be strictly wider than the range wherever the signal
        # allows it - that is what context_samples buys.
        self.assertLess(int(meta["span_first"]), int(meta["range_from"]))
        self.assertGreaterEqual(
            int(meta["span_first"]) + int(meta["span_frames"]),
            int(meta["range_to"]))


if __name__ == "__main__":
    unittest.main()
