"""The touch chip's own signal map (29 Dec): only the listed words ever go to it, it always comes back to
normal, and what its answers mean."""
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
PROG = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "touch_sig_logic.h"
int main(void) {
    int n2 = 0;
    for (int v = 0; v < 65536; v++) {
        uint8_t b[2] = { v >> 8, v & 255 };
        if (!tsig_may_send(b, 2)) continue;
        n2++;
        assert(v != 0xD108 && !(v >= 0xD110 && v <= 0xD119) && v != 0xD105 && v != 0xD104 && v != 0xD107);
        if (v >> 8 == 0xD1) assert(v == 0xD101 || v == 0xD109 || v == 0xD10A || v == 0xD10D || v == 0xD11E || v == 0xD1F4);
    }
    assert(n2 == 11);
    int n3 = 0;
    for (int v = 0; v < 1 << 24; v++) { uint8_t b[3] = { v >> 16, v >> 8, v }; n3 += tsig_may_send(b, 3); }
    assert(n3 == 1 && tsig_may_send((uint8_t[]){ 0, 5, 0 }, 3));
    uint8_t any[8] = { 0xD1, 0x09 };
    assert(!tsig_may_send(any, 0) && !tsig_may_send(any, 1) && !tsig_may_send(any, 4) && !tsig_may_send(any, 8));

    uint8_t b[TSIG_INFO] = { 13, 0, 12, 0, 0xD2, 1, 0xD2, 1, 0x34, 0x12, 0xCA, 0xCA };
    b[18] = 0x17; b[19] = 0x92;
    tsig_info_t i;
    assert(tsig_info(b, &i) && i.tx == 13 && i.rx == 12 && i.res_x == 466 && i.type == 0x9217);
    b[0] = 200; assert(!tsig_info(b, &i)); b[0] = 0; assert(!tsig_info(b, &i)); b[0] = 13; b[10] = 0; assert(!tsig_info(b, &i));

    uint8_t m[20] = { 0 };                       /* low byte first: 5, -3, 100, 400, 90 */
    int v[10] = { 5, -3, 100, 400, 90, 0, 1, -1, 2, 0 };
    for (int k = 0; k < 10; k++) { m[2 * k] = v[k] & 255; m[2 * k + 1] = (v[k] >> 8) & 255; }
    assert(!tsig_big_first(m, 10) && tsig_val(m + 2, false) == -3);
    tsig_mark_t k = tsig_mark(m, 10, false, 8);
    assert(k.total == 590 && k.peak == 400 && k.at == 3 && k.count == 1);
    memset(m, 0, 20); k = tsig_mark(m, 10, false, 8); assert(!k.total && !k.peak && !k.count);
    printf("ok"); return 0;
}
"""

TRY = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "touch_sig_logic.h"
#include "buttons_mark_logic.h"
static tr_press_t p; static int fires, now;
static void go(int ms, int from, int to, float dx) { int t0 = now; for (; now < t0 + ms; now += 16) fires += tr_feed(&p, now, from + (to - from) * (now - t0) / ms, 200 + dx * (now - t0) / ms, 200); }
static int ANSWER, ASKED; static int ask(void) { ASKED++; return ANSWER; }
static void anew(void) { memset(&p, 0, sizeof p); fires = now = 0; }
int main(int n, char **v) {
    if (n < 2) {
        int ms, total; float x, y;
        while (scanf("%d %d %f %f", &ms, &total, &x, &y) == 4) fires += tr_feed(&p, ms, total, x, y);
        printf("%d %d %d %d %d", fires, p.fired_ms, p.most, p.moved, tr_quiet(&p));
        return 0;
    }
    anew(); go(100, 500, 2000, 0); go(500, 2000, 2000, 0); go(150, 2000, 3400, 9); go(500, 3400, 3400, 0); go(150, 3400, 6600, 9); assert(fires == 1 && p.near <= 1000);   /* once a touch */
    anew(); go(100, 500, 2000, 0); go(3000, 2000, 4000, 0); assert(!fires && tr_quiet(&p));     /* it creeps up, doubles in 3 s: held */
    anew(); go(100, 500, 2000, 0); go(700, 2000, 2000, 0); go(200, 2000, 2660, 0); assert(!fires && p.most < 200);   /* it climbs, and nothing shifts */
    anew(); go(100, 500, 2000, 0); go(700, 2000, 2000, 0); go(200, 2000, 1000, 30); assert(!fires);   /* it leaves: a shift, no climb */
    anew(); go(100, 5, 14, 0); go(500, 14, 14, 0); go(100, 14, 60, 0); assert(!fires && p.most < 150);   /* barely there: not a base to climb from */
    anew(); go(100, 500, 2000, 0); go(200, 2000, 3400, 9); assert(!fires);                       /* never while it lands */
    anew(); go(140, 1500, 2000, 80); go(500, 2000, 2000, 0); go(150, 2000, 3400, 0); assert(p.moved && !fires && !tr_quiet(&p) && !tr_tap(&p));
    anew(); go(160, 1500, 2000, 5); go(500, 2000, 2000, 200); assert(p.swiped && !fires && !tr_quiet(&p));
    anew(); go(120, 1500, 2000, 5); assert(tr_tap(&p) && !tr_quiet(&p));
    anew(); go(450, 1500, 2000, 5); assert(!tr_tap(&p) && tr_quiet(&p));
    /* Teach: ten firm holds, ten pushes on landing, eight taps, six slides, six rested pushes; the two halves alike; half of each in the middle */
    tm_ask_t a; tm_new(&a); int seen[2][TM_KINDS] = { 0 }, mid[TM_KINDS] = { 0 }, px, py;
    for (a.n = 0; a.n < a.of; a.n++) { int k = tm_now(&a); assert(k > TM_NONE && k < TM_KINDS); seen[a.n / 20][k]++; tm_place(&a, &px, &py); mid[k] += px == 233 && py == 250; assert(__builtin_hypot(px - 233, py - 233) < 150 && py >= 200 && py <= 300); }
    assert(a.n == 40 && tm_now(&a) == TM_NONE); tm_place(&a, &px, &py);
    static const int WANT[TM_KINDS] = { 0, 3, 3, 10, 10, 8, 6 };
    for (int k = 1; k < TM_KINDS; k++) { assert(seen[0][k] + seen[1][k] == WANT[k] && __builtin_abs(seen[0][k] - seen[1][k]) <= 1 && __builtin_abs(2 * mid[k] - WANT[k]) <= 1); }
#define J(k, ...) tm_judge(k, &(tm_press_t){ __VA_ARGS__ })
    assert(J(TM_HOLD, .ms = 1100) == TM_OK && J(TM_HOLD, .ms = 900) == TM_AGAIN && J(TM_PUSH, .ms = 900) == TM_OK && J(TM_FIRM, .ms = 600) == TM_AGAIN && J(TM_NOW, .ms = 400) == TM_OK && J(TM_NOW, .ms = 300) == TM_AGAIN);
    assert(J(TM_TAP, .ms = 90) == TM_OK && J(TM_TAP, .ms = 900) == TM_AGAIN && J(TM_SLIDE, .ms = 90, .swiped = true) == TM_OK && J(TM_HOLD, .ms = 1100, .swiped = true) == TM_AGAIN);
    /* a push right as it lands: only once that's switched on, only then, and never from a finger that slid there */
    anew(); go(100, 500, 3000, 0); go(600, 3000, 3000, 0); assert(!fires && p.first == 3000);
    assert(!tr_rule_ok((tr_rule_t){ 80, 60, 900 }) && !tr_rule_ok((tr_rule_t){ 80, 60, -1 }) && !tr_rule_ok((tr_rule_t){ 80, 60, 6500 }) && tr_rule_set((tr_rule_t){ 80, 60, 2900 }));
    anew(); go(100, 500, 3000, 0); go(600, 3000, 3000, 0); assert(fires == 1 && p.fired_ms >= 300 && p.fired_ms <= 360);
    anew(); go(100, 500, 2500, 0); go(500, 2500, 2500, 0); go(900, 2500, 3100, 0); assert(!fires);
    anew(); now = 467; go(400, 3000, 3000, 0); assert(fires == 1 && p.fired_ms >= 490 && p.fired_ms <= 530);     /* on home the chip's first map may come this late: hard is hard then too (30 Dec 6:05 PM) */
    anew(); now = 160; go(500, 3000, 3000, 30); go(500, 3000, 3000, 60); assert(!fires);                          /* a firm swipe that starts slowly, 60 px a second: not still, no hard press (one the chip sees later than this was still just before: hp_hold) */
    anew(); now = 280; go(500, 3000, 3000, 6); assert(fires == 1);                                              /* a hard press that creeps 12 px a second: one */
    anew(); now = 280; go(500, 1500, 1600, 0); go(800, 1600, 3000, 0); assert(!fires);                          /* a light one that creeps up, later: no push */
    anew(); go(140, 1500, 3000, 80); go(500, 3000, 3000, 0); assert(!fires && p.moved);
    tr_rule_set((tr_rule_t){ 80, 60, 0 });
    /* a finger that rests on a screen: first seen 260 ms after it landed */
    pf_t f; tsig_mark_t mk; int end, ms;
#define PF(total_at, x_at) do { f = (pf_t){ 0 }; end = PF_ON; for (ms = 260; end == PF_ON && ms < 9000; ms += 15) { int v = (total_at); mk = (tsig_mark_t){ v, v / 5, 6, 0 }; end = pf_feed(&f, ms, &mk, (x_at), 200); } ms -= 15; } while (0)
    PF(2000, 200); assert(end == PF_LATE && ms >= 8000 && ms < 8020);                              /* it just rests */
    PF(2000 + (ms - 260) / 4, 200 + (ms - 260) / 180); assert(end == PF_LATE);                     /* a slow creep, to twice the signal and 43 px: never */
    PF(ms < 3300 ? 2000 : ms < 3420 ? 2000 + (ms - 3300) * 5 : 2600, ms < 3300 ? 200 : 200 + (ms - 3300) / 10); assert(end == PF_PUSHED && ms < 3440);   /* three seconds of rest, then a push */
    PF(ms < 600 ? 2000 : ms < 720 ? 2000 + (ms - 600) * 5 : 2600, ms < 600 ? 200 : 200 + (ms - 600) / 8); assert(end == PF_PUSHED && ms < 720);
    PF(ms < 400 ? 1850 : ms < 620 ? 1850 + (ms - 400) * 3 : 2510, ms < 400 ? 200 : ms < 600 ? 200 + (ms - 400) / 25 : 208); assert(end == PF_PUSHED && ms < 650 && f.p.fired && f.p.near == 1000);   /* slower than the rule's climb, the whole shift */
    PF(ms < 400 ? 1850 : ms < 620 ? 1850 + (ms - 400) * 3 : 2510, 200); assert(end == PF_LATE && f.p.most < 100);   /* no shift: never by the signal alone */
    PF(2000, ms < 500 ? 200 : 200 + (ms - 500) / 5); assert(end == PF_MOVED && ms < 830);          /* 200 px/s: a slow pull that began late */
    PF(ms < 1300 ? 2400 : ms < 1400 ? 2400 + (ms - 1300) / 4 : ms < 1900 ? 2425 : ms < 2020 ? 2425 + (ms - 1900) * 4 : 2900, ms < 1300 ? 200 : ms < 1400 ? 200 + (ms - 1300) / 5 : ms < 1900 ? 220 : 220 + (ms - 1900) / 10); assert(end == PF_PUSHED && ms > 1900);   /* a firm finger shifts 20 px in 0.1 s and hardly climbs: looked at on, and its next push pops (30 Dec 3:04 PM) */
    PF(2000, 200 + (ms - 260) / 10); assert(end == PF_MOVED);                                      /* slower still: by how far */
    PF(ms < 500 ? 2000 : 0, 200); assert(end == PF_LIFTED && ms < 540);
    PF(10, 0); assert(end == PF_UNSEEN_END && ms < 300);
    /* a finger the glass still speaks of, though it left while the chip was away (30 Dec 3:05 PM: 13 minutes) */
    tg_t g = { 0 }; int64_t us = 1000000; ANSWER = TG_FINGER; ASKED = 0;
#define TG(ms_, dn, gx) ({ bool r_ = true; for (int64_t e_ = us + (ms_) * 1000LL; us < e_; us += 10000) r_ = tg_down(&g, us, false, dn, gx, 200, ask); r_; })
    assert(TG(600, true, 100) && !ASKED);                                                       /* a touch as ever: the chip isn't asked */
    assert(TG(3000, true, 100) && ASKED >= 3 && ASKED <= 5);                                     /* it rests, not a px: asked now and then, and it's there */
    ANSWER = TG_UP; ASKED = 0; assert(!TG(900, true, 100) && g.gone); int asked = ASKED; assert(!TG(60000, true, 100) && ASKED == asked);   /* it isn't: gone, and never asked again */
    assert(TG(10, true, 131) && !g.gone); assert(!TG(10, false, 131));                           /* a new one lands */
    ANSWER = TG_UNKNOWN; assert(TG(10, true, 90) && TG(800, true, 90) && !TG(200, true, 90));    /* no word from it at all */
    TG(10, false, 90); TG(10, true, 90); tg_down(&g, us, true, false, 0, 0, NULL); us += 1500000; ANSWER = TG_UP; assert(TG(20, true, 90) && !TG(20, true, 90));   /* after a stay: at once */
    TG(10, false, 90); TG(10, true, 90); tg_down(&g, us, true, false, 0, 0, NULL); ANSWER = TG_UNKNOWN; assert(TG(90, true, 90)); ANSWER = TG_FINGER; assert(TG(3000, true, 90));   /* it's still down: the chip finds it within 90 ms */
    assert(tsig_touch((uint8_t[10]){ 6, 1, 2, 3, 0, 1, 0xAB }) == TG_FINGER && tsig_touch((uint8_t[10]){ 0, 1, 2, 3, 0, 0, 0xAB }) == TG_UP && tsig_touch((uint8_t[10]){ 6, 1, 2, 3, 0, 1, 0 }) == TG_UNKNOWN);
    /* the button: a bounce is no second mark, neither is the let-go's */
    mark_t k = { 0 }; int64_t t = 9000000; for (int i = 0; i < 6; i++) mark_edge(&k, i % 2 == 0, t + i * 700); assert(k.n == 1 && k.at == t);
    t += 900000; for (int i = 0; i < 6; i++) mark_edge(&k, i % 2, t + i * 700); assert(k.n == 1); mark_edge(&k, true, t + 300000); assert(k.n == 2 && k.at == t + 300000);
    uint8_t m[32] = { 0 }; float x, y;                                                           /* 4 x 4, low byte first */
    m[2 * 6] = 100; m[2 * 10] = 100; m[0] = 5;
    tsig_centre(m, 4, 4, false, 8, &x, &y); assert(x > 174 && x < 175 && y > 232 && y < 234);
    tsig_centre(m, 4, 4, false, 200, &x, &y); assert(x == 0 && y == 0);
    printf("ok"); return 0;
}
"""

# touch_sig.c itself against a made-up chip, on a made-up clock. 29 Dec 3:57 PM: in the third stay the chip's answer to
# "who are you" was garbage (256 x 171 lines), the presses kept so far were written with that size, 36 s of them, then a panic
CHIP_H = r"""
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
typedef struct { char version[32]; } esp_app_desc_t; static inline const esp_app_desc_t *esp_app_get_description(void) { static const esp_app_desc_t D = { "abc1234" }; return &D; }
typedef int esp_err_t; typedef int BaseType_t; typedef void *i2c_master_dev_handle_t;
typedef struct { int dev_addr_length, device_address, scl_speed_hz; } i2c_device_config_t;
enum { ESP_OK, I2C_ADDR_BIT_LEN_7 = 0, I2C_ADDR_CST9217 = 0x5A, BSP_LCD_TOUCH_RST = 1, pdPASS = 1, MALLOC_CAP_SPIRAM = 1, PSRAM_ROOM_SPARE = 0 };
typedef int portMUX_TYPE; typedef unsigned TickType_t;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) (void)(m)
#define portEXIT_CRITICAL(m) (void)(m)
#define pdMS_TO_TICKS(m) (m)
#define STORAGE_ROOT "."
void vTaskDelay(int ms); int64_t esp_timer_get_time(void); void use_log(const char *f, ...);
static inline void *board_i2c(void) { return 0; }
static inline int i2c_master_bus_add_device(void *b, i2c_device_config_t *c, i2c_master_dev_handle_t *d) { *d = (void *)1; return 0; }
static inline void i2c_master_bus_rm_device(i2c_master_dev_handle_t d) { (void)d; }
int i2c_master_transmit(void *d, const uint8_t *b, size_t n, int ms); int i2c_master_receive(void *d, uint8_t *b, size_t n, int ms);
static inline void bsp_display_lock(int m) { (void)m; } static inline void bsp_display_unlock(void) {}
void gpio_set_level(int p, int v);
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define psram_malloc_if_room(n, s) malloc(n)
static inline bool storage_ready(void) { return true; } static inline uint32_t esp_random(void) { return 7; }
static inline void vTaskDeleteWithCaps(void *t) { (void)t; }
bool buttons_mark(bool on); unsigned buttons_marks(int64_t *at); bool motion_six_on(bool on); bool motion_six(int16_t v[6]);
static inline TickType_t xTaskGetTickCount(void) { return (TickType_t)(esp_timer_get_time() / 1000); } static inline void vTaskDelayUntil(TickType_t *t, TickType_t n) { *t += n; }
int beside(void *a);
#define xTaskCreatePinnedToCoreWithCaps(f, n, s, a, p, h, c, m) (!strcmp(n, "forcesix") ? beside(a) : (f(a), pdPASS))
"""
CHIP_C = r"""
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include "touch_sig.c"
static int64_t us; static uint16_t word, now_mode = 0xD109; static int infos, bad_from, bad_to, early; static int64_t in_at; static char said[20000];
static teach_t *six; static int marking, six_on, marks; static int64_t mark_at, six_at; static int marked_stay, stays, most = 1000, tap;
bool buttons_mark(bool on) { marking = on; return true; } unsigned buttons_marks(int64_t *at) { if (marking && stays == 5 && marked_stay != 5 && us - in_at > 3700000) { marked_stay = 5; marks++; mark_at = us; } if (at) *at = mark_at; return marks; }   /* the fifth's comes after the finger left */
bool motion_six_on(bool on) { six_on = on; return true; } bool motion_six(int16_t v[6]) { for (int i = 0; i < 6; i++) v[i] = i - 3; return six_on; }
static int pcase; static int64_t back_at, pdown;
int beside(void *a) { six = a; six_at = us; return pdPASS; }
static void pass(int64_t by) { us += by; if (!six) return; if (six->six != SIX_RUN) { six->six = SIX_OFF; six = NULL; return; } for (; six_at < us; six_at += 4500) { six_t *r = &six->ring[six->n_six % SIX_N]; r->us = (uint32_t)six_at; motion_six(r->v); six->n_six++; } }
void vTaskDelay(int ms) { pass(ms * 1000); } int64_t esp_timer_get_time(void) { return us; }
void use_log(const char *f, ...) { va_list a; va_start(a, f); size_t n = strlen(said); vsnprintf(said + n, sizeof said - n, f, a); va_end(a); strcat(said, "\n"); }
void gpio_set_level(int p, int v) { now_mode = 0xD109; }
int i2c_master_transmit(void *d, const uint8_t *b, size_t n, int ms)
{
    pass(200);
    if (n == 2) { word = b[0] << 8 | b[1]; if (word == TSIG_M_DIFF) { now_mode = word; in_at = us; stays++; } if (word == TSIG_M_NORMAL) { now_mode = word; back_at = us; } if (word == TSIG_M_INFO && now_mode == 0xD109) infos++; }
    return 0;
}
int i2c_master_receive(void *d, uint8_t *b, size_t n, int ms)
{
    static int hellos; pass(1500); memset(b, 0, n);
    if (word == TSIG_R_STATE) { b[1] = ++hellos % 2 ? 0x1E : now_mode & 255; if (b[1] != 0x1E) return 0; return 0; }
    if (word == TSIG_R_INFO) {
        static const uint8_t OK[] = { 8, 0, 8, 0, 0xD2, 1, 0xD2, 1, 0x20, 0x4E, 0xCA, 0xCA }, BAD[] = { 0, 1, 171, 0, 0, 0, 0x3C, 0x4A, 1, 7, 9, 0x0F };
        memcpy(b, infos >= bad_from && infos <= bad_to ? BAD : OK, 12); b[18] = 0x17; b[19] = 0x92; return 0;
    }
    if (word == TSIG_R_MAP && pcase) {   /* a finger that was there before the chip changed over; ms since it landed (230 ms before) */
        int t = (int)((us - pdown) / 20000) * 20, v = 200, by = 0;
        if (pcase == 'x') return -1;                                        /* no answer */
        if (pcase == 'u') return 0;                                         /* the chip took it for the empty glass */
        if (pcase == 'l' && t > 450) return 0;                              /* it lifts */
        if (pcase == 'p' && t > 450) { v = 200 + (t > 600 ? 90 : (t - 450) * 90 / 150); by = (t > 600 ? 1050 : (t - 450) * 7); }   /* a push */
        if (pcase == 'm' && t > 350) by = (t - 350) * 8;                    /* it slides off, no harder */
        for (int k = 0; k < 9; k++) { int e = v * (by > 1800 ? 0 : 1800 - by) / 1800; b[2 * (27 + k)] = e & 255; b[2 * (27 + k) + 1] = e >> 8; int g = v - e, to = (pcase == 'm' ? 43 : 35) + k; b[2 * to] += g & 255; b[2 * to + 1] += g >> 8; }
        return 0;
    }
    if (word == TSIG_R_MAP) {   /* a finger 300 ms into each stay, for 3 s; the second one leaves at once */
        int t = (us - in_at) / 1000; bool on = stays < most && t > 300 && t < (six && tm_now(&s_asks) == TM_TAP ? 500 : stays == early || (stays == tap && us) ? tap ? 480 : 700 : 3300);
        for (int k = 0; k < 9 && on; k++) b[2 * (27 + k)] = marking && stays == 3 ? 20 : 90;
        if (marking && on && t > 1800 && stays != 4 && stays != 5 && marked_stay != stays) { marked_stay = stays; marks++; mark_at = us; }   /* none in the fourth */
    }
    return 0;
}
int main(int n, char **v)
{
    if (n == 2) {                          /* the crash's leftover: written over, then cut to nothing; a real run's file stays */
        tsig_tidy(); FILE *f = fopen("puffs/sig.log", "w"); for (int k = 0; k < atoi(v[1]); k++) fputc('k', f); fclose(f);
        said[0] = 0; tsig_tidy(); f = fopen("puffs/sig.log", "r"); fseek(f, 0, SEEK_END); printf("%ld|%d|%s", ftell(f), s_busy, said); return 0;
    }
    bad_from = atoi(v[1]); bad_to = atoi(v[2]); early = 2;
    if (n == 5) {                          /* a finger that rests on home: every way out, and the glass is back each time */
        static const struct { int c, why, by; } W[] = { { 'p', PF_PUSHED, 700 }, { 'h', PF_LATE, 8040 }, { 'l', PF_LIFTED, 540 }, { 'm', PF_MOVED, 540 }, { 'u', PF_UNSEEN_END, 400 }, { 'x', PF_BROKEN, 500 } };
        for (int k = 0; k < 6; k++) {
            pcase = W[k].c; us += 5000000; pdown = us - 230000; said[0] = 0;
            assert(tsig_press(230, 200, 180)); tsig_press_t p = tsig_pressing();
            if (p.why != W[k].why || p.ms > W[k].by || !p.back || s_on || s_busy || now_mode != 0xD109) { fprintf(stderr, "%c: %d at %d\n%s", pcase, p.why, p.ms, said); return 1; }
            int x = 0, y = 0;                /* (its task is over by now, 2.5 s later: the glass has its own say again) */
            assert(tsig_press_says(false, &x, &y) == -1 && !tsig_press_dead() && strstr(said, "press: "));
        }
        /* what LVGL is told: down where it was, till the glass has it again or 90 ms after the reset */
        int x = 0, y = 0; s_press_hold = true; s_press_x = 7; s_press_y = 9; s_press_end = PRESS_RUNS; s_on = false;
        assert(tsig_press_says(true, &x, &y) == 1 && x == 7 && y == 9); s_on = true; assert(tsig_press_says(false, &x, &y) == 1); s_on = false;
        s_press_end = us; us += 50000; assert(tsig_press_says(false, &x, &y) == 1); assert(tsig_press_says(true, &x, &y) == -1 && tsig_press_says(false, &x, &y) == -1);
        s_press_hold = true; s_press_end = us; us += 95000; assert(tsig_press_says(false, &x, &y) == -1 && !s_press_hold);
        /* its task is stuck: the glass comes back all the same, and once */
        s_on = s_press_hold = true; s_press_end = PRESS_RUNS; press_say(PF_ON, 0, 0, false); s_press_down = us - 7000000; us += 1500000; assert(!tsig_press_dead()); us += 200000;
        now_mode = 0xD10D; assert(tsig_press_dead() && !s_on && !s_press_hold && now_mode == 0xD109 && tsig_pressing().why == PF_BROKEN && !tsig_press_dead());
        s_busy = true; assert(!tsig_press(230, 1, 1) && !s_press_hold); s_busy = false;       /* Force has the chip: no push */
        printf("ok"); return 0;
    }
    if (n == 4) {                          /* Teach: by itself over after the 40th, back to normal; then Practice: till nobody is there */
        early = 2; assert(tsig_teach()); tsig_try_t y = tsig_trying();
        assert(y.state == TSIG_DONE && !tm_now(&y.asks) && !s_on && !s_busy && now_mode == 0xD109 && !marking && !six_on && !six && stays == 41);   /* (the second, a hold, left too soon: asked again) */
        stays = 1000; early = -1; assert(tsig_try()); y = tsig_trying(); assert(y.state == TSIG_DONE && now_mode == 0xD109 && !s_busy);
        stays = 1000; assert(tsig_teach()); y = tsig_trying(); assert(y.state == TSIG_DONE && y.asks.n == 0 && !marking && !six_on);   /* nobody there: over by itself, the record kept */
        most = 21; stays = 0; assert(tsig_teach()); y = tsig_trying(); assert(y.asks.n == 20); most = 1000; s_asks.n = 0;               /* left half way: that half is kept, and it goes on there */
        fputs(said, stderr);
        /* Practice, six presses: a click while it's down, none in the fourth, the fifth's after it left; then nobody */
        said[0] = 0; stays = marked_stay = 0; most = 7; early = -1; assert(tsig_try()); y = tsig_trying(); assert(y.state == TSIG_DONE && !marking && y.quiet == 6);
        assert(strstr(said, "force train: practice, free; 3") && strstr(said, "force train: practice, push; 5 marked in all"));
        /* a tap after the one nobody marked: a push that was missed (the fourth; the fifth lands as a tap) */
        said[0] = 0; stays = marked_stay = 0; most = 6; tap = 5; assert(tsig_try()); y = tsig_trying(); assert(y.quiet == 4 && y.marked == 1 && strstr(said, "practice, push; 8 marked in all") && !strstr(said, "free")); tap = 0;
        { done_t w = { .click = -1, .pop = 400, .wrong = true }; assert(done_what(&w) == 2); w.click = 9; assert(done_what(&w) == 1); w.click = -1; w.wrong = false; assert(!done_what(&w)); }
        /* the rule from the Mac: only in range, and all of it is there after a restart, Teach's place too */
        said[0] = 0; tsig_rule_take("90 65"); assert(tr_rule().climb == 90 && strstr(said, "force rule: took 90 65 0, was 80 60 0")); tsig_rule_take("90 65 2900"); assert(tr_rule().now == 2900);
        static const char *const NO[] = { "", "90", "40 60", "210 60", "90 20", "90 160", "-80 60", "x y", "90 65 700" };
        for (int k = 0; k < 9; k++) { said[0] = 0; tsig_rule_take(NO[k]); assert(strstr(said, "refused") && tr_rule().climb == 90 && tr_rule().shift == 65); }
        tm_new(&s_asks); s_asks.n = 9; set_write(); s_set_read = false; s_asks.n = 0; s_marked = 0; s_taught_bytes = 0; tr_rule_set((tr_rule_t){ 80, 60 });
        set_read(); assert(s_asks.n == 9 && s_marked == 9 && tr_rule().climb == 90 && tr_rule().shift == 65 && tr_rule().now == 2900 && s_taught_bytes > 1000);
        FILE *f = fopen("puffs/force.set", "w"); fputs("force2 80 60 0 31 7\\n", f); fclose(f); s_set_read = false; set_read(); assert(s_marked == 31 && !s_asks.n && tr_rule().climb == 80 && !tr_rule().now);   /* the build before wrote it */
        f = fopen("puffs/force.set", "w"); fputs("force1 9000 60 5 99", f); fclose(f); s_set_read = false; s_marked = 0; tr_rule_set((tr_rule_t){ 80, 60 });
        set_read(); assert(!s_asks.n && s_marked == 0 && tr_rule().climb == 80);
        printf("ok"); return 0;
    }
    assert(tsig_test(false));
    assert(!s_on && !s_busy && now_mode == 0xD109);
    FILE *f = fopen("puffs/sig.log", "r"); fseek(f, 0, SEEK_END); long size = ftell(f); fclose(f);
    printf("%s|%d|%ld|%s", tsig_now().state == TSIG_DONE ? "done" : "failed", stays, size, said);
    return 0;
}
"""


class TouchSignal(unittest.TestCase):
    def test_words_and_answers(self):
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d) / "t.c"
            c.write_text(PROG)
            exe = pathlib.Path(d) / "t"
            subprocess.run(["cc", "-O1", "-Wall", "-Werror", "-I", str(FW), str(c), str(FW / "touch_sig_logic.c"), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True).stdout, "ok")

    def test_one_door_and_always_back(self):
        s = (FW / "touch_sig.c").read_text()
        self.assertEqual(len(re.findall(r"i2c_master_transmit\w*\(", s)), 1)       # the one that asks tsig_may_send first
        put = s[s.index("static bool put_to("):]
        self.assertLess(put.index("tsig_may_send"), put.index("i2c_master_transmit("))
        self.assertNotRegex(s, r"i2c_master_(multi|transmit_receive|execute)")
        self.assertEqual(s.count("begin()"), 5)
        self.assertEqual(len(re.findall(r"^\s+end\(\);", s, re.M)), 5)             # each stay ends the one way
        end = s[s.index("static void end(void)"):]
        order = [end.index(w) for w in ("mode(TSIG_M_NORMAL)", "TOUCH_RST, 0", "TOUCH_RST, 1", "put16(TSIG_M_INFO)", "s_on = false")]
        self.assertEqual(order, sorted(order))
        self.assertIn("#define TSIG_MS      10000", (FW / "touch_sig_logic.h").read_text())

    def test_only_finished_maps(self):             # a third of the fast reads were half the next scan (29 Dec 2:09 PM)
        s = (FW / "touch_sig.c").read_text()
        w = s[s.index("static bool whole("):]
        w = w[:w.index("\n}\n")]
        self.assertLess(w.index("done_reading()"), w.index("get(TSIG_R_MAP"))
        self.assertIn("if (!memcmp(m, twin, bytes)) return true;", w)
        t = s[s.index("static void test_task("):]
        self.assertIn("whole(m, twin, bytes)", t)
        self.assertNotIn("get(TSIG_R_MAP", t)

    def test_a_press_let_go_too_soon_is_asked_for_again(self):   # 29 Dec: half of a run was an empty glass
        t = (FW / "touch_sig.c").read_text()
        t = t[t.index("static void test_task("):]
        a = t[t.index("if (ok && !held && !s_stop && ++again <= TRIES) {"):]
        self.assertLess(a.index("kept = kept0;"), a.index("p--;"))
        self.assertLess(t.index("say(held ? TSIG_LIFT : TSIG_AGAIN"), t.index("++again"))
        self.assertLess(t.index("    end();"), t.index("++again"))                  # back to normal first, as after every press
        self.assertIn("if (top > QUIET_MOST) { q = 0;", t)                          # not begun with a finger still there
        self.assertIn("vTaskDelay(pdMS_TO_TICKS(50));", t[:t.index("if (!begin())")])   # Get ready: before the chip changes mode

    def test_try_it(self):   # 29 Dec 3:27 PM: a push or a roll pops. Recorded presses, kept off GitHub
        import json
        if not (pathlib.Path(__file__).parent / "force_presses.json").exists():
            self.skipTest("the recorded presses aren't here")
        runs = json.loads((pathlib.Path(__file__).parent / "force_presses.json").read_text())
        self.assertEqual(len(runs), 13)
        with tempfile.TemporaryDirectory() as d:
            c, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            c.write_text(TRY)
            subprocess.run(["cc", "-O1", "-Wall", "-Werror", "-I", str(FW), str(c), str(FW / "touch_sig_logic.c"), "-lm", "-o", str(exe)], check=True)
            for kind, reads in runs:
                out = subprocess.run([str(exe)], input="\n".join(" ".join(map(str, r)) for r in reads), capture_output=True, text=True, check=True).stdout.split()
                fired, at, most, moved, quiet = map(int, out)
                self.assertFalse(moved, kind)
                self.assertEqual((fired, quiet), (1, 0) if kind in ("harder", "harder2", "roll") else (0, 1), (kind, out))   # (hard from the start is a hold)
            # 29 Dec 6:34 PM: 23 presses, marked with the lower button, what the rule was made from; then 5:44 PM's ("-plain": no click)
            pops = {}
            for part in (pathlib.Path(__file__).parent / "force_presses_29dec.txt").read_text().split("press ")[1:]:
                kind, _, reads = part.partition("\n")
                fired, at, *_ = map(int, subprocess.run([str(exe)], input=reads, capture_output=True, text=True, check=True).stdout.split())
                pops.setdefault(kind, []).append(fired)
            self.assertEqual({k: (sum(v), len(v)) for k, v in pops.items() if not k.startswith("roll")},
                             {"push": (10, 10), "hold": (0, 10), "click": (0, 3), "push-plain": (1, 5), "hold-plain": (0, 9)})
            m = subprocess.run([str(exe), "made"], capture_output=True, text=True)
            self.assertEqual(m.stdout, "ok", m.stderr)
        s = (FW / "touch_sig.c").read_text()
        t = s[s.index("static void try_task("):s.index("// ------------------------------------------------------------------ Teach: each press")]
        self.assertIn("while (ok && !leave && !over())", t)                          # 10 s at most a stay ...
        self.assertIn("if (!down && t - s_t0 > TRY_RENEW_MS * 1000LL) break;", t)    # ... renewed with nobody there
        self.assertLess(t.index("whole(m, twin, bytes)"), t.index("tr_push("))
        self.assertIn("TSIG_TRY_IDLE_MS * 1000LL) { leave = true;", t)
        self.assertNotIn("fopen", t)
        self.assertLess(t.index("if (up >= UP_READS) {"), t.index("done_save(&last);"))      # written with no finger there
        self.assertEqual((FW / "sync.c").read_text().count('"train.log"'), 2)
        self.assertIn("tsig_tidy();", (FW / "main.c").read_text())

    def test_a_garbled_answer_never_sizes_the_maps(self):
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            (d / "puffs").mkdir()
            (d / "chip.h").write_text(CHIP_H)
            for h in ("board.h", "bsp/esp-bsp.h", "driver/gpio.h", "esp_heap_caps.h", "esp_app_desc.h", "esp_timer.h", "freertos/FreeRTOS.h", "freertos/task.h", "psram_top.h",
                      "storage.h", "use_log.h", "buttons.h", "motion.h", "ui_fps.h"):
                (d / h).parent.mkdir(exist_ok=True)
                (d / h).write_text('#include "chip.h"\n')
            for h in ("touch_sig.c", "touch_sig.h", "touch_sig_logic.h", "push_motion.h"):   # (beside the made-up headers, not the real ones)
                (d / h).write_text((FW / h).read_text())
            (d / "t.c").write_text(CHIP_C)
            subprocess.run(["cc", "-g", "-O1", "-fsanitize=address,undefined", "-I", str(d), str(d / "t.c"), str(FW / "touch_sig_logic.c"), str(FW / "push_motion.c"), "-lm", "-o", str(d / "t")], check=True)
            def run(a, b):
                r = subprocess.run([str(d / "t"), str(a), str(b)], cwd=d, capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stderr[-700:])
                return r.stdout.split("|", 3)
            for n, left, says in ((3000000, 0, "2929 KB: written over and emptied"), (300000, 300000, "292 KB")):
                out = subprocess.run([str(d / "t"), str(n)], cwd=d, capture_output=True, text=True, check=True).stdout.strip()
                self.assertEqual(out, f"{left}|0|touch signal: the last run's file, {says}")
            r = subprocess.run([str(d / "t"), "0", "0", "teach"], cwd=d, capture_output=True, text=True, timeout=60)
            self.assertEqual((r.returncode, r.stdout), (0, "ok"), r.stderr[-700:])
            self.assertLess(max(map(len, r.stderr.split("\n"))), 145)         # use_log cuts at 160
            rec = (d / "puffs" / "teach.log").read_text().split("\n")
            self.assertLess(sum(map(len, rec)), 900 * 1024)
            sys.path.insert(0, str(FW.parents[1] / "companion"))
            import puffs_forcefit
            kept = [puffs_forcefit.parse(x) for x in (d / "puffs" / "train.log").read_text().splitlines()]
            self.assertTrue(all(kept), kept)                          # the Mac reads every line
            what = [p["what"] for p in kept if p["where"] == "round"]
            self.assertEqual({w: what.count(w) for w in set(what)}, {"push": 5, "firmpush": 4, "hold": 15, "now": 15, "tap": 12, "slide": 9, "again": 1})   # a round and a half
            whole = [p for f in sorted((d / "puffs" / "maps").glob("map-*.bin")) for p in puffs_forcefit.maps(f)]       # every press, its line and its maps
            self.assertEqual([(p["at"], p["where"], p["what"], p["ms"], p["pop"]) for p in whole], [(p["at"], p["where"], p["what"], p["ms"], p["pop"]) for p in kept if p["reads"]])
            self.assertTrue(all(len(p["reads"]) >= 10 and p["tx"] == p["rx"] == 8 and p["reads"][0][1][27] in (20, 90) and sum(v != 0 for v in p["reads"][0][1]) == 9 for p in whole))
            self.assertTrue(all(len(p["reads"]) <= 256 for p in whole if p["where"] == "practice"))
            self.assertEqual((d / "puffs" / "maps" / "maps.at").read_text(), "1\n")                   # over 1 MB: the next file
            self.assertLess((d / "puffs" / "maps" / "map-00000.bin").stat().st_size, 1100 * 1024)
            self.assertEqual([(p["what"], p["click"] > p["ms"]) for p in kept if p["where"] == "practice"],
                             [("push", False)] * 3 + [("free", False), ("push", True), ("push", False)] + [("push", False)] * 4)
            one = "\n".join(rec).split("press ")[2].split("\n")
            g, m = [[int(x.split()[1]) for x in one if x.startswith(c)] for c in "gm"]
            self.assertTrue(g[0] == 0 and g == sorted(g) and len(g) > 150 and m == sorted(m) and -5000 <= m[0] < -2000 and m[-1] >= g[-1], (g[:3], m[:3], m[-1], g[-1]))
            self.assertGreater(len(m) / ((m[-1] - m[0]) / 10000), 200)
            (d / "puffs" / "train.log").unlink()
            r = subprocess.run([str(d / "t"), "0", "0", "press", "all"], cwd=d, capture_output=True, text=True, timeout=60)
            self.assertEqual((r.returncode, r.stdout), (0, "ok"), r.stderr[-900:])
            kept = [puffs_forcefit.parse(x) for x in (d / "puffs" / "train.log").read_text().splitlines()]
            self.assertEqual([(p["where"], p["what"]) for p in kept], [("home", "opened"), ("home", "none"), ("home", "none"), ("home", "moved")])       # nobody said: a push that opened it; and a drag is kept as one, to learn from
            home = [p for f in sorted((d / "puffs" / "maps").glob("map-*.bin")) for p in puffs_forcefit.maps(f) if p["where"] == "home"]
            self.assertEqual([(p["what"], p["ms"]) for p in home], [(p["what"], p["ms"]) for p in kept])            # ... and every one's maps, the last 4 s
            self.assertTrue(all(b[0] > a[0] for p in home for a, b in zip(p["reads"], p["reads"][1:])))
            state, stays, size, said = run(0, 0)
            self.assertEqual((state, "asked for again" in said), ("done", True), said)
            full = int(size)
            for a, b in ((5, 5), (5, 6)):                                  # garbled once or twice: asked again, and on it goes
                state, _, size, said = run(a, b)
                self.assertEqual((state, "garbage for an answer" in said), ("done", True), (a, said))
                self.assertLess(abs(int(size) - full), full // 4)
            for a in range(1, 9):                                          # garbled for good, from any point: it ends, back to normal
                state, _, size, said = run(a, 9999)
                self.assertEqual((state, "reads saved" in said), ("failed", True), (a, said))
                self.assertLess(int(size), full * 2, a)

    def test_in_the_build(self):
        r = lambda n: (FW / n).read_text()  # noqa: E731
        self.assertIn('"touch_sig.c" "touch_sig_logic.c"', r("CMakeLists.txt"))
        self.assertIn("tg_down(&there, esp_timer_get_time(), false,", r("ui_fps.c"))     # a finger that left meanwhile isn't down for good
        self.assertIn("if (tsig_on())", r("ui_fps.c"))                             # the glass isn't asked for a touch meanwhile
        self.assertIn('"sigprobe"', r("nav.c"))
        self.assertIn('"sig.log"', r("sync.c"))
        app = r("force_app.c")
        self.assertIn("tsig_stop();", app[app.index("void forceapp_hidden(void)"):])


if __name__ == "__main__":
    unittest.main()
