"""The calendar card in Messages (30 Dec): its words for every moment, and the real card on real LVGL.
Made-up events only."""
import ctypes
import datetime as dt
import json
import os
import pathlib
import subprocess
import tempfile
import time
import unittest

import lvgl_host as H

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
T = lambda *a: int(dt.datetime(2026, *a).timestamp())  # noqa: E731


class Ev(ctypes.Structure):
    _fields_ = [("title", ctypes.c_char * 48), ("start", ctypes.c_int64), ("end", ctypes.c_int64)]


class More(ctypes.Structure):
    _fields_ = [("title", ctypes.c_char * 64), ("place", ctypes.c_char * 64), ("street", ctypes.c_char * 64), ("notes", ctypes.c_char * 256),
                ("map", ctypes.c_char * 12), ("addr", ctypes.c_char * 96), ("drive_min", ctypes.c_int)]


class Words(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        so = f"{cls.dir.name}/e.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-o", so, FW / "event_logic.c", FW / "place_logic.c"], check=True)
        cls.c = ctypes.CDLL(so)
        cls.c.event_when.argtypes = [ctypes.c_int64] * 3 + [ctypes.c_char_p, ctypes.c_size_t]
        cls.c.event_chips.argtypes = [ctypes.c_int64] * 3 + [ctypes.c_int, ctypes.c_char * 64]
        cls.c.event_card_json.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(Ev), ctypes.POINTER(More), ctypes.c_int64, ctypes.c_bool]
        cls.c.event_card_json.restype = ctypes.c_bool

    def when(self, a, b, now):
        o = ctypes.create_string_buffer(48)
        self.c.event_when(a, b, now, o, 48)
        return o.value.decode()

    def chips(self, a, b, now, d):
        o = (ctypes.c_char * 64)()
        n = self.c.event_chips(a, b, now, d, o)
        return [bytes(o)[i * 32:].split(b"\0")[0].decode() for i in range(n)]

    def card(self, now=T(6, 1, 9, 0), mac=True, **k):
        e, m = Ev(b"A made-up game", T(6, 1, 13, 30), T(6, 1, 16, 30)), More(**k)
        o = ctypes.create_string_buffer(1400)
        self.assertTrue(self.c.event_card_json(o, 1400, e, m, now, mac))
        return json.loads(o.value)

    def test_when(self):
        w = self.when
        self.assertEqual(w(T(6, 2, 13, 30), T(6, 2, 16, 30), T(6, 1, 19)), "Tomorrow, 1:30 to 4:30 PM")
        self.assertEqual(w(T(6, 1, 13, 30), T(6, 1, 16, 30), T(6, 1, 9)), "Today, 1:30 to 4:30 PM")
        self.assertEqual(w(T(6, 1, 11, 30), T(6, 1, 13), T(6, 1, 9)), "Today, 11:30 AM to 1 PM")       # across noon
        self.assertEqual(w(T(6, 1, 22), T(6, 2, 1), T(6, 1, 9)), "Today, 10 PM to 1 AM")               # across midnight
        self.assertEqual(w(T(6, 1, 22), T(6, 2, 0), T(6, 1, 9)), "Today, 10 PM to 12 AM")
        self.assertEqual(w(T(6, 1, 10), T(6, 1, 12), T(6, 1, 9)), "Today, 10 AM to 12 PM")
        self.assertEqual(w(T(6, 1, 13, 30), T(6, 1, 16, 30), T(6, 1, 13, 30)), "Now, ends 4:30 PM")
        self.assertEqual(w(T(6, 1, 8), T(6, 3, 17), T(6, 1, 9)), "Now, ends Wed 5 PM")
        self.assertEqual(w(T(12, 31, 23), T(12, 31, 23, 59), T(12, 30, 19)), "Tomorrow, 11 to 11:59 PM")
        self.assertEqual(w(int(dt.datetime(2027, 1, 1, 9).timestamp()), int(dt.datetime(2027, 1, 1, 11).timestamp()), T(12, 31, 19)), "Tomorrow, 9 to 11 AM")
        self.assertEqual(w(T(3, 8, 9), T(3, 8, 11), T(3, 7, 23, 45)), "Tomorrow, 9 to 11 AM")          # the clocks change that night

    def test_chips(self):
        a, b, c = T(6, 1, 13, 30), T(6, 1, 16, 30), self.chips
        self.assertEqual(c(a, b, T(6, 1, 9), 22), ["22 min drive", "Leave by 1:08"])
        self.assertEqual(c(a, b, T(6, 1, 13, 8), 22), ["22 min drive", "Leave by 1:08"])
        self.assertEqual(c(a, b, T(6, 1, 13, 9), 22), ["22 min drive"])                                # past: not said
        self.assertEqual(c(a, b, T(6, 1, 15, 20), 22), ["22 min drive", "1 h 10 min left"])
        self.assertEqual(c(a, b, T(6, 1, 16, 0), 0), ["30 min left"])
        self.assertEqual(c(a, b, T(6, 1, 9), 0), [])
        self.assertEqual(c(a, b, T(6, 1, 9), 65), ["1 h 5 min drive", "Leave by 12:25"])

    def test_only_what_there_is(self):
        self.assertEqual(self.card(), {"event": 1, "when": "Today, 1:30 to 4:30 PM", "title": "A made-up game"})
        full = dict(title=b'The "long" title', place=b"Made-Up Pool", street=b"400 Example St", notes=b"a \\ b", map=b"p0123456789", addr=b"400 Example St, Sampton", drive_min=22)
        c = self.card(**full)
        self.assertEqual((c["title"], c["notes"], c["map"], c["addr"], c["chips"]), ('The "long" title', "a \\ b", "p0123456789", "400 Example St, Sampton", ["22 min drive", "Leave by 1:08"]))
        off = self.card(mac=False, **full)                                                             # Mac off: words only
        self.assertFalse({"map", "addr"} & set(off))
        self.assertNotIn("map", self.card(map=b"../../etc/x"))
        most = {k: b'"' * (n - 1) for k, n in (("title", 64), ("place", 64), ("street", 64), ("addr", 96))}
        self.assertEqual(len(self.card(map=b"p0123456789", notes=b"n" * 255, **most)["title"]), 63)    # the longest there is fits

    def test_over_is_no_card(self):
        o = ctypes.create_string_buffer(1400)
        self.assertFalse(self.c.event_card_json(o, 1400, Ev(b"x", T(6, 1, 9), T(6, 1, 11)), None, T(6, 1, 11), True))


HEAD = r"""
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "event_logic.h"
#include "maps_logic.h"
#include "mapbox_logo.h"
LV_FONT_DECLARE(inter_semibold_17); LV_FONT_DECLARE(inter_semibold_20); LV_FONT_DECLARE(inter_bold_26); LV_FONT_DECLARE(inter_regular_19); LV_FONT_DECLARE(inter_regular_15);
#define CARD_W PLACE_MAP_W
#define C_CARD 0xFDFDFD
#define C_INK 0
#define CARDS 12
#define LOOK_MS 400
#define EV_R 28
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define use_log(...) ((void)0)
static size_t cpy(char *d, const char *s, size_t n) { snprintf(d, n, "%s", s); return 0; }
#define strlcpy cpy
void lv_image_cache_drop(const void *);
bool watch_now_up(void) { return false; }
static bool mapbox_has(const char *id) { return id[1] != 'f'; }
static bool mapbox_coming(const char *id) { (void)id; return false; }
"""
MAIN = r"""
static uint16_t fb[466 * 700]; static uint8_t buf[466 * 700 * 2];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++, p += w * 2) memcpy(fb + y * 466 + a->x1, p, w * 2); lv_display_flush_ready(d); }
int main(int c, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 700); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_obj_t *scr = lv_screen_active(); lv_obj_set_style_bg_color(scr, lv_color_hex(0x5A4A58), 0);
    for (int i = 2; i < c; i++) {
        lv_obj_clean(scr); lv_obj_t *o = event_card_create(scr, v[i]);
        if (!o) { printf("none\n"); continue; }
        lv_obj_set_pos(o, 50, 20); lv_obj_update_layout(scr);
        const int h = lv_obj_get_height(o); card_t *k = find_card(o);
        if (k->id[0]) {   // a picture as the task would make it, row by row
            uint8_t *t = malloc(place_top_bytes(EV_R)), *b = malloc(place_body_bytes(EV_R)); uint16_t line[PLACE_MAP_W];
            place_foot_alpha(t, EV_R, PLACE_FOOT);
            for (int y = 0; y < PLACE_MAP_H; y++) { for (int x = 0; x < PLACE_MAP_W; x++) line[x] = lv_color_to_u16(lv_color_make(y, 200 - y, 120)); place_put_foot_row(t, b, EV_R, y, line); }
            s_top = t; s_body = b; s_pic_r = EV_R; strcpy(s_pic_id, k->id); bind_pic();
        }
        lv_obj_invalidate(scr); lv_refr_now(NULL); lv_obj_update_layout(scr);
        lv_obj_t *col = lv_obj_get_child(o, 0); int low = 0; for (uint32_t j = 0; j < lv_obj_get_child_count(col); j++) { lv_area_t a; lv_obj_get_coords(lv_obj_get_child(col, j), &a); if (a.y2 > low) low = a.y2; }
        printf("%d x %d words end %d map at %d tap %d corner %d inside %d seam %d %d same %d\n", (int)lv_obj_get_width(o), h, low - 19, k->hit ? (int)lv_obj_get_y(k->hit) : -1, k->hit && lv_obj_has_flag(k->hit, LV_OBJ_FLAG_CLICKABLE) && !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE),
               fb[(20 + h - 1) * 466 + 50] == fb[0], fb[(20 + h - 30) * 466 + 51] != fb[0], fb[(20 + h - EV_R - 1) * 466 + 200], fb[(20 + h - EV_R) * 466 + 200], h == (int)lv_obj_get_height(o));
        if (*v[1]) { char q[300]; snprintf(q, sizeof q, "%s/%d.565", v[1], i - 2); FILE *f = fopen(q, "wb"); fwrite(fb, 1, sizeof fb, f); fclose(f); }
        lv_obj_delete(o); printf("left %d\n", s_cards[(s_ncards - 1) % CARDS].card != NULL);
    }
    return 0;
}
"""


class Card(unittest.TestCase):
    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_drawn(self):
        c = read("place_card.c")
        part = lambda a, b: c[c.index(a):c.index(b)]  # noqa: E731
        src = HEAD + part("typedef struct {\n    lv_obj_t *card", "// ---- the task's jobs").replace("static EXT_RAM_BSS_ATTR", "static") + H.func(c, "static card_t *find_card(") + "\n" + \
            part("// display lock held: the strip's pictures off", "void place_cards_release(void) {") + "static void look_cb(lv_timer_t *t) {}\nstatic void tap_cb(lv_event_t *e) {}\n" + \
            part("static void delete_cb(", "static void place_strip(card_t *c)   //").replace("lv_timer_delete(s_look)", "lv_timer_delete(s_look)") + c[c.index("// ---- the calendar card"):] + MAIN
        base = {"event": 1, "when": "Tomorrow, 11:30 AM to 12:30 PM", "title": "A made-up game"}
        J = lambda **k: json.dumps(dict(base, **k), separators=(",", ":"))  # noqa: E731
        cards = [J(), J(where="Room 4"), J(notes="Bring a towel."),
                 J(where="Made-Up Pool", street="400 Example St, Springfield", chips=["22 min drive", "Leave by 11:08"], notes="long words " * 23, map="p0123456789", addr="x",
                   title="A made-up title so long that it needs two lines and more"),
                 J(where="Made-Up Pool", chips=["22 min drive"], map="m0123456789"), J(where="Made-Up Pool", map="mf123456789"),
                 '{"place":1,"name":"x"}']
        out = H.run(src, FW / "event_logic.c", FW / "place_logic.c", FW / "inter_semibold_17.c", FW / "inter_semibold_20.c", FW / "inter_bold_26.c", FW / "inter_regular_19.c", FW / "inter_regular_15.c",
                    args=[os.environ.get("EVENT_OUT", ""), *cards]).splitlines()
        if os.environ.get("EVENT_OUT"):
            print("\n".join(out))
        rows = [[int(x) for x in __import__("re").findall(r"-?\d+", x)] for x in out if " x " in x]
        self.assertEqual(out[-1], "none")
        self.assertEqual(out.count("left 0"), 6)
        self.assertTrue(all(r[0] == 366 and r[-1] == 1 for r in rows), out)
        self.assertTrue(rows[0][1] < rows[1][1] < 140 and rows[0][3] == -1, out)                # nothing for what isn't there, and no gap
        for r in rows[:3]:
            self.assertEqual(r[1] - r[2], 16, out)                                              # the last words' own padding under them
        w, h, words, at, tap, corner, inside, up, down, _ = rows[3]
        self.assertEqual((h - at, tap, corner, inside), (164, 1, 1, 1), out)                    # the map at the foot, round there; only it takes the tap
        self.assertLess(words, at)
        self.assertEqual((rows[4][1] - rows[4][3], rows[4][4]), (164, 1), out)                  # Mapbox's: the same; over: words only
        self.assertEqual(rows[5][3], -1, out)
        self.assertLess(h, 515)                                                                 # every line it can have

    def test_music_never_built_on_the_loops_stack(self):   # 30 Dec: 1,000 bytes left
        f = H.func(read("nav.c"), "void nav_open_music(void)")
        self.assertIn('if (!strcmp(pcTaskGetName(NULL), "main")) {', f)
        self.assertLess(f.index("lv_async_call(open_music_cb, done)"), f.index("music_open_panel();"))

    def test_wired(self):
        n, w, nav, p = read("now.c"), read("watch.c"), read("nav.c"), read("place_card.c")
        self.assertIn("row(page, p, T_EVENT, NULL, false)", n)
        self.assertIn("two(row(page, &r, T_ALERT, NULL, false)", n)                              # a fresh alert beside it: its own tap
        self.assertIn("event_card_json(j, n, &s_due_ev, m, time(NULL), m->map[0] == 'm' || sync_connected())", n)
        for src in (n, w, p, read("event_logic.c")):                                             # nothing of an event's in a log
            for line in src.splitlines():
                if ("use_log(" in line or "ESP_LOG" in line) and ("event" in line):
                    self.assertNotRegex(line.split("use_log(")[-1].split('"', 2)[-1], r"title|place\b|street|p->when|addr", line)
        self.assertIn('"event_logic.c" "inter_bold_26.c" "inter_regular_19.c"', read("CMakeLists.txt"))
        self.assertIn("s_card_preview = true;", H.func(nav, "void nav_chat_card_now("))           # never kept in the history


if __name__ == "__main__":
    time.tzset()
    unittest.main()
