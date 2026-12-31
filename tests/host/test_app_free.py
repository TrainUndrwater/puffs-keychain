"""31 Dec: an app that has closed gives back everything of its own (nav.c apps_free), and nothing of it is pointed at after.
The sweep's real code runs here with made-up apps; every app's file is read for a pointer its freed() forgot."""
import ctypes
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import lvgl_host as H
import test_alerts_first_screen as AFS

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
NAV = (FW / "nav.c").read_text()
TABLE = NAV[NAV.index("APPS[] = {"):NAV.index("#define APPS_N")]
FILES = {"Haptics": "haptic_lab.c", "Force": "force_app.c", "Cameras": "cameras_app.c", "Notes": "vnotes_app.c", "Gallery": "gallery.c",
         "Picker": "home_picker.c", "Alerts": "watch.c", "Music": "music.c"}   # (Music's late writers: test_music_free.py)
# names an app's file keeps past its close, and why
KEPT = {"s_home_look": "home's own look", "s_draw_look": "home's own look", "s_moved_t": "home's hand-over, made once", "s_blank_t": "home's",
        "s_press": "home's press, a child of the face", "s_cc": "the cards in Messages, which that tells of their end",
        "s_tick": "one pager timer, kept", "s_card_img": "the cards in Messages, which that tells of their end", "s_tile_badge": "the drawer's", "s_tile_badge_n": "the drawer's",
        "s_dt_timer": "the drag test: it ends itself, and watch_sheet_busy waits for it"}


def func(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i)]


def declared(src):   # every file-level pointer to an object, a timer or a slider
    out = set()
    for m in re.finditer(r"^(?:static|EXT_RAM_BSS_ATTR static|static EXT_RAM_BSS_ATTR) (lv_obj_t|lv_timer_t|slider_t) ([^;(]*);", src, re.M):
        body = re.sub(r"=\s*\{.*?\}|=\s*[^,]+", "", re.sub(r"//.*", "", m[2]))
        for name in body.split(","):
            n = re.match(r"\s*(\**)\s*(\w+)", name)
            if n and (n[1] or m[1] == "slider_t"):
                out.add(n[2])
    return out


class Forgotten(unittest.TestCase):
    def test_no_pointer_is_left(self):
        for app, f in FILES.items():
            src = (FW / f).read_text()
            freed = re.search(rf'"{app}".*?\.freed = (\w+)', TABLE)[1]
            gone = set(re.findall(r"GONE\((\w+)\)", func(src, f"void {freed}(void)")))
            self.assertTrue(gone or "ui_pager_gone(&s_pager);" in src, app)
            self.assertEqual(declared(src) - gone - set(KEPT), set(), app)

    def test_settings_and_pals(self):   # in nav.c with the rest: whatever their builders set
        for freed, builders in (("settings_freed", ("settings_build(lv_obj_t *panel)", "m_home(void)", "m_general(void)", "m_look(void)", "m_ai(void)",
                                                    "m_sound(void)", "m_chime(void)", "m_voice(void)", "m_batt(void)", "pal_card_build(lv_obj_t *pg)")),
                                ("pals_freed", ("pals_build(lv_obj_t *panel)",))):
            gone = set(re.findall(r"GONE\((\w+)", func(NAV, re.search(rf"static void {freed}\(void\)[^;\n]*\n\{{", NAV)[0])))
            for b in builders:
                body = func(NAV, re.search(rf"static void {re.escape(b)}[^;\n]*\n\{{", NAV)[0])
                made = set(re.findall(r"\b(s_\w+)(?:\[[^\]]*\])* = (?!M_|true|false|\d|audio_volume|esp_timer)", body)) - {"s_m_w", "s_m_round", "s_pal_i"}
                self.assertEqual({n for n in made if not n.startswith("s_guide")} - gone, set(), b)

    def test_everyone_with_a_builder_is_freed(self):
        for line in re.findall(r"^    \{ &(.*?) \},", TABLE, re.M):
            if ".sheet = true" in line:   # made by its own file, which tells nav.c
                self.assertIn(".freed = ", line)
                continue
            built = not line.split(",")[2].strip() in ("NULL",) and not line.split(",")[2].strip().startswith(".")
            self.assertEqual(built, ".freed = " in line, line)


C = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
typedef struct { bool hidden, dead, spring; } lv_obj_t;
typedef struct { lv_obj_t **panel; const char *name; void (*closed)(void), (*freed)(void); bool (*busy)(void); } app_panel_t;
static char LOG[4000];
static void say(const char *a, const char *b) { strcat(LOG, a); strcat(LOG, b); strcat(LOG, ";"); }
static lv_obj_t A, B, N, *s_a, *s_b, *s_n, *s_panel, *s_prev_panel, *s_pp_of, *s_pm_obj;
static bool rec, down, anyspring; static int64_t NOW = 5000000;
static void b_closed(void) { say("closed b", ""); }
static void a_freed(void) { say("freed a", A.dead && !s_a ? "" : " TOO EARLY"); }
static void b_freed(void) { say("freed b", B.dead && !s_b ? "" : " TOO EARLY"); }
static void n_freed(void) { say("freed n", ""); }
static bool n_busy(void) { return rec; }
static const app_panel_t APPS[] = { { &s_a, "a", .freed = a_freed }, { &s_b, "b", .closed = b_closed, .freed = b_freed }, { &s_n, "n", .freed = n_freed, .busy = n_busy } };
#define APPS_N 3
enum { DRAG_NONE, DRAG_X }; static int s_drag; static struct { int mode; lv_obj_t *panel, *scroller; } s_pd;
#define LV_OBJ_FLAG_HIDDEN 1
static bool lv_obj_has_flag(lv_obj_t *o, int f) { return o->hidden; }
static bool panel_moving(lv_obj_t *o) { return o && o->spring; }
static bool panel_showing(lv_obj_t *o) { return o && !lv_obj_has_flag(o, 1); }
static bool gp_spring_any(void) { return anyspring; }
static void gp_spring_stop(lv_obj_t *o) { if (o->dead) say("AFTER DEATH", ""); }
typedef int lv_obj_tree_walk_res_t; enum { LV_OBJ_TREE_WALK_NEXT }; static void lv_obj_tree_walk(lv_obj_t *o, lv_obj_tree_walk_res_t (*f)(lv_obj_t *, void *), void *u) { f(o, u); }
static void lv_obj_delete(lv_obj_t *o) { if (o->dead) say("TWICE", ""); o->dead = true; }
static int64_t esp_timer_get_time(void) { return NOW; }
#define MALLOC_CAP_SPIRAM 0
static size_t heap_caps_get_free_size(int c) { return 0; } static size_t heap_caps_get_largest_free_block(int c) { return 0; }
static void use_log(const char *f, ...) { }
static bool nav_still(void) { return !down && !anyspring && s_pd.mode != 2 && !panel_moving(s_panel) && !panel_moving(s_prev_panel); }   // (nav.c's own: Still, below)
"""
DRIVE = r"""
const char *t_log(void) { return LOG; }
void t_reset(void) { LOG[0] = 0; A = B = N = (lv_obj_t){ .hidden = true }; s_a = &A; s_b = &B; s_n = &N; s_panel = s_prev_panel = s_pp_of = s_pm_obj = NULL;
    rec = down = anyspring = false; s_drag = 0; memset(&s_pd, 0, sizeof s_pd); s_drag = DRAG_X; apps_free(); s_drag = DRAG_NONE; }   // (something moved right now)
void t_ms(int ms) { for (int i = 0; i < ms; i += 10) { NOW += 10000; apps_free(); } }
void t_set(const char *w, int v) {
    lv_obj_t *o = v ? &A : NULL;
    if (!strcmp(w, "panel")) { s_panel = o; A.hidden = !v; } else if (!strcmp(w, "prev")) s_prev_panel = o; else if (!strcmp(w, "pic")) s_pp_of = o;
    else if (!strcmp(w, "rec")) rec = v; else if (!strcmp(w, "down")) down = v; else if (!strcmp(w, "spring")) anyspring = v;
    else if (!strcmp(w, "drag")) s_drag = v ? DRAG_X : DRAG_NONE;
    else if (!strcmp(w, "anim")) A.spring = v; else if (!strcmp(w, "pull")) s_pd.mode = v ? 2 : 0; else if (!strcmp(w, "shown")) A.hidden = !v; }
int t_left(void) { return !!s_a + !!s_b + !!s_n; }
"""


class Sweep(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        code = NAV[NAV.index("#define APP_FREE_MS"):NAV.index("static void panels_tidy(void)\n{")]
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "a.c").write_text(C + code + DRIVE)
        subprocess.run(["cc", "-shared", "-fPIC", "-w", "-o", str(d / "a.so"), str(d / "a.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "a.so"))
        cls.L.t_log.restype = ctypes.c_char_p

    def setUp(self):
        self.L.t_reset()

    def log(self):
        return self.L.t_log().decode()

    def set(self, what, v):
        self.L.t_set(what.encode(), v)

    def test_a_second_after_the_last_movement_one_a_tick(self):
        self.L.t_ms(980)
        self.assertEqual(self.log(), "")
        self.L.t_ms(20)
        self.assertEqual(self.log(), "freed a;")
        self.L.t_ms(20)
        self.assertEqual(self.log(), "freed a;closed b;freed b;freed n;")   # its closed first: covered, it was only hidden
        self.L.t_ms(5000)
        self.assertEqual(self.log().count("freed"), 3)   # once

    def test_what_is_in_use_stays(self):
        for what in ("panel", "prev", "shown", "anim"):
            self.L.t_reset()
            self.set(what, 1)
            self.L.t_ms(3000)
            self.assertNotIn("freed a", self.log(), what)
            self.set(what, 0)
            self.L.t_ms(1100)
            self.assertIn("freed a;", self.log(), what)

    def test_nothing_goes_while_anything_moves_or_is_touched(self):
        for what in ("pic", "down", "spring", "pull", "drag"):
            self.L.t_reset()
            self.set(what, 1)
            self.L.t_ms(4000)
            self.assertEqual(self.log(), "", what)
            self.set(what, 0)
            self.L.t_ms(900)
            self.assertEqual(self.log(), "", what)   # the second counts from the end of it
            self.L.t_ms(200)
            self.assertEqual(self.L.t_left(), 0, what)

    def test_opened_again_at_once_it_is_still_there(self):   # 20 times
        for _ in range(20):
            self.L.t_ms(500)
            self.set("down", 1)
            self.set("panel", 1)
            self.L.t_ms(300)
            self.set("down", 0)
            self.L.t_ms(400)
            self.set("panel", 0)
            self.set("spring", 1)
            self.L.t_ms(200)
            self.set("spring", 0)
        self.assertNotIn("freed a", self.log())
        self.L.t_ms(1100)
        self.assertEqual(self.log().count("freed a;"), 1)

    def test_a_recording_keeps_its_screen(self):
        self.set("rec", 1)
        self.L.t_ms(3000)
        self.assertNotIn("freed n", self.log())
        self.set("rec", 0)
        self.L.t_ms(20)
        self.assertIn("freed n;", self.log())

    def test_wired(self):
        tick = func(NAV, "void nav_tick(void)")
        self.assertLess(tick.index("panels_tidy();"), tick.index("apps_free();"))   # the main loop's, never inside an event

    def test_a_sheet_is_not_in_the_panels_books(self):   # 31 Dec: Alerts shows and hides itself; the books would hide it as nobody's
        self.assertIn('{ &s_alerts, "Alerts", .sheet = true, .freed = watch_freed, .busy = watch_sheet_busy }', TABLE)
        self.assertIn("if (APPS[i].sheet || ", func(NAV, "static void panels_tidy(void)\n{"))
        self.assertIn("!APPS[i].sheet && panel_showing(*APPS[i].panel)", func(NAV, "bool nav_home_settled(void)\n{"))


NULLS = r"""
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
typedef struct { int y; } lv_obj_t;
static lv_obj_t A, *s_panel;
#define LV_ABS(x) abs(x)
static int lv_obj_get_style_translate_y(lv_obj_t *o, int p) { return o->y; }   // (none: a crash, as the real one)
static bool panel_showing(lv_obj_t *o) { return o != NULL; }
static bool panel_moving(lv_obj_t *o) { return false; }
static void panel_slide(lv_obj_t *o, int to, bool h) { }
static void panel_leave(int to) { s_panel = NULL; }   // the books: no open one from here
#include "sheet_rest.h"
%s
static const sheet_t T[] = { { "app", app_at, app_loose, app_finish } };
int main(void)
{
    int64_t since = 0;
    s_panel = &A; A.y = 350;
    sheets_rest(T, 1, false, 1000, &since);
    const sheet_t *s = sheets_rest(T, 1, false, 1200, &since);
    if (!s || s_panel) return 1;
    int at = (int)(s->at() * 100);
    return at >= 24 && at <= 25 && !app_loose() ? 0 : 2;
}
"""


class LetGo(unittest.TestCase):
    def test_an_app_let_go_to_shut_is_not_looked_at_after(self):   # sheets_tick says where it was: by then none is open
        d = pathlib.Path(tempfile.mkdtemp())
        code = NAV[NAV.index("static float app_at(void)"):NAV.index("static const sheet_t SHEETS[]")]
        (d / "n.c").write_text(NULLS % code)
        subprocess.run(["cc", "-w", f"-I{FW}", "-o", str(d / "n"), str(d / "n.c"), "-lm"], check=True)
        self.assertEqual(subprocess.run([str(d / "n")]).returncode, 0)

    def test_a_tap_whose_button_went_does_nothing(self):   # ui_press.c: its action waits 220 ms on a timer that holds k
        press = (FW / "ui_press.c").read_text()
        free = func(press, "static void then_free(")
        self.assertLess(free.index("lv_timer_delete(t)"), free.index("heap_caps_free(k)"))


BANDS = r"""
#include <stdio.h>
#include "lvgl.h"
#include "ui_backdrop.h"
bool ui_layer_drain(lv_layer_t *l, const char *w) { return true; }
static ui_backdrop_t bd;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static uint8_t buf[466 * 40 * 2];
int main(void)
{
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    lv_obj_t *first = ui_backdrop_create(&bd, lv_screen_active(), 466);
    int bad = 0;
    for (int k = 0; k < 20; k++) {   // an app with the shared bands: opened, closed, freed; then another takes them
        lv_obj_t *app = lv_obj_create(lv_screen_active()), *v = ui_backdrop_create(&bd, app, 466);
        bad += bd.more != v;
        lv_obj_delete(app);
        bad += bd.more != NULL || bd.box != first;
        ui_backdrop_free(&bd);
        bad += !ui_backdrop_set(&bd, 0x102030, 0x405060, 0x708090, 0);
    }
    lv_obj_t *app = lv_obj_create(lv_screen_active()), *v = ui_backdrop_create(&bd, app, 466);
    lv_obj_delete(first);   // the first view's: the other is told alone
    bad += bd.box != v || bd.more;
    lv_obj_delete(app);
    bad += bd.box || bd.more || ui_backdrop_set(&bd, 1, 2, 3, 0);
    printf("bad %d", bad);
    return 0;
}
"""


@unittest.skipUnless(H.available(), "needs LVGL's source")
class SharedBands(unittest.TestCase):
    def test_a_freed_view_is_not_drawn_on(self):   # 31 Dec: Voice notes' and Alerts' go with their screens
        with tempfile.TemporaryDirectory() as t:
            (pathlib.Path(t) / "esp_heap_caps.h").write_text("#pragma once\n#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 0\n"
                "#define heap_caps_malloc(n, c) malloc(n)\n#define heap_caps_free free\n#define heap_caps_get_free_size(c) ((size_t)4000000)\n")
            self.assertEqual(H.run(BANDS, FW / "ui_backdrop.c", FW / "music_logic.c", f"-I{t}"), "bad 0")


ALERTS_MORE = r"""
static lv_obj_t *s_list_strip, *s_stack_bg, *s_under, *s_under_in, *s_ac_other, *s_ac_other_l, *s_ac_all, *s_pull_img, *s_pull_cover, *s_dt_card;
static lv_timer_t *s_dt_timer; static bool s_pulling, s_sheet_drag, s_list_stale; static uint16_t *s_pull_px; static int64_t s_ac_other_until; static int s_sw_y;
#define GONE(x) memset(&(x), 0, sizeof(x))
static uint8_t strip[466 * 40 * 2] __attribute__((aligned(64))); static int fills; static void list_fill(void) { fills++; fill(); }
@@FREED@@
static void opened(void) {   // what list_open and the rest of an open put on the top layer and home's screen
    if (!s_list) {
        s_list = box(lv_layer_top(), 466, 466, 0, 0x101020); lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
        lv_display_add_event_cb(lv_display_get_default(), rest_refr_cb, LV_EVENT_REFR_START, NULL);
        s_list_strip = lv_obj_create(lv_layer_top());
    }
    if (!s_stack_bg) s_stack_bg = lv_obj_create(lv_layer_top());
    if (!s_under) { s_under = lv_obj_create(lv_layer_top()); s_under_in = lv_obj_create(s_under); }
    if (!s_ac_other) { s_ac_other = lv_obj_create(lv_layer_top()); s_ac_other_l = lv_label_create(s_ac_other); }
    if (!s_pull_img) { s_pull_img = lv_obj_create(lv_layer_top()); lv_image_create(s_pull_img); }
    if (!s_pull_cover) s_pull_cover = lv_obj_create(lv_screen_active());
    s_view = W_LIST; fill(); }
static void closed(bool clean) { cards_unbake(); s_view = W_NONE; if (clean) { rest_free(); lv_obj_clean(s_list); s_filled_page = -1; } }
static int objs(void) { return lv_obj_get_child_count(lv_layer_top()) + lv_obj_get_child_count(lv_screen_active()); }
static int timers(void) { int n = 0; for (lv_timer_t *t = lv_timer_get_next(NULL); t; t = lv_timer_get_next(t)) n++; return n; }
int main(void) {
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof(strip), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    s_list = NULL; some(12, 5);
    const int o0 = objs(), t0 = timers(), e0 = lv_display_get_event_count(d); int bad = 0, busy = 0;
    for (int k = 0; k < 40; k++) {   // closed after any number of its steps, with everything late still to come
        freeb = 8 << 20; opened(); busy += watch_sheet_busy();
        for (int i = 0; i < k; i++) { T += 20; lv_timer_handler(); }
        if (k % 3 == 0) lv_async_call(rest_clean, NULL);
        if (k % 4 == 0) lv_async_call(list_fill_async, NULL);   // (a watch swiped away as it closed)
        if (k % 5 == 0) lv_obj_delete_async(lv_obj_get_child(s_list, 1));
        closed(k % 2);
        s_ac_other_until = 5; s_card_busy = true; s_sw_y = 466;
        busy -= !watch_sheet_busy();
        const int f = fills;
        lv_obj_delete(s_list); watch_freed();   // apps_free
        bad += s_list || s_ac_other_until || s_card_busy || s_sw_y || !s_list_stale || s_filled_page != -1;
        bad += objs() != o0; bad += timers() - t0 > 3;   // (the two calls above still wait, and rest_drop's own: each is a timer of LVGL's)
        bad += lv_display_get_event_count(d) != e0; bad += live != 0;
        rest_show(); rest_drop(); cards_unshow(false); rest_clean(NULL);
        lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL);
        for (int i = 0; i < 5; i++) { T += 20; lv_timer_handler(); }
        bad += fills != f || timers() != t0 || objs() != o0;
    }
    printf("bad %d busy %d", bad, busy);
    return 0; }
"""


@unittest.skipUnless(H.available(), "needs LVGL's source")
class AlertsGone(unittest.TestCase):
    """watch.c's own freed() after a real list of cards, in real LVGL, freed memory overwritten: 40 closes, each with what comes late."""
    def test_freed_and_everything_late(self):
        w = (FW / "watch.c").read_text()
        p = AFS.prog()
        more = ALERTS_MORE.replace("@@FREED@@", re.search(r"^static void list_fill_async.*$", w, re.M)[0] + "\n"
                                   + w[w.index("bool watch_sheet_busy(void) {"):w.index("static const char *page_name(void) {")])
        os.environ["MallocScribble"] = "1"
        try:
            out = H.run(p[:p.index("int main(void) {")] + more, *(FW / f"inter_{f}.c" for f in ("semibold_17", "semibold_24", "regular_23", "semibold_15", "bold_28")))
        finally:
            del os.environ["MallocScribble"]
        self.assertTrue(out.endswith("bad 0 busy 0"), out)


if __name__ == "__main__":
    unittest.main()
