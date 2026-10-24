"""Analysis above sizfft 512, which used to read out of bounds.

quickspec resets lenfltr to nchan after makefbank for CRIT_BAND but upstream
did not for SPECTROGRAM, leaving it at sizfft/2 while the summing loop indexes
nstart[NFMAX]. Measured before the fix:

    sizfft <= 512   in bounds - every rate the golden fixtures use
    sizfft = 1024   reads past nstart[] and returns SILENTLY WRONG numbers
    sizfft = 2048   segfaults

Nothing else in the suite reaches sizfft > 512, because the corpus the golden
fixtures use is 10 and 16 kHz. This is the only guard on the 44.1 kHz path,
which is the rate LaMIT uses.

The silent-wrong-numbers case is the one worth remembering: a test that only
checked for a crash would have passed at 1024.
"""

import subprocess
import unittest

from xklws_test_support import CHARACTERIZE, WAVE_DIR

WAVEFORM = WAVE_DIR / "LDN_II_1.wav"   # 44.1 kHz, RIFF


def slice_at(t_ms, window_ms, rep="smoothed"):
    proc = subprocess.run(
        [str(CHARACTERIZE), str(WAVEFORM), "slice",
         str(t_ms), str(window_ms), rep],
        capture_output=True, text=True,
    )
    out = {"peaks": []}
    for line in proc.stdout.splitlines():
        f = line.split(",")
        if f[0] in ("f0_hz", "rms_db"):
            out[f[0]] = int(f[1])
        elif len(f) == 4 and f[0] != "index":
            out["peaks"].append((int(f[1]), int(f[2])))
    return proc.returncode, out, proc.stderr


@unittest.skipUnless(CHARACTERIZE.exists(), "characterize not built")
@unittest.skipUnless(WAVEFORM.exists(), "44.1 kHz reference not available")
class TestHighRateAnalysis(unittest.TestCase):
    # 44.1 kHz: 11.6 ms -> sizfft 512, 20 ms -> 1024, 25.6 ms -> 2048.
    # The last two are the ones that were broken.
    WINDOWS_MS = [11.6, 20.0, 25.6, 40.0]

    def test_no_crash_above_the_old_ceiling(self):
        for window_ms in self.WINDOWS_MS:
            with self.subTest(window_ms=window_ms):
                rc, got, err = slice_at(5000, window_ms)
                self.assertEqual(rc, 0, "exited %d: %s" % (rc, err.strip()))
                self.assertIn("f0_hz", got, "no output: %s" % err.strip())

    def test_results_are_plausible_not_merely_present(self):
        # Values, not just a zero exit: reading past nstart[] at sizfft 1024
        # produced output that looked structurally fine.
        rc, got, err = slice_at(5000, 25.6)
        self.assertEqual(rc, 0, err.strip())
        self.assertTrue(got["peaks"], "no formant peaks found")

        nyquist = 44100 // 2
        for freq, amp in got["peaks"]:
            self.assertGreater(freq, 0)
            self.assertLess(freq, nyquist, "peak above Nyquist")
            self.assertTrue(-20 <= amp <= 120, "implausible amplitude %d" % amp)

        self.assertTrue(0 <= got["f0_hz"] <= 500,
                        "implausible f0 %d" % got["f0_hz"])
        self.assertTrue(0 < got["rms_db"] < 120,
                        "implausible rms %d" % got["rms_db"])

    def test_band_reaches_beyond_the_old_257_channel_limit(self):
        # NFMAX bounded the bank to 257 channels; at 44.1 kHz with sizfft 2048
        # that covered only the lowest ~5.5 kHz. Energy above it must now be
        # reachable at all - this asserts coverage, not a specific peak.
        rc, got, _ = slice_at(5000, 25.6)
        self.assertEqual(rc, 0)
        highest = max(f for f, _ in got["peaks"])
        self.assertGreater(highest, 5512,
                           "no peak above the old 257-channel ceiling; "
                           "the filter bank may still be truncating the band")


if __name__ == "__main__":
    unittest.main()
