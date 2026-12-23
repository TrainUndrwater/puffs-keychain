"""The link password swap (owner, 22 Dec 6:02 PM "Yes, swap it once"): the bridge hands the keychain a new key over the
home link, switches config.json with a backup, and keeps the old key only until the keychain has used the new one.
A fake keychain here follows the firmware (sync.c: home_key, h_homekey, home_key_confirm)."""
import hashlib
import hmac
import io
import json
import os
import sys
import tempfile
import unittest
import urllib.error
import urllib.parse
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_away  # noqa: E402
import puffs_rekey  # noqa: E402

OLD = "old-token-0123456789-abcdef"


class FakeKeychain:
    def __init__(self, token, take_new=True):
        self.key, self.new, self.take_new = puffs_away.home_key(token), None, take_new
        self.calls = []

    def ok(self, key, req):
        u = urllib.parse.urlsplit(req.full_url)
        path = u.path + ("?" + u.query if u.query else "")
        _, ts, nonce, mac = req.headers["X-puffs-auth"].split(" ")
        return hmac.compare_digest(mac, puffs_away.mac_for(key, req.get_method(), path, int(ts), nonce, False))

    def __call__(self, req, timeout=0):
        u = urllib.parse.urlsplit(req.full_url)
        self.calls.append(u.path)
        with_new = False
        if not self.ok(self.key, req):
            with_new = self.new is not None and self.take_new and self.ok(self.new, req)
            if not with_new:
                raise urllib.error.HTTPError(req.full_url, 401, "bad token", {}, io.BytesIO(b""))
        if with_new:
            self.key, self.new = self.new, None   # confirmed: the old one stops working
        if u.path == "/api/homekey":
            q = urllib.parse.parse_qs(u.query)
            pad = hmac.new(self.key.encode(), ("puffs-rekey-v1\n" + q["nonce"][0]).encode(), hashlib.sha256).digest()
            self.new = bytes(a ^ b for a, b in zip(bytes.fromhex(q["key"][0]), pad)).hex()
        r = io.BytesIO(b"{}")
        r.status = 200
        r.__enter__ = lambda *a: r
        r.__exit__ = lambda *a: None
        return _Resp()


class _Resp:
    status = 200
    def __enter__(self): return self
    def __exit__(self, *a): return False
    def read(self): return b"{}"


class Rekey(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.path = Path(self.d.name) / "config.json"
        self.path.write_text(json.dumps({"token": OLD, "bridge_port": 8765, "other": 1}))
        os.chmod(self.path, 0o600)
        self.cfg = {"token": OLD}
        self.logs = []

    def tearDown(self):
        self.d.cleanup()

    def run_it(self, kc):
        return puffs_rekey.rekey(self.cfg, "10.0.0.9", self.path, opener=kc, log=self.logs.append)

    def test_swap_once(self):
        kc = FakeKeychain(OLD)
        out = self.run_it(kc)
        self.assertTrue(out["ok"], out)
        data = json.loads(self.path.read_text())
        self.assertNotEqual(data["token"], OLD)
        self.assertEqual(data["other"], 1)                                  # only the token key changed
        self.assertNotIn("token_prev", data)                                # the old one dropped after the keychain confirmed
        self.assertEqual(kc.key, puffs_away.home_key(data["token"]))        # the keychain's key is the new one
        self.assertIsNone(kc.new)
        self.assertEqual(self.cfg["token"], data["token"])
        backup = Path(self.d.name) / out["backup"]
        self.assertEqual(json.loads(backup.read_text())["token"], OLD)      # the backup keeps the old
        self.assertEqual(backup.stat().st_mode & 0o777, 0o600)
        self.assertEqual(self.path.stat().st_mode & 0o777, 0o600)
        text = json.dumps(out) + " ".join(self.logs)
        self.assertNotIn(OLD, text)
        self.assertNotIn(data["token"], text)                               # neither token said anywhere

    def test_backup_made_by_the_tool_and_written_in_place(self):   # 22 Dec 8:46 PM: the bridge may not make files there
        b = self.path.with_name("config.json.bak-rekey-x")
        b.write_text(self.path.read_text())
        ino = self.path.stat().st_ino
        out = puffs_rekey.rekey(self.cfg, "10.0.0.9", self.path, opener=FakeKeychain(OLD), log=self.logs.append, backup=b.name)
        self.assertTrue(out["ok"], out)
        self.assertEqual(self.path.stat().st_ino, ino)                     # the same file: no new one made
        self.assertEqual(sorted(x.name for x in Path(self.d.name).iterdir()), ["config.json", "config.json.bak-rekey-x"])
        kc = FakeKeychain(OLD)
        self.cfg = {"token": OLD}
        self.path.write_text(json.dumps({"token": OLD}))
        out = puffs_rekey.rekey(self.cfg, "10.0.0.9", self.path, opener=kc, log=self.logs.append, backup="../nope")
        self.assertFalse(out["ok"])                                         # no good backup: Puffs told nothing
        self.assertEqual(kc.key, puffs_away.home_key(OLD))

    def test_tool_writes_the_file_when_asked(self):   # 8:55 PM: the bridge may not write config.json either
        b = self.path.with_name("config.json.bak-rekey-y")
        b.write_text(self.path.read_text())
        before = self.path.read_text()
        kc = FakeKeychain(OLD)
        out = puffs_rekey.rekey(self.cfg, "10.0.0.9", self.path, opener=kc, log=self.logs.append, backup=b.name, write=False)
        self.assertTrue(out["ok"], out)
        self.assertEqual(self.path.read_text(), before)                     # untouched by the bridge
        self.assertEqual(kc.key, puffs_away.home_key(out["new"]))           # handed to the tool, which writes it
        self.assertEqual(self.cfg["token"], out["new"])
        self.assertNotIn(out["new"], " ".join(self.logs))

    def test_old_key_works_until_the_new_is_used(self):
        kc = FakeKeychain(OLD, take_new=False)                              # a keychain that never takes the new key
        out = self.run_it(kc)
        self.assertFalse(out["ok"])
        self.assertEqual(json.loads(self.path.read_text())["token"], OLD)   # back to the old token
        self.assertEqual(self.cfg["token"], OLD)
        self.assertEqual(kc.key, puffs_away.home_key(OLD))                  # still the keychain's key

    def test_refused_handover_changes_nothing(self):
        kc = FakeKeychain("another-token-entirely-123")
        out = self.run_it(kc)
        self.assertFalse(out["ok"])
        self.assertIn("refused", out["step"])
        self.assertEqual(json.loads(self.path.read_text())["token"], OLD)

    def test_home_port_takes_both_during_the_overlap(self):
        g = puffs_away.Guard(puffs_away.home_key(OLD), forgive_clock=True)
        old_g = puffs_away._home_guard
        puffs_away._home_guard = g
        try:
            new = "a-new-token-0123456789-xyz"
            puffs_away.home_keys_follow({"token": new, "token_prev": OLD})
            self.assertEqual(g.key, puffs_away.home_key(new))
            self.assertEqual(g.also, [puffs_away.home_key(OLD)])
            puffs_away.home_keys_follow({"token": new})
            self.assertEqual(g.also, [])
        finally:
            puffs_away._home_guard = old_g

    def test_away_port_never_serves_it(self):
        self.assertFalse(puffs_away.away_allowed("POST", "/api/rekey"))


if __name__ == "__main__":
    unittest.main()
