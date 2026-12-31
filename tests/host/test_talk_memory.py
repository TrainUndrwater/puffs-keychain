"""What a talk about drawings holds (Puffs, 30 Dec: made ahead 94-106 ms, 50-54 before the small copy; internal RAM down to
18 KB, its largest block 8, while a moving one was made). The small copy reads its picture's shape back from the parts and
comes out the same to the byte; the SD card's driver takes 4 KB for itself, not 8, in a talk under Messages."""
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
WAS = r"""
void was(uint8_t *out, int sw, int sh, const uint16_t *src, int s, const media_pic_t *m, int iw, int h, int r, int tail, int up)
{
    uint16_t *rgb = (uint16_t *)out;
    uint8_t *alpha = out + sw * sh * 2;
    int off = (h < iw ? iw - h : 0) / 2;   // (media_pic_make's crop)
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
            uint32_t R = 0, G = 0, B = 0, n = 0, A = 0;
            for (int j = 0; j < 9; j++) {   // nine points of its square
                int px = (6 * x + 2 * (j % 3) + 1) * iw / (6 * sw), py = (6 * y + 2 * (j / 3) + 1) * h / (6 * sh);
                uint8_t a = media_bubble_alpha(px, py, iw, h, r, tail, up);
                A += a;
                uint16_t c = 0;
                bool in = src != NULL;
                if (src) c = src[(size_t)((py + off) * s / iw) * s + px * s / iw];
                else for (int i = 0; a && i < MEDIA_PARTS && !in; i++) {   // (outside its shape the parts hold nothing)
                    media_part_t q = media_part(i, iw, h, r, tail);
                    if (px < q.x || px >= q.x + q.w || py < q.y || py >= q.y + q.h || !m->p[i]) continue;
                    c = ((const uint16_t *)m->p[i])[(size_t)(py - q.y) * q.w + px - q.x];
                    in = true;
                }
                if (in) { R += c >> 11; G += (c >> 5) & 63; B += c & 31; n++; }
            }
            rgb[y * sw + x] = n ? (uint16_t)((R + n / 2) / n << 11 | (G + n / 2) / n << 5 | (B + n / 2) / n) : 0;
            alpha[y * sw + x] = (uint8_t)(A / 9);
        }
}
"""
MAIN = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cam_alert_logic.h"
static int asked;
static uint8_t counted(int x, int y, int iw, int h, int r, int tail, int up) { asked++; return media_bubble_alpha(x, y, iw, h, r, tail, up); }
#define media_bubble_alpha counted
%s
#undef media_bubble_alpha
static uint8_t a[72 * 72 * 3], b[72 * 72 * 3];
static uint16_t src[464 * 464];
int main(void)
{
    struct { int sw, sh, iw, h, r, tail; } k[] = { { 60, 60, 287, 274, 27, -13 }, { 72, 52, 379, 274, 27, 13 }, { 72, 52, 379, 274, 40, 13 } };
    int sides[] = { 464, 155 };
    for (int i = 0; i < 464 * 464; i++) src[i] = (uint16_t)(i * 2654435761u >> 11);
    for (int i = 0; i < 3; i++) for (int s = 0; s < 2; s++) for (int how = 0; how < 7; how++) {   // from its parts; from src; a part missing
        media_pic_t m;
        if (!media_pic_alloc(&m, k[i].iw, k[i].h, k[i].r, k[i].tail)) return 1;
        media_pic_make(&m, k[i].iw, k[i].h, k[i].r, k[i].tail, 24, src, sides[s]);
        if (how >= 3) { free(m.p[how - 3]); m.p[how - 3] = NULL; }
        const uint16_t *from = how == 1 || how == 2 ? src : NULL;
        const media_pic_t *pic = how == 2 ? NULL : &m;
        memset(a, 1, sizeof(a)); memset(b, 1, sizeof(b));
        was(a, k[i].sw, k[i].sh, from, sides[s], pic, k[i].iw, k[i].h, k[i].r, k[i].tail, 24);
        media_small_make(b, k[i].sw, k[i].sh, from, sides[s], pic, k[i].iw, k[i].h, k[i].r, k[i].tail, 24);
        printf("%%s\n", memcmp(a, b, sizeof(a)) ? "differs" : "same");
        media_pic_free(&m);
    }
    return 0;
}
""" % WAS


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Small(unittest.TestCase):
    def test_the_same_to_the_byte(self):
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d) / "t.c"
            c.write_text(MAIN)
            subprocess.run(["cc", "-O1", "-w", "-fsanitize=undefined,address", "-I", str(FW), str(c), str(FW / "cam_alert_logic.c"), "-lm", "-o", d + "/t"], check=True)
            o = subprocess.run([d + "/t"], capture_output=True, text=True, check=True).stdout.split()
        self.assertEqual(o, ["same"] * 42)

    def test_its_shape_is_read_back(self):   # worked out only when there are no parts to read
        s = body((FW / "cam_alert_logic.c").read_text(), "void media_small_make(")
        self.assertEqual(s.count("media_bubble_alpha("), 1)
        self.assertIn("src || !p ? media_bubble_alpha(", s)


class Card(unittest.TestCase):
    def test_small_only_in_a_talk_under_messages(self):
        s = (FW / "sprites.c").read_text()
        self.assertIn("board_card_small(calm_call_live(live_mem_state()) && nav_sheet_covers_home());", s)
        self.assertEqual(s.count("board_card_small("), 1)

    def test_its_sizes(self):   # half, and back to the driver's own; no card: nothing
        f = body((FW / "board.c").read_text(), "void board_card_small(bool small)")
        n = re.search(r"#define CARD_PIECE (\d+)", (FW / "board.c").read_text())[1]
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d) / "t.c"
            c.write_text("#include <stdbool.h>\n#include <stdio.h>\n#include <stddef.h>\ntypedef struct { struct { size_t unaligned_multi_block_rw_max_chunk_size; } host; } sdmmc_card_t;\n"
                         f"static sdmmc_card_t *bsp_sdcard;\n#define CARD_PIECE {n}\n" + f +
                         "int main(void) { board_card_small(true); sdmmc_card_t c = { { 16 } }; bsp_sdcard = &c; for (int i = 1; i >= 0; i--) { board_card_small(i);"
                         ' printf("%d ", (int)c.host.unaligned_multi_block_rw_max_chunk_size * 512); } return 0; }')
            subprocess.run(["cc", "-w", str(c), "-o", d + "/t"], check=True)
            self.assertEqual(subprocess.run([d + "/t"], capture_output=True, text=True, check=True).stdout, "4096 8192 ")


class Closed(unittest.TestCase):
    def test_a_closed_full_view_gives_its_block_back_in_a_talk(self):   # else kept 3 s for the next picture opened
        s = body((FW / "cam_alert.c").read_text(), "static void free_all(void)")
        self.assertIn("if (calm_call_live(live_mem_state())) bigbuf_drop(s_px); else bigbuf_put(s_px);", s)
        s = (FW / "sprites.c").read_text()   # and what its slide and its decoder kept, once the face has its own two again
        self.assertIn('if (was_out && calm_call_live(live_mem_state())) bigbuf_trim_all();\n    if (was_out) { mem_note("face frames back")', s)


if __name__ == "__main__":
    unittest.main()
