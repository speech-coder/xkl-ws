"""The LPC order is a real parameter of the slice, not a decoration.

params[NC] is the predictor order handed to pcode(), so it sets how many
resonances the envelope can have - roughly one per pair of coefficients.
Lowering it is how an analyst asks the model to commit to fewer formants,
which is the whole reason the original application exposes it:

    xkl.c:224  {INT, "n", 2, 20, 14, "# of coefficients in analysis for LPC"}

The bounds and the default here are that line, not a guess.

The failure this guards against is the quiet one: a parameter that is parsed,
echoed in the manifest, and then never reaches the analysis. Every response
would look correct and every envelope would be identical. So the assertions
are about the SPECTRUM changing, not about the number coming back.

Requires xkl-ws running on localhost:3000; skipped otherwise. Stdlib only.
"""
from __future__ import annotations

import json
import unittest
import urllib.error
import urllib.request

from xklws_test_support import WAVE_NATIVE

BASE = "http://localhost:3000"
SOURCE = {"uri": f"file://{WAVE_NATIVE}"}

# A voiced instant: heavens.wav at 10 kHz has pitch here, so there are
# formants for the order to resolve or miss. On silence every order would
# return much the same thing and the test would prove nothing.
T_MS = 170.0

MIN, DEFAULT, MAX = 2, 14, 20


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


def slice_at(representation, **extra):
    body = {"source": SOURCE, "t0_ms": T_MS, "window_ms": 25.6,
            "representation": representation}
    body.update(extra)
    return post("/spectral-slice", body)


@unittest.skipUnless(service_is_up(), "xkl-ws is not running on localhost:3000")
class TestLpcOrder(unittest.TestCase):
    def test_the_order_changes_the_envelope(self):
        # The assertion that matters. A parameter parsed and echoed but never
        # applied would pass every other test in this file.
        seen = {}
        for n in (4, 6, 10, 14, 20):
            status, body = slice_at("lpc", lpc_coefficients=n)
            self.assertEqual(status, 200, body)
            seen[n] = tuple(body["spectrum"])
        self.assertEqual(len(set(seen.values())), len(seen),
                         "two orders produced identical spectra")

    def test_more_coefficients_resolve_more_resonances(self):
        # Not a formality: it is the direction of the effect, and an order
        # applied backwards would still make every spectrum differ.
        _, low = slice_at("lpc", lpc_coefficients=4)
        _, high = slice_at("lpc", lpc_coefficients=DEFAULT)
        self.assertLess(len(low["peaks"]), len(high["peaks"]))

    def test_the_default_is_the_originals(self):
        _, sent = slice_at("lpc", lpc_coefficients=DEFAULT)
        _, omitted = slice_at("lpc")
        self.assertEqual(omitted["_manifest"]["lpc_coefficients"], DEFAULT)
        self.assertEqual(omitted["spectrum"], sent["spectrum"])

    def test_it_touches_no_other_representation(self):
        # It is the LPC path's parameter. If it leaked into the shared XSPECTRO
        # setup it would silently change the representation the golden fixtures
        # pin, and those run with the default so they would never notice.
        for rep in ("smoothed", "dft", "critband"):
            with self.subTest(rep):
                _, a = slice_at(rep, lpc_coefficients=MIN)
                _, b = slice_at(rep, lpc_coefficients=MAX)
                self.assertEqual(a["spectrum"], b["spectrum"],
                                 f"{rep} changed with the LPC order")

    def test_out_of_range_is_refused_rather_than_clamped(self):
        for n in (MIN - 1, MAX + 1, 0, -3):
            with self.subTest(n=n):
                status, _ = slice_at("lpc", lpc_coefficients=n)
                self.assertEqual(status, 400, f"{n} was accepted")

    def test_a_non_integer_is_refused(self):
        for value in ("six", 6.5, None, [6]):
            with self.subTest(value=value):
                status, _ = slice_at("lpc", lpc_coefficients=value)
                self.assertEqual(status, 400, f"{value!r} was accepted")

    def test_a_number_beyond_an_int_is_refused_and_the_service_survives(self):
        # isIntegral() accepts these, asInt() throws on them, and an exception
        # off the work pool thread ends the process.
        for n in (2147483648, 4294967296, -2147483649):
            with self.subTest(n=n):
                status, _ = slice_at("lpc", lpc_coefficients=n)
                self.assertEqual(status, 400, f"{n} was accepted")
        status, _ = slice_at("lpc", lpc_coefficients=DEFAULT)
        self.assertEqual(status, 200, "the service did not survive")

    def test_both_bounds_are_usable(self):
        for n in (MIN, MAX):
            with self.subTest(n=n):
                status, body = slice_at("lpc", lpc_coefficients=n)
                self.assertEqual(status, 200, body)
                self.assertEqual(body["_manifest"]["lpc_coefficients"], n)


if __name__ == "__main__":
    unittest.main()
