"""Camera alerts with the Mac off (owner, 22 Dec 1:09 PM: "Picture and AI summary"). nest_logic.c is compiled and run here
with ESP-IDF's own cJSON; the rest checks that its pieces are wired in and that Google's sign-in stays where it must."""
import ctypes as C, glob, hashlib, json, os, pathlib, re, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))
DEV = "enterprises/e/devices/cam1"


def cjson():
    for root in [os.environ.get("IDF_PATH", "")] + glob.glob(os.path.expanduser("~/esp*/esp-idf*")) + \
            glob.glob(os.path.expanduser("~/esp-idf*")) + glob.glob(os.path.expanduser("~/.espressif/*/esp-idf*")):
        d = pathlib.Path(root or "/nowhere") / "components" / "json" / "cJSON"
        if (d / "cJSON.c").exists():
            return d
    return None


class KitT(C.Structure):
    _fields_ = [("v", C.c_char * 20), ("client", C.c_char * 160), ("secret", C.c_char * 96), ("refresh", C.c_char * 600),
                ("sub", C.c_char * 200), ("cam", (C.c_char * 226) * 8), ("cams", C.c_int), ("person", C.c_bool), ("chime", C.c_bool),
                ("deliveries_only", C.c_bool)]


class Event(C.Structure):
    _fields_ = [("device", C.c_char * 200), ("session", C.c_char * 160), ("person", C.c_bool), ("chime", C.c_bool), ("at", C.c_int64)]


class Said(C.Structure):
    _fields_ = [("line", C.c_char * 81), ("kind", C.c_char * 12), ("package", C.c_bool), ("ok", C.c_bool), ("nobody", C.c_bool)]


class When(C.Structure):
    _fields_ = [(n, C.c_bool) for n in ("kit", "wifi", "away", "mac_gone", "night", "busy", "signin_bad")]


KIT = {"v": "abc", "client": "cid", "secret": "not-real", "refresh": "fake", "sub": "projects/p/subscriptions/cams-puffs",
       "cams": [{"device": DEV, "where": "Camera A"}], "events": ["chime", "person"], "deliveries_only": False}
SHOW, GOOGLES, BACK = range(3)


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = cjson()
        if not d:
            raise unittest.SkipTest("ESP-IDF's cJSON isn't on this computer")
        so = pathlib.Path(tempfile.mkdtemp()) / "nest.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", f"-I{d}", "-o", str(so), str(FW / "nest_logic.c"), str(d / "cJSON.c")], check=True)
        cls.l = C.CDLL(str(so))
        for f in ("nest_kit_read", "nest_event_read", "nest_fresh", "nest_listen", "nest_light_ok", "nest_may_live", "nest_may_look",
                  "nest_offer_ok", "nest_said_read", "nest_people_only"):
            getattr(cls.l, f).restype = C.c_bool
        cls.l.nest_time.restype = C.c_int64
        cls.l.nest_fresh.argtypes = [C.c_void_p, C.c_int64]
        cls.l.nest_light_ok.argtypes = [C.c_bool, C.c_int64, C.c_int64, C.POINTER(C.c_int64), C.c_int64]
        cls.l.nest_may_live.argtypes = [C.c_void_p, C.c_int, C.c_int64]
        cls.l.nest_may_look.argtypes = [C.c_void_p, C.c_int, C.c_int64, C.c_int, C.c_bool]
        cls.l.nest_where.restype = C.c_char_p

    def kit(self, **k):
        t = KitT()
        return self.l.nest_kit_read(C.byref(t), json.dumps({**KIT, **k}).encode()), t

    def test_the_kit(self):
        ok, t = self.kit()
        self.assertTrue(ok and t.person and t.chime and not t.deliveries_only)
        self.assertEqual((t.cams, t.refresh, self.l.nest_where(C.byref(t), DEV.encode()), self.l.nest_where(C.byref(t), b"x")),
                         (1, b"fake", b"Camera A", b"Camera"))
        for bad in ({"refresh": ""}, {"refresh": "a b"}, {"sub": "nope"}, {"cams": []}, {"events": []}, {"client": "x\r\nHost: y"}):
            ok, t = self.kit(**bad)
            self.assertFalse(ok, bad)
            self.assertEqual(t.refresh, b"")

    def event(self, kind, session="s1", **more):
        m = {"eventId": "e1", "timestamp": "2026-12-22T21:23:45.123Z",
             "resourceUpdate": {"name": DEV, "events": {kind: {**({"eventSessionId": session} if session else {}), "eventId": "x"}}}, **more}
        e = Event()
        return self.l.nest_event_read(C.byref(e), json.dumps(m).encode()), e, m

    def test_events_and_the_macs_own_id(self):
        import puffs_cameras
        for kind, session in (("sdm.devices.events.CameraPerson.Person", "s1"), ("sdm.devices.events.DoorbellChime.Chime", "")):
            ok, e, m = self.event(kind, session)
            self.assertTrue(ok)
            self.assertEqual((e.person, e.chime), ("Person" in kind, "Chime" in kind))
            self.assertEqual(e.at, 1797974625)
            self.assertEqual(e.session.decode(), puffs_cameras.parse_event(m)["session"])
            out = C.create_string_buffer(12)
            self.l.nest_id(hashlib.sha1(e.session).digest(), out)
            self.assertEqual(out.value.decode(), "c" + hashlib.sha1(e.session).hexdigest()[:10])
        self.assertIn('"c" + hashlib.sha1(', (ROOT / "companion" / "puffs_cameras.py").read_text())
        self.assertFalse(self.l.nest_event_read(C.byref(Event()), b'{"relationUpdate": {}}'))
        self.assertTrue(self.l.nest_fresh(C.byref(e), e.at + 120))
        self.assertFalse(self.l.nest_fresh(C.byref(e), e.at + 121))
        self.assertEqual(self.l.nest_time(b"2026-12-22T13:23:45-08:00"), e.at)

    def test_googles_words_as_the_mac_says_them(self):
        import puffs_cameras
        out = C.create_string_buffer(48)
        for chime, kinds in ((False, ["person"]), (True, ["chime"])):
            self.l.nest_plain(out, C.c_size_t(48), b"Camera A", C.c_bool(chime))
            self.assertEqual(out.value.decode(), puffs_cameras.plain_line("Camera A", kinds))

    def test_only_while_the_mac_is_away(self):
        go = dict(kit=True, wifi=True, mac_gone=True)
        self.assertTrue(self.l.nest_listen(C.byref(When(**go))))
        for k in ({"kit": False}, {"wifi": False}, {"mac_gone": False}, {"away": True}, {"night": True}, {"busy": True}, {"signin_bad": True}):
            self.assertFalse(self.l.nest_listen(C.byref(When(**{**go, **k}))), k)

    def test_the_dots_wifi(self):
        at, ok = C.c_int64(0), lambda now, heard, unheard: self.l.nest_light_ok(True, now, heard, C.byref(at), unheard)
        self.assertFalse(ok(1000, 0, 5000))             # the Mac only just went quiet
        self.assertTrue(ok(30000, 0, 25000))            # one try of a minute
        self.assertTrue(ok(80000, 0, 75000))
        self.assertFalse(ok(95000, 0, 90000))           # Google not heard: off
        self.assertTrue(ok(331000, 0, 326000))          # and again after five
        self.assertTrue(ok(400000, 390000, 395000))     # heard: it stays
        self.assertFalse(self.l.nest_light_ok(False, 400000, 390000, C.byref(at), 395000))

    def test_limits(self):
        l = C.create_string_buffer(512)
        self.assertTrue(self.l.nest_may_live(l, 0, 1000))
        self.assertFalse(self.l.nest_may_live(l, 0, 60000))
        self.assertTrue(self.l.nest_may_live(l, 1, 60000))
        self.assertTrue(self.l.nest_may_look(l, 0, 1000, 5, False))
        self.assertFalse(self.l.nest_may_look(l, 0, 200000, 5, False))
        self.assertTrue(self.l.nest_may_look(l, 0, 200000, 5, True))      # a doorbell always
        for i in range(148):
            self.assertTrue(self.l.nest_may_look(l, 0, 300000, 5, True))
        self.assertFalse(self.l.nest_may_look(l, 1, 900000, 5, True))     # 150 a day
        self.assertTrue(self.l.nest_may_look(l, 1, 900000, 6, True))

    def test_googles_answer_as_esp_peer_reads_it(self):
        ans = ("v=0\r\nm=video 9 UDP/TLS/RTP/SAVPF 96\r\na=candidate: 1 udp 2113939711 192.0.2.1 19305 typ host generation 0\r\n"
               "a=candidate: 1 tcp 2113939710 192.0.2.1 19305 typ host tcptype passive\r\n"
               "a=candidate: 1 ssltcp 1 192.0.2.1 443 typ host\r\nm=application 9 DTLS/SCTP 5000\r\na=sctpmap:5000 webrtc-datachannel 1024\r\n")
        out = C.create_string_buffer(4096)
        n = self.l.nest_answer_fix(ans.encode(), out, C.c_size_t(4096))
        self.assertEqual(n, len(out.value))
        self.assertEqual(out.value.decode().split("\r\n"), ["v=0", "m=video 9 UDP/TLS/RTP/SAVPF 96",
                         "a=candidate:1 1 udp 2113939711 192.0.2.1 19305 typ host generation 0",
                         "m=application 9 UDP/DTLS/SCTP webrtc-datachannel", "a=sctp-port:5000", ""])
        self.assertEqual(self.l.nest_answer_fix(ans.encode(), out, C.c_size_t(100)), -1)

    def test_our_offer(self):
        good = b"v=0\r\nm=audio 9 X\r\na=recvonly\r\nm=video 9 X\r\na=recvonly\r\nm=application 9 X\r\n"
        self.assertTrue(self.l.nest_offer_ok(good))
        self.assertFalse(self.l.nest_offer_ok(good.rstrip()))
        self.assertFalse(self.l.nest_offer_ok(b"v=0\r\nm=video 9 X\r\na=recvonly\r\nm=audio 9 X\r\na=recvonly\r\nm=application 9 X\r\n"))

    def test_picture_order(self):
        w, h = 4, 4
        pic = bytes(range(16)) + bytes([100, 101, 102, 103]) + bytes([200, 201, 202, 203])
        out = C.create_string_buffer(16)
        self.l.nest_yuyv(pic, w, h, 2, 2, 2, 2, out)
        self.assertEqual(out.raw[:8], bytes([10, 103, 11, 203, 14, 103, 15, 203]))

    def say(self, person=True, chime=False, only=False, people_only=False, **k):
        s = Said()
        self.l.nest_said_read(C.byref(s), json.dumps({"line": "UPS left a box", "kind": "delivery", "package": False, **k}).encode())
        return self.l.nest_decide(C.byref(s), C.c_bool(person), C.c_bool(chime), C.c_bool(only), C.c_bool(people_only))

    def test_what_shows(self):
        self.assertEqual(self.say(), SHOW)
        self.assertEqual(self.say(kind="household"), SHOW)                   # no face check here, so family shows (the owner's choice)
        self.assertEqual(self.say(kind="nothing"), BACK)
        self.assertEqual(self.say(kind="nothing", package=True), SHOW)
        self.assertEqual(self.say(kind="nothing", chime=True), SHOW)
        self.assertEqual(self.say(kind="vehicle"), GOOGLES)
        self.assertEqual(self.say(line=""), GOOGLES)
        self.assertEqual(self.say(kind="visitor", only=True), BACK)
        self.assertEqual(self.say(only=True), SHOW)

    def test_a_people_only_camera_shows_only_with_someone_in_view(self):
        for kind in ("vehicle", "animal", "visitor", "delivery"):
            self.assertEqual(self.say(kind=kind, people=False, people_only=True), BACK, kind)
        self.assertEqual(self.say(package=True, people=False, people_only=True), BACK)
        self.assertEqual(self.say(people=True, people_only=True), SHOW)
        self.assertEqual(self.say(people=False, people_only=True, chime=True), SHOW)
        self.assertEqual(self.say(people_only=True), SHOW)                    # it didn't say
        self.assertEqual(self.say(line="", people=False, people_only=True), GOOGLES)   # the look failed: never hidden
        self.assertEqual(self.say(kind="vehicle", people=False), GOOGLES)     # the other cameras: as before
        ok, t = self.kit(cams=[{"device": DEV, "where": "A", "people_only": True}, {"device": DEV + "2", "where": "B"}])
        self.assertTrue(ok and self.l.nest_people_only(C.byref(t), DEV.encode()))
        self.assertFalse(self.l.nest_people_only(C.byref(t), (DEV + "2").encode()))
        # which side of its picture a camera shows (29 Dec): as the Mac's, the others in the middle; never past an edge
        ok, t = self.kit(cams=[{"device": DEV, "crop": "right"}, {"device": DEV + "2"}, {"device": DEV + "3", "crop": "left"}, {"device": DEV + "4", "crop": "up"}])
        self.assertEqual([self.l.nest_crop_x(C.byref(t), (DEV + x).encode(), 640, 352) for x in ("", "2", "3", "4", "9")], [288, 144, 0, 144, 144])
        self.assertIn("nest_crop_x(&s_kit, device, pic.w, CAM_STILL_PX)", read("nest.c"))
        n = read("nest.c")
        self.assertIn("if (held_back(&got[i])) continue;", n)                 # no words before the look
        self.assertIn("a->e.chime || people)) look(", n)


def read(f): return (FW / f).read_text()


class Wired(unittest.TestCase):
    def test_built_and_started(self):
        self.assertIn('"nest_logic.c" "nest.c" "nest_rtc.c"', read("CMakeLists.txt"))
        m = read("main.c")
        for w in ("nest_init(); nest_start();", "nest_tick();", "light = nest_light("):
            self.assertIn(w, m)
        self.assertIn("nest_make_room();", read("live.c"))            # a call never waits for memory a camera holds
        self.assertIn("CONFIG_LWIP_UDP_RECVMBOX_SIZE=32", (ROOT / "firmware" / "sdkconfig.defaults").read_text())

    def test_puffs_own_alerts_never_ask_the_mac(self):
        w = read("watch.c")
        self.assertIn("if (!from_card && !local_has(id)) n = request_st(", w)
        self.assertIn('local ? 0 : request("/watch"', w)
        self.assertIn("if (local_has(j.id)) { local_drop(j.id); break; }", w)
        self.assertIn("local_merge(true);", w)
        self.assertIn("mac_known_offline()", read("camplay.c"))       # no clip is asked for while the Mac is off

    def test_the_sign_in_stays_put(self):
        n = read("nest.c")
        for line in re.findall(r"(?:use_log|ESP_LOG.)\([^;]*;", n + read("nest_rtc.c")):
            self.assertNotRegex(line, r"s_kit\.|s_raw|s_token|s_auth|s_offer|answer[,)]|said->line", line)
        tick = n[n.index("void nest_tick(void)"):n.index("static void kit_fetch")]
        self.assertEqual(n.count("nvs_set_"), tick.count("nvs_set_"))   # flash only from the main task
        self.assertIn('cJSON_AddBoolToObject(b, "store", false);', n)


if __name__ == "__main__":
    unittest.main()
