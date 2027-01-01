"""31 Dec: a talk carried on after the Mac was lost asked OpenAI for Puffs' own tools in one event, and the data line (8 KB) refused it whole
as soon as mail or notes were in the list. Nothing was logged. Here: the longest list there can be fits the line, and an event the line
doesn't take is always a line in the log (once per event, however often it is tried again)."""
import pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
CJ = FW.parent / "managed_components" / "espressif__cjson" / "cJSON"
LIVE, RTC, HEAD = (FW / "live.c").read_text(), (FW / "live_rtc.c").read_text(), (FW / "live_rtc.h").read_text()


def func(src, head):
    at = src.index(head)
    return src[at:src.index("\n}\n", at) + 3]


def run(c, *files):
    with tempfile.TemporaryDirectory() as d:
        p = pathlib.Path(d)
        (p / "t.c").write_text(c)
        r = subprocess.run(["cc", "-w", "-I", str(FW), "-I", str(CJ), str(p / "t.c"), *map(str, files), "-o", str(p / "t")], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[:3000]
        return subprocess.run([str(p / "t")], capture_output=True, text=True, check=True, timeout=30).stdout


DEFS = "\n".join(re.findall(r"^#define LIVE_SEND_.*$", HEAD, re.M))
HEADS = "".join(f'#include "{h}"\n' for h in ("draw_logic.h", "live_tools_logic.h", "mailcal_logic.h", "mynotes_logic.h", "remember_logic.h",
                                              "first_logic.h", "remind_logic.h", "house_notes_logic.h"))


class Fits(unittest.TestCase):
    def test_every_tool_at_once_fits(self):
        out = run('#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <stdbool.h>\n#include "cJSON.h"\n' + HEADS + DEFS + r'''
#define CONFIG_PUFFS_VOICE_NOTES 1
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define use_log(...) ((void)0)
static bool sonos_find_on(void) { return true; }
static bool mailcal_ready(void) { return true; }
static bool mynotes_ready(void) { return true; }
static bool house_notes_about(void) { return true; }
void mc_unsay(char *s) {} void mn_unsay(char *s) {}
lt_kind_t lt_kind(const char *n) { return !strcmp(n, "music") ? LT_MUSIC : 0; }
''' + func(LIVE, "static bool puffs_tools(cJSON *rs") + func(LIVE, "static char *carry_tools(cJSON *s)") + r'''
int main(void)
{
    static char kit[4000], words[3201];
    memset(words, 'w', 3200);   /* more than the kit's own words for its lookups have been */
    snprintf(kit, sizeof(kit), "{\"delegation\":{\"type\":\"responses\",\"responses\":{\"instructions\":\"%s\",\"tools\":[{\"type\":\"web_search\"}]}}}", words);
    char *ev = carry_tools(cJSON_Parse(kit));
    cJSON *u = cJSON_Parse(ev), *t = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(u, "session"), "delegation"), "responses"), "tools");
    printf("%zu %d %d %d\n", strlen(ev), (int)LIVE_SEND_TAKES(strlen(ev)), LIVE_SEND_MAX, cJSON_GetArraySize(t));
    printf("%d\n", carry_tools(cJSON_Parse("{}")) == NULL);
}''', CJ / "cJSON.c")
        n, takes, most, tools = map(int, out.split()[:4])
        self.assertGreater(tools, 18)
        self.assertGreater(n, 8192)                        # (what it was refused for)
        self.assertLess(takes + 5456, most, "no room left beside a tool's longest answer: a shorter list or a higher LIVE_SEND_MAX")
        self.assertEqual(out.split()[4], "1")

    def test_what_isnt_taken_is_logged(self):
        out = run('#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <stdbool.h>\n#include <stdint.h>\n#include <stdatomic.h>\n' + DEFS + r'''
enum { ESP_PEER_ERR_NONE = 0, ESP_PEER_ERR_OVER_LIMITED = -7, ESP_PEER_DATA_CHANNEL_STRING = 1 };
typedef struct { int type; uint16_t stream_id; uint8_t *data; int size; } esp_peer_data_frame_t;
static atomic_int s_events_id; static atomic_bool s_connected = true; static void *s_peer = &s_events_id;
static int full, asked;
static int esp_peer_send_data(void *p, esp_peer_data_frame_t *f) { asked++; return full ? -9 : 0; }
#define use_log_keep(...) (printf(__VA_ARGS__), puts(""))
''' + func(RTC, "bool live_rtc_send(const char *json)") + r'''
int main(void)
{
    static char big[30001]; memset(big, 'x', 30000);
    printf("%d\n", live_rtc_send("small"));
    printf("%d", live_rtc_send(big)); printf("%d", live_rtc_send(big)); printf(" asked %d\n", asked);
    full = 1; printf("%d", live_rtc_send("small")); printf("%d\n", live_rtc_send("small"));
    full = 0; printf("%d\n", live_rtc_send("small"));
    full = 1; printf("%d\n", live_rtc_send("small"));
}''')
        self.assertEqual(out.splitlines(), ["1", "live: an event of 30000 bytes not taken (too long, -7), the line holds 24576", "00 asked 1",
                                            "live: an event of 5 bytes not taken (not now, -9), the line holds 24576", "00", "1",
                                            "live: an event of 5 bytes not taken (not now, -9), the line holds 24576", "0"])

    def test_the_line_and_the_talk_use_it(self):
        self.assertIn(".send_cache_size = LIVE_SEND_MAX,", RTC)
        self.assertEqual(RTC.count("esp_peer_send_data("), 1)   # the one way out, so nothing goes past the log
        on = func(LIVE, "static bool carry_on(")
        self.assertIn("if (s_tools_ev && live_rtc_send(s_tools_ev))", on)
        self.assertEqual(on.count("tools_ev_done();"), 3)       # sent, a new link, the end
        self.assertIn("s_tools_ev = carry_tools(s);", func(LIVE, "static bool carry_from_mac("))


if __name__ == "__main__":
    unittest.main()
