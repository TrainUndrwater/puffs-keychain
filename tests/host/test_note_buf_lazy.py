"""The voice note's stream buffer (capture -> writer) is taken when a recording opens and given back once the file is
closed (27 Dec: 256 KB of PSRAM held from boot, idle except while a note records). Size by PSRAM's largest piece:
256, 192, 128, 96, 64 KB; none fits -> mem_rescue_give + bigbuf_trim_all, then 64 KB once (note_buf_logic.h).
Here: the size choice (real header, compiled), a card stall on the 64 KB buffer (a byte-level model of FreeRTOS's
message buffer: length word + message, wrapping), 20 start/stop rounds with no leak (the claim/lock protocol, randomly
interleaved), and presence checks on audio.c (nothing taken at boot)."""
import os, pathlib, random, subprocess, tempfile, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def rd(n):
    return (M / n).read_text()


def body(src, head):
    b = src[src.index(head):]
    return b[:b.index("\n}\n")]


PROG = r'''
#include <stdio.h>
#include <stdlib.h>
#include "note_buf_logic.h"
typedef struct { size_t largest, after_rescue; int takes, rescues, over; size_t asked[16]; int steal; } heap_t;
static size_t lg(void *c) { return ((heap_t *)c)->largest; }
static void *tk(void *c, size_t n) {
    heap_t *h = c;
    h->asked[h->takes++] = n;
    if (h->steal) { h->steal--; return NULL; }              /* fit, but taken meanwhile */
    if (n + 256 > h->largest) { h->over++; return NULL; }  /* a real failed ask (trips mem_rescue) */
    return malloc(1);
}
static void rs(void *c) { heap_t *h = c; h->rescues++; h->largest = h->after_rescue; }
static int run(size_t largest, size_t after, int steal, int with_rescue, unsigned *kb, int *rescued, heap_t *h) {
    *h = (heap_t){ .largest = largest, .after_rescue = after, .steal = steal };
    note_buf_ops_t o = { lg, tk, with_rescue ? rs : NULL, h };
    bool r;
    void *b = note_buf_take(&o, kb, &r);
    *rescued = r;
    if (b) free(b);
    return b != NULL;
}
int main(void) {
    unsigned kb; int r; heap_t h;
    struct { size_t l; unsigned want; } c[] = { {4096*1024,256}, {257*1024+1024,256}, {256*1024,192}, {200*1024,192},
        {150*1024,128}, {100*1024,96}, {96*1024,64}, {64*1024+1024,64} };
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
        if (!run(c[i].l, 0, 0, 1, &kb, &r, &h) || kb != c[i].want || r || h.takes != 1 || h.over) { printf("PICK %u got %u\n", i, kb); return 1; }
    }
    /* largest piece exactly 64 KB: under 64 KB + slack, so the rescue first, then 64 KB */
    if (!run(64*1024, 64*1024+128*1024, 0, 1, &kb, &r, &h) || kb != 64 || !r || h.rescues != 1) { printf("AT64\n"); return 1; }
    printf("at64 kb=%u rescued=%d takes=%d\n", kb, r, h.takes);
    /* 50 KB: nothing fits, no ask before the rescue, then 64 KB once */
    if (!run(50*1024, 50*1024+64*1024+2048, 0, 1, &kb, &r, &h) || kb != 64 || !r || h.takes != 1 || h.asked[0] != 64*1024) { printf("R50\n"); return 1; }
    /* the rescue gives nothing: one 64 KB try, then NULL (refused, logged) */
    if (run(50*1024, 50*1024, 0, 1, &kb, &r, &h) || kb != 0 || !r || h.takes != 1) { printf("R0\n"); return 1; }
    /* ambient: no rescue */
    if (run(50*1024, 0, 0, 0, &kb, &r, &h) || r || h.takes != 0) { printf("AMB\n"); return 1; }
    /* 256 fits but is taken meanwhile twice: 192 then 128 */
    if (!run(300*1024, 0, 2, 1, &kb, &r, &h) || kb != 128 || h.asked[0] != 256*1024 || h.asked[1] != 192*1024) { printf("STEAL\n"); return 1; }
    printf("ok\n");
    return 0;
}
'''


class SizeChoice(unittest.TestCase):
    def test_steps_and_rescue(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = os.path.join(d, "t.c"), os.path.join(d, "t")
            pathlib.Path(src).write_text(PROG)
            subprocess.run(["cc", "-std=c11", "-O1", "-Wall", "-Werror", "-I", str(M), src, "-o", exe], check=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout)
            self.assertIn("ok", r.stdout)


class MsgBuf:
    """FreeRTOS message buffer, byte level: each message is a 4-byte length then the bytes, in a ring of cap bytes;
    a send that doesn't fit whole is refused (wait 0), a receive takes one whole message."""
    def __init__(self, cap):
        self.cap, self.mem, self.head, self.tail, self.used = cap, bytearray(cap), 0, 0, 0
        self.wraps = 0

    def _put(self, b):
        for x in b:
            self.mem[self.head] = x
            self.head = (self.head + 1) % self.cap
            if self.head == 0:
                self.wraps += 1
        self.used += len(b)

    def _get(self, n):
        out = bytearray()
        for _ in range(n):
            out.append(self.mem[self.tail])
            self.tail = (self.tail + 1) % self.cap
        self.used -= n
        return bytes(out)

    def send(self, msg):
        if self.cap - self.used < len(msg) + 4:
            return False
        self._put(len(msg).to_bytes(4, "little"))
        self._put(msg)
        return True

    def recv(self):
        if not self.used:
            return None
        n = int.from_bytes(self._get(4), "little")
        return self._get(n)


def stall_run(cap_kb, stall_ms, run_ms=12000):
    """16 kHz mono: one 640 B frame (+4 B header) every 20 ms, dropped and counted if it doesn't fit (send_audio);
    the writer writes 64 KB/s, nothing for stall_ms from 2 s on."""
    mb, card, dropped, sent = MsgBuf(cap_kb * 1024), bytearray(), 0, bytearray()
    peak, seq = 0, 0
    for t in range(0, run_ms, 20):
        frame = bytes((seq * 7 + i) & 0xFF for i in range(640))
        seq += 1
        msg = b"\x01\x00" + (640).to_bytes(2, "little") + frame   # msg_hdr_t + payload
        if mb.send(msg):
            sent += frame
        else:
            dropped += 640
        peak = max(peak, mb.used)
        if not (2000 <= t < 2000 + stall_ms):
            budget = 64 * 1024 * 20 // 1000
            while budget > 0:
                m = mb.recv()
                if m is None:
                    break
                card += m[4:]
                budget -= len(m)
    while (m := mb.recv()) is not None:
        card += m[4:]
    return mb, card, sent, dropped, peak, seq


class CardStall(unittest.TestCase):
    def test_64k_rides_a_stall_with_nothing_lost(self):
        mb, card, sent, dropped, peak, seq = stall_run(64, 1900)
        self.assertEqual(dropped, 0)
        self.assertEqual(bytes(card), bytes(sent))
        self.assertEqual(len(card), seq * 640)
        self.assertGreater(mb.wraps, 3)                  # the ring wrapped, messages split across the end, intact
        self.assertLessEqual(peak, 64 * 1024)

    def test_odd_sizes_wrap_intact(self):
        for kb in (64, 96, 128, 192, 256):
            mb, card, sent, dropped, _, _ = stall_run(kb, 1500)
            self.assertEqual(dropped, 0, kb)
            self.assertEqual(bytes(card), bytes(sent), kb)

    def test_longer_stall_drops_are_all_counted(self):
        mb, card, sent, dropped, _, seq = stall_run(64, 4000)
        self.assertGreater(dropped, 0)
        self.assertEqual(bytes(card), bytes(sent))       # what got in is whole and in order
        self.assertEqual(len(card) + dropped, seq * 640)  # every missing byte is in the drop counter


class Protocol:
    """audio.c's claim/lock protocol, as steps two tasks take in any order: the capture task opens (lock: take if none,
    claim; OPEN; session on), sends audio, closes (claim off; CLOSE or owed; session off); the writer receives and,
    after a CLOSE, gives the buffer back under the lock if unclaimed, no session, nothing queued, no CLOSE owed."""
    def __init__(self, rng, room=6):
        self.rng, self.room = rng, room
        self.mb = None          # live buffer id
        self.q = []             # messages in it
        self.claimed = False
        self.session = None
        self.owed = None
        self.lock = None
        self.allocs = self.frees = 0
        self.ready = False
        self.freed = set()
        self.next_id = 1
        self.file_open = False
        self.saved = 0

    def send(self, m):
        assert self.mb is not None and self.mb not in self.freed, "send into a freed buffer"
        if len(self.q) >= self.room:
            return False
        self.q.append(m)
        return True

    # capture task, one recording: a generator of atomic steps
    def capture(self, rounds, stall):
        for r in range(rounds):
            if self.owed is not None:
                if self.send("CLOSE"):
                    self.owed = None
                yield
            while self.lock is not None:
                yield
            self.lock = "cap"; yield
            if self.mb is None:
                self.mb = self.next_id; self.next_id += 1; self.allocs += 1; self.ready = True
            self.claimed = True
            self.lock = None; yield
            self.send("OPEN"); yield
            self.session = r; yield
            for _ in range(self.rng.randint(0, 8)):
                self.send("AUDIO"); yield            # dropped if full (counted in audio.c)
            if self.rng.random() < 0.3:              # a stop right after the start (no audio)
                pass
            self.claimed = False; yield
            if not self.send("CLOSE"):
                self.owed = r
            yield
            self.session = None; yield
        while self.owed is not None:
            if self.send("CLOSE"):
                self.owed = None
            yield

    def writer(self, stall):
        while True:
            mb = self.mb
            if mb is None:
                if not self.ready:
                    yield; continue
                self.ready = False; yield; continue
            if stall() or not self.q:
                yield; continue
            assert mb not in self.freed, "receive on a freed buffer"
            m = self.q.pop(0); yield
            if m == "OPEN":
                self.file_open = True
            elif m == "CLOSE":
                if self.file_open:
                    self.saved += 1
                self.file_open = False; yield
                for _ in range(20):
                    if not (self.session is not None and not self.claimed):
                        break
                    yield
                while self.lock is not None:
                    yield
                self.lock = "wr"; yield
                if (self.mb is not None and not self.claimed and self.session is None and self.owed is None
                        and not self.q):
                    self.freed.add(self.mb); self.mb = None; self.frees += 1
                self.lock = None; yield


class NoLeak(unittest.TestCase):
    def run_one(self, seed, rounds=20):
        rng = random.Random(seed)
        p = Protocol(rng, room=rng.choice([2, 3, 6, 40]))
        stalled = {"n": 0}
        def stall():
            if stalled["n"] > 0:
                stalled["n"] -= 1; return True
            if rng.random() < 0.02:
                stalled["n"] = rng.randint(5, 60)
            return False
        cap, wr = p.capture(rounds, stall), p.writer(stall)
        done = False
        for _ in range(200000):
            if not done and rng.random() < 0.5:
                try:
                    next(cap)
                except StopIteration:
                    done = True
            else:
                next(wr)
            if done and p.mb is None:
                break
        self.assertTrue(done, seed)
        self.assertIsNone(p.mb, f"seed {seed}: buffer still held at the end")
        self.assertEqual(p.allocs, p.frees, seed)
        self.assertGreaterEqual(p.allocs, 1)
        return p

    def test_twenty_rounds_many_interleavings(self):
        total_allocs = 0
        for seed in range(300):
            total_allocs += self.run_one(seed).allocs
        self.assertGreater(total_allocs, 300)   # both reuse (back-to-back) and fresh takes happened


class Presence(unittest.TestCase):
    def setUp(self):
        self.au = rd("audio.c")

    def test_not_taken_at_boot(self):
        start = body(self.au, "esp_err_t audio_start(void)")
        self.assertNotIn("xMessageBufferCreate", start)
        self.assertNotIn("STREAM_BYTES", self.au)
        self.assertEqual(self.au.count("xMessageBufferCreateWithCaps("), 1)
        self.assertIn("xMessageBufferCreateWithCaps(bytes, MALLOC_CAP_SPIRAM)", body(self.au, "static void *nb_take("))
        self.assertIn("xSemaphoreCreateMutexStatic(&s_mb_lock_mem)", start)

    def test_taken_at_open_under_lock_and_logged(self):
        o = body(self.au, "static void session_open(rec_kind_t kind, bool with_preroll)")
        i_lock, i_take, i_claim = o.index("xSemaphoreTake(s_mb_lock"), o.index("note_buf_take(&ops"), o.index("atomic_store(&s_mb_claimed, true)")
        i_give, i_open = o.index("xSemaphoreGive(s_mb_lock)"), o.index("send_msg(MSG_OPEN")
        self.assertTrue(i_lock < i_take < i_claim < i_give < i_open)
        self.assertLess(o.index("atomic_store(&s_mb_claimed, true)"), o.index("atomic_store(&s_session, kind)"))
        self.assertIn('"note: stream buffer %u KB (largest %u KB)', o)
        self.assertIn("kind == REC_NOTE ? nb_rescue : NULL", o)
        r = body(self.au, "static void nb_rescue(")
        self.assertIn("mem_rescue_give();", r)
        self.assertIn("bigbuf_trim_all();", r)

    def test_close_order_and_drop_counter(self):
        c = body(self.au, "static void session_close(void)")
        self.assertLess(c.index("atomic_store(&s_mb_claimed, false)"), c.index("send_msg(MSG_CLOSE"))
        self.assertLess(c.index("send_msg(MSG_CLOSE"), c.index("atomic_store(&s_session, SESS_NONE)"))
        self.assertIn("atomic_store(&s_close_owed, kind)", c)
        self.assertIn('"note: dropped %u B', c)
        self.assertIn("atomic_fetch_add(&s_rec_dropped, len)", body(self.au, "static void send_audio("))

    def test_writer_frees_after_close_only(self):
        w = body(self.au, "static void writer_task(void *arg)")
        self.assertIn("xSemaphoreTake(s_mb_ready, portMAX_DELAY)", w)
        self.assertIn("xMessageBufferReceive(mb,", w)
        close = w[w.index("case MSG_CLOSE:"):]
        self.assertLess(close.index("filebuf_give(&filebuf);"), close.index("stream_buf_give_back();"))
        self.assertEqual(self.au.count("vMessageBufferDeleteWithCaps("), 1)
        g = body(self.au, "static void stream_buf_give_back(void)")
        for cond in ("!atomic_load(&s_mb_claimed)", "atomic_load(&s_session) == SESS_NONE",
                     "atomic_load(&s_close_owed) == SESS_NONE", "xMessageBufferIsEmpty(mb) == pdTRUE"):
            self.assertIn(cond, g)
        self.assertLess(g.index("xSemaphoreTake(s_mb_lock"), g.index("vMessageBufferDeleteWithCaps(mb)"))
        self.assertLess(g.index("vMessageBufferDeleteWithCaps(mb)"), g.index("xSemaphoreGive(s_mb_lock)"))

    def test_preroll_untouched(self):
        self.assertIn("s_preroll = heap_caps_calloc(PREROLL_SAMPLES, sizeof(int16_t), MALLOC_CAP_SPIRAM);",
                      body(self.au, "esp_err_t audio_start(void)"))


if __name__ == "__main__":
    unittest.main()
