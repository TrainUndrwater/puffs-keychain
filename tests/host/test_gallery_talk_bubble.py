"""Your drawing as your own first message (29 Dec; 31 Dec: larger, with a tail, and without
a blue outline): the picture itself, 274 px, at the
right, its tail cut from it, then your words under it. nav.c's and gallery_talk.c's own functions, drawn by the firmware's LVGL."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H

FW = H.FW
NAV = (FW / "nav.c").read_text()
GT = (FW / "gallery_talk.c").read_text()


def line(start):
    i = NAV.index(start)
    return NAV[i:NAV.index("\n", i) + 1]


def cut(s, a, b):
    i = s.index(a)
    return s[i:s.index(b, i)]


PRACTICE = r'''
#define CAMCARDS 8
static struct { char id[24]; lv_obj_t *clip; bool drawing; } s_camcards[CAMCARDS]; static int s_camcard_n, s_chat_count; static char s_camcard_newest[24];
static void chat_restore_once(void) {} static void camcards_release(bool all) {} static void tdemo_clear(void) {}
static void clip_gone(lv_event_t *e) { for (int k = 0; k < CAMCARDS; k++) if (s_camcards[k].clip == lv_event_get_current_target(e)) s_camcards[k].clip = NULL; }
static void card_in(const char *id, bool drawing)
{
    int k = s_camcard_n++ % CAMCARDS; lv_obj_t *r = chat_row(KIND_CARD), *c = box(box(r, 90, 60, 0, 0x333333), 90, 60, 0, 0x333333);
    snprintf(s_camcards[k].id, 24, "%s", id); snprintf(s_camcard_newest, 24, "%s", id); s_camcards[k].clip = c; s_camcards[k].drawing = drawing; s_chat_count++;
    lv_obj_add_event_cb(c, clip_gone, LV_EVENT_DELETE, NULL); regroup();
}
static void rows(const char *w) { printf("%s", w); for (int i = 0; i < (int)lv_obj_get_child_count(s_chat_list); i++) { lv_obj_t *r = lv_obj_get_child(s_chat_list, i); printf(" %d%s", kind_of(r), lv_obj_has_flag(r, LV_OBJ_FLAG_HIDDEN) ? "h" : ""); }
    printf(" | %d %s", s_chat_count, s_camcard_newest); for (int k = 0; k < CAMCARDS; k++) printf(" %s", s_camcards[k].clip ? s_camcards[k].id : "-"); puts(""); }
'''
PROG = r'''
#include "lvgl.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "misc/cache/instance/lv_image_cache.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <math.h>
#include "gallery_logic.h"
#include "draw_logic.h"
#include "cam_alert_logic.h"
#define ESP_OK 0
#define heap_caps_free free
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_aligned_alloc(a, n, c) malloc(n)
#define MALLOC_CAP_SPIRAM 0
#define PSRAM_ROOM_SPARE 0
#define MINE_DARK 0x111111
#define NAV_TAIL_OUT 13
#define EXT_RAM_BSS_ATTR
#define heap_caps_get_largest_free_block(c) (full ? 1000 : 4000000)
#define heap_caps_get_free_size(c) (full ? 1000 : 4000000)
#include <stdatomic.h>
#include "gallery_talk.h"
static void use_log(const char *f, ...) {}
static int busy, loads; static uint32_t job; static bool draw_load_mine(uint32_t id) { if (busy) return false; job = id; return true; }
static bool gallery_file(uint32_t id, bool gif, char *p, size_t n) { snprintf(p, n, "%u.jpg", (unsigned)id); return access(p, F_OK) == 0; }
// the decoder: the sample's own colours, the left half blue, so a sharp one shows
static bool camplay_decode_rows(const uint8_t *in, int len, int side, int rows, void (*put)(void *, int, const uint16_t *), void *c)
{ loads++; uint16_t l[512]; for (int y = 0; y < rows; y++) { for (int x = 0; x < side; x++) l[x] = x < side / 2 ? 0x001F : 0x07FF; put(c, y, l); } return true; }
LV_FONT_DECLARE(inter_regular_26)
static float s_tail_lap = 1.0f; static bool s_card_going;
static uint32_t T; static uint32_t tick(void) { return T; } static int64_t now_ms(void) { return T; } static long long esp_timer_get_time(void) { return T * 1000LL; }
static int full; static void *psram_malloc_if_room(size_t n, size_t s) { return full ? NULL : malloc(n); }
static int bsp_display_lock(int t) { return 0; } static void bsp_display_unlock(void) {}
static void gallery_seen(uint32_t id, bool o) {} static void draw_open_gallery(uint32_t id) { printf("open %u\n", (unsigned)id); }
static void gallery_thumb_path(uint32_t id, char *p, size_t n) { snprintf(p, n, "%u.thm", (unsigned)id); }
static bool nav_chat_open(void) { return true; } void gallery_talk_messages(void) {}
static lv_obj_t *s_chat_list, *s_you, *s_wait_clip; static int s_bubble_r; static int64_t s_last_msg_ms; static lv_font_t s_chat_font;
static lv_image_dsc_t s_tail_dsc[3]; enum { TURN_NONE, TURN_LISTENING }; static int s_turn;
static void make_room(void) {} static void maybe_timestamp(void) {}
int nav_chat_bubble_r(void) { return s_bubble_r; } bool nav_chat_moving(void) { return false; }
@@CODE@@
static uint8_t strip[466 * 40 * 2]; static uint16_t glass[466 * 466];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++) memcpy(glass + y * 466 + a->x1, p + (y - a->y1) * w * 2, w * 2); lv_display_flush_ready(d); }
static void show(const char *f) { lv_obj_update_layout(s_chat_list); lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); FILE *o = fopen(f, "wb"); fwrite(glass, 1, sizeof(glass), o); fclose(o); }
static void at(const char *w, lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); printf("%s %d %d %d %d %d\n", w, (int)a.x1, (int)a.y1, (int)lv_area_get_width(&a), (int)lv_area_get_height(&a), lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)); }
int main(void)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof(strip), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    s_chat_font = inter_regular_26; s_bubble_r = (lv_font_get_line_height(&s_chat_font) + 2 * CHAT_PAD_V + 1) / 2;
    make_tail(&s_tail_dsc[0], CHAT_C_YOU, false); make_tail(&s_tail_dsc[1], CHAT_C_PAL, true);
    s_chat_list = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(s_chat_list); lv_obj_set_size(s_chat_list, 466, 466);
    lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN); lv_obj_set_flex_align(s_chat_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_chat_list, 46, 0);
    uint16_t *th = malloc(GALLERY_THUMB_BYTES); for (int y = 0; y < 155; y++) for (int x = 0; x < 155; x++) th[y * 155 + x] = y < 78 ? 0xF800 : 0x07E0;
    FILE *f = fopen("7.thm", "wb"); fwrite(th, 1, GALLERY_THUMB_BYTES, f); fclose(f);
    uint16_t *big = malloc(464 * 464 * 2); for (int y = 0; y < 464; y++) for (int x = 0; x < 464; x++) big[y * 464 + x] = y < 232 ? 0xF800 : 0x07E0;
    gallery_talk_mine(7, NULL, 0); printf("none %d\n", media_pic_ok(&s_ahead));
    gallery_talk_mine(7, th, 155); printf("small %d %d\n", media_pic_ok(&s_ahead), s_ahead_sharp);
    gallery_talk_mine(7, big, 464); printf("ahead %d %d\n", media_pic_ok(&s_ahead), s_ahead_sharp);
    s_you = bubble("Give the dragon a hat", true); s_turn = TURN_LISTENING;   // the words' bubble is there first
    s_tw_mine = 7; tw_mine_in(); tw_mine_in(); s_turn = TURN_NONE;
    printf("rows %d ahead %d\n", (int)lv_obj_get_child_count(s_chat_list), media_pic_ok(&s_ahead));
    lv_obj_t *r = lv_obj_get_child(s_chat_list, 0), *w = lv_obj_get_child(s_chat_list, 1), *b = lv_obj_get_child(r, 0);
    show("a.bin"); at("mine", b); at("tail", s_mine[0].tail); at("words", lv_obj_get_parent(s_you)); printf("kids %d\n", (int)lv_obj_get_child_count(r));
    lv_obj_send_event(b, LV_EVENT_CLICKED, NULL);
    T += 400; gallery_talk_look(); printf("quiet %u\n", (unsigned)job);           // sharp already: nothing to do
    gallery_talk_mine_room(); show("room.bin"); at("dark", s_mine[0].tail);
    full = 1; busy = 1; T += 400; gallery_talk_look(); show("noroom.bin"); full = 0; T += 400; gallery_talk_look(); printf("wait %d\n", media_pic_ok(&s_mine[0].pic));
    T += 2000; gallery_talk_look(); show("thumb.bin"); printf("thumb %d %d\n", media_pic_ok(&s_mine[0].pic), s_mine[0].sharp);   // the task's at work: the thumbnail
    fclose(fopen("7.jpg", "wb")); f = fopen("7.jpg", "wb"); fwrite("jpegjpeg", 1, 8, f); fclose(f);
    busy = 0; T += 400; gallery_talk_look(); printf("job %u\n", (unsigned)job); T += 400; job = 0; gallery_talk_look(); printf("once %u\n", (unsigned)job);
    gallery_talk_mine_load(7); show("sharp.bin"); T += 400; gallery_talk_look(); printf("sharp %d %d %u\n", s_mine[0].sharp, loads, (unsigned)job);
    gallery_talk_give(); full = 1; gallery_talk_mine_load(7); full = 0; printf("given %d\n", media_pic_ok(&s_mine[0].pic));
    unlink("7.jpg"); T += 4000; gallery_talk_look(); gallery_talk_mine_load(7); T += 400; job = 0; gallery_talk_look(); printf("nojpg %d %u\n", media_pic_ok(&s_mine[0].pic), (unsigned)job);   // its thumbnail, tried once
    lv_obj_delete(w); regroup(); show("alone.bin");
    s_you = bubble("one", true); lv_obj_t *one = lv_obj_get_parent(s_you); s_you = bubble("two", true); show("two.bin"); at("one", one);
    int most = 0; for (int i = 0; i < 12; i++) { T += 400; gallery_talk_mine(7, big, 464); s_tw_mine = 7; s_you = NULL; tw_mine_in(); lv_obj_update_layout(s_chat_list); lv_obj_scroll_to_y(s_chat_list, 99999, LV_ANIM_OFF); gallery_talk_look(); int n = 0; for (int k = 0; k < MINES; k++) n += media_pic_ok(&s_mine[k].pic); if (n > most) most = n; }
    printf("most %d\n", most);   // twelve in, two with their pixels
    lv_obj_clean(s_chat_list); T += 400; gallery_talk_look(); gallery_talk_mine_room(); gallery_talk_mine(7, th, 155); ahead_drop(); puts("clean 1"); free(big); free(th);
    for (int i = 0; i < 6; i++) { char id[24]; snprintf(id, 24, "real%d", i); card_in(id, i & 1); }
    s_you = bubble("mine", true); s_chat_count++; lv_obj_add_flag(lv_obj_get_child(s_chat_list, 1), LV_OBJ_FLAG_HIDDEN);
    s_you = NULL; rows("before"); printf("on %d\n", nav_practice_rows(true)); printf("twice %d\n", nav_practice_rows(true)); rows("empty");
    chat_row(KIND_TIME); s_tw_mine = 7; tw_mine_in(); for (int i = 0; i < 5; i++) { char id[24]; snprintf(id, 24, "prac%d", i); card_in(id, true); }
    card_in("alert", false); rows("during"); nav_practice_rows(false); rows("after"); s_turn = TURN_LISTENING; printf("turn %d\n", nav_practice_rows(true));
    return 0;
}
'''


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class Bubble(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = cls.t = Path(cls.tmp.name)
        code = "".join(re.findall(r"^#define CHAT_(?:MIC_ROOM|COL_W|LIST_W|BUBBLE_\w+|PAD_[HV]|LINE_GAP|GAP_\w+|TAIL_(?:OUT|UP)|C_\w+)\s.*\n", NAV[NAV.index("#define CHAT_C_BG"):], re.M))
        code += line("enum { KIND_NONE")
        code += H.func(NAV, "static lv_obj_t *label(") + H.func(NAV, "static lv_obj_t *box(")
        code += cut(NAV, "static bool tail_inside(", "// The same iMessage tail for any bubble")
        code += line("static int kind_of(lv_obj_t *o) {") + H.func(NAV, "static void regroup(void)") + line("static void row_room_cb(") + H.func(NAV, "static lv_obj_t *chat_row(") + H.func(NAV, "static lv_obj_t *bubble(") + H.func(NAV, "const lv_image_dsc_t *nav_tail(")
        code += H.func(NAV, "int nav_chat_off(lv_obj_t *o)") + cut(GT, "#define MINES 8", "void gallery_talk_end(")
        code += "static uint32_t s_tw_mine; static bool s_prac_on; static lv_obj_t *s_prac_mine;\n" + H.func(NAV, "static void tw_mine_in(void)   // display lock held")
        code += PRACTICE + H.func(NAV, "bool nav_practice_rows(bool on)")
        a, inc = H.lib()
        (t / "sdkconfig.h").write_text("")
        (t / "t.c").write_text(PROG.replace("@@CODE@@", code))
        r = subprocess.run(["cc", "-w", "-g", "-fsanitize=address", *inc, f"-I{t}", f"-I{FW}", str(t / "t.c"), *(str(FW / f) for f in ("gallery_logic.c", "draw_logic.c", "cam_alert_logic.c", "inter_regular_26.c")),
                            str(a), "-lm", "-o", str(t / "t")], capture_output=True, text=True)
        if r.returncode:
            raise AssertionError(r.stderr[-5000:])
        r = subprocess.run([str(t / "t")], cwd=t, capture_output=True, text=True)
        if r.returncode:
            raise AssertionError(r.stdout + r.stderr[-4000:])
        cls.o = dict(l.split(" ", 1) for l in r.stdout.splitlines())

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def n(self, k):
        return [int(x) for x in self.o[k].split()]

    def px(self, f, x, y):
        b = (self.t / f).read_bytes()[(y * 466 + x) * 2:][:2]
        return b[0] | b[1] << 8

    def test_first_once_and_where(self):
        self.assertEqual((self.o["none"], self.o["small"], self.o["ahead"]), ("0", "1 0", "1 1"))
        self.assertEqual(self.o["rows"], "2 ahead 0")   # made as the call began, in at once; asked twice, there once
        self.assertEqual(self.n("mine"), [152, self.n("mine")[1], 274, 274, 0])   # x 112 to 386 of the 386 px column (40 to 426 on the glass)
        x, y, w, h, _ = self.n("mine")
        wx, wy, ww, wh, whid = self.n("words")
        self.assertEqual((wy - (y + h), wx + ww, whid), (8, x + w, 0))            # the words under it, the same right edge
        self.assertEqual((self.n("tail")[4], self.o["kids"], self.n("dark")[4]), (1, "1", 0))   # no tail of a colour under the picture's

    def test_what_it_looks_like(self):
        x, y, w, h, _ = self.n("mine")
        RED, GREEN = 0xF800, 0x07E0
        at = lambda px, py: self.px("a.bin", x + px, y + py)  # noqa: E731
        self.assertEqual((at(0, 60), at(w - 1, 60), at(137, 0), at(0, 200), at(137, h - 1)), (RED, RED, RED, GREEN, GREEN))   # to its very edges
        self.assertEqual((at(1, 1), at(w - 2, 1), at(1, h - 2)), (0, 0, 0))       # three round corners
        self.assertEqual((at(w - 1, h - 1), at(w + 2, h - 2), at(w + 8, h - 1)), (GREEN, GREEN, GREEN))   # the fourth runs into the tail: the picture's own
        self.assertEqual((at(w + 2, h - 30), at(-3, h - 2), at(w + 13, h - 1)), (0, 0, 0))   # 13 px out, no more
        import struct
        a = (self.t / "a.bin").read_bytes()
        seen = {p for i in range(y, y + h) for p in struct.unpack("<290H", a[(i * 466 + x) * 2:(i * 466 + x + 290) * 2])}
        self.assertFalse([p for p in seen if (p & 31) > 4], "blue somewhere")
        self.assertEqual(self.px("alone.bin", x + w + 8, y + h - 1), GREEN)

    def test_gives_its_memory_and_comes_back(self):
        x, y, *_ = self.n("mine")
        px = lambda f: self.px(f, x + 60, y + 60)  # noqa: E731
        self.assertEqual((px("room.bin"), px("noroom.bin"), px("thumb.bin"), px("sharp.bin")), (0x1082, 0x1082, 0xF800, 0x001F))
        self.assertEqual((self.o["quiet"], self.o["wait"], self.o["thumb"]), ("0", "1", "1 0"))   # (room again: its small one enlarged at once)
        self.assertEqual((self.o["job"], self.o["once"], self.o["sharp"]), ("7", "0", "1 1 0"))   # asked of the draw task once, read once
        self.assertEqual((self.o["given"], self.o["nojpg"], self.o["most"]), ("0", "1 0", "2"))
        self.assertIn("clean", self.o)

    def test_the_practice_has_messages_to_itself_and_gives_it_back(self):
        self.assertEqual((self.o["on"], self.o["twice"], self.o["turn"]), ("1", "0", "0"))   # not over a real turn
        self.assertEqual(self.o["before"], "5 5h 5 5 5 5 3 | 7 real5 real0 real1 real2 real3 real4 real5 - -")
        self.assertEqual(self.o["empty"].split(" | ")[0], "5h 5h 5h 5h 5h 5h 3h")           # nothing of theirs in a screenshot
        self.assertTrue(self.o["during"].startswith("5h 5h 5h 5h 5h 5h 3h 2 3 5 5 5 5 5 5 | "))
        # its rows gone, theirs as they were (one hidden before stays so), an alert that came meanwhile kept, in its own slot
        self.assertEqual(self.o["after"], "5 5h 5 5 5 5 3 5 | 8 alert real0 real1 real2 real3 real4 real5 alert -")

    def test_a_tap(self):
        self.assertEqual(self.o["open"], "7")

    def test_the_first_of_two_of_yours_still_shows(self):
        self.assertEqual(self.n("one")[4], 0)


class Wired(unittest.TestCase):
    def test_in_both_ways_words_come(self):
        for f in ("static void tw_open_locked(const char *why)   // display lock held\n{", "void nav_chat_live_you("):
            self.assertIn("tw_mine_in();", H.func(NAV, f))
        self.assertIn("if (you && *you) tw_mine_in();", NAV)
        self.assertIn("s_tw_mine = 0;", line("void nav_talk_home_cancel(void)"))   # stopped before a word: nothing added
        self.assertIn("gallery_talk_mine_room();", H.func(NAV, "static void camcards_release(bool all)"))
        d = (FW / "draw.c").read_text()
        self.assertIn("gallery_talk_look();", d)
        self.assertIn("else if ((seq = atomic_exchange(&s_job_mine, 0))) gallery_talk_mine_load(seq);", d)
        self.assertIn("|| atomic_load(&s_job_mine);", d)
        room = H.func((FW / "live.c").read_text(), "static bool call_room(size_t need)")
        self.assertIn("gallery_talk_give();", room)                              # the call always wins
        self.assertIn("ahead_drop();", H.func(GT, "void gallery_talk_end("))     # nothing said: given back

    def test_nothing_of_the_blue_square_is_left(self):
        for f in FW.glob("*.[ch]"):
            t = f.read_text(errors="replace")
            for w in ("gallery_mine_make", "GALLERY_MINE_PX", "GALLERY_MINE_IN", "YOU_BLUE"):
                self.assertNotIn(w, t, f.name)
        self.assertIn("gallery_talk_mine(id,", H.func((FW / "gallery.c").read_text(), "void gallery_call_room(void)"))


if __name__ == "__main__":
    unittest.main()
