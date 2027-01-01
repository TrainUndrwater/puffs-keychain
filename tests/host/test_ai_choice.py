"""Who answers, Anthropic or OpenAI, is Puffs' own setting (31 Dec): voices.c's own code against a made-up Mac and flash."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
V = (FW / "voices.c").read_text()
BLOCK = V[V.index("#if CONFIG_PUFFS_LIVE_VOICE && CONFIG_PUFFS_MILESTONE >= 5\nstatic ai_choice_t s_ai"):V.index("// A GPT voice's hello (21 Dec")]

RUN = r'''
#include <stdio.h>
#include <stdlib.h>
#define CONFIG_PUFFS_LIVE_VOICE 1
#define CONFIG_PUFFS_MILESTONE 5
#include "ai_choice_logic.h"
static int64_t T = 1000; static int64_t esp_timer_get_time(void) { return T * 1000; }
static int f_voice = -1, f_moved = -1, flash_ok = 1, writes, tries;          // flash
static int mac_up, mac_gpt, mac_ready = 1, has_model = 1, posts, last_post;   // the Mac
static int wifi = 1, online, gone, key = 1, talking, calling, moving, held;
typedef int portMUX_TYPE; enum { portMUX_INITIALIZER_UNLOCKED };
#define portENTER_CRITICAL(m) (void)(held++ ? abort() : (void)0)
#define portEXIT_CRITICAL(m) (void)(held--)
typedef int nvs_handle_t, esp_err_t; enum { ESP_OK, NVS_READONLY = 0, NVS_READWRITE };
static int *slot(const char *k) { if (!strcmp(k, "gptvoice")) return &f_voice; if (!strcmp(k, "gptmoved")) return &f_moved; abort(); }
static int nvs_open(const char *n, int m, int *h) { if (held) abort(); if (m) { tries++; if (talking || calling || moving) abort(); } return m && !flash_ok ? 5 : 0; }
static void nvs_close(int h) {} static int nvs_commit(int h) { writes++; return 0; }
static int nvs_get_u8(int h, const char *k, uint8_t *v) { if (*slot(k) < 0) return 1; *v = *slot(k); return 0; }
static int nvs_set_u8(int h, const char *k, uint8_t v) { *slot(k) = v; return 0; }
static bool talk_busy(void) { return talking; } static bool live_busy(void) { return calling; } static bool nav_still(void) { return !moving; }
static bool sync_connected(void) { return wifi; } static bool mac_known_offline(void) { return gone; } static bool mac_online(void) { return online; }
static bool live_kit_have(void) { return key; }
static int events; static void storage_event(const char *f, ...) { events++; }
#define ESP_LOGI(...) (void)0
typedef struct { const char *s; } cJSON; static cJSON js;
typedef void sync_seal_t; typedef int *esp_http_client_handle_t; enum { HTTP_METHOD_POST }; static int cl;
static int *client(const char *p, int m, sync_seal_t **s) { if (held) abort(); last_post = !strcmp(p, "/model?use=gpt"); posts++; return &cl; }
#define heap_caps_calloc(n, s, c) calloc(n, s)
#define heap_caps_free free
static int esp_http_client_open(int *c, int n) { return mac_up ? ESP_OK : -1; } static int esp_http_client_fetch_headers(int *c) { return 0; }
static int esp_http_client_get_status_code(int *c) { return 200; } static void esp_http_client_cleanup(int *c) {}
static void sync_http_done(sync_seal_t **s) {}
static int sync_http_read(int *c, sync_seal_t *s, char *b, int n) { static int k; if ((k = !k)) { *b = '{'; return 1; } return 0; }
static cJSON *cJSON_Parse(const char *b) { if (!last_post || mac_ready) mac_gpt = last_post; js.s = mac_gpt ? "gpt" : "claude"; return &js; }
#define cJSON_GetObjectItem(j, k) (j)
static const char *cJSON_GetStringValue(cJSON *j) { return j ? j->s : NULL; } static void cJSON_Delete(cJSON *j) {}
static void (*job)(void *); static void *job_arg; enum { pdPASS = 1 }; static int no_room;
#define xTaskCreatePinnedToCoreWithCaps(f, n, st, a, p, h, c, m) (no_room ? 0 : (job = f, job_arg = a, pdPASS))
#define vTaskDeleteWithCaps(t) (void)0
''' + BLOCK + r'''
static void tick(void) { voices_gpt_tick(); if (job) { void (*f)(void *) = job; job = 0; f(job_arg); voices_gpt_tick(); } T += 100; }
static void checkin(void) { online = mac_up; gone = !mac_up; if (mac_up && has_model) voices_gpt_from_mac(mac_gpt); tick(); }
static void boot(void) { s_ai = (ai_choice_t){ .mac = -1 }; online = gone = 0; voices_gpt_load(); tick(); }
int main(int c, char **v)
{
    int *const at[] = { &f_voice, &f_moved, &flash_ok, &mac_up, &mac_gpt, &mac_ready, &has_model, &wifi, &key, &talking, &calling, &moving, &no_room };
    const char *const nm[] = { "voice", "moved", "flash", "mac", "macgpt", "ready", "model", "wifi", "key", "talk", "call", "move", "noroom" };
    for (int i = 1; i < c; i++) {
        char *a = v[i], *e = strncmp(a, "url:", 4) ? strchr(a, '=') : NULL;
        if (e) { *e = 0; int k = 0; while (strcmp(nm[k], a)) k++; *at[k] = atoi(e + 1); }
        else if (!strcmp(a, "boot")) boot();
        else if (!strcmp(a, "checkin")) checkin();
        else if (!strcmp(a, "tick")) tick();
        else if (!strcmp(a, "10min")) T += AI_REFUSED_MS;
        else if (!strcmp(a, "5s")) T += AI_SAVE_AGAIN_MS;
        else if (!strcmp(a, "gpt") || !strcmp(a, "claude")) voices_ask_gpt(*a == 'g');
        else if (!strncmp(a, "pick:", 5)) { char *u = strchr(a + 5, ':'); *u = 0; voices_gpt_picked(atoi(a + 5), u + 1); }
        else if (!strncmp(a, "url:", 4)) { char u[200]; snprintf(u, sizeof(u), "%s", a + 4); voices_gpt_report(u, sizeof(u)); printf("%s|url\n", u); }
        else if (!strcmp(a, "midpost")) { voices_gpt_tick(); voices_ask_gpt(!voices_gpt()); void (*f)(void *) = job; job = 0; if (f) f(job_arg); tick(); }
        else if (!strcmp(a, "?")) printf("%s mac=%s flash=%d/%d posts=%d writes=%d tries=%d events=%d|%s\n", voices_gpt() ? "gpt" : "claude",
            mac_gpt ? "gpt" : "claude", f_voice, f_moved, posts, writes, tries, events, voices_gpt_say());
        else abort();
    }
    return held;
}
'''


class AiChoice(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.TemporaryDirectory()
        cls.exe = Path(cls.d.name) / "t"
        src = Path(cls.d.name) / "t.c"
        src.write_text(RUN)
        subprocess.run(["cc", "-std=gnu11", "-w", "-I", str(FW), str(src), "-o", str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.d.cleanup()

    def go(self, words):
        r = subprocess.run([str(self.exe), *words.split()], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, words)
        out = []
        for line in r.stdout.splitlines():
            st, say = line.split("|")
            who, *kv = st.split()
            out.append({"who": who, "say": say, **dict(x.split("=") for x in kv)})
        return out

    def test_changed_with_the_mac_off_at_once_kept_and_handed_over_when_they_meet(self):
        a, b, c = self.go("voice=0 moved=2 mac=0 boot checkin gpt ? tick boot ? mac=1 checkin ?")
        self.assertEqual((a["who"], a["posts"]), ("gpt", "0"))            # at once, before anything is written or asked
        self.assertEqual((b["who"], b["flash"], b["posts"]), ("gpt", "1/2", "0"))   # over a restart, the Mac still off
        self.assertEqual((c["who"], c["mac"], c["posts"], c["say"]), ("gpt", "gpt", "1", ""))

    def test_a_change_with_the_mac_there_goes_over_at_once_and_once(self):
        a, b = self.go("voice=0 moved=2 mac=1 boot checkin gpt tick ? checkin checkin 10min checkin ?")
        self.assertEqual((a["mac"], a["posts"], a["writes"]), ("gpt", "1", "1"))
        self.assertEqual((b["posts"], b["writes"]), ("1", "1"))

    def test_the_first_start_takes_over_the_one_in_force_once(self):
        for was in (0, 1):
            a, b = self.go(f"voice={1 - was} moved=1 mac=1 macgpt={was} boot checkin tick ? macgpt={1 - was} checkin ?")
            who = "gpt" if was else "claude"
            self.assertEqual((a["who"], a["mac"], a["flash"], a["posts"]), (who, who, f"{was}/2", "0"))
            self.assertEqual((b["who"], b["mac"], b["posts"]), (who, who, "1"))     # from then on Puffs' wins
        a, b = self.go("mac=0 boot checkin ? gpt tick mac=1 checkin ?")      # nothing in flash, no Mac: nothing decided, nothing written
        self.assertEqual((a["who"], a["writes"]), ("claude", "0"))
        self.assertEqual((b["who"], b["mac"], b["flash"]), ("gpt", "gpt", "1/2"))    # a pick before the Mac was heard is the choice

    def test_the_mac_restarted_or_set_otherwise_puffs_wins(self):
        for mine in (0, 1):
            r, = self.go(f"voice={mine} moved=2 mac=1 macgpt={mine} boot checkin mac=0 checkin mac=1 macgpt={1 - mine} checkin ?")
            self.assertEqual((r["who"], r["mac"], r["posts"], r["writes"]), (("claude", "gpt")[mine],) * 2 + ("1", "0"))

    def test_a_pick_in_the_macs_app_is_taken_once_kept_and_handed_over(self):
        a, b = self.go("voice=0 moved=2 mac=1 boot checkin pick:71:gpt tick ? claude tick pick:71:gpt tick ?")
        self.assertEqual((a["who"], a["mac"], a["flash"], a["posts"]), ("gpt", "gpt", "1/2", "1"))
        self.assertEqual((b["who"], b["mac"], b["flash"]), ("claude", "claude", "0/2"))   # offered again: the change made here since stays
        a, b = self.go("voice=0 moved=2 mac=1 boot checkin pick:71:other ? pick:72:gpt pick:73:claude tick ?")
        self.assertEqual((a["who"], a["events"], b["who"]), ("claude", "0", "claude"))

    def test_each_check_in_says_what_puffs_has(self):
        def urls(words):
            r = subprocess.run([str(self.exe), *words.split()], capture_output=True, text=True, check=True)
            return [x.split("|")[0] for x in r.stdout.splitlines()]
        self.assertEqual(urls("voice=0 moved=2 boot url:h/status url:h/status?wait=50&v=ab gpt pick:7:gpt url:h/status"),
                         ["h/status?ai=claude", "h/status?wait=50&v=ab&ai=claude", "h/status?ai=gpt&pick=7"])
        self.assertEqual(urls("voice=1 moved=1 boot url:h/status"), ["h/status"])         # nothing decided here yet: nothing said
        s = (FW / "mac_status.c").read_text()
        self.assertIn("voices_gpt_report(url, sizeof(url));", s)
        self.assertIn("voices_gpt_picked(pick_id->valueint, pick_use);", s)

    def test_an_older_mac_says_nothing_and_changes_nothing(self):
        r, = self.go("voice=1 moved=2 mac=1 model=0 boot checkin checkin ?")
        self.assertEqual((r["who"], r["posts"], r["writes"]), ("gpt", "0", "0"))

    def test_a_failed_save_is_said_and_tried_again(self):
        a, b, c = self.go("voice=0 moved=2 mac=1 boot checkin flash=0 gpt tick tick tick ? 5s tick ? flash=1 5s tick ?")
        self.assertEqual((a["who"], a["mac"], a["flash"], a["tries"], a["events"]), ("gpt", "gpt", "0/2", "1", "1"))
        self.assertIn("Couldn't save", a["say"])
        self.assertEqual((b["tries"], b["events"]), ("2", "1"))                      # not every pass, said once in the log
        self.assertEqual((c["flash"], c["say"]), ("1/2", ""))

    def test_a_refusal_keeps_the_choice_says_so_and_asks_again_later(self):
        a, b, c = self.go("voice=0 moved=2 mac=1 ready=0 boot checkin gpt tick ? checkin checkin ? ready=1 10min checkin ?")
        self.assertEqual((a["who"], a["mac"], a["posts"]), ("gpt", "claude", "1"))
        self.assertIn("your Mac couldn't switch", a["say"])
        self.assertEqual(b["posts"], "1")
        self.assertEqual((c["mac"], c["posts"], c["say"]), ("gpt", "2", ""))

    def test_no_answer_waits_for_the_next_check_in_and_a_change_meanwhile_wins(self):
        a, b = self.go("voice=0 moved=2 mac=1 boot checkin mac=0 gpt tick tick tick ? mac=1 checkin ?")
        self.assertEqual((a["posts"], b["posts"], b["mac"]), ("1", "2", "gpt"))
        r, = self.go("voice=0 moved=2 mac=1 boot checkin gpt midpost tick ?")
        self.assertEqual((r["who"], r["mac"], r["flash"]), ("claude", "claude", "0/2"))
        r, = self.go("voice=0 moved=2 mac=1 boot checkin noroom=1 gpt tick noroom=0 checkin ?")
        self.assertEqual(r["mac"], "gpt")

    def test_nothing_is_written_or_asked_in_a_talk_or_while_something_moves(self):   # (the stub aborts on a write then)
        for hold in ("talk", "call"):
            a, b = self.go(f"voice=0 moved=2 mac=1 boot checkin {hold}=1 gpt tick tick ? {hold}=0 tick ?")
            self.assertEqual((a["who"], a["writes"], a["posts"]), ("gpt", "0", "0"))
            self.assertEqual((b["writes"], b["posts"]), ("1", "1"))
        a, b = self.go("voice=0 moved=2 mac=1 boot checkin move=1 gpt tick ? move=0 tick ?")
        self.assertEqual((a["writes"], b["writes"]), ("0", "1"))

    def test_the_small_text_is_true_with_the_mac_off(self):
        base = "voice=%d moved=2 mac=0 key=%d wifi=%d boot checkin tick ?"
        says = [self.go(base % x)[0]["say"] for x in ((0, 1, 1), (1, 1, 1), (1, 0, 1), (0, 1, 0))]
        self.assertIn("Anthropic answers through your Mac", says[0])
        self.assertIn("OpenAI still answers when you talk", says[1])
        self.assertIn("no OpenAI key", says[2])
        self.assertIn("once Wi-Fi is back", says[3])
        self.assertNotIn("nothing changed", V)
        for s in re.findall(r'\[AI_SAY_\w+\] = "([^"]*)"', V):
            self.assertLessEqual(len(s), 76, s)              # two lines of the page's label, as the one it stands in for

    def test_switched_by_voice_puffs_choice_moves_too(self):
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_model_switch as ms
        lines = [f"Okay, you're talking with {n} now." for n in (ms.NAMES["api"], ms.NAMES["openai"])]
        cfg = {"brain": "api"}
        s = ms.ModelSwitch(cfg, type("B", (), {"history": []})(), path=None, log=lambda *_: None)
        self.assertEqual([s.said("switch to OpenAI"), s.said("switch to Anthropic")], lines[::-1])
        src = '#include <stdio.h>\n#include "ai_choice_logic.h"\nint main(int c, char **v) { for (int i = 1; i < c; i++) printf("%d ", ai_said_switched(v[i])); }'
        p = Path(self.d.name) / "w"
        subprocess.run(["cc", "-w", "-I", str(FW), "-x", "c", "-", "-o", str(p)], input=src, text=True, check=True)
        out = subprocess.run([str(p), *lines, lines[1] + " Only until the bridge restarts, though.", "You're already talking with OpenAI.", ""],
                             capture_output=True, text=True).stdout
        self.assertEqual(out.split(), ["0", "1", "1", "-1", "-1"])
        self.assertIn("if (ai >= 0) voices_ask_gpt(ai);", (FW / "talk.c").read_text())
        live = (FW / "live.c").read_text()
        self.assertIn('if (!on_puffs() && type && name && !strcmp(type, "response.output_item.done") && !strcmp(name, "use_claude"))\n'
                      '        voices_ask_gpt(false);', live)


if __name__ == "__main__":
    unittest.main()
