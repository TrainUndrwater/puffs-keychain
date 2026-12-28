#include "arena.h"
#include "arena_logic.h"
#include "bigbuf_logic.h"   // BB_SIZE
#include "esp_timer.h"
#include "use_log.h"

static arena_log_t s_log;   // (display lock: every caller holds it)
static bool s_one;
static int64_t ms(void) { return esp_timer_get_time() / 1000; }
static void say(unsigned was, unsigned now, unsigned who, size_t bytes)
{
    char line[112];
    if (arena_line(&s_log, was, now, who, bytes, ms(), line, sizeof(line))) use_log("%s", line);
}
void arena_lend(unsigned who, bool on)
{
    unsigned was = sprites_lent_to();
    sprites_release_frames_for(who, on);
    say(was, sprites_lent_to(), who, 2 * BB_SIZE);
}
bool arena_lend_one(bool on, size_t need)
{
    bool ok = sprites_lend_one(on, need);
    bool now = on && ok;
    if (now != s_one) say(s_one ? ARENA_ONE : 0, now ? ARENA_ONE : 0, ARENA_ONE, BB_SIZE);
    s_one = now;
    return ok;
}
