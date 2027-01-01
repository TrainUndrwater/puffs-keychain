"""29 Dec: Sonos said it played, the leader was silent for 17 s and then stood there with its old queue; the next
order to the same group worked. One guarded second order: the real rule (sonos_find_logic.c) and the real voice_watch from
music.c, on a made-up clock, with a made-up speaker and search. Nothing is sent anywhere."""
import ctypes
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
STARTED, NOT_FOUND, UNSURE, IN_CALL, DROPPED = 0, 1, 5, 6, 8

PRE = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "sonos_find_logic.h"
STATUS_H
static bool for_test(void) { return false; }   // (no silent test here: test_silent.py)
static bool sd_first_waits(void) { return false; }   // (no room that starts by itself: test_start_on.py)
static int first_left(void) { return 1; }
static const char *sd_first_name(void) { return ""; }
static atomic_llong s_test_order_ms, s_other_order_ms;
#define FIND_ROOM_MAX 128
#define FIND_QUERY_MAX 80
typedef enum { FIND_STARTED, FIND_NOT_FOUND, FIND_NO_SIGNIN, FIND_SIGNIN_ENDED, FIND_FAILED, FIND_UNSURE, FIND_IN_CALL, FIND_NO_MEMORY, FIND_DROPPED } find_t;
#define FIND_MS 20000
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY 0
#define xSemaphoreTake(a, b) ((void)0)
#define xSemaphoreGive(a) ((void)0)
static int64_t ms; static bool call; static atomic_uint s_asked; static sf_mark_t s_mark_was, s_mark_is;
static char logs[8192]; static int includes, orders, pills, offs;
/* the made-up speaker: silent from the order until `deaf`, then as set; the second order or the clock may change it */
static sf_mark_t before = { true, "STOPPED", "G:1", "L", "queue#0", "0:00:00", 59, 29, 1, false };
int deaf, late, press, calls, find_gives, works, search_ms, no_mark; sf_mark_t set;
static int64_t now_ms(void) { return ms; }
static bool live_busy(void) { return call || (calls && ms >= calls); }
static void tick(int d) { ms += d; if (press && ms >= press) { press = 0; atomic_fetch_add(&s_asked, 1); } }
static void vTaskDelay(int d) { tick(d); }
static void use_log(const char *f, ...) { size_t k = strlen(logs); va_list a; va_start(a, f); vsnprintf(logs + k, sizeof(logs) - k, f, a); va_end(a); strcat(logs, "\n"); }
static bool sounds(void) { return ms >= deaf && ((late && ms >= late) || (orders && works)); }
static bool voice_ask(const char *action, const char *room, const char *q, int v, char *t, size_t n)
{
    (void)room; (void)q; (void)v;
    if (!strcmp(action, "include")) { includes++; return true; }
    int64_t end = ms + (strcmp(action, "heard") ? 100 : 15000);
    while (ms < end && !sounds()) tick(100);
    t[0] = 0;
    if (sounds()) snprintf(t, n, "Playing Paper Boats");
    else if (!strcmp(action, "heard")) snprintf(t, n, "Sonos took it, but %s", ms < deaf ? "the speakers didn't answer" : "Den isn't playing");
    s_mark_is = set;
    s_mark_is.ok = ms >= deaf && !no_mark;
    if (sounds()) { s_mark_is.update++; snprintf(s_mark_is.state, sizeof(s_mark_is.state), "PLAYING"); }
    return true;
}
int moves, lost, leads;                      /* the lead goes to another room of the group before the second order; or gets lost */
static bool voice_ask_at(const char *action, const char *room, const char *q, int v, char *t, size_t n, char *group, char *where)
{
    (void)room; (void)q; (void)v; (void)n; (void)where;
    if (strcmp(action, "lead")) return false;
    leads++; t[0] = group[0] = 0;
    tick(2000);
    if (lost) s_mark_was.ok = false;
    if (moves) { strcpy(group, "G:2"); strcpy(s_mark_was.group, "G:2"); strcpy(s_mark_was.lead, "M"); s_mark_was.update = 7; set = s_mark_was; }
    return true;
}
enum { OFFER_NONE, OFFER_OPEN, OFFER_YES, OFFER_NO }; static atomic_int s_offer; static char s_zero_line[48]; static void sd_join_hold(int t) { (void)t; } static char s_offer_with[40] = "Den";
static char again_for[200]; __attribute__((unused)) static int s_mu; static atomic_bool s_silent;
static void sonos_find_later(const char *r, const char *q) { snprintf(again_for, sizeof(again_for), "%s/%s", r, q); }
static void pill_again(void) { pills++; }
static bool q_open(void) { return false; }
static bool s_pressed;
static int64_t s_sent_ms;
static void pill_off(void) { offs++; }
static volatile bool s_play_again; static int s_tap_sent; enum { SD_PLAY_NOT_SENT, SD_PLAY_REFUSED, SD_PLAY_ADDING, SD_PLAY_UNSURE, SD_PLAY_PLAYS };
static find_t sonos_find_if(const char *q, const char *g, int w, bool (*ok)(void))
{
    (void)w;
    if (strcmp(q, "jazz") || strcmp(g, moves ? "G:2" : "G:1")) return FIND_FAILED;
    tick(search_ms);
    if (!ok()) return FIND_DROPPED;
    orders++;
    return find_gives;
}
"""
POST = r"""
#define SILENT_LATER ""
static const char *gives_why, *gives_text;
static const char *voice_any(const char *r, const char *q, char *t, size_t n) { (void)r; (void)q; snprintf(t, n, "%s", gives_text); return gives_why; }
TRY
unsigned ask(const char *text, const char *why, bool quiet, bool left)
{
    char t[600];
    unsigned n = ask_new();
    gives_text = text; gives_why = why; atomic_store(&s_silent, quiet);
    voice_try("@Den", "jazz", n, t, sizeof(t));
    if (left) ask_cancelled();
    return n;
}
void said_yes(void) { s_offer = OFFER_YES; includes = 0; strcpy(s_offer_with, "Den"); }
int brought(void) { return *s_offer_with ? includes : -1; }
void older(unsigned n) { ask_set(n, MUSIC_ASK_PLAYING); }
void put(int st) { music_ask_t was; ask_set(music_ask_status(&was), st); }
void cancel(void) { ask_cancelled(); }
unsigned number(void) { music_ask_t st; return music_ask_status(&st); }
int state(void) { music_ask_t st; music_ask_status(&st); return st; }
bool again(unsigned n) { return music_ask_again(n); }
const char *asked_again(void) { return again_for; }
const char *run(bool started, char *text)
{
    static char why[100];
    s_mark_was = before; s_try.number = ask_new();
    ms = 1000000; int64_t at = ms;
    deaf += ms; if (late) late += ms; if (press) press += ms; if (calls) calls += ms;
    tick(8000);
    snprintf(why, sizeof(why), "%s", voice_watch("jazz", "G:1", "Den", started, false, atomic_load(&s_asked), at, text, 600));
    return why;
}
void stood(const char *st, int track, const char *pos) { strcpy(before.state, st); before.track = track; strcpy(before.pos, pos); }
void stands(int track, const char *pos) { set.track = track; strcpy(set.pos, pos); }
int n_orders(void) { return orders; }
int n_pills(void) { return pills; }
int took(void) { return (int)(ms - 1000000); }
bool watching(void) { return atomic_load(&s_watching); }
const char *logged(void) { return logs; }
void mark(const char *st, const char *g, const char *l, const char *u, unsigned up, int songs)
{ set = (sf_mark_t){ true, "", "", "", "", "0:00:00", up, songs, 1, false }; strcpy(set.state, st); strcpy(set.group, g); strcpy(set.lead, l); strcpy(set.uri, u); }
"""


class Again(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        m = (FW / "music.c").read_text()
        part = m[m.index("#define WATCH_MS "):m.index("// ---- any music by name (sonos_find.h)")]
        part += m[m.index("static bool try_look("):m.index("// ---- a finger's order after it went out")]
        c, cls.so, cls.n = pathlib.Path(cls.tmp.name, "a.c"), pathlib.Path(cls.tmp.name, "a.so"), 0
        h = (FW / "music.h").read_text()
        h = '#include "music_ask_logic.h"\n' + h[h.index("unsigned music_ask_status("):h.index("// That request outlives Messages")]
        status = m[m.index("static atomic_uint s_ask;"):m.index("// ---- the home pill for music asked for in a call")]
        attempt = m[m.index("static const char *voice_try("):m.index("// ---- asked for in a call, now that it is over. If it doesn't play")]
        c.write_text(PRE.replace("STATUS_H", h) + status + part + POST.replace("TRY\n", attempt))
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror", "-Wno-unknown-warning-option",
                        "-Wno-unused-variable", "-Wno-format-truncation", "-I", str(FW), "-o", str(cls.so), str(c), str(FW / "sonos_find_logic.c"), str(FW / "music_logic.c"), str(FW / "music_ask_logic.c"), "-lm"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_(self, started=True, state="STOPPED", group="G:1", lead="L", uri="queue#0", update=59, songs=29, was=("STOPPED", 1, "0:00:00"), at=(1, "0:00:00"), **k):
        type(self).n += 1
        so = pathlib.Path(self.tmp.name) / f"{self.n}.so"
        so.write_bytes(self.so.read_bytes())
        c = self.c = ctypes.CDLL(str(so))
        c.run.restype = c.logged.restype = ctypes.c_char_p
        c.run.argtypes = [ctypes.c_bool, ctypes.c_char_p]
        c.mark(state.encode(), group.encode(), lead.encode(), uri.encode(), update, songs)
        c.stood(was[0].encode(), was[1], was[2].encode())
        c.stands(at[0], at[1].encode())
        for name, v in {"deaf": 25000, "works": 1, "search_ms": 6000, **k}.items():
            ctypes.c_int.in_dll(c, name).value = v
        text = ctypes.create_string_buffer(600)
        why = c.run(started, text).decode()
        self.log = c.logged().decode()
        self.assertFalse(c.watching())
        self.assertLessEqual(c.n_orders(), 1)
        self.assertNotIn("Paper", self.log)
        return c.n_orders(), text.value.decode(), why

    def test_a_yes_to_include_joins_once_it_plays(self):   # "Include the Den too?", answered while it was starting
        for text, why, joined in ((b"Started Paper Boats.", b"", 1), (b"Not playing yet. It starts later.", b"", 0), (b"Not played: no.", b"Not found", -1)):
            type(self).n += 1
            so = pathlib.Path(self.tmp.name) / f"{self.n}.so"
            so.write_bytes(self.so.read_bytes())
            c = ctypes.CDLL(str(so))
            c.ask.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_bool, ctypes.c_bool]
            c.said_yes()
            c.ask(text, why, False, False)
            self.assertEqual(c.brought(), joined, text)

    def test_today_a_silent_leader_with_its_old_queue_gets_one_more(self):
        n, text, _ = self.run_()
        self.assertEqual((n, text, self.c.n_pills()), (1, "Playing Paper Boats", 1))
        for said in ("first try: nothing changed; trying once more", "second try: Sonos took it", "second try: it plays"):
            self.assertIn(said, self.log)

    def test_the_second_order_goes_to_the_new_leader(self):
        n, text, _ = self.run_(moves=1)
        self.assertEqual((n, text), (1, "Playing Paper Boats"))
        self.assertEqual(ctypes.c_int.in_dll(self.c, "leads").value, 1)

    def test_no_second_order_when_the_rooms_dont_agree(self):
        self.assertEqual(self.run_(lost=1)[0], 0)

    def test_a_press_while_the_lead_moves_stops_it(self):
        self.assertEqual(self.run_(moves=1, press=26500)[0], 0)

    def test_never_a_third(self):
        for gives in (STARTED, UNSURE):
            n, text, why = self.run_(works=0, find_gives=gives)
            self.assertEqual((n, why), (1, "That music didn't start"))

    def test_every_condition_alone_stops_it(self):
        for k, said in (({"state": "PLAYING"}, "isn't stopped"), ({"state": "TRANSITIONING"}, "isn't stopped"),
                        ({"update": 60}, "was loaded"), ({"songs": 105}, "was loaded"), ({"uri": "radio"}, "was loaded"),
                        ({"lead": "M"}, "another room leads"), ({"no_mark": 1, "deaf": 0}, "missing"), ({"deaf": 10 ** 6}, "missing")):
            with self.subTest(k):
                n, _, why = self.run_(**k)
                self.assertEqual((n, self.c.n_pills()), (0, 0))
                self.assertIn(said, self.log)
                self.assertEqual(why, "Can't tell if it plays" if k.get("deaf") else "That music didn't start")
                self.assertLess(self.c.took(), 62000 if "missing" in said else 52000)   # (no whole reading yet: as long as a second one may go)

    def test_no_answer_to_the_order_or_a_new_group_number_gets_one_more(self):   # 30 Dec: the Wi-Fi went as it was sent
        self.assertEqual(self.run_(started=False)[:2], (1, "Playing Paper Boats"))
        self.assertEqual(self.run_(group="G:2")[0], 1)           # rooms joined since: its leader is the same

    def test_paused_before_and_just_as_it_was_gets_one_more(self):
        there = ("PAUSED_PLAYBACK", 1, "0:00:42")
        self.assertEqual(self.run_(state="PAUSED_PLAYBACK", was=there, at=(1, "0:00:42"))[:2], (1, "Playing Paper Boats"))
        self.assertEqual(self.run_(state="STOPPED", was=there, at=(1, "0:00:00"))[0], 1)      # paused, then left stopped: today's

    def test_paused_since_or_somewhere_else_is_left_alone(self):
        there = ("PAUSED_PLAYBACK", 1, "0:00:42")
        for k, said in (({"was": ("STOPPED", 1, "0:00:42")}, "paused since"), ({"was": ("PLAYING", 1, "0:00:42")}, "paused since"),
                        ({"was": ("TRANSITIONING", 1, "0:00:42")}, "paused since"),
                        ({"was": there, "at": (2, "0:00:42")}, "played since"), ({"was": there, "at": (1, "0:00:45")}, "played since"),
                        ({"was": there, "update": 60}, "was loaded"), ({"was": there, "uri": "radio"}, "was loaded")):
            with self.subTest(k):
                self.assertEqual(self.run_(**{"state": "PAUSED_PLAYBACK", "at": (1, "0:00:42"), **k})[0], 0)
                self.assertIn(said, self.log)

    def test_a_press_or_a_call_stops_it_at_any_time(self):
        for k in ("press", "calls"):
            for at in (9000, 24000, 28000):      # listening; about to look; the search for the second one is under way
                with self.subTest((k, at)):
                    self.assertEqual(self.run_(**{k: at})[0], 0)
                    self.assertIn("something else was asked for", self.log)

    def test_a_late_first_start_just_before_the_second_is_not_sent_over(self):
        n, text, _ = self.run_(late=29000)       # the search began at ~25 s and ends at ~31 s
        self.assertEqual((n, text, self.c.n_pills()), (0, "Playing Paper Boats", 1))
        self.assertIn("second try: it plays", self.log)

    def test_begun_within_a_minute_and_out_within_80_s(self):   # 30 Dec: slow answers took the search past the minute, and nothing started
        self.assertEqual(self.run_(search_ms=40000)[0], 1)
        self.assertEqual(self.run_(search_ms=60000)[0], 0)
        self.assertIn("too late", self.log)

    def test_the_first_one_starting_late_needs_no_second(self):
        n, text, _ = self.run_(deaf=0, late=20000)
        self.assertEqual((n, text), (0, "Playing Paper Boats"))

    def test_the_card_reads_how_it_goes(self):
        self.run_()
        c, NONE, WAIT, SEARCH, LISTEN, RETRY, PLAY, SILENT, NOT, UNKNOWN, CANCEL = self.c, *range(10)
        c.asked_again.restype = ctypes.c_char_p
        self.assertEqual(c.state(), RETRY)                       # voice_try says how it ended; the watch, that it tried again
        ask = lambda t, w=b"", quiet=False, left=False: (c.ask(t, w, quiet, left), c.state())[1]  # noqa: E731
        self.assertEqual(ask(b"Playing Paper Boats"), PLAY)
        self.assertEqual(ask(b"Started Paper Boats in Den."), PLAY)
        self.assertEqual(ask(b"Playing Paper Boats", quiet=True), SILENT)
        self.assertEqual(ask(b"Sonos took it, but", b"That music didn't start"), NOT)
        self.assertEqual(ask(b"Sonos took it, but", b"Can't tell if it plays"), UNKNOWN)
        self.assertEqual(ask(b"Not playing yet. Puffs"), WAIT)
        n = c.number()
        c.older(n - 1)                                           # an older one that ends late
        self.assertEqual((c.number(), c.state()), (n, WAIT))
        c.cancel()
        c.put(NOT)
        self.assertEqual(c.state(), CANCEL)
        c.put(PLAY)                                              # it started after all: said
        self.assertEqual(c.state(), PLAY)
        c.cancel()                                               # over: nothing to cancel
        self.assertEqual(c.state(), PLAY)

    def test_one_more_try_from_the_card(self):
        self.run_()
        c = self.c
        c.again.restype, c.asked_again.restype = ctypes.c_bool, ctypes.c_char_p
        n = c.ask(b"Sonos took it, but", b"That music didn't start", False, False)
        self.assertFalse(c.again(n - 1) or c.again(0))
        self.assertTrue(c.again(n))
        self.assertEqual((c.asked_again(), c.number(), c.state()), (b"@Den/jazz", n, 1))
        self.assertFalse(c.again(n))                             # two taps: one try
        c.ask(b"Playing Paper Boats", b"", False, False)
        self.assertFalse(c.again(c.number()))

    def test_looking_and_volume_cancel_nothing(self):
        m = (FW / "music.c").read_text()
        job = m[m.index("static bool post_job("):]
        rule = job[job.index("if (k == J_PLAY"):job.index("atomic_fetch_add")]
        self.assertEqual(sorted(__import__("re").findall(r'"(\w+)"', rule)), ["join", "leave", "next", "pause", "play", "prev"])
        self.assertNotIn("J_SVOL", rule)
        self.assertIn('strcmp(action, "volume") && strcmp(action, "louder") && strcmp(action, "quieter")) atomic_fetch_add(&s_asked, 1);', m)

    def test_in_the_build(self):
        m, d = (FW / "music.c").read_text(), (FW / "sonos_direct.c").read_text()
        self.assertIn("return voice_watch(query, s_go.group, where, r == FIND_STARTED, list, asks, atomic_load(&s_order_ms), text, n);", m)
        self.assertIn("voice_try(room, query, ask_new(), text, n);", m)
        self.assertIn("ask_cancelled();", m[m.index("bool music_later_cancel(void)"):][:400])
        cancel = m[m.index("bool music_later_cancel(void)"):m.index("bool music_later_waiting(void)")]
        self.assertIn("atomic_fetch_add(&s_asked, 1);", cancel)
        self.assertIn('if (silent) strlcat(text, SILENT_LATER, n);', m)
        self.assertIn('"Volume is 0\\nMuted"', m)
        reads = d[d.index("bool sd_mark("):d.index("bool sd_start(")]
        for word in ('"Set', '"Play"', '"Pause"', '"Stop"', '"Seek"'):
            self.assertNotIn(word, reads)


if __name__ == "__main__":
    unittest.main()
