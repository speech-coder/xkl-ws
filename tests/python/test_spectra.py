"""Property tests for the legacy spectral analysis (getspec()).

Covers all three spectral representations. See test_formants.py for the
rationale on why these exist alongside tests/capture-baseline.sh.
"""
from __future__ import annotations

import unittest

from xklws_test_support import (
    WAVE_NATIVE,
    WAVE_RIFF,
    parse_spectra,
    run_characterize,
)

# getspec() dispatches on these; lsp.h and lspspec.c use different names for
# the same values (DFT_SPEC/DFT_MAG=0, SPECTO_SPEC/SPECTROGRAM=2,
# LPC_SPEC/LPC_SPECT=3). The harness takes the mode by name.
MODES = ("specto", "dft", "lpc")
EXPECTED_CHANNELS = 128          # noutchan, from lsp.h:99


class SpectralInvariants(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.frames = {m: parse_spectra(run_characterize(WAVE_RIFF, m)) for m in MODES}

    def test_all_modes_produce_output(self) -> None:
        """Regression guard.

        An earlier version of the harness bounded fltr[] by nchan instead of
        noutchan. nchan is set only by makefbank(), which getspec() does not
        call for DFT_MAG, so the dft and lpc modes silently emitted zero data
        rows - and the checksum baseline still 'passed', covering only the
        spectrogram path.
        """
        for mode in MODES:
            with self.subTest(mode=mode):
                self.assertGreater(
                    len(self.frames[mode]), 10, f"{mode}: no frames produced"
                )

    def test_channel_count_is_uniform(self) -> None:
        for mode in MODES:
            for frame in self.frames[mode]:
                with self.subTest(mode=mode, t=frame.t_samples):
                    self.assertEqual(frame.n_channels, EXPECTED_CHANNELS)
                    self.assertEqual(len(frame.values), EXPECTED_CHANNELS)

    def test_values_non_negative(self) -> None:
        """Outputs are dB-scaled magnitudes; the LPC branch clamps at 0."""
        for mode in MODES:
            for frame in self.frames[mode]:
                bad = [v for v in frame.values if v < 0]
                with self.subTest(mode=mode, t=frame.t_samples):
                    self.assertEqual(bad, [], f"{mode}: negative dB values {bad[:5]}")

    def test_output_is_not_constant(self) -> None:
        """Catches an analyzer wired up but not actually computing anything."""
        for mode in MODES:
            allvals = [v for f in self.frames[mode] for v in f.values]
            with self.subTest(mode=mode):
                self.assertGreater(
                    len(set(allvals)), 50, f"{mode}: output suspiciously uniform"
                )

    def test_modes_differ_from_each_other(self) -> None:
        """specto, dft and lpc are different representations of the signal.

        If any two agree exactly, a mode is not being dispatched - which is
        precisely the failure the harness had before noutchan was used.
        """
        digests = {
            m: tuple(v for f in self.frames[m] for v in f.values) for m in MODES
        }
        for a, b in (("specto", "dft"), ("specto", "lpc"), ("dft", "lpc")):
            with self.subTest(pair=f"{a} vs {b}"):
                self.assertNotEqual(
                    digests[a], digests[b], f"{a} and {b} produced identical output"
                )

    def test_frames_evenly_spaced(self) -> None:
        for mode in MODES:
            times = [f.t_samples for f in self.frames[mode]]
            steps = {b - a for a, b in zip(times, times[1:])}
            with self.subTest(mode=mode):
                self.assertEqual(steps, {100}, f"{mode}: irregular hop {steps}")


class ContainerFormatEquivalence(unittest.TestCase):
    """Both container formats must decode to the same samples (see wavio.c)."""

    def test_riff_and_native_agree(self) -> None:
        for mode in MODES:
            with self.subTest(mode=mode):
                self.assertEqual(
                    run_characterize(WAVE_RIFF, mode),
                    run_characterize(WAVE_NATIVE, mode),
                    f"{mode}: RIFF and native-container decode diverged",
                )


if __name__ == "__main__":
    unittest.main()
