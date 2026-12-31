"""Drawings (owner, 21 Dec 7:07 PM: "I want you to draw XYZ, and then it draws XYZ as like in the same style as a video
card, and then if I click on it, it occupies the full screen ... keep file size quite low"; 7:20 PM: "Too precious.
Just use the simple loading icon"). Puffs asks OpenAI's image API itself with the kept key. The decisions
(draw_logic.c) run here as compiled C: the request, the streamed base64, retries, the card, the shrink, the GPT tool.
The hooks are checked in the sources: buffers taken once, the task in PSRAM, the key and the subject kept out of logs."""
import base64
import json
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
FW = HERE.parents[1] / "firmware" / "main"
read = lambda n: (FW / n).read_text()
sys.path.insert(0, str(HERE))
from test_mac_off_calls import leaks, log_calls  # noqa: E402  (the same no-key check as the calls')

JPEG = bytes([0xFF, 0xD8]) + bytes(range(256)) * 3 + bytes([0xFF, 0xD9])
B64 = base64.b64encode(JPEG).decode()
ANSWER = json.dumps({"created": 1, "background": "opaque", "data": [{"b64_json": B64}], "output_format": "jpeg",
                     "usage": {"input_tokens": 9}})
SLASHED = ANSWER.replace("/", "\\/")      # JSON may escape the slash
assert "\\/" in SLASHED

PROG = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "draw_logic.h"
static const char *ANSWER = %(answer)s, *SLASHED = %(slashed)s;
static const int JPEG_N = %(jpeg_n)d;
/* the sink: a file on the SD card on Puffs; here a buffer that takes up to `room` bytes, then says it couldn't write */
typedef struct { uint8_t *to; size_t n, room; int calls; } file_t;
static bool sink(void *ctx, const uint8_t *p, size_t n) {
    file_t *f = ctx;
    f->calls++;
    if (f->n + n > f->room) return false;
    memcpy(f->to + f->n, p, n); f->n += n; return true;
}
static const char *why;
static int scan_into(const char *json, size_t step, size_t room, uint8_t *to, size_t bufn, int *calls) {
    uint8_t buf[DRAW_OUT_BUF]; file_t f = { to, 0, room, 0 };
    assert(bufn <= sizeof(buf));
    draw_scan_t s; draw_scan_init(&s, buf, bufn, sink, &f);
    for (size_t i = 0, n = strlen(json); i < n; i += step) draw_scan_feed(&s, json + i, n - i < step ? n - i : step);
    bool ok = draw_scan_done(&s);
    why = draw_scan_why(&s, false);
    if (calls) *calls = f.calls;
    if (ok) assert(f.n == s.n);   /* every byte reached the file */
    return ok ? (int)s.n : s.wfail ? -3 : s.bad ? -2 : -1;
}
static int scan(const char *json, size_t step, size_t room, uint8_t *to) { return scan_into(json, step, room, to, DRAW_OUT_BUF, NULL); }
int main(void) {
    char b[DRAW_BODY_MAX], l[256], c[DRAW_SUBJECT_MAX + 1];
    /* the request: OpenAI's parameters, the prefix, the subject escaped */
    int n = draw_body(b, sizeof(b), "a red \"dragon\" \\ friend");
    assert(n > 0 && (size_t)n == strlen(b));
    assert(strstr(b, "\"model\":\"gpt-image-2.6-flare\"") && strstr(b, "\"size\":\"1024x1024\"") && strstr(b, "\"quality\":\"low\""));
    assert(strstr(b, "\"output_format\":\"jpeg\"") && strstr(b, "\"output_compression\":40") && strstr(b, "\"n\":1") &&
           strstr(b, "\"complexity\":\"low\"") && strstr(b, "\"moderation\":\"auto\"") && !strstr(b, "\"stream\""));
    assert(strstr(b, "\"prompt\":\"Simple, bright children's-book illustration, one clear subject: a red \\\"dragon\\\" \\\\ friend\""));
    assert(!strstr(b, "response_format"));                     /* not for GPT image models: they always send base64 */
    assert(draw_body(b, sizeof(b), "") < 0 && draw_body(b, sizeof(b), "   ") < 0 && draw_body(b, sizeof(b), NULL) < 0);
    assert(draw_body(b, 40, "a cat") < 0);                     /* no room: nothing half-written is sent */
    static char big[1000]; memset(big, 'x', 999);
    assert(draw_body(b, sizeof(b), big) > 0 && strlen(b) < DRAW_BODY_MAX);
    assert(draw_subject_clean(c, sizeof(c), big) && strlen(c) == DRAW_SUBJECT_MAX);
    char wide[400] = ""; for (int i = 0; i < 100; i++) strcat(wide, "\xc3\xa9");   /* e-acute, 2 bytes each */
    assert(draw_subject_clean(c, sizeof(c), wide) && strlen(c) %% 2 == 0);        /* never through a character */
    assert(draw_subject_clean(c, sizeof(c), "  a\ncat \t ") && !strcmp(c, "a cat"));
    /* the log line: 40 characters at most, then "..." */
    draw_log_subject(l, sizeof(l), big);
    assert(strlen(l) == DRAW_LOG_CHARS + 3 && !strcmp(l + DRAW_LOG_CHARS, "..."));
    draw_log_subject(l, sizeof(l), "a cat"); assert(!strcmp(l, "a cat"));
    draw_log_subject(l, sizeof(l), wide); assert(strlen(l) == 2 * DRAW_LOG_CHARS + 3);
    draw_log_subject(l, sizeof(l), "a\nb"); assert(!strcmp(l, "a b"));
    /* the answer, streamed in any pieces straight into the JPEG buffer */
    static uint8_t out[DRAW_RAM_MAX];
    size_t steps[] = { 1, 2, 3, 7, 64, 2048, 100000 };
    for (int i = 0; i < 7; i++) {
        memset(out, 0, sizeof(out));
        assert(scan(ANSWER, steps[i], sizeof(out), out) == JPEG_N);
        assert(out[0] == 0xFF && out[1] == 0xD8 && out[2] == 0 && out[3] == 1 && out[JPEG_N - 1] == 0xD9);
        assert(scan(SLASHED, steps[i], sizeof(out), out) == JPEG_N);
    }
    /* through a small out buffer: flushed each time it fills, the rest at the end; any size fits */
    int calls = 0;
    memset(out, 0, sizeof(out));
    assert(scan_into(ANSWER, 3, sizeof(out), out, 7, &calls) == JPEG_N && calls == (JPEG_N + 6) / 7);
    assert(out[0] == 0xFF && out[1] == 0xD8 && out[JPEG_N - 2] == 0xFF && out[JPEG_N - 1] == 0xD9);
    assert(scan_into(ANSWER, 64, sizeof(out), out, 2, &calls) == JPEG_N && calls == JPEG_N / 2);
    assert(DRAW_OUT_BUF <= 8192);                                                  /* a few KB, never the whole JPEG */
    assert(scan(ANSWER, 5, JPEG_N - 1, out) == -3 && !strcmp(why, ", couldn't write it"));   /* the write failed */
    assert(scan_into(ANSWER, 5, 10, out, 4, NULL) == -3);                          /* failed mid-way, not just at the end */
    assert(scan("{\"data\":[{\"b64_json\":null}]}", 3, sizeof(out), out) == -2 && !strcmp(why, ", not a picture"));
    assert(scan("{\"data\":[{\"b64_json\":\"ab$c\"}]}", 3, sizeof(out), out) == -2);
    assert(scan("{\"data\":[{\"url\":\"x\"}]}", 3, sizeof(out), out) == -1 && !strcmp(why, ", no picture in the answer"));
    assert(scan("{\"data\":[{\"b64_json\":\"/9j/", 3, sizeof(out), out) == -1);      /* cut off */
    assert(scan("{\"data\":[{\"b64_json\":\"QUJD\"}]}", 3, sizeof(out), out) == -1 && !strcmp(why, ", not a picture")); /* not a JPEG */
    { draw_scan_t s; uint8_t b[8]; file_t f = { out, 0, 99, 0 }; draw_scan_init(&s, b, 8, sink, &f);
      draw_scan_feed(&s, "{\"b64_json\":\"/9j/", 16); assert(!draw_scan_done(&s) && !strcmp(draw_scan_why(&s, true), ", cut off")); }
    /* the first bytes and output_format, for the use log (22 Dec 7:51 AM: one past 192 KB a minute after 78 KB) */
    { draw_scan_t s; uint8_t b[16]; file_t f = { out, 0, 99, 0 }; draw_scan_init(&s, b, 16, sink, &f);
      const char *png = "{\"b64_json\":\"iVBORw0KGgo=\"}";
      draw_scan_feed(&s, png, strlen(png)); assert(!draw_scan_done(&s));
      assert(!strcmp(draw_magic(&s), "PNG") && s.head[0] == 0x89 && s.head[3] == 'G' && !strcmp(draw_scan_why(&s, false), ", a PNG, not a JPEG")); }
    { draw_scan_t s; uint8_t b[16]; file_t f = { out, 0, sizeof(out), 0 }; draw_scan_init(&s, b, 16, sink, &f);
      draw_scan_feed(&s, ANSWER, strlen(ANSWER)); assert(draw_scan_done(&s) && !strcmp(draw_magic(&s), "JPEG")); }
    for (int i = 0; i < 7; i++) {
        draw_fmt_t fm = { 0 };
        for (size_t j = 0, n = strlen(ANSWER); j < n; j += steps[i]) draw_fmt_feed(&fm, ANSWER + j, n - j < steps[i] ? n - j : steps[i]);
        assert(!strcmp(fm.v, "jpeg"));
    }
    { draw_fmt_t fm = { 0 }; const char *j = "{\"output_format\":\"png\"}"; draw_fmt_feed(&fm, j, strlen(j)); assert(!strcmp(fm.v, "png")); }
    { draw_fmt_t fm = { 0 }; const char *j = "{\"data\":[]}"; draw_fmt_feed(&fm, j, strlen(j)); assert(!fm.v[0]); }
    assert(scan("{\"note\":\"\\\"b64_json\\\" here\",\"data\":[{\"b64_json\":\"\"}]}", 2, sizeof(out), out) == -1);
    /* what an answer means: a drop or a 5xx once more, never twice; a 4xx never again */
    assert(draw_outcome(200, false, true, 0, NULL) == DRAW_OK);
    assert(draw_outcome(0, true, false, 0, NULL) == DRAW_RETRY && draw_outcome(0, true, false, 1, NULL) == DRAW_FAIL);
    assert(draw_outcome(200, false, false, 0, NULL) == DRAW_FAIL);                   /* cut off mid-picture: maybe paid */
    assert(draw_outcome(0, false, false, 0, NULL) == DRAW_FAIL);                     /* sent, then no answer: maybe paid */
    assert(draw_outcome(500, false, false, 0, "") == DRAW_RETRY && draw_outcome(503, false, false, 1, "") == DRAW_FAIL);
    assert(draw_outcome(400, false, false, 0, "{\"error\":{\"code\":\"bad_size\"}}") == DRAW_FAIL);
    assert(draw_outcome(400, false, false, 0, "{\"error\":{\"code\":\"moderation_blocked\"}}") == DRAW_REFUSED);
    assert(draw_outcome(400, false, false, 0, "{\"error\":{\"code\":\"content_policy_violation\"}}") == DRAW_REFUSED);
    assert(draw_outcome(401, false, false, 0, "") == DRAW_NOKEY);
    assert(draw_outcome(429, false, false, 0, "") == DRAW_FAIL && draw_outcome(404, false, false, 0, NULL) == DRAW_FAIL);
    assert(draw_outcome(200, false, false, 0, "") == DRAW_FAIL);                     /* whole, but no picture in it */
    for (int st = 400; st < 500; st++) for (int a = 0; a < 2; a++) assert(draw_outcome(st, false, false, a, "") != DRAW_RETRY);
    assert(!strcmp(draw_fail_text(DRAW_FAIL), "Couldn't draw that, tap to try again"));
    assert(strstr(draw_fail_text(DRAW_REFUSED), "won't draw") && !strstr(draw_fail_text(DRAW_REFUSED), "try again"));
    /* the card */
    dact_t a;
    assert(draw_card_next(DC_NONE, DE_START, &a) == DC_LOADING && a == DA_DRAW);
    assert(draw_card_next(DC_LOADING, DE_TAP, &a) == DC_LOADING && a == DA_NONE);       /* loading: a tap does nothing */
    assert(draw_card_next(DC_LOADING, DE_PICTURE, &a) == DC_PICTURE && a == DA_NONE);
    assert(draw_card_next(DC_PICTURE, DE_TAP, &a) == DC_PICTURE && a == DA_OPEN);
    assert(draw_card_next(DC_LOADING, DE_FAIL, &a) == DC_FAILED && a == DA_NONE);
    assert(draw_card_next(DC_FAILED, DE_TAP, &a) == DC_LOADING && a == DA_DRAW);        /* tap to try again */
    assert(draw_card_next(DC_LOADING, DE_REFUSED, &a) == DC_REFUSED);
    assert(draw_card_next(DC_REFUSED, DE_TAP, &a) == DC_REFUSED && a == DA_NONE);       /* refused stays refused */
    assert(draw_card_next(DC_PICTURE, DE_FAIL, &a) == DC_PICTURE && draw_card_next(DC_PICTURE, DE_START, &a) == DC_PICTURE);
    /* smaller, row by row: 1024 -> 352 and 464, colours kept, every row and column written */
    int sides[] = { 352, 464 };
    for (int k = 0; k < 2; k++) {
        int d = sides[k];
        uint32_t *acc = malloc(d * 4 * sizeof(uint32_t)); uint16_t *px = malloc(d * d * 2); uint8_t *row = malloc(1024 * 3);
        memset(px, 0xAB, d * d * 2);
        draw_shrink_t s; draw_shrink_init(&s, 1024, 1024, d, acc, px, d);
        for (int y = 0; y < 1024; y++) {
            for (int x = 0; x < 1024; x++) { row[3 * x] = 0xF8; row[3 * x + 1] = x < 512 ? 0 : 0xFC; row[3 * x + 2] = y < 512 ? 0 : 0xF8; }
            assert(!draw_shrink_done(&s)); draw_shrink_row(&s, row);
        }
        assert(draw_shrink_done(&s));
        assert(px[0] == 0xF800 && px[d - 1] == (0xF800 | 0x07E0) && px[(d - 1) * d] == (0xF800 | 0x001F) && px[d * d - 1] == 0xFFFF);
        for (int i = 0; i < d * d; i++) assert(px[i] != 0xABAB);
        free(acc); free(px); free(row);
    }
    /* the GPT tool: its call, and the two events back */
    assert(draw_is_tool_call("response.event", "response.output_item.done", "function_call", "draw"));
    assert(!draw_is_tool_call("response.event", "response.output_item.added", "function_call", "draw"));
    assert(!draw_is_tool_call("response.event", "response.output_item.done", "function_call", "lookup"));
    assert(!draw_is_tool_call(NULL, "response.output_item.done", "function_call", "draw"));
    char o[320];
    assert(draw_tool_output(o, sizeof(o), "call_AbC-12", true));
    assert(strstr(o, "\"type\":\"response.item.create\"") && strstr(o, "\"type\":\"function_call_output\"") && strstr(o, "\"call_id\":\"call_AbC-12\""));
    assert(!draw_tool_output(o, sizeof(o), "call\"x", true) && !draw_tool_output(o, sizeof(o), "", true) && !draw_tool_output(o, sizeof(o), NULL, true));
    assert(!draw_tool_output(o, 40, "call_1", true));
    assert(draw_tool_output(o, sizeof(o), "c", false) && strstr(o, draw_tool_reply(false)));
    puts("ok");
    return 0;
}
'''


def cstr(s):
    return json.dumps(s)   # a JSON string is a valid C string literal for this ASCII


class Logic(unittest.TestCase):
    def test_decisions(self):
        prog = PROG % {"answer": cstr(ANSWER), "slashed": cstr(SLASHED), "jpeg_n": len(JPEG)}
        with tempfile.TemporaryDirectory() as d:
            src, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            src.write_text(prog)
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", f"-I{FW}", str(src), str(FW / "draw_logic.c"), "-o", str(exe)],
                           check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip(), "ok")

    def test_tool_json_is_json(self):
        h = read("draw_logic.h")
        m = re.search(r"#define DRAW_TOOL_JSON \\\n((?:\s*\".*\"\s*\\?\n)+)", h)
        tool = json.loads("".join(json.loads(x) for x in re.findall(r'"(?:[^"\\]|\\.)*"', m.group(1))))
        self.assertEqual(tool["type"], "function")
        self.assertEqual(tool["name"], "draw")
        self.assertEqual(tool["parameters"]["required"], ["subject", "animated", "change"])   # strict: all of them (animated: 23 Dec)
        self.assertFalse(tool["parameters"]["additionalProperties"])


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class SeenAtOnce(unittest.TestCase):
    def test_card_goes_in_during_a_call(self):   # 21 Dec 8:14 and 8:16 PM: no loading card until the call ended
        n = read("nav.c")
        cm = body(n, "static bool card_make(const char *id, const char *title, const char *sub, const char *when, bool focus, bool drawing)")
        # a drawing never waits for a turn (22 Dec 1:29 PM): in a call Puffs' turn ends first (drawing_turn_end)
        self.assertIn("if (drawing) drawing_turn_end();\n    else if (s_turn != TURN_NONE || (s_live && s_live_shown < s_live_len)) { bsp_display_unlock(); return false; }", cm)
        self.assertIn("s_turn = TURN_NONE;", body(n, "static void drawing_turn_end(void)"))
        self.assertIn("if (focus || drawing || !sheet_open(SHEET_CHAT)) scroll_newest();", cm)   # a drawing: in view as it starts
        self.assertIn("return card_make(id, subject, \"\", when, false, true);", body(n, "bool nav_chat_drawing(const char *id, const char *subject, const char *when)"))

    def test_full_screen_is_the_picture_alone(self):   # owner, 21 Dec 8:16 PM: no description, no x; tap or swipe up
        c = read("cam_alert.c")
        self.assertNotIn("LV_SYMBOL_CLOSE", c)
        self.assertNotIn("close_cb", c)
        done = body(c, "static void open_done_cb(lv_anim_t *a)")
        self.assertIn("if (!s_still_only) {", done)
        self.assertIn("ui_sheet_pull_add(&PLAYER_PULL);", c)   # the swipe up, as a camera's
        self.assertIn("leave(false);", body(c, "static void tap_cb(lv_event_t *e)"))

    def test_one_decoded_drawing_before_full_screen(self):   # 8:16 PM: no room to open it after a call
        o = body(read("draw.c"), "static int full_show(uint32_t seq, bool reveal)")
        self.assertLess(o.index("nav_chat_drawing_drop_all();"), o.index("full_px(&side);"))


ASK = "static int ask(uint32_t seq, const char *key, int body_n, bool anim, const edit_t *ed, bool *unsent, bool *got, int *bytes)"


class Memory(unittest.TestCase):
    def test_no_jpeg_buffer_kept(self):   # 22 Dec: PSRAM fell to 95 KB in a call with a drawing; the kept 192 KB goes
        d, h = read("draw.c"), read("draw_logic.h")
        for gone in ("s_jpg", "DRAW_JPEG_MAX", "static bool buffers(void)", "jpeg_for(", "sd_save("):
            self.assertNotIn(gone, d)
        self.assertNotIn("DRAW_JPEG_MAX", h)
        self.assertIn("#define DRAW_OUT_BUF     4096", h)
        # the card's picture is taken when shown and freed when its card drops it, as a camera still's
        s = body(d, "static void show_card_picture(uint32_t seq)")
        self.assertIn("if (!card_pic_alloc(&m, r)) { noroom(seq, r, false); return; }", s)
        self.assertIn("card_pic_set(&m);", s)
        self.assertIn("bool took = had && nav_chat_drawing_bind(id, &m);", d)
        self.assertIn("media_pic_free(&m);   // its card is gone: given back (empty if bound)", d)
        n = read("nav.c")
        drop = body(n, "static void camcard_drop_px(int k)")
        self.assertIn("media_pic_free(&s_camcards[k].pic);", drop)
        self.assertNotIn("drawing) media_pic_free", drop)
        # off the glass: kept for scrolling back only within DRAW_PIC_KEEP and PSRAM's floor (test_drawing_scroll_back.py)
        self.assertIn("for (int k = 0; k < CAMCARDS; k++) if (drop >> k & 1u) {\n            camcard_drop_px(k);", body(n, "bool nav_chat_drawing_look(char *want, size_t n)"))
        # streamed: the answer is never held whole, only CHUNK bytes at a time
        self.assertIn("#define CHUNK    2048", d)
        self.assertIn("draw_scan_feed(&d->sc, s_chunk, d->k);", body(d, "static bool dl_more(dl_t *d)"))

    def test_own_task_in_psram(self):
        d = read("draw.c")
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(draw_task, "draw", DRAW_STACK, NULL, DRAW_TASK_PRIO, NULL, DRAW_TASK_CORE, MALLOC_CAP_SPIRAM)', d)
        self.assertIn("vTaskDeleteWithCaps(NULL);", body(d, "static void draw_task(void *arg)"))

    def test_scaled_with_the_camera_decoder(self):
        c = read("camplay.c")
        f = body(c, "static bool decode_crop(const uint8_t *in, int len, uint16_t *px, int side, int rows, draw_row_fn put, void *ctx)")
        self.assertIn("xSemaphoreTake(s_dec_mu, portMAX_DELAY);", f)   # the one decoder, one at a time
        self.assertIn("draw_shrink_row(&sh,", f)
        self.assertIn("cfg.block_enable = true;", f)
        self.assertIn("#define SHRINK_ACC_N (CAM_ALERT_PX * 4)", c)   # (from the heap since 27 Dec: test_mem_batch1)
        d = read("draw.c")
        self.assertIn("camplay_decode_rows(jpg, jn, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, put_row, &c)", d)   # row by row into the parts
        self.assertIn("camplay_decode_scaled(jpg, jn, px, side)", d)


class Logs(unittest.TestCase):
    FILES = ("draw.c", "draw_logic.c", "camplay.c", "cam_alert.c", "talk.c", "live.c")

    def test_no_key_in_a_log(self):
        for f in self.FILES:
            self.assertEqual(leaks(read(f)), [], f)

    def test_subject_only_cut_short(self):
        for f in ("draw.c", "live.c", "talk.c"):
            for fn, args in log_calls(read(f)):
                self.assertNotRegex(args, r"\b(subject|s_body|dr|draw)\b(?!_)", f"{f}: {fn}({args.strip()[:80]})")
        d = read("draw.c")
        self.assertIn("draw_log_subject(said, sizeof(said), subject);", d)
        self.assertNotIn("s_chunk", "".join(a for _, a in log_calls(d)))   # an error's body is never logged

    def test_key_zeroed(self):
        d = read("draw.c")
        self.assertIn("static EXT_RAM_BSS_ATTR char s_chunk[CHUNK + 1], s_body[DRAW_EDIT_BODY_MAX], s_key[KIT_KEY_MAX + 1];", d)
        one = body(d, "static void draw_one(uint32_t seq)")
        self.assertLess(one.index("status = ask(seq, s_key, body_n"), one.index("memset(s_key, 0, sizeof(s_key));"))
        self.assertIn("live_openai_post(ed ? DRAW_EDIT_URL : DRAW_URL, key, DRAW_READ_MS)", d)   # the calls' own client: bundle, no redirects
        self.assertIn("return openai_client(url, key, timeout_ms);", read("live.c"))


class Hooks(unittest.TestCase):
    def test_retry_once(self):
        one = body(read("draw.c"), "static void draw_one(uint32_t seq)")
        self.assertIn("for (int attempt = 0; attempt < 2 && !cancelled(seq); attempt++) {", one)   # (a replaced one isn't)
        self.assertIn("if (o != DRAW_RETRY || cancelled(seq)) break;", one)

    def test_awake_while_drawing(self):
        m = read("main.c")
        self.assertIn("if (draw_busy()) { screen_wake(); return; }", body(m, "static void screen_maybe_sleep(bool busy)"))
        self.assertIn("cam_alert_tick();\n        STAGE(\"draw\");\n        draw_tick();", m)
        solo = body(read("live.c"), "static bool carry_on(const char *sid, const char *key, int64_t began, int64_t talk_at, int most_ms, bool carry, const char *end)")   # (run_solo's loop)
        self.assertIn("if (draw_busy()) heard = now_ms();", solo)   # a call's quiet minute waits for the picture
        self.assertLess(solo.index("if (draw_busy()) heard = now_ms();"), solo.index("live_solo_check(now_ms(), began, heard"))

    def test_triggers(self):
        lv = read("live.c")
        solo = body(lv, "static bool run_solo(const char *offer, int64_t began)")
        tools = body(lv, "static bool puffs_tools(cJSON *rs, const char *hint)")
        self.assertIn("{ DRAW_TOOL_JSON, LT_WEATHER_JSON, LT_MUSIC_JSON, LT_SHOW_TEXT_JSON, LT_SHOW_PLACE_JSON,", tools)
        self.assertLess(solo.index("puffs_tools("), solo.index("body = cJSON_PrintUnformatted(req);"))
        self.assertIn("live_rtc_send(DRAW_TOOL_CONTINUE);", body(lv, "static bool carry_on(const char *sid, const char *key, int64_t began, int64_t talk_at, int most_ms, bool carry, const char *end)"))
        ev = body(lv, "static void on_event(const char *json, size_t n)")
        self.assertLess(ev.index("on_tool(t);"), ev.index("if (!on_puffs()) return;"))   # Mac or no Mac
        self.assertIn('const char *draw = cJSON_GetStringValue(cJSON_GetObjectItem(j, "draw"));', body(lv, "static void on_frame("))
        self.assertIn('const char *dr = cJSON_GetStringValue(cJSON_GetObjectItem(r, "draw"));', read("talk.c"))
        self.assertIn('"draw.c" "draw_logic.c"', read("CMakeLists.txt"))

    def test_one_card_one_player(self):
        n = read("nav.c")
        self.assertIn("static bool card_make(const char *id, const char *title, const char *sub, const char *when, bool focus, bool drawing)", n)
        self.assertIn("return card_make(id, title, sub, when, focus, false);", n)
        self.assertIn("return card_make(id, subject, \"\", when, false, true);", n)
        self.assertIn("lv_obj_t *spin = lv_spinner_create(c);", n)   # the plain loading spinner, in the bubble
        self.assertIn("draw_card_tap(s_camcards[k].id)", body(n, "static void camcard_tap_cb(lv_event_t *e)"))
        c = read("cam_alert.c")
        self.assertIn("s_clip_wait = !s_still_only || s_clip_id[0];", c)   # a drawing has no clip, unless it's animated (test_drawing_anim)
        self.assertIn("lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);", c)   # no x now (owner, 21 Dec 8:16 PM)
        self.assertIn("if (d == LV_DIR_BOTTOM) leave(false);", c)   # a swipe down closes it
        self.assertIn("cam_alert_picture(id, subject, px, side);", read("draw.c"))



class StopsAtThePicturesEnd(unittest.TestCase):
    """22 Dec 8:20 AM: answers of 1.9 and 3.0 MB for 98 and 166 KB JPEGs; the rest is left unread."""

    def test_the_read_loop_breaks_once_the_picture_is_whole(self):
        a = (FW / "draw.c").read_text()
        self.assertIn("if (draw_scan_complete(&d->sc)) { d->left = d->clen > 0 ? d->clen - d->rx : -1; d->over = true; }", a)
        self.assertIn("if (d->over) return false;", body(a, "static bool dl_more(dl_t *d)"))
        self.assertIn("bool draw_scan_complete(const draw_scan_t *s) { return s->st == SC_DONE; }", (FW / "draw_logic.c").read_text())

    def test_the_log_line_fits_the_use_log(self):
        a = (FW / "draw.c").read_text()
        fmt = a[a.index('use_log("drawing answer: ') + 9:]
        fmt = fmt[:fmt.index('",') + 1]
        widest = fmt.replace("%lld", "9999").replace("%u", "999999").replace("%02X", "FF").replace("%s", "other", 1).replace("%s", "not seen")
        self.assertLessEqual(len(widest) - 2, 112)


if __name__ == "__main__":
    unittest.main()


class FailureSaysWhy(unittest.TestCase):   # 22 Dec 6:49 AM: "failed, 200 ... 0 KB" twice, no reason
    def test_reasons_and_smaller_jpeg(self):
        src, lg = read("draw.c"), read("draw_logic.c")
        for why in ('", cut off"', '", not a picture"', '", no picture in the answer"', '", couldn\'t write it"'):
            self.assertIn(why, lg)
        self.assertIn('", couldn\'t write it to the SD card"', src)   # a write failure says where
        self.assertIn("draw_scan_why(&d->sc, k < 0)", body(src, ASK))
        self.assertIn('u KB%s", s_nokeep ? " (practice)" : ed ? (anim ? " (changed, animated)" : " (changed)") : anim ? " (animated)" : "", said', src)
        self.assertIn("#define DRAW_COMPRESSION 40", read("draw_logic.h"))


class AnswerLogged(unittest.TestCase):   # coordinator, 22 Dec: is OpenAI ignoring jpeg/compression sometimes?
    def test_per_drawing_line(self):
        a = body(read("draw.c"), ASK)
        self.assertIn("d->clen = esp_http_client_get_content_length(c);", a)
        self.assertIn("draw_fmt_feed(&d->fmt, s_chunk, d->k);", body(read("draw.c"), "static bool dl_more(dl_t *d)"))
        self.assertIn('use_log("drawing answer: %lld KB long, read %lld KB (%lld left), %u B decoded, %02X%02X%02X%02X %s, format %s"', a)
        self.assertIn("draw_magic(&d->sc)", a)
        self.assertNotIn("key", a[a.index('use_log("drawing answer'):a.index('use_log("drawing answer') + 300])


class NoSizeCap(unittest.TestCase):   # 22 Dec: straight to the SD card, any size fits; "too big" is gone
    def test_too_big_gone(self):
        for f in ("draw.c", "draw_logic.c", "draw_logic.h"):
            self.assertNotIn("DRAW_TOOBIG", read(f))
            self.assertNotIn("too big for Puffs", read(f))
            self.assertNotIn("too big for the buffer", read(f))


class StreamedToTheCard(unittest.TestCase):   # 22 Dec: the answer's JPEG goes to its file as it comes
    def test_part_file_renamed_when_whole(self):
        a = body(read("draw.c"), ASK)
        self.assertIn('snprintf(tmp, sizeof(tmp), "%s.part", p);', a)   # the same path and naming as before
        self.assertIn("d->sk.f = fopen(tmp, \"wb\");", a)
        self.assertIn("uint8_t *out = heap_caps_malloc(DRAW_OUT_BUF, MALLOC_CAP_SPIRAM);", a)
        self.assertIn("draw_scan_init(&d->sc, out, DRAW_OUT_BUF, dl_sink, d);", a)
        self.assertIn("sink_write(&d->sk, p, n)", body(read("draw.c"), "static bool dl_sink(void *ctx, const uint8_t *p, size_t n)"))
        self.assertLess(a.index("*got = draw_scan_done(&d->sc);"), a.rindex("heap_caps_free(out);"))
        self.assertLess(a.index("unlink(p);"), a.index("if (rename(tmp, p) != 0)"))   # FAT won't rename onto a file
        self.assertIn("if (d->sk.f && !*got) unlink(tmp);", a)   # a half answer never becomes a drawing
        self.assertIn('#define DRAWDIR  STORAGE_ROOT "/puffs/draw"', read("draw.c"))
        self.assertIn('DRAWDIR "/%u.jpg", (unsigned)(seq % DRAW_KEEP)', read("draw.c"))

    def test_no_card_fallback_in_psram(self):
        d = read("draw.c")
        w = body(d, "static bool sink_write(void *ctx, const uint8_t *p, size_t n)")
        self.assertIn("heap_caps_realloc(k->ram, cap, MALLOC_CAP_SPIRAM)", w)
        self.assertIn("if (cap > DRAW_RAM_MAX) cap = DRAW_RAM_MAX;", w)
        self.assertIn("#define DRAW_RAM_MAX     (512 * 1024)", read("draw_logic.h"))
        a = body(d, ASK)
        self.assertIn("s_ram = heap_caps_realloc(d->sk.ram, d->sc.n, MALLOC_CAP_SPIRAM);", a)   # shrunk to its own size
        self.assertIn("} else heap_caps_free(d->sk.ram);", a)

    def test_read_back_sized_and_freed(self):
        d = read("draw.c")
        g = body(d, "static uint8_t *jpeg_get(uint32_t seq, int *n)")
        self.assertIn("heap_caps_malloc(len, MALLOC_CAP_SPIRAM)", g)   # exactly the file's size
        self.assertIn("static void jpeg_drop(uint8_t *b) { if (b != s_ram) heap_caps_free(b); }", d)
        for fn, dec in (("static void show_card_picture(uint32_t seq)", "camplay_decode_rows(jpg, jn, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, put_row, &c);"),
                        ("static int full_show(uint32_t seq, bool reveal)", "camplay_decode_scaled(jpg, jn, px, side);")):
            f = body(d, fn)
            self.assertLess(f.index(dec), f.index("jpeg_drop(jpg);   // decoded: the JPEG goes at once"))
            self.assertEqual(f.count("jpeg_get("), 1)


class FrostedStrip(unittest.TestCase):   # owner, 22 Dec 6:50 AM: the waveform on Messages as frosted glass
    def test_strip_is_glass(self):
        src = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "voicechat.c").read_text()
        self.assertIn("pic_alloc(&s_strip_pic, VC_BAND_W, VC_BAND_H, true)", src)
        self.assertIn("s_cap = ui_frost_bar(s_ov, VC_CAP_X, VC_CAP_TOP, VC_CAP_W, VC_CAP_H, &ui_frost_clear);", src)   # the clear glass (27 Dec)
        self.assertIn("vc_capsule(px, pic_a(&s_strip_pic)", src)
        self.assertIn("#define VC_STOP      0xFF9F0A", src)


class DrawByCommand(unittest.TestCase):   # 22 Dec: the two lost drawings asked for again
    def test_show_draw(self):
        src = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        self.assertIn('if (!strncmp(what, "draw:", 5)) return what[5] && draw_start(what + 5);', src)
