"""src/io/audio_decode across every container format in the corpus.

Extension-based format detection is wrong for this corpus: of the waveforms
surveyed only four are RIFF, and everything else uses the native Klatt-lineage
container with a .wav extension. This asserts the decoder handles both, which
is half of M2's exit criterion (docs/xkl-ws-implementation.md section 8).

No AIFF file exists in the corpus, so that branch of wavio.c's dispatch is
reachable but untested. Recorded rather than silently skipped.
"""

import subprocess
import unittest

from xklws_test_support import REPO, WAVE_DIR

PROBE = REPO / "build" / "decode_probe"
KLATT_DIR = REPO / "tests" / "fixtures" / "klatt"   # a native-format .wav from xkl (see legacy/xkl/PROVENANCE.md)

# path -> (container, rate_hz, frames)
EXPECTED = {
    WAVE_DIR / "xkl-caldo-ghiaccio.wav": ("riff", 16000, 91000),
    WAVE_DIR / "heavens_standard.wav": ("riff", 10000, 22500),
    WAVE_DIR / "heavens.wav": ("klatt-native", 10000, 22500),
    KLATT_DIR / "prosyn.wav": ("klatt-native", 10000, 5000),
}


def probe(paths):
    proc = subprocess.run(
        [str(PROBE)] + [str(p) for p in paths],
        capture_output=True, text=True,
    )
    rows = {}
    for line in proc.stdout.splitlines()[1:]:
        f = line.split(",")
        rows[f[0]] = {
            "ok": f[1] == "true", "container": f[2],
            "rate_hz": int(f[3]), "frames": int(f[4]),
            "first": int(f[5]), "last": int(f[6]), "error": f[7],
        }
    return proc.returncode, rows


@unittest.skipUnless(PROBE.exists(), "decode_probe not built")
class TestAudioDecode(unittest.TestCase):
    def setUp(self):
        self.present = [p for p in EXPECTED if p.exists()]
        if not self.present:
            self.skipTest("no reference waveforms available")

    def test_both_containers_decode(self):
        rc, rows = probe(self.present)
        self.assertEqual(rc, 0, "decode_probe reported a failure")

        seen = set()
        for path in self.present:
            container, rate, frames = EXPECTED[path]
            with self.subTest(path=path.name, container=container):
                got = rows[str(path)]
                self.assertTrue(got["ok"], got["error"])
                self.assertEqual(got["container"], container)
                self.assertEqual(got["rate_hz"], rate)
                self.assertEqual(got["frames"], frames)
                seen.add(container)

        # The point of the test is coverage of both dispatch branches, so fail
        # loudly if the corpus ever stops providing one of them.
        self.assertIn("riff", seen, "no RIFF file exercised")
        self.assertIn("klatt-native", seen, "no native-container file exercised")

    def test_missing_file_is_an_error_not_a_crash(self):
        rc, rows = probe([WAVE_DIR / "does-not-exist.wav"])
        self.assertEqual(rc, 1)
        row = rows[str(WAVE_DIR / "does-not-exist.wav")]
        self.assertFalse(row["ok"])
        self.assertTrue(row["error"], "a failure must carry a message")


if __name__ == "__main__":
    unittest.main()
