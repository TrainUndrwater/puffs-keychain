"""Messages, last rows first (27 Dec: the first open read the whole history and made all 49 rows mid-slide, rows at
733 ms and the slide at 10.9 fps). At boot only the newest exchanges' words are read (text, a few KB, no rows); the
first open makes just those, a screenful; once the sheet has settled the older ones are read and put above them a
few rows a tick, never under a finger, the rows on screen kept where they are. The open line says when rows showed."""
import pathlib
import re
import subprocess
import tempfile
import unittest

import lvgl_host as H

FW = H.FW
NAV = (FW / "nav.c").read_text()


def body(start):
    i = NAV.index(start)
    return NAV[i:NAV.index("\n}\n", i)]


def decl(start):   # its whole line
    i = NAV.index(start)
    return NAV[i:NAV.index("\n", i) + 1]


CHAT_EX_T = decl("typedef struct { time_t t; char *you, *claude, *card; long at; } chat_ex_t;")
S_CF = "#define EXT_RAM_BSS_ATTR\n" + NAV[NAV.index("static EXT_RAM_BSS_ATTR chat_ex_t s_cf_ex[CHAT_MAX];"):NAV.index("} s_cf;") + len("} s_cf;")] + "\n"


# ---------------------------------------------------------------- the file's exchanges (plain C)
PARSE = r"""#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#define CHAT_EX_SCAN 64
""" + CHAT_EX_T + H.func(NAV, "static void chat_unescape(char *s)") + H.func(NAV, "static int chat_parse(char *buf, size_t n, bool cut, chat_ex_t *out, int max)") + r"""
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    static char buf[200000];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    chat_ex_t ex[64];
    int k = chat_parse(buf, n, atoi(argv[2]), ex, atoi(argv[3]));
    for (int i = 0; i < k; i++) {
        for (char *c = ex[i].claude; *c; c++) if (*c == '\n') *c = '~';   // one line each
        printf("%lld|%s|%s|%s|%ld\n", (long long)ex[i].t, ex[i].you, ex[i].claude, ex[i].card ? ex[i].card : "-", ex[i].at);
    }
    return 0;
}
"""


class Parse(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = pathlib.Path(tempfile.mkdtemp())
        (cls.d / "p.c").write_text(PARSE)
        subprocess.run(["cc", "-O1", "-w", "-o", str(cls.d / "p"), str(cls.d / "p.c")], check=True)

    def parse(self, text, cut=0, mx=20):
        (self.d / "f").write_bytes(text.encode())
        out = subprocess.run([str(self.d / "p"), str(self.d / "f"), str(cut), str(mx)], check=True,
                             capture_output=True, text=True).stdout
        return [l.split("|") for l in out.splitlines()]

    def test_exchanges_oldest_first_unescaped(self):
        f = "T 100\nY hi\nC hello\\nthere\nT 200\nY weather\nC sunny\nW {\"a\":1}\n"
        self.assertEqual(self.parse(f), [["100", "hi", "hello~there", "-", "0"],
                                         ["200", "weather", "sunny", '{"a":1}', str(f.index("T 200"))]])

    def test_newest_max_kept(self):
        f = "".join(f"T {i}\nY q{i}\nC a{i}\n" for i in range(10))
        self.assertEqual([e[0] for e in self.parse(f, mx=3)], ["7", "8", "9"])

    def test_cut_first_skipped(self):
        f = "C tail of an older one\nT 5\nY q\nC a\nT 6\nY r\nC b\n"
        self.assertEqual([e[0] for e in self.parse(f, cut=1)], ["6"])   # (as before: the first start may be cut)
        self.assertEqual([e[0] for e in self.parse(f, cut=0)], ["5", "6"])

    def test_broken_exchange_skipped_and_empty(self):
        self.assertEqual([e[0] for e in self.parse("T 1\nY only you\nT 2\nY q\nC a\n")], ["2"])
        self.assertEqual(self.parse(""), [])

    def test_ends_at_a_start(self):   # the older part ends where the newest begin: its last exchange is whole
        f = "T 1\nY q\nC a\nT 2\nY r\nC b\n"
        self.assertEqual(self.parse(f), self.parse(f + "T 3\nY s\nC c\n")[:2])


# ---------------------------------------------------------------- older rows above, nothing on screen moves
FILL = r"""#include "lvgl.h"
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#define CHAT_MAX 20
#define CHAT_FILL_ROWS 4
#define CHAT_CONV_GAP_MS (30 * 60 * 1000)
enum { KIND_NONE, KIND_TIME, KIND_YOU, KIND_PAL };
""" + CHAT_EX_T + S_CF + r"""
static lv_obj_t *s_chat_list;
static int s_chat_count, s_done;
static int64_t s_last_msg_ms = 1234;
static int kind_of(lv_obj_t *o) { return o ? (int)((intptr_t)lv_obj_get_user_data(o) & 0xFF) : KIND_NONE; }
static void regroup(void) {}
static void chat_pads_bottom(void) { lv_obj_update_layout(s_chat_list); }
static void chat_fill_done(void) { s_done++; s_cf.pending = false; s_cf.n = 0; }
static lv_obj_t *row(int kind, int h, time_t t)
{
    lv_obj_t *r = lv_obj_create(s_chat_list);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, 300, h);
    lv_obj_set_user_data(r, (void *)(intptr_t)(kind | (t << 8)));
    return r;
}
static int chat_ex_rows(const chat_ex_t *e, bool stamp, lv_obj_t **rows)
{
    int k = 0;
    if (stamp) rows[k++] = row(KIND_TIME, 20, e->t);
    rows[k++] = row(KIND_YOU, 50, e->t);
    rows[k++] = row(KIND_PAL, 150, e->t);
    return k;
}
""" + H.func(NAV, "static void chat_fill_some(int budget)") + r"""
static void dump(const char *w)
{
    printf("%s", w);
    for (uint32_t i = 0; i < lv_obj_get_child_count(s_chat_list); i++) {
        intptr_t u = (intptr_t)lv_obj_get_user_data(lv_obj_get_child(s_chat_list, i));
        printf(" %c%ld", "?TYP"[u & 0xFF], (long)(u >> 8));
    }
    printf("\n");
}
int main(void)
{
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    static uint8_t buf[466 * 40 * 2];
    lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    s_chat_list = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_chat_list);
    lv_obj_set_size(s_chat_list, 466, 466);
    lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(s_chat_list, LV_OBJ_FLAG_SCROLLABLE);
    // the newest three (times 10000, 10100, 20000 s), as the open makes them
    chat_ex_t nw[3] = { { 10000 }, { 10100 }, { 20000 } };
    lv_obj_t *rr[3];
    for (int i = 0; i < 3; i++) chat_ex_rows(&nw[i], i == 0 || nw[i].t - nw[i - 1].t > CHAT_CONV_GAP_MS / 1000, rr);
    s_chat_count = 3;
    s_cf.top_t = 10000;
    lv_obj_update_layout(s_chat_list);
    lv_obj_scroll_to_y(s_chat_list, LV_COORD_MAX, LV_ANIM_OFF);
    lv_obj_t *last = lv_obj_get_child(s_chat_list, lv_obj_get_child_count(s_chat_list) - 1);
    lv_obj_t *mid = lv_obj_get_child(s_chat_list, 3);
    lv_area_t a, m;
    lv_obj_get_coords(last, &a);
    lv_obj_get_coords(mid, &m);
    printf("before 0 %d %d bottom %d\n", (int)a.y1, (int)m.y1, (int)lv_obj_get_scroll_bottom(s_chat_list));
    dump("rows");
    // five older: 2000 (its own conversation), then 9000, 9500, 9600, 9900 (one with the top: its stamp moves up)
    time_t old[5] = { 2000, 9000, 9500, 9600, 9900 };
    for (int i = 0; i < 5; i++) s_cf_ex[i].t = old[i];
    s_cf.n = 5;
    s_cf.pending = true;
    int ticks = 0;
    while (s_cf.pending && ticks < 20) {
        chat_fill_some(CHAT_FILL_ROWS);
        ticks++;
        lv_obj_get_coords(last, &a);
        lv_obj_get_coords(mid, &m);
        printf("tick %d %d %d bottom %d\n", ticks, (int)a.y1, (int)m.y1, (int)lv_obj_get_scroll_bottom(s_chat_list));
    }
    dump("rows");
    printf("count %d added %d done %d last_msg %lld\n", s_chat_count, s_cf.added, s_done, (long long)s_last_msg_ms);
    return 0;
}
"""


@unittest.skipUnless(H.available(), "LVGL sources not here")
class FillKeepsTheScreen(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = H.run(FILL).splitlines()

    def test_nothing_on_screen_moves(self):
        y = [l.split()[-4:-2] for l in self.out if l.startswith(("before", "tick"))]
        self.assertGreater(len(y), 2)
        for v in y:
            self.assertEqual(v, y[0])   # the newest row and one mid-screen: same place every tick
        self.assertEqual({l.split()[-1] for l in self.out if l.startswith(("before", "tick"))}, {"0"})   # still at the end

    def test_a_few_rows_a_tick(self):
        ticks = [l for l in self.out if l.startswith("tick")]
        self.assertGreaterEqual(len(ticks), 3)   # 5 exchanges, 4 rows a tick: not all at once

    def test_rows_in_order_with_stamps_per_conversation(self):
        final = [l for l in self.out if l.startswith("rows")][-1].split()[1:]
        self.assertEqual(final, ["T2000", "Y2000", "P2000",
                                 "T9000", "Y9000", "P9000", "Y9500", "P9500", "Y9600", "P9600", "Y9900", "P9900",
                                 "Y10000", "P10000", "Y10100", "P10100",
                                 "T20000", "Y20000", "P20000"])

    def test_counts_and_last_message_time_kept(self):
        self.assertIn("count 8 added 5 done 1 last_msg 1234", self.out)


# ---------------------------------------------------------------- where it's wired
class Wired(unittest.TestCase):
    def test_boot_reads_text_only(self):
        self.assertIn("lv_timer_set_repeat_count(lv_timer_create(chat_text_boot, CHAT_TEXT_MS, NULL), 1);",
                      body("void nav_init(lv_obj_t *home)"))
        r = body("static void chat_text_read(void)")
        for no in ("lv_", "chat_row", "bubble(", "snapshot", "ui_shot"):
            self.assertNotIn(no, r)
        self.assertIn("chat_parse(buf, n, from > 0, ex, CHAT_FIRST_EX)", r)
        self.assertIn("#define CHAT_FIRST_EX   3", NAV)
        self.assertIn("if (s_chat_restored || s_ct.n || test_no_history()) return;", body("static void chat_text_boot(lv_timer_t *t)"))

    def test_open_makes_the_newest_only(self):
        r = body("static void chat_restore_once(void)\n{")
        self.assertIn("st.st_size == s_ct.size", r)   # the boot words only if the file is as it was
        self.assertIn("n = all < CHAT_FIRST_EX ? all : CHAT_FIRST_EX;", r)   # no boot words: the newest of a read now
        self.assertIn("open_log_rows(NAV_OPEN_MESSAGES);", r)
        self.assertLess(r.index("scroll_newest();"), r.index("chat_fill_arm();"))
        self.assertNotIn("for (int i = first; i < nex; i++)", r)   # no longer all of them

    def test_fill_waits_for_a_still_settled_sheet(self):
        m = body("static bool chat_fill_may(void)")
        for need in ("chat_fully_out()", "SB_MOVING(SHEET_CHAT)", "chat_finger_scroll()", "ui_glide_off(s_chat_list)",
                     "LV_INDEV_STATE_PRESSED"):
            self.assertIn(need, m)
        t = body("static void chat_fill_tick(lv_timer_t *t)")
        self.assertLess(t.index("LV_OBJ_FLAG_HIDDEN"), t.index("chat_fill_may()"))
        self.assertIn("s_cf.timer = NULL;", t)   # shut: the timer goes, the rest waits for the next open
        self.assertIn("chat_fill_arm();", body("static void apply_sheet(int which, float v)"))

    def test_freed_once(self):
        d = body("static void chat_fill_done(void)")
        self.assertIn("if (s_cf.timer) { lv_timer_delete(s_cf.timer); s_cf.timer = NULL; }", d)
        self.assertIn("heap_caps_free(s_cf.buf);\n    s_cf.buf = NULL;", d)
        self.assertIn("s_ct.mem = NULL;", body("static void chat_text_free(void)"))

    def test_edges(self):
        self.assertIn("chat_fill_done();", body("static void make_room(void)\n{"))   # the top went: no gap above it
        st = body("static void chat_scroll_test(int variant)")
        self.assertLess(st.index("chat_fill_all();"), st.index("s_st_timer = lv_timer_create"))
        self.assertIn("s_chat_count < CHAT_MAX", body("static void chat_fill_some(int budget)"))

    def test_open_line(self):
        e = body("void nav_open_log_end(int which, bool opened)")
        self.assertIn('"rows visible %d ms, "', e)
        self.assertIn('use_log("open %s: first frame %d ms, %scomplete %d ms, PSRAM %+ld KB, %s"', e)
        self.assertIn("s_open[i].rows_ms = ", body("static void open_log_cb(lv_event_t *e)"))
        self.assertIn('"messages: %d older exchanges added after the open', NAV)


if __name__ == "__main__":
    unittest.main()
