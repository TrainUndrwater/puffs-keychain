#include "camplay_logic.h"
#include <stdio.h>
#include <string.h>

static inline uint16_t px565(const uint8_t *c)
{
    return (uint16_t)(((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3));
}

void camplay_pack565(const uint8_t *rgb, uint16_t *out, int n)
{
    if (!rgb || !out || n <= 0) return;
    if ((((uintptr_t)rgb | (uintptr_t)out) & 3) == 0) {
        // 4 pixels = 12 bytes = 3 words in, 2 words out (little-endian, as on the S3)
        for (; n >= 4; n -= 4, rgb += 12, out += 4) {
            uint32_t w0, w1, w2;
            memcpy(&w0, rgb, 4); memcpy(&w1, rgb + 4, 4); memcpy(&w2, rgb + 8, 4);
            uint32_t p0 = ((w0 & 0xF8) << 8) | ((w0 >> 5) & 0x7E0) | ((w0 >> 19) & 0x1F);
            uint32_t p1 = ((w0 >> 16) & 0xF800) | ((w1 & 0xFC) << 3) | ((w1 >> 11) & 0x1F);
            uint32_t p2 = ((w1 >> 8) & 0xF800) | ((w1 >> 21) & 0x7E0) | ((w2 >> 3) & 0x1F);
            uint32_t p3 = (w2 & 0xF800) | ((w2 >> 13) & 0x7E0) | (w2 >> 27);
            uint32_t o0 = p0 | (p1 << 16), o1 = p2 | (p3 << 16);
            memcpy(out, &o0, 4); memcpy(out + 2, &o1, 4);
        }
    }
    for (; n > 0; n--, rgb += 3) *out++ = px565(rgb);
}

int camplay_next_step(bool on, bool worker, bool held, bool ready, bool talk_holds, bool behind, long long due_in_ms)
{
    if (!on || worker) return CAMPLAY_STEP_SLEEP;   // poked when a clip starts or comes back from the worker
    if (held) return 20;                            // the worker finishing a frame it took
    if (ready) return 15;                           // a frame waits for the main loop's look (another size)
    if (talk_holds) return 200;                     // an ask has the Wi-Fi and the clip isn't on the card
    if (behind) return CAMPLAY_STEP_SLEEP;          // poked as each downloaded frame lands
    if (due_in_ms > 500) return 500;
    return due_in_ms > 0 ? (int)due_in_ms : 0;
}

bool camplay_go(int have, int total, int got, int spent_ms)
{
    if (have <= 0) return false;
    if (have >= total || spent_ms >= CAMPLAY_GO_MAX_MS) return true;
    if (got <= 0 || spent_ms < 0) return false;   // how fast they come isn't known yet
    // the last one is what it could stand for: in before its turn
    return (long long)(total - have) * spent_ms / got <= (long long)(total - 1) * CAMPLAY_GO_FRAME_MS;
}

int camplay_jpg_cap(int len, int max)
{
    if (len <= 0 || len > max) return 0;
    int cap = (len + 16383) / 16384 * 16384;
    if (cap < 48 * 1024) cap = 48 * 1024;
    return cap > max ? max : cap;
}

static int avg(int sum, int n)
{
    int a = n > 0 ? sum / n : 0;
    return a < 0 ? 0 : a > 99999 ? 99999 : a;
}

int camplay_time_line(char *out, size_t cap, int frames, int fetch_ms, int decode_ms, int lock_ms, int shown, int span_ms)
{
    if (!out || cap == 0) return 0;
    if (frames < 0) frames = 0;
    if (frames > 9999) frames = 9999;
    if (shown > 9999) shown = 9999;
    float fps = shown > 1 && span_ms > 0 ? (shown - 1) * 1000.0f / span_ms : 0.0f;
    if (fps > 999.0f) fps = 999.0f;
    int n = snprintf(out, cap, "camera clip time: %d frames, each fetch %d ms, decode %d, lock wait %d; %.1f fps shown",
                     frames, avg(fetch_ms, frames), avg(decode_ms, frames), avg(lock_ms, shown > 0 ? shown : 0), fps);
    return n < 0 ? 0 : n;
}

bool camplay_pair_gives_up(int waited_ms) { return waited_ms >= CAMPLAY_PAIR_WAIT_MS; }
bool camplay_pair_futile(bool pal_active, bool pal_released) { return !pal_active || pal_released; }

void camplay_ahead_was(camplay_ahead_t *a, int waited_ms)
{
    if (waited_ms < CAMPLAY_AHEAD_LATE_MS) { a->late = 0; return; }
    if (++a->late >= 2) { a->late = 1; a->skip = CAMPLAY_AHEAD_SKIP; }   // (tried again after that: one more late one is enough)
}
bool camplay_ahead_ask(camplay_ahead_t *a)
{
    if (a->skip <= 0) return true;
    a->skip--;
    return false;
}
