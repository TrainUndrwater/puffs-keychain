#include "earlier_talk.h"

#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "earlier_logic.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "mac_status.h"
#include "mailcal.h"
#include "mynotes.h"
#include "sdkconfig.h"
#include "storage.h"
#include "test.h"
#include "use_log.h"
#include "wallclock.h"

#if CONFIG_PUFFS_LIVE_VOICE
#define READ_MS 60   // a card slower than this: the talk begins without it

// The file's end, read anew each time: a history that was cleared is gone here too. -1: none, or not in time
static int tail_read(char *buf, bool *cut)
{
    int64_t t0 = esp_timer_get_time();
    int fd = open(STORAGE_ROOT "/puffs/chat.txt", O_RDONLY);
    struct stat st;
    int n = -1;
    if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 0) {
        int want = st.st_size > EARLIER_READ ? EARLIER_READ : (int)st.st_size, k = 1;
        *cut = st.st_size > want;
        n = lseek(fd, st.st_size - want, SEEK_SET) < 0 ? -1 : 0;
        while (n >= 0 && n < want && (k = read(fd, buf + n, want - n > 2048 ? 2048 : want - n)) > 0) {
            n += k;
            if (n < want && esp_timer_get_time() - t0 > READ_MS * 1000) k = -1;
            if (k < 0) break;
        }
        if (n < want) n = -1;
    }
    if (fd >= 0) close(fd);
    return n;
}

char *earlier_talk_for_call(void)
{
    bool cams = mac_live_video(), mail = mac_live_alerts();   // the switches as the Mac last told them; not told yet: no
    if ((!cams && !mynotes_ready()) || !storage_ready() || !wallclock_valid() || test_no_history()) return NULL;   // (either one: "voice_personal" is on)
    char *buf = heap_caps_malloc(EARLIER_READ + 1, MALLOC_CAP_SPIRAM), *out = heap_caps_malloc(EARLIER_MAX, MALLOC_CAP_SPIRAM);
    bool cut = false;
    int n = buf && out ? tail_read(buf, &cut) : -1;
    earlier_n_t c = { 0, 0, -1 };
    size_t k = n > 0 ? earlier_text(buf, (size_t)n, cut, time(NULL), mail, cams, out, EARLIER_MAX, &c) : 0;
    if (buf) memset(buf, 0, EARLIER_READ + 1);
    heap_caps_free(buf);
    use_log("earlier talk: %d lines, %d bytes, %d min ago", c.lines, c.bytes, c.min);
    if (k) return out;
    heap_caps_free(out);
    return NULL;
}
#endif
