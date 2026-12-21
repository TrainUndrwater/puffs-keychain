"""The echo canceller's cleaned-audio FIFO never writes past its buffer (17 Dec 10:41 and 10:42: two
panics while a voice played, the PSRAM heap broken by a 128-byte overrun of the one-chunk-plus-one-frame
buffer). Drives the real aec_fifo.h exactly as aec_frame does, with guard words after the buffer."""
import os, subprocess, tempfile, unittest

ROOT = os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main')
PROG = r'''
#include <stdio.h>
#include "aec_fifo.h"
int main(void) {
    int chunks[] = { 160, 256, 320, 512, 480, 1024 };
    for (int c = 0; c < 6; c++) {
        int chunk = chunks[c], frame = 320, cap = aec_fifo_cap(chunk, frame), n = 0, acc = 0, peak = 0;
        int16_t mem[4096 + 64], out[1024], mono[320];
        for (int i = 0; i < 64; i++) mem[cap + i] = 0x5A5A;
        for (int i = 0; i < chunk; i++) out[i] = 7;
        for (int f = 0; f < 5000; f++) {
            for (int i = 0; i < frame; i++) if (++acc == chunk) { n = aec_fifo_push(mem, cap, n, out, chunk); acc = 0; if (n > peak) peak = n; }
            if (n >= frame) { memcpy(mono, mem, sizeof(mono)); n -= frame; memmove(mem, mem + frame, n * sizeof(int16_t)); }
        }
        for (int i = 0; i < 64; i++) if (mem[cap + i] != 0x5A5A) { printf("OVERRUN %d\n", chunk); return 1; }
        if (peak > cap) { printf("PEAK %d %d\n", chunk, peak); return 1; }
        printf("%d ok peak %d cap %d\n", chunk, peak, cap);
    }
    /* a push bigger than the room keeps the newest */
    int16_t b[8] = {0}, x[12]; for (int i = 0; i < 12; i++) x[i] = i;
    int n = aec_fifo_push(b, 8, 5, x, 12);
    if (n != 8 || b[0] != 4 || b[7] != 11) { printf("BIG\n"); return 1; }
    return 0;
}
'''

class AecFifoNoOverrun(unittest.TestCase):
    def test_fifo_stays_inside(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = os.path.join(d, 't.c'), os.path.join(d, 't')
            open(src, 'w').write(PROG)
            subprocess.run(['cc', '-O1', '-Wall', '-I', ROOT, src, '-o', exe], check=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout)

    def test_audio_uses_it(self):
        a = open(os.path.join(ROOT, 'audio.c')).read()
        self.assertIn('#include "aec_fifo.h"', a)
        self.assertIn('heap_caps_malloc(aec_fifo_cap(s_aec_chunk, FRAME_SAMPLES) * sizeof(int16_t)', a)
        self.assertIn('s_clean_n = aec_fifo_push(s_clean, aec_fifo_cap(s_aec_chunk, FRAME_SAMPLES), s_clean_n, s_aec_out, s_aec_chunk);', a)
        self.assertNotIn('memcpy(s_clean + s_clean_n', a)

if __name__ == '__main__':
    unittest.main()


class VoiceSampleNoEchoCanceller(unittest.TestCase):
    """A Settings voice sample plays without the echo canceller (17 Dec: Settings went janky while one played)."""
    def test_sample_skips_aec(self):
        a = open(os.path.join(ROOT, 'audio.c')).read()
        v = open(os.path.join(ROOT, 'voices.c')).read()
        self.assertIn('void audio_speaker_sample(bool on)', a)
        # (since 21 Dec a live call may open it too; a sample never does)
        self.assertIn('bool over = live || (TALK_OVER_ON && s_spk_held && !s_spk_sample);', a)
        self.assertIn('if (over && (s_aec || aec_open())) {', a)
        self.assertIn('audio_speaker_sample(true);', v)
        self.assertIn('if (spk) audio_speaker_sample(false);', v)
        self.assertNotIn('audio_speaker_on(true)', v)
