"""The voice notes app, run by real LVGL from vnotes_app.c's own code against a stand-in
recorder and store: the list, recording, pausing, the red pill away from the app, the dark screen, Saved, what went wrong,
a note's page and its to-dos, and a note asked for in Messages. Made-up words only. VNOTES_PPM=folder writes the pictures."""
import os
import re
import unittest

import lvgl_host as H

APP = (H.FW / "vnotes_app.c").read_text()
FILES = ("vnotes_logic.c", "note_icons.c", "inter_semibold_62_clock.c", "inter_semibold_85_clock.c", "inter_bold_28.c", "inter_semibold_26.c", "inter_semibold_24.c",
         "inter_semibold_22.c", "inter_semibold_17.c", "inter_semibold_16.c", "inter_regular_23.c", "inter_regular_21.c",
         "ui_card.c", "ui_card_fmt.c")
KEEP = ("ui_gone.h", "vnotes_app.h", "vnotes.h", "note_icons.h", "ui_card.h", "ui_status.h", "<")


def program():
    app = "\n".join(line for line in APP.split("\n")
                    if not line.startswith("#include") or any(k in line for k in KEEP) and "esp" not in line)
    return r'''#include "lvgl.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "vnotes.h"
#include "ui_status.h"
#define EXT_RAM_BSS_ATTR
#define CONFIG_PUFFS_LIVE_VOICE 1
#define PUFFS_PURPLE_B 0x473A49
#define SPRITES_HOLD_NOTE 4096
typedef int ui_backdrop_t;
typedef struct { bool (*can)(void); lv_obj_t *(*under)(void); void (*commit)(void); void (*cancel)(void); bool clear, no_stretch; } ui_back_t;
static int64_t s_us; static int64_t esp_timer_get_time(void) { return s_us; }
static time_t fake_time(time_t *t) { return 1798315800; }   // Sat 26 Dec 2026, 8:10 PM UTC
#define time fake_time
static int bsp_display_lock(int t) { return 0; } static void bsp_display_unlock(void) {}
// ---- the recorder
static bool R, P, CALL, SPEAK, SILENT; static uint32_t MS; static int L = 60; static bool R_chat; static int STOPS;
static bool audio_note_active(void) { return R; } static bool audio_note_paused(void) { return R && P; }
static uint32_t audio_session_ms(void) { return MS; } static int audio_note_level(void) { L = (L * 37 + 11) % 101; return L; }
static void audio_note_start(bool c) { R = true; P = false; MS = 0; R_chat = c; } static void audio_note_pause(bool p) { P = p; }
static void audio_note_stop(vn_end_t w) { STOPS++; R = false; }
static bool audio_incognito(void) { return SILENT; }
static bool live_busy(void) { return CALL; } static bool live_speaking(void) { return SPEAK; } static void live_stop_by(const char *w) { CALL = false; }
static bool talk_busy(void) { return false; } static bool cam_alert_showing(void) { return false; } static bool watch_active(void) { return false; }
static bool storage_ready(void) { return true; } static uint64_t FREE = 1ULL << 34; static uint64_t storage_free_bytes(void) { return FREE; }
static void sprites_hold(uint16_t b, bool on) {} static int HOLD; void ui_status_hold(int w, bool on) { HOLD = on ? HOLD | w : HOLD & ~w; }
// ---- the store
static vn_item_t IT[VN_MAX]; static int N; static uint32_t REV = 1; static vn_note_t *OPEN; static vn_rec_t RES; static bool RES_NEW;
static bool PLAY, ENDED; static uint32_t PMS; static char TICKED[64];
void vnotes_want_list(void) {} bool vnotes_listed(void) { return true; } uint32_t vnotes_rev(void) { return REV; }
int vnotes_list(vn_item_t *o, int c) { memcpy(o, IT, N * sizeof *o); return N; }
static char *dup_(const char *s) { return strdup(s); }
void vnotes_open(const char *id)
{
    if (!*id) return;
    vn_note_t *v = calloc(1, sizeof *v);
    for (int i = 0; i < N; i++) if (!strcmp(IT[i].id, id)) v->it = IT[i];
    v->audio = true;
    for (int i = 0; i < VN_BARS; i++) v->bars[i] = (i * 53 + 17) % 97;
    v->summary = dup_(v->it.state == VN_DONE ? "Robin can start on January 12. The oak shelf is $140 and the pine one is $90." : "");
    v->transcript = dup_(v->it.state == VN_DONE ? "So the shelf stays where it is, and we only move the lamp about a foot. Pine is cheaper, oak lasts longer. Let me know by Friday." : "");
    if (v->it.state == VN_DONE) { v->todos = 3; v->todo[0] = dup_("Say yes to January 12 by Friday"); v->todo[1] = dup_("Pick oak or pine"); v->todo[2] = dup_("Measure the lamp"); v->done[1] = true; }
    OPEN = v;
}
vn_note_t *vnotes_opened(void) { vn_note_t *v = OPEN; OPEN = NULL; return v; }
void vnotes_free(vn_note_t *n) { if (n) { free(n->summary); free(n->transcript); for (int i = 0; i < VN_TODOS; i++) free(n->todo[i]); free(n); } }
void vnotes_tick_todo(const char *id, int i, bool d) { snprintf(TICKED, sizeof TICKED, "%d=%d", i, d); }
bool vnotes_result(vn_rec_t *o) { if (!RES_NEW) return false; RES_NEW = false; *o = RES; return true; }
bool vnotes_play(const char *id, uint32_t f) { PLAY = true; ENDED = false; PMS = f; return true; } void vnotes_play_stop(void) { PLAY = false; }
bool vnotes_playing(void) { return PLAY; } uint32_t vnotes_play_ms(void) { return PMS; } bool vnotes_play_ended(void) { return ENDED; }
// ---- nav, and the shared pieces with their own tests
static lv_obj_t *PANEL, *CHAT; static bool UP; static char TOAST[80]; static int TO_CHAT;
static bool nav_notes_showing(void) { return UP; } static void nav_notes_open(void);
static void nav_notes_to_chat(void) { TO_CHAT++; UP = false; lv_obj_add_flag(PANEL, LV_OBJ_FLAG_HIDDEN); }
static void nav_toast(const char *t) { snprintf(TOAST, sizeof TOAST, "%s", t); } static ui_backdrop_t *nav_chat_bands(void) { return NULL; } static void nav_chat_bands_view(lv_obj_t *o) { (void)o; } static bool nav_chat_bands_take(void) { return false; }
static void nav_chat_vnote(const char *id);
static bool ui_backdrop_ready(ui_backdrop_t *b) { return true; }
static lv_obj_t *ui_backdrop_create(ui_backdrop_t *b, lv_obj_t *p, int w)
{
    lv_obj_t *o = lv_obj_create(p); lv_obj_remove_style_all(o); lv_obj_set_size(o, w, 466); lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(o, 255, 0); lv_obj_set_style_bg_color(o, lv_color_hex(0x85707D), 0); lv_obj_set_style_bg_grad_color(o, lv_color_hex(PUFFS_PURPLE_B), 0);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0); lv_obj_set_style_bg_main_stop(o, 100, 0); return o;
}
static void ui_sheet_title(lv_obj_t *o) {}   // its fade: test_sheet_title.py
static const ui_back_t *BACK; static void ui_page_follow(lv_obj_t *p) {} static void ui_page_follow_back(lv_obj_t *p, const ui_back_t *b) { BACK = b; }
static void ui_meas_scroll(lv_obj_t *o, const char *n) {} static void ui_meas_begin(const char *n) {} static void ui_meas_end(const char *n) {}
static void ui_meas_tag(const char *a, const char *b) {}   // the tear meter (27 Dec): not measured here
void ui_press_add(lv_obj_t *o) {} void ui_press_add_then(lv_obj_t *o, lv_event_cb_t cb, void *u) { lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, u); }
#define UI_SHEET_GRAB_W 120
''' + app + r'''
static void nav_notes_open(void) { if (!UP) lv_obj_remove_flag(PANEL, LV_OBJ_FLAG_HIDDEN); UP = true; vnapp_shown(); }
static void nav_chat_vnote(const char *id) { vnapp_card(CHAT, id, 366); }
static void home(void) { UP = false; vnapp_hidden(); lv_obj_add_flag(PANEL, LV_OBJ_FLAG_HIDDEN); }
static uint8_t s_fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) { lv_display_flush_ready(d); }
static lv_point_t TP; static bool TD; static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = TP; d->state = TD ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void run(int ms) { for (int t = 0; t < ms; t += 20) { s_us += 20000; lv_tick_inc(20); if (R && !P) MS += 20; if (PLAY) PMS += 20; if (t % 100 == 0) vnapp_tick(); lv_timer_handler(); } vnapp_tick(); }
static void tap(int x, int y) { TP = (lv_point_t){ x, y }; TD = true; run(60); TD = false; run(60); }
static const char *s_dir;
static void texts(lv_obj_t *o)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_check_type(o, &lv_label_class) && *lv_label_get_text(o)) {
        lv_area_t a; lv_obj_get_coords(o, &a); lv_point_t s;
        // each row's ends inside the round glass (what's scrolled to its very top or bottom doesn't count)
        int far = 0;
        lv_text_get_size(&s, lv_label_get_text(o), lv_obj_get_style_text_font(o, 0), 0, 0, LV_COORD_MAX, 0);
        if (a.y1 >= 55 && a.y2 <= 360) for (int y = a.y1 + 5; y <= a.y2 - 5; y += 4) for (int e = 0; e < 2; e++) {
            int w = lv_area_get_width(&a), x0 = lv_obj_get_style_text_align(o, 0) == LV_TEXT_ALIGN_CENTER && s.x < w ? a.x1 + (w - s.x) / 2 : a.x1;
            int x = (e ? x0 + LV_MIN(s.x, w) : x0) - 233, k = y - 233; if (x * x + k * k > 231 * 231) far = 1;
        }
        printf("%s|%d\n", lv_label_get_text(o), !far);
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) texts(lv_obj_get_child(o, i));
}
static void shot(const char *name)
{
    printf("== %s\n", name); lv_obj_update_layout(lv_screen_active()); lv_obj_update_layout(lv_layer_top()); texts(lv_screen_active()); texts(lv_layer_top());
    if (!s_dir) return;
    lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL);
    char p[300]; snprintf(p, sizeof p, "%s/%s.ppm", s_dir, name);
    FILE *f = fopen(p, "wb"); fprintf(f, "P6 466 466 255\n");
    for (int i = 0; i < 466 * 466; i++) { int x = i % 466 - 233, y = i / 466 - 233; uint16_t c = ((uint16_t *)s_fb)[i]; bool in = x * x + y * y < 233 * 233;
        fputc(in ? (c >> 11) << 3 : 230, f); fputc(in ? (c >> 5 & 63) << 2 : 230, f); fputc(in ? (c & 31) << 3 : 230, f); }
    fclose(f);
}
static void add(const char *id, const char *t, int64_t ago, int secs, int st, int left)
{
    memmove(&IT[1], &IT[0], N * sizeof IT[0]); N++; REV++;
    vn_item_t *i = &IT[0]; memset(i, 0, sizeof *i); strcpy(i->id, id); strcpy(i->title, t); i->at = fake_time(0) - ago; i->secs = secs; i->state = st; i->left = left;
}
static void done_rec(const char *id, bool saved, vn_end_t end) { memset(&RES, 0, sizeof RES); strcpy(RES.id, id); RES.saved = saved; RES.end = end; RES_NEW = true; if (saved) add(id, "", 10, MS / 1000, VN_SAVED, 0); }
int main(int c, char **v)
{
    setenv("TZ", "UTC0", 1); tzset();
    if (c > 1) s_dir = v[1];
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_flush_cb(d, flush);
    lv_display_set_buffers(d, s_fb, NULL, sizeof s_fb, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x203040), 0);
    lv_obj_remove_flag(lv_screen_active(), LV_OBJ_FLAG_SCROLLABLE);
    CHAT = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(CHAT); lv_obj_set_pos(CHAT, 50, 180); lv_obj_set_size(CHAT, 366, 200);
    PANEL = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(PANEL); lv_obj_set_size(PANEL, 466, 466); lv_obj_set_style_bg_opa(PANEL, 255, 0);
    vnapp_build(PANEL);
    nav_notes_open(); run(400); shot("empty");
    home(); add("20261219T200000Z_note", "Call with the bike shop", 7 * 86400, 365, VN_DONE, 2);
    add("20261222T200000Z_note", "Picnic list", 4 * 86400, 48, VN_DONE, 0); add("20261225T200000Z_note", "Ideas for the garden shed", 86400, 86, VN_DONE, 1);
    add("20261226T141000Z_note", "Shelf quote with Robin", 6 * 3600, 1122, VN_DONE, 2);
    nav_notes_open(); run(400); shot("list");
    tap(233, 402); printf("recording %d\n", R); run(6000); shot("recording");
    int before = MS; tap(177, 385); run(2000); printf("paused %d held %d\n", P, MS - before < 200); shot("paused"); tap(177, 385); printf("resumed %d\n", !P);
    home(); run(300); shot("pill"); printf("hold %d\n", HOLD);
    TP = (lv_point_t){ 233, 30 }; TD = true; run(40); TP.y = 120; run(60); TD = false; run(60); printf("pull keeps home %d\n", !UP);
    tap(233, 28); run(400); printf("pill opens %d view %d hold %d\n", UP, s_view == V_REC, HOLD);
    MS = 2472000; run(21000); shot("dark"); printf("dark %d\n", s_dim_on); tap(233, 385); printf("lit %d still %d\n", !s_dim_on, R);
    { uint32_t was = MS; MS = 5025000; vnotes_app_dim(); run(200); shot("darkhour"); printf("big clock %d\n", lv_obj_get_style_text_font(s_dim_t, 0) == &inter_semibold_85_clock); vnotes_app_button(); run(200); MS = was; }
    vnotes_app_dim(); run(200); printf("rest button dark %d\n", s_dim_on); vnotes_app_button(); run(200); printf("button lights %d still %d\n", !s_dim_on, R);
    tap(289, 385); printf("stopped %d\n", !R); done_rec("20261226T200900Z_note", true, VN_END_STOP); run(300); shot("saved");
    run(1500); shot("waiting"); IT[0].state = VN_WRITING; REV++; run(300); shot("writing");
    IT[0].state = VN_DONE; strcpy(IT[0].title, "Porch paint colors"); IT[0].left = 2; REV++; run(300); shot("done");
    lv_obj_scroll_to_y(s_list, 140, LV_ANIM_OFF); run(100); tap(233, 200); run(500); shot("note"); printf("view note %d\n", s_view == V_NOTE);
    lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(s_note_pg, 4), 1), LV_EVENT_CLICKED, NULL); run(3000); printf("playing %d at %s\n", PLAY, lv_label_get_text(s_pos));
    lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(s_note_pg, 4), 2), LV_EVENT_CLICKED, NULL); run(200); printf("on 15: %s\n", lv_label_get_text(s_pos));
    lv_obj_scroll_to_y(s_note_pg, 330, LV_ANIM_OFF); run(100); shot("note2"); lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(s_note_pg, 6), 1), LV_EVENT_CLICKED, NULL); printf("ticked %s\n", TICKED);
    lv_obj_scroll_to_y(s_note_pg, 700, LV_ANIM_OFF); run(100); shot("note3");
    BACK->under(); BACK->commit(); run(100); printf("back to list %d playing %d\n", s_view == V_LIST, PLAY);
    tap(233, 402); run(500); R = false; FREE = 0; done_rec("none", false, VN_END_CARD); run(300); shot("notsaved"); run(4000); FREE = 1ULL << 34;
    tap(233, 402); run(500); R = false; done_rec("20261226T200920Z_note", true, VN_END_CARD); run(300); shot("cardfull"); run(4000);
    home(); CALL = true; SPEAK = false; vnotes_app_ask(); run(500); printf("asked waits %d\n", CALL && !R); SPEAK = true; run(900); SPEAK = false; run(400);
    printf("asked records %d chat %d up %d\n", R, R_chat, UP); run(3000); vnotes_app_button(); done_rec("20261226T200950Z_note", true, VN_END_STOP); run(1700);
    printf("to chat %d\n", TO_CHAT); IT[0].state = VN_WRITING; REV++; run(200); shot("chat");
    R = true; MS = 5000; run(300); R = false; done_rec("20261226T200955Z_note", true, VN_END_BATTERY); run(300); printf("toast %s\n", TOAST);
    /* closed: deleted and forgotten (nav.c apps_free), a recording ends with nothing built, and it opens as the first time */
    home(); run(6000); printf("busy %d\n", vnapp_busy()); lv_obj_delete(PANEL); vnapp_freed(); run(300); printf("gone %d\n", !s_list && !s_fast && !s_pill);
    R = true; run(300); R = false; done_rec("20261226T201000Z_note", true, VN_END_BATTERY); run(300);
    PANEL = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(PANEL); lv_obj_set_size(PANEL, 466, 466); vnapp_build(PANEL); nav_notes_open(); run(400); printf("again %d\n", s_view == V_LIST && s_list && lv_obj_get_child_count(s_list) > 0);
    return 0;
}
'''


@unittest.skipUnless(H.available(), "no LVGL here")
class VoiceNotesApp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = H.run(program(), *(H.FW / f for f in FILES), args=[a for a in [os.environ.get("VNOTES_PPM")] if a])
        cls.p = {}
        for part in cls.out.split("== ")[1:]:
            k, *rows = part.strip().split("\n")
            cls.p[k] = [tuple(r.rsplit("|", 1)) for r in rows if "|" in r]

    def words(self, k):
        return [t for t, _ in self.p[k]]

    def said(self, line):
        self.assertIn(line + "\n", self.out)

    def test_nothing_is_cut_by_the_round_glass(self):
        for k, rows in self.p.items():
            for t, ok in rows:
                self.assertEqual(ok, "1", (k, t))

    def test_empty_says_how(self):
        self.assertEqual(self.words("empty"), ["Voice notes", "No voice notes yet", "Tap the red button to record"])

    def test_list_newest_first_with_length_title_and_details(self):
        w = self.words("list")
        self.assertEqual(w[1:4], ["18:42", "Shelf quote with Robin", "Today, 2:10 PM \u00b7 2 to-dos"])
        self.assertEqual(w[4:7], ["1:26", "Ideas for the garden shed", "Yesterday, 8:10 PM \u00b7 1 to-do"])
        self.assertEqual(w[9], "Tue, 8:10 PM")

    def test_records_pauses_and_goes_on(self):
        for s in ("recording 1", "paused 1 held 1", "resumed 1"):
            self.said(s)
        self.assertEqual(self.words("recording")[0], "Recording")
        self.assertEqual(self.words("paused")[0], "Paused")

    def test_goes_on_away_from_the_app_with_a_pill_that_brings_it_back(self):
        self.assertRegex(self.words("pill")[-1], r"^0:\d\d$")
        for s in ("hold 4", "pull keeps home 1", "pill opens 1 view 1 hold 0"):
            self.said(s)

    def test_a_long_one_goes_dark_and_a_touch_only_lights_it(self):
        self.assertRegex(self.words("dark")[-1], r"^41:\d\d$")
        self.assertRegex(self.words("darkhour")[-1], r"^1:23:\d\d$")   # an hour's digits fit too (the glass check above)
        self.said("big clock 1")   # the recording screen's digits, larger
        for s in ("dark 1", "lit 1 still 1", "rest button dark 1", "button lights 1 still 1"):
            self.said(s)

    def test_stop_saves_and_the_card_follows_the_mac(self):
        self.said("stopped 1")
        self.assertEqual(self.words("saved"), ["Saved"])
        self.assertEqual(self.words("waiting")[2:4], ["New voice note", "Saved. Waiting for your Mac"])
        self.assertEqual(self.words("writing")[3], "Writing it up")
        self.assertEqual(self.words("done")[2:4], ["Porch paint colors", "Today, 8:09 PM \u00b7 2 to-dos"])

    def test_what_went_wrong_is_said(self):
        self.assertEqual(self.words("notsaved"), ["Not saved", "The memory card is full"])
        self.assertEqual(self.words("cardfull"), ["Saved", "The memory card filled up, so it stopped"])
        self.said("toast Stopped: the battery is almost empty")

    def test_a_note_plays_and_its_to_dos_tick(self):
        w = self.words("note") + self.words("note2") + self.words("note3")
        for t in ("Summary", "To do", "Transcript", "18:42"):
            self.assertIn(t, w)
        for s in ("view note 1", "on 15: 0:18", "ticked 0=1", "back to list 1 playing 0"):
            self.said(s)
        self.assertRegex(self.out, r"playing 1 at 0:0[23]")

    def test_asked_for_in_chat(self):
        for s in ("asked waits 1", "asked records 1 chat 1 up 1", "to chat 1"):
            self.said(s)
        self.assertIn("Writing it up", self.words("chat"))

    def test_closed_freed_and_opened_again(self):
        for n in ("busy 0", "gone 1", "again 1"):
            self.assertIn(n, self.out)


class Presence(unittest.TestCase):
    def test_wired_in(self):
        nav = (H.FW / "nav.c").read_text()
        for s in ("vnapp_tick();", "case TILE_NOTES: notes_open_panel(); break;", '&icon_notes, "Notes");', "vnapp_build, vnapp_shown, vnapp_hidden, .freed = vnapp_freed, .busy = vnapp_busy }"):
            self.assertIn(s, nav)
        m = (H.FW / "main.c").read_text()
        self.assertLess(m.index("vnotes_start();"), m.index("audio_start();"))
        self.assertIn("if (ota_restart_wanted() && !audio_note_active())", m)   # an update never cuts a recording
        self.assertNotRegex(m, r"EV_REC_(STARTED|SAVED)[^}]*audio_beep")        # a beep would be in the note

    def test_pill_is_never_pressable(self):
        self.assertNotRegex(APP, r"add_flag\(s_pill\b[^;]*CLICKABLE")


if __name__ == "__main__":
    unittest.main()
