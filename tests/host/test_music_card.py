"""The thin Sonos card in Messages (29 Dec): what it says in every state, that no tap ever cancels, the talk
ending by itself unless they speak, and real LVGL drawing it with a stand-in for the speakers. MCARD_PPM=folder: pictures."""
import os
import pathlib
import re
import subprocess
import tempfile
import unittest

import lvgl_host as H

FW = H.FW
read = lambda n: (FW / n).read_text()  # noqa: E731
LOGIC = r"""
#include <assert.h>
#include <string.h>
#include "music_ask_logic.h"
static ma_face_t f;
#define FACE(v, silent, song, room, more, why) (ma_face(v, silent, "quiet piano", song, room, more, why, &f), 1)
#define SAYS(m, s, g, t) assert(!strcmp(f.main, m) && !strcmp(f.sub, s) && f.glyph == g && f.tap == t)
int main(void) {
    assert(ma_view(MUSIC_ASK_WAITING, true, true) == MA_TALK && ma_view(MUSIC_ASK_WAITING, true, false) == MA_FIND);
    assert(ma_view(MUSIC_ASK_SEARCHING, true, false) == MA_FIND && ma_view(MUSIC_ASK_LISTENING, true, false) == MA_FIND && ma_view(MUSIC_ASK_RETRYING, true, false) == MA_FIND);
    assert(ma_view(MUSIC_ASK_PLAYING, true, true) == MA_PLAY && ma_view(MUSIC_ASK_SILENT, true, false) == MA_PLAY);   /* a Recent one: straight there */
    assert(ma_view(MUSIC_ASK_NOT_STARTED, true, false) == MA_NOT && ma_view(MUSIC_ASK_CANT_TELL, true, false) == MA_CANT && ma_view(MUSIC_ASK_CANCELLED, true, false) == MA_STOPPED);
    assert(ma_view(MUSIC_ASK_PLAYING, false, false) == MA_OLD && ma_view(MUSIC_ASK_NONE, true, false) == MA_OLD);
    assert(FACE(MA_TALK, 0, "", "", 0, "")); SAYS("Go to music", "quiet piano", MA_G_PLAY, MA_T_WAIT);
    assert(FACE(MA_FIND, 0, "", "", 0, "")); SAYS("Finding it\xE2\x80\xA6", "quiet piano", MA_G_RING, MA_T_WAIT);
    assert(FACE(MA_PLAY, 0, "A Song", "Kitchen", 0, "")); SAYS("A Song", "In Kitchen", MA_G_BARS, MA_T_MUSIC);
    assert(FACE(MA_PLAY, 0, "A Song", "Kitchen", 2, "")); SAYS("A Song", "In Kitchen + 2", MA_G_BARS, MA_T_MUSIC);
    assert(FACE(MA_PLAY, 1, "A Song", "Kitchen", 0, "")); SAYS("A Song", "Volume is at 0", MA_G_BARS, MA_T_MUSIC);
    assert(FACE(MA_PLAY, 0, "", "", 0, "")); SAYS("Playing", "quiet piano", MA_G_BARS, MA_T_MUSIC);
    assert(FACE(MA_NOT, 0, "", "", 0, "")); SAYS("It didn't start", "Tap to try again", MA_G_RETRY, MA_T_AGAIN);
    assert(FACE(MA_NOT, 0, "", "", 0, "Which room?")); SAYS("It didn't start", "Which room?", MA_G_RETRY, MA_T_AGAIN);
    assert(FACE(MA_CANT, 0, "", "", 0, "")); SAYS("Can't tell if it plays", "quiet piano", MA_G_PLAY, MA_T_MUSIC); assert(f.wide);
    assert(FACE(MA_STOPPED, 0, "", "", 0, "")); SAYS("quiet piano", "Stopped", MA_G_PLAY, MA_T_MUSIC); assert(f.grey);
    assert(!strcmp(ma_why("Nothing changed: ... Ask in one short question which they mean, don't guess.", "Speakers didn't answer"), "Which room?"));
    assert(!strcmp(ma_why("Not played: the TV is on", "The TV is on there"), "The TV is on there") && !*ma_why("", "That music didn't start"));
    /* the talk ends by itself: 3 s after Puffs' words, never while anyone speaks or something is looked up */
    ma_end_t e = { .waits = true, .puffs_since = true, .since_ms = 5000, .puffs_quiet_ms = 3000, .you_quiet_ms = 4000 }, x;
    assert(ma_end_talk(&e));
    x = e; x.puffs_quiet_ms = 2999; assert(!ma_end_talk(&x));
    x = e; x.you_quiet_ms = 400; assert(!ma_end_talk(&x));                        /* they speak: it goes on */
    x = e; x.unanswered = true; assert(!ma_end_talk(&x));                          /* and Puffs answers that first */
    x.you_quiet_ms = x.puffs_quiet_ms = 8000; assert(ma_end_talk(&x));             /* (a late copy of the old words) */
    x = e; x.speaking = true; assert(!ma_end_talk(&x));
    x = e; x.busy = true; assert(!ma_end_talk(&x));
    x = e; x.waits = false; assert(!ma_end_talk(&x));                              /* it plays already, or was cancelled */
    x = e; x.puffs_since = false; assert(!ma_end_talk(&x)); x.since_ms = 9000; assert(ma_end_talk(&x));
    x = e; x.asked = true; x.puffs_quiet_ms = x.you_quiet_ms = 5000; assert(!ma_end_talk(&x));   /* "Include the Den too?": time to answer */
    x.puffs_quiet_ms = x.you_quiet_ms = 6000; assert(ma_end_talk(&x));
    return 0;
}
"""
PROG = r"""#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "music_ask_logic.h"
#define heap_caps_calloc(a, b, c) calloc(a, b)
#define heap_caps_free free
#define MALLOC_CAP_SPIRAM 0
static int64_t esp_timer_get_time(void) { return 0; } static void use_log(const char *f, ...) {} static bool ui_meas_busy(void) { return false; }
static bool TALK, UP = true; static bool live_busy(void) { return TALK; } static bool live_hung(void) { return false; } static bool nav_chat_open(void) { return UP; } static void ui_press_add(lv_obj_t *o) {}
/* the stand-in speakers */
static music_ask_t ST; static unsigned NO = 7; static const char *WHY = ""; static int AGAIN, OPENED = -1;
static unsigned music_ask_status(music_ask_t *s) { *s = ST; return NO; } static const char *music_ask_why(void) { return WHY; } static char ZERO[48]; static void music_ask_zero(char *o, size_t n) { snprintf(o, n, "%s", ZERO); }
static bool music_ask_again(unsigned n) { AGAIN++; ST = MUSIC_ASK_WAITING; return true; } static void music_ask_open(unsigned n, const char *a) { OPENED = (int)n; }
static void music_ask_song(char *s, size_t sn, char *r, size_t rn, int *more) { snprintf(s, sn, "A song with quite a long name"); snprintf(r, rn, "Kitchen"); *more = 0; }
@CARD@
static lv_area_t DIRTY; static int DIRTIES;
static void dirty(lv_event_t *e) { lv_area_t *a = lv_event_get_param(e); if (DIRTIES++) DIRTY = (lv_area_t){ LV_MIN(DIRTY.x1, a->x1), LV_MIN(DIRTY.y1, a->y1), LV_MAX(DIRTY.x2, a->x2), LV_MAX(DIRTY.y2, a->y2) }; else DIRTY = *a; }
static lv_area_t at(const lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); return a; }
static bool inside(const lv_area_t *a, lv_obj_t *o) { lv_area_t b = at(o); return a->x1 >= b.x1 && a->x2 <= b.x2 && a->y1 >= b.y1 && a->y2 <= b.y2; }
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); exit(0); } } while (0)
static void tap(lv_obj_t *c) { lv_obj_send_event(c, LV_EVENT_CLICKED, NULL); }
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) { lv_display_flush_ready(d); }
int main(int n, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 700); static uint8_t buf[466 * 100 * 2] __attribute__((aligned(64))); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    lv_obj_t *p = lv_screen_active(); lv_obj_set_style_bg_color(p, lv_color_hex(0x473A79), 0);
    static const struct { music_ask_t s; bool talk; const char *why; } S[] = { { MUSIC_ASK_WAITING, 1, "" }, { MUSIC_ASK_SEARCHING, 0, "" }, { MUSIC_ASK_PLAYING, 0, "" },
        { MUSIC_ASK_SILENT, 0, "" }, { MUSIC_ASK_NOT_STARTED, 0, "" }, { MUSIC_ASK_NOT_STARTED, 0, "Sonos couldn't find it" }, { MUSIC_ASK_CANT_TELL, 0, "" }, { MUSIC_ASK_CANCELLED, 0, "" } };
    lv_obj_t *c[8];
    for (int i = 0; i < 8; i++) {
        lv_obj_t *row = lv_obj_create(p); lv_obj_remove_style_all(row); lv_obj_set_pos(row, 0, 6 + i * 86); lv_obj_set_size(row, 466, 76);
        ST = S[i].s; TALK = S[i].talk; WHY = S[i].why;
        c[i] = music_ask_card_create(row, 7, "Quiet piano for a rainy day");
        mac_t *m = lv_obj_get_user_data(c[i]); m->step = 9;
        if (m->tick) lv_timer_pause(m->tick);
        lv_obj_update_layout(p); CHECK(at(c[i]).x1 == 40 && at(c[i]).x2 == 405 && lv_obj_get_height(c[i]) == 76);
        if (!lv_obj_has_flag(m->word, LV_OBJ_FLAG_HIDDEN)) CHECK(at(m->word).x2 == 385 && at(m->main).x2 < at(m->word).x1);
        /* a tap never cancels: it opens, or tries again */
        OPENED = -1; AGAIN = 0; tap(c[i]);
        CHECK(S[i].s == MUSIC_ASK_NOT_STARTED ? AGAIN == 1 && OPENED == -1 : !AGAIN && OPENED == (i < 2 ? 7 : 0));
        ST = S[i].s; show(m);
    }
    if (n > 1) {
        lv_draw_buf_t *b = lv_snapshot_take(p, LV_COLOR_FORMAT_RGB888); FILE *f = fopen(v[1], "w"); fprintf(f, "P6 466 700 255\n");
        for (int y = 0; y < 700; y++) for (int x = 0; x < 466; x++) { uint8_t *q = b->data + y * b->header.stride + x * 3, o[3] = { q[2], q[1], q[0] }; fwrite(o, 1, 3, f); }
        fclose(f);
    }
    /* moving: only the circle; nothing at all once it stands, or with Messages put away */
    mac_t *m = lv_obj_get_user_data(c[1]); ST = MUSIC_ASK_LISTENING; TALK = false; show(m); lv_refr_now(d);
    lv_display_add_event_cb(d, dirty, LV_EVENT_INVALIDATE_AREA, NULL);
    DIRTIES = 0; m->step = 1; tick(m->tick); CHECK(DIRTIES && inside(&DIRTY, m->circle));
    UP = false; DIRTIES = 0; tick(m->tick); CHECK(!DIRTIES); UP = true;
    ST = MUSIC_ASK_PLAYING; show(m); lv_refr_now(d); DIRTIES = 0; m->step = 1; tick(m->tick); CHECK(DIRTIES && inside(&DIRTY, m->circle));
    lv_tick_inc(31000); DIRTIES = 0; m->step = 1; tick(m->tick); CHECK(!DIRTIES);
    /* another request: this one is an old one; after a restart too */
    NO = 8; show(m); CHECK(!strcmp(lv_label_get_text(m->main), "Go to music") && !music_ask_card_up());
    lv_obj_t *old = music_ask_card_create(p, 0, "x"); CHECK(!((mac_t *)lv_obj_get_user_data(old))->tick);
    NO = 7; CHECK(music_ask_card_up()); lv_obj_delete(c[7]); CHECK(!music_ask_card_up());
    printf("ok");
    return 0;
}
"""


class Card(unittest.TestCase):
    def test_states_and_the_talks_end(self):
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d) / "t.c"
            c.write_text(LOGIC)
            subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-fsanitize=address,undefined", "-I", FW, c, FW / "music_ask_logic.c", "-o", d + "/t"], check=True)
            subprocess.run([d + "/t"], check=True)

    def test_drawn(self):
        if not H.available():
            self.skipTest("no LVGL here")
        card = "\n".join(x for x in read("music_ask_card.c").split("\n") if not x.startswith("#include"))
        out = H.run(PROG.replace("@CARD@", card), FW / "music_ask_logic.c", FW / "sonos_word.c", FW / "inter_semibold_24.c", FW / "inter_regular_17.c",
                    args=[os.environ["MCARD_PPM"]] if os.environ.get("MCARD_PPM") else [])
        self.assertEqual(out, "ok")

    def test_in_the_build(self):
        cm, music, chat = read("CMakeLists.txt"), read("music.c"), read("live_chat.c")
        for f in ("music_ask_card.c", "music_ask_logic.c", "sonos_word.c"):
            self.assertIn(f'"{f}"', cm)
        self.assertIn("card = music_ask_card();", chat)
        self.assertIn("music_over();", chat)
        self.assertIn('live_stop_by("the music starts now");', chat)
        self.assertIn("return a;", H.func(music, "lv_obj_t *music_card_create("))
        self.assertIn("pill_hide(card);", music)               # one of them says it, not both
        self.assertNotIn("hang up now", music)                 # Puffs' line goes: the talk ends by itself
        op = H.func(music, "void music_ask_open(")
        self.assertNotRegex(op, r"cancel|post_job|s_asked")    # going to see it changes nothing
        self.assertNotRegex(read("music_ask_card.c"), r"cancel|sd_|http|post_job")
        self.assertIn("bool first = !made ||", music)          # (the first after a start made no card)
        self.assertTrue(re.search(r"music_ask_demo\(int state\)\n\{\n[^\n]*never over a real one", music))


if __name__ == "__main__":
    unittest.main()
