// touch_sig.c: the touch chip in its signal mode, and always back: 0xD109, its reset pin, then what its driver sends at boot.
// LVGL's own reads of the glass stop meanwhile (tsig_on), so nobody asks it two things at once. Nothing is kept or held after
#include "touch_sig.h"
#include "push_motion.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "board.h"
#include "buttons.h"
#include "motion.h"
#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "psram_top.h"
#include "storage.h"
#include "ui_fps.h"
#include "use_log.h"

#define KEEP_MS   1500                    // of each press; a second more of the ones that change (all six: under 30 s)
#define READS     800                     // kept at most, all presses ...
#define MAPS      (102 * 1024)             // ... and what their maps may take, one more being read (this chip: 8 x 8, 128 bytes each)
#define QUIET_N   8                       // reads with no finger before each press
#define QUIET_MOST 40                     // ...a finger still there reads far more: not begun till it's gone
#define READY_MS  1000                    // "Get ready", in the chip's normal mode
#define UP_READS  3                       // this many without a finger: it left
#define TRIES     8                       // presses that ended too soon, a run
typedef struct { uint32_t ms; uint8_t press; tsig_mark_t k; } head_t;
static volatile bool s_on, s_stop;
static volatile bool s_busy;              // a task of ours lives
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static tsig_now_t s_now;
static i2c_master_dev_handle_t s_dev;
static int64_t s_t0;                      // when it left its normal mode
static tsig_try_t s_try;
static tm_ask_t s_asks;                   // Teach's: where they are, till Puffs restarts
static long s_taught_bytes;               // ... and its file so far
static bool s_hush;                       // Force goes in and out every few seconds: only what goes wrong is told

bool tsig_on(void) { return s_on; }
void tsig_stop(void) { s_stop = true; }
tsig_now_t tsig_now(void)
{
    portENTER_CRITICAL(&s_mux);
    tsig_now_t n = s_now;
    portEXIT_CRITICAL(&s_mux);
    return n;
}
static void say(int state, int press, int ms, const tsig_mark_t *m)
{
    portENTER_CRITICAL(&s_mux);
    s_now.state = state;
    s_now.press = press;
    s_now.ms = ms;
    if (m) { s_now.mark = *m; s_now.n++; }
    portEXIT_CRITICAL(&s_mux);
}

static bool put_to(i2c_master_dev_handle_t d, const uint8_t *b, size_t n)
{
    if (!tsig_may_send(b, n)) { use_log("touch signal: a command that isn't allowed, not sent"); return false; }
    return i2c_master_transmit(d, b, n, 50) == ESP_OK;
}
static bool put(const uint8_t *b, size_t n) { return put_to(s_dev, b, n); }
static bool put16(uint16_t v) { return put((uint8_t[]){ v >> 8, v & 0xFF }, 2); }
static bool get(uint16_t reg, uint8_t *out, size_t n) { return put16(reg) && i2c_master_receive(s_dev, out, n, 100) == ESP_OK; }
static bool done_reading(void) { return put((uint8_t[]){ 0x00, 0x05, 0x00 }, 3); }
static bool hello(void)
{
    uint8_t b[4] = { 0 };
    for (int i = 0; i < 3; i++) {
        bool ok = put16(TSIG_M_HELLO);
        vTaskDelay(pdMS_TO_TICKS(2));
        ok = put16(TSIG_M_HELLO) && ok;
        vTaskDelay(pdMS_TO_TICKS(2));
        if (ok && get(TSIG_R_STATE, b, 4) && b[1] == 0x1E) return true;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    use_log("touch signal: no answer to the greeting (%02x %02x)", b[0], b[1]);
    return false;
}
static bool mode(uint16_t m)
{
    uint8_t b[2] = { 0 };
    if (!hello() || !put16(m)) return false;
    vTaskDelay(pdMS_TO_TICKS(2));
    bool ok = get(TSIG_R_STATE, b, 2) && b[1] == (m & 0xFF);
    if (!ok || !s_hush) use_log("touch signal: mode %04X, it says %02x %02x%s", m, b[0], b[1], ok ? "" : ", not taken");
    vTaskDelay(pdMS_TO_TICKS(10));
    return ok;
}
static bool begin(void)
{
    i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = I2C_ADDR_CST9217, .scl_speed_hz = 400000 };
    if (i2c_master_bus_add_device(board_i2c(), &dc, &s_dev) != ESP_OK) { s_dev = NULL; return false; }
    bsp_display_lock(-1);                 // no read of the glass is half way
    s_on = true;
    bsp_display_unlock();
    s_t0 = esp_timer_get_time();
    return true;
}
// In its normal mode, by the glass's own reader (ui_fps.c; the display's lock is held, so the mode can't change under it)
int tsig_ask_glass(void)
{
    static i2c_master_dev_handle_t d;
    i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = I2C_ADDR_CST9217, .scl_speed_hz = 400000 };
    uint8_t b[10] = { 0 };
    if (s_on || (!d && i2c_master_bus_add_device(board_i2c(), &dc, &d) != ESP_OK)) return TG_UNKNOWN;
    if (!put_to(d, (uint8_t[]){ TSIG_R_TOUCH >> 8, TSIG_R_TOUCH & 0xFF }, 2)) return TG_UNKNOWN;
    vTaskDelay(pdMS_TO_TICKS(2));          // as the driver does
    return i2c_master_receive(d, b, sizeof(b), 20) == ESP_OK ? tsig_touch(b) : TG_UNKNOWN;
}
static bool over(void) { return s_stop || esp_timer_get_time() - s_t0 > TSIG_MS * 1000LL; }
static void end(void)                     // every way out comes through here
{
    uint8_t b[TSIG_INFO] = { 0 };
    int64_t in = esp_timer_get_time() - s_t0;
    mode(TSIG_M_NORMAL);
    gpio_set_level(BSP_LCD_TOUCH_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(BSP_LCD_TOUCH_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(100));
    bool ok = put16(TSIG_M_INFO);         // the driver's own boot words (esp_lcd_touch_cst9217.c read_config)
    vTaskDelay(pdMS_TO_TICKS(10));
    tsig_info_t i;
    ok = ok && get(TSIG_R_INFO, b, sizeof(b)) && tsig_info(b, &i);
    i2c_master_bus_rm_device(s_dev);
    s_dev = NULL;
    s_on = false;
    if (!ok || !s_hush) use_log("touch signal: back to normal after %d ms, the chip %s", (int)(in / 1000), ok ? "answers" : "didn't answer");
}
// What the chip says it is. Now and then the answer is garbage (29 Dec 3:56 PM: 256 x 171 lines, which then sized the maps
// written to the card: 36 s past the end of them, and a panic): asked three times, and only one that makes sense is passed on
static bool info(tsig_info_t *out, FILE *f)
{
    uint8_t b[TSIG_INFO] = { 0 };
    tsig_info_t got = { 0 }, *i = &got;
    bool ok = false, known = false;
    for (int k = 0; k < 3 && !known; k++) {
        if (k) vTaskDelay(pdMS_TO_TICKS(50));
        ok = hello() && put16(TSIG_M_INFO);
        vTaskDelay(pdMS_TO_TICKS(10));
        ok = ok && get(TSIG_R_INFO, b, sizeof(b));
        known = ok && tsig_info(b, i);
        if (ok && !known) use_log("touch signal: garbage for an answer (%d)", k + 1);
    }
    if (known) *out = got;
    if (ok) use_log("touch signal: chip %04X, check %08lX, lines %u x %u, keys %u, %u x %u, firmware %08lX%s", i->type, (unsigned long)i->check,
                    i->tx, i->rx, i->keys, i->res_x, i->res_y, (unsigned long)i->fw, known ? "" : ": not as expected");
    if (f) { fprintf(f, "info"); for (int k = 0; k < TSIG_INFO; k++) fprintf(f, " %02x", b[k]); fprintf(f, "\n"); }
    return known;
}
// One whole map (29 Dec, no finger: a third of the maps read right after "read done" were half the next scan, raw levels of
// 700-840 among zeros). The chip scans again only after "read done", so a map is finished once it reads the same twice.
static bool whole(uint8_t *m, uint8_t *twin, int bytes)
{
    done_reading();
    vTaskDelay(pdMS_TO_TICKS(8));
    if (!get(TSIG_R_MAP, m, bytes)) return false;
    for (int k = 0; k < 6; k++) {
        vTaskDelay(1);
        if (!get(TSIG_R_MAP, twin, bytes)) return false;
        if (!memcmp(m, twin, bytes)) return true;
        memcpy(m, twin, bytes);
    }
    return false;
}
static void hex(FILE *f, const char *name, int ms, const uint8_t *b, int n)
{
    fprintf(f, "%s %d ", name, ms);
    for (int k = 0; k < n; k++) fprintf(f, "%02x", b[k]);
    fprintf(f, "\n");
}
static FILE *file(void)                   // the time before is kept as sig.old
{
    remove(STORAGE_ROOT "/puffs/sig.old");
    rename(STORAGE_ROOT "/puffs/sig.log", STORAGE_ROOT "/puffs/sig.old");
    return fopen(STORAGE_ROOT "/puffs/sig.log", "w");
}

// ------------------------------------------------------------------ no finger: what's there at all
static void look_mode(uint16_t m, const tsig_info_t *i, uint8_t *b, FILE *f)
{
    const int n = i->tx * i->rx, bytes = 2 * n;
    if (over() || !mode(m)) { fprintf(f, "mode %04X not taken\n", m); return; }
    fprintf(f, "mode %04X\n", m);
    int differ[3] = { -1, -1, -1 }, ms[4] = { 0 };
    uint8_t *was = b + bytes;
    for (int k = 0; k < 4 && !over(); k++) {   // two without "read done", then two after it
        int64_t t = esp_timer_get_time();
        bool ok = get(TSIG_R_MAP, b, bytes);
        ms[k] = (int)((esp_timer_get_time() - t) / 100);
        if (k && ok) { differ[k - 1] = 0; for (int q = 0; q < n; q++) differ[k - 1] += memcmp(b + 2 * q, was + 2 * q, 2) != 0; }
        memcpy(was, b, bytes);
        hex(f, ok ? "map" : "failed", (int)((t - s_t0) / 1000), b, bytes);
        if (k >= 1) done_reading();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    bool big = tsig_big_first(b, n);
    int lo = 32767, hi = -32768;
    for (int q = 0; q < n; q++) { int v = tsig_val(b + 2 * q, big); lo = v < lo ? v : lo; hi = v > hi ? v : hi; }
    use_log("touch signal: mode %04X, map %d bytes in %d.%d ms, %s byte first, %d to %d; changed between reads %d, %d, %d of %d", m, bytes,
            ms[3] / 10, ms[3] % 10, big ? "high" : "low", lo, hi, differ[0], differ[1], differ[2], n);
    int64_t t = esp_timer_get_time();     // as fast as it goes
    int reads = 0, changed = 0;
    for (; reads < 30 && !over(); reads++) {
        if (!whole(b, b + 2 * bytes, bytes)) break;
        changed += memcmp(b, was, bytes) != 0;
        memcpy(was, b, bytes);
        hex(f, "fast", (int)((esp_timer_get_time() - s_t0) / 1000), b, bytes);
    }
    int took = (int)((esp_timer_get_time() - t) / 1000);
    if (get(TSIG_R_RX, b, 2 * i->rx)) hex(f, "rx", 0, b, 2 * i->rx);
    if (get(TSIG_R_TX, b, 2 * i->tx)) hex(f, "tx", 0, b, 2 * i->tx);
    if (get(TSIG_R_TOUCH, b, 32)) hex(f, "touch", 0, b, 32);
    done_reading();
    use_log("touch signal: mode %04X, %d reads in %d ms, %d of them new", m, reads, took, changed);
}
static void look_task(void *arg)
{
    uint8_t *b = arg;
    FILE *f = file();
    if (f && begin()) {
        tsig_info_t i;
        if (info(&i, f)) { look_mode(TSIG_M_DIFF, &i, b, f); look_mode(TSIG_M_RAW, &i, b, f); }
        end();
    } else use_log("touch signal: no card, or no way to the chip");
    if (f) fclose(f);
    heap_caps_free(b);
    s_busy = false;
    vTaskDeleteWithCaps(NULL);
}

// ------------------------------------------------------------------ the presses
static int middle_cmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static int middle(int *v, int n) { qsort(v, n, sizeof(int), middle_cmp); return v[n / 2]; }
static bool s_edge;                       // this run is near an edge: the total must not depend on where between two lines it lands
static void test_task(void *arg)
{
    static const char *const NAME[] = { "light", "normal", "hard", "harder", "harder2", "roll" };
    const int presses = s_edge ? TSIG_HARDER : TSIG_KINDS;
    uint8_t *px = arg, *maps = px + READS * sizeof(head_t), *twin = maps + MAPS;
    head_t *head = arg;
    int kept = 0, most = 0, bytes = 0, fails = 0, again = 0;
    bool big = false;
    tsig_info_t i = { 0 };
    int *mid = heap_caps_malloc(READS * sizeof(int), MALLOC_CAP_SPIRAM);
    FILE *f = mid ? file() : NULL;
    bool ok = f != NULL;
    for (int p = 0; ok && p < presses && !s_stop; p++) {   // each press its own stay in that mode: never near 10 s
        say(TSIG_STARTING, p, 0, NULL);
        for (int k = 0; k < READY_MS / 50 && !s_stop; k++) vTaskDelay(pdMS_TO_TICKS(50));
        if (s_stop) break;
        const int kept0 = kept;
        bool held = false;                  // it stayed as long as it was asked to
        int up = 0;
        if (!begin()) { ok = false; break; }
        ok = info(&i, p ? NULL : f) && mode(TSIG_M_DIFF);
        if (ok && bytes && bytes != 2 * i.tx * i.rx) ok = false;   // (what's kept has one size)
        if (ok) bytes = 2 * i.tx * i.rx;
        if (ok && !most) most = MAPS / bytes - 1 < READS ? MAPS / bytes - 1 : READS;
        const bool grows = p == TSIG_HARDER || p == TSIG_HARDER2;
        const int keep_ms = p >= TSIG_HARDER ? KEEP_MS + 1000 : KEEP_MS, all_ms = presses * KEEP_MS + (presses > TSIG_HARDER ? (presses - TSIG_HARDER) * 1000 : 0);
        int floor = 0, n_mid = 0, n_first = 0, until = kept + most * keep_ms / all_ms, down = 0;
        int64_t t_down = 0;
        for (int q = 0; ok && !over(); ) {
            uint8_t *m = maps + (size_t)kept * bytes;   // (a read that isn't kept is overwritten)
            if (kept >= most) break;
            if (!whole(m, twin, bytes)) { if (++fails > 20) ok = false; vTaskDelay(pdMS_TO_TICKS(5)); continue; }
            int64_t t = esp_timer_get_time();
            if (q < QUIET_N) {              // no finger yet: how high it goes by itself
                if (!q && !p) big = tsig_big_first(m, bytes / 2);
                int top = tsig_mark(m, bytes / 2, big, 0).peak;
                if (top > QUIET_MOST) { q = 0; floor = 0; say(TSIG_LIFT, p, 0, NULL); continue; }   // the last press isn't over
                floor = top > floor ? top : floor;
                hex(f, "quiet", p, m, bytes);
                if (++q == QUIET_N) { say(TSIG_WAIT, p, 0, NULL); use_log("touch signal: press %d, %d at most with no finger", p, floor); floor += floor / 2 + 8; }
                continue;
            }
            tsig_mark_t k = tsig_mark(m, bytes / 2, big, floor);
            if (!t_down) {
                if (k.peak <= 2 * floor || ++down < 2) { if (k.peak <= 2 * floor) down = 0; say(TSIG_WAIT, p, 0, &k); continue; }
                t_down = t;
            }
            int ms = (int)((t - t_down) / 1000);
            if (ms > keep_ms) { held = true; break; }
            up = k.peak <= floor ? up + 1 : 0;
            if (up >= UP_READS) break;      // it left too soon: asked for again, nothing of it kept
            say(TSIG_ON, p, ms, &k);
            if (kept < until) {
                head[kept++] = (head_t){ (uint32_t)ms, (uint8_t)p, k };
                if (ms >= TSIG_LAND_MS && k.total) {
                    mid[n_mid++] = k.total;
                    if (ms < TSIG_HARDER_MS) n_first = n_mid;   // of the one that gets harder: before it's asked to
                }
            }
        }
        say(held ? TSIG_LIFT : TSIG_AGAIN, p, 0, NULL);
        end();
        if (ok && !held && !s_stop && ++again <= TRIES) {
            use_log("touch signal: %s, %s: asked for again", NAME[p], t_down ? "the finger left too soon" : "no press");
            kept = kept0;
            vTaskDelay(pdMS_TO_TICKS(800));
            p--;
            continue;
        }
        if (!held || !n_mid) { ok = false; break; }
        int first = 0;
        if (grows) {
            if (!n_first || n_first == n_mid) { ok = false; break; }
            first = middle(mid, n_first);
            use_log("touch signal: harder without lifting, %d before it was asked, then %d", first, middle(mid + n_first, n_mid - n_first));
            memmove(mid, mid + n_first, (n_mid - n_first) * sizeof(int));
            n_mid -= n_first;
        }
        int total = middle(mid, n_mid);
        portENTER_CRITICAL(&s_mux);
        s_now.each[p] = total;
        portEXIT_CRITICAL(&s_mux);
        use_log("touch signal: %s%s, total in the middle %d (%d to %d), %d reads", NAME[p], s_edge ? " near the edge" : "", total, mid[0], mid[n_mid - 1], n_mid);
        vTaskDelay(pdMS_TO_TICKS(600));     // the finger lifts
    }
    for (int k = 0; f && k < kept; k++) {   // name, total, highest, over a quarter of it, which one, ms, the map
        const head_t *h = &head[k];
        fprintf(f, "%s%s %d %d %d %d ", s_edge ? "edge-" : "", NAME[h->press], h->k.total, h->k.peak, h->k.count, h->k.at);
        hex(f, "at", (int)h->ms, maps + (size_t)k * bytes, bytes);
    }
    if (f) { fclose(f); use_log("touch signal: %d reads saved", kept); }
    heap_caps_free(mid);
    heap_caps_free(arg);
    say(ok && !s_stop ? TSIG_DONE : TSIG_FAILED, 0, 0, NULL);
    s_busy = false;
    vTaskDeleteWithCaps(NULL);
}
// ------------------------------------------------------------------ Try it: a push or a roll pops
#define TRY_RENEW_MS 5000                 // back to normal and in again with no finger there: a press then has 5 s at least
static void try_say(int state, int climb)
{
    portENTER_CRITICAL(&s_mux);
    s_try.state = state;
    s_try.climb = climb;
    portEXIT_CRITICAL(&s_mux);
}
// ---- what's kept over a restart, on the card (these tasks' stacks are PSRAM: nothing of theirs writes flash)
// force.set: the rule's numbers, how many presses were ever marked, Teach's press number
#define SET_PATH STORAGE_ROOT "/puffs/force.set"
static int s_marked;
static bool s_set_read;
static void set_read(void)
{
    if (s_set_read) return;
    s_set_read = true;
    tm_new(&s_asks);
    FILE *f = fopen(SET_PATH, "r");
    if (!f) return;
    tr_rule_t r = { 0 };
    int v = 0, n = 0, at = 0;              // (the first kind had no third number; before the third, Teach asked for other things)
    const bool got = fscanf(f, "force%d %d %d", &v, &r.climb, &r.shift) == 3 && (v == 2 || v == 3 ? fscanf(f, "%d", &r.now) == 1 : v == 1) && fscanf(f, "%d %d", &n, &at) == 2;
    if (got && n >= 0 && n < 1000000 && at >= 0 && at < 64 && tr_rule_set(r)) {
        s_marked = n;
        s_asks.n = v == 3 && at < TM_ASKS ? (uint8_t)at : 0;
    } else use_log("force: what was kept can't be read, it begins anew");
    fclose(f);
    f = s_asks.n ? fopen(STORAGE_ROOT "/puffs/teach.log", "r") : NULL;   // the round's file goes on
    if (f) { fseek(f, 0, SEEK_END); s_taught_bytes = ftell(f); fclose(f); }
}
static void set_write(void)
{
    FILE *f = fopen(SET_PATH, "w");
    if (!f) { use_log("force: what's to keep couldn't be written"); return; }
    fprintf(f, "force3 %d %d %d %d %d\n", tr_rule().climb, tr_rule().shift, tr_rule().now, s_marked, tm_now(&s_asks) ? s_asks.n : 0);
    fclose(f);
}
void tsig_rule_take(const char *w)        // from the Mac, "80 60 2900" (the third 0: off): in its answer to our log
{
    tr_rule_t r = { 0 }, was;
    set_read();
    was = tr_rule();
    if (sscanf(w, "%d %d %d", &r.climb, &r.shift, &r.now) < 2 || !tr_rule_set(r)) { use_log("force rule: refused, out of range"); return; }
    set_write();
    use_log("force rule: took %d %d %d, was %d %d %d", r.climb, r.shift, r.now, was.climb, was.shift, was.now);
}
// Every press, one line, added to for good: the Mac takes it over and fits the rule on what was marked. Past half of what's kept
// it goes round (train.old): about 500 presses. A line: when, which build, where, what, ms, the click, the pop (-1: none), how
// many reads, then each read's step from the one before: ms total x y
#define TRAIN_HALF (300 * 1024)
#define CURVE_N 640                       // 10 s of reads
typedef struct { uint16_t ms, total; int16_t x, y; } curve_t;
#define PRESS_MAPS 256                    // the last 4 s of a press: 33 KB
// Every press's whole maps too (30 Dec, 3:06 PM), taken as they're read and written when the finger has gone: a line saying whose
// they are (as its line in train.log begins; then how many, the lines each way, the order of the bytes), then for each its ms and the
// chip's own bytes. A file is about 1 MB, the last MAPS_KEPT are kept; maps/maps.at says the newest. The Mac takes them over (puffs_forcefit.py)
#define MAPS_DIR   STORAGE_ROOT "/puffs/maps"
#define MAPS_BYTES (1024 * 1024)
#define MAPS_KEPT  200
#define MAP_CELLS  64                     // this chip's; another's isn't kept
typedef struct { uint16_t ms; uint8_t m[2 * MAP_CELLS]; } map_t;
typedef struct { int n, cap; uint8_t tx, rx; bool big; map_t r[]; } maps_t;   // n: ever read; past cap the oldest go, the end is what counts
static maps_t *maps_new(int cap)          // NULL, no room: the press goes on without
{
    maps_t *a = psram_malloc_if_room(sizeof(maps_t) + cap * sizeof(map_t), PSRAM_ROOM_SPARE);
    if (a) *a = (maps_t){ .cap = cap };
    return a;
}
static void maps_add(maps_t *a, int ms, const uint8_t *m, const tsig_info_t *i, bool big)
{
    if (!a || i->tx * i->rx != MAP_CELLS) return;
    a->tx = (uint8_t)i->tx;
    a->rx = i->rx;
    a->big = big;
    map_t *r = &a->r[a->n++ % a->cap];
    r->ms = (uint16_t)ms;
    memcpy(r->m, m, sizeof(r->m));
}
static void maps_save(maps_t *a, long long at, const char *where, const char *what, int ms, int pop)
{
    static int now = -1;
    char p[64];
    if (!a || !a->n) return;
    FILE *f;
    if (now < 0) {
        mkdir(MAPS_DIR, 0777);
        f = fopen(MAPS_DIR "/maps.at", "r");
        if (!f || fscanf(f, "%d", &now) != 1 || now < 0) now = 0;
        if (f) fclose(f);
    }
    snprintf(p, sizeof(p), MAPS_DIR "/map-%05d.bin", now);
    f = fopen(p, "ab");
    bool ok = f && !fseek(f, 0, SEEK_END);
    const long was = ok ? ftell(f) : 0;
    const int kept = a->n < a->cap ? a->n : a->cap;
    ok = ok && fprintf(f, "m1 %lld %.7s %s %s %d %d %d %d %d %d\n", at, esp_app_get_description()->version, where, what, ms, pop, kept, a->tx, a->rx, a->big) > 0;
    for (int k = a->n - kept; ok && k < a->n; k++) ok = fwrite(&a->r[k % a->cap], sizeof(map_t), 1, f) == 1;
    if (f && fclose(f)) ok = false;
    a->n = 0;
    if (!ok) { use_log("force maps: a press's couldn't be kept"); return; }
    if (was && was < MAPS_BYTES) return;
    if (was) now++;                       // full: the next begins a file, and the oldest goes
    f = fopen(MAPS_DIR "/maps.at", "w");
    if (f) { fprintf(f, "%d\n", now); fclose(f); }
    snprintf(p, sizeof(p), MAPS_DIR "/map-%05d.bin", now - MAPS_KEPT);
    if (was && now >= MAPS_KEPT) remove(p);
}
static void train_save(const char *where, const char *what, int ms, int click, int pop, const curve_t *c, int n, maps_t *maps)
{
    const long long at = (long long)time(NULL);
    static const char P[] = STORAGE_ROOT "/puffs/train.log", O[] = STORAGE_ROOT "/puffs/train.old";
    FILE *f = fopen(P, "a");
    if (f && fseek(f, 0, SEEK_END) == 0 && ftell(f) > TRAIN_HALF) {
        fclose(f);
        remove(O);
        rename(P, O);
        f = fopen(P, "a");
    }
    if (!f) { use_log("force train: a press couldn't be kept"); return; }
    fprintf(f, "v1 %lld %.7s %s %s %d %d %d %d", at, esp_app_get_description()->version, where, what, ms, click, pop, n);
    curve_t b = { 0 };
    for (int k = 0; k < n; k++) {
        fprintf(f, " %d,%d,%d,%d", c[k].ms - b.ms, c[k].total - b.total, c[k].x - b.x, c[k].y - b.y);
        b = c[k];
    }
    fputc('\n', f);
    if (fclose(f)) { use_log("force train: a press couldn't be kept"); return; }
    if (strcmp(where, "home") && strcmp(where, "round") && strcmp(what, "free") && strcmp(what, "again") && strcmp(what, "unmarked")) s_marked++;
    maps_save(maps, at, where, what, ms, pop);
    set_write();
    use_log("force train: %s, %s; %d marked in all", where, what, s_marked);
}
// Practice: a click while it's pushed, or up to TM_AFTER_MS after, says "this was a push"; a tap after it says it went wrong: a pop
// that wasn't meant, or a push that was missed (29 Dec 6:47 PM: five taps in a first run). Without either nobody knows
#define TM_AFTER_MS 700                   // a click counts this long after the finger left: they come nearly together
typedef struct { const curve_t *c; int n, ms, pop, click; int64_t t_down, t_up; bool wrong; maps_t *maps; } done_t;
static int done_what(const done_t *d) { return d->click >= 0 ? 1 : !d->wrong ? 0 : d->pop >= 0 ? 2 : 1; }   // 1 a push, 2 not one
static void done_save(done_t *d)
{
    if (d->c) train_save("practice", (const char *const[]){ "free", "push", "hold" }[done_what(d)], d->ms, d->click, d->pop, d->c, d->n, d->maps);
    d->c = NULL;
}
static void marked_say(int what)
{
    portENTER_CRITICAL(&s_mux);
    s_try.marked = what;
    portEXIT_CRITICAL(&s_mux);
}
static bool try_over(const tr_press_t *p)   // a finger lifted: false, a tap, which is nothing
{
    if (tr_tap(p)) return false;
    portENTER_CRITICAL(&s_mux);
    if (tr_quiet(p)) s_try.quiet++;       // (a pop was counted as it fired)
    const unsigned nth = s_try.pops + s_try.quiet;
    portEXIT_CRITICAL(&s_mux);
    char how[32];
    snprintf(how, sizeof(how), p->fired ? "popped at %d ms" : p->swiped ? "a swipe" : p->moved ? "moved as it landed" : p->base ? "no pop" : "too short", p->fired_ms);
    use_log("force try: press %u, %d ms, %s; signal +%d.%d%% and shift %d.%d px at most, together %d%% of a pop at %d ms; base %d, slid %d px", nth, p->ms, how,
            p->top_climb / 10, p->top_climb % 10, (int)p->top_shift, (int)(p->top_shift * 10) % 10, p->most / 10, p->most_ms, p->base, (int)p->slide);
    return !p->swiped;
}
static void try_task(void *arg)
{
    uint8_t *m = arg, *twin = m + TSIG_MAX * 2;
    curve_t *curve = (curve_t *)(m + 4 * TSIG_MAX), *spare = curve + CURVE_N;
    maps_t *maps = maps_new(PRESS_MAPS), *maps2 = maps ? maps_new(PRESS_MAPS) : NULL;
    int n_curve = 0, click = -1;
    done_t last = { 0 };                  // the press before, while its click may still come
    tsig_info_t i = { 0 };
    int floor = 0, fails = 0;
    bool big = false, ok = true, leave = false;
    int64_t seen = esp_timer_get_time();
    s_hush = false;
    set_read();
    if (!buttons_mark(true)) use_log("force try: the button can't mark");
    unsigned marks = buttons_marks(NULL);
    while (ok && !leave && !s_stop) {   // each stay in that mode: begun and ended with no finger there, never near 10 s
        if (!begin()) { ok = false; break; }
        ok = (i.tx || info(&i, NULL)) && mode(TSIG_M_DIFF);
        const int n = i.tx * i.rx, bytes = 2 * n;
        tr_press_t p = { 0 };
        int quiet = 0, down = 0, up = 0;
        bool clear = false;                 // nobody was there, or they left
        int64_t t_down = 0;
        while (ok && !leave && !over()) {
            if (!whole(m, twin, bytes)) { if (++fails > 20) ok = false; vTaskDelay(pdMS_TO_TICKS(5)); continue; }
            fails = 0;
            int64_t t = esp_timer_get_time();
            int64_t at = 0;
            const unsigned mk = buttons_marks(&at);
            if (mk != marks) {              // a click: this press's, else the last one's
                marks = mk;
                if (t_down && at >= t_down) { click = (int)((at - t_down) / 1000); marked_say(1); }
                else if (last.c && at - last.t_up < TM_AFTER_MS * 1000LL) { last.click = (int)((at - last.t_down) / 1000); marked_say(1); }
            }
            if (!t_down && t - seen > TSIG_TRY_IDLE_MS * 1000LL) { leave = true; continue; }   // (something may lie on the glass)
            if (!s_hush) {                  // the first stay: how high it goes by itself
                if (!quiet) big = tsig_big_first(m, n);
                int top = tsig_mark(m, n, big, 0).peak;
                if (top > QUIET_MOST) { quiet = floor = 0; try_say(TSIG_LIFT, 0); continue; }
                floor = top > floor ? top : floor;
                if (++quiet == QUIET_N) { floor += floor / 2 + 8; s_hush = clear = true; try_say(TSIG_WAIT, 0); }
                continue;
            }
            tsig_mark_t k = tsig_mark(m, n, big, floor);
            if (!clear) {                   // still down from the last stay, or it landed between two: its start wasn't seen
                clear = k.peak <= floor;
                try_say(clear ? TSIG_WAIT : TSIG_LIFT, 0);
                continue;
            }
            if (!t_down) {
                down = k.peak > 2 * floor ? down + 1 : 0;
                if (down < 2) {
                    if (!down && t - s_t0 > TRY_RENEW_MS * 1000LL) break;
                    continue;
                }
                t_down = t;
                n_curve = 0;
                if (maps) maps->n = 0;
                click = -1;
                portENTER_CRITICAL(&s_mux);
                s_try.press++;
                portEXIT_CRITICAL(&s_mux);
            }
            seen = t;
            up = k.peak <= floor ? up + 1 : 0;
            if (up >= UP_READS) {
                const bool tap = tr_tap(&p);
                if (tap && last.c) { last.wrong = !last.wrong; marked_say(done_what(&last)); }
                if (!tap) done_save(&last);   // (kept in hand till the next one: a tap may still come. No finger is there now)
                if (try_over(&p)) {
                    marked_say(click >= 0);
                    portENTER_CRITICAL(&s_mux);
                    s_try.popped = p.fired;
                    portEXIT_CRITICAL(&s_mux);
                    last = (done_t){ curve, n_curve, p.ms, p.fired ? p.fired_ms : -1, click, t_down, t, false, maps };
                    maps_t *mp = maps; maps = maps2; maps2 = mp;
                    curve_t *c = curve; curve = spare; spare = c;
                }
                try_say(TSIG_WAIT, 0);
                leave = p.swiped;
                p = (tr_press_t){ 0 };
                t_down = 0;
                down = up = 0;
                continue;
            }
            if (up) continue;
            float x, y;
            tsig_centre(m, i.tx, i.rx, big, floor, &x, &y);
            const int ms = (int)((t - t_down) / 1000);
            maps_add(maps, ms, m, &i, big);
            if (n_curve < CURVE_N) curve[n_curve++] = (curve_t){ (uint16_t)ms, (uint16_t)(k.total < 0 ? 0 : k.total > 65535 ? 65535 : k.total), (int16_t)x, (int16_t)y };
            if (tr_push(&p, ms, k.total, x, y)) {
                portENTER_CRITICAL(&s_mux);
                s_try.pops++;
                portEXIT_CRITICAL(&s_mux);
            }
            portENTER_CRITICAL(&s_mux);
            s_try.signal = p.climb;
            s_try.shift = (int)(p.shift * 10);
            s_try.level = k.total;
            s_try.ms = ms;
            s_try.rests = pm_rests(p.shift);
            portEXIT_CRITICAL(&s_mux);
            try_say(TSIG_ON, p.near);
            if (p.fired && ms < p.fired_ms + 150) vTaskDelay(pdMS_TO_TICKS(30));   // the wires are the buzz's
        }
        end();
        if (t_down) {                       // held to the end of the stay
            done_save(&last);
            if (try_over(&p)) train_save("practice", click >= 0 ? "push" : "free", p.ms, click, p.fired ? p.fired_ms : -1, curve, n_curve, maps);
        }
    }
    done_save(&last);
    buttons_mark(false);
    s_hush = false;
    tsig_try_t n = tsig_trying();
    use_log("force try: over, %u pops, %u without%s", n.pops, n.quiet, ok ? "" : ": no signal");
    heap_caps_free(maps);
    heap_caps_free(maps2);
    heap_caps_free(arg);
    try_say(ok ? TSIG_DONE : TSIG_FAILED, 0);
    s_busy = false;
    vTaskDeleteWithCaps(NULL);
}
// ------------------------------------------------------------------ Teach: each press with its click, the glass and the case on one clock
#define SIX_N     2048                    // 8 s of the case's movement, going round
#define SIX_MS    4                       // the chip has a new one 224 times a second
#define SIX_AHEAD 200                     // never read this close behind where it's being written
#define GLASS_N   640                     // 10 s of reads
#define BEFORE_US 500000                  // the case from before it landed
#define TEACH_MOST (900 * 1024)           // the file at most
enum { SIX_OFF, SIX_RUN, SIX_END };
typedef struct { uint32_t us; int16_t v[6]; } six_t;   // (the clock's low 32 bits: over an hour round, only differences are used)
typedef struct { uint32_t us; int total; int16_t peak, count, x, y; } glass_t;
typedef struct {
    uint8_t m[TSIG_MAX * 2], twin[TSIG_MAX * 2];
    glass_t glass[GLASS_N];
    curve_t curve[GLASS_N];
    six_t ring[SIX_N];
    volatile unsigned n_six;              // written so far, all told
    volatile int six;
} teach_t;
// Beside the glass's reads: the two chips share the wires, each waits its turn
static void six_task(void *arg)
{
    teach_t *b = arg;
    TickType_t at = xTaskGetTickCount();
    while (b->six == SIX_RUN) {
        six_t *r = &b->ring[b->n_six % SIX_N];
        r->us = (uint32_t)esp_timer_get_time();
        if (motion_six(r->v)) b->n_six++;
        if (xTaskGetTickCount() - at > 4 * SIX_MS) at = xTaskGetTickCount();   // it was kept waiting: no rush to catch up
        vTaskDelayUntil(&at, pdMS_TO_TICKS(SIX_MS));
    }
    b->six = SIX_OFF;
    vTaskDeleteWithCaps(NULL);
}
static const char *const TAUGHT[TM_KINDS] = { "none", "push", "firmpush", "now", "hold", "tap", "slide" };
static const char *const WHY[] = { "took", "once more" };
// Every press but a swipe, also one that wasn't what was asked (its line says so), in the chip's normal mode: its line, the glass (ms/10 from the landing, total, highest, how many
// over a quarter of it, centre), the case (ms/10, x y z, the turning). A round's first starts the file; the round before: teach.old
static bool teach_save(teach_t *b, int asked, int why, const tm_press_t *p, int n_glass, int64_t t_down, unsigned six_from, unsigned six_to)
{
    if (!s_taught_bytes) {
        remove(STORAGE_ROOT "/puffs/teach.old");
        rename(STORAGE_ROOT "/puffs/teach.log", STORAGE_ROOT "/puffs/teach.old");
    }
    // what isn't asked for may take half of it at most
    FILE *f = s_taught_bytes < (why == TM_OK ? TEACH_MOST : TEACH_MOST / 2) ? fopen(STORAGE_ROOT "/puffs/teach.log", s_taught_bytes ? "a" : "w") : NULL;
    if (!f) return false;
    const uint32_t zero = (uint32_t)t_down;
    int n = fprintf(f, "press %d %s %d ms, top %d, %s\n", s_asks.n + 1, TAUGHT[asked], p->ms, p->top, WHY[why]);
    for (int k = 0; k < n_glass; k++) {
        const glass_t *g = &b->glass[k];
        n += fprintf(f, "g %d %d %d %d %d %d\n", (int)(int32_t)(g->us - zero) / 100, g->total, g->peak, g->count, g->x, g->y);
    }
    for (unsigned k = six_from; k < six_to; k++) {
        const six_t *r = &b->ring[k % SIX_N];
        n += fprintf(f, "m %d %d %d %d %d %d %d\n", (int)(int32_t)(r->us - zero) / 100, r->v[0], r->v[1], r->v[2], r->v[3], r->v[4], r->v[5]);
    }
    s_taught_bytes += n;
    return fclose(f) == 0;
}
static void teach_task(void *arg)
{
    teach_t *b = arg;
    tsig_info_t i = { 0 };
    int floor = 0, fails = 0, swipes = 0;
    bool big = false, ok = true, leave = false;
    int64_t seen = esp_timer_get_time();
    s_hush = false;
    set_read();
    if (!tm_now(&s_asks)) { tm_new(&s_asks); s_taught_bytes = 0; }   // (a round that was left goes on where it was, also over a restart)
    portENTER_CRITICAL(&s_mux);
    s_try.asks = s_asks;
    portEXIT_CRITICAL(&s_mux);
    maps_t *maps = maps_new(GLASS_N);       // without them there's nothing to learn from it
    if (!maps) { ok = false; use_log("force teach: no room for the maps"); }
    if (ok) {
        b->six = SIX_RUN;
        if (!motion_six_on(true) || xTaskCreatePinnedToCoreWithCaps(six_task, "forcesix", 3072, b, 5, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS) { b->six = SIX_OFF; use_log("force teach: no movement to record"); }
    }
    while (ok && !leave && !s_stop && tm_now(&s_asks)) {   // a press is a stay in that mode of its own: what it left is written after it
        if (!begin()) { ok = false; break; }
        ok = (i.tx || info(&i, NULL)) && mode(TSIG_M_DIFF);
        const int n = i.tx * i.rx, bytes = 2 * n, asked = tm_now(&s_asks);
        int quiet = 0, down = 0, up = 0, n_glass = 0;
        bool clear = false, done = false;
        int64_t t_down = 0, t_up = 0;
        unsigned six0 = 0;
        tr_press_t slid = { 0 };
        tm_press_t p = { 0 };
        while (ok && !leave && !done && !over()) {
            if (!whole(b->m, b->twin, bytes)) { if (++fails > 20) ok = false; vTaskDelay(pdMS_TO_TICKS(5)); continue; }
            fails = 0;
            const int64_t t = esp_timer_get_time();
            if (!t_down && t - seen > TSIG_TRY_IDLE_MS * 1000LL) { leave = true; continue; }
            if (!s_hush) {                  // the first stay: how high it goes by itself
                if (!quiet) big = tsig_big_first(b->m, n);
                int top = tsig_mark(b->m, n, big, 0).peak;
                if (top > QUIET_MOST) { quiet = floor = 0; try_say(TSIG_LIFT, 0); continue; }
                floor = top > floor ? top : floor;
                if (++quiet == QUIET_N) { floor += floor / 2 + 8; s_hush = clear = true; try_say(TSIG_WAIT, 0); }
                continue;
            }
            const tsig_mark_t k = tsig_mark(b->m, n, big, floor);
            if (!clear) {
                clear = k.peak <= floor;
                try_say(clear ? TSIG_WAIT : TSIG_LIFT, 0);
                continue;
            }
            if (!t_down) {
                down = k.peak > 2 * floor ? down + 1 : 0;
                if (down < 2) {
                    if (!down && t - s_t0 > TRY_RENEW_MS * 1000LL) break;
                    continue;
                }
                t_down = t;
                maps->n = 0;
                six0 = b->n_six;
                portENTER_CRITICAL(&s_mux);
                s_try.press++;
                portEXIT_CRITICAL(&s_mux);
            }
            seen = t;
            up = k.peak <= floor ? up + 1 : 0;
            if (up == 1) t_up = t;
            if (up >= UP_READS) { done = true; continue; }
            if (up) continue;
            float x, y;
            tsig_centre(b->m, i.tx, i.rx, big, floor, &x, &y);
            p.ms = (int)((t - t_down) / 1000);
            if (k.total > p.top) p.top = k.total;
            if (n_glass < GLASS_N) b->glass[n_glass++] = (glass_t){ (uint32_t)t, k.total, (int16_t)k.peak, (int16_t)k.count, (int16_t)x, (int16_t)y };
            maps_add(maps, p.ms, b->m, &i, big);
            tr_feed(&slid, p.ms, k.total, x, y);
            try_say(TSIG_ON, 0);
        }
        const unsigned six1 = b->n_six;
        end();
        if (!t_down || !ok || s_stop) continue;
        p.swiped = slid.swiped;
        if (asked != TM_SLIDE) swipes = p.swiped ? swipes + 1 : 0;
        leave = leave || swipes >= 2;
        unsigned from = six1 > SIX_N - SIX_AHEAD ? six1 - (SIX_N - SIX_AHEAD) : 0;   // the oldest that nothing writes over meanwhile
        while (from < six1 && (int32_t)(b->ring[from % SIX_N].us - (uint32_t)(t_down - BEFORE_US)) < 0) from++;
        int why = tm_judge(asked, &p);
        const int64_t t_save = esp_timer_get_time();
        const bool kept = teach_save(b, asked, why, &p, n_glass, t_down, from, six1);
        const int ms = p.ms > 0 ? p.ms : 1;
        use_log("force teach: %d of %d, %s: %s%s; %d ms, top %d, slid %d px", s_asks.n + 1, s_asks.of, TAUGHT[asked], WHY[why], kept ? "" : ", NOT written",
                p.ms, p.top, (int)slid.slide);
        if (why == TM_OK) use_log("force teach: the glass %d times a second, the case %d; written in %d ms, %ld KB so far", n_glass * 1000 / ms,
                                  (int)((six1 - six0) * 1000LL / (((t_up ? t_up : t_save) - t_down) / 1000 + 1)), (int)((esp_timer_get_time() - t_save) / 1000), s_taught_bytes / 1024);
        if (!kept && why == TM_OK) { ok = false; continue; }
        if (why == TM_OK) s_asks.n++;
        for (int k = 0; k < n_glass; k++) {   // all of them add up, on the card and then on the Mac
            const glass_t *g = &b->glass[k];
            b->curve[k] = (curve_t){ (uint16_t)((g->us - (uint32_t)t_down) / 1000), (uint16_t)(g->total < 0 ? 0 : g->total > 65535 ? 65535 : g->total), g->x, g->y };
        }
        train_save("round", why == TM_OK ? TAUGHT[asked] : "again", p.ms, -1, -1, b->curve, n_glass, maps);
        portENTER_CRITICAL(&s_mux);
        s_try.asks = s_asks;
        s_try.total = s_marked;
        s_try.why = why;
        portEXIT_CRITICAL(&s_mux);
    }
    if (b->six == SIX_RUN) b->six = SIX_END;
    for (int k = 0; k < 100 && b->six != SIX_OFF; k++) vTaskDelay(pdMS_TO_TICKS(10));
    motion_six_on(false);
    s_hush = false;
    use_log("force teach: %s, %d of %d done", !ok ? "no signal or no card" : tm_now(&s_asks) ? "left" : "all done", s_asks.n, s_asks.of);
    heap_caps_free(maps);
    if (b->six == SIX_OFF) heap_caps_free(arg);   // (else its reader is stuck and still writes there)
    try_say(ok ? TSIG_DONE : TSIG_FAILED, 0);
    s_busy = false;
    vTaskDeleteWithCaps(NULL);
}
tsig_try_t tsig_trying(void)
{
    portENTER_CRITICAL(&s_mux);
    tsig_try_t t = s_try;
    portEXIT_CRITICAL(&s_mux);
    return t;
}
static void *room(size_t bytes)
{
    void *b = s_busy || !storage_ready() ? NULL : psram_malloc_if_room(bytes, PSRAM_ROOM_SPARE);
    if (!b) return NULL;
    s_busy = true;
    s_stop = false;
    portENTER_CRITICAL(&s_mux);
    s_now = (tsig_now_t){ .state = TSIG_STARTING };
    portEXIT_CRITICAL(&s_mux);
    return b;
}
static bool started(void *b, BaseType_t r)
{
    if (r == pdPASS) return true;
    heap_caps_free(b);
    say(TSIG_OFF, 0, 0, NULL);
    s_busy = false;
    return false;
}
// ------------------------------------------------------------------ a finger that rests on a screen (press_force.c)
#define PRESS_AFTER_MS 2500               // how long it may take to say what became of it
#define PRESS_GRACE_MS 90                 // after the reset the glass finds a finger again within this, or it's gone
#define PRESS_RUNS     (INT64_MAX / 2)     // it isn't over
#define PRESS_DEAD_MS  1600               // since it last read or said anything: past every way out there is
static volatile tsig_press_t s_press = { .back = true };
static volatile int s_press_x, s_press_y;
static volatile bool s_press_stop, s_press_hold;   // hold: LVGL is told it's down
static volatile int64_t s_press_down, s_press_end, s_press_beat;
static volatile bool s_press_next;        // another press waits for this one's record
static const char *volatile s_press_was;
tsig_press_t tsig_pressing(void)
{
    portENTER_CRITICAL(&s_mux);
    tsig_press_t p = s_press;
    portEXIT_CRITICAL(&s_mux);
    return p;
}
static void press_say(int why, int ms, int near, bool back)
{
    portENTER_CRITICAL(&s_mux);
    s_press.why = why;
    s_press.ms = ms;
    s_press.near = near;
    s_press.back = back;
    s_press_beat = esp_timer_get_time();
    portEXIT_CRITICAL(&s_mux);
}
void tsig_press_stop(void) { s_press_stop = true; }
static void (*volatile s_press_pop)(void);
void tsig_press_pop(void (*pop)(void)) { s_press_pop = pop; }
void tsig_press_was(const char *what) { s_press_was = what; }
int tsig_press_says(bool real, int *x, int *y)
{
    if (!s_press_hold) return -1;
    if (!s_on && s_press_end != PRESS_RUNS && (real || esp_timer_get_time() - s_press_end > PRESS_GRACE_MS * 1000LL)) { s_press_hold = false; return -1; }
    *x = s_press_x;
    *y = s_press_y;
    return 1;
}
bool tsig_press_dead(void)
{
    if (tsig_pressing().back || esp_timer_get_time() - s_press_beat < PRESS_DEAD_MS * 1000LL) return false;
    use_log("press: the chip never came back, reset");
    gpio_set_level(BSP_LCD_TOUCH_RST, 0);   // (its task is stuck; it finds the way out itself later, or never)
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(BSP_LCD_TOUCH_RST, 1);
    s_press_hold = false;
    s_on = false;
    press_say(PF_BROKEN, 0, 0, true);
    return true;
}
static void press_task(void *arg)
{
    uint8_t *m = arg, *twin = m + TSIG_MAX * 2;
    curve_t *curve = (curve_t *)(m + 4 * TSIG_MAX);
    static tsig_info_t i;                 // asked once since boot
    pf_t f = { 0 };
    int n_curve = 0, why = PF_ON, ms = 0, fails = 0, first = -1;
    const int64_t down = s_press_down;
    maps_t *maps = maps_new(PRESS_MAPS);
    s_hush = true;
    if (!begin()) why = PF_BROKEN;
    else {
        if (!(i.tx || info(&i, NULL)) || !mode(TSIG_M_DIFF)) why = PF_BROKEN;
        const int n = i.tx * i.rx;
        while (why == PF_ON) {
            ms = (int)((esp_timer_get_time() - down) / 1000);
            if (s_press_stop || ms > PF_MOST_MS) { why = PF_LATE; break; }
            if (!whole(m, twin, 2 * n)) { if (++fails > 5) why = PF_BROKEN; continue; }
            fails = 0;
            ms = (int)((esp_timer_get_time() - down) / 1000);
            const tsig_mark_t k = tsig_mark(m, n, false, PF_FLOOR);
            float x = 0, y = 0;
            tsig_centre(m, i.tx, i.rx, false, PF_FLOOR, &x, &y);
            if (first < 0) first = ms;
            if (k.peak > PF_FLOOR && n_curve < CURVE_N) curve[n_curve++] = (curve_t){ (uint16_t)ms, (uint16_t)(k.total < 0 ? 0 : k.total > 65535 ? 65535 : k.total), (int16_t)x, (int16_t)y };
            maps_add(maps, ms, m, &i, false);
            why = pf_feed(&f, ms, &k, x, y);
            if (why == PF_PUSHED && s_press_pop && !s_press_stop) s_press_pop();   // the buzz first, and from here: the screen's task may be 30 ms into a frame
            s_press.rests = pm_rests(f.p.shift);
            s_press.signal = k.total;
            press_say(why, ms, f.p.near, false);
        }
        if (why == PF_LIFTED) s_press_hold = false;   // it's up: said at once, the chip comes back after
        if (why == PF_PUSHED || (why == PF_ON && s_press_hold)) vTaskDelay(pdMS_TO_TICKS(60));   // the wires are the buzz's
        end();
    }
    s_press_end = esp_timer_get_time();
    press_say(why, ms, f.p.most, true);
    static const char *const WHY_ENDED[] = { "", "pushed", "lifted", "moved", "till the end", "not on the map", "no signal" };
    use_log("press: %s at %d ms; first map at %d, rest %d, signal +%d.%d%% and shift %d.%d px at most, together %d%%; back in %d ms", WHY_ENDED[why], ms, first, f.p.first,
            f.p.top_climb / 10, f.p.top_climb % 10, (int)f.p.top_shift, (int)(f.p.top_shift * 10) % 10, f.p.most / 10, (int)((s_press_end - down) / 1000) - ms);
    for (int k = 0; k < PRESS_AFTER_MS / 20 && !s_press_was && !s_press_next && !s_stop; k++) vTaskDelay(pdMS_TO_TICKS(20));
    const char *was = s_press_was ? s_press_was : why == PF_PUSHED ? "opened" : "none";
    if (why == PF_MOVED) was = "moved";
    if (n_curve >= 5) {
        set_read();
        train_save("home", was, ms, -1, why == PF_PUSHED ? f.p.fired_ms : -1, curve, n_curve, maps);
    }
    heap_caps_free(maps);
    s_hush = false;
    heap_caps_free(arg);
    s_busy = false;
    vTaskDeleteWithCaps(NULL);
}
bool tsig_press(int ms_down, int x, int y)
{
    if (s_busy && s_press.back) s_press_next = true;   // (it only waits to hear what became of the last one)
    void *b = room(4 * TSIG_MAX + CURVE_N * sizeof(curve_t));
    if (!b) return false;
    s_press_next = false;
    s_press_beat = esp_timer_get_time();
    s_press_x = x;
    s_press_y = y;
    s_press_down = esp_timer_get_time() - ms_down * 1000LL;
    s_press_end = PRESS_RUNS;
    s_press_was = NULL;
    s_press_stop = false;
    portENTER_CRITICAL(&s_mux);
    s_press.nth++;
    s_press.why = PF_ON;
    s_press.ms = ms_down;
    s_press.near = s_press.signal = s_press.rests = 0;
    s_press.back = false;
    portEXIT_CRITICAL(&s_mux);
    s_press_hold = true;
    if (started(b, xTaskCreatePinnedToCoreWithCaps(press_task, "touchsig", 5120, b, 6, NULL, 1, MALLOC_CAP_SPIRAM))) return true;
    s_press_hold = false;
    press_say(PF_BROKEN, 0, 0, true);
    return false;
}
bool tsig_look(void)
{
    void *b = room(6 * TSIG_MAX);
    return b && started(b, xTaskCreatePinnedToCoreWithCaps(look_task, "touchsig", 5120, b, 4, NULL, 1, MALLOC_CAP_SPIRAM));
}
bool tsig_test(bool edge)
{
    void *b = room(READS * sizeof(head_t) + MAPS + 2 * TSIG_MAX);
    if (b) s_edge = edge;
    return b && started(b, xTaskCreatePinnedToCoreWithCaps(test_task, "touchsig", 5120, b, 4, NULL, 1, MALLOC_CAP_SPIRAM));
}
bool tsig_try(void)
{
    void *b = room(4 * TSIG_MAX + 2 * CURVE_N * sizeof(curve_t));
    if (b) s_try = (tsig_try_t){ .state = TSIG_STARTING };
    return b && started(b, xTaskCreatePinnedToCoreWithCaps(try_task, "touchsig", 5120, b, 4, NULL, 1, MALLOC_CAP_SPIRAM));
}
bool tsig_teach(void)
{
    teach_t *b = room(sizeof(teach_t));
    if (!b) return false;
    b->n_six = 0;
    b->six = SIX_OFF;
    s_try = (tsig_try_t){ .state = TSIG_STARTING, .asks = s_asks };
    return started(b, xTaskCreatePinnedToCoreWithCaps(teach_task, "touchsig", 5120, b, 4, NULL, 1, MALLOC_CAP_SPIRAM));
}

// ------------------------------------------------------------------ after the panic of 29 Dec, 3:57 PM
// That run wrote memory from past its maps into its own file for 36 s. A full run's is 0.3 MB; one over TIDY_BYTES is written
// over with zeros, whole, and then cut to nothing. Its size is said, never what's in it
#define TIDY_BYTES (1024 * 1024)
static void tidy_task(void *arg)
{
    static const char P[] = STORAGE_ROOT "/puffs/sig.log";
    vTaskDelay(pdMS_TO_TICKS(30000));      // start-up first
    FILE *f = fopen(P, "r+b");
    long n = f && !fseek(f, 0, SEEK_END) ? ftell(f) : -1;
    bool ok = true;
    if (n > TIDY_BYTES) {
        rewind(f);
        for (long k = 0; ok && k < n; k += 4096) {
            ok = fwrite(arg, 1, n - k < 4096 ? n - k : 4096, f) > 0;
            if (k % 65536 == 0) vTaskDelay(pdMS_TO_TICKS(20));
        }
        ok = !fclose(f) && ok;
        f = ok ? fopen(P, "wb") : NULL;
    }
    if (f) fclose(f);
    if (n >= 0) use_log("touch signal: the last run's file, %ld KB%s", n / 1024, n <= TIDY_BYTES ? "" : ok ? ": written over and emptied" : ": couldn't be emptied");
    heap_caps_free(arg);
    s_busy = false;
    vTaskDeleteWithCaps(NULL);
}
void tsig_tidy(void)
{
    void *b = room(4096);
    if (!b) return;
    memset(b, 0, 4096);
    started(b, xTaskCreatePinnedToCoreWithCaps(tidy_task, "touchsig", 4096, b, 1, NULL, 1, MALLOC_CAP_SPIRAM));
}
