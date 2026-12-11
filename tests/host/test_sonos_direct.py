"""The keychain talks to the Sonos speakers itself (owner, 11 Dec 8:47: "ideally this
bypasses my mac"). sonos_parse.c is compiled here and checked against sample answers;
sonos_direct.c and music.c are checked for the rules they must keep (memory, hosts,
the Mac being off)."""
import ctypes
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
FIX = Path(__file__).resolve().parent / "fixtures"


class Zone(ctypes.Structure):
    _fields_ = [("uuid", ctypes.c_char * 32), ("coord", ctypes.c_char * 32),
                ("ip", ctypes.c_char * 16), ("name", ctypes.c_char * 40)]


class Parse(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "sonos_parse.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", "-o", str(so),
                        str(FW / "sonos_parse.c")], check=True)
        L = cls.lib = ctypes.CDLL(str(so))
        for f in ("sp_text", "sp_attr", "sp_ssdp_ip", "sp_is_ip"):
            getattr(L, f).restype = ctypes.c_bool
        L.sp_service.restype = L.sp_play_mode.restype = ctypes.c_char_p
        L.sp_play_mode.argtypes = [ctypes.c_bool, ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def buf(self, s="", n=4096):
        return ctypes.create_string_buffer(s.encode(), n)

    def text(self, xml, tag, n=256):
        out = self.buf(n=n)
        ok = self.lib.sp_text(xml.encode(), tag.encode(), out, n)
        return out.value.decode() if ok else None

    def test_soap_envelope(self):
        out = self.buf()
        n = self.lib.sp_soap_body(out, 4096, b"urn:schemas-upnp-org:service:AVTransport:1", b"Play",
                                  b"<InstanceID>0</InstanceID><Speed>1</Speed>")
        s = out.value.decode()
        self.assertEqual(n, len(s))
        self.assertIn('<u:Play xmlns:u="urn:schemas-upnp-org:service:AVTransport:1"><InstanceID>0</InstanceID>'
                      '<Speed>1</Speed></u:Play>', s)
        self.assertTrue(s.startswith('<?xml') and s.endswith("</s:Envelope>"))
        self.assertEqual(self.lib.sp_soap_body(self.buf(n=64), 64, b"urn:x", b"Play", b""), -1)   # too small: refused

    def test_escape_round_trip(self):
        out = self.buf()
        meta = '<DIDL-Lite><dc:title>A & "B"</dc:title></DIDL-Lite>'
        self.lib.sp_escape(out, 4096, meta.encode())
        e = out.value.decode()
        self.assertNotIn("<", e)
        b = self.buf(e)
        self.lib.sp_unescape(b)
        self.assertEqual(b.value.decode(), meta)
        self.assertEqual(self.lib.sp_escape(self.buf(n=8), 8, b"&&&&"), -1)

    def test_unescape_numeric(self):
        b = self.buf("Caf&#233; &#x2014; &amp;amp; &bogus;")
        self.lib.sp_unescape(b)
        self.assertEqual(b.value.decode(), "Café — &amp; &bogus;")

    def test_topology(self):
        xml = (FIX / "sonos_zgs.xml").read_bytes()
        zs = (Zone * 16)()
        n = self.lib.sp_topology(xml, zs, 16)
        got = [(z.name.decode(), z.ip.decode(), z.coord.decode()) for z in zs[:n]]
        self.assertEqual(got, [("Kitchen", "10.9.9.11", "RINCON_AAA01400"),
                               ("Dining & Bar", "10.9.9.12", "RINCON_AAA01400"),
                               ("Office", "10.9.9.13", "RINCON_CCC01400")])   # sub and the Boost left out
        self.assertEqual(self.lib.sp_topology(xml, zs, 2), 2)   # never past the room for them

    def test_position_didl(self):
        resp = (FIX / "sonos_position.xml").read_text()
        didl = self.text(resp, "TrackMetaData", 4096)
        self.assertTrue(didl.startswith("<DIDL-Lite"))
        t, c, a, art = (self.buf(n=128) for _ in range(4))
        self.lib.sp_didl(didl.encode(), t, 128, c, 128, a, 128, art, 128)
        self.assertEqual(t.value.decode(), "Café Song & More")
        self.assertEqual(c.value.decode(), "The Band")
        self.assertEqual(a.value.decode(), "Night Album")
        self.assertTrue(art.value.decode().startswith("/getaa?s=1&u="))
        url = self.buf(n=256)
        self.lib.sp_art_url(url, 256, art.value, b"10.9.9.11")
        self.assertTrue(url.value.decode().startswith("http://10.9.9.11:1400/getaa?s=1"))
        uri = self.text(resp, "TrackURI")
        self.assertEqual(self.lib.sp_service(uri.encode()), b"apple")

    def test_text_edge_cases(self):
        self.assertEqual(self.text("<a><TrackURI/><b>x</b></a>", "TrackURI"), "")
        self.assertIsNone(self.text("<a>x</a>", "TrackURI"))
        self.assertEqual(self.text("<TrackURIx>no</TrackURIx><TrackURI>yes</TrackURI>", "TrackURI"), "yes")
        self.assertEqual(self.text("<t>" + "x" * 500 + "</t>", "t", 16), "x" * 15)   # cut to fit

    def test_radio_title(self):
        t, c, a, art = (self.buf(n=128) for _ in range(4))
        self.lib.sp_didl(b"<DIDL-Lite><item><r:streamContent>Live Now</r:streamContent></item></DIDL-Lite>",
                         t, 128, c, 128, a, 128, art, 128)
        self.assertEqual(t.value, b"Live Now")

    def test_play_modes(self):
        for mode, sh, rp in (("NORMAL", False, "off"), ("REPEAT_ALL", False, "all"), ("REPEAT_ONE", False, "one"),
                             ("SHUFFLE_NOREPEAT", True, "off"), ("SHUFFLE", True, "all"), ("SHUFFLE_REPEAT_ONE", True, "one")):
            s = ctypes.c_bool()
            r = ctypes.c_char_p()
            self.lib.sp_mode_flags(mode.encode(), ctypes.byref(s), ctypes.byref(r))
            self.assertEqual((s.value, r.value.decode()), (sh, rp), mode)
            self.assertEqual(self.lib.sp_play_mode(sh, rp.encode()).decode(), mode)

    def test_service(self):
        for uri, want in (("x-sonos-http:a?sid=204&flags=1", b"apple"), ("x-sonos-spotify:a?sid=12&flags=1", b"spotify"),
                          ("x-sonos-http:a?sid=123", b"other"), ("x-rincon-cpcontainer:1006206c?sid=12", b"spotify"),
                          ("x-rincon-mp3radio://x", b"other")):
            self.assertEqual(self.lib.sp_service(uri.encode()), want, uri)

    def test_ssdp(self):
        ip = self.buf(n=16)
        ok = ("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age = 1800\r\nLocation: http://10.9.9.11:1400/xml/device_description.xml\r\n"
              "SERVER: Linux UPnP/1.0 Sonos/80.1 (ZPS9)\r\nST: urn:schemas-upnp-org:device:ZonePlayer:1\r\n\r\n")
        self.assertTrue(self.lib.sp_ssdp_ip(ok.encode(), ip, 16))
        self.assertEqual(ip.value, b"10.9.9.11")
        for bad in (ok.replace("Sonos", "Other").replace("ZonePlayer", "Router"),   # not a speaker
                    ok.replace(":1400/", ":80/"),
                    ok.replace("10.9.9.11", "evil.example")):
            self.assertFalse(self.lib.sp_ssdp_ip(bad.encode(), ip, 16), bad)

    def test_is_ip(self):
        for s, want in (("10.9.9.11", True), ("255.255.255.255", True), ("256.1.1.1", False), ("1.2.3", False),
                        ("1.2.3.4.5", False), ("a.b.c.d", False), ("1.2.3.4:1400", False), ("", False)):
            self.assertEqual(self.lib.sp_is_ip(s.encode()), want, s)

    def test_device_text(self):
        b = self.buf("Café — “Hi” \U0001F3B5 日本 ok")
        self.lib.sp_device_text(b)
        self.assertEqual(b.value.decode(), "Café — “Hi”   ok")


class Rules(unittest.TestCase):
    """What sonos_direct.c and the Music worker must keep to (General Firmware, 11 Dec)."""
    SD = (FW / "sonos_direct.c").read_text()
    MU = (FW / "music.c").read_text()

    def test_buffers_in_psram(self):
        for b in ("s_rx", "s_tx", "s_args", "s_meta"):
            self.assertRegex(self.SD, rf"{b} = heap_caps_malloc\([A-Z_]+, MALLOC_CAP_SPIRAM\)")
        self.assertIn("sonos_direct (extram_bss)", (FW / "extram.lf").read_text())
        self.assertIn("heap_caps_malloc(MBUF, MALLOC_CAP_SPIRAM)", self.MU)
        self.assertNotRegex(self.SD, r"\bmalloc\(|calloc\(")

    def test_heap_floor(self):
        self.assertIn("heap_caps_get_free_size(MALLOC_CAP_INTERNAL)", self.SD)
        i = self.SD.index("static bool soap(")
        self.assertIn("sd_heap_ok()", self.SD[i:i + 400])
        self.assertRegex(self.SD, r"#define HEAP_FLOOR \(\d+ \* 1024\)")

    def test_one_socket_short_timeouts(self):
        self.assertEqual(self.SD.count("esp_http_client_init("), 1)
        self.assertIn(".keep_alive_enable = true", self.SD)
        for t in re.findall(r"soap\([^;]*?, (\d+)\)", self.SD):
            self.assertLessEqual(int(t), 3000)

    def test_quiet_speakers_never_hold_the_app_up(self):
        # speakers that don't answer: the Mac's way for a while, a few tries per refresh, no error shown
        self.assertIn("if (now_ms() < s_quiet_until) return false;", self.SD)
        self.assertIn("tries < MAX_TRIES", self.SD)
        self.assertIn("return s_nz > 0 && now_ms() >= s_quiet_until;", self.SD)
        i = self.SD.index("int sd_summary(")
        self.assertIn("return -1;", self.SD[i:i + 1500])   # the worker then asks the Mac

    def test_only_known_speakers(self):
        i = self.SD.index("static bool soap(")
        self.assertIn("known_ip(ip)", self.SD[i:i + 300])
        self.assertIn('"http://%s:1400%s", ip, svc->path', self.SD)   # never a URL from metadata
        self.assertIn("sp_is_ip(ip)", self.SD[self.SD.index("static void add_host"):])

    def test_no_addresses_in_logs(self):
        for line in re.findall(r"ESP_LOG[IWE]\(TAG,.*", self.SD):
            self.assertNotRegex(line, r"\bip\b|s_hosts\[|->ip", line)

    def test_mac_off_falls_back(self):
        i = self.MU.index("static void worker(")
        w = self.MU[i:self.MU.index("if (!s_open) continue;", i)]
        self.assertIn("direct_state(buf)", w)
        self.assertIn("recents_from_card(buf)", w)        # the list from the card with the Mac off
        self.assertIn("s_d->rec_never = true", w)          # nothing anywhere: "Needs your Mac"
        self.assertIn("sd_play(uri, meta)", w)             # a Recent entry plays without the Mac
        self.assertIn("Needs your Mac", self.MU)
        self.assertIn("sd_any_playing()", w)               # the wake check, direct

    def test_card_writes_are_puffs_files(self):
        self.assertIn('STORAGE_ROOT "/puffs/music.json"', self.SD)
        self.assertIn('STORAGE_ROOT "/puffs/music_recents.json"', self.MU)


if __name__ == "__main__":
    unittest.main()
