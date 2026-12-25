"""The analyzer registry: lookup by type, parameter validation, capabilities.

GET /capabilities is what lets a client build parameter forms instead of
hardcoding them, and what lets both a client and the concierge compute an
expected layer id without calling the service (section 4.7). So the schema it
serves has to be real, not decorative - these assertions check the fields a
form generator would actually need.

Parameter validation is the other half. An analyzer that silently clamps an
out-of-range request produces numbers that do not match what was asked for,
with nothing in the output recording the substitution.
"""

import json
import subprocess
import unittest

from xklws_test_support import REPO, WAVE_NATIVE

PROBE = REPO / "build" / "analyze_probe"
WAVEFORM = WAVE_NATIVE                   # 10 kHz, klatt-native


def capabilities():
    proc = subprocess.run([str(PROBE), "--capabilities"],
                          capture_output=True, text=True, check=True)
    return json.loads(proc.stdout)


def analyze(window_ms, hop_ms, outdir):
    return subprocess.run(
        [str(PROBE), str(WAVEFORM), str(outdir), str(window_ms), str(hop_ms)],
        capture_output=True, text=True)


@unittest.skipUnless(PROBE.exists(), "analyze_probe not built")
class TestRegistry(unittest.TestCase):
    def test_capabilities_describes_each_analyzer(self):
        caps = capabilities()
        self.assertIn("analyzers", caps)
        by_type = {a["type"]: a for a in caps["analyzers"]}
        self.assertIn("energy", by_type)

        energy = by_type["energy"]
        self.assertEqual(energy["deps"], ["wave.pcm"])
        self.assertEqual(energy["salient_params"], ["window_ms", "hop_ms"])

        schema = energy["param_schema"]
        self.assertEqual(schema["type"], "object")
        self.assertFalse(schema["additionalProperties"],
                         "an open schema cannot validate anything")
        for name in ("window_ms", "hop_ms"):
            with self.subTest(param=name):
                prop = schema["properties"][name]
                # A form generator needs all three.
                self.assertEqual(prop["type"], "number")
                self.assertIn("default", prop)
                self.assertTrue(prop["description"].strip())

    def test_salient_params_are_all_in_the_schema(self):
        # A salient parameter enters the layer id, so one that is not in the
        # schema cannot be supplied - the id would be uncomputable.
        for a in capabilities()["analyzers"]:
            with self.subTest(analyzer=a["type"]):
                declared = set(a["param_schema"]["properties"])
                self.assertTrue(set(a["salient_params"]) <= declared,
                                "salient params missing from the schema: %s"
                                % (set(a["salient_params"]) - declared))

    @unittest.skipUnless(WAVEFORM.exists(), "reference waveform not available")
    def test_invalid_parameters_are_rejected_not_clamped(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            proc = analyze(10.0, 25.0, tmp)     # hop > window
            self.assertNotEqual(proc.returncode, 0,
                                "an impossible request must fail, not clamp")
            self.assertIn("hop_ms", proc.stderr)

    @unittest.skipUnless(WAVEFORM.exists(), "reference waveform not available")
    def test_valid_parameters_run_and_report_context(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            proc = analyze(25.0, 10.0, tmp)
            self.assertEqual(proc.returncode, 0, proc.stderr)
            out = dict(line.split(",") for line in proc.stdout.splitlines()[1:])
            # 1.9: the id is type plus salient params as <short><value>, and
            # the values are RESOLVED SAMPLES - 25 ms and 10 ms at 10 kHz.
            # A constant id would give two different analyses one cache key.
            self.assertEqual(out["layer"], "energy.rms.v1.w250.h100")

            # Half a 250-sample window, plus one. Analyzers declare this so the
            # planner can widen a range and keep edge frames on real signal
            # (C9). The +1 covers odd windows, where a frame centred at c
            # reads [c-win/2, c+win/2+1).
            self.assertEqual(int(out["context_samples"]), 126)


if __name__ == "__main__":
    unittest.main()
