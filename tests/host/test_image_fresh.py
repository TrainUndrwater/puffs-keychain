"""Preflash refuses a missing, foreign or stale image."""
import importlib.util, os, struct, tempfile, time, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("cif", ROOT / "tools" / "check_image_fresh.py")
cif = importlib.util.module_from_spec(spec); spec.loader.exec_module(cif)


def image(ver: str) -> bytes:
    return b"\0" * 32 + bytes.fromhex("3254cdab") + b"\0" * 12 + ver.encode().ljust(32, b"\0") + b"\0" * 64


class Fresh(unittest.TestCase):
    def setUp(self):
        self.d = Path(tempfile.mkdtemp())

    def test_missing(self):
        self.assertIn("no image", cif.check(self.d, "4eb9aae4ff", time.time() - 10))

    def test_other_commit(self):
        (self.d / "puffs.bin").write_bytes(image("47f494b"))
        self.assertIn("the checkout is", cif.check(self.d, "4eb9aae4ff", time.time() - 10))

    def test_stale(self):
        (self.d / "puffs.bin").write_bytes(image("4eb9aae"))
        os.utime(self.d / "puffs.bin", (time.time() - 100, time.time() - 100))
        self.assertIn("older", cif.check(self.d, "4eb9aae4ff", time.time()))

    def test_good(self):
        (self.d / "puffs.bin").write_bytes(image("4eb9aae"))
        self.assertEqual(cif.check(self.d, "4eb9aae4ff", time.time() - 10), "")

    def test_preflash_runs_it_first(self):
        s = (ROOT / "tools" / "preflash.sh").read_text()
        self.assertLess(s.index("tools/check_image_fresh.py"), s.index("check_build_config.py"))
