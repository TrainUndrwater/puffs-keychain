"""The calendar card's map before the card (31 Dec): the real place_card.c on real LVGL, its task run by hand. A made-up event and picture."""
import json
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H
import now_host as N

FW = H.FW
FREERTOS = N.STUBS["freertos/FreeRTOS.h"] + """typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define portMAX_DELAY 0xffffffffu
void vTaskDelay(unsigned t);
"""
STUBS = dict(N.STUBS, **{
    "freertos/FreeRTOS.h": FREERTOS,
    "freertos/idf_additions.h": "#pragma once\nint xTaskCreatePinnedToCoreWithCaps(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int c, int m);\nvoid vTaskDeleteWithCaps(void *t);\n",
    "sdkconfig.h": "#pragma once\n#define CONFIG_PUFFS_LIVE_VOICE 1\n",
    "esp_heap_caps.h": "#pragma once\n#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_INTERNAL 2\nvoid *heap_caps_malloc(size_t n, int c);\nvoid *heap_caps_calloc(size_t a, size_t n, int c);\n"
                       "void *heap_caps_realloc(void *p, size_t n, int c);\nvoid *heap_caps_aligned_alloc(size_t a, size_t n, int c);\nvoid heap_caps_free(void *p);\nsize_t heap_caps_get_free_size(int c);\nsize_t heap_caps_get_largest_free_block(int c);\n",
})
MAIN = r"""
#include "place_card.c"
#include <assert.h>
static int64_t T = 100000; static size_t HELD, FREE = 1200 << 10, BIG = 880 << 10; static bool SPLIT;
static bool NOW, CHAT, MOVES; static int READS, ROWS, MOVED_ROWS, LOGS, STOP_AT = -1; static char LOG[400]; static void (*TASK)(void *);
int64_t esp_timer_get_time(void) { return T * 1000; }
void *heap_caps_malloc(size_t n, int c) { size_t *p = malloc(n + 16); *p = n; HELD += n; return p + 2; }
void *heap_caps_calloc(size_t a, size_t n, int c) { return memset(heap_caps_malloc(a * n, c), 0, a * n); }
void *heap_caps_realloc(void *p, size_t n, int c) { return p; }
void *heap_caps_aligned_alloc(size_t a, size_t n, int c) { return heap_caps_malloc(n, c); }
void heap_caps_free(void *p) { if (p) { size_t *q = (size_t *)p - 2; HELD -= *q; free(q); } }
size_t heap_caps_get_free_size(int c) { return FREE - HELD; }
size_t heap_caps_get_largest_free_block(int c) { return SPLIT ? BIG - HELD : BIG; }
bool bsp_display_lock(int ms) { return true; } void bsp_display_unlock(void) {}
void vTaskDelay(unsigned t) { T += t; if (MOVES && T > 100300) MOVES = false; }
int xTaskCreatePinnedToCoreWithCaps(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int c, int m) { TASK = f; return 1; }
void vTaskDeleteWithCaps(void *t) {}
void use_log(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(LOG, sizeof LOG, f, a); va_end(a); }
bool nav_chat_open(void) { return CHAT; } bool watch_now_up(void) { return NOW; } bool nav_sheets_moving(void) { return MOVES; } bool now_scroll_moving(void) { return false; }
bool nav_still(void) { return !MOVES; } bool nav_chat_moving(void) { return false; } bool nav_sheet_busy(void) { return false; }
bool mapbox_has(const char *id) { return id[1] != 'f'; } bool mapbox_coming(const char *id) { return false; }
uint8_t *mapbox_png(const char *id, size_t *n) { READS++; assert(!MOVES); return heap_caps_malloc(*n = 44 << 10, 1); }
bool png_rows(const uint8_t *png, size_t n, int w, int h, png_row_cb row, void *ctx)
{
    static uint16_t line[464]; for (int i = 0; i < w; i++) line[i] = 0x1234;
    for (int y = 0; y < h; y++) { if (y == STOP_AT) { NOW = CHAT = false; } if (y == 200 && T == 100000) MOVES = true; row(ctx, y, line); ROWS++; MOVED_ROWS += MOVES; }
    return true;
}
static void go(void) { void (*f)(void *) = TASK; TASK = NULL; if (f) f(NULL); }
static uint8_t buf[466 * 100 * 2];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
#define SAY(n) printf(n " reads %d held %d task %d log %s\n", READS, (int)(HELD / 1024), TASK != NULL, LOG); READS = 0; *LOG = 0
int main(int c, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_obj_t *scr = lv_screen_active();
    NOW = true; place_map_ready("mf000000000"); place_map_ready("p0123456789"); place_map_ready(""); SAY("none");
    place_map_ready("m0123456789"); SAY("asked"); go(); printf("rows %d while moving %d, waited %d\n", ROWS, MOVED_ROWS, (int)(T - 100000)); SAY("ahead");
    place_map_ready("m0123456789"); SAY("again");
    CHAT = true; lv_obj_t *o = event_card_create(scr, v[1]); card_t *k = find_card(o);
    printf("with the card: %d %d opa %d\n", lv_image_get_src(k->top) == &s_dsc_top, lv_image_get_src(k->body) == &s_dsc_body, lv_obj_get_style_image_opa(k->body, 0));
    lv_obj_delete(o); printf("an older card goes, Now up: %d\n", (int)(HELD / 1024)); o = event_card_create(scr, v[1]); k = find_card(o);
    NOW = false; lv_obj_delete(o); *LOG = 0; SAY("card gone");
    CHAT = false; NOW = true; place_map_ready("m0123456789"); STOP_AT = 300; go(); STOP_AT = -1; SAY("closed meanwhile");
    NOW = true; SPLIT = true; place_map_ready("m0123456789"); go(); SAY("splits the slide's piece"); SPLIT = false;
    FREE = 1000 << 10; place_map_ready("m0123456789"); go(); SAY("short"); FREE = 1200 << 10;
    place_map_ready("m0123456789"); go(); place_cards_release(); SAY("let go");
    return 0;
}
"""


class Ahead(unittest.TestCase):
    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_there_with_the_card(self):
        a, inc = H.lib()
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            for n, s in STUBS.items():
                (t / n).parent.mkdir(parents=True, exist_ok=True)
                (t / n).write_text(s)
            (t / "t.c").write_text("#include <string.h>\n#include <stdarg.h>\n" + MAIN)
            c = (FW / "place_card.c").read_text()
            fonts = [str(FW / f"{f}.c") for f in re.findall(r"LV_FONT_DECLARE\((\w+)\)", c)]
            cmd = ["cc", f"-I{t}", *inc, f"-I{FW}", "-Wno-everything", str(t / "t.c"), *[str(FW / f) for f in ("event_logic.c", "place_logic.c", "maps_logic.c")], *fonts]
            r = subprocess.run([*cmd, str(a), "-lm", "-o", str(t / "t")], capture_output=True, text=True)
            miss = sorted(set(re.findall(r'"_(\w+)", referenced from', r.stderr)) | set(re.findall(r"undefined reference to `(\w+)'", r.stderr)))
            if r.returncode and miss:
                (t / "rest.c").write_text("".join(f"long {m}(void) {{ return 0; }}\n" for m in miss))
                r = subprocess.run([*cmd, str(t / "rest.c"), str(a), "-lm", "-o", str(t / "t")], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            card = {"event": 1, "when": "Today, 1:30 to 4:30 PM", "title": "A made-up game", "where": "Made-Up Pool", "map": "m0123456789", "addr": "x"}
            r = subprocess.run([str(t / "t"), json.dumps(card, separators=(",", ":"))], capture_output=True, text=True, timeout=60)
        out = r.stdout
        self.assertEqual(r.returncode, 0, out + r.stderr)
        self.assertIn("none reads 0 held 0 task 0", out)                      # not on the SD card, or the Mac's: nothing asked for
        self.assertIn("asked reads 0 held 0 task 1", out)                     # nothing read on LVGL's task
        self.assertRegex(out, r"rows 464 while moving 5\d, waited 3\d\d\n")   # a sheet moved midway: it waited
        self.assertRegex(out, r"ahead reads 1 held 117 task 0 log place card: .*, ahead\n")
        self.assertIn("again reads 0 held 117 task 0", out)                   # once
        self.assertIn("with the card: 1 1 opa 255", out)                      # in the slide's picture, whole
        self.assertIn("an older card goes, Now up: 117", out)
        self.assertIn("card gone reads 0 held 0", out)
        self.assertIn("closed meanwhile reads 1 held 0", out)                 # nothing stays while both are closed
        self.assertRegex(out, r"splits the slide's piece reads 0 held 0 .*not ahead")
        self.assertRegex(out, r"short reads 0 held 0 .*not ahead")
        self.assertIn("let go reads 1 held 0", out)

    def test_now_asks_and_lets_go(self):
        n = (FW / "now.c").read_text()
        opened, closed, tap = (H.func(n, f"{s}(") for s in ("void now_opened", "void now_closed", "static void tap_cb"))
        self.assertLess(opened.index("event_map();"), opened.index("if (s_seed) return;"))   # the made-up event too
        self.assertLess(closed.index("if (!nav_chat_open()) place_cards_release();"), closed.index("KEEP_ROOM"))
        self.assertIn("== T_EVENT) event_map();", tap[:tap.index("LV_EVENT_PRESSING")])


if __name__ == "__main__":
    unittest.main()
