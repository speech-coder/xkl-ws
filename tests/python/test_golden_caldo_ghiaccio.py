"""Golden reference: xkl-caldo-ghiaccio.wav at 852 ms.

Reference values were read off the legacy Motif xkl application with a
25.6 ms smoothed analysis window. This is ground truth in the §6 sense - the
numbers the port is ultimately trying to reproduce.

    F0  = 130 Hz      RMS = 67 dB
    F1  =  180 Hz  amp 62
    F2  =  663 Hz  amp 66
    F3  = 1664 Hz  amp 61
    F4  = 3868 Hz  amp 48
    F5  = 6875 Hz  amp 23

IMPORTANT - the port does not reproduce these yet, and the reason is
structural rather than a small numeric drift:

The reference comes from `xkl/xklspec.c`, the Motif application's own spectrum
slice. What we ported is `lspecto/`, which is a *separate implementation* of
the same algorithm lineage - xkl's Makefile does not link any lspecto object.
xklspec.c has its own getform(), testhidden(), zap_insig_peak(), dft(), mkwnd()
and mgtodb(), all parameterised on an XSPECTRO context struct rather than on
globals.

Measured at t = 13632 samples (852 ms @ 16 kHz), our lspecto path gives:

    ref   F1=180  F2=663   F3=1664  F4=3868  F5=6875
    ours  F1=629  F2=1691  F3=2320  F4=3875  F5=7078

Reading those side by side: our F1 lines up with the reference F2, our F2 with
the reference F3, and F4 agrees to 0.2%. So the tracker is locating largely the
same spectral peaks, but misses the 180 Hz F1 and inserts a spurious 2320 Hz
peak. That is the signature of a shorter analysis window - ours runs at
sizwin = 299 samples (18.7 ms at 16 kHz) against the reference's 25.6 ms
(410 samples), and 180 Hz cannot be resolved from a 130 Hz F0 at that length.
Amplitudes are on an entirely different scale (~500 vs ~62), i.e. a different
gain offset.

So the full comparison is marked expectedFailure: it records the target without
breaking the build, and unittest reports an *unexpected success* the moment the
port starts matching - which is exactly the signal wanted.
"""
from __future__ import annotations

import unittest

from xklws_test_support import (
    WAVE_CALDO,
    group_by_frame,
    ms_to_samples,
    nyquist_hz,
    parse_formants,
    run_characterize,
)

TARGET_MS = 852.0
WINDOW_MS = 25.6                 # reference analysis window

# (freq_hz, amp) as reported by the legacy Motif application.
REFERENCE_FORMANTS = [
    (180, 62),
    (663, 66),
    (1664, 61),
    (3868, 48),
    (6875, 23),
]
REFERENCE_F0_HZ = 130
REFERENCE_RMS_DB = 67

FREQ_TOLERANCE = 0.05            # 5% - generous; peak interpolation differs


def _frame_at_target():
    """Formants from the frame nearest 852 ms.

    incr=16 samples (1 ms at 16 kHz) so a frame lands within half a millisecond
    of the target without the harness needing to accept an exact time.
    """
    text = run_characterize(WAVE_CALDO, "formants", incr=16)
    frames = group_by_frame(parse_formants(text))
    target = ms_to_samples(TARGET_MS, WAVE_CALDO)
    nearest = min(frames, key=lambda t: abs(t - target))
    return frames[nearest]


class CaldoGhiaccioAt852ms(unittest.TestCase):
    """What the port can be held to today, at the reference time point."""

    @classmethod
    def setUpClass(cls) -> None:
        cls.rows = _frame_at_target()

    def test_analysis_produces_formants(self) -> None:
        self.assertGreater(len(self.rows), 0, "no formants at the reference time")

    def test_formant_count_matches_reference(self) -> None:
        """A voiced vowel should yield the same number of formants (5)."""
        self.assertEqual(len(self.rows), len(REFERENCE_FORMANTS))

    def test_all_within_nyquist_for_16k(self) -> None:
        """F5 at ~6.9 kHz needs the 16 kHz rate; it is above 10 kHz Nyquist."""
        limit = nyquist_hz(WAVE_CALDO)
        self.assertEqual(limit, 8000)
        for f in self.rows:
            with self.subTest(index=f.index):
                self.assertLess(f.freq_hz, limit)

    def test_f4_matches_reference(self) -> None:
        """F4 already agrees closely; hold onto that so it cannot regress.

        F4 is the one formant both implementations place almost identically
        (3875 vs 3868, 0.2%), which is good evidence the underlying peak
        finder is sound and that the disagreement lower down is about window
        length rather than a broken algorithm.
        """
        f4 = self.rows[3]
        ref_hz = REFERENCE_FORMANTS[3][0]
        self.assertAlmostEqual(
            f4.freq_hz / ref_hz,
            1.0,
            delta=FREQ_TOLERANCE,
            msg=f"F4 {f4.freq_hz} Hz drifted from reference {ref_hz} Hz",
        )


class GoldenReferenceTarget(unittest.TestCase):
    """The full reference comparison. See module docstring for why this fails."""

    @unittest.expectedFailure
    def test_all_formants_match_legacy_motif_xkl(self) -> None:
        rows = _frame_at_target()
        self.assertEqual(len(rows), len(REFERENCE_FORMANTS))
        for i, (ref_hz, _ref_amp) in enumerate(REFERENCE_FORMANTS):
            got = rows[i].freq_hz
            self.assertAlmostEqual(
                got / ref_hz,
                1.0,
                delta=FREQ_TOLERANCE,
                msg=f"F{i + 1}: got {got} Hz, reference {ref_hz} Hz",
            )

    @unittest.expectedFailure
    def test_f0_and_rms_exposed(self) -> None:
        """Neither F0 nor RMS is exposed by the harness yet.

        getf0() lives in lspgetf0.c and is compiled into libxkl-core, but the
        harness does not drive it, and RMS is not computed anywhere in the
        ported subset. Both are needed before this reference point
        (F0 = 130 Hz, RMS = 67 dB) can be checked end to end.
        """
        self.fail("F0 and RMS not yet exposed by the characterization harness")


if __name__ == "__main__":
    unittest.main()
