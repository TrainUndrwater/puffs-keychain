"""Firmware components are pinned by a lock file in git (audit, 18 Dec)."""
import subprocess, sys, unittest
from pathlib import Path
REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import check_fw_lock

LOCK = """dependencies:
  espressif/mdns:
    component_hash: aaa
    source:
      type: service
    version: 1.8.2
  lvgl/lvgl:
    component_hash: bbb
    version: 9.4.0
manifest_hash: x
"""


class FwLock(unittest.TestCase):
    def test_reads_versions_and_checksums(self):
        self.assertEqual(check_fw_lock.components(LOCK),
                         {"espressif/mdns": ("1.8.2", "aaa"), "lvgl/lvgl": ("9.4.0", "bbb")})

    def test_a_changed_added_or_swapped_component_is_named(self):
        new = LOCK.replace("9.4.0", "9.4.1").replace("aaa", "evil") + ""
        new = new.replace("manifest_hash", "  x/new:\n    component_hash: c\n    version: 1.0.0\nmanifest_hash")
        bad = check_fw_lock.differences(LOCK, new)
        self.assertIn("lvgl/lvgl: 9.4.0 -> 9.4.1", bad)
        self.assertIn("espressif/mdns: 1.8.2 -> 1.8.2 (same version, different checksum)", bad)
        self.assertIn("new component: x/new 1.0.0", bad)
        self.assertEqual(check_fw_lock.differences(LOCK, LOCK.replace("manifest_hash: x", "manifest_hash: y")), [])

    def test_the_lock_is_tracked_and_preflash_checks_it(self):
        self.assertNotIn("firmware/dependencies.lock", (REPO / ".gitignore").read_text())
        r = subprocess.run(["git", "-C", str(REPO), "ls-files", "firmware/dependencies.lock"], capture_output=True, text=True)
        self.assertEqual(r.stdout.strip(), "firmware/dependencies.lock")
        self.assertIn("check_fw_lock.py", (REPO / "tools/preflash.sh").read_text())
        self.assertGreater(len(check_fw_lock.components((REPO / "firmware/dependencies.lock").read_text())), 20)


if __name__ == "__main__":
    unittest.main()
