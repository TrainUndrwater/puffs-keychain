"""New plays added to Recent with the Mac unreachable (29 Dec). A speaker is asked, once, what it was told to play; the entry
is kept on the card and shown with the Mac's list. The real recents_logic.c and sonos_direct.c, a made-up speaker on this
computer, made-up titles. Nothing plays, and nothing here can reach a Mac."""
import ctypes
import html
import json
import pathlib
import re
import socket
import sys
import tempfile
import threading
import unittest

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import test_rooms_no_mac as rooms  # noqa: E402

ROOT, FW = rooms.ROOT, rooms.FW
URI = "x-rincon-cpcontainer:1006206cplaylist%3amade-up-1?sid=204&flags=8300&sn=1"
DIDL = ('<DIDL-Lite xmlns:dc="http://purl.org/dc/elements/1.1/"><item id="1006206cplaylist%3amade-up-1" parentID="-1">'
        '<dc:title>Quiet &amp; "Lanterns"</dc:title><upnp:class>object.container.playlistContainer</upnp:class>'
        '<upnp:albumArtURI>/getaa?s=1&amp;u=made%3aup</upnp:albumArtURI><desc id="cdudn">SA_RINCON52231_X</desc></item></DIDL-Lite>')


def event(uri=URI, meta=DIDL):
    e = lambda s: html.escape(s, quote=True)  # noqa: E731
    last = (f'<Event xmlns:r="urn:schemas-rinconnetworks-com:metadata-1-0/"><InstanceID val="0"><TransportState val="PLAYING"/>'
            f'<CurrentTrackMetaData val="{e("<DIDL-Lite><dc:title>A Song</dc:title></DIDL-Lite>")}"/>'
            f'<r:EnqueuedTransportURI val="{e(uri)}"/><r:EnqueuedTransportURIMetaData val="{e(meta)}"/></InstanceID></Event>')
    return f"<e:propertyset><e:property><LastChange>{html.escape(last)}</LastChange></e:property></e:propertyset>".encode()


class New(ctypes.Structure):
    _fields_ = [(k, ctypes.c_char_p) for k in ("uri", "meta", "room", "group", "ip")] + [("t", ctypes.c_int64)]


class Lists(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "l.so"
        rooms.cc(so, FW / "recents_logic.c", FW / "sonos_parse.c")
        cls.c = ctypes.CDLL(str(so))
        cls.c.rl_event.restype = cls.c.rl_add.restype = cls.c.rl_link.restype = ctypes.c_bool
        cls.c.rl_merge.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int64, ctypes.c_bool, ctypes.c_int, ctypes.c_char_p, ctypes.c_size_t]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def entry(self, uri=URI, meta=DIDL, t=1000, group="Den", n=4096):
        o = ctypes.create_string_buffer(n)
        k = self.c.rl_entry(o, ctypes.c_size_t(n), ctypes.byref(New(uri.encode(), meta.encode(), b"Den", group.encode(), b"10.7.7.13", t)))
        return o.value.decode() if k else ""

    def named(self, title, t=1000):
        return self.entry(f"x-rincon-cpcontainer:{title}", f"<DIDL-Lite><item><dc:title>{title}</dc:title></item></DIDL-Lite>", t)

    def add(self, had, e, n=16384):
        o = ctypes.create_string_buffer(n)
        return o.value.decode() if self.c.rl_add(had.encode(), e.encode(), o, ctypes.c_size_t(n)) else None

    def merge(self, mac, mine, now=0, live=True, most=16, n=32768):
        o = ctypes.create_string_buffer(n)
        mac = mac if isinstance(mac, str) else json.dumps(mac)
        k = self.c.rl_merge(mac.encode(), mine.encode(), now, live, most, o, n)
        j = json.loads(o.value)
        self.assertEqual(len(j["items"]), k)
        return j

    def test_an_event_becomes_an_entry_the_mac_would_have_written(self):
        u, m = ctypes.create_string_buffer(600), ctypes.create_string_buffer(3072)
        self.assertTrue(self.c.rl_event(event(), u, 600, m, 3072))
        self.assertEqual((u.value.decode(), m.value.decode()), (URI, DIDL))     # whole, or it couldn't be played again
        j = json.loads(self.entry(u.value.decode(), m.value.decode(), 5, "Den|Loft|Attic"))
        self.assertEqual((j["title"], j["kind"], j["service"], j["rooms"], j["group"], j["t"]),
                         ('Quiet & "Lanterns"', "playlist", "apple", "Den + 2", "Den|Loft|Attic", 5))
        self.assertEqual((j["uri"], j["meta"], j["link"]), (URI, DIDL, "http://10.7.7.13:1400/getaa?s=1&u=made%3aup"))
        self.assertLess(len(j["id"]), 12)
        self.assertLess(len(j["art"]), 16)

    def test_nothing_named_or_cut_short_is_no_entry(self):
        u, m = ctypes.create_string_buffer(600), ctypes.create_string_buffer(3072)
        for body in (b"", event()[:-60], event(uri=""), event(meta=""), event(uri="x" * 700), event(meta="y" * 4000), b"<LastChange></LastChange>"):
            self.assertFalse(self.c.rl_event(body, u, 600, m, 3072), body[:40])
        self.assertEqual(self.entry(meta="<DIDL-Lite><item></item></DIDL-Lite>"), "")
        self.assertEqual(self.entry(uri="x-sonos-htastream:RINCON_X:spdif"), "")   # the TV
        self.assertEqual(self.entry(n=300), "")

    def test_own_list_newest_first_each_once(self):
        s = ""
        for i in range(12):
            s = self.add(s, self.named(f"List {i}"))
        self.assertEqual([i["title"] for i in json.loads(s)["items"]], [f"List {i}" for i in range(11, 3, -1)])
        s = self.add(s, self.named("List 5"))
        self.assertEqual([i["title"] for i in json.loads(s)["items"]][:3], ["List 5", "List 11", "List 10"])
        small = json.loads(self.add(s, self.named("New"), n=1200))["items"]   # little room: the oldest go
        self.assertEqual(small[0]["title"], "New")
        for bad in ("{", "[]", '{"items": 3}', '{"items": [{"title": "x"', "junk"):   # a card pulled mid-write
            self.assertEqual(len(json.loads(self.add(bad, self.named("New")))["items"]), 1, bad)

    def test_shown_with_the_macs_by_time(self):
        mac = {"room": "Den", "items": [{"id": "a", "title": "Old", "ago": "1 min ago", "playing": True, "t": 100, "uri": "u:a"},
                                        {"id": "b", "title": "Older", "ago": "2 min ago", "playing": False, "t": 50, "uri": "u:b"},
                                        {"id": "c", "title": "Favorite one", "ago": "Favorite", "playing": False, "uri": "u:c"}]}
        mine = self.add(self.add("", self.named("Mid", 70)), self.named("New", 4000))
        j = self.merge(mac, mine, now=4000 + 600, live=False)
        self.assertEqual([i["title"] for i in j["items"]], ["New", "Old", "Mid", "Older", "Favorite one"])
        self.assertEqual([i["ago"] for i in j["items"]], ["10 min ago", "1 h ago", "1 h ago", "1 h ago", "Favorite"])
        self.assertFalse(any(i["playing"] for i in j["items"]))                  # the Mac's word from before
        self.assertEqual(self.merge(mac, mine, now=4600)["items"][0]["title"], "Old")   # it plays: first, as the Mac has it
        self.assertEqual(j["room"], "Den")

    def test_once_the_mac_has_it_its_entry_is_the_one(self):
        mine = self.add("", self.named("New", 4000))
        for t, who in ((4030, "mac"), (3950, "mac"), (100, "mine")):             # heard with it; long before it
            j = self.merge({"items": [{"id": "mac", "title": "new", "t": t, "uri": "u:n"}]}, mine)
            self.assertEqual(len(j["items"]), 1)
            self.assertEqual(j["items"][0]["id"] == "mac", who == "mac")

    def test_a_list_of_before_and_no_list(self):
        mine = self.add("", self.named("New", 4000))
        old = {"room": "Den", "items": [{"id": "a", "title": "A", "ago": "now"}, {"id": "b", "title": "B", "ago": "now"}]}   # no times
        self.assertEqual([i["title"] for i in self.merge(old, mine)["items"]], ["New", "A", "B"])
        self.assertEqual([i["title"] for i in self.merge("", mine)["items"]], ["New"])
        self.assertEqual(self.merge("", "")["items"], [])

    def test_a_full_list_ends_between_entries(self):
        mac = {"room": "Den", "items": [{"id": str(i), "title": f"T{i}", "t": 100 - i, "uri": f"u:{i}", "meta": "m\\\"" * 300} for i in range(16)]}
        mine = self.add("", self.named("New", 4000))
        self.assertEqual(len(self.merge(mac, mine)["items"]), 16)
        for n in range(300, 9000, 97):
            j = self.merge(mac, mine, n=n)
            self.assertTrue(not j["items"] or j["items"][0]["title"] == "New")

    def test_a_covers_link(self):
        o = ctypes.create_string_buffer(600)
        e = json.loads(self.entry())
        self.assertTrue(self.c.rl_link(self.add("", self.entry()).encode(), e["art"].encode(), o, 600))
        self.assertEqual(o.value.decode(), e["link"])
        self.assertFalse(self.c.rl_link(self.add("", self.entry()).encode(), b"other", o, 600))
        self.assertFalse(self.c.rl_link(self.add("", self.entry()).encode(), b"", o, 600))


    def test_a_cover_outside_the_home_only_from_a_music_service(self):
        o = ctypes.create_string_buffer(600)
        self.c.rl_outside.restype = ctypes.c_bool
        ask = lambda u, n=600: o.value.decode() if self.c.rl_outside(u.encode(), o, ctypes.c_size_t(n)) else None  # noqa: E731
        for u in ("https://i.scdn.co/image/abc", "https://is1-ssl.mzstatic.com/image/thumb/a/600x600bb.jpg", "https://sonosradio.imgix.net/a.jpg?w=200"):
            self.assertEqual(ask(u), u)
        self.assertEqual(ask("https://is9-ssl.mzstatic.com/a/{w}x{h}bb.{f}"), "https://is9-ssl.mzstatic.com/a/300x300bb.jpg")
        for u in ("http://i.scdn.co/image/abc", "https://evil.example/i.scdn.co/a", "https://i.scdn.co.evil.example/a", "https://xi.scdn.co/a",
                  "https://evilmzstatic.com/a", "https://evil.mzstatic.com/a", "https://is0-ssl.mzstatic.com/a", "https://is1-ssl.mzstatic.com.evil.com/a", "https://.mzstatic.com", "https://i.scdn.co:8443/a", "https://I.scdn.co/a",
                  "https://i.scdn.co@evil.example/a",   # a made-up address, not an email: puffs-allow-secret
                  "https://i.scdn.co", "https://10.7.7.10/a", "https://i.scdn.co/a b", "https://i.scdn.co/a\r\nX: y", "https://i.scdn.co/{x}", "file:///a", ""):
            self.assertIsNone(ask(u), u)
        self.assertIsNone(ask("https://i.scdn.co/image/abcdef", 20))             # never part of an address


class Speaker(threading.Thread):
    """Takes one subscription, sends its first event, takes the end of it."""

    def __init__(self, body, chunk=700, refuse=False, silent=False):
        super().__init__(daemon=True)
        self.body, self.chunk, self.refuse, self.silent, self.asked = body, chunk, refuse, silent, []
        self.s = socket.create_server(("127.0.0.1", 0))
        self.port = self.s.getsockname()[1]

    def run(self):
        self.s.settimeout(6)
        try:
            while True:
                c, _ = self.s.accept()
                q = c.recv(4096).decode()
                self.asked.append(q)
                if self.silent:
                    continue
                c.sendall(b"HTTP/1.1 412 No\r\nCONTENT-LENGTH: 0\r\n\r\n" if self.refuse else b"HTTP/1.1 200 OK\r\nSID: uuid:made-up-7\r\nCONTENT-LENGTH: 0\r\n\r\n")
                c.close()
                if q.startswith("SUBSCRIBE") and not self.refuse:
                    ip, port = re.search(r"CALLBACK: <http://([\d.]+):(\d+)/>", q).groups()
                    n = socket.create_connection((ip, int(port)), 3)
                    msg = (f"NOTIFY / HTTP/1.1\r\nHOST: x\r\nCONTENT-TYPE: text/xml\r\nNT: upnp:event\r\nSID: uuid:made-up-7\r\nSEQ: 0\r\n"
                           f"CONTENT-LENGTH: {len(self.body)}\r\n\r\n").encode() + self.body
                    for i in range(0, len(msg), self.chunk):
                        n.sendall(msg[i:i + self.chunk])
                    self.said = n.recv(200)
                    n.close()
        except OSError:
            pass


class Here(rooms.House):
    def ip(self, r): return "127.0.0.1" if r == "Den" else super().ip(r)


class Asked(rooms.Household):
    def heard(self, sp, house=None):
        sp.start()
        self.addCleanup(sp.s.close)
        self.start(house or Here(lead={"Den": "Den", "Attic": "Den"}))
        ctypes.c_int.in_dll(self.c, "sim_port").value = sp.port
        self.c.pick(b"Attic")
        u, m = ctypes.create_string_buffer(600), ctypes.create_string_buffer(3072)
        self.c.sd_enqueued.restype = ctypes.c_bool
        return self.c.sd_enqueued(u, ctypes.c_size_t(600), m, ctypes.c_size_t(3072)), u.value.decode(), m.value.decode()

    def test_the_groups_leader_says_what_it_was_told_to_play(self):
        sp = Speaker(event())
        self.assertEqual(self.heard(sp), (True, URI, DIDL))
        self.assertEqual([q.split()[0] for q in sp.asked], ["SUBSCRIBE", "UNSUBSCRIBE"])   # and it's let go
        self.assertIn("SID: uuid:made-up-7", sp.asked[1])
        self.assertTrue(sp.said.startswith(b"HTTP/1.1 200"))
        o = [ctypes.create_string_buffer(n) for n in (256, 40, 16)]
        self.assertEqual(self.c.sd_group_names(*[x for b in o for x in (b, ctypes.c_size_t(len(b)))]), 2)
        self.assertEqual([b.value for b in o], [b"Den|Attic", b"Den", b"127.0.0.1"])

    def test_no_or_silence_is_no_entry_and_no_hang(self):
        self.assertFalse(self.heard(Speaker(event(), refuse=True))[0])
        self.assertFalse(self.heard(Speaker(event(), silent=True))[0])
        self.assertFalse(self.heard(Speaker(event(meta="z" * 40000)))[0])       # bigger than the buffer

    def test_never_beside_a_call(self):
        sp = Speaker(event())
        self.addCleanup(sp.s.close)
        self.start(Here())
        self.c.sim_call(True)
        u, m = ctypes.create_string_buffer(600), ctypes.create_string_buffer(3072)
        self.c.sd_enqueued.restype = ctypes.c_bool
        self.assertFalse(self.c.sd_enqueued(u, ctypes.c_size_t(600), m, ctypes.c_size_t(3072)))
        self.assertEqual(sp.asked, [])


for _n in [n for n in dir(rooms.Household) if n.startswith("test_")]:   # its own tests run in their own file
    if _n not in vars(Asked):
        setattr(Asked, _n, None)


class InTheBuild(unittest.TestCase):
    def test_wired(self):
        read = lambda f: (FW / f).read_text()  # noqa: E731
        m = read("music.c")
        self.assertIn('"recents_logic.c"', read("CMakeLists.txt"))
        learn = m[m.index("static bool recents_learn("):]
        learn = learn[:learn.index("\n}\n")]
        self.assertIn("LEARN_AGAIN_MS", learn)                                   # a speaker isn't asked at every look at Music
        self.assertIn("mac_online() ? \"the Mac notes its own\"", learn)                                 # the Mac notes its own
        self.assertNotRegex(learn, r"(ESP_LOG|use_log|music_log)[^;]*(title|uri|meta|names)")
        svc = m[m.index("static uint8_t *cover_from_service("):]
        svc = svc[:svc.index("\n}\n")]
        for have in ("!rl_outside(url, at, sizeof(at)) || live_busy()", ".crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true", ".url = at,"):
            self.assertIn(have, svc)
        self.assertIn('item["link"] = r["art"]', (ROOT / "companion/puffs_sonos.py").read_text())
        self.assertIn('"t": int(', (ROOT / "companion/puffs_sonos.py").read_text())


if __name__ == "__main__":
    unittest.main()
