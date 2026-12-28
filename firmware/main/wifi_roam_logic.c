#include "wifi_roam_logic.h"
#include <stdio.h>
#include <string.h>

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
    if (r->last_look && now_ms - r->last_look < ROAM_GAP_MS) return false;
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
    if (!carry_end || carry_end == m->after_done || now_ms - carry_end < ROAM_MOVING_GAP_MS) return LOOK_NONE;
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

int roam_pick2(const int8_t *s1, const int8_t *s2, int n, int cur, int cur_avg, bool still)
{
    if (cur < 0 || cur >= n) return -1;
    int ref = cur_avg;   // the joined AP: the averaged signal, or how the scans heard it if that's higher
    int hs = 0, hn = 0;
    if (s1[cur]) { hs += s1[cur]; hn++; }
    if (s2[cur]) { hs += s2[cur]; hn++; }
    if (hn) {
        int heard = hs < 0 ? (hs - hn / 2) / hn : hs / hn;
        if (!ref || heard > ref) ref = heard;
    }
    if (!ref) return -1;
    int best = -1, best_v = 0;
    for (int i = 0; i < n; i++) {
        if (i == cur || !s1[i] || !s2[i]) continue;   // heard in both scans, or not at all
        int v = still ? (s1[i] + s2[i]) : 2 * (s1[i] < s2[i] ? s1[i] : s2[i]);   // doubled: no rounding
        if (best < 0 || v > best_v) { best = i; best_v = v; }
    }
    int need = 2 * (ref + (still ? ROAM_STILL_BETTER_DB : ROAM_BETTER_DB));
    return best >= 0 && best_v >= need ? best : -1;
}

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
    int w = snprintf(out, n, "wifi: heard");
    for (int i = 0; i < k && w < n; i++)
        w += snprintf(out + w, n - w, "%s AP %c ch%d %d dBm", i ? "," : "", labels[i], ch[i], rssi[i]);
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
