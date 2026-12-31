"""The place card (owner, 22 Dec 1:12 PM "Build a maps card"; 1:16 PM "Apple Maps with drive time ... from my home
address"; 1:17 PM "just build the Mac version with a card fallback"): the tool in all three places, detecting an
address, the card's frame, the map maker (Puffs Maps, mocked: no MapKit or network in tests; its Swift is type-checked
when swiftc is here), and that the home address never leaves the Mac. Fixtures are public landmarks only."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_helpers  # noqa: E402
import puffs_live  # noqa: E402
import puffs_live_memory as mem  # noqa: E402
import puffs_place  # noqa: E402
import puffs_tools  # noqa: E402

HERE = Path(__file__).resolve().parents[1]
HOME = "400 Broad St, Seattle, WA"   # a public landmark's address stands in for a home address
JPG = b"\xff\xd8" + b"\x00" * 100


def fake_app(log, ok=True, drive=12):
    """Puffs Maps, as the bridge sees it: writes its JPEGs next to "out" and answers."""
    def run(ask):
        log.append(ask)
        if not ok:
            return {"ok": False, "why": "not found"}
        tmp = Path(os.path.realpath(tempfile.gettempdir()))
        stem = tmp / f"puffs-map-test{len(log)}"
        files = []
        for i in range(len(ask["sizes"])):
            p = Path(f"{stem}-{i}.jpg")
            p.write_bytes(JPG + bytes([i]))
            files.append(str(p))
        out = {"ok": True, "name": "Space Needle", "address": "400 Broad St, Seattle", "category": "Landmark",
               "lat": 47.6205, "lon": -122.3493, "maps": files, "_files": files}
        if "home" in ask or "home_lat" in ask:
            out.update(home_lat=47.61, home_lon=-122.34, drive_min=drive)
        return out
    return run


class Address(unittest.TestCase):
    def test_finds_a_street_address(self):   # the owner's photo: a reply that names a shop's address
        said = ("It's a specialty lumber shop in Seattle, open to the public, at 4100 First Avenue South. "
                "They've got woods like walnut.")
        self.assertEqual(puffs_place.street_address(said), "4100 First Avenue South")
        self.assertEqual(puffs_place.street_address("The Space Needle is at 400 Broad St. in Seattle."), "400 Broad St")
        self.assertEqual(puffs_place.street_address("Try 85 Pike Street, it's busy"), "85 Pike Street")

    def test_not_an_address(self):
        for said in ("I have 3 cats and 2 dogs.", "It's 12 minutes away.", "Turn left in 200 feet.", ""):
            self.assertIsNone(puffs_place.street_address(said), said)


class Card(unittest.TestCase):
    def test_packing(self):
        c = puffs_place.card("Café “Lumber” – Seattle", "400 Broad St,\u00a0Seattle", 75, "Open till 5 PM",
                             ["Lumber", "", "Open to the public", "extra"], "p0123456789", "Hardware Store")
        self.assertEqual(c, {"place": 1, "name": 'Caf "Lumber" - Seattle', "addr": "400 Broad St, Seattle",
                             "drive": "1 hr 15 min drive", "hours": "Open till 5 PM",
                             "chips": ["Lumber", "Open to the public"], "map": "p0123456789"})
        self.assertTrue(all(ch.isascii() for ch in json.dumps(c)))   # only what the keychain's fonts draw

    def test_category_is_the_chip_when_none_given(self):
        self.assertEqual(puffs_place.card("Space Needle", "Seattle", category="Landmark")["chips"], ["Landmark"])
        self.assertNotIn("drive", puffs_place.card("Space Needle", "Seattle", 0))
        self.assertNotIn("map", puffs_place.card("Space Needle", "Seattle"))


class Show(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.asks, self.logs = [], []

    def tearDown(self):
        self.tmp.cleanup()

    def places(self, **kw):
        cfg = {"home_address": HOME} if kw.pop("home", True) else {}
        return puffs_place.Places(cfg, log=self.logs.append, run_app=fake_app(self.asks, **kw), cache=Path(self.tmp.name))

    def test_card_with_map(self):   # show_place -> card with map
        p = self.places()
        card, said, bad = p.show({"name": "Space Needle", "address": "Seattle", "lat": 0, "lon": 0, "hours": "", "chips": []})
        self.assertFalse(bad)
        self.assertTrue(puffs_place.ID_RE.match(card["map"]))
        self.assertEqual((card["name"], card["addr"], card["drive"], card["chips"]),
                         ("Space Needle", "400 Broad St, Seattle", "12 min drive", ["Landmark"]))
        self.assertIn("on their screen", said)
        self.assertEqual(p.picture(card["map"], "card"), JPG + b"\x00")
        self.assertEqual(p.picture(card["map"], "full"), JPG + b"\x01")
        self.assertIsNone(p.picture(card["map"], "huge"))
        self.assertIsNone(p.picture("../etc", "card"))
        # the bridge restarted: the chat history's map is still there, from the disk
        again = puffs_place.Places({}, run_app=fake_app([]), cache=Path(self.tmp.name))
        self.assertEqual(again.picture(card["map"], "card"), JPG + b"\x00")
        self.assertEqual(puffs_place.SIZES, [[368, 151, 2, 736], [464, 464, 1, 464]])
        self.assertEqual(self.asks[0]["sizes"], puffs_place.SIZES)

    def test_home_is_geocoded_once_and_never_logged(self):
        p = self.places()
        p.show({"name": "Space Needle", "address": "Seattle"})
        p.show({"name": "Pike Place Market", "address": "Seattle"})
        self.assertEqual(self.asks[0]["home"], HOME)
        self.assertNotIn("home", self.asks[1])                               # its coordinates, kept in memory
        self.assertEqual((self.asks[1]["home_lat"], self.asks[1]["home_lon"]), (47.61, -122.34))
        logged = "\n".join(self.logs)
        for secret in (HOME, "400 Broad", "47.61", "-122.34"):
            self.assertNotIn(secret, logged)
        self.assertFalse(list(Path(self.tmp.name).glob("*home*")))

    def test_no_home_no_drive_time(self):
        p = self.places(home=False)
        card, _, _ = p.show({"name": "Space Needle", "address": "Seattle"})
        self.assertNotIn("drive", card)
        self.assertNotIn("home", self.asks[0])

    def test_not_found_is_a_card_without_map(self):
        p = self.places(ok=False)
        card, said, bad = p.show({"name": "Space Needle", "address": "Seattle", "chips": ["Views"]})
        self.assertFalse(bad)
        self.assertEqual(card, {"place": 1, "name": "Space Needle", "addr": "Seattle", "chips": ["Views"]})
        self.assertEqual(said, puffs_place.NOT_FOUND)

    def test_nothing_to_show(self):
        self.assertTrue(self.places().show({"name": "", "address": ""})[2])
        self.assertTrue(self.places().show("Space Needle")[2])

    def test_only_its_own_files_are_read(self):
        p = self.places()
        outside = Path(self.tmp.name) / "puffs-map-x-0.jpg"
        outside.write_bytes(JPG)
        self.assertEqual(p._read_maps([str(outside), "/etc/hosts"]), [b"", b""])
        self.assertTrue(outside.exists())


class Tool(unittest.TestCase):
    def test_in_claudes_tools(self):
        d = next(t for t in puffs_tools.TOOL_DEFS if t["name"] == "show_place")
        self.assertEqual(sorted(d["input_schema"]["required"]), sorted(d["input_schema"]["properties"]))
        self.assertIn(puffs_place.RULE, puffs_bridge.VOICE_STYLE)

    def tools(self):
        t = puffs_tools.Tools.__new__(puffs_tools.Tools)
        t.log_activity = lambda *a: None
        t.cfg = {}
        return t

    def test_tool_without_the_map_maker(self):   # the test bridge, or Puffs Maps unavailable: the card, no map
        t = self.tools()
        out, bad = t.run("show_place", {"name": "Space Needle", "address": "Seattle", "lat": 0, "lon": 0,
                                        "hours": "", "chips": []})
        self.assertFalse(bad)
        self.assertEqual(t.place_card, {"place": 1, "name": "Space Needle", "addr": "Seattle"})

    def test_tool_with_the_map_maker(self):
        t = self.tools()
        with tempfile.TemporaryDirectory() as d:
            t.places = puffs_place.Places({}, run_app=fake_app([]), cache=Path(d))
            out, bad = t.run("show_place", {"name": "Space Needle", "address": "Seattle", "lat": 0, "lon": 0,
                                            "hours": "", "chips": []})
        self.assertFalse(bad)
        self.assertIn("map", t.place_card)

    def test_in_a_call(self):   # GPT through the Mac: CallTools tells the keychain the card ('F' via the live link)
        t = self.tools()
        told = []
        about = type("A", (), {"eid": "", "cameras": None})()
        ct = mem.CallTools(t, about, {}, tell=lambda **k: told.append(k))
        self.assertIn("show_place", [d["name"] for d in ct.definitions()])
        ct.run("show_place", {"name": "Space Needle", "address": "Seattle", "lat": 0, "lon": 0, "hours": "", "chips": []})
        self.assertEqual(told, [{"card": {"place": 1, "name": "Space Needle", "addr": "Seattle"}}])
        self.assertIsNone(t.place_card)

    def test_live_lists(self):
        self.assertIn("show_place", puffs_live.OPEN_TOOLS)
        self.assertIn("show_place", puffs_live.NOTE_TOOLS)
        self.assertIn("call show_place", puffs_live.LOOKUP)
        self.assertIn('n not in ("draw", "show_text", "show_place", "voice_note")', (HERE / "puffs_live.py").read_text())


class Bridge(unittest.TestCase):
    SRC = (HERE / "puffs_bridge.py").read_text()

    def test_the_card_goes_ahead_of_the_words(self):
        loop = self.SRC[self.SRC.index("                for kind, value in parts:"):]
        self.assertLess(loop.index("self._place_out(brain)"), loop.index('if kind == "pose"'))
        self.assertIn('self._frame(b"F", json.dumps(pc, ensure_ascii=False).encode())', self.SRC)
        self.assertIn("brain.tools.place_card = None", self.SRC)
        self.assertIn("self._place_fallback(brain, \" \".join(spoken))", self.SRC)

    def test_map_route(self):
        self.assertIn('"/face/profiles") + MUSIC_GET + CAMERA_GET', self.SRC)   # (the drawing test's GIF: 23 Dec)
        route = self.SRC[self.SRC.index('if path == "/place/map":'):]
        self.assertLess(self.SRC.index("if not self._authorized():"), self.SRC.index('if path == "/place/map":'))
        self.assertIn('places.picture((q.get("id") or [""])[0], (q.get("s") or [""])[0])', route[:600])

    def test_home_address_setting(self):
        self.assertEqual(puffs_bridge.BRIDGE_DEFAULTS["home_address"], "")


class MapsApp(unittest.TestCase):
    def test_the_ask_is_checked(self):
        out = "/tmp/puffs-map-abc.txt"
        ok = json.dumps({"name": "Space Needle", "address": "Seattle", "out": "/tmp/puffs-map-abc", "sizes": []})
        self.assertTrue(puffs_helpers.maps_ask_ok(ok, out))
        self.assertFalse(puffs_helpers.maps_ask_ok(ok, "/tmp/puffs-map-xyz.txt"))      # writes only beside its answer
        self.assertFalse(puffs_helpers.maps_ask_ok(json.dumps({"out": "/tmp/puffs-map-abc", "cmd": "x"}), out))
        self.assertFalse(puffs_helpers.maps_ask_ok("not json", out))
        self.assertFalse(puffs_helpers.maps_ask_ok(json.dumps({"out": "/tmp/puffs-map-abc", "name": "x" * 5000}), out))
        with self.assertRaises(ValueError):
            puffs_helpers.open_maps(Path("/nowhere"), "{}", out)

    def test_launcher_opens_it_only_for_its_own_files(self):
        import puffs_launch
        s = puffs_launch.Server.__new__(puffs_launch.Server)
        with self.assertRaises(ValueError):
            s.open({"what": "maps", "ask": "{}", "out": "/etc/hosts"})
        fd, out = tempfile.mkstemp(prefix="puffs-map-", suffix=".txt")
        os.close(fd)
        try:
            with self.assertRaises(ValueError):
                s.open({"what": "maps", "ask": json.dumps({"out": "/elsewhere"}), "out": out})
            with patch.object(puffs_launch, "MAPS_APP", Path("/nowhere")), self.assertRaises(OSError):
                s.open({"what": "maps", "ask": json.dumps({"out": os.path.realpath(out)[:-4]}), "out": out})
        finally:
            os.unlink(out)

    def test_built_outside_git(self):
        self.assertIn("companion/maps/bin/", (HERE.parent / ".gitignore").read_text())
        self.assertIn('swiftc -O -suppress-warnings -o "$A/Contents/MacOS/puffs-maps" puffs_maps.swift',
                      (HERE / "maps" / "build.sh").read_text())

    @unittest.skipUnless(shutil.which("swiftc") and sys.platform == "darwin", "no swiftc here")
    def test_swift_type_checks(self):   # the snapshot helper compiles (MapKit is only run on the Mac itself)
        with tempfile.TemporaryDirectory() as d:
            # a limit on its own work, not on the clock: a busy Mac only makes it wait (29 Dec: it timed out beside two builds)
            r = subprocess.run(["/bin/sh", "-c", 'ulimit -t 180 && exec "$@"', "sh", "swiftc", "-typecheck", "-suppress-warnings", "-module-cache-path", d,
                                str(HERE / "maps" / "puffs_maps.swift")], capture_output=True, text=True, timeout=1800)
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])

    def test_swift_never_logs_home(self):
        src = (HERE / "maps" / "puffs_maps.swift").read_text()
        self.assertNotIn("print(", src)             # its one answer is the JSON line; no NSLog either
        self.assertNotIn("NSLog", src)
        self.assertIn("pointOfInterestFilter", src)
        self.assertIn(".automobile", src)
        self.assertIn("Maps", src)                  # the Apple Maps credit on the picture


if __name__ == "__main__":
    unittest.main()
