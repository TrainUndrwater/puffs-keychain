"""Changing a drawing turn by turn (29 Dec): the whole of draw.c runs here, over a pretend OpenAI, Gallery and call. Nothing
leaves this computer and nothing is paid for. Its request, its rules and what the call is told are draw_logic.c's own."""
import base64
import ctypes
import json
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda f: (FW / f).read_text()  # noqa: E731
sys.path.insert(0, str(ROOT / "companion"))

STUBS = {
    "sdkconfig.h": "#pragma once\n#define CONFIG_PUFFS_LIVE_VOICE 1\n",
    "esp_attr.h": "#define EXT_RAM_BSS_ATTR\n",
    "esp_heap_caps.h": "#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 0\n#define MALLOC_CAP_INTERNAL 1\n#define heap_caps_malloc(n, c) room(n)\n"
                       "#define heap_caps_calloc(a, b, c) calloc(a, b)\n#define heap_caps_realloc(p, n, c) realloc(p, n)\n#define heap_caps_free free\n"
                       "#define heap_caps_get_free_size(c) 1000000\nextern int t_big;\n#define heap_caps_get_largest_free_block(c) ((size_t)t_big)\nvoid *room(size_t n);\n",
    "esp_http_client.h": "typedef int *esp_http_client_handle_t;\n#define ESP_OK 0\n",
    "esp_log.h": "#define ESP_LOGI(...) ((void)TAG)\n#define ESP_LOGW(...) ((void)TAG)\n",
    "esp_timer.h": "", "esp_wifi.h": "#define WIFI_PS_NONE 0\n#define WIFI_PS_MIN_MODEM 1\n#define esp_wifi_set_ps(x) 0\n",
    "freertos/FreeRTOS.h": "typedef int portMUX_TYPE;\n#define portMUX_INITIALIZER_UNLOCKED 0\n#define portENTER_CRITICAL(m) enter()\n"
                           "#define portEXIT_CRITICAL(m) leave()\n#define pdMS_TO_TICKS(x) (x)\n#define pdPASS 1\nvoid enter(void); void leave(void);\n",
    "freertos/idf_additions.h": "", "freertos/task.h": "",
    "lwip/sockets.h": "#include <sys/socket.h>\n",
    "bigbuf.h": "#include <stddef.h>\n#include <stdbool.h>\n",
    "cam_alert.h": "", "camplay.h": '#include "draw_logic.h"\n', "live.h": "#include <stdbool.h>\n", "live_kit.h": "", "nav.h": '#include "cam_alert_logic.h"\n',
    "month_count.h": '#include "month_logic.h"\nbool month_ok(int need); void month_spend(int usd);\n',
    "talk.h": "", "ui_status.h": "", "storage.h": '#define STORAGE_ROOT "sd"\n', "sync.h": "", "watch.h": "",
    "gallery.h": "#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n", "use_log.h": "",
    "gallery_logic.h": "#define GALLERY_SAMPLE_MOVING 99999998\n#define GALLERY_SAMPLE_STILL 99999999\n",
    "gallery_talk.h": '#include "gallery_talk_logic.h"\nvoid gallery_talk_count(gt_count_t w); void gallery_talk_look(void); void gallery_talk_mine_load(uint32_t id);\n',
}
PROG = r'''
#include <stdarg.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <assert.h>
#include "cam_alert_logic.h"
#include "draw_logic.h"
#include "gallery_talk_logic.h"
#include "month_logic.h"
#ifdef __linux__
size_t strlcpy(char *, const char *, size_t); size_t strlcat(char *, const char *, size_t);
#endif
static int64_t T = 1000000; static int depth;
static int64_t esp_timer_get_time(void) { return T; }
void enter(void) { assert(!depth); depth++; } void leave(void) { assert(depth == 1); depth--; }
static void vTaskDelay(int ms) { T += (ms > 0 ? ms : 1) * 1000LL; }
static int biggest, short_of; void *room(size_t n) { if ((int)n > biggest) biggest = (int)n; return short_of && (int)n == short_of ? NULL : malloc(n); }
void call_mem_watch(int who, bool on) { (void)who; (void)on; }
static void use_log(const char *f, ...) { assert(!depth); va_list a; va_start(a, f); printf("log "); vprintf(f, a); va_end(a); puts(""); }
static int uxTaskGetStackHighWaterMark(void *p) { return 5000; }
static void vTaskDeleteWithCaps(void *p) {}
static void (*task)(void *); static int xTaskCreatePinnedToCoreWithCaps(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int c, int m) { task = f; return 1; }
// ---- a call, the talk's counts
static bool call = true, wifi = true, card = true; static gt_talk_t talk = { .on = true, .msgs_ms = -1 };
static bool live_busy(void) { return call; } static bool talk_busy(void) { return false; } static bool sync_connected(void) { return wifi; }
static void live_draw_landed(const char *s, bool ok, bool fw) { printf("told %s %d %d\n", s, ok, fw); }
static bool live_kit_key(char *k, size_t n) { strlcpy(k, "test", n); return true; } static void live_kit_nudge(void) {}
void gallery_talk_count(gt_count_t w) { gt_count(&talk, w); } void gallery_talk_look(void) {} void gallery_talk_mine_load(uint32_t id) {}
// ---- the Gallery: 1 a still dragon, 2 a moving fox, then what's made here
static struct { char name[400]; bool anim, gone; } G[64] = { {{0}}, { "A dragon" }, { "A fox", true } }; static int GN = 3; static uint32_t about = 1;
static bool gallery_name(uint32_t id, char *o, size_t n, bool *a) { if (!id || id >= (uint32_t)GN || G[id].gone) return false; strlcpy(o, G[id].name, n); if (a) *a = G[id].anim; return true; }
static void gp(uint32_t id, char *p, size_t n) { snprintf(p, n, "sd/g%u.jpg", (unsigned)id); }
static bool gallery_file(uint32_t id, bool gif, char *p, size_t n) { gp(id, p, n); return !gif && !G[id].gone; }
static uint32_t gallery_add(const char *from, const char *name) { char p[64], c[90]; gp(GN, p, 64); snprintf(c, 90, "cp %s %s", from, p); if (system(c)) return 0; strlcpy(G[GN].name, name, 400); return GN++; }
static void gallery_mark_anim(uint32_t id) { G[id].anim = true; }
static uint32_t gallery_call_drawing(void) { return about; } static void gallery_call_becomes(uint32_t id) { about = id; printf("this %u\n", (unsigned)id); }
static void gallery_seen(uint32_t id, bool o) { if (about) about = id; }
static bool storage_ready(void) { return card; }
static int spent, room_left = MO_CAP; bool month_ok(int need) { return spent + need <= room_left; } void month_spend(int usd) { spent += usd; }
// ---- the screen
static bool nav_chat_open(void) { return true; } static void nav_chat_note(const char *t, bool l) { printf("note %s\n", t); }
static bool nav_chat_drawing(const char *id, const char *s, const char *w) { return true; }
static void nav_chat_drawing_state(const char *id, int st, const char *w) { printf("card %s %d%s%s\n", id, st, w ? " " : "", w ? w : ""); }
static void nav_chat_drawing_wait(const char *id, int p, const char *l) { printf("bar %s %d\n", id, p); } static void nav_chat_drawing_forget(const char *id) { printf("forget %s\n", id); }
static int dropped, sent_gone, no_mem, badgif; extern int t_big; int access(const char *, int); static void nav_chat_drawing_drop_all(void) { dropped++; if (t_big < 900000) t_big += 100000; } void gallery_talk_give(void) { sent_gone++; } static void nav_chat_drawing_drop_others(const char *id) {} static bool nav_chat_drawing_bind(const char *id, media_pic_t *m) { return true; }
static void nav_chat_drawing_anim(const char *id) {} static void nav_chat_drawing_noroom(const char *id) {} static void nav_chat_drawing_reveal_later(const char *id) {}
static void nav_chat_drawing_placeholder(const char *id) {} static void nav_chat_drawing_small(const char *id, const uint16_t *px, int side) {} static int nav_chat_drawing_shows(const char *id) { return 2; } static bool nav_chat_camera_has_px(const char *id) { return true; } static void nav_chat_drawing_order(char *o, size_t n) { snprintf(o, n, "none, 0 lost"); } static const char *nav_chat_scroll_why(void) { return ""; } static void nav_chat_media_drop_all(void) {} static bool nav_chat_drawing_lend(const char *id, media_pic_t *m) { return false; } static bool nav_chat_drawing_lent(const char *id, media_pic_t *m, bool ok) { return false; }
static int nav_chat_bubble_r(void) { return 26; } static bool nav_chat_drawing_look(char *w, size_t n) { return false; }
static void ui_status_drawing(bool on) {} static void watch_warm_free(void) {} static void watch_warm_free_keep(void) {}
static bool sample = true; static int watch_request(const char *p, bool post, char *o, int cap, int t) { if (!sample) return -1; memcpy(o, "GIF89a sample", 13); return 13; }
static void cam_alert_make_room(bool on) {} static bool cam_alert_showing(void) { return false; } static bool cam_alert_waiting(void) { return false; }
static void cam_alert_picture(const char *id, const char *t, uint16_t *px, int s) { printf("open %s\n", id); free(px); } static void cam_alert_reveal(const char *id, const char *t, uint16_t *px, int s) { printf("show %s\n", id); free(px); }
static void cam_alert_set_anim(const char *id, const char *c) {} static void cam_alert_anim_late(const char *id, const char *c) {}
static bool camplay_decode_scaled(const uint8_t *j, int n, uint16_t *px, int s) { return true; } static bool camplay_decode_rows(const uint8_t *j, int n, int s, int r, draw_row_fn f, void *c) { return false; }
static void *bigbuf_get_pic(size_t n, bool z) { return malloc(n); } static void bigbuf_put(void *p) { free(p); } static void bigbuf_room_pic(size_t *f, size_t *l) { *f = *l = 2000000; }
#include "draw_anim.h"
static bool frames(const char *still, draw_anim_t *a, draw_anim_first_fn first, void *arg) { mkdir("sd/puffs/draw/anim", 0775); FILE *f = fopen(still, "wb"); fputs("\xff\xd8\xff frame", f); fclose(f); *a = (draw_anim_t){ .frames = 9, .gap_ms = 200, .why = "" }; if (first) first(arg); return true; }
bool draw_anim_stream(size_t (*rd)(void *, uint8_t *, size_t), void *c, const char *d, const char *still, draw_anim_t *a, draw_anim_first_fn first, void *arg)
{ uint8_t b[512]; size_t n, all = 0; bool on = false; a->canvas = false; if (no_mem || badgif) { *a = (draw_anim_t){ .why = "no room to convert it" }; return false; } while ((n = rd(c, b, 512)) > 0) { all += n; if (!on && all > 600) on = frames(still, a, first, arg); } return on; }
bool draw_anim_convert(const char *g, const char *d, const char *still, draw_anim_t *a, draw_anim_first_fn first, void *arg) { assert(access(g, 0) == 0); if (no_mem) { no_mem--; printf("noroom\n"); *a = (draw_anim_t){ .why = "no room for the encoder's block" }; return false; } if (badgif) { *a = (draw_anim_t){ .why = "not a GIF" }; return false; } mkdir(d, 0775); return frames(still, a, first, arg); }
void draw_anim_remove(const char *d) {}
// ---- OpenAI: what it was sent, and what it says (R: one answer for each try)
typedef int *esp_http_client_handle_t;
static struct { int status; const char *kind; } R[8]; static int RN, tries, opened; static char *sent, *said; static int want, got_n, at, h_, reads;
static char urls[400]; static void (*mid)(void); static int mid_at; static int drop_at;
static esp_http_client_handle_t live_openai_post(const char *u, const char *k, int t) { printf("post %s\n", strrchr(u, '/') + 1); opened++; return &h_; }
static int esp_http_client_open(esp_http_client_handle_t c, int n) { if (!R[tries].status && R[tries].kind[0] == 'c') { tries++; return -1; } want = n; got_n = 0; free(sent); sent = calloc(1, n + 1); return 0; }
static int esp_http_client_write(esp_http_client_handle_t c, const char *b, int n) { if (n > 700) n = 700; assert(got_n + n <= want); memcpy(sent + got_n, b, n); got_n += n; return n; }
static char *b64file(const char *path) { FILE *f = fopen(path, "rb"); static char o[60000]; size_t n = fread(o, 1, sizeof(o) - 1, f); o[n] = 0; fclose(f); return o; }
static int esp_http_client_fetch_headers(esp_http_client_handle_t c)
{
    assert(got_n == want);                      // the length it promised is what it sent
    FILE *f = fopen("last.json", "wb"); fwrite(sent, 1, got_n, f); fclose(f);
    free(said); said = calloc(1, 200000); at = reads = 0;
    if (!strcmp(R[tries].kind, "lost")) return -1;
    if (R[tries].status != 200) snprintf(said, 200000, "%s", !strcmp(R[tries].kind, "refused") ? "{\"error\":{\"code\":\"moderation_blocked\"}}" : "{\"error\":{\"code\":\"bad\"}}");
    else {
        int n = sprintf(said, "{\"created\":1,\"data\":[{\"b64_json\":\"%s\"", b64file(strstr(sent, "\"gif\"") ? "a.gif.b64" : "a.jpg.b64"));
        n += sprintf(said + n, ",\"encrypted_edit_state\":\""); memset(said + n, 'x', 40000); n += 40000;
        sprintf(said + n, "\"}],\"output_format\":\"x\",\"usage\":{\"input_tokens\":1100,\"input_tokens_details\":{\"image_tokens\":1000,\"text_tokens\":100},\"output_tokens\":824,\"total_tokens\":1924}}");
    }
    return 0;
}
static int esp_http_client_get_status_code(esp_http_client_handle_t c) { return R[tries++].status; }
static int esp_http_client_read(esp_http_client_handle_t c, char *b, int n)
{
    if (mid && ++reads == mid_at) { void (*m)(void) = mid; mid = NULL; m(); }
    if (drop_at && at > drop_at) return -1;
    int l = (int)strlen(said + at); if (n > l) n = l; memcpy(b, said + at, n); at += n; T += 5000; return n;
}
static void esp_http_client_set_timeout_ms(esp_http_client_handle_t c, int ms) {} static long long esp_http_client_get_content_length(esp_http_client_handle_t c) { return -1; }
static int esp_http_client_get_socket(esp_http_client_handle_t c) { return -1; } static void esp_http_client_cleanup(esp_http_client_handle_t c) { opened--; }
int t_big = 900000;
#include "draw_under_test.c"
// ---- driving it
static void run(void) { for (int i = 0; i < 12; i++) { T += 400000; draw_tick(); if (task) { void (*f)(void *) = task; task = NULL; f(NULL); } } }
static void ok(int n) { RN = tries = 0; for (int i = 0; i < n; i++) { R[i].status = 200; R[i].kind = ""; } }
static void one(int i, int st, const char *k) { R[i].status = st; R[i].kind = k; }
static void ask_(const char *c, bool anim) { bool r = draw_start_change("whatever it was", anim, c); printf("reply %d %.40s\n", r, draw_reply()); }
static void end(const char *w) { char l[200]; gt_line(l, 200, &talk, "hung-up", 1, 30, 20, 400, 0); printf("end %s this %u open %d %s\n", w, (unsigned)about, opened, l); }
static void two(void) { ask_("make it bigger", false); }
static void hang(void) { call = false; }
static void away(void) { about = 0; }
static void again(void) { ask_("Give it a hat.", false); }
int main(int c, char **v)
{
    const char *w = v[1]; ok(8);
    if (!strcmp(w, "still")) { ask_("give it a hat", false); run(); }
    if (!strcmp(w, "moving")) { about = 2; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "tomove")) { ask_("animate it", true); run(); }
    if (!strcmp(w, "dance")) { ask_("make it dance", true); run(); }
    if (!strcmp(w, "pics")) { t_big = 240000; about = 2; ask_("give it a hat", false); run(); printf("dropped %d sent %d\n", dropped, sent_gone); }
    if (!strcmp(w, "waits")) { no_mem = 3; about = 2; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "kept") || !strcmp(w, "keptcall") || !strcmp(w, "keptboot") || !strcmp(w, "kepttap")) {
        T = 60000000; no_mem = 11; about = 2; ask_("give it a hat", false); run(); printf("then %d kept %d\n", GN, access("sd/puffs/draw/kept/00.gif", F_OK) == 0);
        T += 120000000;
        if (!strcmp(w, "keptboot")) { memset(s_d, 0, sizeof(s_d)); memset(s_kept_seq, 0, sizeof(s_kept_seq)); s_kept_not = 0; atomic_store(&s_kept_any, true); call = false; }
        if (!strcmp(w, "kept")) call = false;
        if (!strcmp(w, "kepttap")) { char id[16]; id_of(s_seq, id, 16); draw_card_tap(id); }
        run(); printf("now %d kept %d moves %d\n", GN, access("sd/puffs/draw/kept/00.gif", F_OK) == 0, GN > 3 && G[GN - 1].anim);
    }
    if (!strcmp(w, "bad")) { badgif = 1; about = 2; ask_("give it a hat", false); run(); call = false; T += 120000000; run(); T += 120000000; run(); printf("bad kept %d\n", access("sd/puffs/draw/kept/00.gif", F_OK) == 0); }
    if (!strcmp(w, "five")) { const char *q[] = { "a hat", "a red cape", "rain", "make it smile", "two friends" }; for (int i = 0; i < 5; i++) { ask_(q[i], false); run(); } }
    if (!strcmp(w, "two")) { mid = two; mid_at = 2; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "same")) { mid = again; mid_at = 2; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "landing")) { about = 2; mid = two; mid_at = 12; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "early")) { ask_("give it a hat", false); ask_("make it bigger", false); run(); }
    if (!strcmp(w, "hangup")) { mid = hang; mid_at = 2; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "elsewhere")) { mid = away; mid_at = 2; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "deleted")) { ask_("give it a hat", false); G[1].gone = true; run(); }
    if (!strcmp(w, "edit400")) { one(0, 400, "bad"); ask_("give it a hat", false); run(); }
    if (!strcmp(w, "refused")) { one(0, 400, "refused"); ask_("give it a hat", false); run(); }
    if (!strcmp(w, "lost")) { one(0, 0, "lost"); ask_("give it a hat", false); run(); }
    if (!strcmp(w, "cut")) { drop_at = 900; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "memory")) { short_of = DRAW_EDIT_RAW; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "nowifi")) { wifi = false; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "none")) { about = 0; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "full")) { room_left = MO_DRAW - 1; ask_("give it a hat", false); run(); }
    if (!strcmp(w, "tap")) { draw_open_gallery(1); run(); }
    if (!strcmp(w, "practice")) { for (int i = 0; i < 5; i++) { bool r = draw_test_change(); printf("reply %d\n", r); run(); } }
    if (!strcmp(w, "aside") || !strcmp(w, "stopped")) {
        for (int i = 0; i < 5; i++) { ask_(i & 1 ? "a hat" : "a cape", false); run(); }   // five real ones in Messages
        static drawing_t was[DRAWS]; memcpy(was, s_d, sizeof(was)); uint32_t s0 = s_seq; char p[64]; int own = 0;
        int m1 = draw_practice(true), m2 = draw_practice(true); printf("made %d %d\n", m1, m2);
        for (int i = 0; i < 20; i++) { draw_test_change(); path_of(s_seq, p, 64); own += strstr(p, "/practice") != NULL; if (i == 19 && w[1] == 't') break; run(); }
        draw_practice(false); run();
        path_of(s0, p, 64); printf("own %d same %d busy %d gap %u old %s left %d\n", own, !memcmp(was, s_d, sizeof(was)), draw_busy(), (unsigned)(s_seq - s0) % DRAW_KEEP, p, system("ls sd/puffs/draw | grep -q practice") == 0);
        ask_("make it real", false); run();
    }
    if (!strcmp(w, "nosample")) { sample = false; int m1 = draw_practice(true), m2 = draw_practice(false); printf("made %d off %d\n", m1, m2); }
    printf("biggest %d gallery %d\nspent %d\n", biggest, GN, spent);
    end(w);
    return 0;
}
'''


class Whole(unittest.TestCase):
    """draw.c itself."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = cls.t = Path(cls.tmp.name)
        for name, text in STUBS.items():
            (t / name).parent.mkdir(exist_ok=True)
            (t / name).write_text(text)
        for f in ("draw_logic", "cam_alert_logic", "gallery_talk_logic"):   # beside the stubs, so theirs are found first
            for x in (".c", ".h"):
                (t / (f + x)).write_text(read(f + x))
        for h in ("draw.h", "draw_anim.h", "live_kit_logic.h", "live_logic.h"):
            (t / h).write_text(read(h))
        (t / "draw_under_test.c").write_text(read("draw.c"))
        (t / "t.c").write_text(PROG)
        r = subprocess.run(["cc", "-w", "-g", "-fsanitize=address,undefined", f"-I{t}", f"-I{FW}", *(str(t / f) for f in ("t.c", "draw_logic.c", "cam_alert_logic.c",
                            "gallery_talk_logic.c")), "-lm", "-o", str(t / "t")], capture_output=True, text=True)
        if r.returncode:
            raise AssertionError(r.stderr[-6000:])
        cls.jpg = b"\xff\xd8\xff\xe0" + bytes(range(256)) * 20
        for k in (1, 2):
            (t / "sd").mkdir(exist_ok=True)
            (t / f"sd/g{k}.jpg").write_bytes(cls.jpg + bytes([k]) * k)
        (t / "a.jpg.b64").write_text(base64.b64encode(b"\xff\xd8\xff\xe0" + b"new" * 1500 + b"\xff\xd9").decode())
        (t / "a.gif.b64").write_text(base64.b64encode(b"GIF89a" + b"new" * 5000 + b"\x3b").decode())

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def go(self, what):
        shutil.rmtree(self.t / "sd/puffs", ignore_errors=True)
        (self.t / "sd/puffs/gallery").mkdir(parents=True)
        r = subprocess.run([str(self.t / "t"), what], cwd=self.t, capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout[-1500:] + r.stderr[-3000:])
        self.o = r.stdout
        self.end = re.search(r"^end \w+ this (\d+) open (-?\d+) gtalk .*? c(\d+)/(\d+)/(\d+)/(\d+)\+(\d+) ", self.o, re.M)
        self.assertEqual(self.end.group(2), "0", "a connection left open")
        return self.o

    def this(self):
        return int(self.end.group(1))

    def counts(self):   # asked, made, from words, failed, joined
        return tuple(int(x) for x in self.end.groups()[2:])

    def last(self):
        return json.loads((self.t / "last.json").read_text())

    def test_a_still_one(self):
        o = self.go("still")
        b = self.last()
        self.assertIn("post edits", o)
        self.assertEqual(base64.b64decode(b["images"][0]["image_url"].split(",", 1)[1]), self.jpg + b"\1")   # the picture, whole
        self.assertTrue(b["images"][0]["image_url"].startswith("data:image/jpeg;base64,"))
        self.assertIn("give it a hat", b["prompt"])
        self.assertEqual((b["output_format"], b["quality"], b["model"]), ("jpeg", "low", "gpt-image-2.6-flare"))
        self.assertNotIn("previous_request_id", b)
        self.assertEqual((self.this(), self.counts()), (3, (1, 1, 0, 0, 0)))   # the result is "this"
        self.assertIn("log drawing paid: still change, text 100 image 1000 out 824", o)
        self.assertNotIn("note ", o)
        self.assertLess(int(re.search(r"biggest (\d+)", o).group(1)), 8192)     # the picture never whole in memory while it's sent

    def test_a_moving_one_stays_moving_and_a_still_one_can_start(self):
        for w in ("moving", "tomove"):
            o = self.go(w)
            self.assertEqual(self.last()["output_format"], "gif", w)
            self.assertIn("drawing paid: moving change, text 100", o)
            self.assertEqual((self.this(), self.counts()), (3, (1, 1, 0, 0, 0)))

    def test_a_still_one_stays_still_whatever_the_voice_said(self):   # 31 Dec: a changed still picture stays a still picture
        o = self.go("dance")
        self.assertEqual(self.last()["output_format"], "jpeg")
        self.assertIn("a change to drawing 1 (still), the voice said animated, to be still", o)
        self.assertIn("drawing kind: a change of a still one, asked for still, came still", o)
        self.assertIn("drawing kind: a change of a moving one, asked for moving, came moving", self.go("moving"))
        self.assertIn("drawing kind: a change of a still one, asked for moving, came moving", self.go("tomove"))

    def test_a_paid_moving_one_is_never_lost(self):   # 30 Dec: the third in a call found no room for its frames, and its GIF was deleted
        o = self.go("pics")                                                      # little room: the chat's pictures go first
        self.assertRegex(o, r"dropped [1-9]\d* sent [01]\n")
        self.assertIn("the chat's pictures let go for a moving one's frames (PSRAM largest 234 KB", o)
        self.assertEqual((self.this(), self.counts()), (3, (1, 1, 0, 0, 0)))
        o = self.go("waits")                                                     # none even so: it waits, its bubble at work
        self.assertEqual((o.count("noroom"), o.count("post edits"), self.counts()), (3, 1, (1, 1, 0, 0, 0)))
        for w in ("kept", "keptboot", "kepttap", "keptcall"):                    # none for 30 s: its GIF stays on the card
            o = self.go(w)
            self.assertIn("then 3 kept 1", o, w)
            self.assertIn("its GIF kept on the SD card (0)", o)
            self.assertIn("now 3 kept 1 moves 0" if w == "keptcall" else "now 4 kept 0 moves 1", o, w)   # in a call it waits
            self.assertEqual(o.count("post "), 1, w)                             # and it's never paid for twice
            if w != "keptcall":
                self.assertEqual(len(list((self.t / "sd/puffs/gallery").glob("a*/*.gif"))), 1, w)
        o = self.go("bad")                                                       # one that never converts: kept, tried once more, no more
        self.assertIn("bad kept 1", o)
        self.assertEqual(o.count("drawing kept (0): not yet"), 1)

    def test_the_estimate_learns_and_is_kept(self):
        o = self.go("still")
        said, took, kb = re.search(r"drawing estimate: changed still, said ([\d.]+) s, took ([\d.]+) s, (\d+) KB in; its bar at \d+ of 1000$", o, re.M).groups()
        self.assertEqual(said, "20.0")                                           # the first value for a changed still
        self.assertTrue((self.t / "sd/puffs/draw/times").exists())
        o = self.go("five")                                                      # each from the last ones': no longer 20
        self.assertEqual(re.findall(r"said ([\d.]+) s", o)[1:], [re.findall(r"said ([\d.]+) s", o)[1]] * 4)
        self.assertNotEqual(re.findall(r"said ([\d.]+) s", o)[1], "20.0")
        self.assertIn("estimate: changed moving, said 23.0 s", self.go("moving"))
        o = self.go("deleted")
        self.assertIn("(from its words, not counted)", o)
        self.assertFalse((self.t / "sd/puffs/draw/times").exists())
        o = self.go("practice")
        self.assertEqual(len(re.findall(r"said 5\.0 s, .* \(practice, not counted\)$", o, re.M)), 5)
        self.assertFalse((self.t / "sd/puffs/draw/times").exists())              # its made-up seconds never reach a real one's bar

    def test_five_in_a_row_each_from_the_newest(self):
        o = self.go("five")
        self.assertEqual(re.findall(r"^this (\d+)", o, re.M), ["3", "4", "5", "6", "7"])
        self.assertEqual(re.findall(r"a change to drawing (\d+)", o), ["1", "3", "4", "5", "6"])
        self.assertEqual(self.counts(), (5, 5, 0, 0, 0))
        self.assertEqual(len(re.findall(r"drawing paid: ", o)), 5)

    def test_two_quickly_are_made_together(self):
        for w in ("two", "early"):
            o = self.go(w)
            self.assertIn("hat. Then make it bigger", self.last()["prompt"], w)   # from the same picture, both
            self.assertEqual((self.this(), self.counts()), (3, (2, 1, 0, 0, 1)), w)
        self.go("two")
        self.assertIn("not read", self.o)                                        # the one cut off may be paid for: counted

    def test_the_same_twice_is_one(self):
        self.go("same")
        self.assertEqual((self.this(), self.counts()), (3, (1, 1, 0, 0, 0)))

    def test_one_asked_as_the_last_lands_comes_next(self):
        o = self.go("landing")
        self.assertEqual(re.findall(r"^this (\d+)", o, re.M), ["3", "4"])
        self.assertEqual(self.counts(), (2, 2, 0, 0, 0))

    def test_stop_midway_it_still_lands(self):
        self.go("hangup")
        self.assertEqual((self.this(), self.counts()), (3, (1, 1, 0, 0, 0)))
        self.go("elsewhere")                                                     # another talk since: that one's "this" is left alone
        self.assertEqual(self.this(), 0)

    def test_from_words_when_the_picture_cant_be_sent(self):
        for w in ("deleted", "edit400", "memory"):
            o = self.go(w)
            self.assertIn("post generations", o, w)
            self.assertIn("note " + re.search(r'#define DRAW_FROM_WORDS_NOTE "(.*?)"', read("draw_logic.h")).group(1), o, w)
            self.assertRegex(o, r"told .* 1 1\n", w)                              # and the voice hears it's a new one
            self.assertEqual((self.this(), self.counts()), (3, (1, 0, 1, 0, 0)), w)
        self.assertIn("hat", self.last()["prompt"])

    def test_never_paid_for_twice_and_a_failure_changes_nothing(self):
        for w in ("refused", "lost", "cut", "nowifi"):
            o = self.go(w)
            self.assertNotIn("post generations", o, w)
            self.assertEqual((self.this(), self.counts()), (1, (1, 0, 0, 1, 0)), w)   # the one before stays "this"
        self.go("lost")
        self.assertIn("drawing paid: still change, not read", self.o)

    def test_another_talk_draws_as_before(self):
        o = self.go("none")
        self.assertIn("post generations", o)
        self.assertNotIn("post edits", o)

    def test_what_it_costs_is_on_puffs_own_count(self):   # 31 Dec: month_logic.h, once each, as the bridge has it from the log
        for w, usd in (("still", 100 * 5 + 1000 * 8 + 824 * 30), ("none", 32300), ("deleted", 32300), ("lost", 45000), ("refused", 0),
                       ("nowifi", 0), ("practice", 0), ("kept", 33220), ("kepttap", 33220)):
            self.assertIn(f"\nspent {usd}\n", self.go(w), w)

    def test_the_months_limit(self):
        o = self.go("full")
        self.assertNotIn("post ", o)
        self.assertIn("This month's drawing limit is used up.", o)                # its own bubble says so
        self.assertRegex(o, r"told .* 0 0\n")                                     # and the voice hears there's no drawing
        self.assertIn("\nspent 0\n", o)

    def test_a_tap_opens_it(self):
        self.assertIn("open mine1", self.go("tap"))

    def test_practice_asks_nobody_and_keeps_nothing(self):
        o = self.go("practice")
        self.assertNotIn("post ", o)
        self.assertIn("gallery 3", o)
        self.assertNotIn("drawing paid", o)
        self.assertEqual(o.count('log drawing (practice) "'), 5)                 # never one the Mac's meter counts (puffs_bridge._DRAWN)
        self.assertEqual((self.this(), self.counts()), (1, (5, 5, 0, 0, 0)))


    def test_the_practice_leaves_the_real_ones_alone(self):
        """20 practice changes over 5 real drawings in Messages: each has a file of its own, and theirs open as before."""
        for w in ("aside", "stopped"):                                             # stopped: with one still waiting its turn
            o = self.go(w)
            self.assertIn("made 1 0", o)
            self.assertRegex(o, r"own 20 same 1 busy 0 gap 0 old sd/puffs/draw/5\.jpg left 0")
            self.assertEqual(self.counts()[1], 26 if w == "aside" else 25)
            self.assertEqual(self.this(), 8)                                       # and the next real change lands
        self.assertIn("made 0 off 0", self.go("nosample"))


class Rules(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = tempfile.mkdtemp()
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", f"-I{FW}", "-o", f"{d}/l.so", str(FW / "draw_logic.c"), "-lm"], check=True)
        cls.L = ctypes.CDLL(f"{d}/l.so")
        for f in ("draw_change_moves", "draw_edit_from_words"):
            getattr(cls.L, f).restype = ctypes.c_bool

    def text(self, f, *a, n=1024):
        b = ctypes.create_string_buffer(n)
        getattr(self.L, f)(b, ctypes.c_size_t(n), *a)
        return b.value.decode()

    def test_the_mac_tells_the_call_the_same(self):
        import puffs_live_memory as mem
        for m in (False, True):
            self.assertEqual(self.text("draw_about_text", b"A dragon", ctypes.c_bool(m)), mem.about_drawing(m, "A dragon"))

    def test_the_name_grows_and_keeps_who_it_is(self):
        n = b"A dragon"
        for i in range(12):
            n = self.text("draw_change_name", n, f"change number {i} with a good few words in it".encode(), n=321).encode()
        self.assertTrue(n.startswith(b"A dragon, "))
        self.assertIn(b"change number 11", n)
        self.assertLessEqual(len(n), 320)

    def test_kind(self):
        m = lambda was, c: self.L.draw_change_moves(ctypes.c_bool(was), c)
        for c in (b"a red hat", b"waving hello", b"dancing in the rain", b"spinning a plate", b"make it dance", b"move the hat to the left",
                  b"make it move left", b"a moving van behind it", b"in the movies", b"a hat. Then move the tree", b"a hat and move the tree", b"", None):
            self.assertFalse(m(False, c), c)     # still stays still (31 Dec)
            self.assertTrue(m(True, c), c)       # and moving stays moving
        for c in (b"animate it", b"Animate it, waving", b"make it move", b"Make the dragon move", b"make it moving", b"moving", b"make it a GIF",
                  b"make it a moving picture", b"a red hat. Then make it move", b"so it moves", b"make it move a little"):
            self.assertTrue(m(False, c), c)
        for c in (b"make it a still", b"make it stop moving", b"don't animate it"):
            self.assertFalse(m(True, c) or m(False, c), c)

    def test_both_tools_are_the_same(self):
        import puffs_tools
        self.assertIn(puffs_tools.DRAW_CHANGE["description"], read("draw_logic.h").replace('" \\\n    "', ""))
        self.assertIn("just the change, such as", puffs_tools.DRAW_CHANGE["description"])
        j = read("draw_logic.h").replace('" \\\n    "', "")
        on = "dancing, waving. On a change, only when they ask to animate the picture itself"
        self.assertIn(on, j)
        self.assertIn(on, puffs_tools.DRAW_ANIMATED["description"])
        self.assertIn("If they plainly ask to animate it, begin with: animate it.", puffs_tools.DRAW_CHANGE["description"])   # (words draw_change_moves takes)


class Wired(unittest.TestCase):
    def test_every_way_in(self):
        lv = read("live.c")
        self.assertEqual(lv.count("draw_start_change("), 2)                       # with the Mac on, and off
        self.assertIn("draw_start_change(dsub", read("mac_status.c"))             # and one the Mac kept as a call closed
        self.assertIn("about_drawing() };", lv)                                    # the voice hears which drawing
        self.assertIn('hint ? hint : DRAW_TOOL_HINT " " LT_HINT', lv)              # so does the one that calls draw
        self.assertIn("a=x-puffs-drawing:", lv)
        self.assertIn("sync_http_write(c, seal, to_mac, n, true)", lv)             # inside what's sealed, never in the address

    def test_a_call_starting_ends_the_count(self):
        d = read("draw.c")
        t = d[d.index("static void tail_read(void)"):]
        self.assertIn("if (call && !in_call) break;", t[:t.index("\n}\n")])



class MainStack(unittest.TestCase):
    """The main task starts the drawing that waited its turn: 1,032 bytes of its 7 KB were left (29 Dec)."""
    def test_no_long_words_on_it(self):
        import re
        fw = Path(__file__).resolve().parents[2] / "firmware" / "main"
        d, l, m = ((fw / f).read_text() for f in ("draw.c", "draw_logic.c", "main.c"))
        for src, a, b in ((d, "void draw_tick(void)\n{", "\n}\n"), (d, "bool draw_start_change(const char *subject, bool animated, const char *change)\n{", "bool draw_test_change("),
                          (l, "static void change_name(", "void draw_change_join(")):
            body = src[src.index(a):src.index(b, src.index(a))]
            for line in body.splitlines():
                if re.search(r"^\s+(char|drawing_t) .*(_MAX \+ 1\]|\bd = s_d)", line):
                    self.fail(line)
        self.assertIn("#define STAGE(n) (stack_low(", m)


if __name__ == "__main__":
    unittest.main()
