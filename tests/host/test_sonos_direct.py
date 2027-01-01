"""The keychain talks to the Sonos speakers itself (11 Dec).
sonos_parse.c is compiled here and checked against sample answers;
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
                ("ip", ctypes.c_char * 16), ("name", ctypes.c_char * 40), ("group", ctypes.c_char * 64), ("wired", ctypes.c_bool)]


# the fonts Music draws song, artist, room and Recent names with (music.c, ui_card.c's cards)
MUSIC_TEXT_FONTS = ("inter_semibold_26", "inter_regular_22", "inter_semibold_20", "inter_semibold_22",
                    "inter_semibold_24", "inter_semibold_17", "inter_regular_21", "inter_regular_23")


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

    def test_a_tv_is_in_use_only_with_a_signal(self):   # 27 Dec: music never takes a speaker off a TV that is on
        f = self.lib.sp_tv_in_use
        f.restype = ctypes.c_bool
        tv = b"x-sonos-htastream:RINC"   # as cut by sd_tv_on
        self.assertEqual([f(tv, b"33554434"), f(tv, b""), f(tv, b"0"), f(tv, b"21"), f(b"x-rincon-queue:R", b"33554434")],
                         [True, True, False, False, False])

    def test_tv_and_line_in_are_not_music(self):
        # 12 Dec: Now playing came up in bed with no music on
        f = self.lib.sp_is_music
        f.restype = ctypes.c_bool
        self.assertFalse(f(b"x-sonos-htastream:RINCON_X01400:spdif"))
        self.assertFalse(f(b"x-rincon-stream:RINCON_X01400"))
        self.assertFalse(f(b""))
        self.assertTrue(f(b"x-sonos-http:song%3a1.mp4?sid=204&sn=1"))
        self.assertTrue(f(b"x-rincon-queue:RINCON_X01400#0"))
        self.assertTrue(f(b"x-sonos-vli:RINCON_X01400:1"))   # AirPlay

    def test_direct_summary_counts_only_music(self):
        src = (FW / "sonos_direct.c").read_text()
        self.assertIn('const char *state = !sp_is_music(uri) ? "stopped"', src)
        self.assertRegex(src, r'if \(!sp_is_music\(turi\)\) \{[^\n]*\n\s+char ht\[16\] = "";\n\s+s_g\[s_ng\]\.playing = false;')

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
        self.assertEqual([z.group.decode() for z in zs[:n]][0], "RINCON_AAA01400:1")   # as Sonos' own cloud names it (sonos_find.c)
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

    def test_fault_code(self):
        out = self.buf(n=8)
        self.lib.sp_fault(b'<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>701</errorCode></UPnPError>'
                          b'</detail></s:Fault></s:Body></s:Envelope>', out, 8)
        self.assertEqual(out.value, b"701")
        self.lib.sp_fault(b"<html>500</html>", out, 8)
        self.assertEqual(out.value, b"")

    def test_queue_alt(self):
        # the link the recents logger stored for the album that failed on one speaker 11 Dec
        # (Apple Music; the account number replaced by 1 for the public repo)
        L = self.lib
        L.sp_queue_alt.restype = ctypes.c_bool
        album = b"x-rincon-cpcontainer:00040000album%3a1650183273?sid=204&flags=0&sn=1"
        meta = (FIX / "sonos_recent_album_didl.xml").read_bytes()
        u, m = self.buf(n=300), self.buf(n=2048)
        self.assertTrue(L.sp_queue_alt(album, meta, -1, 0, u, 300, m, 2048))
        self.assertEqual(u.value, b"x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=8300&sn=1")
        self.assertIn(b'item id="1004206calbum%3a1650183273"', m.value)
        self.assertIn(b"SA_RINCON52231_X_#Svc52231-0-Token", m.value)
        self.assertIn(b"object.container.album.musicAlbum", m.value)
        self.assertTrue(L.sp_queue_alt(album, meta, -1, 1, u, 300, m, 2048))
        self.assertEqual(u.value, b"x-rincon-cpcontainer:1004206calbum%3a1650183273")
        self.assertFalse(L.sp_queue_alt(album, meta, -1, 2, u, 300, m, 2048))
        self.assertTrue(L.sp_queue_alt(b"x-rincon-cpcontainer:00040000playlist%3apl.ab?sid=204&flags=0&sn=1", b"", -1, 0, u, 300, m, 2048))
        self.assertEqual(u.value, b"x-rincon-cpcontainer:1006206cplaylist%3apl.ab?sid=204&flags=8300&sn=1")
        for no in (b"x-rincon-cpcontainer:1004206calbum%3a1?sid=204",     # already queueable
                   b"x-rincon-cpcontainer:00040000album%3a1?sid=12",      # not Apple Music
                   b"x-sonosapi-stream:s1?sid=254"):
            self.assertFalse(L.sp_queue_alt(no, b"", -1, 0, u, 300, m, 2048), no)
            self.assertFalse(L.sp_queue_alt(no, b"", -1, 1, u, 300, m, 2048), no)
        # the account in use now first, then the link's own, then none
        self.assertTrue(L.sp_queue_alt(album, meta, 5, 0, u, 300, m, 2048))
        self.assertTrue(u.value.endswith(b"sn=5"))
        self.assertTrue(L.sp_queue_alt(album, meta, 5, 1, u, 300, m, 2048))
        self.assertTrue(u.value.endswith(b"sn=1"))
        self.assertTrue(L.sp_queue_alt(album, meta, 5, 2, u, 300, m, 2048))
        self.assertEqual(u.value, b"x-rincon-cpcontainer:1004206calbum%3a1650183273")
        self.assertFalse(L.sp_queue_alt(album, meta, 5, 3, u, 300, m, 2048))
        # the Mac's bridge tries the same forms in the same order
        import sys
        sys.path.insert(0, str(FW.parents[1] / "companion"))
        import puffs_sonos
        self.assertEqual([a for a, _ in puffs_sonos.queue_alts(album.decode(), meta.decode())],
                         ["x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=8300&sn=1",
                          "x-rincon-cpcontainer:1004206calbum%3a1650183273"])

    def test_recents_json_read_in_place(self):
        js = (FIX / "sonos_recents.json").read_text()
        L = self.lib
        L.sp_json_item_str.restype = ctypes.c_bool
        out = self.buf(n=2048)
        self.assertTrue(L.sp_json_item_str(js.encode(), b"r2", b"uri", out, 2048))
        self.assertEqual(out.value, b"x-rincon-cpcontainer:1006206cplaylist%3apl.b?sid=204&flags=8300&sn=1")
        self.assertTrue(L.sp_json_item_str(js.encode(), b"r2", b"meta", out, 2048))
        self.assertEqual(out.value.decode(), '<DIDL-Lite><item id="1006206cplaylist%3apl.b"><dc:title>Caf\u00e9 "B"</dc:title></item></DIDL-Lite>')
        self.assertFalse(L.sp_json_item_str(js.encode(), b"r", b"uri", out, 2048))     # "r" is not "r1"
        self.assertFalse(L.sp_json_item_str(js.encode(), b"r3", b"meta", out, 2048))   # r3 has none: not r4's
        b = self.buf(js, 8192)
        L.sp_json_drop(b, b"meta")
        L.sp_json_drop(b, b"uri")
        import json
        items = json.loads(b.value.decode())["items"]
        self.assertEqual([i["title"] for i in items], ["Album A", "List B", "Station C", "Album D"])
        self.assertTrue(all(i.get("meta", "") == "" and i["uri"] == "" for i in items))

    def test_group_replay_brings_the_rooms_back_together(self):
        src = (FW / "sonos_direct.c").read_text()
        body = src[src.index("sd_play_t sd_play(const char *uri"):]
        body = body[:body.index("\n}\n")]
        self.assertIn('strtok_r(g, "|", &sv)', body)
        self.assertIn("x-rincon:%s", body)                 # joins the leader
        self.assertNotIn("Volume", body)                   # never the volume
        self.assertLess(body.index("x-rincon:%s"), body.index("enqueue("))   # together first, then played

    def test_service_line_for_a_refused_replay(self):
        # 11 Dec: Apple Music's sign-in in Sonos had expired; the glass says so
        L = self.lib
        L.sp_service_line.restype = ctypes.c_bool
        out = self.buf(n=64)
        cases = [(b"x-rincon-cpcontainer:1004206calbum%3a1?sid=204&flags=8300&sn=1",
                  b"Apple Music didn't respond. Sign in again in the Sonos app"),
                 (b"x-rincon-cpcontainer:1006206cplaylist%3a1?sid=12&flags=8300&sn=1",
                  b"Spotify didn't respond. Sign in again in the Sonos app"),
                 (b"x-rincon-cpcontainer:x?sid=160&sn=1", b"The music service didn't respond. Sign in again in the Sonos app")]
        for uri, line in cases:
            self.assertTrue(L.sp_service_line(uri, out, 64), uri)
            self.assertEqual(out.value, line[:63])
        self.assertFalse(L.sp_service_line(b"x-sonosapi-stream:s1?sid=254&flags=8224", out, 64))   # radio
        self.assertFalse(L.sp_service_line(b"x-file-cifs://nas/a.mp3", out, 64))
        M = (FW / "music.c").read_text()
        self.assertIn("sp_service_line(s_play_uri, svc, sizeof(svc))", M)

    def test_recents_json_as_python_writes_it(self):
        # 11 Dec: the bridge's json.dumps writes "id": "x" (spaces), the reader wanted "id":"x",
        # so every Recent tap went the Mac's way
        import json
        js = json.dumps(json.loads((FIX / "sonos_recents.json").read_text()))
        self.assertIn('"id": "r2"', js)
        L = self.lib
        L.sp_json_item_str.restype = ctypes.c_bool
        out = self.buf(n=2048)
        self.assertTrue(L.sp_json_item_str(js.encode(), b"r2", b"uri", out, 2048))
        self.assertEqual(out.value, b"x-rincon-cpcontainer:1006206cplaylist%3apl.b?sid=204&flags=8300&sn=1")
        self.assertTrue(L.sp_json_item_str(js.encode(), b"r1", b"room", out, 2048))
        self.assertEqual(out.value, b"Bedroom")
        b = self.buf(js, 8192)
        L.sp_json_drop(b, b"meta")
        items = json.loads(b.value.decode())["items"]
        self.assertTrue(all(i.get("meta", "") == "" for i in items))
        self.assertEqual(items[1]["uri"], "x-rincon-cpcontainer:1006206cplaylist%3apl.b?sid=204&flags=8300&sn=1")

    def test_device_text(self):
        b = self.buf("Café — “Hi” \U0001F3B5 日本 ok")
        self.lib.sp_device_text(b)
        self.assertEqual(b.value.decode(), "Café — “Hi”   ok")

    # 27 Dec: a curly apostrophe in a title showed a box (inter_semibold_26 had ASCII only)
    TITLE = "what’s “wrong” — with… é & ’ me"

    def test_title_with_quotes_dashes_accents_and_entities(self):
        # the title as Sonos sends it: entities inside the DIDL, then the DIDL escaped again inside the SOAP answer
        didl_title = "what’s “wrong” — with… é &amp; &#8217; me &#x1F3B5;&#8224;"
        didl = f'<DIDL-Lite><item><dc:title>{didl_title}</dc:title><dc:creator>Otter Band</dc:creator></item></DIDL-Lite>'
        esc = didl.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
        resp = f"<s:Body><u:GetPositionInfoResponse><TrackMetaData>{esc}</TrackMetaData></u:GetPositionInfoResponse></s:Body>"
        got = self.text(resp, "TrackMetaData", 4096)
        self.assertEqual(got, didl)
        t, c, a, art = (self.buf(n=128) for _ in range(4))
        self.lib.sp_didl(got.encode(), t, 128, c, 128, a, 128, art, 128)
        self.lib.sp_device_text(t)   # as sonos_direct.c does before Now playing shows it
        self.assertEqual(t.value.decode(), self.TITLE + " ")   # the emoji and the dagger (no glyph) left out whole

    def test_unescape_writes_whole_utf8(self):
        for ent, ch in (("&#8217;", "’"), ("&#x2019;", "’"), ("&apos;", "'"), ("&#233;", "é"), ("&#x1F3B5;", "\U0001F3B5")):
            b = self.buf(f"a{ent}b")
            self.lib.sp_unescape(b)
            self.assertEqual(b.value.decode(), f"a{ch}b")

    def test_every_letter_kept_is_in_musics_fonts(self):
        # every code point sp_device_text lets through has a glyph in each font Music draws titles and names with
        kept = set()
        for cp in range(0x20, 0x3000):
            if 0xD800 <= cp < 0xE000:
                continue
            b = self.buf(chr(cp), 16)
            self.lib.sp_device_text(b)
            if b.value:
                kept.add(cp)
        want = set(range(0x20, 0x7F)) | (set(range(0xA0, 0x100)) - {0xAD}) | {0x2013, 0x2014, 0x2022, 0x2026} | set(range(0x2018, 0x201E))
        self.assertEqual(kept, want)
        for f in MUSIC_TEXT_FONTS:
            have = {int(h, 16) for h in re.findall(r'/\* U\+([0-9A-F]+) "', (FW / f"{f}.c").read_text())}
            self.assertEqual(sorted(kept - have), [], f)


class Rules(unittest.TestCase):
    """What sonos_direct.c and the Music worker must keep to (General Firmware, 11 Dec)."""
    SD = (FW / "sonos_direct.c").read_text()
    MU = (FW / "music.c").read_text()

    def test_buffers_in_psram(self):
        # 27 Dec: one block from PSRAM's top, taken on use (test_mem_batch2.SonosBuffersOnUse)
        self.assertIn("s_rx = b; s_tx = b + RX_CAP; s_args = s_tx + TX_CAP; s_meta = s_args + TX_CAP;", self.SD)
        self.assertIn("return psram_top_alloc(n);", self.SD)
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
        named = dict(re.findall(r"#define (\w+_MS) +(\d+)", self.SD))     # the two slow orders, only when one is given
        self.assertEqual({t for t in re.findall(r"soap\([^;]*?, ([A-Z]\w+_MS)\)", self.SD)}, {"QUEUE_ADD_MS", "HAND_OVER_MS"})
        self.assertLessEqual(int(named["HAND_OVER_MS"]), 6000)
        self.assertLessEqual(int(named["QUEUE_ADD_MS"]), 10000)

    def test_quiet_speakers_never_hold_the_app_up(self):
        # speakers that don't answer: the Mac's way for a while, a few tries per refresh, no error shown
        self.assertIn("if (now_ms() < s_quiet_until) return false;", self.SD)
        self.assertIn("tries < MAX_TRIES", self.SD)
        self.assertIn("return s_nz > 0 && now_ms() >= s_quiet_until;", self.SD)
        i = self.SD.index("int sd_summary(")
        self.assertIn("return -1;", self.SD[i:i + 1500])   # the worker then asks the Mac

    def test_closed_connection_gets_a_fresh_one(self):
        # 11 Dec: every second request "no answer": the speaker had closed the kept-open socket
        i = self.SD.index("static bool soap(")
        body = self.SD[i:self.SD.index("\n}\n", i)]
        self.assertIn("attempt < 2", body)
        self.assertIn("esp_http_client_close(s_http);   // drop the dead socket", body)
        self.assertIn("now_ms() - t0 > 400) break;", body)   # a timeout isn't sent twice (no double Next)

    def test_only_known_speakers(self):
        i = self.SD.index("static bool soap(")
        self.assertIn("known_ip(ip)", self.SD[i:i + 300])
        self.assertIn('"http://%s:1400%s", ip, svc->path', self.SD)   # never a URL from metadata
        self.assertIn("sp_is_ip(ip)", self.SD[self.SD.index("static void add_host"):])

    def test_no_addresses_in_logs(self):
        for line in re.findall(r"ESP_LOG[IWE]\(TAG,.*", self.SD):
            self.assertNotRegex(line, r"\bip\b|s_hosts\[|->ip", line)

    def test_replay_adds_before_clearing(self):
        i = self.SD.index("sd_play_t sd_play(const char *uri")
        body = self.SD[i:self.SD.index("\n}\n", i)]
        named = [l for l in self.SD.splitlines() if "RemoveAllTracksFromQueue" in l]
        self.assertEqual(len(named), 1)                       # soap's look before the silent test's own command: compared with, never sent from here
        self.assertIn('!strcmp(action, "RemoveAllTracksFromQueue")', named[0])
        self.assertLess(body.index("enqueue(c, uri"), body.index("play_queue(c, first)"))
        self.assertNotIn("RemoveTrackRangeFromQueue", body)   # (play_queue's)
        self.assertIn("sp_queue_alt(uri, meta, s_apple_sn, k,", body)

    def test_play_recovers_when_nothing_is_loaded(self):
        i = self.SD.index("static bool play_group(")
        body = self.SD[i:self.SD.index("\n}\n", i)]
        self.assertIn("queue_length(c) > 0", body)
        self.assertIn("x-rincon-queue:%s#0", body)
        self.assertIn("s_empty = true", body)
        self.assertIn('snprintf(s_err, sizeof(s_err), "701")', body)   # 10:06: counted as "no answer" and sent to the Mac
        self.assertIn("play_group(c)", self.SD[self.SD.index("bool sd_act("):])
        w = self.MU[self.MU.index("case J_ACT:"):self.MU.index("case J_AGAIN:")]
        self.assertIn("sd_nothing_loaded()", w)
        self.assertIn("speakers directly", w)            # each control says which way it went
        self.assertIn("through the Mac", w)

    def test_queue_and_play_use_the_groups_as_they_are_now(self):
        # 11 Dec: rooms grouped in the Sonos app; only a group's leader takes queue calls
        i = self.SD.index("sd_play_t sd_play(const char *uri")
        self.assertIn("sd_refresh(true)", self.SD[i:i + 400])
        self.assertIn('sd_refresh(!strcmp(a, "play") || !strcmp(a, "pause"))', self.SD)
        for fn in ("static int enqueue(", "static bool play_group(", "sd_play_t sd_play(const char *uri"):
            j = self.SD.index(fn)
            body = self.SD[j:self.SD.index("\n}\n", j)]
            self.assertNotIn("z->ip", body, fn)   # always the leader's address (c->ip), never the room's own

    def test_refusals_logged_with_their_code(self):
        self.assertIn("sp_fault(s_rx, s_err", self.SD)
        self.assertIn('music_log("%s: a speaker said no (UPnP %.8s)"', self.SD)

    def test_psram_budget(self):
        # 11 Dec: 2 KB of PSRAM left with Music open; keep these small
        caps = {k: eval(v) for k, v in re.findall(r"#define (RX_CAP|TX_CAP|META_CAP)\s+\(([^)]*)\)", self.SD)}
        self.assertLessEqual(caps["RX_CAP"] + 2 * caps["TX_CAP"] + caps["META_CAP"], 48 * 1024)
        self.assertIn("#define MBUF (32 * 1024)", self.MU)
        self.assertIn("heap_caps_malloc(n, MALLOC_CAP_SPIRAM)", self.MU)   # the Recent copy: its own size
        self.assertNotIn("cJSON_Parse(s_rec_json)", self.MU)              # read in place, not built

    def test_mac_off_falls_back(self):
        i = self.MU.index("static void worker(")
        w = self.MU[i:self.MU.index("if (!s_open || (!app_screen_awake()", i)]
        self.assertIn("direct_state(buf)", w)
        self.assertIn("recents_from_card(buf)", w)        # the list from the card with the Mac off
        self.assertIn("s_d->rec_never = true", w)          # nothing anywhere: "Needs your Mac"
        self.assertIn("sd_play(s_play_uri, s_play_meta, where, NULL)", self.MU)   # a Recent entry plays without the Mac, in the chosen room
        self.assertIn("sd_play(s_play_uri, s_play_meta, s_play_room, s_play_group)", self.MU)   # no room known: where it played
        self.assertIn("Needs your Mac", self.MU)
        self.assertIn("sd_any_playing()", w)               # the wake check, direct

    def test_card_writes_are_puffs_files(self):
        self.assertIn('STORAGE_ROOT "/puffs/music.json"', self.SD)
        self.assertIn('STORAGE_ROOT "/puffs/music_recents.json"', self.MU)


if __name__ == "__main__":
    unittest.main()


class TicksFollowRealGroups(unittest.TestCase):
    """11 Dec: ticking a room grouped it in Sonos, but the keychain's tick didn't
    move. Sonos reports the new grouping a moment late; the toggle now reads it again until
    the room shows where it went."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "sp.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", "-o", str(so),
                        str(FW / "sonos_parse.c")], check=True)
        cls.f = ctypes.CDLL(str(so)).sd_group_settled
        cls.f.restype = ctypes.c_bool
        cls.f.argtypes = [ctypes.c_bool, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_join_settles_once_in_the_music_group(self):
        self.assertFalse(self.f(True, b"RINCON_MOVE", b"RINCON_MOVE", b"RINCON_OFFICE"))
        self.assertTrue(self.f(True, b"RINCON_OFFICE", b"RINCON_MOVE", b"RINCON_OFFICE"))

    def test_leave_settles_once_alone(self):
        self.assertFalse(self.f(False, b"RINCON_OFFICE", b"RINCON_MOVE", b"RINCON_OFFICE"))
        self.assertTrue(self.f(False, b"RINCON_MOVE", b"RINCON_MOVE", b"RINCON_OFFICE"))

    def test_unticking_the_leader_of_office_plus_4(self):
        # Office leads Office +4; unticking Office: Office leads itself even in stale reads, so it
        # also waits until the room the keychain moved to (Bedroom) no longer follows Office
        L = ctypes.CDLL(str(Path(self.tmp.name) / "sp.so"))
        L.sd_follows.restype = ctypes.c_bool
        L.sd_follows.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        def settled(office_coord, bedroom_coord):
            return self.f(False, office_coord, b"RINCON_OFFICE", b"RINCON_OFFICE") and \
                not L.sd_follows(bedroom_coord, b"RINCON_OFFICE")
        self.assertFalse(settled(b"RINCON_OFFICE", b"RINCON_OFFICE"))   # stale: Bedroom still follows Office
        self.assertTrue(settled(b"RINCON_OFFICE", b"RINCON_BEDROOM"))   # reported: Bedroom leads the rest
        src = (FW / "sonos_direct.c").read_text()
        body = src[src.index("bool sd_room_in"):src.index("// AddURIToQueue for one link")]
        self.assertIn("(joining || !mine || !sd_follows(mine->coord, zu))", body)

    def test_toggle_waits_for_the_new_grouping(self):
        src = (FW / "sonos_direct.c").read_text()
        body = src[src.index("bool sd_room_in"):src.index("// AddURIToQueue for one link")]
        self.assertIn("sd_group_settled(joining", body)
        self.assertIn("vTaskDelay(pdMS_TO_TICKS(250))", body)
        self.assertIn("t < 8", body)   # ~2 s at most


class VolumeCap(unittest.TestCase):
    """15 Dec: Sonos volume has a limit.. Every volume the keychain sends is
    clamped right before the speaker call; the sliders' full travel is 0-25%."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "vc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "sonos_parse.c"), str(FW / "music_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_clamp(self):
        c = self.L.sp_vol_clamp
        self.assertEqual([c(v, 0) for v in (-5, 0, 12, 25, 30, 50, 100)], [0, 0, 12, 25, 30, 45, 45])   # 45%: the Mac-off path's "50" sends 45
        self.assertEqual(c(30, 18), 18)                # a room's lower limit
        self.assertEqual(c(70, 60), 60)                # a room's own, up to the ceiling
        self.assertEqual(c(90, 99), 60)                # never past SONOS_VOL_CEIL
        self.assertEqual(self.L.sp_vol_cap(0), 45)
        h = (FW / "sonos_parse.h").read_text()
        self.assertIn("#define SONOS_VOL_MAX  45", h)
        self.assertIn("#define SONOS_VOL_CEIL 60", h)

    def test_room_limits(self):   # 45 for every room, one room of its own up to 60 (made-up names)
        L = self.L
        L.sp_caps_set.argtypes = [ctypes.c_char_p]
        L.sp_room_cap.argtypes = [ctypes.c_char_p]
        L.sp_caps_set.restype = ctypes.c_bool
        try:
            self.assertEqual(L.sp_room_cap(b"Den"), 45)                       # none given: the default
            self.assertTrue(L.sp_caps_set(b"45;Den=60;Attic=20"))
            self.assertEqual([L.sp_room_cap(n) for n in (b"Den", b"den", b"Attic", b"Hall", None)], [60, 60, 20, 45, 45])
            self.assertFalse(L.sp_caps_set(b"junk"))                          # not a limits line: kept as it was
            self.assertEqual(L.sp_room_cap(b"Den"), 60)
            self.assertTrue(L.sp_caps_set(b"30;Den=99;Bad=0;=50"))
            self.assertEqual([L.sp_room_cap(n) for n in (b"Den", b"Bad", b"Hall")], [60, 30, 30])   # ceiling; nonsense ignored
            self.assertTrue(L.sp_caps_set(b"45"))
            self.assertEqual(L.sp_room_cap(b"Den"), 45)                       # taken off the Mac's config: gone
        finally:
            L.sp_caps_set(b"45")

    def test_one_room_above_its_limit(self):   # set higher in the Sonos app: quieter from there, never up (as vol_from)
        f = self.L.sp_vol_from
        self.assertEqual([f(64, 70, 45), f(80, 70, 45), f(80, 30, 45), f(40, 70, 45), f(80, 0, 45)], [64, 70, 45, 40, 45])
        self.assertIn("v = v > sp_vol_cap(cap) ? sp_vol_from(v, volume_of(z->ip), cap) : sp_vol_clamp(v, cap);",
                      (FW / "sonos_direct.c").read_text())

    def test_group_plan(self):   # each speaker keeps its own limit in a group; as the bridge's vol_plan
        import random
        I = ctypes.c_int * 16
        def plan(cur, caps, t):
            out = I()
            self.L.sp_vol_plan(I(*cur), I(*caps), len(cur), t, out)
            return list(out)[:len(cur)]
        self.assertEqual(plan([20, 30], [45, 45], 45), [45, 45])
        self.assertEqual(plan([20, 30], [60, 45], 60), [60, 45])   # a 60 room beside a 45: each to its own top
        self.assertEqual(plan([10, 55], [45, 45], 40), [25, 55])   # above its limit (the Sonos app): louder leaves it
        self.assertEqual(plan([60, 45], [60, 45], 10), [17, 3])
        self.assertEqual(plan([3, 50], [45, 45], 0), [0, 0])
        import sys
        sys.path.insert(0, str(FW.parents[1] / "companion"))
        try:
            import puffs_sonos as ps
        except Exception:
            ps = None
        rnd = random.Random(5)
        for _ in range(1500):
            n = rnd.randint(2, 6)
            cur = [rnd.randint(0, 70) for _ in range(n)]
            caps = [rnd.choice((45, 60, 15)) for _ in range(n)]
            t = rnd.randint(0, 60)
            got = plan(cur, caps, t)
            for a, b, c in zip(cur, got, caps):
                self.assertGreaterEqual(b, 0)
                if b > a:
                    self.assertLessEqual(b, c)
            if ps:
                self.assertEqual(got, ps.vol_plan(cur, caps, t))          # Puffs and the Mac agree

    def share(self, base, t, came=-1, caps=None, still=()):   # by Puffs, and the Mac says the same
        import sys
        sys.path.insert(0, str(FW.parents[1] / "companion"))
        import puffs_sonos as ps
        n = len(base)
        caps, out, mute = caps or [45] * n, (ctypes.c_int * 16)(), [i in still for i in range(n)]
        self.L.sp_vol_group((ctypes.c_int * 16)(*[-1 if b is None else b for b in base]), (ctypes.c_bool * 16)(*mute), (ctypes.c_int * 16)(*caps), n, t, came, out)
        got = [None if v < 0 else v for v in list(out)[:n]]
        self.assertEqual(got, ps.vol_group(list(base), mute, caps, t, came), (base, t, came, caps, still))
        return got

    def test_a_group_in_proportion(self):   # 30 Dec: 37 to 7 left two of five rooms at 0
        P, five = self.share, [40, 37, 35, 30, 28]
        self.assertEqual(P(five, 7), [8, 8, 7, 6, 6])
        self.assertEqual(P(five, 7, 37), [8, 8, 7, 6, 6])
        self.assertEqual(P([40, 3, 1], 2), [5, 1, 1])               # never 0 by its share
        self.assertEqual(P(five, 0), [0] * 5)                       # but with all of them
        self.assertEqual(P([20, 30], 35), [28, 42])
        self.assertEqual(P([10, 30, 0], 20), [15, 44, 0])           # one at 0 stays
        self.assertEqual(P([20, 30], 35, still=(0,)), [20, 42])     # and one muted
        self.assertEqual(P([30, 30], 10, still=(0,)), [30, 10])
        self.assertEqual(P([0, 0], 6), [6, 6])                      # all at 0: they come back
        self.assertEqual(P([0, 20], 14, still=(1,)), [4, 20])       # up by the 4 asked for
        self.assertEqual(P([0, 60], 34, still=(1,), caps=[45, 60]), [4, 60])   # never to where a loud muted one is
        self.assertEqual(P([0, 60], 20, still=(1,), caps=[45, 60]), [0, 60])
        self.assertEqual(P([2, 0, 0, 0, 0], 6), [14, 0, 0, 0, 0])   # the only one heard: twice what was asked for at most
        self.assertEqual(P([2, 0, 0, 0, 0], 1), [4, 0, 0, 0, 0])
        self.assertEqual(P([1, 45], 24), [2, 45])                   # a quiet one beside one at its limit
        self.assertEqual(P([10, 10], 35, 30), [15, 15])             # shown at 30, at 10 by now: 5 up from there
        self.assertEqual(P([10], 35, 30), [15])
        self.assertEqual(P([0, 0], 35, 30), [5, 5])
        self.assertEqual(P([10, 10], 25, 30), [10, 10])
        self.assertEqual(P([5, 35], 35, 20, caps=[60, 60]), [9, 50])   # no room more than 15 up in a drag
        self.assertEqual(P([20, 20], 45), [45, 45])                 # asked for by its number: as far as the group goes
        self.assertEqual(P([20, 55], 45), [24, 55])                 # above its limit (the Sonos app): louder leaves it
        self.assertEqual(P([45, 3], 25), [45, 4])                   # never stuck
        self.assertEqual(P([20, None, 40], 15), [10, None, 20])     # no answer: left alone
        self.assertEqual(P([40, 40], 35, 36), [35, 35])
        self.assertEqual(P([20, 20], 30, 40), [20, 20])             # turned down is never louder

    def test_a_group_in_proportion_any_way(self):
        import random
        rnd = random.Random(8)
        for _ in range(4000):
            n = rnd.randint(2, 6)
            base = [rnd.choice((None, 0, rnd.randint(1, 70), rnd.randint(1, 45), rnd.randint(1, 45))) for _ in range(n)]
            caps, still = [rnd.choice((45, 60, 15)) for _ in range(n)], [i for i in range(n) if rnd.random() < .15]
            known = [b for b in base if b is not None]
            if not known:
                continue
            came = (2 * sum(known) + len(known)) // (2 * len(known))
            t = rnd.randint(0, min(60, came + 15))
            got = self.share(base, t, came, caps, still)
            heard = [i for i, b in enumerate(base) if b and i not in still]
            for i, (a, b) in enumerate(zip(base, got)):
                if a is None or not heard:
                    continue
                if not a or i in still:
                    self.assertEqual(a, b)
                    continue
                self.assertEqual(b == 0, t == 0 and came != 0)
                self.assertLessEqual(b - a, max(0, min(15, 2 * (t - came))))
                self.assertTrue(b <= a or b <= caps[i])
                self.assertTrue(t <= came or b >= a)
                self.assertTrue(t > came or b <= a)

    def test_every_speaker_call_clamps(self):
        d = (FW / "sonos_direct.c").read_text()
        self.assertEqual(d.count('"SetVolume"'), 4)
        b = d[d.index("static bool join_level("):]                               # a room that joins: the group's, within its own
        b = b[:b.index("\n}\n")]
        self.assertLess(b.index("want = sp_vol_clamp(want, sp_room_cap(z->name));"), b.index("level_set(z->ip, want)"))
        for f in ("bool sd_room_in(", "sd_bring_t sd_bring("):
            j = d[d.index(f):]
            j = j[:j.index("\n}\n")]
            self.assertLess(j.index("!join_level(z, c, &had)"), j.index('"SetAVTransportURI"'))
        for f in ("sd_form_t sd_form(", "int sd_join_step(", "static bool lead_ready("):   # new music starts as it did (test_join_at_level.py)
            j = d[d.index(f):]
            self.assertNotIn("join_level", j[:j.index("\n}\n")])
        self.assertEqual(d.count("s_level = goes_on && plays[l] && !music_test_mine();"), 1)
        self.assertEqual(d.count("if (s_level && !m->was_in && !mate_level(m)) break;"), 1)
        self.assertIn("s_unsure, !s_new_music && !for_test(), tv, sizeof(tv));", (FW / "music.c").read_text())
        self.assertNotIn('"SetGroupVolume"', d)   # it scales every member: one could pass its own limit
        sv = d[d.index("static bool set_volume("):]
        sv = sv[:sv.index("\n}\n")]
        self.assertIn("v = sp_vol_clamp(v, group_cap(z));", sv)                  # the group: its loudest-allowed
        self.assertIn("return vol_rooms(idx, n, v, 0, g, from, &silent);", sv)   # then each member within its own
        r = d[d.index("static bool vol_rooms("):d.index("bool sd_vol_rooms(")]
        self.assertLess(r.index("caps[k] = sp_room_cap(m->name);"), r.index('"SetVolume"'))
        self.assertIn("v = v > sp_vol_cap(cap) ? sp_vol_from(v, volume_of(z->ip), cap) : sp_vol_clamp(v, cap);", sv)   # one room: its own
        s = d[d.index("bool sd_svol("):]
        s = s[:s.index("\n}\n")]
        self.assertIn("v = v > sp_vol_cap(cap) ? sp_vol_from(v, volume_of(m->ip), cap) : sp_vol_clamp(v, cap);", s)
        self.assertIn('jki(&b, "volume_max", group_cap(z));', d)
        self.assertIn('jki(&b, "max", sp_room_cap(s_z[i].name));', d)
        m = (FW / "music.c").read_text()
        b = m[m.index("static void send_volume(const char *room, int v, int from, unsigned drag)"):]
        self.assertIn("v = *room ? sp_vol_clamp(v, sp_room_cap(room)) : sp_vol_clamp(v, s_vol_cap);", b[:b.index("\n}\n")])
        self.assertIn('if (cJSON_IsNumber(JS(j, "volume_max"))) s_vol_cap = JS(j, "volume_max")->valueint;', m)
        self.assertIn('nvs_set_str(h, CAPS_NVS_KEY, s_caps_line);', m)          # kept for the Mac-off way
        self.assertIn('nvs_get_str(h, CAPS_NVS_KEY, s_caps_line, &len) != ESP_OK || !sp_caps_set(s_caps_line)', m)

    def test_curve_scaled_to_the_cap(self):
        f, g = self.L.music_pos_to_vol_cap, self.L.music_vol_to_pos_cap
        self.assertEqual([f(p, 25) for p in (0, 50, 100)], [0, 5, 25])     # the same shape: the knee at a fifth
        vols = [f(p, 25) for p in range(101)]
        self.assertEqual(vols, sorted(vols))
        for v in range(26):
            self.assertEqual(f(g(v, 25), 25), v)                           # every step reachable
        self.assertEqual(g(60, 25), 100)                                    # above the cap: the fill full
        self.assertEqual([f(p, 100) for p in (0, 50, 100)], [0, 20, 100])  # the old curve, unchanged
        self.assertEqual(self.L.music_pos_to_vol(50), 20)
        self.assertEqual(f(100, self.L.sp_vol_cap(0)), 45)                  # the slider's full travel: 45%
        self.assertEqual(f(100, self.L.sp_vol_cap(60)), 60)                 # a room of its own: 60%

    def test_above_the_cap_is_shown_not_changed(self):
        m = (FW / "music.c").read_text()
        self.assertIn("v = vol < 0 ? 0 : vol > cap ? cap : vol;", (FW / "speaker_tiles_logic.h").read_text())   # its tile: full past the cap
        self.assertIn('lv_snprintf(b, sizeof(b), "%d%%", v);', (FW / "speaker_tiles.c").read_text())   # the real %
        self.assertIn("if (d->begin > d->cap && (pos >= 100 || want > d->begin)) want = d->begin;", (FW / "music_logic.c").read_text())
        self.assertIn("if (v == sent || !free_now || now_ms() - at < RING_SEND_MS) return;", m)
        self.assertIn("if (n || v != from) {", m)              # a touch sends nothing
