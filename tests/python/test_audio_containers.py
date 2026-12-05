"""The container is a wrapper; the signal inside it is the same (C17).

heavens.wav and heavens_standard.wav are the SAME recording, held in the
Klatt-native container and in RIFF. If POST /audio decodes both correctly it
must return the same samples for both, and the service says so itself: the
X-Xkl-Pcm-Sha256 header is a digest of the PCM it served.

This is a better check than reading wavio.c and agreeing with it, because it
compares against a file the ORIGINAL toolchain wrote. A wrong header size, a
wrong endianness or an off-by-one sample count each break it immediately.

It also pins the part of "only the header differs" that is easy to get wrong:
the native file carries four samples MORE than its header declares, and the
declared count is what the analysis honours - so serving "everything after the
header" would hand a client a longer signal than the one that was measured.

Requires xkl-ws on localhost:3000; skipped otherwise. Stdlib only.
"""
from __future__ import annotations

import json
import struct
import unittest
import urllib.error
import urllib.request

from xklws_test_support import WAVE_DIR

BASE = "http://localhost:3000"
NATIVE = WAVE_DIR / "heavens.wav"
RIFF = WAVE_DIR / "heavens_standard.wav"

EXPECTED_RATE = 10_000
EXPECTED_SAMPLES = 22_500   # 2.25 s, the Motif title bar's "Total Dur: 2.2 s"


def get_audio(path):
    req = urllib.request.Request(
        BASE + "/audio",
        data=json.dumps({"source": {"uri": f"file://{path}"}}).encode(),
        headers={"Content-Type": "application/json"},
    )
    with urllib.request.urlopen(req, timeout=30) as resp:
        # resp.headers, not dict(resp.headers): HTTP header names are
        # case-insensitive and the service sends them lowercase, so a plain
        # dict would miss every lookup written in the canonical spelling.
        return resp.headers, resp.read()


def service_is_up():
    try:
        with urllib.request.urlopen(BASE + "/health", timeout=2) as resp:
            return resp.status == 200
    except (urllib.error.URLError, OSError):
        return False


def riff_data(b):
    """Sample rate and data chunk, walking the chunk list rather than assuming
    a 44-byte header."""
    assert b[:4] == b"RIFF" and b[8:12] == b"WAVE", "not a RIFF/WAVE file"
    i, rate = 12, None
    while i + 8 <= len(b):
        cid = b[i:i + 4]
        size = struct.unpack_from("<I", b, i + 4)[0]
        if cid == b"fmt ":
            rate = struct.unpack_from("<I", b, i + 12)[0]
        elif cid == b"data":
            return rate, b[i + 8:i + 8 + size]
        i += 8 + size + (size & 1)
    raise AssertionError("no data chunk")


@unittest.skipUnless(service_is_up(), "xkl-ws is not running on localhost:3000")
class TestContainersHoldTheSameSignal(unittest.TestCase):
    def setUp(self):
        self.native_h, self.native_b = get_audio(NATIVE)
        self.riff_h, self.riff_b = get_audio(RIFF)

    def test_the_two_containers_are_recognised_as_different(self):
        # Guards the test itself: if both were probed as RIFF, the comparison
        # below would pass while proving nothing about the native reader.
        self.assertEqual(self.native_h["X-Xkl-Container"], "klatt-native")
        self.assertEqual(self.riff_h["X-Xkl-Container"], "riff")

    def test_both_yield_the_same_samples(self):
        self.assertEqual(
            self.native_h["X-Xkl-Pcm-Sha256"],
            self.riff_h["X-Xkl-Pcm-Sha256"],
            "the same recording decoded to different samples",
        )
        self.assertEqual(riff_data(self.native_b)[1], riff_data(self.riff_b)[1])

    def test_both_are_served_as_playable_riff(self):
        for name, body in (("native", self.native_b), ("riff", self.riff_b)):
            rate, pcm = riff_data(body)
            self.assertEqual(rate, EXPECTED_RATE, name)
            self.assertEqual(len(pcm) // 2, EXPECTED_SAMPLES, name)

    def test_the_declared_count_wins_over_the_file_length(self):
        # heavens.wav holds 22504 samples after its 496-byte header but
        # declares 22500. Serving "everything after the header" would give a
        # client four samples the analysis never saw.
        on_disk = (NATIVE.stat().st_size - 496) // 2
        self.assertEqual(on_disk, EXPECTED_SAMPLES + 4,
                         "fixture changed; the trailing-sample case is no longer covered")
        self.assertEqual(len(riff_data(self.native_b)[1]) // 2, EXPECTED_SAMPLES)

    def test_the_manifest_agrees_with_what_was_served(self):
        # The waveform a client draws and the numbers under it must be the
        # same signal; this is that claim, stated as an assertion.
        req = urllib.request.Request(
            BASE + "/analyze",
            data=json.dumps({
                "source": {"uri": f"file://{NATIVE}"},
                "analyses": [{"type": "energy"}],
                "output": {"format": "json"},
            }).encode(),
            headers={"Content-Type": "application/json"},
        )
        with urllib.request.urlopen(req, timeout=30) as resp:
            manifest = json.load(resp)["_manifest"]
        rate, pcm = riff_data(self.native_b)
        self.assertEqual(rate, manifest["pcm_sample_rate"])
        self.assertEqual(len(pcm) // 2, manifest["pcm_duration_samples"])
        self.assertEqual(self.native_h["X-Xkl-Pcm-Sha256"], manifest["pcm_sha256"])


if __name__ == "__main__":
    unittest.main()
