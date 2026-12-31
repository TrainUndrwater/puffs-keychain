"""Camera alerts with the Mac off (owner, 22 Dec 1:09 PM: "Picture and AI summary"): what the Mac hands Puffs once, and
the subscription it makes for Puffs beside its own. No network: Google is a dict here."""
import http.client, json, sys, tempfile, time, unittest, urllib.error
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_cameras
from test_live_link import TOKEN, LinkTest

SUB, TOPIC = "projects/p/subscriptions/cams", "projects/p/topics/cams"


class FakeGoogle:
    def __init__(self):
        self.subs, self.calls = {SUB: {"topic": TOPIC}}, []

    def http(self, url, data=None, headers=None, method=None, **_):
        self.calls.append((method or ("POST" if data else "GET"), url))
        name = url.partition("/v1/")[2]
        if url.endswith("/devices"):
            return {"devices": [{"name": f"enterprises/e/devices/{i}", "traits": {"sdm.devices.traits.Info": {"customName": n}}}
                                for i, n in enumerate(("1. Side Gate camera", "Camera A"))]}
        if method == "PUT":
            self.subs[name] = data
        if name not in self.subs:
            raise urllib.error.HTTPError(url, 404, "no", {}, None)
        return self.subs[name]


class Kit(unittest.TestCase):
    def setUp(self):
        d = Path(tempfile.mkdtemp())
        (d / "client.json").write_text(json.dumps({"web": {"client_id": "cid", "client_secret": "not-real"}}))
        (d / "token.json").write_text(json.dumps({"refresh_token": "fake-refresh", "access_token": "a", "expiry": time.time() + 999}))
        self.c = {"sdm_project": "e", "subscription": SUB, "client_file": str(d / "client.json"), "token_file": str(d / "token.json"),
                  "settings_file": str(d / "s.json"), "notes_file": str(d / "n.json"), "faces_dir": str(d / "f")}
        self.g, self.said = FakeGoogle(), []
        for p in (mock.patch.object(puffs_cameras, "_http", self.g.http), mock.patch.object(puffs_cameras, "log", self.said.append)):
            p.start()
            self.addCleanup(p.stop)

    def ready(self, cams):
        for _ in range(100):
            code, body = cams.kit()
            if code != 503:
                return code, json.loads(body)
            time.sleep(0.01)
        self.fail("never ready")

    def test_it_has_what_puffs_needs_and_its_own_subscription(self):
        cams = puffs_cameras.Cameras({"cameras": self.c})
        self.assertEqual(cams.kit()[0], 503)          # Google is being asked: Puffs asks again
        code, got = self.ready(cams)
        self.assertEqual((code, got["sub"], got["events"], got["deliveries_only"]), (200, SUB + "-puffs", ["chime", "person"], False))
        self.assertEqual([c["where"] for c in got["cams"]], ["Side Gate", "Camera A"])
        self.assertEqual((got["client"], got["secret"], got["refresh"]), ("cid", "not-real", "fake-refresh"))
        self.assertEqual(cams.kit(got["v"]), (204, b""))
        self.assertFalse([c for c in got["cams"] if "people_only" in c])
        made = self.g.subs[SUB + "-puffs"]
        self.assertEqual((made["topic"], made["messageRetentionDuration"]), (TOPIC, "600s"))
        self.assertFalse([w for w in self.said if "fake-refresh" in w or "not-real" in w])
        cams.settings["deliveries_only"] = True       # a switch changed: Puffs hears of it
        self.assertEqual(cams.kit(got["v"])[0], 200)
        self.assertLess(len(json.dumps(got)), 3800)   # nest_logic.h NEST_KIT_MAX

    def test_puffs_hears_which_cameras_need_a_person_in_view(self):
        code, got = self.ready(puffs_cameras.Cameras({"cameras": {**self.c, "people_only": ["Side Gate"]}}))
        self.assertEqual([c.get("people_only") for c in got["cams"]], [True, None])

    def test_puffs_hears_which_side_a_camera_shows(self):
        code, got = self.ready(puffs_cameras.Cameras({"cameras": {**self.c, "crop": {"Side Gate": "right"}}}))
        self.assertEqual([c.get("crop") for c in got["cams"]], ["right", None])

    def test_the_subscription_is_made_once(self):
        self.ready(puffs_cameras.Cameras({"cameras": self.c}))
        self.ready(puffs_cameras.Cameras({"cameras": self.c}))
        self.assertEqual(len([c for c in self.g.calls if c[0] == "PUT"]), 1)

    def test_no_sign_in_or_switched_off_takes_puffs_copy_away(self):
        self.assertEqual(puffs_cameras.Cameras({"cameras": {**self.c, "mac_off": False}}).kit("x")[0], 410)
        self.assertEqual(puffs_cameras.Cameras({"cameras": {**self.c, "token_file": "/nowhere.json"}}).kit("x")[0], 410)
        self.assertEqual(self.g.calls, [])


class Route(unittest.TestCase):
    setUp, serve = LinkTest.setUp, LinkTest.serve

    def test_never_with_the_plain_token_or_from_this_mac(self):
        c = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=10)
        c.request("GET", "/camera/kit", headers={"X-Puffs-Token": TOKEN})
        self.assertEqual(c.getresponse().status, 403)


if __name__ == "__main__":
    unittest.main()
