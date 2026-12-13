"""Verify the numbers, not just that they survive the trip.

test_arrow_roundtrip proves the plumbing: metadata present, grid correct,
values in range. It would pass unchanged if RunEnergy computed the wrong
thing consistently. This computes energy independently in numpy from the same
PCM and requires agreement frame by frame.

Python cannot decode these files itself - the native Klatt container defeats
the stdlib wave module - so the PCM comes out of decode_probe --pcm, which
also makes the decode stage independently observable for the first time.

The second check is cheaper and catches a different failure: analyze_probe
fans ONE analyzer run into both an Arrow sink and a CSV sink, so if the two
disagree it can only be the encoding. A single writer/reader pair agrees with
itself even when both halves are wrong.
"""

import subprocess
import tempfile
import unittest
from pathlib import Path

from xklws_test_support import REPO, WAVE_DIR

DECODE = REPO / "build" / "decode_probe"
ANALYZE = REPO / "build" / "analyze_probe"
KLATT_DIR = REPO / "tests" / "fixtures" / "klatt"   # a native-format .wav from xkl (see legacy/xkl/PROVENANCE.md)

try:
    import numpy as np
    import pyarrow as pa
except ImportError:  # pragma: no cover
    np = None
    pa = None

CASES = [
    (WAVE_DIR / "xkl-caldo-ghiaccio.wav", 16000),
    (KLATT_DIR / "prosyn.wav", 10000),
]
WINDOW_MS, HOP_MS = 25.0, 10.0


def energy_reference(samples, rate, window_ms, hop_ms):
    """RunEnergy re-expressed in numpy. Deliberately a separate expression of
    the same definition rather than a port of the loop: zero-padded window
    centred on an absolute grid, RMS, dBFS, floored at -100."""
    win = int(window_ms * rate / 1000.0 + 0.5)
    hop = int(hop_ms * rate / 1000.0 + 0.5)
    half = win // 2
    n = len(samples)

    padded = np.concatenate([
        np.zeros(half, dtype=np.float64),
        samples.astype(np.float64),
        np.zeros(win, dtype=np.float64),
    ])

    out = []
    for k in range(0, (n + hop - 1) // hop):
        centre = k * hop
        seg = padded[centre: centre + win]
        rms = np.sqrt(np.sum(seg * seg) / win)
        if rms > 0.0:
            db = 20.0 * np.log10(rms / 32768.0)
            # Match std::lround: half away from zero. np.round is banker's
            # rounding (half to even) and differs on exactly .5 - which for
            # negative dB is every other tie. Getting this right is what lets
            # the comparison below be exact.
            out.append(-100 if db < -100.0
                       else int(np.sign(db) * np.floor(np.abs(db) + 0.5)))
        else:
            out.append(-100)
    return out


@unittest.skipUnless(DECODE.exists() and ANALYZE.exists(), "probes not built")
@unittest.skipUnless(np is not None, "numpy/pyarrow not installed")
class TestEnergyAgainstNumpy(unittest.TestCase):
    def test_matches_an_independent_implementation(self):
        for path, rate in CASES:
            if not path.exists():
                continue
            with self.subTest(file=path.name):
                with tempfile.TemporaryDirectory() as tmp:
                    raw = Path(tmp) / "pcm.raw"
                    subprocess.run([str(DECODE), "--pcm", str(raw), str(path)],
                                   capture_output=True, check=True)
                    samples = np.fromfile(raw, dtype="<i2")

                    proc = subprocess.run(
                        [str(ANALYZE), str(path), tmp,
                         str(WINDOW_MS), str(HOP_MS)],
                        capture_output=True, text=True, check=True)
                    layer_id = dict(
                        l.split(",", 1) for l in proc.stdout.splitlines()[1:]
                        if "," in l)["layer"]

                    with pa.ipc.open_stream(
                            str(Path(tmp) / (layer_id + ".arrow"))) as r:
                        table = r.read_all()
                    got = table["value"].to_pylist()

                    want = energy_reference(samples, rate, WINDOW_MS, HOP_MS)
                    self.assertEqual(len(got), len(want), "frame count")

                    # EXACT. An earlier version allowed one dB for rounding
                    # ties, and that was verified to swallow a deliberate bug:
                    # changing the dBFS reference from 32768 to 30000 shifts
                    # every frame by 0.77 dB and the test still passed. A
                    # tolerance wide enough to absorb a tie is wide enough to
                    # absorb a systematic scale error, so the rounding is
                    # matched above instead and this compares exactly.
                    self.assertEqual(
                        got, want,
                        "energy differs from the numpy reference at %d of %d "
                        "frames" % (sum(a != b for a, b in zip(got, want)),
                                    len(got)))

    def test_arrow_and_csv_encodings_agree(self):
        path = next((p for p, _ in CASES if p.exists()), None)
        if path is None:
            self.skipTest("no reference waveform available")

        with tempfile.TemporaryDirectory() as tmp:
            proc = subprocess.run([str(ANALYZE), str(path), tmp,
                                   str(WINDOW_MS), str(HOP_MS)],
                                  capture_output=True, text=True, check=True)
            layer_id = dict(l.split(",", 1) for l in proc.stdout.splitlines()[1:]
                            if "," in l)["layer"]

            with pa.ipc.open_stream(
                    str(Path(tmp) / (layer_id + ".arrow"))) as r:
                table = r.read_all()
            arrow_rows = list(zip(table["t0"].to_pylist(),
                                  table["value"].to_pylist()))

            csv_rows = []
            with (Path(tmp) / (layer_id + ".csv")).open() as fh:
                next(fh)  # header
                for line in fh:
                    t0, v = line.strip().split(",")
                    csv_rows.append((int(t0), int(v)))

            self.assertEqual(arrow_rows, csv_rows,
                             "the two sinks disagree about the same run")


if __name__ == "__main__":
    unittest.main()
