"""27 Dec 17:20: 'puffs_ota.py --screens pals' with no --build installed the stale 16 Dec build/mem. The tool now
needs a named build, refuses stale images, and --shots only takes pictures."""
import os, pathlib, sys, tempfile, time, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import puffs_ota  # noqa: E402


class OtaToolSafe(unittest.TestCase):
    def test_no_default_build(self):
        self.assertIn("--build", puffs_ota.build_refusal(None))
        self.assertNotIn('default=str(ROOT / "firmware/build/mem")', (ROOT / "tools/puffs_ota.py").read_text())

    def test_stale_build_refused_fresh_taken(self):
        with tempfile.TemporaryDirectory() as d:
            b = pathlib.Path(d) / "puffs.bin"
            b.write_bytes(b"x")
            self.assertIsNone(puffs_ota.build_refusal(d))
            old = time.time() - 7 * 3600
            os.utime(b, (old, old))
            self.assertIn("stale", puffs_ota.build_refusal(d))
            self.assertIsNone(puffs_ota.build_refusal(d, old_ok=True))

    def test_shots_install_nothing(self):
        src = (ROOT / "tools/puffs_ota.py").read_text()
        m = src[src.index("def main("):]
        self.assertLess(m.index("if args.shots is not None:\n            return screens_after(args.shots)"), m.index("bridge_call(token, data"))


if __name__ == "__main__":
    unittest.main()


class Lineage(unittest.TestCase):
    def test_older_build_refused_unless_named_rollback(self):
        anc = lambda a, b: (a, b) == ("3a9aa26", "48c7792")
        self.assertIsNone(puffs_ota.lineage_refusal("3a9aa26", "48c7792", ancestor=anc))
        self.assertIn("doesn't come after", puffs_ota.lineage_refusal("3a9aa26", "e1d2d45-dirty", ancestor=anc))
        self.assertIsNone(puffs_ota.lineage_refusal("3a9aa26", "8cde6eb", rollback="8cde6ebc", ancestor=anc))
        self.assertIn("doesn't match", puffs_ota.lineage_refusal("3a9aa26", "e1d2d45", rollback="8cde6ebc", ancestor=anc))

    def test_running_is_newest_good(self):
        st = {"reports": [{"state": "good", "version": "a", "at": 1}, {"state": "got", "version": "z", "at": 9},
                          {"state": "good", "version": "b", "at": 5}]}
        self.assertEqual(puffs_ota.running_version(st), "b")

    def test_real_history(self):
        self.assertTrue(puffs_ota.is_ancestor("e1d2d45", "3a9aa26"))
        self.assertFalse(puffs_ota.is_ancestor("3a9aa26", "e1d2d45"))
