import pathlib
"""Now on real LVGL, with a finger (30 Dec): how it scrolls, when it closes, and the music card's button. Made-up cards; the speakers
are stubs that only note what they were asked."""
import unittest

import lvgl_host as H
import now_host as N

READ = H.FW

BODY = r"""
static int y(void) { return (int)lv_obj_get_scroll_y(page()); }
static lv_obj_t *kid(int h, int k) { for (uint32_t i = 0; i < lv_obj_get_child_count(page()); i++) { lv_obj_t *c = lv_obj_get_child(page(), i); if (lv_obj_get_height(c) == h && !k--) return c; } return NULL; }
static int top_(int k) { lv_area_t a; lv_obj_get_coords(kid(104, k), &a); return a.y1; }
static int lit(int y0, int y1) { int n = 0; for (int i = y0 * 466; i < y1 * 466; i++) n += fb[i] == 0xFFFF; return n; }
#define SAY(n, ...) printf(n ": "); printf(__VA_ARGS__); printf("\n")
int main(void)
{
    start();
    static const struct { int seed, n; } S[] = { { 2 | 4 | 16, 3 }, { 2 | 4, 2 }, { 2, 1 } };
    for (int i = 0; i < 3; i++) {
        const int n = S[i].n; lv_area_t b;
        open_(S[i].seed); lv_obj_get_coords(kid(NOW_BATT_H, 0), &b);
        printf("rest%d:", n); for (int k = 0; k <= n; k++) printf(" %d", top_(k)); printf(" battery %d\n", top_(0) - b.y2 - 1);
        swipe(380, 120); printf("end%d:", n); for (int k = 0; k <= n; k++) printf(" %d", top_(k)); printf(" closed %d pulled %d\n", CLOSED, PULLED);
        swipe(380, 120); SAY("next", "closed %d y %d", CLOSED, y()); CLOSED = PULLED = 0;
        swipe(150, 400); SAY("back", "y %d closed %d", y(), CLOSED);
    }
    open_(2048); swipe(380, 120); SAY("alone", "closed %d scrolls %d", CLOSED, now_scrolls()); CLOSED = PULLED = 0;
    /* one long swipe, past the end: it never also closes */
    open_(2 | 4 | 16); drag(233, 440, 233, 20, 300); SAY("long", "y %d pulled %d", y(), PULLED); up(); run(900); SAY("long up", "y %d closed %d", y(), CLOSED);
    /* let go partway: the nearer end */
    open_(2 | 4 | 16); drag(233, 300, 233, 250, 200); at(233, 250); run(200); SAY("a bit", "y %d pics %d", y(), pics()); up(); run(20); SAY("settling", "moving %d", now_scroll_moving()); run(900); SAY("a bit up", "y %d pics %d", y(), pics());
    drag(233, 300, 233, 210, 200); run(200); up(); run(900); SAY("more up", "y %d pics %d", y(), pics());
    swipe(200, 420);
    /* the pictures come while a finger is down, but for the card it's on; they show at the scroll's first step; let go or a slide on brightness: none are left */
    at(233, 250); run(120); const int ahead = now_scroll_pics(); up(); run(40); SAY("ahead", "%d shown %d left %d", ahead, pics(), now_scroll_pics());
    at(233, 250); run(120); at(233, 262); run(20); at(233, 240); run(20); SAY("first step", "shown %d", pics()); up(); run(900);
    swipe(380, 120); at(150, 344); run(120); SAY("on brightness", "%d", now_scroll_pics()); up(); run(900); swipe(200, 420);
    /* a tap that stops it does nothing else, wherever it lands; then it goes on */
    drag(233, 300, 233, 210, 200); up(); run(30); const int was = y(); at(400, 330); run(60); const int held = y(); up(); run(900);
    SAY("stopped", "moved on %d still %d sent %d music %d y %d", was != 0 && was != 127, held == y() || held < 127, SENT, MUSIC_OPEN, y());
    /* grabbed midway, dragged back */
    swipe(200, 420); drag(233, 300, 233, 210, 200); up(); run(30); drag(233, 200, 233, 330, 150); up(); run(900); SAY("grabbed", "y %d pics %d", y(), pics());
    /* brightness: up and down is the page's, sideways its own */
    swipe(380, 120); LIGHT = -1;
    drag(150, 330, 155, 420, 150); up(); run(900); SAY("over it", "y %d light %d", y(), LIGHT);
    swipe(380, 120); drag(330, 340, 150, 344, 200); drag(150, 344, 150, 440, 150); SAY("slider", "y %d held %d", y(), nav_bright_held()); up(); run(900);
    SAY("slid", "y %d changed %d closed %d", y(), LIGHT > 0 && LIGHT < 100, CLOSED);
    swipe(200, 420); SAY("scrolls again", "y %d", y());
    /* no memory for pictures: its cards themselves, the same moves */
    FREE = 100 << 10; drag(233, 300, 233, 210, 200); SAY("live", "pics %d y %d", pics(), y() > 0); up(); run(900); SAY("live up", "y %d", y()); FREE = 4 << 20;
    /* made new while it's up: where it was; deleted mid-way: nothing left behind */
    drag(233, 200, 233, 260, 100); lv_obj_clean(L); up(); run(300); SAY("gone", "scrolls %d moving %d", now_scrolls(), now_scroll_moving());

    /* the button, on made-up real cards */
    PLAYS = true; open_(0); SENT = -1;
    #define TAP(x, y) at(x, y); run(40); up(); run(400)
    const int mx = 418, my = 240;
    SAY("cards", "%d", (int)(top_(0)));
    HAPTIC = 0; TAP(mx, my); SAY("pause", "sent %d music %d again %d haptic %d", SENT, MUSIC_OPEN, AGAIN, HAPTIC); pic("/dev/null"); int a = lit(188, 292);
    SENT = -1; TAP(mx, my); SAY("twice", "sent %d", SENT);
    RES = -1; run(2000); again_(); SAY("refused", "changed %d", now_changed()); run(9000); again_();
    PLAYS = false; PAUSED = true; RES = 1; again_(); again_(); SENT = -1; run(9000); again_(); TAP(mx, my); SAY("play", "sent %d music %d", SENT, MUSIC_OPEN);
    PLAYS = true; PAUSED = false; RES = 1; again_(); run(9000); again_(); SENT = -1;
    TAP(200, my); SAY("elsewhere", "sent %d music %d", SENT, MUSIC_OPEN);
    PLAYS = PAUSED = false; LAST = true; MUSIC_OPEN = 0; now_seed(0); open_(0); TAP(mx, my); SAY("last", "again %d music %d sent %d", AGAIN, MUSIC_OPEN, SENT);
    TAP(150, my); SAY("last elsewhere", "again %d music %d", AGAIN, MUSIC_OPEN);
    /* made-up cards: no tap does anything */
    AGAIN = MUSIC_OPEN = 0; open_(2); TAP(mx, my); TAP(200, my); open_(8); TAP(mx, my); TAP(200, my); SAY("made-up", "%d %d %d", SENT, AGAIN, MUSIC_OPEN);
    /* the bars: their own box only, and only while nothing else goes on */
    LAST = false; open_(2); run(400); DRAWN = 0; run(1000); SAY("bars", "%d px", DRAWN);
    AWAKE = false; run(100); DRAWN = 0; run(1000); SAY("asleep", "%d px", DRAWN); AWAKE = true;
    sheet_drag = true; run(100); DRAWN = 0; run(1000); SAY("pulled", "%d px", DRAWN); sheet_drag = false;
    drag(233, 300, 233, 270, 100); at(233, 270); run(100); DRAWN = 0; run(1000); SAY("scrolled", "%d px", DRAWN); up(); run(900);
    open_(2 | 2048); run(400); DRAWN = 0; run(1000); SAY("paused", "%d px", DRAWN);
    return 0;
}
"""


@unittest.skipUnless(H.available(), "no LVGL here")
class Page(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out, _ = N.build(BODY)
        cls.say = {}
        for x in cls.out.splitlines():
            if ": " in x:
                cls.say.setdefault(*x.split(": ", 1))

    def eq(self, **k):
        for n, v in k.items():
            self.assertEqual(self.say[n.replace("_", " ")], v, n + "\n" + self.out)

    def test_where_things_are(self):          # 30 Dec 3:18 PM: 50% more room, brightness out of sight till it's scrolled to
        self.eq(rest3="62 181 300 470 battery 18", rest2="128 247 470 battery 84", rest1="188 470 battery 144")
        self.eq(end3="-65 54 173 292 closed 0 pulled 0", end2="54 173 292 closed 0 pulled 0", end1="114 233 closed 0 pulled 0")

    def test_reaching_the_end_never_closes_the_next_swipe_does(self):
        self.eq(next="closed 1 y 127", back="y 0 closed 0", alone="closed 1 scrolls 0", long_up="y 127 closed 0")
        self.assertRegex(self.say["long"], r"^y 20\d pulled 0$")      # it stretches past the end as every list does, and comes back to it

    def test_let_go_partway(self):
        self.assertRegex(self.say["a bit"], r"^y (3\d|4\d) pics [1-4]$")
        self.eq(settling="moving 1", a_bit_up="y 0 pics 0", more_up="y 127 pics 0", grabbed="y 0 pics 0", live="pics 0 y 1", live_up="y 127")

    def test_pictures_are_there_before_the_first_step(self):   # its first frame stood still for 41 to 61 ms (30 Dec 5:08 PM)
        self.eq(ahead="3 shown 0 left 0", first_step="shown 4", on_brightness="0")

    def test_a_touch_that_stops_it_is_no_tap(self):
        self.eq(stopped="moved on 1 still 1 sent -1 music 0 y 127")

    def test_brightness(self):                # decided once a touch
        self.eq(over_it="y 0 light -1", slider="y 127 held 1", slid="y 127 changed 1 closed 0", scrolls_again="y 0")

    def test_gone_midway(self):
        self.eq(gone="scrolls 0 moving 0")

    def test_the_button(self):
        self.eq(pause="sent 1 music 0 again 0 haptic 1", twice="sent -1", play="sent 0 music 0", elsewhere="sent -1 music 1",
                last="again 1 music 0 sent -1", last_elsewhere="again 1 music 1")
        self.assertEqual(self.say["made-up"], "-1 0 0")

    def test_the_bars_draw_only_their_box(self):
        px = {k: int(self.say[k].split()[0]) for k in ("bars", "asleep", "pulled", "scrolled", "paused")}
        self.assertTrue(10 * 25 * 30 <= px.pop("bars") <= 16 * 26 * 31, self.out)
        self.assertEqual(set(px.values()), {0}, self.out)

    def test_its_scroll_is_measured_as_its_own(self):   # its events go up to the list, which began "alerts scroll" first: no fps for Now's (30 Dec)
        m = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/ui_meas.c").read_text()
        cb = m[m.index("static void scroll_cb(lv_event_t *e)"):]
        self.assertLess(cb.index("lv_event_get_target(e) != lv_event_get_current_target(e)"), cb.index("ui_meas_begin(name)"))

    def test_in_the_build(self):
        c, l, w, nav = ((READ / f).read_text() for f in ("CMakeLists.txt", "extram.lf", "watch.c", "nav.c"))
        for f in ('"now_scroll.c"', '"now_bars.c"'):
            self.assertIn(f, c)
        self.assertIn("now_scroll (extram_bss)", l)
        self.assertIn("if (now_scroll_end()) flick_close(", w)
        self.assertIn("now_scroll_settle();", H.func(w, "static bool close_lift_begin(") if "static bool close_lift_begin(" in w else w)
        self.assertIn("|| now_scroll_moving()", w)
        self.assertEqual(nav.count("now_scroll_hold("), 2)


if __name__ == "__main__":
    unittest.main()
