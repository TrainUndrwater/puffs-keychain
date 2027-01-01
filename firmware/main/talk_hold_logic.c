#include "talk_hold_logic.h"
#include <stdio.h>
#include <string.h>
#include "wifi_roam_logic.h"

hold_ev_t talk_hold_step(talk_hold_t *h, int64_t now, bool wifi, int rssi, int64_t in_ms, int64_t sound_ms, bool moved)
{
    const bool back = wifi && sound_ms < HOLD_BACK_MS;
    if (h->on) {
        if (moved) h->most = HOLD_CARRIED_MS;
        if (back) { h->on = false; return HOLD_BACK; }
        if (now - h->since < h->most) return HOLD_ON;
        h->on = false;
        h->over = true;
        return HOLD_OVER;
    }
    if (h->over) { h->over = !back; return HOLD_NONE; }
    const bool weak = rssi == 0 || rssi < ROAM_CALL_WEAK_RSSI;
    if (wifi && !(weak && in_ms >= CALL_RX_LOST_MS)) return HOLD_NONE;
    *h = (talk_hold_t){ .since = now, .most = moved ? HOLD_CARRIED_MS : HOLD_STILL_MS, .on = true };
    return HOLD_BEGAN;
}

relink_t talk_relink(bool used, int64_t hold_ms, bool down, int64_t wifi_ms, int rssi)
{
    if (used) return RELINK_NO;
    if (hold_ms >= 0 && hold_ms <= HOLD_CARRIED_MS - RELINK_NEEDS_MS && wifi_ms >= 0 && rssi > TALK_DYING_RSSI &&
        (down || wifi_ms >= RELINK_AFTER_MS)) return RELINK_NOW;
    return down && (hold_ms >= 0 || wifi_ms < 0) ? RELINK_WAIT : RELINK_NO;
}

bool talk_relink_note(char *out, size_t n, const char *said, bool did)
{
    char s[241];
    size_t k = 0, len = strlen(said);
    const char *p = said + (len > sizeof(s) - 1 ? len - (sizeof(s) - 1) : 0);   // the latest of them
    while (((unsigned char)*p & 0xC0) == 0x80) p++;                            // (from a whole character)
    for (; *p; p++) s[k++] = *p == '"' || *p == '\\' || (unsigned char)*p < 0x20 ? ' ' : *p;
    s[k] = 0;
    int w = snprintf(out, n, "{\"type\":\"session.thinking.append\",\"event_id\":\"talk_again\",\"delegation_id\":null,\"content\":"
                     "\"The connection broke in the middle of this talk and is back. Go on from there, with no greeting.%s%s%s\"}",
                     k ? " Not answered yet, they said: " : "", s,
                     k && did ? " . That was already handed to a tool: anything it sets, starts, saves, draws or sends is done, so never do it again; "
                                "only what it looks up may be looked up again." : "");
    return w > 0 && (size_t)w < n;
}

bool talk_keep_voice(bool wifi, bool hold, int rssi, int64_t sound_ms)
{
    if (!wifi || hold) return true;
    return rssi != 0 && rssi <= TALK_WEAK_RSSI && sound_ms >= TALK_QUIET_MS && sound_ms < CALL_RX_LOST_MS + 1000;
}

bool talk_look_due(int rssi, int64_t sound_ms, bool carried, bool hold, bool began, int64_t last, int64_t now)
{
    if (began) return true;
    if (!hold && (rssi == 0 || rssi > TALK_WEAK_RSSI)) return false;
    return !last || now - last >= (carried || hold || sound_ms >= TALK_QUIET_MS ? TALK_LOOK_GAP_MS : TALK_LOOK_REST_MS);
}

uint16_t talk_look_chans(int cur, uint16_t known, bool hold)
{
    if (cur < 1 || cur > 14) return hold ? known : 0;
    const uint16_t own = (uint16_t)(1u << cur);
    if (hold) return known | own;
    return !known || (known & own) ? own : 0;
}

talk_move_t talk_move_when(int rssi, bool hold, bool speaking, int64_t found_ms, int64_t now)
{
    if (hold || rssi == 0 || rssi <= TALK_DYING_RSSI || !speaking) return TALK_MOVE_GO;
    return now - found_ms < TALK_MOVE_WAIT_MS ? TALK_MOVE_WAIT : TALK_MOVE_DROP;
}

static uint8_t at(const talk_keep_t *k, uint32_t i) { return k->buf[(k->r + i) % KEEP_BYTES]; }
static int first_len(const talk_keep_t *k) { return at(k, 0) | at(k, 1) << 8; }
static void drop_first(talk_keep_t *k)
{
    const uint32_t n = 2 + (uint32_t)first_len(k);
    k->r = (k->r + n) % KEEP_BYTES;
    k->n -= n;
    k->packets--;
}

void talk_keep_put(talk_keep_t *k, const uint8_t *p, int len, bool voiced)
{
    k->quiet = voiced ? 0 : k->quiet + 1;
    if (k->quiet > KEEP_PAUSE) return;
    if (!k->buf || len <= 0 || len > KEEP_BYTES / 4) { k->lost++; return; }
    while (k->packets && (k->packets >= KEEP_PACKETS || k->n + 2 + len > KEEP_BYTES)) { drop_first(k); k->lost++; }
    const uint8_t head[2] = { (uint8_t)len, (uint8_t)(len >> 8) };
    for (int i = 0; i < 2 + len; i++) k->buf[(k->r + k->n + i) % KEEP_BYTES] = i < 2 ? head[i] : p[i - 2];
    k->n += 2 + len;
    k->packets++;
    k->kept++;
}

int talk_keep_get(talk_keep_t *k, uint8_t *p, int most)
{
    if (!k->packets) return 0;
    const int len = first_len(k);
    const int n = len <= most ? len : 0;
    for (int i = 0; i < n; i++) p[i] = at(k, 2 + i);
    drop_first(k);
    return n;
}

void talk_keep_pass(talk_keep_t *k, const uint8_t *p, int len, bool voiced, bool keep, uint8_t *tmp, int tmp_n, talk_send_fn send, void *arg)
{
    if (!keep && !k->packets) { k->quiet = 0; send(arg, p, len); return; }
    talk_keep_put(k, p, len, voiced);
    if (keep) return;
    for (int i = 0; i < 2; i++) {
        const int n = talk_keep_get(k, tmp, tmp_n);
        if (n > 0) { send(arg, tmp, n); k->sent++; }
    }
}
