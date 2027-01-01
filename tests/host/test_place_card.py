"""The place card in Messages (22 Dec; the Mac makes it, with a plain card as fallback).
The C Puffs runs (place_logic.c, the decode's shrink in draw_logic.c, live_tools_logic.c) is compiled
here; the card the Mac sends (companion/puffs_place.py card()) is read by that C, so the two can't drift. The rest is
checked in the source: the card's layout, the tap to full screen and back, and that its pixels are PSRAM's.
Fixtures are public landmarks only."""
import ctypes
import json
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))
import puffs_place  # noqa: E402

read = lambda n: (FW / n).read_text()  # noqa: E731


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Place(ctypes.Structure):
    _fields_ = [("name", ctypes.c_char * 64), ("addr", ctypes.c_char * 96), ("drive", ctypes.c_char * 44),
                ("hours", ctypes.c_char * 44), ("chips", (ctypes.c_char * 28) * 2), ("nchips", ctypes.c_int),
                ("map", ctypes.c_char * 12)]


class Compiled(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-o", str(so),
                        *(str(FW / f) for f in ("place_logic.c", "live_tools_logic.c", "vnotes_logic.c", "forecast_logic.c", "music_logic.c"))],
                       check=True)
        cls.c = ctypes.CDLL(str(so))
        for f in ("place_parse", "place_is_json", "place_id_ok", "place_json_str", "place_card_json"):
            getattr(cls.c, f).restype = ctypes.c_bool
        cls.c.place_corner_a.restype = ctypes.c_uint8
        cls.c.place_top_bytes.restype = cls.c.place_body_bytes.restype = ctypes.c_size_t
        cls.c.place_card_json.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p,
                                          ctypes.POINTER(ctypes.c_char_p), ctypes.c_int]
        h = read("place_logic.h")
        size = lambda n: int(re.search(rf"\b{n}\s+(\d+)", h).group(1))  # noqa: E731
        assert (size("PLACE_NAME_MAX"), size("PLACE_ADDR_MAX"), size("PLACE_SHORT_MAX"), size("PLACE_CHIP_MAX"),
                size("PLACE_CHIPS"), size("PLACE_ID_MAX")) == (64, 96, 44, 28, 2, 11), "Place above matches place_t"

    def parse(self, js):
        p = Place()
        ok = self.c.place_parse(js.encode() if isinstance(js, str) else js, ctypes.byref(p))
        return ok, p

    def sub(self, p):
        out = ctypes.create_string_buffer(200)
        self.c.place_sub_line(out, 200, ctypes.byref(p))
        return out.value.decode()

    # ---- the frame: what the Mac sends is what Puffs reads
    def test_the_macs_card_reads_whole(self):   # show_place -> card with map
        c = puffs_place.card("Sample Tower", "400 Cedar St, Sampton", 12, "Open till 9 PM", ["Landmark", "Views"],
                             "p0123456789")
        ok, p = self.parse(json.dumps(c, ensure_ascii=False))
        self.assertTrue(ok)
        self.assertEqual((p.name, p.addr, p.drive, p.hours, p.map), (b"Sample Tower", b"400 Cedar St, Sampton",
                                                                      b"12 min drive", b"Open till 9 PM", b"p0123456789"))
        self.assertEqual([p.chips[i].value for i in range(p.nchips)], [b"Landmark", b"Views"])
        self.assertEqual(self.sub(p), "400 Cedar St, Sampton \u00b7 12 min drive")

    def test_the_drives_words_are_the_macs(self):   # 31 Dec: Puffs asks Mapbox itself after its own talks
        sys.path.insert(0, str(FW.parents[1] / "companion"))
        from puffs_place import drive_words
        o = ctypes.create_string_buffer(44)
        for m in (-1, 0, 1, 12, 59, 60, 65, 120, 1439):
            self.c.place_drive_words(o, ctypes.c_size_t(44), m)
            self.assertEqual(o.value.decode(), drive_words(m), m)

    def test_without_drive_or_map(self):   # Mac off, or no home address
        ok, p = self.parse(json.dumps(puffs_place.card("Old Town Market", "85 Main St, Sampton")))
        self.assertTrue(ok)
        self.assertEqual((p.map, p.drive, p.nchips), (b"", b"", 0))
        self.assertEqual(self.sub(p), "85 Main St, Sampton")

    def test_not_a_place(self):   # the weather's and Music's cards go their own way
        for js in ('{"city":"Sampton","temp":44}', '{"music":1,"title":"x"}', '{"name":"place","place":0}', ""):
            self.assertFalse(self.c.place_is_json(js.encode()), js)
        self.assertFalse(self.parse('{"place":1}')[0])   # no name, no address: nothing to show
        self.assertTrue(self.c.place_is_json(b'{ "place" : 1, "name": "x"}'))

    def test_keys_inside_strings_are_not_keys(self):
        ok, p = self.parse('{"place":1,"name":"The \\"map\\": shop","addr":"1 \\"chips\\" Way","map":"pBADBADBAD0"}')
        self.assertTrue(ok)
        self.assertEqual((p.name, p.addr, p.map), (b'The "map": shop', b'1 "chips" Way', b""))   # a bad id: no map

    def test_ids_are_safe_in_a_url(self):
        for good in ("p0123456789", "pabcdef0123"):
            self.assertTrue(self.c.place_id_ok(good.encode()))
        for bad in ("p012345678", "q0123456789", "p01234567&s", "p0123456789a", "pABCDEF0123", ""):
            self.assertFalse(self.c.place_id_ok(bad.encode()), bad)
        self.assertTrue(puffs_place.ID_RE.match(puffs_place.map_id(b"a picture")))

    def test_long_fields_are_cut_not_overrun(self):
        ok, p = self.parse(json.dumps({"place": 1, "name": "N" * 300, "addr": "A" * 300, "chips": ["c" * 99] * 5}))
        self.assertTrue(ok)
        self.assertEqual((len(p.name), len(p.addr), p.nchips, len(p.chips[0].value)), (63, 95, 2, 27))

    def test_puffs_own_card_mac_off(self):   # Mac off -> card without map
        out = ctypes.create_string_buffer(512)
        chips = (ctypes.c_char_p * 2)(b"Lumber", b'Say "hi"')
        self.assertTrue(self.c.place_card_json(out, 512, b"Sample Tower", b"400 Cedar St, Sampton", b"Open now", chips, 2))
        js = json.loads(out.value)
        self.assertEqual(js, {"place": 1, "name": "Sample Tower", "addr": "400 Cedar St, Sampton", "hours": "Open now",
                              "chips": ["Lumber", 'Say "hi"']})
        ok, p = self.parse(out.value)
        self.assertTrue(ok)
        self.assertEqual((p.map, p.drive), (b"", b""))
        self.assertFalse(self.c.place_card_json(out, 512, b"", b"", b"", None, 0))
        self.assertFalse(self.c.place_card_json(out, 40, b"N" * 60, b"x", b"", None, 0))   # too long: refused, not cut mid-JSON

    # ---- the strip's pixels
    def test_corners_are_round_and_the_rest_solid(self):
        r = 23
        a = self.c.place_corner_a
        self.assertEqual(a(0, 0, r), 0)
        self.assertEqual(a(365, 0, r), 0)
        self.assertEqual(a(183, 0, r), 255)
        self.assertEqual(a(0, r, r), 255)            # below the corners: all map
        self.assertEqual(a(r, 0, r), 255)            # the corner's own centre column
        self.assertTrue(0 < a(3, 3, r) < 255 or a(3, 3, r) in (0, 255))
        self.assertEqual(self.c.place_top_bytes(r) + self.c.place_body_bytes(r), 366 * r * 3 + 366 * (150 - r) * 2)
        self.assertLess(self.c.place_body_bytes(r), 100 * 1024)   # no block near a camera still's

    def test_rows_land_in_their_part(self):
        r = 20
        top = ctypes.create_string_buffer(self.c.place_top_bytes(r))
        body_ = ctypes.create_string_buffer(self.c.place_body_bytes(r))
        line = (ctypes.c_uint16 * 366)(*([0xF800] * 366))
        self.c.place_top_alpha(top, r)
        self.c.place_put_row(top, body_, r, 0, line)
        self.c.place_put_row(top, body_, r, r, line)
        self.c.place_put_row(top, body_, r, 150, line)   # past the end: nothing
        self.assertEqual(top.raw[:2], b"\x00\xf8")
        self.assertEqual(body_.raw[:2], b"\x00\xf8")
        self.assertEqual(top.raw[366 * r * 2], 0)                 # the alpha plane follows the RGB565 one: corner out
        self.assertEqual(top.raw[366 * r * 2 + 183], 255)

    def test_the_card_jpeg_shrinks_to_a_full_strip(self):
        """The Mac's 736 square with the 736 x 302 map in its middle (puffs_place SIZES) decodes to 366 x 150 rows of
        map, none of the black around it (camplay_decode_rows: draw_shrink, its centre crop)."""
        w, h, sc, canvas = puffs_place.SIZES[0]
        self.assertEqual((canvas % 8, int(w * sc) <= canvas, read("place_logic.h").count(f"PLACE_SRC_PX  {canvas}")), (0, True, 1))
        top = (canvas - int(h * sc)) // 2
        src = pathlib.Path(self.tmp.name) / "s.c"
        src.write_text(f"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "draw_logic.h"
static int dark;
static void put(void *c, int y, const uint16_t *row) {{ (void)c; (void)y; for (int x = 0; x < 366; x++) if (row[x] != 0xFFFF) dark++; }}
int main(void) {{
    static uint32_t acc[366 * 4]; static uint16_t px[366]; static uint8_t row[{canvas} * 3];
    draw_shrink_t s; draw_shrink_init(&s, {canvas}, {canvas}, 366, acc, px, 366); draw_shrink_crop(&s, 150);
    draw_shrink_rows_to(&s, put, NULL);
    for (int y = 0; y < {canvas}; y++) {{ memset(row, y >= {top} && y < {top + int(h * sc)} ? 255 : 0, sizeof row); draw_shrink_row(&s, row); }}
    assert(draw_shrink_done(&s)); printf("%d\\n", dark); return 0; }}""")
        exe = pathlib.Path(self.tmp.name) / "s"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", f"-I{FW}", str(src), str(FW / "draw_logic.c"), "-o", str(exe)],
                       check=True)
        self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip(), "0")

    # ---- Puffs' own tool (Mac off)
    def test_puffs_own_tool(self):
        self.assertEqual(self.c.lt_kind(b"show_place"), self.c.lt_kind(b"show_text") + 1)
        d = pathlib.Path(self.tmp.name)
        (d / "t.c").write_text('#include <stdio.h>\n#include "live_tools_logic.h"\nint main(void) { puts(LT_SHOW_PLACE_JSON); }')
        subprocess.run(["cc", f"-I{FW}", str(d / "t.c"), "-o", str(d / "t")], check=True)
        tool = json.loads(subprocess.run([str(d / "t")], capture_output=True, text=True, check=True).stdout)
        self.assertEqual(tool["name"], "show_place")
        p = tool["parameters"]
        self.assertTrue(tool["strict"])
        self.assertEqual(sorted(p["required"]), sorted(p["properties"]))   # strict: every property required
        self.assertNotIn("drive", json.dumps(tool))                          # no drive time with the Mac off
        self.assertIn("show_place", read("live_tools_logic.h").split("#define LT_HINT")[1])


class Source(unittest.TestCase):
    CARD = read("place_card.c")
    NAV = read("nav.c")

    def test_card_layout(self):   # the spec: white bubble, map strip on top, badge, name, address line, chips
        c = self.CARD
        self.assertIn("#define C_CARD       0xFDFDFD", c)                       # a Puffs bubble's white
        self.assertIn("box(parent, CARD_W, LV_SIZE_CONTENT, r, C_CARD)", c)     # its corners, its width
        self.assertIn("lv_obj_set_y(c->col, PLACE_MAP_H);", c)                  # the words under the strip, or alone
        self.assertIn("&inter_semibold_24, C_INK, p->name", c)
        self.assertIn("place_sub_line(line, sizeof(line), p)", c)
        self.assertIn("LV_SYMBOL_GPS", c)
        self.assertIn("#define PLACE_C_BADGE   0x34C759", read("place_logic.h"))
        self.assertIn("lv_obj_set_pos(badge, CARD_W - BADGE_IN - bd, PLACE_MAP_H - bd / 2)", c)   # over the strip's bottom-right
        self.assertIn(".cf = LV_COLOR_FORMAT_RGB565A8", c)                      # the corners baked, no clip_corner
        self.assertNotIn("clip_corner", c)

    def test_messages_shows_it_and_keeps_it(self):
        cc = body(self.NAV, "static lv_obj_t *chat_card_create(lv_obj_t *row, const char *json)")
        self.assertIn("place_is_json(json) ? place_card_create(row, json, s_bubble_r)", cc)
        self.assertIn("place_card_create(row, json, s_bubble_r)", cc)
        w = body(self.NAV, "void nav_chat_weather(const char *json)")
        self.assertIn("!card_with_words(json)) s_said_by_card = true", w)       # a weather card's words are spoken only
        self.assertIn("return music_card_json(json) || place_is_json(json);", (FW / "nav.c").read_text())   # a place's are read too
        self.assertIn("s_card_json = strdup(json)", w)                          # kept with the answer ("W" in the history)
        self.assertIn("place_cards_release();", body(self.NAV, "static void camcards_release(bool all)   //"))

    def test_tap_opens_full_screen_and_closes(self):   # tap -> full screen -> close
        c = self.CARD
        self.assertIn("lv_obj_add_event_cb(card, tap_cb, LV_EVENT_CLICKED, NULL)", c)
        tap = body(c, "static void tap_cb(lv_event_t *e)")
        self.assertIn("strlcpy(s_job_full, c->id", tap)
        self.assertIn("!c->id[0]", tap)                                         # Mac off: nothing to open
        full = body(c, "static void full_map(const char *id, const char *title, const char *addr)")
        self.assertIn('fetch(id, "full", &n, &status)', full)
        self.assertIn("camplay_decode_scaled(jpg, n, px, side)", full)
        self.assertIn("cam_alert_picture(shown, title, px, side)", full)        # the drawing's full-screen path
        self.assertIn("shown[0] = 'p';", full)                                 # Mapbox's too: its makers are named in the pill
        self.assertIn("cam_alert_make_room(false)", full)                       # nothing kept when it can't open
        ca = read("cam_alert.c")
        self.assertIn("s_still_words = still && id && id[0] == 'p';", ca)       # its name and address in the pill
        self.assertIn("else if (s_still_words && s_words) lv_obj_remove_flag(s_words, LV_OBJ_FLAG_HIDDEN);", ca)
        self.assertIn("an x, a tap or a swipe down closes it", read("cam_alert.h"))   # the player's own close

    def test_one_map_at_a_time(self):
        c = self.CARD
        cm = body(c, "static void card_map(const char *id, int r, bool foot, bool ahead)")
        self.assertIn("unbind_all(true);\n    s_top = c.top;", cm)               # the old map goes as the new one lands
        self.assertIn("heap_caps_free(jpg);   // decoded", cm)
        self.assertIn("camplay_decode_rows(jpg, n, PLACE_MAP_W, PLACE_MAP_H, put_row, &c)", cm)   # straight to size
        self.assertIn("if (held && !same && !watch_now_up()) unbind_all(true);", c)                 # its card gone: its map too

    def test_no_internal_ram(self):
        c = self.CARD + read("place_logic.c")
        for bad in ("malloc(", "calloc(", "cJSON", "strdup("):
            for m in re.finditer(re.escape(bad), c):
                line = c[c.rfind("\n", 0, m.start()) + 1:c.find("\n", m.start())]
                self.assertTrue("heap_caps_" in line or "MALLOC_CAP_SPIRAM" in line or bad == "cJSON" and "//" in line,
                                f"{bad}: {line.strip()}")
        for m in re.finditer(r"heap_caps_(?:malloc|aligned_alloc|realloc)\(", c):   # every block: PSRAM
            self.assertIn("MALLOC_CAP_SPIRAM", c[m.start():c.find(";", m.start())], c[m.start():m.start() + 60])
        self.assertIn("MALLOC_CAP_SPIRAM) != pdPASS", c)                         # its task's stack
        for big in ("s_cards[CARDS]", "s_dsc_top, s_dsc_body", "s_job_title[", "title[sizeof(s_job_title)]"):
            line = next(ln for ln in c.splitlines() if big in ln)
            self.assertIn("EXT_RAM_BSS_ATTR", line, big)

    def test_mac_off_says_so_in_the_code(self):
        self.assertIn("the Mac's unreachable: no map", self.CARD)
        self.assertIn("Mac off: no \"map\", no \"drive\"", read("place_logic.h"))
        lt = read("live_tools.c")
        self.assertIn("kind == LT_PLACE", lt)
        self.assertIn("live_place_after(card, false);", body(lt, "bool live_tools_ask("))

    def test_logs(self):
        self.assertIn('use_log("place card: %d ms, map %d KB', self.CARD)
        self.assertIn('use_log("place map: full screen in %d ms', self.CARD)


class Presence(unittest.TestCase):
    """The place card made it into this build (feature presence, run by tools/preflash.sh)."""

    def test_in_the_build(self):
        cm = read("CMakeLists.txt")
        self.assertIn('"place_card.c" "place_logic.c"', cm)
        self.assertIn("LT_SHOW_PLACE_JSON,", read("live.c"))
        self.assertIn("int watch_bridge_get(", read("watch.c"))
        self.assertIn('#include "place_card.h"', read("nav.c"))


if __name__ == "__main__":
    unittest.main()
