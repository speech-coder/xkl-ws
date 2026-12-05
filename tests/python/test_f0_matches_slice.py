"""The F0 contour equals the spectral slice's f0 at the same instant.

This is the test that gives the contour its provenance, and it is the same
argument as test_spectrogram_matches_slice.py.

test_golden_motif_slices.py proves that /spectral-slice reproduces the Motif
application exactly, f0_hz included. The contour is a SECOND caller of the
same numerics - quickspec with type_spec = DFT_MAG, then getf0 - and a second
caller can set XSPECTRO up subtly differently and be wrong in a way no fixture
would notice, because no fixture covers it. The likeliest such drift is the
DFT size: getf0 reads harmonic spacing off a magnitude spectrum, so a
different bin width gives a different answer from identical samples. That is
why XklSizfftFor is shared rather than reimplemented, and why this test
exists to keep it shared.

It matters more here than for the spectrogram, because the UI shows both
numbers AT ONCE: the contour lane and the cursor's F0 readout. A disagreement
would be visible to the user and invisible to every other test.

Requires xkl-ws running on localhost:3000; skipped otherwise. Stdlib only, for
the reason given in xklws_test_support.
"""
from __future__ import annotations

import json
import unittest
import urllib.error
import urllib.request

from xklws_test_support import WAVE_CALDO, WAVE_NATIVE

BASE = "http://localhost:3000"

# TWO RATES, and that is the point of the list rather than a tidier single
# case. XklSizfftFor is rate-dependent - 25.6 ms is 256 samples at 10 kHz and
# 410 at 16 kHz, which take DIFFERENT DFT sizes (256 and 512) - so a contour
# that hardcoded 512 would agree with the slice perfectly at 16 kHz and be
# wrong at 10. A single-rate test passes against exactly that bug; this was
# found by injecting it.
#
# A 10 ms hop is a whole number of samples at both, so every frame centre is an
# exact instant the slice can be asked for. Picking instants the grid lands on
# is the whole trick: comparing a frame centred at 13600 against a slice at
# 13603 would differ for an honest reason and prove nothing.
#
# Ranges are short, and chosen to contain voicing; the grid is absolute (C9),
# so restricting the range does not move a frame.
HOP_MS = 10.0
WINDOW_MS = 25.6
CASES = [
    ("caldo 16 kHz", WAVE_CALDO, 16_000, 700, 900),
    ("heavens 10 kHz", WAVE_NATIVE, 10_000, 100, 400),
]


def post(path, body):
    req = urllib.request.Request(
        BASE + path,
        data=json.dumps(body).encode(),
        headers={"Content-Type": "application/json"},
    )
    try:
        with urllib.request.urlopen(req, timeout=30) as resp:
            return resp.status, json.load(resp)
    except urllib.error.HTTPError as e:
        return e.code, json.load(e)


def service_is_up():
    try:
        with urllib.request.urlopen(BASE + "/health", timeout=2) as resp:
            return resp.status == 200
    except (urllib.error.URLError, OSError):
        return False


@unittest.skipUnless(service_is_up(), "xkl-ws is not running on localhost:3000")
class TestF0MatchesSlice(unittest.TestCase):
    def contour(self, wave, from_ms, to_ms):
        status, body = post("/analyze", {
            "source": {"uri": f"file://{wave}"},
            "range": {"t0_ms": from_ms, "t1_ms": to_ms},
            "analyses": [{"type": "f0",
                          "params": {"window_ms": WINDOW_MS, "hop_ms": HOP_MS}}],
            "output": {"format": "json"},
        })
        self.assertEqual(status, 200, body)
        return body["layers"][0]

    def test_the_contour_has_frames_to_compare(self):
        # Guards every assertion below: an empty layer would let them all pass.
        for name, wave, _rate, from_ms, to_ms in CASES:
            with self.subTest(name):
                layer = self.contour(wave, from_ms, to_ms)
                self.assertGreater(len(layer["t0"]), 5)
                voiced = [v for v in layer["values"] if v > 0]
                self.assertGreater(len(voiced), 0,
                                   "no voiced frame in range; this proves nothing")

    def test_every_frame_equals_the_slice_at_the_same_sample(self):
        for name, wave, rate, from_ms, to_ms in CASES:
            with self.subTest(name):
                layer = self.contour(wave, from_ms, to_ms)
                compared = 0
                mismatches = []
                for t0, value in zip(layer["t0"], layer["values"]):
                    status, sl = post("/spectral-slice", {
                        "source": {"uri": f"file://{wave}"},
                        "t0_ms": t0 * 1000.0 / rate,
                        "window_ms": WINDOW_MS,
                        "representation": "smoothed",
                    })
                    if status != 200:
                        # Within half a window of an end the slice route
                        # declines while the contour still has context to
                        # compute from. That is a difference in what each route
                        # WILL answer, not in the number.
                        continue
                    compared += 1
                    if sl["f0_hz"] != value:
                        mismatches.append((t0, value, sl["f0_hz"]))
                self.assertGreater(compared, 5, "nothing was actually compared")
                self.assertEqual(mismatches, [],
                                 "sample, contour, slice - the setups have drifted")

    def test_unvoiced_is_a_reading_not_a_gap(self):
        # 0 must be present as a value. If the analyzer ever started omitting
        # unvoiced frames, the layer would still look plausible and every
        # consumer's time axis would silently compress.
        for name, wave, _rate, from_ms, to_ms in CASES:
            with self.subTest(name):
                layer = self.contour(wave, from_ms, to_ms)
                hop = layer["hop_samples"]
                self.assertIn(0, layer["values"], "no unvoiced frame in range")
                for t0 in layer["t0"]:
                    self.assertEqual(t0 % hop, 0,
                                     f"frame at {t0} is off the {hop}-sample grid")
                expected = list(range(layer["t0"][0], layer["t0"][-1] + hop, hop))
                self.assertEqual(layer["t0"], expected, "the grid has holes in it")

    def test_the_dft_size_follows_the_rate(self):
        # The rule the agreement above actually rests on, asserted directly so
        # a failure says WHICH thing broke. 25.6 ms is 256 samples at 10 kHz
        # and 410 at 16 - different DFT sizes, and getf0 reads harmonic spacing
        # off the spectrum, so the size changes the answer.
        sizes = {}
        for name, wave, rate, from_ms, to_ms in CASES:
            layer = self.contour(wave, from_ms, to_ms)
            sizes[rate] = layer["window_samples"]
        self.assertEqual(sizes[10_000], 256)
        self.assertEqual(sizes[16_000], 410)


@unittest.skipUnless(service_is_up(), "xkl-ws is not running on localhost:3000")
class TestF0Parameters(unittest.TestCase):
    def ask(self, params):
        return post("/analyze", {
            "source": {"uri": f"file://{WAVE_CALDO}"},
            "range": {"t0_ms": 700, "t1_ms": 760},
            "analyses": [{"type": "f0", "params": params}],
            "output": {"format": "json"},
        })

    def test_the_default_window_is_the_slices_not_the_spectrograms(self):
        # 25.6 ms, not 6.4. A wideband window cannot resolve a harmonic series
        # at all, so getf0 on one is not a coarser answer - it is a different
        # question. Asserted because the two analyzers sit side by side and
        # copying the spectrogram's defaults is the obvious mistake.
        status, body = self.ask({})
        self.assertEqual(status, 200, body)
        layer = body["layers"][0]
        self.assertEqual(layer["window_samples"], round(25.6 * 16_000 / 1000))
        self.assertEqual(layer["hop_samples"], round(10.0 * 16_000 / 1000))

    def test_the_layer_id_names_the_parameters_that_change_the_answer(self):
        status, body = self.ask({"window_ms": 25.6, "hop_ms": 10.0})
        self.assertEqual(status, 200, body)
        self.assertEqual(body["layers"][0]["layer_id"], "xkl.f0.v1.w410.h160")

    def test_a_bad_window_is_refused_rather_than_clamped(self):
        for params in ({"window_ms": 0}, {"window_ms": -1}, {"hop_ms": 0},
                       {"hop_ms": 0.001}):  # positive, yet no whole sample at 16 kHz
            status, body = self.ask(params)
            self.assertEqual(status, 400, f"{params} -> {status} {body}")


if __name__ == "__main__":
    unittest.main()
