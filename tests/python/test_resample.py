"""The resampler, exercised on raw PCM with nothing else in the path.

The load-bearing test is aliasing. A naive decimator - take every Nth sample -
converts rates perfectly well and destroys the signal silently: content above
the target Nyquist folds back down into the speech band as a tone that was
never there. It looks like a working resampler until someone measures a
formant.

44.1 kHz to 16 kHz puts the target Nyquist at 8 kHz. A 15 kHz tone would fold
to |15000 - 16000| = 1000 Hz - right where F1 lives. That is the case below.

This matters here rather than in the abstract: LaMIT is 44.1 kHz and TIMIT is
16 kHz, so cross-corpus work resamples by definition, and the resampler is part
of the analysis (xkl-arrow-schema.md V2.1) rather than a preprocessing step.
"""

import subprocess
import tempfile
import unittest
from pathlib import Path

from xklws_test_support import REPO

PROBE = REPO / "build" / "resample_probe"

try:
    import numpy as np
except ImportError:  # pragma: no cover
    np = None


def tone(freq_hz, rate_hz, seconds=1.0, amp=12000):
    t = np.arange(int(rate_hz * seconds)) / float(rate_hz)
    return np.round(amp * np.sin(2 * np.pi * freq_hz * t)).astype("<i2")


def dominant_hz(samples, rate_hz):
    spec = np.abs(np.fft.rfft(samples.astype(np.float64)))
    return np.fft.rfftfreq(len(samples), 1.0 / rate_hz)[int(np.argmax(spec))]


def rms(samples):
    x = samples.astype(np.float64)
    return float(np.sqrt(np.mean(x * x)))


@unittest.skipUnless(PROBE.exists(), "resample_probe not built")
@unittest.skipUnless(np is not None, "numpy not installed")
class TestResample(unittest.TestCase):
    def run_probe(self, samples, from_hz, to_hz):
        with tempfile.TemporaryDirectory() as tmp:
            src, dst = Path(tmp) / "in.raw", Path(tmp) / "out.raw"
            samples.tofile(src)
            proc = subprocess.run(
                [str(PROBE), str(src), str(from_hz), str(to_hz), str(dst)],
                capture_output=True, text=True, check=True)
            meta = dict(line.split(",") for line in proc.stdout.splitlines())
            return np.fromfile(dst, dtype="<i2"), meta

    def test_a_tone_survives_downsampling(self):
        out, meta = self.run_probe(tone(1000, 44100), 44100, 16000)
        self.assertEqual(int(meta["rate_hz"]), 16000)
        self.assertAlmostEqual(len(out), 16000, delta=4)
        self.assertAlmostEqual(dominant_hz(out, 16000), 1000, delta=2)

    def test_content_above_the_target_nyquist_does_not_alias(self):
        # 15 kHz, well above 16 kHz's 8 kHz Nyquist. A decimator folds this to
        # 1000 Hz at nearly full amplitude; a real resampler removes it.
        loud = tone(15000, 44100)
        out, _ = self.run_probe(loud, 44100, 16000)

        self.assertLess(
            rms(out), rms(loud) * 0.02,
            "energy above the target Nyquist survived downsampling - this is "
            "decimation without an anti-alias filter, and it puts a phantom "
            "tone in the speech band")

    def test_upsampling_preserves_the_tone(self):
        out, meta = self.run_probe(tone(1000, 16000), 16000, 44100)
        self.assertEqual(int(meta["rate_hz"]), 44100)
        self.assertAlmostEqual(dominant_hz(out, 44100), 1000, delta=2)

    def test_equal_rates_are_reported_as_no_resampling(self):
        src = tone(1000, 16000)
        out, meta = self.run_probe(src, 16000, 16000)
        self.assertEqual(meta["resampler"], "none",
                         "a no-op must be recorded as a no-op")
        np.testing.assert_array_equal(out, src, "samples changed on a no-op")

    def test_the_resampler_identifies_itself(self):
        _, meta = self.run_probe(tone(1000, 44100), 44100, 16000)
        # V2.1 requires implementation, version and quality - a consumer
        # cannot reproduce an analysis without knowing all three.
        self.assertRegex(meta["resampler"], r"^soxr/\d+\.\d+\.\d+/VHQ$")


if __name__ == "__main__":
    unittest.main()
