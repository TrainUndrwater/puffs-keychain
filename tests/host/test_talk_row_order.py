"""31 Dec: with a place's card up, your next words drew the question and the answer again under it, so the card stood above the talk.
live_chat.c made the new turn's bubble before filing the turn before, and filing drew any turn it found no open row for."""
import os
import pathlib
import subprocess
import unittest

import lvgl_host as H

ROOT = pathlib.Path(__file__).resolve().parents[2]
REV = os.environ.get("PUFFS_ORDER_REV")     # an older commit, to see it fail there


def read(name):
    f = f"firmware/main/{name}"
    return subprocess.run(["git", "-C", str(ROOT), "show", f"{REV}:{f}"], capture_output=True, text=True).stdout if REV else (ROOT / f).read_text()


NAV, LIVE = read("nav.c"), read("live_chat.c")

SRC = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
enum { KIND_NONE, KIND_TIME, KIND_YOU, KIND_PAL, KIND_CARD, KIND_LINE };
#define EXT_RAM_BSS_ATTR
#define LV_OPA_60 153
#define CHAT_WEATHER_HOLD_MS 300
#define bsp_display_lock(x) ((void)0)
#define bsp_display_unlock() ((void)0)
#define esp_timer_get_time() 5000000LL
static enum { TURN_NONE, TURN_LISTENING, TURN_REPLYING } s_turn;
static lv_obj_t *s_chat_list, *s_live, *s_live_dots, *s_you, *s_you_dots, *s_wave_you, *s_faint, *s_talk_card;
static bool s_talk_place, s_card_first, s_card_held, s_card_json_first, s_said_by_card, s_weather_ask, s_live_call = true, s_card_preview;
static char s_live_text[640], *s_card_json, s_card_line[64]; static int s_live_len, s_live_shown, s_live_sents, s_chat_count, s_card_short; static float s_live_rate, s_live_carry;
static int64_t s_reply_ms, s_last_msg_ms; static unsigned s_old_fills; static int saves;
#define NAV_SPEAKER 1
#define TYPE_CHARS_PER_TICK 1
static int kind_of(lv_obj_t *o) { return (int)(intptr_t)lv_obj_get_user_data(o); }
static lv_obj_t *chat_row(int k) { lv_obj_t *o = lv_obj_create(s_chat_list); lv_obj_set_user_data(o, (void *)(intptr_t)k); return o; }
static lv_obj_t *bubble(const char *t, bool you) { lv_obj_t *l = lv_label_create(lv_obj_create(chat_row(you ? KIND_YOU : KIND_PAL))); lv_label_set_text(l, t); return l; }
static lv_obj_t *chat_card_create(lv_obj_t *r, const char *j) { (void)j; return lv_obj_create(r); }
static lv_obj_t *typing_dots(lv_obj_t *b) { return lv_obj_create(b); }
static lv_obj_t *typing_dots_c(lv_obj_t *b, uint32_t c, bool i) { (void)c; (void)i; return lv_obj_create(b); }
static lv_obj_t *voicechat_wave_bubble(lv_obj_t *b) { return lv_obj_create(b); }
static void row_delete(lv_obj_t *l) { if (l) lv_obj_delete(lv_obj_get_parent(lv_obj_get_parent(l))); }
static void live_show(void) { if (!s_live || !s_live_shown) return; if (s_live_dots) { lv_obj_delete(s_live_dots); s_live_dots = NULL; } char b[640]; memcpy(b, s_live_text, s_live_shown); b[s_live_shown] = 0; lv_label_set_text(s_live, b); }
static void type_all(void) { if (s_live && s_live_shown < s_live_len) { s_live_shown = s_live_len; live_show(); } }
static void you_set(const char *t) { if (!s_you) return; if (s_you == s_wave_you) s_wave_you = NULL; if (s_you_dots) { lv_obj_delete(s_you_dots); s_you_dots = NULL; } lv_label_set_text(s_you, t); }
static void you_pace(const char *t) { you_set(t); }
static void you_typing(void) { s_you = bubble("", true); s_you_dots = lv_obj_create(lv_obj_get_parent(s_you)); }
static void chat_save(const char *y, const char *c) { (void)y; (void)c; saves++; }
static bool s_from_talk;
static bool card_with_words(const char *j) { (void)j; return true; }
static bool place_is_json(const char *j) { (void)j; return true; }
#define NOP(f) static void f(void) { }
NOP(you_pace_flush) NOP(chat_touched) NOP(nav_chat_mid_end) NOP(make_room) NOP(maybe_timestamp) NOP(regroup) NOP(follow) NOP(turn_newest) NOP(notes_flush) NOP(voicechat_wave_fold) NOP(tw_mine_in) NOP(chat_hint)
bool nav_chat_live_turn_none(void) { return s_turn == TURN_NONE || s_turn == TURN_REPLYING; }
static void live_look(lv_obj_t *l, int o) { (void)l; (void)o; }
static void tw_puffs_shows(const char *w) { (void)w; }
static void ui_micro_text_tick(bool b) { (void)b; }
"""
FUNCS = ["static void live_flush(void)", "static void reply_dots_end(void)", "static void live_solid(void)", "static void start_reply(void)", "static void live_row(void)",
         "void nav_chat_live_break(void)", "void nav_chat_live_wave(void)", "void nav_chat_live_you(const char *all, bool faint)",
         "void nav_chat_live_say(const char *more)", "void nav_chat_live_draft(const char *text)", "void nav_chat_weather(const char *json)", "void nav_chat_live_card(const char *json)",
         "void nav_chat_live_saved(const char *you, const char *claude)", "void nav_chat_end(const char *you, const char *claude)"]
MAIN = r"""
static void wave(void) { if (nav_chat_live_turn_none()) nav_chat_live_wave(); }
static void next_you(const char *q, const char *a, const char *w, bool waved)   // live_chat.c words_in, a new turn
{
    if (WAVE_FIRST && waved) wave();
    FILED(q, a);
    if (!WAVE_FIRST && waved) wave();
    nav_chat_live_you(w, false);
}
static void rows(void)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(s_chat_list); i++) {
        lv_obj_t *r = lv_obj_get_child(s_chat_list, i);
        int k = kind_of(r);
        if (k == KIND_CARD) printf("CARD|");
        else printf("%s:%s|", k == KIND_YOU ? "you" : "puffs", lv_label_get_text(lv_obj_get_child(lv_obj_get_child(r, 0), 0)));
    }
    printf("\n");
}
int main(int c, char **v)
{
    lv_init(); lv_display_create(466, 466);
    const bool waved = v[1][0] == '1', early = v[2][0] == '1';
    s_chat_list = lv_obj_create(lv_screen_active());
    if (c > 3) chat_card_create(chat_row(KIND_CARD), "");       // an older talk's card for the same place
    nav_chat_live_you("Q1", false);
    nav_chat_live_say("A1"); type_all();
    if (!early) { nav_chat_live_draft("Spot"); nav_chat_live_card("{}"); }
    next_you("Q1", "A1", "Q2", waved);
    if (early) nav_chat_live_card("{}");
    nav_chat_live_you("Q2 more", false); nav_chat_live_you("Q2 more words", false);
    nav_chat_live_say("A2"); type_all();
    rows();
    FILED("Q2 more words", "A2");
    s_live_call = false; live_solid(); reply_dots_end(); s_turn = TURN_NONE;
    rows();
    printf("%d\n", saves);
    return 0;
}
"""


@unittest.skipUnless(H.available(), "no LVGL here")
class RowOrder(unittest.TestCase):
    def go(self, *a):
        done = LIVE[LIVE.index("static void turn_done(void)"):]
        filed = "nav_chat_live_saved" if "nav_chat_live_saved(" in done[:400] else "nav_chat_end"
        first = LIVE.index("nav_chat_live_wave();", LIVE.index("live_turn_t t = live_turn(") - 1500) < LIVE.index("live_turn_t t = live_turn(")
        src = SRC + "\n".join(H.func(NAV, f) for f in FUNCS if f in NAV) + f"\n#define FILED {filed}\n#define WAVE_FIRST {int(first)}\n" + MAIN
        talk, end, saves = H.run(src, args=[str(x) for x in a]).strip().split("\n")
        self.assertEqual(talk, end)             # the end moves nothing
        self.assertEqual(saves, "2")
        return talk.strip("|").split("|")

    WANT = ["you:Q1", "puffs:A1", "puffs:Spot", "CARD", "you:Q2 more words", "puffs:A2"]

    def test_card_stays_under_its_answer(self):
        self.assertEqual(self.go(1, 0), self.WANT)      # the wave due, as in the filmed talk
        self.assertEqual(self.go(0, 0), self.WANT)

    def test_older_card_for_the_same_place(self):
        self.assertEqual(self.go(1, 0, "old"), ["CARD"] + self.WANT)

    def test_they_spoke_first(self):
        want = ["you:Q1", "puffs:A1", "you:Q2 more words", "CARD", "puffs:A2"]
        self.assertEqual(self.go(1, 1), want)
        self.assertEqual(self.go(0, 1), want)

    def reopen(self, early, line=""):
        """A talk saved, then read back and drawn as when Messages opens after a restart."""
        i = NAV.index("typedef struct { time_t t; char *you, *claude, *card;")
        src = SRC.replace("static void chat_save(const char *y, const char *c) { (void)y; (void)c; saves++; }", "").replace("static bool s_talk_place", "static bool s_talk_place", 1) \
            + """
#include <time.h>
#define CHAT_FILE "/dev/stdout"
#define CHAT_EX_SCAN 64
#define CHAT_FONT_STAMP NULL
#define CHAT_C_STAMP 0
#define storage_ready() true
#define test_no_history() false
static void pal_text(lv_obj_t *l, const char *t) { lv_label_set_text(l, t); }
static lv_obj_t *label(lv_obj_t *r, const void *f, uint32_t c, const char *t) { (void)f; (void)c; lv_obj_t *l = lv_label_create(r); lv_label_set_text(l, t); return l; }
static void ui_backdrop_text_shadow(lv_obj_t *l) { (void)l; }
static void stamp_text(time_t t, char *o, size_t n) { (void)t; snprintf(o, n, "T"); }
static FILE *mem; static char *mbuf; static size_t mlen;
#define fopen(a, b) mem
#define fclose(f) fflush(f)
""" + NAV[i:NAV.index("\n", i)] + "\n" + "\n".join(H.func(NAV, f) for f in (
                "static void chat_put_line(FILE *f, char kind, const char *text)", "static void chat_save(const char *you, const char *claude)",
                "static void chat_unescape(char *s)", "static int chat_parse(char *buf, size_t n, bool cut, chat_ex_t *out, int max)",
                "static int chat_ex_rows(const chat_ex_t *e, bool stamp, lv_obj_t **rows)", "static void live_flush(void)", "static void live_solid(void)", "static void reply_dots_end(void)", "static void live_row(void)",
                "void nav_chat_live_draft(const char *text)")) + """
int main(int c, char **v)
{
    lv_init(); lv_display_create(466, 466); s_chat_list = lv_obj_create(lv_screen_active());
    mem = open_memstream(&mbuf, &mlen);
    const bool early = v[1][0] == '1';
    if (*v[2] && !early) { nav_chat_live_draft("To: a\\nan email's draft, never kept"); if (s_card_line[0]) printf("DRAFT KEPT|"); nav_chat_live_draft(v[2]); lv_obj_clean(s_chat_list); }
    if (!early) s_card_json = strdup("{\\"place\\":1}");
    chat_save("Q1", "A1");
    if (early) { s_card_json = strdup("{\\"place\\":1}"); s_card_json_first = true; strcpy(s_card_line, v[2]); }
    chat_save("Q2", "A2");
    chat_ex_t ex[8]; lv_obj_t *rows[5];
    int n = chat_parse(mbuf, mlen, false, ex, 8);
    for (int i = 0; i < n; i++) {
        int k = chat_ex_rows(&ex[i], i == 0, rows);
        for (int j = 0; j < k; j++) if (lv_obj_get_index(rows[j]) != (int)lv_obj_get_child_count(s_chat_list) - k + j) printf("ROWS OFF|");
    }
    for (uint32_t i = 1; i < lv_obj_get_child_count(s_chat_list); i++) {
        lv_obj_t *r = lv_obj_get_child(s_chat_list, i);
        if (kind_of(r) == KIND_CARD) printf("CARD|");
        else printf("%s|", lv_label_get_text(lv_obj_get_child(lv_obj_get_child(r, 0), 0)));
    }
    return 0;
}
"""
        return H.run(src, args=[str(early), line]).strip("|\n").split("|")

    def test_reopen_keeps_answer_and_card(self):
        self.assertEqual(self.reopen(0), ["Q1", "A1", "CARD", "Q2", "A2"])
        self.assertEqual(self.reopen(1), ["Q1", "A1", "Q2", "CARD", "A2"])
        self.assertEqual(self.reopen(0, "Spot"), ["Q1", "A1", "Spot", "CARD", "Q2", "A2"])    # its line with it
        self.assertEqual(self.reopen(1, "Spot"), ["Q1", "A1", "Q2", "Spot", "CARD", "A2"])
        self.assertEqual(NAV.count("lv_obj_t *rows[5];"), 2)
        self.assertIn("nav_chat_grew();", read("voicechat.c"))


if __name__ == "__main__":
    unittest.main()
