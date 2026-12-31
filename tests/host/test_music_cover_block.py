"""27 Dec 16:56 ladder (Music, a camera clip, then Gallery took PSRAM's largest piece to 32 KB, then a freeze): Music's
pictures all go as it closes; the playing song's cover alone is kept, in its own ART_N x ART_N block taken once at boot
from PSRAM's top and never freed, and shown on Music's first frame when it is still the playing song's. Another song
since: its cover from the card copy or the bridge, never the old one. Logged: "music cover: N ms from open, source ..."."""
import pathlib, re, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
MUSIC = (M / "music.c").read_text()


def body(src, sig):
    i = src.index(sig)
    return src[i:src.index("\n}\n", i)]


class OneWaits(unittest.TestCase):
    def test_only_the_newest_playing_cover_waits(self):
        t = (pathlib.Path(__file__).resolve().parents[2] / 'firmware/main/music.c').read_text()
        t = t[t.index('static bool inbox_put('):]
        self.assertLess(t.index('if (n == ART_N && !card)'), t.index('slot = i; break;'))
        self.assertIn('heap_caps_free(s_inbox[i].px); s_inbox[i].px = NULL;', t[:1500])


class CoverBlock(unittest.TestCase):
    def test_taken_once_at_boot_never_freed(self):
        self.assertIn("s_cfix = psram_top_alloc(ART_N * ART_N * 2);", body(MUSIC, "void music_init(void)"))
        self.assertEqual(MUSIC.count("s_cfix = "), 1)
        self.assertNotRegex(MUSIC, r"(heap_caps_free|bigbuf_put|pic_free)\(\s*&?s_cfix\b")
        self.assertIn('#include "psram_top.h"', MUSIC)

    def test_close_frees_all_but_the_block(self):
        h = body(MUSIC, "void music_hidden(void)")
        self.assertIn("memcpy(s_cfix, s_artpic.px, ART_N * ART_N * 2)", h)
        self.assertLess(h.index("memcpy(s_cfix, s_artpic.px"), h.index("pic_free(&s_artpic.px"))
        for freed in ("pc_only(0);", "jpg_drop();", "bands_free();", "ring_cache_free();", "pic_free(&s_thumb[k].px"):
            self.assertIn(freed, h)
        t = body(MUSIC, "static void take_pics(void)")
        self.assertIn("memcpy(s_cfix, p.px, ART_N * ART_N * 2); s_cfix_key = p.key;", t)   # came in after close
        self.assertNotIn("pc_put(p.key", t)

    def test_shown_on_first_frame_only_if_same_song(self):
        c = body(MUSIC, "static void cover_from_block(void)")
        self.assertIn("music_pic_key(art) != s_cfix_key) return;", c)
        self.assertIn("lv_image_set_src(s_art, &s_cfix_dsc);", c)
        self.assertIn('use_log("music cover: %d ms from open, source kept"', c)
        o = body(MUSIC, "void music_shown(void)")
        self.assertIn("cover_from_block();", o)
        self.assertLess(o.index("s_open_us = esp_timer_get_time();"), o.index("cover_from_block();"))
        self.assertIn("s_cfix_shown = 0;", body(MUSIC, "static void art_show("))   # a new song's cover replaces it

    def test_worker_asks_nothing_for_the_shown_one(self):
        self.assertIn("s_cfix_shown && music_pic_key(want) == s_cfix_shown", MUSIC)

    def test_source_logged(self):
        self.assertIn('p.src == PIC_KEPT ? "kept" : p.src == PIC_CARD ? "card" : "bridge"', MUSIC)
        f = body(MUSIC, "static uint16_t *fetch_px(")
        self.assertIn("uint8_t src = ok ? PIC_KEPT : PIC_CARD;", f)
        self.assertIn("src = PIC_BRIDGE;", f)
        self.assertIn("inbox_put(id, music_pic_key(id), n, px, card, src)", body(MUSIC, "static bool fetch_pic("))
        # the card copy before the bridge (Recent covers too: the visible ones are asked for first)
        self.assertLess(f.index("cover_kept(key, n, &len)"), f.index("/music/art?"))


if __name__ == "__main__":
    unittest.main()
