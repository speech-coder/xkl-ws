"""Property tests for the legacy formant tracker (getform()).

These complement tests/capture-baseline.sh rather than duplicating it. The
baseline is a checksum: it tells you *something* changed. These assert
physical and structural invariants, so a bad refactor says *what* broke.

Run:  python3 -m unittest discover -s tests/python -v
"""
from __future__ import annotations

import unittest

from xklws_test_support import (
    MAX_INDEX,
    WAVE_NATIVE,
    WAVE_RIFF,
    group_by_frame,
    nyquist_hz,
    parse_formants,
    run_characterize,
)


class FormantInvariants(unittest.TestCase):
    """Invariants that must hold for any waveform, before and after refactor."""

    @classmethod
    def setUpClass(cls) -> None:
        cls.text = run_characterize(WAVE_RIFF, "formants")
        cls.formants = parse_formants(cls.text)
        cls.frames = group_by_frame(cls.formants)

    def test_produces_output(self) -> None:
        self.assertGreater(len(self.formants), 0, "no formant rows produced")
        self.assertGreater(len(self.frames), 10, "suspiciously few analysis frames")

    def test_frequencies_within_nyquist(self) -> None:
        """A formant above Nyquist is unrepresentable, so it is a bug."""
        limit = nyquist_hz(WAVE_RIFF)
        for f in self.formants:
            with self.subTest(t=f.t_samples, index=f.index):
                self.assertGreater(f.freq_hz, 0)
                self.assertLess(
                    f.freq_hz,
                    limit,
                    f"F{f.index + 1}={f.freq_hz} Hz exceeds Nyquist {limit}",
                )

    def test_frequencies_ordered_within_frame(self) -> None:
        """Formants are numbered by ascending frequency, hidden ones included.

        The ordering is on the magnitude: lspformant.c inserts hidden formants
        into forfreq[] at the position their frequency belongs (the
        `hiddenf[nhf] < ff` test at line 133), negating only the stored value.
        """
        for t, rows in self.frames.items():
            freqs = [f.freq_hz for f in rows]
            with self.subTest(t=t):
                self.assertEqual(
                    freqs,
                    sorted(freqs),
                    f"frame {t}: formants out of frequency order: {freqs}",
                )
                self.assertEqual(
                    len(freqs), len(set(freqs)), f"frame {t}: duplicate formants"
                )

    def test_index_is_contiguous_from_zero(self) -> None:
        for t, rows in self.frames.items():
            with self.subTest(t=t):
                self.assertEqual([f.index for f in rows], list(range(len(rows))))

    def test_declared_count_matches_rows(self) -> None:
        """nforfreq must equal the number of rows emitted for that frame."""
        for t, rows in self.frames.items():
            with self.subTest(t=t):
                declared = {f.n_formants for f in rows}
                self.assertEqual(len(declared), 1, f"frame {t}: nforfreq inconsistent")
                self.assertEqual(declared.pop(), len(rows))

    def test_count_within_array_bounds(self) -> None:
        """forfreq[]/foramp[] are 8 elements; overrunning them corrupts memory."""
        for t, rows in self.frames.items():
            with self.subTest(t=t):
                self.assertGreaterEqual(len(rows), 1)
                self.assertLessEqual(len(rows), MAX_INDEX)

    def test_amplitudes_non_negative(self) -> None:
        for f in self.formants:
            with self.subTest(t=f.t_samples, index=f.index):
                self.assertGreaterEqual(f.amp, 0)

    def test_frames_evenly_spaced_and_increasing(self) -> None:
        times = sorted(self.frames)
        steps = {b - a for a, b in zip(times, times[1:])}
        self.assertEqual(
            steps, {100}, f"expected a uniform 100-sample hop, saw steps {steps}"
        )

    def test_hidden_formants_are_a_minority(self) -> None:
        """Sanity check on the sign convention.

        Hidden formants are inferred rather than observed, so they should be
        rare. If most rows were negative it would mean the sign no longer
        means what lspformant.c:137 says it means.
        """
        hidden = [f for f in self.formants if f.is_hidden]
        ratio = len(hidden) / len(self.formants)
        self.assertLess(
            ratio, 0.25, f"{ratio:.1%} of formants flagged hidden - sign convention?"
        )


class ContainerFormatEquivalence(unittest.TestCase):
    """The same utterance in two container formats must analyse identically.

    heavens.wav is the native Klatt-lineage container and heavens_standard.wav
    is RIFF. getWavWaveform() dispatches on the header (legacy/common/wavio.c),
    and both paths must yield the same samples - which makes this a test of the
    decoder, using the analysis output as a very sensitive comparator.
    """

    def test_riff_and_native_agree(self) -> None:
        riff = run_characterize(WAVE_RIFF, "formants")
        native = run_characterize(WAVE_NATIVE, "formants")
        self.assertEqual(
            riff,
            native,
            "RIFF and native-container decode of the same utterance diverged",
        )


if __name__ == "__main__":
    unittest.main()
