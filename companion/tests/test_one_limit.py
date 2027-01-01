"""One limit a month at OpenAI for the keychain and this Mac together (31 Dec): the sums on /status, who books a drawing's log line, and
what /health and the menu app show. The two sides against each other: tests/host/test_month_count.py."""
import http.client
import http.server
import json
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_budget  # noqa: E402
import puffs_forcefit  # noqa: E402
import puffs_llm  # noqa: E402
import puffs_sync  # noqa: E402

TOKEN = "t" * 32
YM = time.strftime("%Y%m")


def drawn(n):
    return f'2026-12-31 07:50:0{n} +4550{n}s drawing "a fox": drawn, 200 in 9000 ms, 1 try, 98 KB\n'.encode()


class OneLimit(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        t = Path(tmp.name)
        self.file = t / "voice-use.json"
        self.logged = []
        self.b = self.ledger()
        cfg = dict(puffs_sync.DEFAULTS, **puffs_bridge.BRIDGE_DEFAULTS)
        cfg.update(token=TOKEN, vault=str(t), brain="command", brain_cmd="true")
        puffs_bridge._drawn_seen.clear()
        for p in (mock.patch.object(puffs_bridge, "DRAW_LEDGER", self.b), mock.patch.object(puffs_llm, "_ledger", self.b),
                  mock.patch.object(puffs_sync, "append_battery_log", lambda b: True), mock.patch.object(puffs_bridge, "FORCE_SEEN", lambda t: None),
                  mock.patch.object(puffs_forcefit, "answer", lambda t: None)):
            p.start()
            self.addCleanup(p.stop)
        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), puffs_bridge.make_handler(cfg, puffs_bridge.Brain(cfg)))
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.addCleanup(self.srv.server_close)
        self.addCleanup(self.srv.shutdown)

    def ledger(self):
        return puffs_budget.Daily(path=self.file, log=self.logged.append, monthly_usd=15)

    def ask(self, path, body=None, token=TOKEN):
        c = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=10)
        c.request("POST" if body else "GET", path, body=body, headers={"X-Puffs-Token": token})
        r = c.getresponse()
        return r.status, r.read()

    def status(self, query=""):
        code, body = self.ask("/status" + query)
        self.assertEqual(code, 200)
        return json.loads(body)

    def test_each_hears_the_others_sum(self):
        self.b.spend(4)
        got = self.status(f"?p={YM}.1250000")
        self.assertEqual(got["oa"], {"month": int(YM), "mac": 4000000, "puffs": 1250000})
        self.assertEqual(self.b.spent(), 5.25)
        self.assertEqual(self.status(f"?p={YM}.1000000")["oa"]["puffs"], 1250000)      # never down in a month
        self.assertEqual(self.status("?p=200001.9000000")["oa"]["puffs"], 1250000)     # another month's
        self.assertEqual(self.status("?p=0.0")["oa"]["puffs"], 1250000)
        self.assertEqual(self.ledger().spent(), 5.25)                                  # both in the file
        v = got["v"]
        self.b.spend(1)
        self.assertEqual(self.status(f"?p={YM}.1300000")["v"], v)                      # a talk's cents end no held answer
        self.assertTrue(self.logged and all("$" in x and "." in x for x in self.logged))
        self.assertEqual(self.ask(f"/status?p={YM}.9000000", token="x" * 32)[0], 401)
        self.assertEqual(self.b.spent(), 6.3)

    def test_a_drawing_is_booked_by_one(self):
        self.status("?wait=1&v=0")                                                     # an older keychain says nothing
        self.ask("/batlog", drawn(1))
        self.assertEqual(self.b.spent(), puffs_bridge.DRAW_USD_STILL)
        self.status("?p=0.0")                                                          # from here it counts its own
        self.ask("/batlog", drawn(2))
        self.assertEqual(self.b.spent(), puffs_bridge.DRAW_USD_STILL)
        self.assertTrue(self.ledger().puffs_own)                                       # after a restart too
        self.assertNotIn("oa", self.status())                                          # a quick look by itself (mac_probe) changes nothing
        self.assertTrue(self.b.puffs_own)
        self.assertNotIn("oa", self.status("?wait=1&v=0"))                             # the older firmware put back
        self.ask("/batlog", drawn(3))
        self.assertEqual(self.b.spent(), round(2 * puffs_bridge.DRAW_USD_STILL, 4))

    def test_the_sum_stops_this_side_and_is_what_is_shown(self):
        self.b.spend(5)
        self.status(f"?p={YM}.10000000")
        self.assertFalse(self.b.has_money("asks"))
        self.assertIsNone(self.b.reserve(0.01))
        health = json.loads(self.ask("/health")[1])
        self.assertEqual(health["provider_month_usd"]["openai"], [15.0, 15.0])
        src = (Path(__file__).resolve().parents[2] / "mac/PuffsBar/Sources/PuffsBar/PanelView.swift").read_text()
        self.assertIn("bridge.health?.provider_month_usd", src)

    def test_a_damaged_part_never_costs_the_macs_own_sum(self):
        self.file.write_text(json.dumps({"day": "", "used": {}, "month": time.strftime("%Y-%m"), "usd": 3, "puffs": {"usd": "x"}}))
        self.assertEqual(self.ledger().spent(), 3)


if __name__ == "__main__":
    unittest.main()
