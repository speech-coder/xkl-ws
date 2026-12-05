"""A spectrogram column equals the spectral slice at the same instant.

This is the test that gives the spectrogram its provenance.

test_golden_motif_slices.py proves that /spectral-slice reproduces the Motif
application exactly. The spectrogram is a second caller of the same numerics -
quickspec with type_spec = SPECTROGRAM - and a second caller can set XSPECTRO
up subtly differently and be wrong in a way no fixture would notice, because
no fixture covers it.

So instead of transcribing new golden data, this asserts the two agree channel
for channel at the same sample, with the same window and the same DFT size.
If it holds, the spectrogram inherits the golden proof; if it ever fails, the
two setups have drifted and the spectrogram is no longer the analysis the
screenshots pin.

Requires xkl-ws running on localhost:3000; skipped otherwise. Stdlib only, for
the reason given in xklws_test_support.
"""
from __future__ import annotations

import json
import unittest
import urllib.error
import urllib.request

from xklws_test_support import WAVE_CALDO

BASE = "http://localhost:3000"
SOURCE = {"uri": f"file://{WAVE_CALDO}"}

# 16 kHz, so a 1 ms hop is 16 samples and sample 13552 = 16 * 847 is exactly a
# grid point. Picking an instant the grid actually lands on is the whole trick:
# comparing a frame centred at 13552 against a slice at 13555 would differ for
# an honest reason and prove nothing.
HOP_MS = 1.0
SAMPLE = 13552
T_MS = SAMPLE / 16.0

# 25.6 ms is the golden fixture's window, and NextPow2AtLeast(410) is 512 -
# so the slice picks 512 on its own and the spectrogram must be told to.
WINDOW_MS = 25.6
SIZFFT = 512


def post(path, body):
    """Returns (status, decoded body). A refusal is a result to assert on, not
    an exception: these tests care what the service says about a bad
    parameter, and urllib raising would hide the status and the message."""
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
class TestSpectrogramMatchesSlice(unittest.TestCase):
    def setUp(self):
        _, self.slice = post("/spectral-slice", {
            "source": SOURCE,
            "t0_ms": T_MS,
            "window_ms": WINDOW_MS,
            "representation": "smoothed",
        })
        _, gram = post("/analyze", {
            "source": SOURCE,
            # A few milliseconds either side, so the run is small. The grid is
            # absolute (1.9), so restricting the range does not move the frame.
            "range": {"t0_ms": T_MS - 7, "t1_ms": T_MS + 8},
            "analyses": [{
                "type": "spectrogram",
                "params": {"window_ms": WINDOW_MS, "hop_ms": HOP_MS,
                           "sizfft": SIZFFT},
            }],
            "output": {"format": "json"},
        })
        self.layer = gram["layers"][0]
        self.dim = len(self.layer["values"]) // self.layer["frames"]

    def column_at(self, sample):
        i = self.layer["t0"].index(sample)
        return self.layer["values"][i * self.dim:(i + 1) * self.dim]

    def test_the_column_and_the_slice_have_the_same_shape(self):
        self.assertEqual(self.dim, SIZFFT // 2)
        self.assertEqual(len(self.slice["spectrum"]), self.dim)

    def test_every_channel_is_identical(self):
        column = self.column_at(SAMPLE)
        # fltr[] is dB times ten; the slice divides by ten on the way out
        # (xkl_spectrum.h), the layer does not.
        expected = [round(v * 10) for v in self.slice["spectrum"]]
        self.assertEqual(column, expected)

    def test_the_frame_is_on_the_absolute_grid(self):
        # Not a formality: if the grid were anchored at the request's t0 rather
        # than at sample 0, this frame would not exist and the comparison above
        # would be against a neighbour that happens to be close.
        self.assertIn(SAMPLE, self.layer["t0"])
        hop = self.layer["hop_samples"]
        for t0 in self.layer["t0"]:
            self.assertEqual(t0 % hop, 0, f"frame at {t0} is off the {hop}-sample grid")


@unittest.skipUnless(service_is_up(), "xkl-ws is not running on localhost:3000")
class TestSpectrogramParameters(unittest.TestCase):
    def ask(self, params):
        return post("/analyze", {
            "source": SOURCE,
            "range": {"t0_ms": 100, "t1_ms": 120},
            "analyses": [{"type": "spectrogram", "params": params}],
            "output": {"format": "json"},
        })

    def test_defaults_are_the_original_applications(self):
        # set_defaults() in xspec_util.c: winms 6.4, msdelta 1.0, slice 128.
        status, body = self.ask({})
        self.assertEqual(status, 200, body)
        layer = body["layers"][0]
        self.assertEqual(layer["window_samples"], 102)   # 6.4 ms at 16 kHz
        self.assertEqual(layer["hop_samples"], 16)       # 1.0 ms
        self.assertEqual(len(layer["values"]) // layer["frames"], 64)  # 128/2

    def test_a_bad_dft_size_is_refused_not_rounded(self):
        # Rejecting rather than clamping, as every other analyzer does: a
        # silently substituted DFT size returns numbers that do not answer the
        # question asked, and nothing in the output records the substitution.
        for bad in (0, 100, 3, 8192):
            status, body = self.ask({"sizfft": bad})
            self.assertEqual(status, 400, f"sizfft={bad}: {status} {body}")

    def test_a_hop_that_rounds_to_no_samples_is_refused(self):
        # 0.001 ms is positive, so it passes the range check, but at 16 kHz it
        # is 0.016 of a sample and rounds to none. That is the caller's
        # mistake, so 400 - not the 500 of a failed run.
        status, body = self.ask({"hop_ms": 0.001})
        self.assertEqual(status, 400, f"{status} {body}")

    def test_a_dft_size_beyond_an_int_is_refused_and_the_service_survives(self):
        # A JSON integer that is not an int: asInt() throws on it, and an
        # exception off the work pool thread ends the process.
        for big in (2147483648, 4294967296, -2147483649):
            status, body = self.ask({"sizfft": big})
            self.assertEqual(status, 400, f"sizfft={big}: {status} {body}")
        status, _ = self.ask({})
        self.assertEqual(status, 200, "the service did not survive")

    def test_a_window_longer_than_the_dft_is_refused(self):
        status, body = self.ask({"window_ms": 40, "hop_ms": 1, "sizfft": 128})
        # A parameter the caller chose badly is a 400. Reporting it as a 500
        # would blame the service for the caller's request and would page
        # somebody at three in the morning for a typo.
        self.assertEqual(status, 400, f"{status} {body}")

    def test_a_hop_longer_than_the_window_is_allowed(self):
        """A sampled spectrogram, which is what decimation is.

        Energy forbids this because a hop past the window would skip signal.
        A spectrogram is a picture: sampling the same 6.4 ms spectrum less
        often is exactly what the original does when drawing a long file into
        a finite display. Forbidding it forced a client either to widen the
        window - changing the analysis to suit the pixel count - or to fetch
        far more frames than it can draw, and at 44.1 kHz, where a 6.4 ms
        window needs a 512-point DFT, it made a whole file unloadable.
        """
        status, body = self.ask({"window_ms": 6.4, "hop_ms": 40, "sizfft": 256})
        self.assertEqual(status, 200, f"{status} {body}")
        layer = body["layers"][0]
        self.assertGreater(layer["hop_samples"], layer["window_samples"])

    def test_the_layer_id_carries_the_salient_parameters(self):
        # 1.9: resolved SAMPLES, not the millisecond parameters - two different
        # windows must not share a cache key.
        a = self.ask({"window_ms": 6.4, "hop_ms": 1.0, "sizfft": 128})[1]["layers"][0]
        b = self.ask({"window_ms": 12.8, "hop_ms": 1.0, "sizfft": 256})[1]["layers"][0]
        self.assertEqual(a["layer_id"], "xkl.spectrogram.v1.w102.h16.n128")
        self.assertNotEqual(a["layer_id"], b["layer_id"])


if __name__ == "__main__":
    unittest.main()
