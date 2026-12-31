"""Mapbox's token for Puffs: setup, the kit, forget (30 Dec). Made-up tokens, no Keychain, no network."""
import contextlib
import importlib.util
import io
import json
import subprocess
import sys
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "companion"), str(ROOT / "tools")]
import check_secrets  # noqa: E402
import puffs_mapbox_kit as mk  # noqa: E402

spec = importlib.util.spec_from_file_location("puffs_mapbox", ROOT / "tools" / "puffs_mapbox.py")
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)
GOOD = "pk." + "Madeup0" * 6 + "." + "Fake1" * 4
PNG = b"\x89PNG\r\n\x1a\n rest"


class Kit(unittest.TestCase):
    def setUp(self):
        self.box = {}
        sec = mk.puffs_secrets

        def run(args, *a, **k):
            there = mk.ITEM in self.box
            if args[0] == "delete-generic-password":
                self.box.pop(mk.ITEM, None)
            return subprocess.CompletedProcess(args, 0 if there else 44, "", "")
        for p in (mock.patch.object(sec, "_run", run), mock.patch.object(sec, "get", self.box.get), mock.patch.object(sec, "available", lambda: True),
                  mock.patch.object(sec, "put", self.box.__setitem__)):
            p.start()
            self.addCleanup(p.stop)
        self.asked = []

    def tool(self, what, typed="", status=200, body=PNG):
        def get(url):
            self.asked.append(url)
            return status, body
        out = io.StringIO()
        with mock.patch.object(tool.getpass, "getpass", lambda *_: typed), mock.patch.object(mk, "ask", get), \
                mock.patch.object(mk.check, "__defaults__", (get,)), contextlib.redirect_stdout(out):
            code = tool.main([what])
        self.assertNotIn("Madeup0", out.getvalue())          # never shown
        return code, out.getvalue()

    def test_setup_tries_once_and_keeps_it(self):
        self.assertEqual(self.tool("setup", GOOD)[0], 0)
        self.assertEqual(self.box, {mk.ITEM: GOOD})
        self.assertEqual(len(self.asked), 1)
        self.assertTrue(self.asked[0].startswith("https://api.mapbox.com/"))
        self.assertEqual(self.tool("check")[0], 0)

    def test_a_wrong_one_is_not_kept(self):
        for typed, status, words in (("sk." + GOOD[3:], 200, "secret token"), ("hello", 200, "doesn't look like"), (GOOD, 401, "doesn't know"),
                                     (GOOD, 403, "refused"), (GOOD, 429, "limit"), (GOOD, 0, "didn't answer"), ("", 200, "Nothing kept")):
            code, out = self.tool("setup", typed, status)
            self.assertEqual(code, 1)
            self.assertIn(words, out)
            self.assertEqual(self.box, {})
        self.assertFalse([u for u in self.asked if "sk." in u])      # a secret one never leaves the Mac

    def test_what_puffs_gets(self):
        self.assertEqual(mk.kit({}), (410, b"{}"))
        self.box[mk.ITEM] = GOOD
        code, body = mk.kit({"home_address": "1200  Sample St,\n Springfield"})
        k = json.loads(body)
        self.assertEqual((code, k["token"], k["home"]), (200, GOOD, "1200 Sample St, Springfield"))
        self.assertEqual(mk.kit({"home_address": "1200 Sample St, Springfield"}, k["v"]), (204, b""))
        self.assertEqual(mk.kit({"home_address": "elsewhere"}, k["v"])[0], 200)
        self.assertEqual(json.loads(mk.kit({"home_address": "x" * 500})[1])["home"], "")
        with mock.patch.object(mk.puffs_secrets, "_run", lambda *a, **k: subprocess.CompletedProcess(a, 51, "", "")):
            self.assertEqual(mk.kit({})[0], 503)                    # a locked Keychain is not "forget"

    def test_forget(self):
        self.box[mk.ITEM] = GOOD
        self.assertIn("Forgotten", self.tool("forget")[1])
        self.assertEqual(mk.kit({})[0], 410)
        self.assertIn("nothing kept", self.tool("forget")[1])

    def test_only_sealed_and_never_in_git(self):
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        at = b.index('if path == "/map/kit":')
        self.assertIn("if not self._sealed_home():", b[at:at + 260])
        for t in (GOOD, "sk." + GOOD[3:]):
            self.assertTrue(check_secrets.scan_diff(f"+++ b/x.txt\n+here {t} there\n", "test"))


if __name__ == "__main__":
    unittest.main()
