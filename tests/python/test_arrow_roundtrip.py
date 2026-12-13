"""M2's exit criterion: decode -> analyse -> Arrow -> read back, on one file
of each container format.

What this proves that the pieces cannot prove separately:

  - the decoder handles both dispatch branches (RIFF and Klatt-native) and the
    analysis chain works on the output of each;
  - the emitted stream is readable by pyarrow with no project-specific code,
    which is the point of the format (xkl-arrow-schema.md, preamble);
  - the schema metadata carries every V2.1 field, and the digests are real -
    xkl.source.sha256 is checked against hashlib here, so a broken digest
    fails rather than being carried along as a plausible-looking hex string;
  - frames sit on the ABSOLUTE grid (C9): t0[k] == k * hop_samples, measured
    from sample 0 of the source and not from wherever the request began.
    That last one is what M3's range-equivalence test will depend on.
"""

import hashlib
import subprocess
import tempfile
import unittest
from pathlib import Path

from xklws_test_support import REPO, WAVE_DIR

PROBE = REPO / "build" / "analyze_probe"
KLATT_DIR = REPO / "tests" / "fixtures" / "klatt"   # a native-format .wav from xkl (see legacy/xkl/PROVENANCE.md)

try:
    import pyarrow as pa
except ImportError:  # pragma: no cover
    pa = None

# One file per container format, with what the decoder should find.
CASES = [
    (WAVE_DIR / "xkl-caldo-ghiaccio.wav", "riff", 16000, 91000),
    (KLATT_DIR / "prosyn.wav", "klatt-native", 10000, 5000),
]

WINDOW_MS = 25.0
HOP_MS = 10.0


@unittest.skipUnless(PROBE.exists(), "analyze_probe not built")
@unittest.skipUnless(pa is not None, "pyarrow not installed")
class TestArrowRoundTrip(unittest.TestCase):
    def test_each_container_round_trips(self):
        for path, container, rate, frames in CASES:
            if not path.exists():
                continue
            with self.subTest(container=container, file=path.name):
                self._round_trip(path, container, rate, frames)

    def _round_trip(self, path, container, rate, frames):
        with tempfile.TemporaryDirectory() as tmp:
            proc = subprocess.run(
                [str(PROBE), str(path), tmp, str(WINDOW_MS), str(HOP_MS)],
                capture_output=True, text=True, check=True,
            )
            # The layer id encodes the resolved window and hop (1.9), so it
            # differs per sample rate. Read it rather than hardcoding it.
            meta = dict(l.split(",", 1) for l in proc.stdout.splitlines()[1:]
                        if "," in l)
            layer_id = meta["layer"]
            layer = Path(tmp) / (layer_id + ".arrow")
            self.assertTrue(layer.exists(), "no layer written")

            with pa.ipc.open_stream(str(layer)) as reader:
                table = reader.read_all()
            md = {k.decode(): v.decode()
                  for k, v in table.schema.metadata.items()}

            self.assertEqual(md["xkl.format.version"], "2")
            self.assertEqual(md["xkl.source.container"], container)
            self.assertEqual(int(md["xkl.pcm.sample_rate"]), rate)
            self.assertEqual(int(md["xkl.pcm.duration_samples"]), frames)
            self.assertEqual(md["xkl.layer.id"], layer_id)
            self.assertTrue(layer_id.startswith("energy.rms.v1."),
                            "unexpected layer id: " + layer_id)

            # The digest must be the real thing, not a well-formed placeholder.
            self.assertEqual(
                md["xkl.source.sha256"],
                hashlib.sha256(path.read_bytes()).hexdigest(),
                "xkl.source.sha256 does not match the file",
            )
            self.assertRegex(md["xkl.pcm.sha256"], r"^[0-9a-f]{64}$")
            self.assertNotEqual(
                md["xkl.pcm.sha256"], md["xkl.source.sha256"],
                "PCM digest must cover the samples, not the container",
            )

            hop = int(md["xkl.layer.hop_samples"])
            self.assertEqual(hop, round(HOP_MS * rate / 1000.0))
            self.assertEqual(int(md["xkl.layer.window_samples"]),
                             round(WINDOW_MS * rate / 1000.0))

            self.assertEqual(table.schema.names, ["t0", "value"])
            self.assertEqual(table.num_rows, frames // hop + (1 if frames % hop else 0))

            # The absolute grid, checked at every row rather than at the ends.
            t0 = table["t0"].to_pylist()
            self.assertEqual(t0, [k * hop for k in range(len(t0))])

            values = table["value"].to_pylist()
            self.assertTrue(all(-100 <= v <= 0 for v in values),
                            "dBFS energy outside a plausible range")
            self.assertGreater(max(values), -100,
                               "every frame silent: analysis produced nothing")


if __name__ == "__main__":
    unittest.main()
