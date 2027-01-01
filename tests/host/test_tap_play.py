"""30 Dec: playing again on Now did nothing. The Mac was asked first, the speaker was silent for 40 s, and one call with no
answer ended it. Now a finger's order goes straight to the speaker and is watched as one by voice is. The real code from music.c on
a made-up clock, with a made-up Mac and speaker. Nothing is sent anywhere."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/main"
M = (FW / "music.c").read_text()
cut = lambda a, b: M[M.index(a):M.index(b, M.index(a))]  # noqa: E731

PRE = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "sonos_find_logic.h"
#include "music_ask_logic.h"
static bool for_test(void) { return false; }   // (no silent test here: test_silent.py)
static bool sd_group_muted(bool *plays) { (void)plays; return true; }
static void sonos_test_lifted(void) { }
static atomic_llong s_test_order_ms, s_other_order_ms;
typedef enum { SD_PLAY_NOT_SENT, SD_PLAY_REFUSED, SD_PLAY_ADDING, SD_PLAY_UNSURE, SD_PLAY_PLAYS } sd_play_t;
typedef enum { SD_LEAD_KEPT, SD_LEAD_MOVED, SD_LEAD_LOST } sd_lead_t;
typedef enum { FIND_STARTED, FIND_NOT_FOUND, FIND_NO_SIGNIN, FIND_SIGNIN_ENDED, FIND_FAILED, FIND_UNSURE, FIND_IN_CALL, FIND_NO_MEMORY, FIND_DROPPED } find_t;
#define FIND_ROOM_MAX 128
#define FIND_MS 20000
#define HEARD_MS 15000
#define HEARD_GAP 700
#define HEARD_QUIET_MS 30000
static bool job_waits(void) { return false; }
#define HEARD_LOGS 6
#define FAST_POLL_MS 4000
#define MBUF 64
#define HTTP_METHOD_POST 1
#define MALLOC_CAP_SPIRAM 1
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY 0
#define xSemaphoreTake(a, b) ((void)0)
#define xSemaphoreGive(a) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define vTaskDeleteWithCaps(x) ((void)0)
enum { J_RECENTS };
static int64_t ms = 1000000, T0 = 1000000, s_fast_until; static atomic_uint s_asked; static atomic_uint s_ask; static sf_mark_t s_mark_was, s_mark_is;
static char logs[9000], s_find_was[224], s_find_group[SF_GROUP_MAX], s_play_uri[8], s_play_meta[8], s_play_room[40], s_play_group[8]; static int s_mu, s_last_status;
static struct { struct { bool ok; char error[96]; } now; bool fresh_now; } D, *s_d = &D; static bool s_open;
static volatile int s_play_res; static volatile bool s_play_again; static char s_play_why[48];
static struct { char group[SF_GROUP_MAX]; } s_voice;
/* the made-up world, ms after the tap (0: never): silent from from till deaf; an unanswered list lands at lands; the user presses at press; a call at calls;
   mac: -1 no answer, 0 can't, 1 plays; refuse: the speaker says no; gone: it can't even be reached */
int from, deaf, lands, press, calls, mac, refuse, gone, slow, mac_late, moves, lost;
int n_nudges, n_orders, n_mac, n_play, n_rest, retried_shown; static int64_t plays_at; static bool playing; static sf_mark_t sp = { true, "STOPPED", "G:1", "L", "q", "0:00:00", 59, 29, 1 };
static int64_t now_ms(void) { return ms; }
static int64_t in(void) { return ms - T0; }
static void tick(int d)
{
    ms += d;
    if (press && in() >= press) { press = 0; atomic_fetch_add(&s_asked, 1); }
    if (lands && in() >= lands) { lands = 0; sp.songs += 50; sp.update++; }
    if (plays_at && ms >= plays_at) { plays_at = 0; playing = true; strcpy(sp.state, "PLAYING"); sp.update++; }
    if (s_play_again) retried_shown = 1;
}
static void vTaskDelay(int d) { tick(d); }
static bool live_busy(void) { return calls && in() >= calls; }
static bool silent(void) { return in() >= from && in() < deaf; }
static void use_log(const char *f, ...) { size_t k = strlen(logs); va_list a; va_start(a, f); vsnprintf(logs + k, sizeof(logs) - k, f, a); va_end(a); strcat(logs, "\n"); }
static void sd_ask_again(void) {} static void sd_miss_clear(void) {} static const char *sd_miss(void) { return "no answer"; }
static bool sd_ready(void) { return !gone; } static const char *sd_room(void) { return "Den"; } static bool recent_uri_rooms(const char *id) { return !strcmp(id, "r1"); } static bool recent_quiet(void) { return true; }
static void here_room(char *o, size_t n) { snprintf(o, n, "Den"); }
// No room that starts by itself here (test_start_on.py has one)
static char s_want[8], s_apart_now[8], s_take[8];
static bool s_unsure, s_gather;
static const char *sd_first_name(void) { return ""; }
static bool sd_first_here(char *n, size_t l, bool f) { (void)n; (void)l; (void)f; return false; }
static bool sd_first_of(const char *n) { (void)n; return false; }
static bool sd_first_waits(void) { return false; }
static bool sd_first_late(void) { return false; }
static bool sd_select(const char *r) { (void)r; return true; }
static void sd_first_plays(const char *pos) { (void)pos; }
static void first_joins(void) {}
typedef int sd_form_t;
static int sd_form(const char *a, const char *b, const char *c, bool d, bool e, char *t, size_t n) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)t; (void)n; abort(); }
enum { SD_FORMED };
static void sd_first_new(void) {}
static void sd_first_back(void) {}
static void sd_join_stop(void) {}
static void head_start(void) {}
#define play_first(where) sd_play(s_play_uri, s_play_meta, where, NULL)
static sd_lead_t sd_lead_better(const char *l) { (void)l; return lost ? SD_LEAD_LOST : SD_LEAD_KEPT; }
static void sd_lead_failed(const char *l) { (void)l; }
#define SD_HOLDS 2
static bool sd_awake(const char *l);
static bool s_hold1; static char s_hold1_lead[40];
#define sd_hold_ask(i, l) (snprintf(s_hold1_lead, sizeof(s_hold1_lead), "%s", l), s_hold1 = true)
#define sd_hold_wait(ms) (s_hold1 = false, sd_awake(s_hold1_lead) ? 1 : -1)
#define sd_hold_drop(i) ((void)(i))
static bool sd_awake(const char *l) { (void)l; bool q = silent(); tick(q ? 2500 : 20); return !q; }
static bool sd_mark(sf_mark_t *m, const char *l) { (void)l; bool q = silent(); tick(q ? 2500 : 60); memset(m, 0, sizeof(*m)); if (q) return false; *m = sp; return true; }
static sd_play_t sd_play(const char *u, const char *me, const char *w, const char *g)
{
    (void)u; (void)me; (void)w; (void)g;
    if (gone) return SD_PLAY_NOT_SENT;
    n_orders++;
    if (refuse) { tick(200); return SD_PLAY_REFUSED; }
    if (silent()) { tick(10000); return SD_PLAY_ADDING; }
    n_play++; tick(900); sp.songs = 50; sp.update++; plays_at = ms + slow;
    return SD_PLAY_PLAYS;
}
static sd_play_t sd_play_rest(const char *l, int songs) { if (strcmp(l, "L") || songs != 29) return SD_PLAY_ADDING; n_rest++; n_play++; tick(300); plays_at = ms + slow; return SD_PLAY_PLAYS; }
static int64_t s_sent_ms;
static sd_play_t s_tap_sent; static bool s_pressed;
static bool sd_group_exact(const char *w, char *o, size_t n) { (void)w; (void)n; o[0] = 0; return false; }
static bool sd_group_id(char *o, size_t n) { snprintf(o, n, "G:1"); return !silent(); }
static bool direct_state(char *b) { (void)b; tick(silent() ? 2500 : 60); return !silent(); }
static void find_now(char *o, size_t n, bool *on) { *on = playing; snprintf(o, n, playing ? "Paper Boats||" : "||"); }
static void voice_now(char *o, size_t n) { snprintf(o, n, "Playing Paper Boats"); }
static void url_encode(char *d, size_t n, const char *s) { snprintf(d, n, "%s", s); }
static int request_to(const char *p, int m, char *b, int c, int t, bool f)
{
    (void)m; (void)b; (void)c; (void)f;
    if (strcmp(p, "/music/play?id=r1&room=Den")) abort();
    n_mac++; tick(mac < 0 ? t : 1500); s_last_status = mac < 0 ? 0 : mac ? 200 : 500;
    if (mac > 0 || mac_late) { n_play++; plays_at = ms + mac_late; }
    return mac > 0 ? 10 : -1;
}
static bool parse_summary(const char *b) { (void)b; return true; }
static void sd_join_hold(int t) { (void)t; } static int sd_join_step(void) { return -1; } static void sd_with_lead(int *i, int *a) { *i = *a = 0; } static const char *sd_refused(void) { return ""; }
static bool sd_start(const char *l) { (void)l; n_nudges++; tick(200); plays_at = ms + 300; return true; } static _Atomic(const char *) s_ask_why;
static bool post_job(int k, const char *a, const char *v) { (void)k; (void)a; (void)v; return true; }
static void pill_again(void) { abort(); } static void pill_off(void) { abort(); }
static find_t sonos_find_if(const char *q, const char *g, int w, bool (*ok)(void)) { (void)q; (void)g; (void)w; (void)ok; abort(); }
static int s_q; static int uxQueueMessagesWaiting(int q) { (void)q; return 1; }
typedef void (*task_t)(void *); static task_t made;
static int xTaskCreateWithCaps(task_t f, const char *n, int s, void *a, int p, void *h, int c) { (void)n; (void)s; (void)a; (void)p; (void)h; (void)c; made = f; return pdPASS; }
static void ask_set(unsigned n, music_ask_t to) { (void)to; if (n) abort(); }
"""
ASK = r"""
static bool voice_ask(const char *a, const char *room, const char *q, int v, char *t, size_t n)
{
    char b[MBUF];
    (void)v; t[0] = 0;
    if (!strcmp(a, "heard")) voice_heard(room, b, t, n);
    else if (!strcmp(a, "look")) voice_look(b, t, n);
    else if (!strcmp(a, "order")) tap_order(q, b, t, n);
    else if (!strcmp(a, "rest")) tap_rest(t, n);
    else abort();
    return true;
}
static bool voice_ask_at(const char *a, const char *r, const char *q, int v, char *t, size_t n, char *g, char *w)
{ (void)r; (void)q; (void)v; (void)n; (void)w; if (strcmp(a, "lead")) abort(); lead_next(); t[0] = 0; snprintf(g, SF_GROUP_MAX, "%s", s_voice.group); return true; }
"""
POST = r"""
int run(void) { char b[MBUF]; tap_play("r1", atomic_load(&s_asked), b); while (made) { task_t f = made; made = NULL; f(NULL); } return s_play_res; }
int now_plays(void) { for (int i = 0; i < 200; i++) tick(500); return playing; }
const char *logged(void) { return logs; }
const char *why(void) { return s_play_why; }
int toast(void) { return atomic_load(&s_tap_toast); }
int took(void) { return (int)in(); }
bool idle(void) { return !atomic_load(&s_watching) && !s_tap_on; }
"""


class TapPlay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp, cls.n = tempfile.TemporaryDirectory(), 0
        src = (PRE + cut("static struct { unsigned asked; int64_t at; bool started", "// ---- any music by name (sonos_find.h)")
               + cut("// ---- a finger's order (a Recent card", "// ---- the same words again (wishes_logic.h)") + "static void wish_plays(void) {}\n" + ASK
               + "#define WATCH_MS 40000\n#define WATCH_GAP_MS 2000\n"
               + cut("static bool try_look(char *text, size_t n)", "// The screen's words when it doesn't play and nobody listens any more (nav_toast") + POST)
        src = src.replace("#define WATCH_MS     40000\n#define WATCH_GAP_MS 2000\n", "")
        c, cls.so = pathlib.Path(cls.tmp.name, "a.c"), pathlib.Path(cls.tmp.name, "a.so")
        c.write_text(src)
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-Wall", "-Werror", "-Wno-unused", "-Wno-format-truncation",
                        "-I", str(FW), "-o", str(cls.so), str(c), *(str(FW / f) for f in ("sonos_find_logic.c", "music_logic.c", "music_ask_logic.c")), "-lm"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def tap(self, **k):
        type(self).n += 1
        so = pathlib.Path(self.tmp.name) / f"{self.n}.so"
        so.write_bytes(self.so.read_bytes())
        c = self.c = ctypes.CDLL(str(so))
        c.logged.restype = c.why.restype = ctypes.c_char_p
        c.idle.restype = ctypes.c_bool
        for a, b in {"mac": -1, "slow": 700, **k}.items():
            ctypes.c_int.in_dll(c, a).value = b
        res = c.run()
        self.log, self.why, self.took = c.logged().decode(), c.why().decode(), c.took()
        got = lambda n: ctypes.c_int.in_dll(c, n).value  # noqa: E731
        self.orders, self.macs, self.sent_play, self.rest = got("n_orders"), got("n_mac"), got("n_play"), got("n_rest")
        self.retried = got("retried_shown")
        self.assertTrue(c.idle())
        self.assertLessEqual(self.orders, 2)
        self.assertLessEqual(self.sent_play, 1)              # never two orders that play
        self.assertNotIn("Paper", self.log)
        self.assertNotIn("Den", self.log)                    # no names in the log
        self.assertLess(self.took, 150000)                   # before Now's card gives up on it
        return res

    def test_all_good_the_mac_is_never_asked(self):
        self.assertEqual((self.tap(), self.orders, self.macs, self.why, self.retried), (1, 1, 0, "", 0))
        self.assertLess(self.took, 4000)

    def test_this_morning_a_speaker_silent_for_a_while_gets_one_more(self):
        self.assertEqual((self.tap(**{"from": 30, "deaf": 25000}), self.orders, self.macs, self.retried), (1, 2, 0, 1))
        self.assertIn("trying once more", self.log)

    def test_silent_before_the_order_is_waited_for_not_sent_into(self):
        self.assertEqual((self.tap(deaf=15000), self.orders, self.macs, self.retried), (1, 1, 0, 0))

    def test_silent_all_the_way_says_who(self):
        self.assertEqual((self.tap(deaf=10 ** 7), self.orders, self.macs, self.why), (-1, 0, 1, "Den didn't answer"))
        self.assertEqual((self.tap(**{"from": 30, "deaf": 10 ** 7}), self.orders, self.macs, self.why), (-1, 1, 0, "Den didn't answer"))
        self.assertEqual(self.c.toast(), 1)                  # said on the glass if its card has gone

    def test_its_list_goes_in_late_no_second_order(self):
        self.assertEqual((self.tap(**{"from": 30, "deaf": 14000, "lands": 13000}), self.orders, self.rest, self.sent_play), (1, 1, 1, 1))

    def test_a_slow_start_needs_no_second(self):
        self.assertEqual((self.tap(slow=20000), self.orders, self.sent_play), (1, 1, 1))

    def test_refused_the_mac_has_its_favorite(self):
        self.assertEqual((self.tap(refuse=1, mac=1), self.orders, self.macs), (1, 1, 1))
        self.assertEqual((self.tap(refuse=1, mac=0), self.macs, self.why), (-1, 1, "Sonos can't play it"))

    def test_nothing_sent_then_the_mac_and_a_silent_mac_that_starts_late(self):
        self.assertEqual((self.tap(gone=1, mac=1), self.orders, self.macs), (1, 0, 1))
        self.assertEqual((self.tap(gone=1, mac=0), self.why), (-1, "Den didn't answer"))
        self.assertEqual((self.tap(gone=1, mac=-1, mac_late=9000), self.orders, self.macs, self.sent_play), (1, 0, 1, 1))

    def test_rooms_that_dont_agree_start_nothing(self):
        self.assertEqual((self.tap(lost=1, mac=1), self.orders, self.macs, self.why), (-1, 0, 0, "Rooms still regrouping"))

    def test_another_press_or_a_call_ends_it_quietly(self):
        for k in ("press", "calls"):
            for at in (12000, 20000, 30000):
                self.assertEqual((self.tap(**{"from": 30, "deaf": 10 ** 7, k: at}), self.orders, self.why), (2, 1, ""), (k, at))

    def test_in_the_build(self):
        w = M[M.index("static void worker(void *arg)"):]
        j = w[w.index("case J_AGAIN:"):w.index("case J_ROOM:")]
        self.assertEqual(j.count("tap_play(j.v, j.asked, buf);"), 1)
        self.assertNotIn("request", j)                       # no Mac before the speakers
        for gone in ("mac_fresh", "MAC_FRESH_MS", "mac_tried"):
            self.assertNotIn(gone, M)
        self.assertNotIn("s_tap", (FW / "now.c").read_text())   # closing Now can't touch it
        self.assertIn("music_again_why(why, sizeof(why));", (FW / "now.c").read_text())
        d = (FW / "sonos_direct.c").read_text()
        self.assertIn("if (!first && *s_err) {", d)          # another form only after a no
        self.assertIn("!first && *s_err && sp_queue_alt(", d)
        self.assertIn("*s_err ? SD_PLAY_REFUSED : SD_PLAY_ADDING;", d)
        py = (ROOT / "companion/puffs_sonos.py").read_text()
        self.assertEqual(len(re.findall(r'if "didn\'t answer" in str\(e2?\):\n\s+raise', py)), 2)   # nor on the Mac


if __name__ == "__main__":
    unittest.main()
