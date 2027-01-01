"""31 Dec: one new link inside a talk. What could go wrong round it: coming up after the hold ran out, the old session's hang-up
lost in a second drop, a tool that ran twice, the old link waking up as it is closed, the microphone as the new one can't be opened."""
import ctypes
import json
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


STUB = {
    "sdkconfig.h": "#define CONFIG_PUFFS_LIVE_VOICE 1\n",
    "esp_timer.h": """#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef void *esp_timer_handle_t;
typedef struct { void (*callback)(void *); const char *name; bool skip_unhandled_events; } esp_timer_create_args_t;
#define ESP_OK 0
extern int64_t T;
extern void (*CB)(void *);
static inline int64_t esp_timer_get_time(void) { return T * 1000; }
static inline int esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *h) { CB = a->callback; *h = (void *)1; return 0; }
static inline int esp_timer_start_periodic(esp_timer_handle_t h, int u) { (void)h; (void)u; return 0; }
static inline int esp_timer_stop(esp_timer_handle_t h) { (void)h; return 0; }
""",
    "freertos/FreeRTOS.h": "#define pdMS_TO_TICKS(x) (x)\n",
    "freertos/task.h": "static inline void vTaskDelay(int x) { (void)x; }\n",
    "live.h": """#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef enum { LIVE_OFF, LIVE_CONNECTING, LIVE_LISTENING, LIVE_LOOKING, LIVE_ENDED } live_state_t;
live_state_t live_state(void);
int64_t live_rx_age_ms(void);
void live_mic_voice(int *, int *, unsigned *);
bool live_speaking(void);
""",
    "live_rtc.h": """#pragma once
#include <stdint.h>
typedef struct { int kept, sent, lost, waiting; } live_rtc_kept_t;
void live_rtc_kept(live_rtc_kept_t *);
int64_t live_rtc_rx_ms(void);
""",
    "motion.h": "#include <stdbool.h>\n#include <stdint.h>\nbool motion_carried(int64_t *);\n",
    "sync.h": """#include <stdbool.h>
#include <stdint.h>
bool sync_connected(void);
int sync_rssi(void);
char sync_ap(void);
bool sync_moving(void);
void sync_talk_on(bool);
void sync_talk_tick(int, int64_t, bool, bool, bool, bool);
""",
    "use_log.h": "void use_log_keep(const char *, ...);\n",
}
MAIN = r"""
#include <stdio.h>
#include <stdlib.h>
#include "live.h"
#include "live_rtc.h"
#include "sync.h"
#include "talk_link.h"
int64_t T = 100000;
void (*CB)(void *);
static int64_t RX;
static bool W = true;
live_state_t live_state(void) { return LIVE_LISTENING; }
int64_t live_rx_age_ms(void) { return T - RX; }
int64_t live_rtc_rx_ms(void) { return RX; }
void live_mic_voice(int *a, int *b, unsigned *c) { *a = *b = 0; *c = 0; }
bool live_speaking(void) { return false; }
void live_rtc_kept(live_rtc_kept_t *k) { *k = (live_rtc_kept_t){ 0 }; }
bool motion_carried(int64_t *e) { *e = 0; return true; }
bool sync_connected(void) { return W; }
int sync_rssi(void) { return W ? -60 : 0; }
char sync_ap(void) { return 'A'; }
bool sync_moving(void) { return false; }
void sync_talk_on(bool b) { (void)b; }
void sync_talk_tick(int r, int64_t s, bool a, bool b, bool c, bool d) { (void)r; (void)s; (void)a; (void)b; (void)c; (void)d; }
void use_log_keep(const char *f, ...) { (void)f; }
int main(int n, char **v)   // Wi-Fi away from 1 to 5 s; the new link is up v[1] ms after it was begun
{
    (void)n;
    const int up = atoi(v[1]);
    const int64_t t0 = T;
    int64_t again = 0, free_at = -1;
    bool is_up = false;
    talk_link_begin(false);
    for (; T - t0 < 30000; T += 20) {
        const int64_t t = T - t0;
        W = !(t >= 1000 && t < 5000);
        if (t < 1000) RX = T;
        if (!again && talk_link_again(false) == RELINK_NOW) { again = T; talk_link_again_begin(); RX = 0; }
        if (again && !is_up && T - again >= up) { is_up = true; talk_link_again_up(); }
        if (is_up) RX = T;
        if (t % 200 == 0) CB(0);
        if (is_up && free_at < 0 && !talk_link_keep()) free_at = T - again - up;
    }
    printf("%d %d %d\n", (int)again > 0, (int)free_at, talk_link_keep());
    return 0;
}
"""


class TalkLink(unittest.TestCase):
    """talk_link.c itself"""
    def test_your_voice_goes_out_once_the_new_link_is_up(self):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "freertos").mkdir()
        for n, t in STUB.items():
            (d / n).write_text(t)
        for n in ("talk_link.c", "talk_link.h", "talk_hold_logic.c", "talk_hold_logic.h", "wifi_roam_logic.h"):
            (d / n).write_text(read(n))
        (d / "t.c").write_text(MAIN)
        subprocess.run(["cc", "-I", str(d), "-o", str(d / "t"), str(d / "t.c"), str(d / "talk_link.c"), str(d / "talk_hold_logic.c")], check=True)
        for up in (1000, 3000, 5000, 9000):      # the last two: after the hold's 10 s ran out
            again, free_at, keep = map(int, subprocess.run([str(d / "t"), str(up)], capture_output=True, text=True, check=True).stdout.split())
            self.assertEqual((again, keep), (1, 0), up)
            self.assertTrue(0 <= free_at <= 400, (up, free_at))


class Note(unittest.TestCase):
    def test_what_ran_is_not_asked_for_again(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "h.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-I", str(FW), "-o", str(so), str(FW / "talk_hold_logic.c")], check=True)
        L = ctypes.CDLL(str(so))
        L.talk_relink_note.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_bool]
        L.talk_relink_note.restype = ctypes.c_bool
        most = int(read("talk_hold_logic.h").split("#define RELINK_NOTE_MAX ")[1].split()[0])
        out = ctypes.create_string_buffer(most)
        for said, did in ((b"a timer for ten minutes", True), (b"x" * 300, True), (b"a timer", False), (b"", True)):
            self.assertTrue(L.talk_relink_note(out, most, said, did))
            self.assertEqual("never do it again" in json.loads(out.value)["content"], did and bool(said))

    def test_every_way_to_a_tool_is_marked(self):
        r = read("live.c")
        for head in ("static void on_frame(", "static void on_tool(", "static void deleg_tick("):
            self.assertIn("atomic_store(&s_turn_tool, true);", body(r, head))
        self.assertIn("atomic_store(&s_turn_tool, false);", body(r, "static void words("))


HANG = r"""
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define OPENAI_SESSIONS "x"
#define HANG_UP_QUICK_MS 3000
#define ESP_OK 0
#define ESP_LOGI(...) (void)0
#undef strlcpy
#define strlcpy(d, s, n) snprintf(d, n, "%s", s)
typedef int *esp_http_client_handle_t;
static char s_sid[201], s_old_sid[201];
static int st, asked;
static int *openai_client(const char *u, const char *k, int t) { (void)u; (void)k; (void)t; asked++; return &st; }
static int esp_http_client_open(int *c, int n) { (void)n; return *c ? 0 : -1; }
static int esp_http_client_fetch_headers(int *c) { (void)c; return 0; }
static int esp_http_client_get_status_code(int *c) { return *c; }
static void esp_http_client_cleanup(int *c) { (void)c; }
static void use_log_keep(const char *f, ...) { (void)f; }
"""
HANG_MAIN = r"""
static void kept_hang_up(const char *sid) { hang_up_in(sid, "k", HANG_UP_QUICK_MS); }
"""


class OldSession(unittest.TestCase):
    def test_a_hang_up_lost_is_tried_again(self):
        r = read("live.c")
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(HANG + body(r, "static void hang_up_in(") + HANG_MAIN + body(r, "static void old_hang_up(void)") + r"""
int main(void)
{
    hang_up_in("one", "k", HANG_UP_QUICK_MS);           // Wi-Fi gone again
    printf("%s ", s_old_sid);
    old_hang_up();                                      // and again
    printf("%s ", s_old_sid);
    st = 200;
    old_hang_up();
    old_hang_up();
    printf("[%s] %d\n", s_old_sid, asked);
    return 0;
}
""")
        subprocess.run(["cc", "-o", str(d / "t"), str(d / "t.c")], check=True)
        self.assertEqual(subprocess.run([str(d / "t")], capture_output=True, text=True).stdout, "one one [] 3\n")

    def test_when(self):
        r = read("live.c")
        on = body(r, "static bool carry_on(")
        self.assertLess(on.index("atomic_store(&s_mic_run, true);"), on.index("old_hang_up();"))
        run = body(r, "static void run_call(char *sdp)\n")
        self.assertLess(run.index("s_old_sid[0] = 0;"), run.index("run_link(sdp, began)"))
        self.assertLess(run.index("unlinked_hang_up();"), run.index("if (s_old_sid[0] && sync_connected()) { let_go(); old_hang_up(); }"))


class Edges(unittest.TestCase):
    def test_the_old_link_says_nothing_more(self):
        r = read("live_rtc.c")
        for head, act in (("static int on_data(", "s_ev.event(j"), ("static int on_audio(", "s_ev.sound(")):
            b = body(r, head)
            self.assertLess(b.index("s_mic_stays"), b.index(act))

    def test_microphone_out_before_its_ring_goes(self):
        r = read("live_rtc.c")
        m = body(r, "void live_rtc_mic(")
        self.assertLess(m.index("if (!atomic_load(&s_mic_on)) return;"), m.index("live_ring_put("))
        op = body(r, "bool live_rtc_open(")
        self.assertLess(op.index("if (stayed) mic_off();"), op.index("live_rtc_close();"))
        e = body(r, "void live_rtc_mic_end(void)")
        self.assertLess(e.index("mic_off();"), e.index("mic_gone();"))

    def test_held_when_the_macs_line_goes_too_and_over_when_the_hold_is(self):
        r = read("live.c")
        self.assertIn("talking ? link_gone() : atomic_load(&s_down))) { carry = true; break; }", r)
        self.assertIn("atomic_load(&s_down) && (talk_link_over() || talk_link_again(true) == RELINK_NO)", r)
        self.assertIn("if (atomic_load(&s_stop) || talk_link_again(", body(r, "static bool relink_due(void)"))


if __name__ == "__main__":
    unittest.main()
