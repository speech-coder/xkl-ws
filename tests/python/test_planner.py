"""The planner: dependency expansion, ordering, and content-addressed keys.

Section 4.6. The keys are what make the cache correct across replicas and what
make resume_from a set difference, so their properties are the contract:

  stable      the same request always produces the same key, on any replica
  canonical   params in a different JSON key order produce the SAME key -
              4.6 requires this explicitly, and it is the property most likely
              to break silently when the key derivation is changed
  sensitive   different params, or a different source signal, produce a
              DIFFERENT key; a collision here serves one analysis's cached
              bytes in answer to another
  shared      adding a second analysis does not change the first one's key,
              and both share the wave.pcm node - which is the entire point of
              planning rather than running each analysis independently

Tested through --plan, which runs the planner with no file and no analysis, so
these stay in the offline gate rather than being reachable only through a
running service.
"""

import subprocess
import unittest

from xklws_test_support import REPO

PROBE = REPO / "build" / "analyze_probe"


def plan(analyses_json, source_key="deadbeef", rate=10000):
    proc = subprocess.run(
        [str(PROBE), "--plan", source_key, str(rate), analyses_json],
        capture_output=True, text=True)
    if proc.returncode != 0:
        return None, proc.stderr.strip()
    nodes, extra = [], {}
    for line in proc.stdout.splitlines()[1:]:
        f = line.split(",")
        if f[0] == "max_context":
            extra["max_context"] = int(f[1])
        else:
            nodes.append({"order": int(f[0]), "type": f[1], "layer_id": f[2],
                          "key": f[3], "emits_layer": f[4] == "true"})
    return (nodes, extra), None


@unittest.skipUnless(PROBE.exists(), "analyze_probe not built")
class TestPlanner(unittest.TestCase):
    def test_dependencies_are_expanded_and_ordered(self):
        (nodes, _), err = plan('[{"type":"energy"}]')
        self.assertIsNone(err)
        types = [n["type"] for n in nodes]
        self.assertEqual(types, ["wave.pcm", "energy"],
                         "wave.pcm must be pulled in and must come first")
        # wave.pcm emits nothing: the waveform travels by URL, not as rows.
        self.assertFalse(nodes[0]["emits_layer"])
        self.assertTrue(nodes[1]["emits_layer"])

    def test_keys_are_stable(self):
        a, _ = plan('[{"type":"energy","params":{"window_ms":25,"hop_ms":10}}]')
        b, _ = plan('[{"type":"energy","params":{"window_ms":25,"hop_ms":10}}]')
        self.assertEqual(a[0], b[0])

    def test_keys_ignore_json_key_order(self):
        a, _ = plan('[{"type":"energy","params":{"window_ms":25,"hop_ms":10}}]')
        b, _ = plan('[{"type":"energy","params":{"hop_ms":10,"window_ms":25}}]')
        self.assertEqual([n["key"] for n in a[0]], [n["key"] for n in b[0]],
                         "4.6: identical params in a different JSON order must "
                         "give identical keys")

    def test_keys_change_with_params(self):
        a, _ = plan('[{"type":"energy","params":{"window_ms":25,"hop_ms":10}}]')
        b, _ = plan('[{"type":"energy","params":{"window_ms":40,"hop_ms":10}}]')
        self.assertNotEqual(a[0][1]["key"], b[0][1]["key"],
                            "different windows sharing a key would serve one "
                            "analysis's bytes for another")

    def test_keys_change_with_the_source(self):
        a, _ = plan('[{"type":"energy"}]', source_key="aaaa")
        b, _ = plan('[{"type":"energy"}]', source_key="bbbb")
        self.assertNotEqual(a[0][1]["key"], b[0][1]["key"])

    def test_keys_change_with_the_rate(self):
        # The grid lives in samples, so one window_ms at two rates is two
        # different layers (1.9).
        a, _ = plan('[{"type":"energy"}]', rate=10000)
        b, _ = plan('[{"type":"energy"}]', rate=16000)
        self.assertNotEqual(a[0][1]["key"], b[0][1]["key"])
        self.assertNotEqual(a[0][1]["layer_id"], b[0][1]["layer_id"])

    def test_adding_an_analysis_does_not_disturb_the_others(self):
        one, _ = plan('[{"type":"energy"}]')
        two, _ = plan('[{"type":"energy"},{"type":"zcr"}]')
        by_type = lambda nodes: {n["type"]: n["key"] for n in nodes}
        self.assertEqual(by_type(one[0])["energy"], by_type(two[0])["energy"])
        self.assertEqual(by_type(one[0])["wave.pcm"],
                         by_type(two[0])["wave.pcm"],
                         "the shared dependency must be one node, not two")
        self.assertEqual(len([n for n in two[0] if n["type"] == "wave.pcm"]), 1)

    def test_max_context_is_the_widest_in_the_set(self):
        # The span is widened once, by the greediest node - a narrower span
        # would starve whichever analyzer needs most.
        narrow, _ = plan('[{"type":"energy","params":{"window_ms":10}}]')
        wide, _ = plan('[{"type":"energy","params":{"window_ms":10}},'
                       '{"type":"zcr","params":{"window_ms":50}}]')
        self.assertGreater(wide[1]["max_context"], narrow[1]["max_context"])

    def test_an_unknown_analyzer_is_reported(self):
        result, err = plan('[{"type":"nosuch"}]')
        self.assertIsNone(result)
        self.assertIn("nosuch", err)

    def test_invalid_params_are_reported(self):
        result, err = plan('[{"type":"energy","params":{"hop_ms":999}}]')
        self.assertIsNone(result)
        self.assertIn("hop_ms", err)


if __name__ == "__main__":
    unittest.main()
