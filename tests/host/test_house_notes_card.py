"""A camera note with the Mac off: "saved" only once their words are on the memory card (29 Dec). The real
house_notes.c runs here with a folder as the card and a made-up OpenAI. Made-up names only."""
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731

FAKE = r'''
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CONFIG_PUFFS_LIVE_VOICE 1
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 0
#define portMAX_DELAY 0
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define ESP_OK 0
#define STORAGE_ROOT "card"
// encryption: every byte turned over, so plain words on the card are seen; the tag is a sum
typedef int mbedtls_gcm_context;
#define mbedtls_gcm_init(g) ((void)(g))
#define mbedtls_gcm_free(g) ((void)(g))
#define mbedtls_gcm_setkey(g, a, k, n) 0
#define mbedtls_md_info_from_type(x) 0
#define mbedtls_md_hmac(a, k, n, w, m, out) (memset(out, 1, 32), 0)
#define esp_fill_random(b, n) memset(b, 7, n)
static inline int mbedtls_gcm_crypt_and_tag(void *g, int m, size_t n, const uint8_t *iv, int i, const uint8_t *ad, int a, const uint8_t *in, uint8_t *out, int t, uint8_t *tag)
{ uint8_t s = 0; (void)g; (void)m; (void)iv; (void)i; (void)ad; (void)a; for (size_t k = 0; k < n; k++) { s += in[k]; out[k] = ~in[k]; } memset(tag, s, t); return 0; }
#define MBEDTLS_GCM_ENCRYPT 1
static inline int mbedtls_gcm_auth_decrypt(void *g, size_t n, const uint8_t *iv, int i, const uint8_t *ad, int a, const uint8_t *tag, int t, const uint8_t *in, uint8_t *out)
{ uint8_t s = 0; (void)g; (void)iv; (void)i; (void)ad; (void)a; (void)t; for (size_t k = 0; k < n; k++) { out[k] = ~in[k]; s += out[k]; } return s == tag[0] ? 0 : -1; }
extern bool no_key;
#define sync_home_key() (no_key ? NULL : "home")
typedef void *SemaphoreHandle_t;
typedef void *esp_http_client_handle_t;
#define xSemaphoreCreateMutex() ((void *)1)
#define xSemaphoreTake(a, b) ((void)(a))
#define xSemaphoreGive(a) ((void)(a))
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_calloc(a, b, c) calloc(a, b)
#define heap_caps_free free
#define vTaskDelay(x) ((void)(x))
#define vTaskDeleteWithCaps(x) ((void)(x))
#define xTaskCreateWithCaps(f, a, b, c, d, e, g) ((f)(NULL), pdPASS)
#define use_log(...) ((void)snprintf(last_log, sizeof(last_log), __VA_ARGS__))
extern char last_log[200], line_shown[100], asked[20000];
extern int64_t clock_us;
extern bool card, private_read, strangers, on_puffs;
extern int http;
#define esp_timer_get_time() clock_us
#define storage_ready() card
#define mailcal_read_private() private_read
#define mailcal_had_strangers() strangers
#define mailcal_strangers() ((void)(strangers = true))
#define heap_caps_realloc(p, n, c) realloc(p, n)
#define watch_cam_known(id) false
static inline bool watch_about_words(const char *id, char *out, size_t n)
{ const char *s = !strcmp(id, "w1") ? "Lee wrote: is Friday OK?" : !strcmp(id, "c9") ? "Porch: a parcel" : ""; snprintf(out, n, "%s", s); return *s; }
#define live_on_puffs() on_puffs
#define live_show_line(s) ((void)snprintf(line_shown, sizeof(line_shown), "%s", s))
#define live_kit_key(b, n) (strcpy(b, "k"), true)
extern bool full; extern int counted;
#define live_openai_post(u, k, t) (full ? NULL : (void *)1)
#define month_asked(sent, st, j, n, in, out) ((void)(counted += (sent) && (st) == 200 && (n) == (int)strlen(j) && (n) > 0 && (in) > 0 && (out) == 500))
#define esp_http_client_open(c, n) ESP_OK
#define esp_http_client_fetch_headers(c) 0
#define esp_http_client_get_status_code(c) http
#define esp_http_client_cleanup(c) ((void)(c))
static inline int esp_http_client_write(void *c, const char *b, int n) { (void)c; snprintf(asked, sizeof(asked), "%.*s", n, b); return n; }
int esp_http_client_read(void *c, char *b, int n);
#define sync_connected() true
#define sync_away() false
#define mac_online() false
#define live_busy() false
#define watch_post(a, b, c, d, e) 0
static inline size_t fake_cpy(char *d, const char *s, size_t n) { size_t k = strlen(s); if (n) { size_t m = k < n - 1 ? k : n - 1; memcpy(d, s, m); d[m] = 0; } return k; }
#define strlcpy fake_cpy
'''

MAIN = r'''
#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include "fake.h"
#include "house_notes.h"
char last_log[200], line_shown[100], asked[20000];
int64_t clock_us = 1;
bool full; int counted; bool no_key, card = true, private_read, strangers, on_puffs = true;
int http = 0, sent;
static const char *ANS = "{\"output\":[{\"content\":[{\"text\":\"{\\\"changes\\\":[{\\\"do\\\":\\\"add\\\",\\\"n\\\":0,\\\"line\\\":\\\"Kim: by the shed\\\"}]}\"}]}]}";
int esp_http_client_read(void *c, char *b, int n) { (void)c; int k = (int)strlen(ANS) - sent; if (k > n) k = n; memcpy(b, ANS + sent, k); sent += k; return k; }
static char f[9000];
static const char *said(void) { FILE *p = fopen("card/puffs/camera_said", "r"); size_t n = 0; memset(f, 0, sizeof(f)); if (p) { n = fread(f, 1, sizeof(f) - 1, p); fclose(p); }
    if (!n) return "";
    assert(n > 28 && !strstr(f + 12, "Kim"));   /* never plain words on the card */
    for (size_t k = 12; k < n - 16; k++) f[k] = ~f[k];
    f[n - 16] = 0; return f + 12; }
static void tick(void) { sent = 0; asked[0] = 0; house_notes_tick(); }
static void later(int s) { clock_us += (int64_t)s * 1000000; }
int main(int argc, char **argv) {
    char t[400];
    house_t h;
    int step = atoi(argv[1]);
    (void)argc;
    mkdir("card", 0775);
    house_notes_init();
    if (step == 7) {                      /* no home key yet: never "saved", and what the card has isn't written over */
        no_key = true; tick();
        house_notes_call_begin("c1"); house_notes_heard(true, "That's Alex"); house_notes_tool("That's Alex", t, sizeof(t));
        assert(!strcmp(t, HOUSE_NOT_SAVED)); house_notes_call_end(true); tick();
        no_key = false; tick(); tick(); assert(strstr(said(), "Kim") && strstr(said(), "Alex")); return 0;
    }
    tick();
    if (step == 2) {                      /* a restart: what waited is asked, and its words go once it's in the list */
        http = 200; later(61); tick();
        assert(house_notes_copy(&h) == 1 && !strcmp(h.t[0], "Kim: by the shed"));
        assert(!*said() && counted == 1); return 0;                              /* its cost, once */
    }
    house_notes_clip("Yard", "a person"); house_notes_call_begin("c1");
    if (step == 1) {
        house_notes_heard(true, "That's Kim by the shed"); assert(!*said());
        house_notes_heard(false, "One sec"); tick(); assert(strstr(said(), "That's Kim by the shed"));   /* before any tool */
        assert(!*asked);                                                         /* asked only after the call */
        house_notes_tool("That's Kim by the shed", t, sizeof(t));
        assert(!strcmp(t, HOUSE_SAVED) && !strcmp(line_shown, "Saved for next time"));
        house_notes_call_end(true); http = 0;
        full = true; tick(); assert(!*asked && !counted && strstr(said(), "Kim")); full = false; later(61);   /* the month's limit: as out of reach, the words wait */
        for (int i = 0; i < 20; i++) { tick(); later(3600); }                     /* OpenAI out of reach for hours */
        assert(strstr(said(), "That's Kim by the shed"));
        house_notes_call_begin("c2"); house_notes_heard(true, "That's Alex"); house_notes_call_end(true); tick();
        assert(strstr(said(), "Kim") && strstr(said(), "Alex") && strstr(asked, "Kim") && strstr(asked, "Alex"));
    } else if (step == 3) {               /* the card fails: never "saved", and tried again */
        card = false;
        house_notes_heard(true, "That's Kim"); house_notes_tool("That's Kim", t, sizeof(t));
        assert(!strcmp(t, HOUSE_NOT_SAVED) && !strcmp(line_shown, "Not saved yet"));
        card = true; house_notes_call_end(true); http = 0; tick(); assert(strstr(said(), "That's Kim"));
    } else if (step == 4) {               /* mail was read: nothing said after that is kept, what was called saved is */
        house_notes_tool("That's Kim", t, sizeof(t)); assert(!strcmp(t, HOUSE_SAVED));
        private_read = true;
        house_notes_heard(true, "the bank wrote"); house_notes_heard(false, "Yes"); tick();
        house_notes_tool("the bank wrote", t, sizeof(t)); assert(!strcmp(t, HOUSE_PRIVATE));
        house_notes_call_end(false); tick(); assert(strstr(said(), "Kim") && !strstr(said(), "bank") && !strstr(asked, "bank"));
    } else if (step == 5) {               /* after a web page only the transcript is kept; with none, not saved */
        strangers = true;
        house_notes_tool("Buy this", t, sizeof(t)); assert(!strcmp(t, HOUSE_NOT_SAVED));
        house_notes_heard(true, "That's Kim"); house_notes_tool("Buy this", t, sizeof(t));
        assert(!strcmp(t, HOUSE_SAVED) && strstr(said(), "Kim") && !strstr(said(), "Buy"));
    } else if (step == 6) {               /* nothing in it; a call about nothing; a call the Mac runs */
        house_notes_tool("  ", t, sizeof(t)); assert(!strncmp(t, "Nothing was saved", 17));
        on_puffs = false; house_notes_heard(true, "That's Kim"); house_notes_heard(false, "Ok"); tick(); assert(!*said());
        house_notes_call_begin(""); assert(!house_notes_about());
        house_notes_tool("That's Kim", t, sizeof(t)); assert(!strncmp(t, "Nothing was saved", 17));
    } else if (step == 8) {               /* Ask on another alert: its words for GPT, none of the talk a camera note (31 Dec) */
        house_notes_call_begin("w1"); assert(!house_notes_about());
        char *g = house_notes_for_call();
        assert(g && strstr(g, "Lee wrote: is Friday OK?") && !strstr(g, "camera clip") && strangers); free(g);
        house_notes_heard(true, "remember the camera, is it Kim"); house_notes_heard(false, "Yes"); tick(); assert(!*said());
        house_notes_call_end(true); tick(); assert(!*said() && !*asked);
        strangers = false;
        house_notes_call_begin("w2"); assert(!house_notes_about() && !house_notes_for_call() && !strangers);   /* gone from the list */
        house_notes_call_begin("c9"); assert(house_notes_about());                     /* a talk press over a video */
        g = house_notes_for_call(); assert(g && strstr(g, "What it showed: Porch: a parcel") && !strstr(g, "Lee") && !strangers); free(g);
        house_notes_call_begin(""); assert(!house_notes_for_call());
    }
    return 0;
}
'''

LOGIC = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "house_notes_logic.h"
int main(int argc, char **argv) {
    if (argc > 1) { puts(HOUSE_TOOL_JSON); return 0; }
    char b[30];
    house_join(b, sizeof(b), NULL, "now"); assert(!strcmp(b, "now"));
    house_join(b, sizeof(b), "old", ""); assert(!strcmp(b, "old"));
    house_join(b, sizeof(b), "old", "now"); assert(!strcmp(b, "old\n\nnow"));
    house_join(b, sizeof(b), "first line here\nsecond line", "the newest"); assert(!strcmp(b, "second line\n\nthe newest"));
    house_join(b, sizeof(b), "one long old line with no break", "the newest"); assert(!strcmp(b, "the newest"));
    house_join(b, 4, "old", "x\xC3\xA9yz"); assert(!strcmp(b, "yz") || !strcmp(b, "\xC3\xA9y") || strlen(b) <= 3);
    house_join(b, sizeof(b), NULL, NULL); assert(!*b);
    const char *yes[] = { "That's Kim by the shed", "no, that was Alex", "Okay so that's the mail truck", "Kim, sweeping" };
    const char *no[] = { "Who is that", "that's Kim, right?", "Okay, play some jazz", "Hey Puffs, is that Kim", "thanks", "", "um", "Send an email to Kim" };
    for (unsigned i = 0; i < sizeof(yes) / sizeof(*yes); i++) assert(house_told(yes[i]));
    for (unsigned i = 0; i < sizeof(no) / sizeof(*no); i++) assert(!house_told(no[i]));
    assert(!house_told(NULL));
    return 0;
}
'''
CJSON = next(iter(sorted((ROOT / "firmware" / "managed_components").glob("*cjson/cJSON/cJSON.c"))), None)
SAN = ["-std=gnu11", "-g", "-fsanitize=address,undefined", "-Wall"]


class Card(unittest.TestCase):
    @unittest.skipUnless(CJSON, "needs managed_components")
    def test_the_real_file_with_a_folder_as_the_card(self):
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            for n in ("house_notes.c", "house_notes.h", "house_notes_logic.c", "house_notes_logic.h", "live_kit_logic.h", "live_logic.h"):
                shutil.copy(FW / n, d / n)
            for n in re.findall(r'#include "([^"]+)"', read("house_notes.c")) + ["sdkconfig.h"]:
                if not (d / n).exists() and n != "cJSON.h":
                    (d / n).parent.mkdir(exist_ok=True)
                    (d / n).write_text('#include "fake.h"\n')
            (d / "fake.h").write_text(FAKE)
            (d / "main.c").write_text(MAIN)
            subprocess.run(["cc", *SAN, f"-I{d}", f"-I{CJSON.parent}", "main.c", "house_notes.c", "house_notes_logic.c", str(CJSON), "-lm", "-o", "t"], cwd=d, check=True)
            env = {"ASAN_OPTIONS": "detect_leaks=0"}
            for step in (1, 2, 1, 7, 3, 4, 5, 6, 8):
                if step in (3, 4, 5, 6, 8):
                    shutil.rmtree(d / "card")
                r = subprocess.run(["./t", str(step)], cwd=d, env=env, capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, (step, r.stderr[-1500:]))

    def test_words(self):
        import json
        with tempfile.TemporaryDirectory() as d:
            (pathlib.Path(d) / "t.c").write_text(LOGIC)
            subprocess.run(["cc", *SAN, "-Werror", f"-I{FW}", f"{d}/t.c", str(FW / "house_notes_logic.c"), "-o", f"{d}/t"], check=True)
            subprocess.run([f"{d}/t"], check=True)
            tool = json.loads(subprocess.run([f"{d}/t", "x"], check=True, capture_output=True, text=True).stdout)
        self.assertEqual((tool["name"], tool["parameters"]["required"]), ("camera_note", ["words"]))


class Wired(unittest.TestCase):
    def test_offered_only_about_a_video_and_answered_on_puffs(self):
        lv, lt = read("live.c"), read("live_tools.c")
        self.assertIn("if (tools && clip) cJSON_AddItemToArray(tools, cJSON_Parse(HOUSE_TOOL_JSON));", lv)
        self.assertIn('clip ? HOUSE_HINT : "");', lv)
        self.assertIn("(clip ? sizeof(HOUSE_HINT) : 0)", lv)
        self.assertIn("house_notes_call_end(!mailcal_read_private());", lv)
        self.assertIn("house_notes_about() && name && !strcmp(name, HOUSE_TOOL) ? LT_CAMNOTE", lt)
        self.assertIn("house_notes_about() && house_told(words)", lt)       # the Mac lost mid-call
        self.assertIn("house_notes_tool(a.args, text, sizeof(text)); heap_caps_free(a.args);", lt)

    def test_nothing_long_with_interrupts_off(self):
        self.assertNotIn("CRITICAL", read("house_notes.c"))   # 4 KB of words: a mutex (29 Dec)
        w = read("live.c").split("static void words(bool you, const char *t)")[1]
        self.assertLess(w.index("portEXIT_CRITICAL(&s_mux);"), w.index("house_notes_heard(you, t);"))

    def test_the_list_is_saved_before_the_words_go(self):
        t = read("house_notes.c").split("static void notes_task(void *arg)")[1]
        self.assertLess(t.index("pend_save(false)"), t.index("ask();"))
        self.assertLess(t.index("save();", t.index("ask();")), t.rindex("pend_save(false)"))


if __name__ == "__main__":
    unittest.main()
