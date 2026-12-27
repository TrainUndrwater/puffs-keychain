"""Voice notes' store (vnotes.c), the real file on a real folder: a recording's page, the Mac's words arriving, to-dos,
the sound kept after the Mac has it, a crash's note, the list's end, a full card, and playing. Made-up words only.
FreeRTOS is stood in for by running each task until it has nothing left to do."""
import os
import pathlib
import subprocess
import tempfile
import unittest

from test_nest import cjson

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
STUBS = r'''
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define EXT_RAM_BSS_ATTR
#define CONFIG_PUFFS_SAMPLE_RATE 16000
#define STORAGE_ROOT "."
#define STORAGE_INBOX "./puffs/inbox"
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_calloc(a, n, c) calloc(a, n)
#define heap_caps_free free
#define portMAX_DELAY 0
#define pdTRUE 1
#define pdPASS 1
typedef void *QueueHandle_t; typedef int *SemaphoreHandle_t; typedef void *TaskHandle_t;
static jmp_buf out_; static char q_[12][256]; static int qn; static size_t qs;
static int held; static SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &held; }
static void xSemaphoreTake(int *m, int t) { if ((*m)++) abort(); } static void xSemaphoreGive(int *m) { if (--*m) abort(); }
static QueueHandle_t xQueueCreateWithCaps(int n, size_t s, int c) { qs = s; return q_; }
static int xQueueSend(QueueHandle_t q, const void *j, int t) { if (qn == 12) return 0; memcpy(q_[qn++], j, qs); return 1; }
static int xQueueReceive(QueueHandle_t q, void *j, int t) { if (!qn) longjmp(out_, 1); memcpy(j, q_[0], qs); memmove(q_[0], q_[1], sizeof q_[0] * --qn); return 1; }
#define xTaskCreatePinnedToCoreWithCaps(f, n, s, a, p, h, c, m) (((void **)(h) ? (void)(*(void **)((void *)(h) ? (void *)(h) : (void *)&dummy_) = &dummy_) : (void)0), 1)
static void *dummy_;
#define ulTaskNotifyTake(a, b) longjmp(out_, 1)
#define xTaskNotifyGive(t) ((void)0)
#include "vnotes_logic.h"
static void (*done_)(const vn_rec_t *); static void audio_note_on_done(void (*f)(const vn_rec_t *)) { done_ = f; }
static bool audio_note_active(void) { return false; } static bool audio_incognito(void) { return SILENT; }
static bool live_busy(void) { return false; } static bool talk_busy(void) { return false; }
static bool storage_ready(void) { return true; } static uint64_t FREE_ = 1ULL << 40; static uint64_t storage_free_bytes(void) { return FREE_; }
#define storage_event(...) (printf("event "), printf(__VA_ARGS__), puts(""))
#define use_log(...) (printf("log "), printf(__VA_ARGS__), puts(""))
static int watch_request(const char *p, bool post, char *o, size_t n, int ms) { printf("mac %s\n", p); return MAC; }
static long played; static void audio_speaker_sample(bool on) {} static void audio_play(int16_t *b, size_t n) { played += n; }
'''
MAIN = r'''
static void drain(void) { if (!setjmp(out_)) worker(NULL); }
static void rec(const char *id, int64_t at, int s)
{
    char p[96]; snprintf(p, sizeof p, STORAGE_INBOX "/%s.wav", id);
    FILE *f = fopen(p, "wb"); static char z[32000]; fwrite(z, 1, 44, f); for (int i = 0; i < s; i++) fwrite(z, 1, 32000, f); fclose(f);
    vn_rec_t r = { .end = VN_END_STOP, .rec_ms = s * 1000, .saved = true, .at = at, .peak_db = -20 }; strcpy(r.id, id);
    for (int i = 0; i < VN_BARS; i++) r.bars[i] = i;
    done_(&r); drain();
}
static void list(void) { vn_item_t it[VN_MAX]; int n = vnotes_list(it, VN_MAX); printf("list %d", n); for (int i = 0; i < n && i < 4; i++) printf(" %.8s/%d/%d/%s", it[i].id, it[i].state, it[i].left, it[i].title); puts(""); }
static void show(const char *id)
{
    vnotes_open(id); drain(); vn_note_t *v = vnotes_opened();
    if (!v) { puts("note none"); return; }
    printf("note %s|%s|%s|%d|%d|%d", v->it.title, v->summary, v->transcript, v->todos, v->audio, v->bars[41]);
    for (int i = 0; i < v->todos; i++) printf("|%d %s", v->done[i], v->todo[i]);
    puts(""); vnotes_free(v);
}
static void mac(const char *j) { printf("took %d\n", vnotes_from_mac(j)); drain(); }
int main(void)
{
    mkdir("puffs", 0775); mkdir("puffs/inbox", 0775); vnotes_start();
    vnotes_want_list(); drain(); list();
    rec("20260101T100000Z_note", 1000, 2); rec("20260102T100000Z_note", 2000, 3); list();
    vn_rec_t r; printf("result %d", vnotes_result(&r)); printf(" %d\n", vnotes_result(&r));
    mac("{\"id\":\"20260102T100000Z_note\",\"state\":\"writing\"}"); list();
    vnotes_open("20260102T100000Z_note"); drain(); vnotes_free(vnotes_opened()); unsigned rv = vnotes_rev();
    mac("{\"id\":\"20260102T100000Z_note\",\"state\":\"done\",\"title\":\"Lamp plans\",\"summary\":\"It moves.\",\"transcript\":\"We move\\nthe lamp.\",\"todos\":[{\"t\":\"Measure\",\"done\":false},{\"t\":\"Buy tape\",\"done\":true}]}");
    vn_note_t *live = vnotes_opened(); printf("open page refilled %d moved %d\n", live && !strcmp(live->summary, "It moves."), vnotes_rev() != rv); vnotes_free(live); vnotes_open("");
    list(); show("20260102T100000Z_note");
    printf("kept %d\n", vnotes_keep_audio("20260102T100000Z_note.wav")); drain(); list(); show("20260102T100000Z_note");
    printf("not ours %d %d\n", vnotes_keep_audio("20260102T100000Z_amb.wav"), vnotes_keep_audio("../x_note.wav"));
    vnotes_tick_todo("20260102T100000Z_note", 0, true); drain(); vnotes_tick_todo("20260102T100000Z_note", 9, true); drain(); list();
    vnotes_play("20260102T100000Z_note", 1000); if (!setjmp(out_)) player(NULL);
    printf("played %ld at %u ended %d\n", played, (unsigned)vnotes_play_ms(), vnotes_play_ended());
    mac("{\"id\":\"boot00012-0003_note\",\"state\":\"empty\",\"at\":1500,\"secs\":4}"); list();
    mac("{\"id\":\"../../evil\",\"state\":\"done\"}"); mac("nonsense");
    // a new start reads the same list from the card, and a torn page is passed over
    FILE *f = fopen("puffs/notes/20260109T100000Z_note.vn", "wb"); fputs("{\"id\":\"2026", f); fclose(f);
    s_n = 0; atomic_store(&s_listed, false); vnotes_want_list(); drain(); list();
    vnotes_recovered("20260110T100000Z_note.wav", 44 + 64000, true); vnotes_recovered("20260110T100001Z_note.wav", 0, true);
    vnotes_recovered("20260110T100000Z_amb.wav", 9999, true);
    // what waits for the Mac: counted from the card itself, a crash's note too, never a clip or a half-written file
    printf("waiting %d", vnotes_waiting()); fclose(fopen("puffs/inbox/20260110T100000Z_note.wav", "wb")); fclose(fopen("puffs/inbox/20260110T100000Z_amb.wav", "wb"));
    fclose(fopen("puffs/inbox/20260111T100000Z_note.wav.part", "wb")); vnotes_recount(); drain(); printf(" %d", vnotes_waiting());
    remove("puffs/inbox/20260110T100000Z_note.wav"); vnotes_recount(); drain(); printf(" %d", vnotes_waiting());
    atomic_store(&s_waiting, -1); printf(" start %d", vnotes_waiting()); drain(); printf(" %d\n", vnotes_waiting());
    remove("puffs/inbox/20260110T100000Z_amb.wav"); remove("puffs/inbox/20260111T100000Z_note.wav.part");
    // the card is low on room: the sound of the oldest the Mac has goes, never one still waiting
    FREE_ = 1 << 20; char id[40];
    for (int i = 0; i < 31; i++) { snprintf(id, sizeof id, "202602%02dT100000Z_note", i + 1); rec(id, 5000 + i, 1);
        if (i == 5) { char j[90]; snprintf(j, sizeof j, "{\"id\":\"%s\",\"state\":\"done\",\"title\":\"Six\"}", id); mac(j); strcat(id, ".wav"); vnotes_keep_audio(id); drain(); } }
    list(); printf("old page gone %d unsent kept %d sound in inbox %d low room %d\n", access("puffs/notes/20260102T100000Z_note.vn", F_OK) != 0,
        access("puffs/notes/20260101T100000Z_note.vn", F_OK) == 0, access("puffs/inbox/20260101T100000Z_note.wav", F_OK) == 0, access("puffs/notes/20260206T100000Z_note.wav", F_OK) != 0);
}
'''


class Store(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = cjson()
        if not d:
            raise unittest.SkipTest("ESP-IDF's cJSON isn't on this computer")
        cls.t = tempfile.TemporaryDirectory()
        t = pathlib.Path(cls.t.name)
        src = "\n".join(line for line in (FW / "vnotes.c").read_text().split("\n") if not (line.startswith("#include") and
                        any(k in line for k in ("freertos", "esp_", '"audio.h"', '"live.h"', '"storage.h"', '"talk.h"', '"use_log.h"', '"watch.h"'))))
        (t / "m.c").write_text(STUBS.replace("SILENT", "false").replace("return MAC;", "return 0;") + src + MAIN)
        h = pathlib.Path("/usr/include/string.h")   # not there on a Mac, whose libc has strlcpy
        flags = [] if os.uname().sysname == "Darwin" or not h.exists() or "strlcpy" in h.read_text() else \
            ["-Dstrlcpy(d,s,n)=snprintf(d,n,\"%s\",s)"]
        subprocess.run(["cc", "-g", "-D_GNU_SOURCE", "-fsanitize=address,undefined", *flags, f"-I{FW}", f"-I{d}", str(t / "m.c"), str(FW / "vnotes_logic.c"),
                        str(d / "cJSON.c"), "-lm", "-o", str(t / "m")], check=True)
        (t / "card").mkdir()
        cls.o = subprocess.run([str(t / "m")], cwd=t / "card", check=True, capture_output=True, text=True,
                               env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"}).stdout.split("\n")

    @classmethod
    def tearDownClass(cls):
        cls.t.cleanup()

    def has(self, *lines):
        i = 0
        for want in lines:   # in this order
            self.assertIn(want, self.o[i:], "\n".join(self.o))
            i = self.o.index(want, i) + 1

    def test_a_recording_is_on_the_list_and_the_mac_is_told(self):
        self.has("list 0", "log vnote id=20260101T100000Z_note from=app end=stop rec_s=2.0 pause_s=0.0 lost_ms=0 peak_db=-20 saved=yes",
                 "mac /vnote/new?id=20260101T100000Z_note", "list 2 20260102/0/0/ 20260101/0/0/", "result 1 0")

    def test_a_waiting_note_is_said_in_every_check_in(self):
        """A note saved while the Mac slept waited 8 minutes after the lid was opened: a push, not a timer."""
        self.has("waiting 2 2 1 start 0 1")
        m = (FW / "mac_status.c").read_text()
        self.assertIn("int notes = vnotes_waiting();", m[m.index('"%s/status?wait=%d&v=%s"'):m.index("esp_http_client_init(&cfg);", m.index('"%s/status?wait=%d&v=%s"'))])
        s = (FW / "sync.c").read_text()
        self.assertIn("if (note) vnotes_recount();", s[s.index("static esp_err_t h_delete("):s.index("static bool query_value(")])   # clips never rescan

    def test_the_macs_words_fill_it_in_even_while_its_open(self):
        self.has("list 2 20260102/1/0/ 20260101/0/0/", "open page refilled 1 moved 1", "list 2 20260102/2/1/Lamp plans 20260101/0/0/",
                 "note Lamp plans|It moves.|We move\nthe lamp.|2|1|41|0 Measure|1 Buy tape".split("\n")[0])

    def test_the_sound_stays_to_play_and_the_page_keeps_its_words(self):
        self.has("kept 1", "list 2 20260102/2/1/Lamp plans 20260101/0/0/", "not ours 0 0", "played 32000 at 3000 ended 1")

    def test_a_tick_is_kept_and_told(self):
        self.has("mac /vnote/todo?id=20260102T100000Z_note&i=0&done=1", "list 2 20260102/2/0/Lamp plans 20260101/0/0/")
        self.assertEqual(sum("/vnote/todo" in x for x in self.o), 1)   # one that isn't there: nothing

    def test_a_note_saved_after_a_crash_gets_its_page(self):
        self.has("took 1", "list 3 20260102/2/0/Lamp plans boot0001/3/0/ 20260101/0/0/", "took 0", "took 0",
                 "list 3 20260102/2/0/Lamp plans boot0001/3/0/ 20260101/0/0/")

    def test_a_restart_mid_recording_is_logged(self):
        rows = [x for x in self.o if "end=restart" in x]
        self.assertEqual(rows, ["log vnote id=20260110T100000Z_note from=app end=restart rec_s=2.0 pause_s=0.0 lost_ms=0 peak_db=-90 saved=yes",
                                "log vnote id=20260110T100001Z_note from=app end=restart rec_s=0.0 pause_s=0.0 lost_ms=0 peak_db=-90 saved=no"])
        s = (FW / "storage.c").read_text()
        self.assertIn("vnotes_recovered(to + sizeof(STORAGE_INBOX), bytes, kept);", s[s.index("Leftover .part files"):s.index("One time (owner, 9 Dec")])

    def test_only_what_the_mac_has_makes_room(self):
        self.has("old page gone 1 unsent kept 1 sound in inbox 1 low room 1")


if __name__ == "__main__":
    unittest.main()
