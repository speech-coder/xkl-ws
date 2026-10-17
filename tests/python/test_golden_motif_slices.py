"""Every reading in golden-motif-xkl.json, against the ported xkl analysis.

This is the test the C5 reversal exists for. The readings were transcribed
from screenshots of the Motif application; reproducing them exactly is what
turns "the port reuses the legacy numerics" from a claim into a fact.

Three conventions matter, and all three are in the fixture's own _comment:

  - `fltr[]` and `foramp[]` are dB times ten. xklspec.c:655 renders RMS as
    `fltr[lenfltr]/10`, so characterize divides by 10 to match the UI.
  - A negative `forfreq[]` marks a HIDDEN formant, rendered '*' in the UI and
    recorded as "hidden": true here. The value is its absolute value.
  - `f0_hz: 0` is a real reading (unvoiced), not a missing one.

The representation is SPECTROGRAM, not CRIT_BAND. The UI menu (xkl.c:381-384)
lists "s Smoothed spectrum" and "c Critical-band" as separate items, and the
fixture's `smoothed_window_ms` is the 's' parameter.
"""

import json
import subprocess
import unittest

from xklws_test_support import CHARACTERIZE, FIXTURES, WAVE_DIR

FIXTURE = FIXTURES / "golden-motif-xkl.json"
WAVEFORM = WAVE_DIR / "xkl-caldo-ghiaccio.wav"


def parse_slice(text):
    """characterize's slice output -> the shape the fixture uses."""
    out, peaks = {}, []
    for line in text.splitlines():
        parts = line.split(",")
        if parts[0] in ("t_ms", "f0_hz", "rms_db"):
            out[parts[0]] = float(parts[1]) if parts[0] == "t_ms" else int(parts[1])
        elif parts[0] not in ("index",) and len(parts) == 4:
            peaks.append({
                "freq_hz": int(parts[1]),
                "amp": int(parts[2]),
                "hidden": parts[3] == "true",
            })
    out["peaks"] = peaks
    return out


@unittest.skipUnless(CHARACTERIZE.exists(), "characterize not built")
@unittest.skipUnless(WAVEFORM.exists(), "reference waveform not available")
class TestGoldenMotifSlices(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with FIXTURE.open() as fh:
            cls.golden = json.load(fh)
        cls.window_ms = cls.golden["slice_params"]["smoothed_window_ms"]

    def run_slice(self, t_ms):
        proc = subprocess.run(
            [str(CHARACTERIZE), str(WAVEFORM), "slice", str(t_ms),
             str(self.window_ms), "smoothed"],
            capture_output=True, text=True, check=True,
        )
        return parse_slice(proc.stdout)

    def test_every_reading_matches(self):
        for reading in self.golden["readings"]:
            # t_ms_exact is present only where the reported time was rounded;
            # see the t_ms_note on that reading.
            t_ms = reading.get("t_ms_exact", reading["t_ms"])
            with self.subTest(t_ms=t_ms, screenshot=reading.get("screenshot")):
                got = self.run_slice(t_ms)

                self.assertEqual(got["f0_hz"], reading["f0_hz"], "f0")
                self.assertEqual(got["rms_db"], reading["rms_db"], "rms")
                self.assertEqual(
                    len(got["peaks"]), len(reading["peaks"]),
                    "peak count: got %s, expected %s"
                    % ([p["freq_hz"] for p in got["peaks"]],
                       [p["freq_hz"] for p in reading["peaks"]]),
                )
                for i, (g, e) in enumerate(zip(got["peaks"], reading["peaks"])):
                    self.assertEqual(g["freq_hz"], e["freq_hz"], "peak %d freq" % i)
                    self.assertEqual(g["amp"], e["amp"], "peak %d amp" % i)
                    self.assertEqual(g["hidden"], e["hidden"], "peak %d hidden" % i)


if __name__ == "__main__":
    unittest.main()
