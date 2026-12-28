"""Memory batch 1 (27 Dec: free memory where safe). Presence and logic checks, one per change."""
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"


def rd(n):
    return (M / n).read_text()


def body(src, sig):
    b = src[src.index(sig):]
    return b[:b.index("\n}\n")]


class MemMarkToBatteryLog(unittest.TestCase):
    def test_boot_marks_go_to_use_log(self):
        m = rd("main.c")
        f = body(m, "void mem_mark(const char *what)")
        self.assertIn('use_log("mem mark: %.40s PSRAM %+d KB largest %u KB', f)
        self.assertIn("if (s_mark_boot)", f)
        app = m[m.index("void app_main(void)"):]
        # off right after the last start-up mark, so panel opens don't fill the use log
        self.assertLess(app.index('mem_mark("wake word");'), app.index("s_mark_boot = false;"))
        self.assertLess(app.index('mem_mark("start");'), app.index("s_mark_boot = false;"))

    def test_line_fits_the_use_log(self):
        line = "mem mark: %s PSRAM %+d KB largest %u KB int %u KB" % ("x" * 40, -4096, 8192, 300)
        self.assertLess(len(line), 112)



class PsramTopNoSlack(unittest.TestCase):
    def test_piece_trimmed_to_its_size(self):
        f = body(rd("psram_top.c"), "void *psram_top_alloc(size_t n)")
        self.assertIn("if (p && plan.ask > n)", f)
        self.assertIn("heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM)", f)
        # after the filler goes back, and a failed trim keeps the (bigger) piece
        self.assertLess(f.index("heap_caps_free(f);"), f.index("heap_caps_realloc"))
        self.assertIn("if (q) p = q;", f)


class NestBufferOnUse(unittest.TestCase):
    def test_buffer_taken_per_use(self):
        n = rd("nest.c")
        start = body(n, "void nest_start(void)")
        self.assertNotIn("calloc", start)   # not held from boot
        self.assertIn("12 * 1024", start)   # stack unchanged: no Google listen in the logs to size it by
        task = body(n, "static void task(void *arg)")
        self.assertIn("if (buf_take()) kit_fetch();", task)
        self.assertLess(task.index("if (buf_take()) kit_fetch();"), task.index("buf_drop();\n            }"))
        # given back when it stops listening; a listen without room waits, never touches a NULL buffer
        self.assertIn("buf_drop();\n            if (since)", task)
        self.assertLess(task.index("if (!buf_take()) { again = t + 30000; continue; }"), task.index("token()"))
        self.assertLess(task.index("if (!buf_take())"), task.index("post(c, url"))


class GalleryScratchOnUse(unittest.TestCase):
    def test_list_scratch_taken_and_freed(self):
        g = rd("gallery.c")
        f = body(g, "static void build_index(void)")
        self.assertNotIn("static EXT_RAM_BSS_ATTR gitem_t tmp", f)
        self.assertIn("heap_caps_calloc(GALLERY_MAX * 2, sizeof(gitem_t), MALLOC_CAP_SPIRAM)", f)
        self.assertIn("if (!tmp) {", f)
        # the id counter is set from the card before the scratch is asked for; freed at the end
        self.assertLess(f.index("s_next_id = top + 1"), f.index("heap_caps_calloc"))
        self.assertTrue(f.rstrip().endswith("heap_caps_free(tmp);"))


class StorageBootRingsOnUse(unittest.TestCase):
    def test_rings_from_the_heap(self):
        s = rd("storage.c")
        for sig in ("void storage_events_tail(int n)", "void storage_events_grep(const char *what, int max)"):
            f = body(s, sig)
            self.assertNotIn("EXT_RAM_BSS_ATTR static", f, sig)
            self.assertIn("heap_caps_malloc(", f, sig)
            self.assertIn("if (!ring)", f, sig)
            self.assertTrue(f.rstrip().endswith("heap_caps_free(ring);"), sig)
        # the tail read closes its file when there's no room
        self.assertIn("if (!ring) { fclose(f); return; }", body(s, "void storage_events_tail(int n)"))


class LiveKitBodyPerFetch(unittest.TestCase):
    def test_body_taken_per_fetch(self):
        k = rd("live_kit.c")
        f = body(k, "static void kit_task(void *arg)")
        self.assertEqual(f.count("heap_caps_malloc(BODY_MAX + 1, MALLOC_CAP_SPIRAM)"), 1)
        loop = f[f.index("for (;;)"):]
        self.assertIn("heap_caps_malloc(BODY_MAX + 1", loop)   # inside the loop, not before it
        self.assertIn("if (!body) { atomic_store(&s_due, true); continue; }", loop)
        self.assertLess(loop.index("fetch(body);"), loop.index("heap_caps_free(body);"))
        # fetch wipes the body (it held the key) before it goes back
        self.assertIn("memset(body, 0, BODY_MAX + 1);", body(k, "static void fetch("))


class CamplayShrinkSumsLazy(unittest.TestCase):
    def test_sums_taken_with_the_block(self):
        c = rd("camplay.c")
        self.assertNotIn("EXT_RAM_BSS_ATTR uint32_t s_shrink_acc", c)
        f = body(c, "static bool decode_crop(const uint8_t *in")
        self.assertIn("if (ok && !s_shrink_acc) {", f)
        self.assertIn("ok = s_shrink_acc != NULL;", f)   # no room: that drawing isn't decoded, nothing writes NULL
        self.assertLess(f.index("if (ok && !s_shrink_acc)"), f.index("draw_shrink_init("))
        r = body(c, "static void idle_release(void)")
        self.assertIn("!s_shrink_acc", r)
        self.assertIn("bigbuf_put(s_shrink_acc); s_shrink_acc = NULL;", r)
        self.assertLess(r.index("xSemaphoreTake(s_dec_mu, 0)"), r.index("bigbuf_put(s_shrink_acc)"))

    def test_init_clears_the_sums(self):
        self.assertIn("memset(acc, 0, (size_t)d * 4 * sizeof(uint32_t));", rd("draw_logic.c"))


class SyncSeenAsHashes(unittest.TestCase):
    def test_seen_set_of_hashes(self):
        s = rd("sync.c")
        self.assertIn("EXT_RAM_BSS_ATTR static uint64_t s_seen[SEEN_N];", s)
        f = body(s, "static bool authorized_how(")
        self.assertIn("ok = s_seen[i] != nh;", f)
        self.assertIn("s_seen[s_seen_at] = nh;", f)
        self.assertIn("return h ? h : 1;", s)   # never the empty slot's 0

    def test_fnv_model(self):
        # the hash as written: same nonce, same hash (a replay is caught); nonces like the Mac's, no collisions
        def h(n):
            v = 1469598103934665603
            for c in n.encode():
                v = ((v ^ c) * 1099511628211) & (2 ** 64 - 1)
            return v or 1
        import secrets
        ns = [secrets.token_hex(16) for _ in range(20000)]
        self.assertEqual(len({h(n) for n in ns}), len(set(ns)))
        self.assertEqual(h(ns[0]), h(ns[0]))


class GlyphMinuteLine(unittest.TestCase):
    def test_stats_line_a_minute(self):
        g = rd("glyph_cache.c")
        f = body(g, "bool glyph_cache_minute(char *out, size_t n)")
        self.assertIn("if (h == h0 && m == m0) return false;", f)   # quiet when nothing is drawn
        self.assertIn('"glyphs: %u hits %u misses %u not kept this minute', f)
        self.assertIn("if (!copy) { s_unkept++; return res; }", g)
        m = rd("main.c")
        self.assertIn("if (glyph_cache_minute(line, sizeof(line))) batlog(line);", m)
        # in the once-a-minute tick, after its line
        self.assertLess(m.index('"tick %d%% %dmV'), m.index("glyph_cache_minute(line"))
        line = "glyphs: %u hits %u misses %u not kept this minute, %d kept in %d of %d KB" % (99999, 99999, 99999, 1024, 256, 256)
        self.assertLess(len(line), 240)


class GlyphCap(unittest.TestCase):
    def test_store_capped_at_128_kb(self):
        h = rd("glyph_cache_logic.h")
        self.assertIn("#define GC_CHUNKS 4 ", h)
        self.assertIn("#define GC_CHUNK (32 * 1024)", h)
