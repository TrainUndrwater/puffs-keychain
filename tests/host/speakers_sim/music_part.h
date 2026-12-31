// What Music's voice part needs around it (test_rooms_no_mac.py puts the real code from music.c after this). The Recent
// list is one made-up entry; what a speaker says goes into s_d as parse_summary would
#include "sonos_direct.h"
#include "sonos_test.h"
#include "sonos_parse.h"
#include "sonos_find.h"
#include "sonos_find_logic.h"
#include "sonos_rooms_logic.h"
#include "music_logic.h"
#include "music_log.h"
#include <stdatomic.h>
#include "music_ask_logic.h"
static const char *TAG = "music";
#define MAX_ROOMS 10
#define MAX_MEMBERS 9
#define VOL_CAP 100
#define FAST_POLL_MS 4000
typedef struct { char id[12], title[64]; } mrec_t;
typedef struct { char room[40], title[96], artist[64], container[64], state[12], error[96]; int volume, nmem; bool ok; } mnow_t;
static struct { mnow_t now; mrec_t rec[2]; int nrec; bool fresh_now; } s_dd, *s_d = &s_dd;
static atomic_uint s_asked;
__attribute__((unused)) static bool s_open;
static int s_mu, s_vol_cap;
static int64_t s_fast_until, s_played_ms;
static int sync_rssi(void) { return -70; }
static char *s_rec_json = "x";
static char s_play_uri[600], s_play_meta[3072];
static bool recents_from_card(char *b) { (void)b; return false; }
static void recents_keep(const char *b, bool s) { (void)b; (void)s; }
static bool recents_learn(void) { return false; }
static void recents_show(char *b) { (void)b; }
static bool recent_uri(const char *id) { (void)id; strcpy(s_play_uri, "x-rincon-cpcontainer:made-up"); return true; }
static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static bool direct_state(char *b)
{
    static char out[32 * 1024];
    (void)b;
    if (sd_summary(out, sizeof(out), false) <= 0) return false;
    snprintf(s_d->now.room, sizeof(s_d->now.room), "%s", sd_room());
    const char *p = strstr(out, "\"state\":\""), *m = strstr(out, "\"members\":["), *e = m ? strchr(m, ']') : NULL;
    snprintf(s_d->now.state, sizeof(s_d->now.state), "%.*s", p ? (int)strcspn(p + 9, "\"") : 0, p ? p + 9 : "");
    s_d->now.nmem = 0;
    for (const char *q = m; q && q < e; q++) s_d->now.nmem += *q == '{';
    return true;
}
