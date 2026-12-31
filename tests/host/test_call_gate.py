"""A call waits for room before its big pieces (26 Dec 7:37 PM: a call from Messages' record screen started as
Messages opened as one 432 KB picture; PSRAM fell to 8 KB and it ended at once, "Couldn't get the call ready").
Also Music open and playing (128 KB free, largest 62): short from the start, no sheet.
27 Dec 2:10 PM: three calls from home with a face playing left PSRAM in pieces (free 308, largest 54); the next two
failed asking for a 128 KB piece the call already kept. Now: the piece still to take, then Alerts' picture, then the
face's read-ahead (the face holds), one silent wait, then "Call didn't start"."""
import re, subprocess, tempfile, unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"
LIVE = (M / "live.c").read_text()
NAV = (M / "nav.c").read_text()
PROG = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "live_gate_logic.h"
#include "live_logic.h"
#define KB 1024
/* as live_task's call_room, 20 ms a step: the sheet settles at settle_ms (-1 never), PSRAM free/largest before it,
   after it, after Alerts' picture goes, and after the face's read-ahead goes (the player lets it go 60 ms later); a
   hang-up at stop_ms (-1 none). The largest piece is the free (cap at most till the face's goes). Returns the end; *at its ms, *freed the frees asked */
static live_gate_t sim2(int settle_ms, size_t before, size_t after, size_t warm, size_t face, size_t need, int stop_ms,
                        int *at, int *freed, size_t cap)
{
    int t = 0, freed_at = 0, face_at = -1; bool w = false, fc = false; *freed = 0;
    for (;;) {
        bool busy = settle_ms < 0 || t < settle_ms;
        bool gone = fc && t - face_at >= 60;
        size_t f = gone ? face : w ? warm : busy ? before : after, l = gone || f < cap ? f : cap;
        live_gate_in_t g = { .stop = stop_ms >= 0 && t >= stop_ms, .sheet_busy = busy, .waited_ms = t, .warm_freed = w,
                             .face_freed = fc, .since_free_ms = w ? t - freed_at : 0, .free = f, .largest = l,
                             .need_block = need };
        live_gate_t d = live_gate(&g);
        if (d == LIVE_GATE_WAIT) { t += 20; continue; }
        if (d == LIVE_GATE_FREE_WARM) { assert(!w && !fc); w = true; freed_at = t; (*freed)++; continue; }   /* asked again at once */
        if (d == LIVE_GATE_FREE_FACE) { assert(w && !fc); fc = true; freed_at = face_at = t; (*freed)++; continue; }
        *at = t; return d;
    }
}
static live_gate_t sim(int settle_ms, size_t before, size_t after, size_t warm, int stop_ms, int *at, int *freed)
{
    return sim2(settle_ms, before, after, warm, warm, 0, stop_ms, at, freed, (size_t)-1);   /* the face frees nothing more */
}

/* PSRAM in 1 KB units, first fit (as the heap's), for the 27 Dec calls from home with a face playing */
#define AR 900
static signed char ar[AR];   /* 0 free, else the owner's tag */
static int take(int kb, int tag) {
    for (int i = 0; i + kb <= AR; i++) {
        int j = 0; while (j < kb && !ar[i + j]) j++;
        if (j == kb) { memset(ar + i, tag, (size_t)kb); return i; }
        i += j;
    }
    return -1;
}
static void give(int tag) { for (int i = 0; i < AR; i++) if (ar[i] == tag) ar[i] = 0; }
static size_t ar_free(void) { size_t n = 0; for (int i = 0; i < AR; i++) n += !ar[i]; return n * KB; }
static size_t ar_largest(void) {
    size_t best = 0, run = 0;
    for (int i = 0; i < AR; i++) { run = ar[i] ? 0 : run + 1; if (run > best) best = run; }
    return best * KB;
}
enum { T_BASE = 1, T_RING, T_GLASS, T_EARLY, T_CRING, T_SDP, T_CALL, T_FACE, T_KEEP };
/* one call: the gate (need), then the call's pieces (kept ones once) with the face's frames churning between them,
   some of those frames kept after (a fade's snapshot, a still). Returns the gate's answer */
static live_gate_t model_call(int n, bool *early, bool *cring, bool *sdp, bool fixed_need, size_t *fr, size_t *lg)
{
    if (!*early) *early = take(128, T_EARLY) >= 0;        /* before the gate, as live_task */
    size_t need = fixed_need ? 0 : live_gate_block(*early, *cring, *sdp, 32 * KB, 16 * KB + 1);
    bool face_gone = false;
    live_gate_t d;
    for (int step = 0;; step++) {
        live_gate_in_t g = { .free = ar_free(), .largest = ar_largest(), .need_block = need, .warm_freed = step > 0,
                             .face_freed = face_gone, .since_free_ms = step > 1 ? LIVE_GATE_RETRY_MS : 0 };
        *fr = g.free; *lg = g.largest;
        d = live_gate(&g);
        if (d == LIVE_GATE_FREE_WARM) continue;            /* Alerts' picture was already gone (live_start) */
        if (d == LIVE_GATE_FREE_FACE) { give(T_RING); face_gone = true; continue; }
        if (d == LIVE_GATE_WAIT) continue;
        break;
    }
    if (d != LIVE_GATE_GO) { if (face_gone) take(160, T_RING); return d; }
    if (!*cring) *cring = take(32, T_CRING) >= 0;
    if (!*sdp) *sdp = take(17, T_SDP) >= 0;
    for (int i = 0; i < 10; i++) { take(16, T_CALL); take(12 + (i + n) % 5 * 4, T_FACE); }   /* TLS, WebRTC, frames */
    give(T_CALL);
    give(T_KEEP);                                          /* the last call's leftovers go, this one's stay */
    for (int i = 0; i < AR; i++) if (ar[i] == T_FACE) ar[i] = (i / 40 + n) % 3 ? 0 : T_KEEP;
    if (face_gone) take(160, T_RING);                     /* the read-ahead back after the call */
    return d;
}
/* a boot, then calls till one fails or 8 went; returns calls that went */
static int model_day(bool fixed_need)
{
    memset(ar, 0, sizeof(ar));
    take(120, T_BASE); take(160, T_RING); take(60, T_GLASS);   /* home: the face's read-ahead (5 x 32), the bar's glass */
    bool early = false, cring = false, sdp = false;
    size_t fr, lg;
    for (int n = 0; n < 8; n++) {
        live_gate_t d = model_call(n, &early, &cring, &sdp, fixed_need, &fr, &lg);
        printf("%s call %d: free %zu largest %zu -> %d\n", fixed_need ? "fixed" : "now", n + 1, fr / KB, lg / KB, (int)d);
        if (d != LIVE_GATE_GO) return n;
    }
    return 8;
}
int main(void) {
    int at, fr;
    /* the sheet settles fast: the call goes once its picture is freed, Alerts' picture left alone */
    assert(sim(200, 8 * KB, 460 * KB, 0, -1, &at, &fr) == LIVE_GATE_GO && at == 200 && fr == 0);
    /* nothing moving and room: at once */
    assert(sim(0, 0, 600 * KB, 0, -1, &at, &fr) == LIVE_GATE_GO && at == 0 && fr == 0);
    /* the sheet never settles: 700 ms at most, then Alerts' picture goes and with room it goes */
    assert(sim(-1, 100 * KB, 0, 500 * KB, -1, &at, &fr) == LIVE_GATE_GO && at == LIVE_GATE_SHEET_MS && fr == 1);
    /* settled but still short: Alerts' picture goes, the retry finds room */
    assert(sim(100, 8 * KB, 120 * KB, 400 * KB, -1, &at, &fr) == LIVE_GATE_GO && at == 100 && fr == 1);
    /* still short after both frees and the silent retry: fails, LIVE_GATE_RETRY_MS after they went */
    assert(sim(100, 8 * KB, 120 * KB, 200 * KB, -1, &at, &fr) == LIVE_GATE_FAIL && at == 100 + LIVE_GATE_RETRY_MS && fr == 2);
    /* never settles and never room: the longest it can take is both waits */
    assert(sim(-1, 8 * KB, 8 * KB, 8 * KB, -1, &at, &fr) == LIVE_GATE_FAIL && at == LIVE_GATE_SHEET_MS + LIVE_GATE_RETRY_MS);
    /* Music open, short from the start (no sheet): no sheet wait, Alerts' picture goes at once */
    assert(sim(0, 0, 128 * KB, 420 * KB, -1, &at, &fr) == LIVE_GATE_GO && at == 0 && fr == 1);
    assert(sim(0, 0, 128 * KB, 128 * KB, -1, &at, &fr) == LIVE_GATE_FAIL && at == LIVE_GATE_RETRY_MS && fr == 2);
    /* enough free but no piece for the biggest buffer (62 KB largest): short */
    live_gate_in_t g = { .free = 400 * KB, .largest = 62 * KB };
    assert(live_gate(&g) == LIVE_GATE_FREE_WARM);
    /* a hang-up during the wait: stopped, never a failure, during either wait */
    assert(sim(-1, 8 * KB, 8 * KB, 8 * KB, 300, &at, &fr) == LIVE_GATE_STOPPED && at == 300 && fr == 0);
    assert(sim(-1, 8 * KB, 8 * KB, 8 * KB, 800, &at, &fr) == LIVE_GATE_STOPPED && at == 800 && fr == 2);
    g = (live_gate_in_t){ .stop = true, .free = 900 * KB, .largest = 900 * KB };
    assert(live_gate(&g) == LIVE_GATE_STOPPED);

    /* 27 Dec 2:10 PM, calls 4 and 5: free 308 largest 54 with the call's buffers kept: it goes at once, nothing freed */
    size_t kept = live_gate_block(true, true, true, 32 * KB, 16 * KB + 1);
    assert(kept == LIVE_GATE_CONN_KB * KB && kept <= 54 * KB);
    assert(sim2(0, 308 * KB, 308 * KB, 308 * KB, 308 * KB, kept, -1, &at, &fr, 54 * KB) == LIVE_GATE_GO && at == 0 && fr == 0);
    /* (before: the fixed 128 KB piece failed it) */
    g = (live_gate_in_t){ .free = 308 * KB, .largest = 54 * KB, .warm_freed = true, .face_freed = true, .since_free_ms = 999 };
    assert(live_gate(&g) == LIVE_GATE_FAIL);
    /* the piece still to take: the first-words buffer (128) first; then the ring's 32 / the SDP's 16 under the floor */
    assert(live_gate_block(false, false, false, 32 * KB, 16 * KB + 1) == LIVE_GATE_BLOCK_KB * KB);
    assert(live_gate_block(true, false, false, 32 * KB, 16 * KB + 1) == LIVE_GATE_CONN_KB * KB);
    assert(live_gate_block(true, false, true, 64 * KB, 0) == 64 * KB);
    /* the first call of a boot with the heap in pieces (largest 54): Alerts' picture goes, then the face's read-ahead
       (frees 192 KB in one piece) right after, and the call goes within the silent retry, never an error */
    assert(sim2(0, 308 * KB, 308 * KB, 308 * KB, 500 * KB, LIVE_GATE_BLOCK_KB * KB, -1, &at, &fr, 54 * KB) == LIVE_GATE_GO &&
           at <= LIVE_GATE_RETRY_MS && at >= 60 && fr == 2);
    /* nothing frees enough: the error comes only after the face's free and the full retry */
    assert(sim2(0, 200 * KB, 200 * KB, 200 * KB, 250 * KB, kept, -1, &at, &fr, 54 * KB) == LIVE_GATE_FAIL && at == LIVE_GATE_RETRY_MS && fr == 2);
    /* a hang-up during the silent retry: stopped, no error */
    assert(sim2(0, 8 * KB, 8 * KB, 8 * KB, 8 * KB, kept, 200, &at, &fr, 54 * KB) == LIVE_GATE_STOPPED && at == 200 && fr == 2);

    /* the heap model: calls from home with a face playing and the bar's glass; with the fixed 128 KB piece the day
       ends in a failed call (as 27 Dec); asking for the piece still to take, all 8 go */
    int fixed = model_day(true), now = model_day(false);
    printf("model: fixed %d, now %d\n", fixed, now);
    assert(fixed < 8 && now == 8);

    /* the first words: talking all through both waits plus a slow connect (2.5 s) is all kept, none lost */
    static int16_t buf[LIVE_EARLY_CAP], x[320], out[320];
    live_early_t e = { .buf = buf, .cap = LIVE_EARLY_CAP };
    int said_ms = LIVE_GATE_SHEET_MS + LIVE_GATE_RETRY_MS + 2500;
    assert(LIVE_EARLY_CAP / 16 >= said_ms);
    size_t in = 0, sent = 0;
    for (int ms = 0; ms < said_ms; ms += 20) {
        for (int i = 0; i < 320; i++) x[i] = (int16_t)(8000 * sinf((float)(in + i) * 0.13f));
        sent += live_early(&e, x, 320, false, out);
        in += 320;
    }
    assert(sent == 0 && e.lost == 0 && e.n == in);
    for (int k = 0; k < 2000 && e.n; k++) {          /* up: it goes out, as much as arrives (your pause after) */
        memset(x, 0, sizeof(x));
        x[0] = 1;
        sent += live_early(&e, x, 320, true, out);
    }
    assert(e.lost == 0 && sent >= in);
    puts("ok");
    return 0;
}
'''


class CallGate(unittest.TestCase):
    def test_logic(self):
        with tempfile.TemporaryDirectory() as d:
            c, exe = Path(d) / "t.c", Path(d) / "t"
            c.write_text(PROG)
            subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", str(M), str(c),
                            str(M / "live_gate_logic.c"), str(M / "live_logic.c"), "-lm", "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip()
            self.assertEqual(out.splitlines()[-1], "ok", out)

    def test_live_task_waits_before_its_pieces(self):
        task = LIVE[LIVE.index("static void live_task(void *arg)"):]
        task = task[:task.index("vTaskDeleteWithCaps(NULL);")]
        mic, gate = task.index("audio_live(on_mic);"), task.index("bool room = call_room(live_gate_block(big ? big : early_keep, ring_keep, sdp_keep,")
        self.assertLess(task.index("early_keep = psram_top_alloc"), mic)   # the words are kept through the wait
        self.assertLess(mic, gate)
        self.assertLess(gate, task.index("sdp_keep = psram_top_alloc"))
        self.assertLess(gate, task.index("ring_keep = psram_top_alloc"))
        self.assertLess(gate, task.index("run_call(sdp);"))
        self.assertIn("if (room && sdp && s_ring.buf) spk", task)
        self.assertEqual(task.count("audio_live(NULL);"), 2)   # the mic let go on both ends
        room = LIVE[LIVE.index("static bool call_room(size_t need)"):]
        room = room[:room.index("\n}\n")]
        for s in ("live_gate(&g)", "nav_sheet_busy()", "watch_warm_free();", "atomic_load(&s_stop)",
                  "waited %u ms for %s", "Call didn't start. Try again.", "vTaskDelay(",
                  "LIVE_GATE_FREE_FACE", "sprites_hold(SPRITES_HOLD_CALL, true);", "sprites_call_room(true);"):
            self.assertIn(s, room)
        self.assertNotIn("bsp_display_lock", room)
        self.assertIn('"live_gate_logic.c"', (M / "CMakeLists.txt").read_text())

    def test_face_given_back(self):
        # the face held for a call moves again once the call is up, and gets its read-ahead back when the call ends
        task = LIVE[LIVE.index("static void live_task(void *arg)"):]
        task = task[:task.index("vTaskDeleteWithCaps(NULL);")]
        self.assertIn("face_back(true);", task)
        up = LIVE[LIVE.index("            talking = true;"):][:200]
        self.assertIn("face_back(false);", up)
        back = LIVE[LIVE.index("static void face_back(bool ring_too)\n{"):]
        back = back[:back.index("\n}\n")]
        self.assertIn("sprites_hold(SPRITES_HOLD_CALL, false);", back)
        self.assertIn("sprites_call_room(false);", back)
        self.assertIn('#include "sprites.h"', LIVE)
        spr = (M / "sprites.c").read_text()
        self.assertIn("if (ahead && !s_lend && !s_ra_drop && (s_ra[0] || ra_make())) {", spr)   # not made again in it
        self.assertIn("if ((s_lend || s_ra_drop) && s_ra[0]) {", spr)                            # the player lets it go
        hdr = (M / "sprites.h").read_text()
        self.assertIn("#define SPRITES_HOLD_CALL 8192", hdr)
        bits = [int(b) for b in re.findall(r"#define SPRITES_HOLD_\w+\s+(\d+)", hdr)]
        self.assertEqual(len(bits), len(set(bits)))
        for b in (1, 2, 4, 8, 16, 32, 128, 256):   # nav.c's, HOLD_SYNC, avatar's cover, voicechat's
            self.assertNotEqual(b, 8192)

    def test_toast_inside_the_circle(self):
        prog = r'''
#include <assert.h>
#include <stdio.h>
#include "toast_logic.h"
int main(void) {
    /* the widest pill: TOAST_TEXT_W text, two lines of 26 px (line ~32), padded: inside the glass at its place */
    int w = TOAST_TEXT_W + 2 * TOAST_PAD_H, h2 = TOAST_LINES * 32 + 2 * TOAST_PAD_V, h1 = 32 + 2 * TOAST_PAD_V;
    assert(toast_inside(w, h2, h2 / 2, TOAST_BOTTOM, TOAST_PANEL));
    assert(toast_inside(w, h1, h1 / 2, TOAST_BOTTOM, TOAST_PANEL));
    assert(toast_inside(120, h1, h1 / 2, TOAST_BOTTOM, TOAST_PANEL));
    /* the old one: a line as wide as the text (~470 px for the call's line) at 46 px: cut off */
    assert(!toast_inside(470 + 40, h1, h1 / 2, 46, TOAST_PANEL));
    /* a square strip across the bottom: never */
    assert(!toast_inside(TOAST_PANEL, h1, 0, TOAST_BOTTOM, TOAST_PANEL));
    puts("ok");
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as d:
            c, exe = Path(d) / "t.c", Path(d) / "t"
            c.write_text(prog)
            subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-I", str(M), str(c), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip(), "ok")
        toast = NAV[NAV.index("void nav_toast(const char *text)"):]
        toast = toast[:toast.index("\n}\n")]
        for s in ("lv_obj_set_style_max_width(s_toast_label, TOAST_TEXT_W, 0);", "LV_LABEL_LONG_WRAP",
                  "TOAST_LINES * lv_font_get_line_height", "LV_LABEL_LONG_DOT", "LV_ALIGN_BOTTOM_MID, 0, -TOAST_BOTTOM",
                  "LV_RADIUS_CIRCLE", "&inter_regular_22"):
            self.assertIn(s, toast)
        self.assertIn('#include "toast_logic.h"', NAV)
        # the line on home is short enough for 26 px in two lines (~13 px a letter, under 2 x TOAST_TEXT_W)
        self.assertLess(len("Call didn't start. Try again.") * 13, 2 * 270)
        # homeerr: the toast with a made-up line, silent (no buzz, no sound), only on home
        cmd = NAV[NAV.index('if (!strcmp(what, "homeerr")'):]
        cmd = cmd[:cmd.index("return true;")]
        self.assertIn("nav_on_home()", cmd)
        self.assertIn("nav_toast(", cmd)
        for s in ("ui_micro_buzz", "audio_", "haptic"):
            self.assertNotIn(s, cmd)

    def test_sheet_flags(self):
        self.assertIn("bool nav_sheet_busy(void) { return atomic_load(&s_sheet_busy) != 0; }", NAV)
        drop = NAV[NAV.index("static void open_shot_drop(void)"):]
        self.assertIn("atomic_fetch_and(&s_sheet_busy, ~SB_OPEN_PIC)", drop[:drop.index("\n}\n")])
        fold = NAV[NAV.index("static void fold_shot_drop(void)"):]
        self.assertIn("atomic_fetch_and(&s_sheet_busy, ~SB_FOLD_PIC)", fold[:fold.index("\n}\n")])
        for f in ("static void settle_done(void *obj)", "static void stop_settle(int which)", "static void fold_end(void *o)"):
            body = NAV[NAV.index(f):]
            self.assertRegex(body[:body.index("\n}\n")], r"atomic_fetch_and\(&s_sheet_busy, ~SB_MOVING")
        self.assertEqual(NAV.count("ui_slide_bands(live_busy())"), 3)   # in a call: the floor is kept


if __name__ == "__main__":
    unittest.main()
