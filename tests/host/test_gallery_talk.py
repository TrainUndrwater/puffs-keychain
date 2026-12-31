"""Talking over an open Gallery drawing (29 Dec): the talk button and the shared
glass mic keep the drawing up under the talking bar; Messages takes its place at the first words. nav.c's own functions
run here over stub screens, and live_chat.c's and main.c's own conditions are read out and run with them."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda f: (FW / f).read_text()


def fn(src, head):
    i = src.index(head)
    j = src.index("{", i)
    k, d = j, 0
    while True:
        d += {"{": 1, "}": -1}.get(src[k], 0)
        k += 1
        if not d:
            return src[i:k]


NAV = read("nav.c")
MAIN = read("main.c")
CHAT = read("live_chat.c")
PROG = r'''
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include "talk_home_logic.h"
enum { SHEET_TRAY, SHEET_CHAT, EV_PTT_START, EV_WAKE_WORD };
typedef int lv_obj_t;
static lv_obj_t grid_o, pals_o, *s_panel, *s_gallery = &grid_o; static float s_v[2];
static bool view, shrinking, alert, alerts, about, s_tw_wait, s_tdemo, s_tw_quiet; static int closed, opened;
static int64_t s_tw_group_ms; static struct { int64_t t0, words_ms, open_ms; unsigned groups, ticks; bool on; } s_tw;
static void bsp_display_lock(int t) {} static void bsp_display_unlock(void) {}
static bool gallery_drawing_up(void) { return s_panel == &grid_o && view && !shrinking; }
static uint32_t gallery_drawing_id(void) { return gallery_drawing_up() ? 7 : 0; }
static bool cam_alert_showing(void) { return alert; } static bool watch_active(void) { return alerts; }
static bool talk_about_alert(void) { return about; }
static void panel_close_now(void) { if (s_panel) closed++; s_panel = NULL; view = false; }
static void reply_arrived(void) { if (!s_panel) { s_v[SHEET_CHAT] = 1; opened++; } }
static bool nav_chat_open(void) { return s_v[SHEET_CHAT] > 0; }
static void tdemo_clear(void) {} static long long esp_timer_get_time(void) { return 1000; }
#define ESP_LOGI(...)
@@NAV@@
struct ev { int type, arg; };
static bool over(struct ev ev) { @@OVER@@ return over; }
static bool home(const char *from) { @@HOME@@ return home; }
// a press as main.c and live_chat.c take it: 'D' the drawing kept, 'H' home kept, '-' Messages at once
static char press(int type, int arg, const char *from)
{
    struct ev ev = { type, arg };
    if (!over(ev)) { panel_close_now(); s_v[SHEET_TRAY] = 0; }
    bool h = home(from);
    if (h) nav_talk_home_begin(); else { nav_talk_home_cancel(); if (!nav_chat_open()) reply_arrived(); }
    return !h ? '-' : gallery_drawing_up() ? 'D' : 'H';
}
static void at(lv_obj_t *p, bool v, float tray, float chat)
{ s_panel = p; view = v; s_v[0] = tray; s_v[1] = chat; closed = opened = 0; alert = alerts = about = shrinking = false; s_tw_draw = s_tw_wait = false; }
int main(void)
{
    at(&grid_o, true, 0, 0); printf("drawing %c\n", press(EV_PTT_START, 3, "talk"));
    printf("silent %d %d\n", closed, opened); nav_talk_home_cancel(); printf("stop %d %d\n", gallery_drawing_up(), opened);
    at(&grid_o, true, 0, 0); press(EV_PTT_START, 3, "talk"); nav_talk_home_open("your words"); nav_talk_home_open("again");
    printf("words %d %d %d\n", closed, opened, s_tw_wait); printf("mine %d\n", mines);
    at(&grid_o, true, 0, 0); press(EV_PTT_START, 3, "talk"); panel_close_now(); s_panel = &pals_o; nav_talk_home_open("late");
    printf("left %d %d\n", opened, s_panel == &pals_o);
    at(&grid_o, true, 0, 0); press(EV_PTT_START, 3, "talk"); nav_chat_show(); printf("answer %d %d\n", closed, opened);
    at(&grid_o, true, 0, 0); nav_chat_show(); printf("other %d %d\n", closed, opened);   // not from this drawing: as before
    at(&grid_o, true, 0, 0); printf("wake %c\n", press(EV_WAKE_WORD, 0, "wake"));
    at(&grid_o, false, 0, 0); { char r = press(EV_PTT_START, 3, "talk"); printf("grid %c %d\n", r, closed); }
    at(&grid_o, true, 0, 0); shrinking = true; printf("shrinking %c\n", press(EV_PTT_START, 3, "talk"));
    at(&pals_o, false, 0, 0); { char r = press(EV_PTT_START, 3, "talk"); printf("app %c %d\n", r, closed); }
    at(NULL, false, 0, 0); printf("home %c\n", press(EV_PTT_START, 3, "talk"));
    at(NULL, false, 1, 0); printf("drawer %c\n", press(EV_PTT_START, 3, "talk"));
    at(NULL, false, 0, 1); printf("messages %c\n", press(EV_PTT_START, 3, "talk"));
    at(&grid_o, true, 0, 0); alerts = true; printf("alerts %d\n", over((struct ev){ EV_PTT_START, 3 }));
    at(&grid_o, true, 0, 0); about = true; printf("about %d\n", over((struct ev){ EV_PTT_START, 3 }));
    at(&grid_o, true, 0, 0); alert = true; printf("camera %d\n", over((struct ev){ EV_PTT_START, 3 }));
    return 0;
}'''


class TopButton(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        i = NAV.index("static bool s_tw_draw;")
        nav = "\n".join([NAV[i:NAV.index("static void tdemo_clear(void);", i)], fn(NAV, "void nav_talk_home_begin(void)\n"),
                         fn(NAV, "void nav_talk_home_open(const char *why)\n"),
                         re.search(r"^void nav_talk_home_cancel\(void\).*$", NAV, re.M).group(0),
                         fn(NAV, "void nav_chat_show(void)\n"), fn(NAV, "bool nav_on_home(void)\n"),
                         fn(NAV, "bool nav_over_drawing(void)\n"), re.search(r"^bool nav_talk_base\(void\) \{.*$", NAV, re.M).group(0)])
        nav = nav.replace(fn(NAV, "static void tw_mine_in(void)   // display lock held"),   # (its own test: test_gallery_talk_bubble.py)
                          "static int mines; static void tw_mine_in(void) { mines += s_tw_mine != 0; s_tw_mine = 0; }")
        over = re.search(r"bool over = ev\.type.*?;", MAIN, re.S).group(0)
        home = re.search(r'bool home = !strcmp\(from, "talk"\).*?;', CHAT, re.S).group(0)
        with tempfile.TemporaryDirectory() as t:
            Path(t, "t.c").write_text(PROG.replace("@@NAV@@", nav).replace("@@OVER@@", over).replace("@@HOME@@", home))
            subprocess.run(["cc", "-w", f"-I{FW}", f"{t}/t.c", str(FW / "talk_home_logic.c"), "-o", f"{t}/t"], check=True)
            out = subprocess.run([f"{t}/t"], check=True, capture_output=True, text=True).stdout
        cls.o = dict(l.split(" ", 1) for l in out.splitlines())

    def test_a_drawing_stays_up(self):
        self.assertEqual(self.o["drawing"], "D")
        self.assertEqual(self.o["silent"], "0 0")       # nothing closed, nothing in Messages
        self.assertEqual(self.o["stop"], "1 0")         # stopped before a word: still there

    def test_first_words_open_messages_once(self):
        self.assertEqual(self.o["words"], "1 1 0")
        self.assertEqual(self.o["mine"], "1")           # the drawing goes in once, and never for a talk stopped before a word

    def test_left_meanwhile_nothing_pops_over(self):
        self.assertEqual(self.o["left"], "0 1")

    def test_an_answer_with_no_words_shown_first(self):
        self.assertEqual(self.o["answer"], "1 1")
        self.assertEqual(self.o["other"], "0 0")

    def test_grid_and_every_other_screen_as_before(self):
        self.assertEqual((self.o["grid"], self.o["app"]), ("H 1", "H 1"))   # closed, and home under the bar
        self.assertEqual((self.o["home"], self.o["drawer"], self.o["messages"]), ("H", "H", "-"))
        self.assertEqual(self.o["wake"], "-")
        self.assertEqual(self.o["shrinking"], "H")
        self.assertEqual((self.o["alerts"], self.o["about"], self.o["camera"]), ("0", "0", "0"))

    def test_both_ways_in_ask_the_same(self):
        for keep in ("if (!over) nav_close_extras();\n", "if (!over) nav_close_extras();   // the answer plays out at home"):
            self.assertIn(keep, MAIN)
        self.assertIn("(nav_talk_base(), false, watch_active()", CHAT)       # closing the drawing by hand ends the call


def lib(*srcs):
    t = tempfile.mkdtemp()
    subprocess.run(["cc", "-shared", "-fPIC", f"-I{FW}", *[str(FW / s) for s in srcs], "-lm", "-o", f"{t}/l.so"], check=True)
    import ctypes
    return ctypes.CDLL(f"{t}/l.so")


class Room(unittest.TestCase):
    def test_the_call_always_wins(self):
        import ctypes
        l = lib("gallery_logic.c")
        l.gallery_call_pic.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_size_t]
        KEEP, MOVE, SMALL = 0, 1, 2
        self.assertEqual(l.gallery_call_pic(True, 0, 0), KEEP)                 # the face's own block: free to a call
        self.assertEqual(l.gallery_call_pic(False, 1, 0), MOVE)
        self.assertEqual(l.gallery_call_pic(False, 0, 1200 * 1024), KEEP)
        self.assertEqual(l.gallery_call_pic(False, 0, 1200 * 1024 - 1), SMALL)  # its thumbnail stands in

    def test_what_goes(self):
        g = read("gallery.c")
        room = fn(g, "static void view_call_room(void)   // display lock held")
        for k in ("anim_hold();", "nb_drop(0);", "nb_drop(1);", "camplay_cam_closed();", "bigbuf_trim_all();"):
            self.assertIn(k, room)
        self.assertIn("view_call_room();", fn(g, "void gallery_call_room(void)"))
        self.assertIn("&& !in_call())", fn(g, "static bool nb_next(void)"))
        self.assertIn("if (in_call()) { s_call_held = true; return; }", fn(g, "static void anim_start(void)\n"))

    def test_this_stays_for_the_whole_call(self):
        g = read("gallery.c")
        self.assertIn("uint32_t held = live_busy() ? s_seen_call : 0;", fn(g, "struct cJSON *gallery_list(int most)"))
        self.assertIn("s_seen_call = s_tile_id[s_cur]", fn(g, "static void view_call_room(void)   // display lock held"))
        self.assertIn("if (id && s_seen_call && id != s_seen_call) s_seen_call = id;", fn(g, "void gallery_seen("))   # a newer one takes over


class Mic(unittest.TestCase):
    def test_places(self):
        import ctypes
        l = lib("home_mic_logic.c")
        b = ctypes.c_bool
        l.hm_place.argtypes = [b, b, b, ctypes.c_int, b, b]
        P = lambda home=False, drawing=False, listening=False, rest=0, alerts=False, clip=False: l.hm_place(home, drawing, listening, rest, alerts, clip)
        self.assertEqual((P(home=True), P(drawing=True), P()), (1, 2, 0))
        self.assertEqual(P(drawing=True, clip=True), 2)       # a moving drawing is not something over it
        self.assertEqual(P(home=True, clip=True), 0)
        for kw in ({"listening": True}, {"rest": 1}, {"alerts": True}):
            self.assertEqual((P(home=True, **kw), P(drawing=True, **kw)), (0, 0))

    def test_the_one_button(self):
        hm, g = read("home_mic.c"), read("gallery.c")
        self.assertEqual(hm.count("ui_frost_button("), 2)      # the mic and Sonos: no third made for the Gallery
        self.assertNotIn("ui_frost_button", g)
        self.assertIn("app_post(EV_PTT_START, 3);", fn(hm, "static void tap_cb(lv_event_t *e)"))
        self.assertIn("if (s_press_drawing ? gallery_dragged() : nav_last_was_drag()) return;", hm)
        self.assertIn("show(s_music, on && !s_playing);", hm)  # on: home only
        for f in ("static void view_close(void)", "static void page_begin(lv_point_t p)"):
            self.assertIn("home_mic_hide_now();", fn(g, f))

    def test_glass_blurs_once(self):
        fr = read("ui_frost.c")
        self.assertIn("(s_motion || s->once == ONCE_KEPT) && !g->fresh", fr)
        self.assertIn("if (s->once == ONCE_DUE) { s->once = ONCE_KEPT; holed = true; }", fr)
        self.assertIn("ui_frost_once(s_btn,", read("home_mic.c"))

    def test_caption_over_the_mic(self):
        d = lambda n: int(re.search(rf"#define {n}\s+(\d+)", read("gallery.c") + read("home_mic.h")).group(1))
        cy = int(re.search(r"#define HOME_MIC_CY\s+(\d+)", "".join(p.read_text() for p in FW.glob("*.h"))).group(1))
        self.assertLessEqual(466 - d("CAP_BOTTOM"), cy - 42 - 6)

    def test_while_you_talk(self):
        v = fn(read("gallery.c"), "static void view_event_cb(lv_event_t *e)")
        self.assertEqual(v.count("!voicechat_bar_home()"), 2)   # no paging, and a stray tap doesn't close it


if __name__ == "__main__":
    unittest.main()
