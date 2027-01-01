// month_count.c: see month_count.h
#include "month_count.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include "cJSON.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "live.h"
#include "mac_status.h"
#include "storage.h"
#include "use_log.h"

#define FILE_PATH STORAGE_ROOT "/puffs/month"
#define SETTLED_MS 10000                 // a talk's first seconds: no card
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static EXT_RAM_BSS_ATTR mo_t s_m;        // s_mux
static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
#define WITH(...) do { const int32_t m = mo_month(time(NULL)); const int64_t t = now_ms(); const int c = mac_status_checks(); (void)t; (void)c; \
                       portENTER_CRITICAL(&s_mux); __VA_ARGS__; portEXIT_CRITICAL(&s_mux); } while (0)

void month_init(void)
{
    static const char *const F[] = { FILE_PATH, FILE_PATH ".part" };   // the second: the power went between its two names
    for (int i = 0; i < 2; i++) {
        FILE *f = fopen(F[i], "rb");
        mo_file_t x;                     // (the first day's is shorter)
        if (!f) continue;
        const size_t n = fread(&x, 1, sizeof(x), f);
        fclose(f);
        if (mo_unpack(&s_m.k, &x, n)) return;
    }
}
bool month_ok(int need) { bool ok; WITH(ok = mo_ok(&s_m, m, need)); return ok; }
void month_spend(int usd) { WITH(mo_spend(&s_m, m, usd)); }
void month_asked(bool sent, int status, const char *json, int n, int in, int out)
{
    if (!sent || status >= 300) return;
    const int usd = status == 200 && n > 0 ? mo_usage(json, (size_t)n) : -1;
    month_spend(usd < 0 ? mo_ask_guess(in, out) : usd);
}
void month_talk_begin(void) { WITH(mo_begin(&s_m, m, t)); }
void month_talk_event(const char *json, size_t n, bool *search)
{
    const int usd = mo_talk_event(json, n, search);
    if (usd) month_spend(usd);
}
bool month_talk_full(void) { bool full; WITH(full = mo_talk_full(&s_m, m, t)); return full; }
void month_talk_carry(void) { WITH(mo_carry(&s_m, m, t, c)); }
void month_talk_end(void) { WITH(mo_end(&s_m, m, t, c)); }
void month_say(char *out, size_t n) { mo_t x; int32_t on; WITH(mo_tick(&s_m, m, t, c); x = s_m; on = m); mo_say(&x, on, out, n); }
static int num(const cJSON *o, const char *k) { const cJSON *v = cJSON_GetObjectItem(o, k); return cJSON_IsNumber(v) ? v->valueint : -1; }
void month_heard(const cJSON *oa)
{
    static bool told;
    if (!cJSON_IsObject(oa)) {
        int mac;
        WITH(mac = s_m.k.mac);
        if (!told) use_log("month count: the Mac doesn't say its own sum (an older bridge), $%d.%02d of it known", mac / 1000000, mac / 10000 % 100);
        told = true;
        return;
    }
    const int ym = num(oa, "month"), mac = num(oa, "mac"), puffs = num(oa, "puffs");
    WITH(mo_heard(&s_m, m, ym, mac, puffs));
}

void month_tick(void)
{
    mo_kept_t k;
    bool due;
    const bool talk = live_busy();       // the Mac's sum grows all through one: written after it
    WITH(mo_tick(&s_m, m, t, c); due = (s_m.dirty || (s_m.news && !talk)) && !(s_m.on && t - s_m.began < SETTLED_MS); k = s_m.k);
    if (!storage_ready()) WITH(mo_saved(&s_m, &k));   // no card to lose anything
    if (!due || !storage_ready() || live_state() == LIVE_CONNECTING) return;
    WITH(k = s_m.k; s_m.dirty = s_m.news = false);
    mo_file_t x;
    mo_pack(&x, &k);
    FILE *f = fopen(FILE_PATH ".part", "wb");
    bool ok = f && fwrite(&x, 1, sizeof(x), f) == sizeof(x);
    if (f && fclose(f) != 0) ok = false;
    if (ok) { unlink(FILE_PATH); ok = rename(FILE_PATH ".part", FILE_PATH) == 0; }
    WITH(if (ok) mo_saved(&s_m, &k); else s_m.dirty = true);   // again in 5 s
    static bool told;
    if (ok || !told) use_log("month count: $%d.%02d by Puffs itself, $%d.%02d by the Mac, of $%d%s%s", (int)(k.usd / 1000000), (int)(k.usd / 10000 % 100),
                             (int)(k.mac / 1000000), (int)(k.mac / 10000 % 100), MO_CAP / 1000000,
                             k.loose ? ", some before the clock was set" : "", ok ? "" : ", not on the card");
    told = !ok;
}
#endif
