#include "wifi_roam_logic.h"
#include <stdio.h>
#include <string.h>
#include <stddef.h>

join_kind_t roam_join_kind(int last_rssi, int last_channel, int full_fails)
{
    if (full_fails >= ROAM_FULL_FAILS) return JOIN_PLAIN;
    if (last_channel > 0 && last_rssi != 0 && last_rssi >= ROAM_GOOD_RSSI) return JOIN_FAST_CHANNEL;
    return JOIN_ALL_BY_SIGNAL;
}

bool roam_should_look(roam_t *r, int rssi, int64_t now_ms, bool idle, bool settled)
{
    if (rssi == 0 || rssi >= ROAM_WEAK_RSSI) { r->weak_since = 0; return false; }   // 0: not connected
    if (!r->weak_since) r->weak_since = now_ms ? now_ms : 1;
    if (!idle || !settled || now_ms < ROAM_BOOT_MS) return false;
    if (now_ms - r->weak_since < ROAM_WEAK_MS) return false;
    int gap = rssi <= ROAM_POOR_RSSI ? ROAM_POOR_GAP_MS : ROAM_GAP_MS;
    if (r->last_look && now_ms - r->last_look < gap) return false;
    r->last_look = now_ms;
    return true;
}

bool roam_held_note(const roam_t *r, int rssi, int64_t now_ms, bool idle, bool settled, int64_t *last_note)
{
    if (rssi == 0 || rssi >= ROAM_WEAK_RSSI || !r->weak_since) return false;   // not weak
    if (idle && settled) return false;                                         // not held back: roam_should_look decides
    if (now_ms < ROAM_BOOT_MS || now_ms - r->weak_since < ROAM_WEAK_MS) return false;   // no look due yet anyway
    if (*last_note && now_ms - *last_note < ROAM_GAP_MS) return false;
    *last_note = now_ms;
    return true;
}

bool roam_upload_active(int puts_open, int64_t last_put_ms, int64_t now_ms)
{
    return puts_open > 0 || (last_put_ms && now_ms - last_put_ms < ROAM_UPLOAD_QUIET_MS);
}

bool roam_look_before_upload(roam_t *r, bool upload_active, int rssi, int64_t now_ms, bool idle, bool settled)
{
    if (upload_active || rssi == 0 || rssi >= ROAM_WEAK_RSSI) return false;   // not the first PUT, or not weak
    if (!idle || !settled || now_ms < ROAM_BOOT_MS) return false;
    r->last_look = now_ms;
    return true;
}

int roam_pick(const int8_t *rssi, const bool *is_current, int n, int cur_rssi)
{
    int best = -1;
    for (int i = 0; i < n; i++)
        if (!is_current[i] && (best < 0 || rssi[i] > rssi[best])) best = i;
    return best >= 0 && rssi[best] >= cur_rssi + ROAM_BETTER_DB ? best : -1;
}

char roam_label(const uint8_t bssid[6], uint8_t seen[][6], int *n_seen, int max)
{
    for (int i = 0; i < *n_seen; i++)
        if (!memcmp(seen[i], bssid, 6)) return (char)('A' + i);
    if (*n_seen >= max) return '?';
    memcpy(seen[*n_seen], bssid, 6);
    return (char)('A' + (*n_seen)++);
}

void roam_guard_moved(roam_guard_t *g)
{
    g->armed = true;
    g->down_ms = 0;
}

void roam_guard_up(roam_guard_t *g, bool moved_join)
{
    if (!moved_join) g->armed = false;   // a join of its own choosing worked: the move isn't to blame
    g->down_ms = 0;
}

bool roam_guard_tick(roam_guard_t *g, int dt_ms, bool wifi_on, bool connected)
{
    if (!g->armed || !wifi_on || connected) return false;   // Wi-Fi switched off isn't a failed join
    g->down_ms += dt_ms;
    if (g->down_ms < ROAM_GIVE_UP_MS) return false;
    g->armed = false;
    return true;
}

bool roam_off_this_build(const uint8_t *stored, int n, const uint8_t elf_sha[32])
{
    return stored && n == ROAM_OFF_ID && !memcmp(stored, elf_sha, ROAM_OFF_ID);
}

roam_mv_kind_t roam_moving_look(roam_mv_t *m, bool carried, int64_t carry_end, int rssi, int64_t now_ms, bool idle,
                                bool after_busy)
{
    if (carried) {
        bool weak = rssi != 0 && rssi < ROAM_MOVING_RSSI;
        if (!weak || !idle || now_ms < ROAM_BOOT_MS) return LOOK_NONE;
        if (m->last_look && now_ms - m->last_look < ROAM_MOVING_GAP_MS) return LOOK_NONE;
        m->last_look = now_ms;
        return LOOK_MOVING;
    }
    if (!carry_end || carry_end == m->after_done || now_ms - carry_end < ROAM_AFTER_STOP_MS) return LOOK_NONE;
    if (after_busy && now_ms - carry_end < ROAM_AFTER_LATE_MS) return LOOK_NONE;   // a call, a recording, a search
    m->after_done = carry_end;
    if (after_busy || now_ms < ROAM_BOOT_MS || rssi == 0 || rssi > ROAM_STILL_SKIP_RSSI) return LOOK_NONE;
    m->last_look = now_ms;
    return LOOK_AFTER_MOVING;
}

int roam_avg_get(const roam_avg_t *a)
{
    if (!a->n) return 0;
    int sum = 0;
    for (int i = 0; i < a->n; i++) sum += a->s[i];
    return sum < 0 ? (sum - a->n / 2) / a->n : (sum + a->n / 2) / a->n;   // to the nearest dB
}

int roam_avg_add(roam_avg_t *a, int rssi)
{
    if (!rssi) { a->n = a->i = 0; return 0; }
    a->s[a->i] = (int8_t)rssi;
    a->i = (uint8_t)((a->i + 1) % ROAM_AVG_N);
    if (a->n < ROAM_AVG_N) a->n++;
    return roam_avg_get(a);
}

uint16_t roam_chans_learn(uint16_t known, uint16_t heard, bool full)
{
    heard &= 0x7ffe;   // channels 1..14
    if (!heard) return known;
    return full ? heard : (uint16_t)(known | heard);
}

static int joined_db(const int8_t *s1, const int8_t *s2, int cur, int cur_avg)   // 0: not known
{
    int ref = cur_avg;   // the joined AP: the averaged signal, or how the scans heard it if that's higher
    int hs = 0, hn = 0;
    if (s1[cur]) { hs += s1[cur]; hn++; }
    if (s2[cur]) { hs += s2[cur]; hn++; }
    if (hn) {
        int heard = hs < 0 ? (hs - hn / 2) / hn : hs / hn;
        if (!ref || heard > ref) ref = heard;
    }
    return ref;
}
static int bar_db(int ref, bool still)
{
    return still ? ROAM_STILL_BETTER_DB : ref <= ROAM_POOR_RSSI ? ROAM_POOR_BETTER_DB : ROAM_BETTER_DB;
}
int roam_bar_db(const int8_t *s1, const int8_t *s2, int n, int cur, int cur_avg, bool still)
{
    int ref = cur < 0 || cur >= n ? cur_avg : joined_db(s1, s2, cur, cur_avg);
    return ref ? bar_db(ref, still) : bar_db(ROAM_WEAK_RSSI, still);
}
static int pick2(const int8_t *s1, const int8_t *s2, int n, int cur, int cur_avg, bool still, int better)   // better 0: by how weak it is
{
    if (cur < 0 || cur >= n) return -1;
    int ref = joined_db(s1, s2, cur, cur_avg);
    if (!ref) return -1;
    int best = -1, best_v = 0;
    for (int i = 0; i < n; i++) {
        if (i == cur || !s1[i] || !s2[i]) continue;   // heard in both scans, or not at all
        int v = still ? (s1[i] + s2[i]) : 2 * (s1[i] < s2[i] ? s1[i] : s2[i]);   // doubled: no rounding
        if (best < 0 || v > best_v) { best = i; best_v = v; }
    }
    if (better == ROAM_LOCK_BETTER_DB && ref <= ROAM_POOR_RSSI) better = ROAM_MOVING_BETTER_DB;   // dying: no lock
    int need = 2 * (ref + (better ? better : bar_db(ref, false)));
    return best >= 0 && best_v >= need ? best : -1;
}
int roam_pick2(const int8_t *s1, const int8_t *s2, int n, int cur, int cur_avg, bool still)
{
    return pick2(s1, s2, n, cur, cur_avg, still, still ? ROAM_STILL_BETTER_DB : 0);
}
int roam_moving_bar(int64_t moved_at, int64_t now_ms)
{
    return moved_at && now_ms - moved_at < ROAM_LOCK_MS ? ROAM_LOCK_BETTER_DB : ROAM_MOVING_BETTER_DB;
}
int roam_pick_moving(const int8_t *s1, const int8_t *s2, int n, int cur, int live, int64_t moved_at, int64_t now_ms)
{
    return pick2(s1, s2, n, cur, live, false, roam_moving_bar(moved_at, now_ms));
}
bool roam_hold(int64_t *since, bool in_hand, int rssi, int64_t now_ms)
{
    if (!in_hand || rssi > ROAM_HOLD_WEAK_RSSI) { *since = 0; return in_hand; }
    if (!*since) *since = now_ms;
    return now_ms - *since < ROAM_HOLD_WEAK_MS;
}
bool roam_moving_full_ok(int64_t full_at, int64_t now_ms) { return !full_at || now_ms - full_at >= ROAM_MOVING_FULL_MS; }

int roam_look_text(char *out, int n, const char *kind, int rssi, int avg, const char *mode, int scans, int scan_ms,
                   int total_ms, const char *result)
{
    int w = snprintf(out, n, "wifi: look (%s) at %d dBm (avg %d), %s, %d scan%s %d ms, %d ms, result: %s", kind, rssi,
                     avg, mode, scans, scans == 1 ? "" : "s", scan_ms, total_ms, result);
    return w < n ? w : n - 1;
}

const char *roam_look_name(int kind)
{
    switch (kind) {
    case LOOK_MOVING: return "moving";
    case LOOK_AFTER_MOVING: return "after moving";
    case ROAM_LOOK_CALL: return "before call";
    case ROAM_LOOK_UNHEARD: return "after 0-word call";
    default: return "weak";
    }
}

bool roam_note_due(int64_t *last_ms, int64_t now_ms)
{
    if (*last_ms && now_ms - *last_ms < ROAM_NOTE_GAP_MS) return false;
    *last_ms = now_ms ? now_ms : 1;
    return true;
}

int roam_heard_best(const roam_heard_t *h, int n, int cur, int cur_rssi, int64_t now_ms)
{
    int best = -1;
    for (int i = 0; i < n; i++) {
        if (i == cur || !h[i].at || !h[i].ch || now_ms - h[i].at > ROAM_HEARD_MS) continue;
        if (best < 0 || h[i].rssi > h[best].rssi) best = i;
    }
    return best >= 0 && h[best].rssi >= cur_rssi + ROAM_BETTER_DB ? best : -1;
}

uint16_t roam_heard_channels(const roam_heard_t *h, int n)
{
    uint16_t m = 0;
    for (int i = 0; i < n; i++)
        if (h[i].at && h[i].ch >= 1 && h[i].ch <= 14) m |= (uint16_t)(1u << h[i].ch);
    return m;
}

roam_call_plan_t roam_call_plan(int rssi, int64_t now_ms, int64_t last_look, uint16_t channels)
{
    if (rssi == 0 || rssi >= ROAM_CALL_WEAK_RSSI) return CALL_GO;
    if (last_look && now_ms - last_look < ROAM_CALL_FRESH_MS) return CALL_USE_LAST;
    return channels ? CALL_LOOK_KNOWN : CALL_USE_LAST;   // no channel known: only what was heard (if anything)
}

bool roam_call_switch_ok(int look_ms, int channel)
{
    return channel > 0 && look_ms + ROAM_CALL_JOIN_MS <= ROAM_CALL_COST_MS;
}

roam_call_wait_t roam_call_wait(int64_t waited_ms, bool connected)
{
    if (connected) return CW_UP;
    return waited_ms >= ROAM_CALL_WAIT_MS ? CW_FAILED : CW_WAIT;
}

call_link_t roam_call_link(bool wifi_up, int rssi, int64_t rx_age_ms, bool talking, unsigned utt, int quiet_ms,
                           unsigned your_turns)
{
    if (!wifi_up) return LINK_DROPPED;
    bool weak = rssi == 0 || rssi < ROAM_CALL_WEAK_RSSI;
    if (!talking || !weak) return LINK_OK;
    if (rx_age_ms >= CALL_RX_LOST_MS) return LINK_DROPPED;
    if (utt && !your_turns && quiet_ms >= CALL_UNHEARD_MS) return LINK_UNHEARD;
    return LINK_OK;
}

bool roam_call_unheard(unsigned utt, unsigned your_turns, int min_rssi)
{
    return utt && !your_turns && min_rssi != 0 && min_rssi < ROAM_CALL_WEAK_RSSI;
}

bool roam_rejoin_by_signal(bool was_connected, int last_rssi, join_kind_t cur, bool roam_off, int full_fails)
{
    if (!was_connected || roam_off || full_fails >= ROAM_FULL_FAILS || cur == JOIN_ALL_BY_SIGNAL) return false;
    return last_rssi != 0 && last_rssi < ROAM_GOOD_RSSI;
}

int roam_heard_line(char *out, int n, const char *labels, const uint8_t *ch, const int8_t *rssi, int k, int others,
                    int best_other)
{
    return roam_heard_line2(out, n, labels, ch, rssi, NULL, k, others, best_other);
}

int roam_heard_line2(char *out, int n, const char *labels, const uint8_t *ch, const int8_t *rssi, const uint8_t *addrs,
                     int k, int others, int best_other)
{
    int w = snprintf(out, n, "wifi: heard");
    for (int i = 0; i < k && w < n; i++) {
        if (addrs && addrs[i] > 1)
            w += snprintf(out + w, n - w, "%s AP %c (%d addr) ch%d %d dBm", i ? "," : "", labels[i], addrs[i], ch[i], rssi[i]);
        else
            w += snprintf(out + w, n - w, "%s AP %c ch%d %d dBm", i ? "," : "", labels[i], ch[i], rssi[i]);
    }
    if (w < n) w += snprintf(out + w, n - w, k ? ";" : " no home AP;");
    if (w < n) {
        if (others) w += snprintf(out + w, n - w, " %d other networks, strongest %d dBm", others, best_other);
        else w += snprintf(out + w, n - w, " no other networks");
    }
    return w < n ? w : n - 1;
}

bool roam_fast_targets(const uint8_t last_bssid[6])
{
    for (int i = 0; i < 6; i++)
        if (last_bssid[i]) return true;
    return false;
}

int roam_full_fails_after_join(void) { return 0; }

bool roam_boot_sticky(bool first_start, bool deep_wake, int64_t gap_ms)
{
    if (first_start && !deep_wake) return false;   // a cold boot or a software reset: Puffs may have been carried
    return gap_ms >= 0 && gap_ms < ROAM_BOOT_STICKY_MS;
}

int roam_boot_pick(const int8_t *rssi, int n, int last, bool sticky, roam_boot_path_t *path)
{
    int best = -1;
    for (int i = 0; i < n; i++)
        if (rssi[i] && (best < 0 || rssi[i] > rssi[best])) best = i;
    if (path) *path = BOOT_PATH_CHANNEL_SCAN;
    if (best < 0) return -1;
    if (sticky && last >= 0 && last < n && rssi[last] && rssi[last] >= rssi[best] - ROAM_BOOT_KEEP_DB) {
        if (path) *path = BOOT_PATH_FAST_LAST;
        return last;
    }
    return best;
}

const char *roam_boot_path_name(roam_boot_path_t p)
{
    switch (p) {
    case BOOT_PATH_FAST_LAST: return "fast-last";
    case BOOT_PATH_CHANNEL_SCAN: return "channel-scan";
    case BOOT_PATH_FULL_SCAN: return "full-scan";
    case BOOT_PATH_ALL_CHANNEL: return "all-channel";
    }
    return "?";
}

int roam_boot_text(char *out, int n, int ms, const char *net, char ap, int rssi, int path, const char *other,
                   int scan_ms, const char *labels, const uint8_t *ch, const int8_t *heard, int k)
{
    if (n <= 0) return 0;
    int w = snprintf(out, n, "wifi: boot join %d ms from Wi-Fi start to IP (%s", ms, net);
    if (w < n && ap && ap != '?') w += snprintf(out + w, n - w, ", AP %c", ap);
    if (w < n && rssi) w += snprintf(out + w, n - w, " %d dBm", rssi);
    if (w < n) w += snprintf(out + w, n - w, ", %s", path >= 0 ? roam_boot_path_name((roam_boot_path_t)path) : other ? other : "?");
    if (w < n && k < 0) w += snprintf(out + w, n - w, "; scan %d ms heard nothing", scan_ms);
    if (w < n && k > 0) w += snprintf(out + w, n - w, "; scan %d ms heard", scan_ms);
    for (int i = 0; i < k && w < n; i++) w += snprintf(out + w, n - w, "%s %c ch%d %d", i ? "," : "", labels[i], ch[i], heard[i]);
    if (w < n) w += snprintf(out + w, n - w, ")");
    return w < n ? w : n - 1;
}


bool roam_full_wanted(const int8_t *s, int n, int cur_avg, int kind, int64_t now_ms, int64_t last_full_ms)
{
    if (kind != LOOK_MOVING && kind != LOOK_AFTER_MOVING && kind != ROAM_LOOK_BOOT) return false;
    int best = cur_avg;
    for (int i = 0; i < n; i++)
        if (s[i] && (!best || s[i] > best)) best = s[i];
    if (best && best >= ROAM_FULL_WEAK_RSSI) return false;   // strong: the quick looks are enough
    if (kind == LOOK_MOVING && last_full_ms && now_ms - last_full_ms < ROAM_FULL_MOVING_GAP_MS) return false;
    return true;
}

void roam_merge_best(int8_t *out, const int8_t *a, const int8_t *b, int n)
{
    for (int i = 0; i < n; i++) out[i] = !a[i] ? b[i] : !b[i] ? a[i] : a[i] > b[i] ? a[i] : b[i];
}

static uint32_t aps_sum(const roam_aps_t *a)
{
    const uint8_t *p = (const uint8_t *)a;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < offsetof(roam_aps_t, sum); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

void roam_aps_seal(roam_aps_t *a)
{
    a->magic = ROAM_APS_MAGIC;
    a->sum = aps_sum(a);
}

bool roam_aps_ok(const roam_aps_t *a)
{
    if (a->magic != ROAM_APS_MAGIC || a->n > ROAM_AP_MAX) return false;
    for (int i = 0; i < a->n; i++)
        if (a->ntail[i] > ROAM_AP_ADDRS) return false;
    return a->sum == aps_sum(a);
}

int roam_ap_find(const roam_aps_t *a, const uint8_t bssid[6])
{
    for (int i = 0; i < a->n && i < ROAM_AP_MAX; i++)
        if (!memcmp(a->key[i], bssid, 5)) return i;
    return -1;
}

char roam_ap_label(roam_aps_t *a, const uint8_t bssid[6], int *changed)
{
    if (changed) *changed = 0;
    int i = roam_ap_find(a, bssid);
    if (i < 0) {
        if (a->n >= ROAM_AP_MAX) return '?';
        i = a->n++;
        memcpy(a->key[i], bssid, 5);
        a->ntail[i] = 0;
        if (changed) *changed = 1;
    }
    bool known = false;
    for (int t = 0; t < a->ntail[i]; t++)
        if (a->tail[i][t] == bssid[5]) known = true;
    if (!known && a->ntail[i] < ROAM_AP_ADDRS) {
        a->tail[i][a->ntail[i]++] = bssid[5];
        if (changed && !*changed) *changed = 2;
    }
    return (char)('A' + i);
}

static uint32_t chans_sum(const roam_chans_keep_t *k) { return (k->magic ^ 0x9e3779b9u) * 31u + k->chans * 2654435761u; }

void roam_chans_keep_seal(roam_chans_keep_t *k, uint16_t chans)
{
    k->magic = ROAM_CHANS_MAGIC;
    k->chans = chans & 0x7ffe;
    k->pad = 0;
    k->sum = chans_sum(k);
}

uint16_t roam_chans_restore(uint16_t rtc_chans, const roam_chans_keep_t *k)
{
    if (rtc_chans) return rtc_chans;
    if (k->magic != ROAM_CHANS_MAGIC || k->sum != chans_sum(k)) return 0;
    return k->chans & 0x7ffe;
}

int roam_boot_first_stage(uint16_t chans) { return chans & 0x7ffe ? 0 : 1; }

int roam_boot_next(int stage, bool weak, uint16_t full_ch, uint16_t *chans, int *dwell)
{
    if (stage == ROAM_BOOT_QUICK && weak) { *chans = 0; *dwell = ROAM_FULL_DWELL_MS; return ROAM_BOOT_FULL; }
    if (stage == ROAM_BOOT_FULL && (full_ch & 0x7ffe)) { *chans = full_ch & 0x7ffe; *dwell = ROAM_QUICK_DWELL_MS; return ROAM_BOOT_CONFIRM; }
    return -1;
}

int roam_boot_pass_text(char *out, int n, int stage, int ms, const char *labels, const uint8_t *ch, const int8_t *rssi,
                        const uint8_t *addrs, int k, int err, int total)
{
    if (n <= 0) return 0;
    int w = snprintf(out, n, "wifi: boot scan %s %d ms: ", stage == 0 ? "quick" : stage == 1 ? "full 1" : "confirm", ms);
    if (w < n && k <= 0) w += snprintf(out + w, n - w, "heard none (err %d, %d records total)", err, total);
    for (int i = 0; i < k && w < n; i++) {
        if (addrs && addrs[i] > 1)
            w += snprintf(out + w, n - w, "%sAP %c (%d addr) ch%d %d dBm", i ? ", " : "heard ", labels[i], addrs[i], ch[i], rssi[i]);
        else
            w += snprintf(out + w, n - w, "%sAP %c ch%d %d dBm", i ? ", " : "heard ", labels[i], ch[i], rssi[i]);
    }
    return w < n ? w : n - 1;
}
