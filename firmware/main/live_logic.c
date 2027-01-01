#include "live_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

void live_frames_feed(live_frames_t *f, const uint8_t *data, size_t n, live_frame_cb cb, void *arg)
{
    while (n) {
        if (f->head_n < 4) {
            f->head[f->head_n++] = *data++;
            n--;
            if (f->head_n < 4) continue;
            f->len = f->head[1] | f->head[2] << 8 | (uint32_t)f->head[3] << 16;
            f->got = 0;
        }
        size_t k = f->len - f->got;
        if (k > n) k = n;
        if (f->got < LIVE_SDP_MAX) {
            size_t room = LIVE_SDP_MAX - f->got;
            memcpy(f->buf + f->got, data, k < room ? k : room);
        }
        f->got += k;
        data += k;
        n -= k;
        if (f->got == f->len) {
            char type = (char)f->head[0];
            f->head_n = 0;
            bool whole = type == 'S' || type == 'F';
            if (whole && f->len > LIVE_SDP_MAX) continue;   // half an SDP or a card is no use
            size_t most = whole ? LIVE_SDP_MAX : LIVE_TEXT_MAX;
            size_t len = f->len < most ? f->len : most;
            f->buf[len] = 0;
            cb(arg, type, f->buf, len);
        }
    }
}

live_end_t live_check(int64_t now, int64_t began, int64_t last_beat, bool talking)
{
    if (now - began > LIVE_MOST_MS) return LIVE_TOO_LONG;
    if (!talking) return now - began > LIVE_CONNECT_MS ? LIVE_NO_ANSWER : LIVE_GO;
    return now - last_beat > LIVE_BEAT_LOST_MS ? LIVE_NO_MAC : LIVE_GO;
}

live_link_t live_link_step(int tries, bool up, bool down, bool stopping, int64_t since_answer, int64_t since_press)
{
    if (up || stopping) return LIVE_LINK_GO;   // up, or hung up: nothing to try again
    bool gone = down || since_answer >= LIVE_LINK_WAIT_MS;
    if (tries > 0) return gone || since_press >= LIVE_LINK_MOST_MS ? LIVE_LINK_FAIL : LIVE_LINK_GO;
    if (!gone) return LIVE_LINK_GO;
    return since_press < LIVE_LINK_AGAIN_BY_MS ? LIVE_LINK_AGAIN : LIVE_LINK_FAIL;
}
const char *live_link_stuck(int state)   // (esp_peer.h: 3 gathering, 4 pairing, 5 paired, 6 connecting, 7 connected)
{
    return state >= 7 ? "up" : state >= 5 ? "the secure handshake (a path was found)" :
           state == 4 ? "finding a path (nothing answered)" : state >= 2 ? "its own addresses" : "the start";
}

void live_level_begin(live_level_t *l, const char *voice)
{
    float g = l->gain > 0 && !strncmp(l->voice, voice, sizeof(l->voice) - 1) ? l->gain : 1;
    *l = (live_level_t){ .gain = g, .now = g };
    snprintf(l->voice, sizeof(l->voice), "%s", voice);
}
float live_level_db(const live_level_t *l)
{
    return l->frames ? 10.0f * log10f((float)(l->pow / l->frames)) : -90.0f;
}
void live_level(live_level_t *l, int16_t *x, size_t n)
{
    float sq = 0;
    for (size_t i = 0; i < n; i++) sq += (float)x[i] * x[i];
    float p = sq / n / (32768.0f * 32768.0f), r = sqrtf(p);
    if (r > l->top) l->top = r;
    if (r > 0.003f && r > 0.1f * l->top) {          // speech, not the pauses
        l->pow += p;
        l->frames++;
        if (l->frames >= 8) {                       // a sixth of a second heard: there within the first half second,
            bool first = l->frames < 50;            // then too slowly to hear it move
            float want = LIVE_LEVEL_TARGET / sqrtf((float)(l->pow / l->frames));
            if (want < LIVE_LEVEL_LEAST) want = LIVE_LEVEL_LEAST;   // a loud voice comes down (21 Dec: -16 dBFS, 15 % rounded)
            if (want > LIVE_LEVEL_MOST) want = LIVE_LEVEL_MOST;
            if (want > l->gain) l->gain = fminf(want, l->gain * (first ? 1.06f : 1.005f));
            else l->gain = fmaxf(want, l->gain * (first ? 0.94f : 0.99f));
        }
    }
    // the loudest syllables are turned down whole, and come back slowly; only what's left is rounded off. The keychain
    // doubles it after this: under its own knee
    const float lim = 0.35f, knee = 0.32f;
    int top = 0;
    for (size_t i = 0; i < n; i++) if (abs(x[i]) > top) top = abs(x[i]);
    float was = l->now, to = fminf(l->gain, was * 1.08f);
    if (top * to > knee * 32768) to = knee * 32768 / top;
    l->now = to;
    for (size_t i = 0; i < n; i++) {
        float g = was + (to - was) * fminf(1, i / 80.0f);   // over 5 ms: no click
        float y = x[i] * g / 32768.0f, a = fabsf(y);
        if (a > knee) {
            a = knee + (lim - knee) * tanhf((a - knee) / (lim - knee));
            l->rounded++;
        }
        x[i] = (int16_t)(copysignf(a, y) * 32767);
    }
    if (r > 0.003f) l->samples += n;
}

size_t live_ring_put(live_ring_t *q, const int16_t *x, size_t n)
{
    uint32_t w = q->w, room = q->cap - (w - __atomic_load_n(&q->r, __ATOMIC_ACQUIRE));
    if (n > room) { q->lost += n - room; n = room; }
    for (size_t i = 0; i < n; i++) q->buf[(w + i) & (q->cap - 1)] = x[i];
    __atomic_store_n(&q->w, w + n, __ATOMIC_RELEASE);
    return n;
}

static void gap_done(live_ring_t *q, uint32_t n)   // into the worst few, in order of length
{
    if (n > LIVE_GAP_MOST) return;
    q->gaps++;
    int i = LIVE_GAPS_KEPT;
    while (i > 0 && q->worst[i - 1].n < n) i--;
    if (i == LIVE_GAPS_KEPT) return;
    memmove(&q->worst[i + 1], &q->worst[i], sizeof(q->worst[0]) * (size_t)(LIVE_GAPS_KEPT - 1 - i));
    q->worst[i].at = q->dry_at;
    q->worst[i].n = n;
    q->worst[i].mark = q->marked;
}
int live_gaps_line(const live_ring_t *q, char *out, size_t n)
{
    size_t k = 0;
    if (n) out[0] = 0;
    for (int i = 0; i < LIVE_GAPS_KEPT && i < q->gaps && k < n; i++)
        k += (size_t)snprintf(out + k, n - k, "%s%u.%u s %u ms%s", i ? ", " : "", (unsigned)(q->worst[i].at / 16000), (unsigned)(q->worst[i].at / 1600 % 10),
                              (unsigned)(q->worst[i].n / 16), q->worst[i].mark ? " saving a drawing" : "");
    return q->gaps;
}

void live_ring_get(live_ring_t *q, int16_t *out, size_t n)
{
    uint32_t r = q->r, have = __atomic_load_n(&q->w, __ATOMIC_ACQUIRE) - r;
    if (q->mark) q->marked = true;
    if (!q->playing && have >= q->lead) {
        q->playing = true;
        if (q->dry_at) gap_done(q, q->out - q->dry_at);
        q->dry_at = 0;
    }
    if (!q->playing) have = 0;
    size_t k = have < n ? have : n;
    for (size_t i = 0; i < k; i++) out[i] = q->buf[(r + i) & (q->cap - 1)];
    memset(out + k, 0, (n - k) * sizeof(int16_t));
    if (k < n && q->playing) {
        q->dry++;
        q->dry_at = q->out + (uint32_t)k;
        if (!q->dry_at) q->dry_at = 1;
        q->marked = q->mark;
    }
    q->out += (uint32_t)n;
    if (k < n) q->playing = false;   // ran dry: gather a little again before going on
    __atomic_store_n(&q->r, r + k, __ATOMIC_RELEASE);
}

live_turn_t live_turn(live_turns_t *s, bool you, int64_t now)
{
    if (!you) {
        if (s->who != 2) { s->puffs_at = now; s->puffs_words = 0; s->mid = false; }
        s->who = 2;
        return LIVE_TURN_MORE;
    }
    if (s->who == 2 && now - s->puffs_at < LIVE_LATE_MS) return LIVE_TURN_MORE;
    if (s->who == 2 && s->puffs_words > 0 && s->puffs_words < LIVE_SHORT_WORDS && now - s->puffs_at < LIVE_SHORT_MS) {
        s->who = 1;                    // your sentence goes on in its row; Puffs' next words go on in its own
        s->you_at = now;
        return LIVE_TURN_MORE;
    }
    bool fresh = s->who == 2, next = s->who == 1 && s->sent && now - s->you_at > LIVE_JOIN_MS;
    s->who = 1;
    s->you_at = now;
    if (fresh || next) s->sent = false;
    return fresh ? LIVE_TURN_NEW : next ? LIVE_TURN_NEXT : LIVE_TURN_MORE;
}

void live_turn_said(live_turns_t *s, const char *bit)
{
    for (; bit && *bit; bit++) {
        bool sp = *bit == ' ' || *bit == '\n' || *bit == '\t';
        if (!sp && !s->mid) s->puffs_words++;
        s->mid = !sp;
    }
}

bool live_pause(live_turns_t *s, int64_t now)
{
    if (s->who != 1 || s->sent || now - s->you_at < LIVE_PAUSE_MS) return false;
    s->sent = true;
    return true;
}

static float early_db(const int16_t *x, size_t n)
{
    double sq = 0;
    for (size_t i = 0; i < n; i++) sq += (double)x[i] * x[i];
    return sq > 0 ? 10.0f * log10f((float)(sq / n)) - 90.3f : -100.0f;
}

static bool early_voiced(live_early_t *e, float db)
{
    if (db <= -89) return false;               // the canceller is opening: nothing at all
    if (!e->heard || db < e->floor_db) e->floor_db = db;
    else e->floor_db += 0.05f;                 // ~1.5 dB a second up
    bool v = db > -45 || (e->heard && db > e->floor_db + 10);
    e->heard = true;
    return v;
}

static void early_drop(live_early_t *e, uint32_t k) { e->r = (e->r + k) % e->cap; e->n -= k; }
static void early_first(live_early_t *e, bool v, size_t n)   // the piece just kept: is it your first word, and what before it can go?
{
    if (v) { e->run += n; e->run_voice += n; e->run_quiet = 0; }
    else if (e->run) { e->run += n; e->run_quiet += n; }
    if (e->run_quiet > LIVE_EARLY_BREAK) e->run = e->run_voice = e->run_quiet = 0;
    const uint32_t keep = e->run + LIVE_EARLY_PRE;
    if (e->n > keep) { e->before += e->n - keep; early_drop(e, e->n - keep); }
    if (!e->chime && v && e->run_voice >= LIVE_EARLY_SURE) e->spoke = true;
}
int live_early_ms(const live_early_t *e) { return e->spoke ? (int)(e->n / 16) : 0; }

size_t live_early(live_early_t *e, const int16_t *x, size_t n, bool up, int16_t *out)
{
    bool v = early_voiced(e, early_db(x, n));
    e->quiet = v ? 0 : e->quiet + n;
    if (up && !e->n) { memcpy(out, x, n * sizeof(int16_t)); return n; }   // live
    if (!e->buf || n > e->cap) return 0;
    if (!e->spoke || e->quiet <= LIVE_EARLY_QUIET) {   // speech, or a short pause in it
        if (e->n + n > e->cap) {               // full: the oldest goes
            uint32_t k = e->n + n - e->cap;
            early_drop(e, k); e->lost += e->spoke ? k : 0;
        }
        for (size_t i = 0; i < n; i++) e->buf[(e->r + e->n + i) % e->cap] = x[i];
        e->n += n;
        if (!e->spoke) early_first(e, v, n);
        if (e->spoke && e->n > e->most) e->most = e->n;
    }
    if (!up) return 0;
    if (!e->spoke) {                           // up before your first word: nothing to make up, live from here
        if (!e->run) { e->before += e->n - n; e->n = 0; memcpy(out, x, n * sizeof(int16_t)); return n; }
        e->spoke = true;                       // (or in the middle of what may be it: kept)
    }
    if (!e->behind) e->at_up = e->n;
    if (e->hush < LIVE_EARLY_HUSH && e->n + LIVE_EARLY_HUSH <= e->cap) {   // (no room for what comes meanwhile: words first)
        memset(out, 0, n * sizeof(int16_t));
        e->hush += n;
        e->behind += n;
        return n;
    }
    size_t k = e->n < n ? e->n : n;
    for (size_t i = 0; i < k; i++) out[i] = e->buf[(e->r + i) % e->cap];
    e->r = (e->r + k) % e->cap;
    e->n -= k;
    e->behind += n;
    if (e->behind > LIVE_EARLY_MOST) { e->lost += e->n; e->n = 0; }
    return k;
}

bool live_early_big_ok(size_t psram_free, size_t psram_largest)
{
    size_t b = LIVE_EARLY_BIG_CAP * sizeof(int16_t);
    return psram_largest >= b + 64 * 1024 && psram_free >= b + LIVE_EARLY_BIG_SPARE;
}

bool live_early_drained(const live_early_t *e, bool up) { return up && e->n == 0; }

void live_hush_start(live_hush_t *h, int64_t now) { *h = (live_hush_t){ .on = true, .loud_at = now }; }

bool live_hush_drop(live_hush_t *h, bool loud, int64_t now)
{
    if (!h->on) return false;
    if (!loud) return true;                    // quiet pieces between words: dropping them is no loss
    if (now - h->loud_at >= (h->voice >= LIVE_HUSH_VOICE ? LIVE_HUSH_YOU_MS : LIVE_HUSH_MS)) { h->on = false; return false; }
    h->loud_at = now;
    return true;
}

live_wave_act_t live_wave_step(live_wave_t *w, long long now, bool turn_words, int voiced_ms, int quiet_ms, unsigned utt)
{
    if (turn_words) { w->st = 0; w->utt = utt; return LW_NONE; }   // its words are in: the row is text (no fold)
    if (utt && utt != w->utt && voiced_ms >= LIVE_WAVE_VOICED_MS && quiet_ms >= LIVE_WAVE_QUIET_MS) {
        w->utt = utt;            // once per utterance; a waiting or missed row is the same bubble again
        w->st = 1;
        w->at = now;
        return LW_SHOW;
    }
    if (w->st == 1 && now - w->at >= LIVE_WAVE_MISSED_MS) { w->st = 2; return LW_MISSED; }
    return LW_NONE;
}

bool live_stop_fresh(int voiced_ms, long long quiet_ms, long long since_puffs_ms, int kept_ms)
{
    return kept_ms > 0 || (voiced_ms >= LIVE_SEND_VOICED_MS && quiet_ms < LIVE_SEND_FRESH_MS && (since_puffs_ms < 0 || quiet_ms < since_puffs_ms));
}
bool live_stop_sends(bool speaking, bool sending, bool fresh, unsigned utt, unsigned you_turns, unsigned puffs_turns)
{
    return !speaking && !sending && ((fresh && utt > puffs_turns) || you_turns > puffs_turns);
}
bool live_stop_waits(bool sending, bool looking) { return !sending && looking; }
bool live_stop_once(bool sending, bool finishing) { return sending && finishing; }
bool live_send_over(long long since_first_stop_ms) { return since_first_stop_ms >= LIVE_SEND_LOOK_MS; }
// started: Puffs has spoken since Stop ("no answer 10 s after Stop" hung up mid-answer)
bool live_send_done(long long since_ms, unsigned puffs_at_stop, unsigned puffs_now, bool speaking, long long quiet_ms, bool started)
{
    if (!started && puffs_now <= puffs_at_stop) return since_ms >= LIVE_SEND_MAX_MS;   // waiting for it to start
    if (since_ms >= LIVE_SEND_TALK_MS) return true;
    return !speaking && puffs_now > puffs_at_stop && quiet_ms >= LIVE_SEND_QUIET_MS;
}
