"""The calendar card's map and drive time from Mapbox (30 Dec): what is asked, what an answer has to
say, the day's limit, the PNG. Made-up places, made-up answers, no network."""
import ctypes as C
import json
import pathlib
import random
import re
import struct
import subprocess
import tempfile
import unittest
import zlib

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
TOKEN = "pk." + "Madeup0" * 6 + "." + "Fake1" * 4


class At(C.Structure):
    _fields_ = [("lat", C.c_double), ("lon", C.c_double), ("ok", C.c_bool)]


class Kit(C.Structure):
    _fields_ = [("token", C.c_char * 520), ("home", C.c_char * 161), ("v", C.c_char * 33)]


class Count(C.Structure):
    _fields_ = [("day", C.c_int32), ("n", C.c_int32)]


PNG_C = r"""
#include "png_rows.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
static uint16_t *to; static int tw;
static void row(void *c, int y, const uint16_t *r) { (void)c; memcpy(to + (size_t)y * tw, r, tw * 2); }
int decode(const uint8_t *png, size_t n, int w, int h, int piece, uint16_t *out)   // as png_rows.c, with zlib for the ROM's inflater
{
    png_t p; if (!png_open(&p, png, n, w, h)) return 0;
    to = out; tw = w; p.row = row;
    p.cur = calloc(1, p.stride); p.prev = calloc(1, p.stride); p.out = malloc(w * 2);
    uint8_t *a = p.cur, *b = p.prev, *buf = malloc(piece); const uint8_t *in; size_t k; z_stream z = { 0 }; inflateInit(&z); int st = Z_OK;
    while (st == Z_OK && !p.bad && png_next(&p, &in, &k)) {
        z.next_in = (Bytef *)in; z.avail_in = k;
        do { z.next_out = buf; z.avail_out = piece; st = inflate(&z, Z_NO_FLUSH); png_take(&p, buf, piece - z.avail_out); } while (st == Z_OK && (z.avail_in || !z.avail_out));
        if (st == Z_BUF_ERROR) st = Z_OK;
    }
    inflateEnd(&z); int ok = png_done(&p); free(a); free(b); free(buf); free(p.out); return ok;
}
"""


def png(w, h, kind, depth, rows, pal=b"", trns=b"", split=700, lace=0):
    ch = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))  # noqa: E731
    z = zlib.compress(b"".join(rows))
    return (b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, kind, 0, 0, lace)) + ch(b"tEXt", b"a\0b") + (ch(b"PLTE", pal) if pal else b"") +
            (ch(b"tRNS", trns) if trns else b"") + b"".join(ch(b"IDAT", z[i:i + split]) for i in range(0, len(z), split)) + ch(b"IEND", b""))


def filtered(row, prev, bpp, f):
    out = bytearray([f])
    for i, v in enumerate(row):
        a, b, c = row[i - bpp] if i >= bpp else 0, prev[i], prev[i - bpp] if i >= bpp else 0
        e = a + b - c
        pa, pb, pc = abs(e - a), abs(e - b), abs(e - c)
        out.append((v - [0, a, b, (a + b) // 2, a if pa <= pb and pa <= pc else b if pb <= pc else c][f]) & 255)
    return bytes(out)


def c565(r, g, b, a=255):
    r, g, b = ((v * a + 255 * (255 - a) + 127) // 255 for v in (r, g, b))
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3


def found(conf="exact", kind="address", at="[-89.6400000,39.8500000]"):
    return json.dumps({"type": "FeatureCollection", "features": [{"type": "Feature", "id": "x", "geometry": {"type": "Point", "coordinates": "AT"},
        "properties": {"feature_type": kind, "coordinates": {"longitude": 1, "latitude": 2}, "match_code": {"address_number": "matched", "confidence": conf}}}]}).replace('"AT"', at).encode()


class Maps(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "png.c").write_text(PNG_C)
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined", f"-I{FW}", "-o", str(d / "m.so"),
                        str(FW / "maps_logic.c"), str(FW / "place_logic.c"), str(FW / "png_rows_logic.c"), str(d / "png.c"), "-lz", "-lm"], check=True)
        cls.l = l = C.CDLL(str(d / "m.so"))
        for f in ("maps_kit_read", "maps_url_name", "maps_name_same", "maps_name_read", "maps_url_find", "maps_find_read", "maps_near", "maps_url_map", "maps_url_drive", "maps_drive_due", "maps_count"):
            getattr(l, f).restype = C.c_bool
        l.maps_drive_due.argtypes = [C.c_int64] * 3
        l.maps_id.argtypes = [C.c_char_p, C.c_int64, C.c_char_p]

    def url(self, f, *a, n=1400):
        o = C.create_string_buffer(n)
        return o.value.decode() if getattr(self.l, f)(o, C.c_size_t(n), *a, TOKEN.encode()) else None

    def test_the_kit(self):
        k = Kit()
        good = json.dumps({"token": TOKEN, "home": "1 Made Up St, Springfield", "v": "0123456789abcdef"}).encode()
        self.assertTrue(self.l.maps_kit_read(C.byref(k), good))
        self.assertEqual((k.token.decode(), k.home, k.v), (TOKEN, b"1 Made Up St, Springfield", b"0123456789abcdef"))
        for bad in (b"", b"{}", good.replace(b"pk.", b"sk."), good.replace(b"Fake1Fake1", b"Fake1&x=1"), good.replace(b'"v"', b'"w"')):
            self.assertFalse(self.l.maps_kit_read(C.byref(k), bad), bad)

    def test_only_an_address_is_asked_for(self):
        for a, yes in (("85 Main Street, Rivertown", 1), ("12B Oak Lane", 1), ("Lakeview Community Center", 2), ("Cafe Example, Rivertown", 2), ("", 0), ("400", 0), ("Zoom, Rivertown", 0),
                       ("Microsoft Teams, Rivertown", 0), ("Oak Room 4", 0), ("Community Center, Rivertown", 0), ("TBD later on", 0), ("Alex's House, Rivertown", 0), ("https://x.example/a b c", 0), ("a" + "@b one two", 0),
                       ("St. Example's Church, Rivertown", 2)):
            self.assertEqual(self.l.maps_ask(a.encode()), yes, a)
        u = self.url("maps_url_find", b"85 Main St #2 & Co, Rivertown\xc3\xa9", None)
        self.assertEqual(u, "https://api.mapbox.com/search/geocode/v6/forward?q=85%20Main%20St%20%232%20%26%20Co%2C%20Rivertown%C3%A9&limit=1&types=address&autocomplete=false&access_token=" + TOKEN)
        self.assertIn("&proximity=-89.60000,39.80000&", self.url("maps_url_find", b"85 Main St", C.byref(At(39.8, -89.6, True))))
        self.assertIsNone(self.url("maps_url_find", b"85 Main St", None, n=120))       # too long is no request, never half of one

    def test_only_a_sure_place(self):
        at = At()
        for conf in ("exact", "high"):
            self.assertTrue(self.l.maps_find_read(found(conf), C.byref(at)))
            self.assertEqual((at.lat, at.lon), (39.85, -89.64))
        self.assertTrue(self.l.maps_find_read(found(at="[ -89.64 , 39.85 ]"), C.byref(at)))
        for no in (found("medium"), found("low"), found(kind="street"), found(kind="place"), b'{"type":"FeatureCollection","features":[]}', b"", b"<html>", found()[:120], found(at="[0,0]"), found(at="[500,3]"),
                   b'{"features":[{"geometry":{"coordinates":[', found(at='["a",1]')):
            self.assertFalse(self.l.maps_find_read(no, C.byref(at)), no)
            self.assertFalse(at.ok)

    def test_a_fair_one(self):   # 31 Dec: medium counts when number and street are the asked ones (and, in mapbox.c, it is near home)
        at = At()
        self.l.maps_find_fair.restype = C.c_bool
        both = found("medium").replace(b'"address_number": "matched"', b'"address_number": "matched", "street": "matched"')
        self.assertTrue(self.l.maps_find_fair(both, C.byref(at)))
        for no in (found("medium"), both.replace(b"medium", b"low"), both.replace(b'"street": "matched"', b'"street": "unmatched"'), both.replace(b'"address_number": "matched"', b'"address_number": "plausible"')):
            self.assertFalse(self.l.maps_find_fair(no, C.byref(at)), no)
        self.assertRegex(read("mapbox.c"), r"!maps_find_fair\(text, &at\) \|\| !maps_near\(")

    def test_the_same_name(self):
        for a, g, yes in (("Lakeview Community Center", "Lakeview Community Center", 1), ("The Example's Café, Rivertown", "Examples Cafe", 1), ("Lakeview Community Ctr", "LAKEVIEW COMMUNITY CENTRE", 1),
                          ("Lincoln Elementary School", "Lincoln High School", 0), ("Lakeview Community Center", "Lakeview Dental", 0), ("Evergreen Park", "Evergreen Park Apartments", 0),
                          ("Lincoln Elementary", "Lincoln Elementary School", 1), ("Oak Park 2", "Oak Park 3", 0), ("Made Up", "", 0)):
            self.assertEqual(self.l.maps_name_same(a.encode(), g.encode()), bool(yes), (a, g))

    def test_a_place_by_name(self):
        home, near, far = At(39.8, -89.6, True), [-89.64, 39.85], [-120.0, 39.85]
        def f(name="Lakeview Community Center", at=near, kind="poi", city="Rivertown", flip=False):
            o = {"type": "Feature", "geometry": {"coordinates": at, "type": "Point"}, "properties": {"name": name, "mapbox_id": "x", "feature_type": kind,
                 "context": {"place": {"name": "Not the name"}}, "full_address": f"1 Any St, {city}, Illinois 62000, United States", "metadata": {"name": "] } trap \\"}}}
            return dict(reversed(o.items())) if flip else o
        def r(*fs, ask=b"Lakeview Community Center", h=home, cut=None):
            a = At()
            ok = self.l.maps_name_read(json.dumps({"type": "FeatureCollection", "features": list(fs), "attribution": "x"}).encode()[:cut], ask, C.byref(h), C.byref(a))
            self.assertEqual(ok, a.ok)
            return (a.lon, a.lat) if ok else None
        self.assertEqual(r(f()), tuple(near))
        self.assertEqual(r(f(flip=True)), tuple(near))
        self.assertEqual(r(f("Another Place", [-89.7, 39.9]), f()), tuple(near))      # not the first, but the one
        self.assertEqual(r(f(), f(at=[-89.641, 39.851])), tuple(near))                # the same place twice
        self.assertIsNone(r(f(), f(at=[-89.8, 40.0])))                                # two of that name: which one?
        self.assertEqual(r(f(), f(at=far)), tuple(near))
        for no in ((f(at=far),), (f(kind="address"),), (f("Lakeview Dental"),), ()):
            self.assertIsNone(r(*no))
        self.assertIsNone(r(f(), h=At()))
        self.assertEqual(r(f(), ask=b"Lakeview Community Center, Rivertown"), tuple(near))
        self.assertIsNone(r(f(city="Hilltown"), ask=b"Lakeview Community Center, Rivertown"))
        for cut in range(5, 330, 7):
            self.assertIsNone(r(f(), cut=cut))
        u = self.url("maps_url_name", b"Lakeview Community Center", C.byref(home))
        self.assertEqual(u, "https://api.mapbox.com/search/searchbox/v1/forward?q=Lakeview%20Community%20Center&limit=5&types=poi&exclude_fields=photos,reviews&proximity=-89.60000,39.80000&access_token=" + TOKEN)
        self.assertIsNone(self.url("maps_url_name", b"Lakeview Community Center", C.byref(At())))

    def test_near(self):
        a, b = At(39.85, -89.64, True), At(40.2, -89.53, True)
        self.assertTrue(self.l.maps_near(C.byref(a), C.byref(b), 120))
        self.assertFalse(self.l.maps_near(C.byref(a), C.byref(At(45.5, -89.8, True)), 120))
        self.assertFalse(self.l.maps_near(C.byref(a), C.byref(At()), 120))             # home not known: not sure

    def test_the_map(self):
        u = self.url("maps_url_map", C.byref(At(39.85, -89.64, True)))
        self.assertEqual(u, "https://api.mapbox.com/styles/v1/mapbox/streets-v12/static/pin-s+C23127(-89.64000,39.85000)/-89.64000,39.85000,14/464x464?attribution=false&logo=false&access_token=" + TOKEN)
        self.assertEqual(read("place_logic.h").count(r'"\xC2\xA9 Mapbox \xC2\xA9 OpenStreetMap"'), 1)   # the makers are named by Puffs: the round glass cuts the picture's own corners
        self.assertIsNone(self.url("maps_url_map", C.byref(At())))

    def test_the_drive(self):
        u = self.url("maps_url_drive", C.byref(At(39.8, -89.6, True)), C.byref(At(39.85, -89.64, True)), C.c_int64(1798660800))
        self.assertEqual(u, "https://api.mapbox.com/directions/v5/mapbox/driving/-89.60000,39.80000;-89.64000,39.85000?arrive_by=2026-12-30T20:00:00Z&overview=false&steps=false&notifications=none&access_token=" + TOKEN)
        r = lambda s, code="Ok": json.dumps({"routes": [{"weight": 1, "duration": s, "distance": 5, "legs": [{"duration": s}]}] if s else [], "code": code}).encode()  # noqa: E731
        d = self.l.maps_drive_read
        self.assertEqual([d(x) for x in (r(1320), r(1321.5), r(0), r(1320, "NoRoute"), b"", b"{}", r(1e9))], [22, 23, 0, 0, 0, 0, 0])

    def test_when_the_drive(self):
        due, s = self.l.maps_drive_due, 10**6
        self.assertTrue(due(s - 80000, s, 0))                         # once with the map
        self.assertFalse(due(s - 40000, s, s - 80000))
        self.assertTrue(due(s - 7000, s, s - 80000))                  # two hours before
        self.assertFalse(due(s - 6500, s, s - 7000))
        self.assertTrue(due(s - 6100, s, s - 7000))
        self.assertFalse(due(s, s, s - 7000))                         # it's on

    def test_the_days_limit(self):
        c = Count()
        self.assertEqual(sum(self.l.maps_count(C.byref(c), 2026363, 60) for _ in range(500)), 60)
        self.assertTrue(self.l.maps_count(C.byref(c), 2026364, 60))
        self.assertEqual([self.l.maps_say(s) for s in (200, 401, 403, 429, 500, 0, 404)], [0, 2, 2, 2, 1, 1, 1])

    def test_the_pictures_name(self):
        o = [C.create_string_buffer(12) for _ in range(3)]
        for b, (t, a) in zip(o, ((1, b"85 Main St"), (2, b"85 Main St"), (1, b"86 Main St"))):
            self.l.maps_id(b, t, a)
            self.assertRegex(b.value.decode(), r"^m[0-9a-f]{10}$")
            self.assertTrue(C.CDLL(self.l._name).place_id_ok(b.value) & 1)
        self.assertEqual(len({b.value for b in o}), 3)

    # ---- the PNG
    def decode(self, data, w, h, piece=4096):
        out = (C.c_uint16 * (w * h))()
        return list(out) if self.l.decode(data, C.c_size_t(len(data)), w, h, piece, out) else None

    def test_every_kind_and_filter(self):
        rnd, w, h = random.Random(5), 23, 17
        for kind, ch in ((0, 1), (2, 3), (3, 1), (4, 2), (6, 4)):
            pal = bytes(rnd.randrange(256) for _ in range(768))
            tr = bytes(rnd.randrange(256) for _ in range(40))
            raw = [bytes(rnd.randrange(256) for _ in range(w * ch)) for _ in range(h)]
            rows = [filtered(r, raw[y - 1] if y else bytes(w * ch), ch, y % 5) for y, r in enumerate(raw)]
            want = []
            for r in raw:
                for x in range(w):
                    q = r[x * ch:x * ch + ch]
                    want.append(c565(q[0], q[0], q[0]) if kind == 0 else c565(*q) if kind in (2, 6) else c565(q[0], q[0], q[0], q[1]) if kind == 4 else
                                c565(*pal[q[0] * 3:q[0] * 3 + 3], tr[q[0]] if q[0] < 40 else 255))
            for piece, split in ((1, 7), (100, 10**6), (32768, 700)):
                self.assertEqual(self.decode(png(w, h, kind, 8, rows, pal if kind == 3 else b"", tr if kind == 3 else b"", split), w, h, piece), want, (kind, piece))
        four = [bytes([0, 0x12, 0x30]) for _ in range(2)]
        self.assertEqual(self.decode(png(3, 2, 3, 4, four, bytes(range(48))), 3, 2), [c565(3, 4, 5), c565(6, 7, 8), c565(9, 10, 11)] * 2)

    def test_broken_ones(self):
        rows = [b"\0" + bytes(30)] * 8
        good = png(10, 8, 2, 8, rows)
        self.assertIsNotNone(self.decode(good, 10, 8))
        self.assertIsNone(self.decode(good, 10, 9))
        self.assertIsNone(self.decode(png(10, 8, 2, 8, rows, lace=1), 10, 8))
        self.assertIsNone(self.decode(png(10, 8, 2, 8, [b"\x07" + bytes(30)] * 8), 10, 8))
        self.assertIsNone(self.decode(png(10, 8, 3, 8, [b"\0" + bytes(10)] * 8), 10, 8))   # colours by number and no list of them
        self.assertIsNone(self.decode(png(10, 8, 2, 8, rows[:7]), 10, 8))
        for i in range(0, len(good) - 13, 3):
            self.assertIsNone(self.decode(good[:i], 10, 8), i)
        rnd = random.Random(3)
        for _ in range(3000):                                          # anything at all: never past its end (UBSan, and no crash)
            b = bytearray(good)
            for _ in range(rnd.randint(1, 6)):
                b[rnd.randrange(len(b))] = rnd.randrange(256)
            self.decode(bytes(b), 10, 8)

    def test_the_made_up_one(self):
        t = read("map_demo.h")
        b = bytes(int(x) for x in re.findall(r"\d+", t[t.index("= {"):]))
        self.assertLess(len(b), 8192)
        self.assertEqual(len(set(self.decode(b, 464, 464))) > 5, True)

    def test_quiet_private_and_in_the_build(self):
        t, m = read("mapbox.c"), read("main.c")
        self.assertIn('"mapbox.c" "maps_logic.c" "png_rows.c" "png_rows_logic.c"', read("CMakeLists.txt"))
        self.assertIn("mapbox_tick();", m)
        self.assertIn("mapbox_init();", m)
        self.assertIn("!mapbox_on()", read("mycal.c"))                 # one connection at a time
        for w in ("!talking()", "!nav_sheet_busy()", "!mycal_on()", "app_idle_ms() >= IDLE_MS", ">= RAM_FREE", ".crt_bundle_attach = esp_crt_bundle_attach", ".disable_auto_redirect = true",
                  "if (!may_ask()) return MAPS_STOP;"):
            self.assertIn(w, t)
        self.assertEqual(t.count("esp_http_client_init("), 2)          # the Mac's kit; and get(), which counts first
        self.assertNotIn("setenv", t)
        for line in t.splitlines():
            if "use_log(" in line or "ESP_LOG" in line:
                self.assertNotRegex(line.split("use_log(")[-1].split('"', 2)[-1], r"\burl|token|ask\b|home|\bat\b|lat|lon|title|text", line)
        p = read("place_card.c")
        self.assertIn("png_rows(jpg, own_n, MAPS_PIC, MAPS_PIC, ahead ? ahead_row : strip_row, &c)", p)
        self.assertIn("MALLOC_CAP_SPIRAM", read("png_rows.c"))
        self.assertNotIn("MALLOC_CAP_INTERNAL", read("png_rows.c"))

    def test_its_place_is_kept_and_it_opens_whole(self):   # 31 Dec: one picture for both; the card never moves
        p, m, c = read("place_card.c"), read("mapbox.c"), read("cam_alert.c")
        self.assertIn("if (here(j->id) || coming(j)) strlcpy(out->map", m)
        for w in ("!j->no", "atomic_load(&s_have)", "j->tries < MAPS_TRIES"):
            self.assertIn(w, m[m.index("static bool coming("):][:260])
        self.assertIn("!mapbox_has(p->map) && !mapbox_coming(p->map)) p->map[0] = 0;", p)
        self.assertIn("png_rows(jpg, own_n, MAPS_PIC, MAPS_PIC, full_row, &q)", p)
        self.assertEqual(p.count("MAPS_CREDIT"), 1)                    # the makers' names: on the card and on the full screen
        self.assertIn("lv_label_set_text(s_where, MAPS_CREDIT);\n        lv_obj_set_style_text_font(s_where, &inter_regular_15, 0);", c)   # clear of the directions button
        f = m[m.index("static void flash_tick(void)"):]
        self.assertLess(f.index("if (!atomic_load(&s_erase) && !nav_still()) return;"), f.index("nvs_open("))

    def test_why_never_where(self):
        src = (FW / "maps_logic.c").read_text()
        body = src[src.index("void maps_find_why("):]
        body = body[:body.index("\n}\n")]
        self.assertEqual(re.findall(r'after\(\w+, "(\w+)"\)', body), ["features", "feature_type", "match_code", "confidence"])   # the kind and how sure, no more
        ans = json.loads(found("low"))
        ans["features"][0]["properties"]["match_code"] = {"address_number": "unmatched", "street": "matched", "region": "inferred", "confidence": "low"}
        b = C.create_string_buffer(160)
        self.l.maps_find_why.argtypes = [C.c_char_p, C.c_char_p, C.c_size_t]
        self.l.maps_find_why(json.dumps(ans).encode(), b, 160)
        self.assertEqual(b.value.decode(), "address, low; address_number unmatched; region inferred")


if __name__ == "__main__":
    unittest.main()
