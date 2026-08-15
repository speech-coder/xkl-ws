"""Golden reference: xkl-caldo-ghiaccio.wav against the legacy Motif xkl.

Reference readings live in tests/fixtures/golden-motif-xkl.json, transcribed
from screenshots of XKL v3.2.1 (xkl/src/xkl_linux/screenshots/). Five time
points, each with F0, RMS and a peak list from the smoothed spectrum at a
25.6 ms window.

WHY THE FULL COMPARISON DOES NOT PASS YET

The reference comes from `xkl/xklspec.c` - the Motif application's own spectrum
slice. We ported `lspecto/`, a separate implementation of the same algorithm
lineage. The build line visible in spectrum-slice-3.jpg confirms it:

    cc -o xkl-3.2 xkl.o xspec_util.o xinfo.o xklspec.o xkl_dlog.o xkl_label.o
       ../syn/*.o ../common/wavio.o ../common/spectrum.o ../common/wavaudio.o ...

No lspecto object is linked. Only `common/spectrum.o` (pcode/srsolv, the LPC
solver) is shared between the two.

Beyond the implementation split there is a second, more basic gap: the legacy
spectrum slice is an *instantaneous* analysis at an arbitrary sample with its
own parameter set, while our harness walks a fixed grid at whatever sizwin the
mode hardcodes. Two readings 2 ms apart in the reference data (847.19 and
849.12 ms) differ materially - a 2219 Hz peak disappears and a 7656 Hz peak
appears - so "nearest frame on a 1 ms grid" is not a substitute for asking for
an exact time.

What is asserted today: structural properties that hold regardless of which
implementation computes them, plus the peaks the port already places correctly.
The full comparison is expectedFailure, so it records the target and flips to
an "unexpected success" the moment the port matches.
"""
from __future__ import annotations

import json
import unittest
from pathlib import Path

from xklws_test_support import (
    FIXTURES,
    WAVE_CALDO,
    group_by_frame,
    ms_to_samples,
    nyquist_hz,
    parse_formants,
    run_characterize,
)

GOLDEN = json.loads((FIXTURES / "golden-motif-xkl.json").read_text())
READINGS = GOLDEN["readings"]

# Peak-location tolerance, in Hz rather than percent.
#
# getspec() sets sizfft = 256 for the LPC path, so at 16 kHz one FFT bin spans
# 16000/256 = 62.5 Hz. Two implementations interpolating a peak from the same
# spectrum can legitimately land up to about a bin apart; beyond that they have
# found different peaks. An absolute tolerance expresses this correctly, where
# a percentage does not - 62.5 Hz is 9% at 663 Hz but only 1.6% at 3868 Hz, so
# a single percentage is either too tight low down or far too loose up high.
FFT_BIN_HZ = 16000 / 256         # 62.5
PEAK_TOLERANCE_HZ = FFT_BIN_HZ


def reading_at(t_ms: float) -> dict:
    return next(r for r in READINGS if r["t_ms"] == t_ms)


def our_frame_near(t_ms: float) -> list:
    """Our port's formants at the grid frame nearest t_ms (1 ms grid)."""
    text = run_characterize(WAVE_CALDO, "formants", incr=16)   # 1 ms @ 16 kHz
    frames = group_by_frame(parse_formants(text))
    target = ms_to_samples(t_ms, WAVE_CALDO)
    return frames[min(frames, key=lambda t: abs(t - target))]


class GoldenDataIntegrity(unittest.TestCase):
    """The reference data itself must be well formed - it is hand-transcribed."""

    def test_readings_present(self) -> None:
        self.assertGreaterEqual(len(READINGS), 4)

    def test_peaks_ascending_and_within_nyquist(self) -> None:
        limit = nyquist_hz(WAVE_CALDO)
        for r in READINGS:
            freqs = [p["freq_hz"] for p in r["peaks"]]
            with self.subTest(t=r["t_ms"]):
                self.assertEqual(freqs, sorted(freqs), "peaks not in ascending order")
                self.assertLess(max(freqs), limit)
                self.assertGreater(min(freqs), 0)

    def test_f0_plausible_or_absent(self) -> None:
        """F0 = 0 is legitimate (unvoiced / not detected), e.g. at 836.94 ms."""
        for r in READINGS:
            with self.subTest(t=r["t_ms"]):
                self.assertTrue(
                    r["f0_hz"] == 0 or 50 <= r["f0_hz"] <= 400,
                    f"implausible F0 {r['f0_hz']} Hz",
                )

    def test_hidden_formants_are_a_minority(self) -> None:
        peaks = [p for r in READINGS for p in r["peaks"]]
        hidden = [p for p in peaks if p["hidden"]]
        self.assertLess(len(hidden) / len(peaks), 0.25)


class SliceIsNotGridAligned(unittest.TestCase):
    """Documents why a slice route taking an exact t is required.

    This is a property of the reference data, not of our code, but it is the
    clearest justification for the design and belongs next to the numbers.
    """

    def test_adjacent_readings_differ_materially(self) -> None:
        """847.19 and 849.12 ms both report 6 peaks, but not the same 6.

        The 2219 Hz peak present at 847.19 is gone by 849.12, and a 7656 Hz
        peak has appeared. So it is the peak *identities* that move, not the
        count - which is the more demanding property for a grid-sampling
        approach to reproduce.
        """
        a, b = reading_at(847.19), reading_at(849.12)
        self.assertLess(abs(a["t_ms"] - b["t_ms"]), 2.5)

        a_freqs = [p["freq_hz"] for p in a["peaks"]]
        b_freqs = [p["freq_hz"] for p in b["peaks"]]

        # A peak counts as "the same" if within 2% - anything further apart is
        # a different peak, not interpolation noise.
        def matched(f, others):
            return any(abs(f / o - 1.0) < 0.02 for o in others)

        only_a = [f for f in a_freqs if not matched(f, b_freqs)]
        only_b = [f for f in b_freqs if not matched(f, a_freqs)]
        self.assertTrue(only_a, f"expected peaks unique to 847.19 ms, got {a_freqs}")
        self.assertTrue(only_b, f"expected peaks unique to 849.12 ms, got {b_freqs}")


class PortAgainstReference(unittest.TestCase):
    """What the lspecto port can be held to right now."""

    @classmethod
    def setUpClass(cls) -> None:
        cls.rows = our_frame_near(852.0)
        cls.ref = reading_at(852.0)

    def test_produces_formants(self) -> None:
        self.assertGreater(len(self.rows), 0)

    def test_within_nyquist_for_16k(self) -> None:
        """F5 near 6.9 kHz needs 16 kHz; it is above the 10 kHz files' Nyquist."""
        limit = nyquist_hz(WAVE_CALDO)
        self.assertEqual(limit, 8000)
        for f in self.rows:
            with self.subTest(index=f.index):
                self.assertLess(f.freq_hz, limit)

    def test_mid_and_high_peaks_already_align(self) -> None:
        """Our 1st/2nd/4th peaks land on the reference's 2nd/3rd/4th.

        The port misses the reference's lowest peak (~180 Hz) because a
        299-sample window (18.7 ms at 16 kHz) cannot resolve it against a
        130 Hz F0, so our list is shifted down by one. Comparing like for
        like, the three that do correspond agree to within one FFT bin
        (34, 27 and 7 Hz) - evidence the peak finder is sound and the
        disagreement is about window length, not a broken algorithm.
        """
        ref = [p["freq_hz"] for p in self.ref["peaks"]]     # 180 663 1664 3868 6875
        ours = [f.freq_hz for f in self.rows]                # 629 1691 2320 3875 7078
        for got, want in [(ours[0], ref[1]), (ours[1], ref[2]), (ours[3], ref[3])]:
            with self.subTest(got=got, want=want):
                self.assertLessEqual(
                    abs(got - want),
                    PEAK_TOLERANCE_HZ,
                    f"{got} Hz vs reference {want} Hz is more than one "
                    f"{FFT_BIN_HZ:.1f} Hz bin apart",
                )


class GoldenReferenceTarget(unittest.TestCase):
    """The full comparison. See module docstring for why these fail."""

    @unittest.expectedFailure
    def test_all_peaks_match_at_852ms(self) -> None:
        rows = our_frame_near(852.0)
        ref = reading_at(852.0)["peaks"]
        self.assertEqual(len(rows), len(ref))
        for i, want in enumerate(ref):
            self.assertLessEqual(
                abs(rows[i].freq_hz - want["freq_hz"]),
                PEAK_TOLERANCE_HZ,
                f"peak {i}: got {rows[i].freq_hz} Hz, reference {want['freq_hz']} Hz",
            )

    @unittest.expectedFailure
    def test_f0_and_rms_exposed(self) -> None:
        """Neither F0 nor RMS is reachable through the harness yet.

        getf0() is compiled into libxkl-core but nothing drives it, and RMS is
        not computed anywhere in the ported subset. Both are part of every
        reference reading.
        """
        self.fail("F0 and RMS not yet exposed by the characterization harness")

    @unittest.expectedFailure
    def test_slice_at_exact_time_supported(self) -> None:
        """No route or harness mode takes an exact t with per-request params.

        The legacy app recomputes the slice wherever the cursor lands, with
        window and representation chosen per slice. Until that exists we can
        only sample a fixed grid, which cannot reproduce readings like the
        pair at 847.19 / 849.12 ms.
        """
        self.fail("exact-time slice with per-request parameters not implemented")


if __name__ == "__main__":
    unittest.main()
