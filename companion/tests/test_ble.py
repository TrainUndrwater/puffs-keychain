"""Bluetooth LE nudges, the bridge's half (docs/BLE.md): signed frames for PuffsBar to carry to a
resting keychain. The firmware's half and the shared frame layout: tests/host/test_ble.py."""
import sys
import threading
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

import puffs_ble  # noqa: E402

TOKEN = "a-test-token-of-16+chars"  # puffs-allow-secret (a made-up test token)


class Clock:
    def __init__(self, t=1_800_000_000.0):
        self.t = t

    def __call__(self):
        return self.t


class Nudges(unittest.TestCase):
    def test_first_ask_brings_a_hello_then_waiting_kinds_once_each(self):
        c = Clock()
        n = puffs_ble.Nudges(TOKEN, clock=c)
        first = n.take(wait=0)
        self.assertEqual([f[1] for f in first], [puffs_ble.KINDS["hello"]])
        n.push("camera"); n.push("camera"); n.push("alert")
        got = n.take(wait=0)
        self.assertEqual([f[1] for f in got], [2, 3])
        self.assertEqual(n.take(wait=0), [])   # nothing left, no hello yet

    def test_hello_on_request_and_every_5_minutes(self):
        c = Clock()
        n = puffs_ble.Nudges(TOKEN, clock=c)
        n.take(wait=0)
        self.assertEqual([f[1] for f in n.take(wait=0, hello=True)], [1])   # a fresh connection asks
        c.t += 299
        self.assertEqual(n.take(wait=0), [])
        c.t += 2
        self.assertEqual([f[1] for f in n.take(wait=0)], [1])

    def test_seq_always_increases(self):
        c = Clock()
        n = puffs_ble.Nudges(TOKEN, clock=c)
        seqs = []
        for _ in range(3):
            n.push("check")
            seqs += [int.from_bytes(f[2:6], "little") for f in n.take(wait=0, hello=True)]
        c.t -= 100   # the Mac's clock stepped back
        n.push("check")
        seqs += [int.from_bytes(f[2:6], "little") for f in n.take(wait=0)]
        self.assertEqual(seqs, sorted(set(seqs)))
        self.assertEqual(seqs[0], int(1_800_000_000 * 10) & 0xFFFFFFFF)

    def test_long_poll_wakes_on_push(self):
        n = puffs_ble.Nudges(TOKEN)
        n.take(wait=0)
        threading.Timer(0.2, n.push, args=("build",)).start()
        t0 = time.monotonic()
        got = n.take(wait=10)
        self.assertLess(time.monotonic() - t0, 3)
        self.assertEqual([f[1] for f in got], [4])

    def test_unknown_kinds_and_no_token(self):
        n = puffs_ble.Nudges(TOKEN)
        n.take(wait=0)
        n.push("nonsense"); n.push("hello")
        self.assertEqual(n.take(wait=0), [])
        self.assertIsNone(puffs_ble.start("short"))   # no key can be made: nudges stay off
        puffs_ble.nudge("camera")                     # and nothing breaks
        self.assertEqual(puffs_ble.take({})[0], 503)

    def test_take_endpoint(self):
        puffs_ble.start(TOKEN)
        code, body = puffs_ble.take({"wait": ["0"], "hello": ["1"]})
        self.assertEqual(code, 200)
        self.assertEqual(len(bytes.fromhex(body["frames"][0])), 20)


class Wiring(unittest.TestCase):
    """Presence: who nudges, and that only this Mac can ask."""

    def test_sources(self):
        src = {p: (HERE.parent / p).read_text() for p in
               ("puffs_bridge.py", "puffs_cameras.py", "puffs_ota_relay.py", "puffs_watch.py")}
        self.assertIn('puffs_ble.nudge("camera")', src["puffs_cameras.py"])
        self.assertIn('puffs_ble.nudge("build")', src["puffs_ota_relay.py"])
        self.assertEqual(src["puffs_watch.py"].count('puffs_ble.nudge("alert")'), 2)
        b = src["puffs_bridge.py"]
        self.assertIn('puffs_ble.nudge("done")', b)
        self.assertIn('puffs_ble.start(cfg.get("token") or "")', b)
        i = b.index('if path == "/ble/next":')
        self.assertIn('if self.client_address[0] not in ("127.0.0.1", "::1"):', b[i:i + 300])
        self.assertLess(i, b.index("if not self._authorized():"))


if __name__ == "__main__":
    unittest.main()
