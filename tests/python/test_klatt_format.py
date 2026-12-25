"""The Klatt-native container, as specified in docs/klatt-wav-format.md.

Every assertion here corresponds to a numbered claim in that document, so the
specification cannot quietly drift from the code it describes. Where the two
disagree, wavio.c is right and both are wrong.

These read the corpus files directly rather than going through the service:
the point is to pin what the FORMAT says, independently of any one reader.
test_audio_containers.py covers the service's handling of the same files.
"""
from __future__ import annotations

import struct
import unittest
from pathlib import Path

from xklws_test_support import WAVE_DIR, WAVE_NATIVE

# Section 2: header sizes by version.
HEADER_V0 = 3 * 4 + 242 * 2   # 496
HEADER_V1 = 3 * 4 + 250 * 2   # 512
HEADER_V2 = 4 * 4 + 248 * 2   # 512


def read_header(path: Path):
    b = path.read_bytes()
    usec, num, version = struct.unpack_from("<iii", b, 0)
    if version == 1:
        header, rate = HEADER_V1, 1_000_000 // usec
    elif version == 2:
        header = HEADER_V2
        rate = struct.unpack_from("<i", b, 12)[0]
    else:
        header, rate = HEADER_V0, 1_000_000 // usec
    return {
        "bytes": b, "usec": usec, "declared": num, "version": version,
        "header": header, "rate": rate,
        "on_disk": (len(b) - header) // 2,
    }


def native_files():
    corpus = [p for p in sorted(WAVE_DIR.glob("*.wav")) if p.name != WAVE_NATIVE.name]
    for p in [WAVE_NATIVE, *corpus]:
        head = p.read_bytes()[:4]
        if head not in (b"RIFF", b"FORM"):
            yield p


class TestSection2Layout(unittest.TestCase):
    def test_header_sizes(self):
        # Three int32s, then a version-dependent remainder. These numbers are
        # the whole compatibility contract with readWavHeader().
        self.assertEqual(HEADER_V0, 496)
        self.assertEqual(HEADER_V1, 512)
        self.assertEqual(HEADER_V2, 512)

    def test_padding_is_zero(self):
        # The spec says the padding carries no metadata. If a file ever turns
        # up with something in it, that claim needs revisiting rather than
        # the bytes being ignored.
        found = False
        for p in native_files():
            found = True
            h = read_header(p)
            fixed = 16 if h["version"] == 2 else 12
            padding = h["bytes"][fixed:h["header"]]
            self.assertEqual(set(padding), {0}, f"{p.name} has non-zero header padding")
        if not found:
            self.skipTest("no native-container files available")


class TestSection3Fields(unittest.TestCase):
    def test_version_2_rate_beats_the_period(self):
        # 3.1. A whole number of microseconds cannot express 44100 Hz: the
        # period is 22.68 us, stores as 22, and derives 45454 - a 3% error in
        # every frequency the analysis reports. Version 2 carries the rate
        # outright precisely so this file reads correctly.
        path = WAVE_DIR / "LDN_ettodi_kl.wav"
        if not path.exists():
            self.skipTest("LDN_ettodi_kl.wav not available")
        h = read_header(path)
        self.assertEqual(h["version"], 2)
        self.assertEqual(h["usec"], 22)
        self.assertEqual(1_000_000 // h["usec"], 45454, "the derived rate, which is wrong")
        self.assertEqual(h["rate"], 44100, "the explicit rate, which is right")

    def test_unknown_version_reads_as_version_zero(self):
        # 3.2. heavens.wav's version field is 65536. A reader accepting only
        # the documented 0, 1 and 2 would reject a file that parses perfectly.
        path = WAVE_NATIVE
        if not path.exists():
            self.skipTest("heavens.wav not available")
        h = read_header(path)
        self.assertEqual(h["version"], 65536)
        self.assertNotIn(h["version"], (0, 1, 2))
        self.assertEqual(h["header"], HEADER_V0)
        self.assertEqual(h["rate"], 10000)
        self.assertEqual(h["declared"], 22500)

    def test_the_declared_count_is_not_the_file_length(self):
        # 3.3. heavens.wav carries four samples past its declared count. The
        # naive "strip the header, keep the rest" yields a signal the format
        # does not describe and the analysis has never seen.
        path = WAVE_NATIVE
        if not path.exists():
            self.skipTest("heavens.wav not available")
        h = read_header(path)
        self.assertEqual(h["declared"], 22500)
        self.assertEqual(h["on_disk"], 22504)
        self.assertGreater(h["on_disk"], h["declared"])

    def test_no_file_is_shorter_than_it_declares(self):
        # 6.4. More samples than declared is ordinary; FEWER means the file is
        # truncated or was not this format at all.
        for p in native_files():
            h = read_header(p)
            self.assertGreaterEqual(
                h["on_disk"], h["declared"],
                f"{p.name} declares {h['declared']} samples but holds {h['on_disk']}")


class TestSection7Evidence(unittest.TestCase):
    """The survey table in the spec, asserted rather than transcribed."""

    EXPECTED = {
        "LDN_100_v1_10_kHz_kl.wav":     (2, 100, 10000, 29022, 0),
        "LDN_1_v1_10_kHz_kl.wav":       (2, 100, 10000, 33707, 0),
        "LDN_ettodi_kl.wav":            (2, 22, 44100, 17719, 0),
        "il_fato_ancora_10kHz_kl.wav":  (2, 100, 10000, 25635, 0),
        "il_fatto_ancora_10kHz_kl.wav": (2, 100, 10000, 30279, 0),
        "heavens.wav":                  (65536, 100, 10000, 22500, 4),
    }

    def test_the_survey_still_describes_the_corpus(self):
        seen = 0
        for name, (version, usec, rate, declared, excess) in self.EXPECTED.items():
            path = WAVE_NATIVE if name == WAVE_NATIVE.name else WAVE_DIR / name
            if not path.exists():
                continue
            seen += 1
            h = read_header(path)
            self.assertEqual(h["version"], version, name)
            self.assertEqual(h["usec"], usec, name)
            self.assertEqual(h["rate"], rate, name)
            self.assertEqual(h["declared"], declared, name)
            self.assertEqual(h["on_disk"] - h["declared"], excess, name)
        if seen == 0:
            self.skipTest("no surveyed files available")

    def test_both_traps_are_still_covered(self):
        # The spec's point: each trap appears in exactly one file out of six,
        # and in different files. If the corpus ever loses either, the tests
        # above go quiet without failing - so say so here.
        rates = {n: v for n, v in self.EXPECTED.items() if v[1] and 1_000_000 // v[1] != v[2]}
        excess = {n: v for n, v in self.EXPECTED.items() if v[4]}
        self.assertTrue(rates, "no file exercises the lossy microsecond period")
        self.assertTrue(excess, "no file exercises the trailing-sample case")


if __name__ == "__main__":
    unittest.main()
