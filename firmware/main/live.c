// One live call from start to end (live.h). Two tasks, both with their stacks in PSRAM, and only
// during a call: "live" asks the Mac for the call and reads its beats until the end; "livespk"
// plays what OpenAI says, or silence, so the echo canceller stays in step with the speaker.
#include "live.h"
#include "chores.h"
#include "nest.h"
#include <stdatomic.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "audio.h"
#include "bridge_addr_logic.h"
#include "draw.h"
#include "gallery.h"   // gallery_call_room
#include "gallery_talk.h"
#include "draw_logic.h"
#include "cJSON.h"
#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_tls.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_private/esp_clk.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "live_kit.h"
#include "live_kit_logic.h"
#include "month_count.h"
#include "chime_gap_logic.h"
#include "live_logic.h"
#include "call_mem.h"
#include "live_gate_logic.h"
#include "nav.h"
#include "voices.h"
#include "power.h"
#include "sprites.h"
#include "mem_rescue.h"
#include "house_notes.h"
#include "live_rtc.h"
#include "live_tools.h"
#include "live_tools_logic.h"
#include "mailcal.h"
#include "mailcal_logic.h"
#include "mynotes.h"
#include "earlier_talk.h"
#include "mynotes_logic.h"
#include "mapbox.h"
#include "place_after_logic.h"
#include "place_logic.h"
#include "remember_logic.h"
#include "first_logic.h"
#include "remind_logic.h"
#include "mac_status.h"
#include "sonos_find.h"
#include "sync.h"
#include "talk_link.h"
#include "talk.h"
#include "use_log.h"
#include "watch.h"
#include "mem_note.h"
#include "psram_top.h"   // the kept buffers from PSRAM's top (27 Dec creep)
#include "vnotes_app.h"
#include "iram_trip.h"

#if CONFIG_PUFFS_LIVE_VOICE
static const char *TAG = "live";
#define FRAME      320                 // 20 ms at 16 kHz
#define RING       16384               // about 1 s of sound waiting for the speaker
#define LEAD       (FRAME * 4)         // 80 ms gathered first: Wi-Fi delivers in bursts
#define WORDS      400
#define SPEAKING_MS 700                // a pause between two words is still speaking

static atomic_int s_state = LIVE_OFF;
static atomic_bool s_busy, s_stop, s_up, s_down, s_spk_run, s_spk_gone, s_mic_run;
static atomic_int s_stop_at, s_silent_ms;   // ms into the call of a hang-up; from it to the speaker quiet
static live_ring_t s_ring;
static live_early_t s_early;           // what you said before the call was up
static _Atomic(int16_t *) s_early_big;  // its 8 s buffer while connecting (live_early_big_ok), freed once drained
static unsigned s_early_kb;             // the buffer this call had (KB), for the log
static EXT_RAM_BSS_ATTR char s_about[24];   // the camera video this call is about, or ""
static live_hush_t s_hush;
static atomic_bool s_hush_want, s_flush;
static atomic_bool s_mic_shut;           // the call is closing: nothing more goes out
// what the Mac did during a lookup, for the screen (live_extra)
static atomic_bool s_added, s_prop_new;
static _Atomic(char *) s_card;
static _Atomic(char *) s_saved;   // "Saved to the 3:53 PM alert": the Mac kept a Tell Puffs note (its words, not GPT's)
static _Atomic(char *) s_draft;   // an email draft the Mac made in this call, whole (D frame)
static _Atomic(char *) s_text;    // a list for Messages (show_text: the Mac's T frame, or Puffs' own tool)
static EXT_RAM_BSS_ATTR char s_prop[24], s_plan[200];
static atomic_int s_loud_at;            // ms after the press: when Puffs was last heard
static volatile float s_spk_db = -90;    // how loud Puffs is right now, for the strip
static EXT_RAM_BSS_ATTR char s_voice[16], s_why[160], s_words[WORDS];
static bool s_words_you, s_words_new;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;   // the words and the reason: short copies only

// every piece of the words, for Messages (live_next); the Live app shows only the newest line
#define PIECES 8
typedef struct { bool you; char t[LIVE_TEXT_MAX + 1]; } piece_t;
static EXT_RAM_BSS_ATTR piece_t s_piece[PIECES];
static int s_piece_at, s_piece_n;
// counts only, for the log at the call's end
static unsigned s_you_turns, s_puffs_turns, s_piece_drop;
// the call's times for the log, ms after the press (0: never got there)
static EXT_RAM_BSS_ATTR char s_from[8];
static int64_t s_t0;
static atomic_llong s_beat_ms;   // the Mac's last word in this call (0: none; the link watch, live_rx_age_ms)
static int s_ms_offer, s_ms_mac, s_ms_answer, s_ms_up;
static int s_mac_waited;             // ms this talk waited for the Mac before it went on without it, or was taken
static const char *s_mac_way;        // how its address was had (bridge_way_name), or "known away"
// the offer step split: press to the call task, the
// connection's opening, the offer itself; with the CPU's speed and the radio's power save at the press
static int s_ms_task, s_ms_open, s_cpu_mhz, s_ps_was;
static atomic_int s_ms_sound, s_cut_ins;
// a call Puffs starts by itself while the Mac is off (21 Dec; live_kit.h)
static atomic_bool s_solo, s_closed;     // this call is its own; OpenAI said session.closed
static atomic_int s_heard_at;           // ms after the press: the last words either way
// GPT called draw(subject) (draw.h): its result waits here for the call's loop to send (never from inside the data
// channel's own callback)
static EXT_RAM_BSS_ATTR char s_tool_out[640];
static atomic_bool s_tool_due;
// a say-again line playing through the call's own speaker (live_again_play): the echo canceller hears it as Puffs'
// sound, and live_speaking() is true, so the mic never takes it for your turn. GPT's sound, if it starts, stops it
static int16_t *volatile s_again_pcm;
static atomic_int s_again_n, s_again_pos;
static atomic_int s_voice_in_at;         // ms after the press: GPT's voice last came in, before it is played (0: not yet)
static EXT_RAM_BSS_ATTR char s_note_out[RELINK_NOTE_MAX];   // a drawing landed: told to GPT (draw_landed_note), no reply asked
static atomic_bool s_note_due;
static atomic_bool s_draw_ask;           // your latest words ask for a drawing: no weather card then (draw_intent)
// the Mac lost mid-call (22 Dec): Puffs carries the call on by itself, with its own tools
static atomic_bool s_carry;
static EXT_RAM_BSS_ATTR pa_t s_after;            // a place's card, waiting for its words (s_mux)
static _Atomic(char *) s_after_card;
static void place_after_tick(bool looking);
static void place_after_begin(void);
static EXT_RAM_BSS_ATTR char s_sid[201];         // the session's id, from the Mac ('L' "sid"), for the hang-up
static EXT_RAM_BSS_ATTR char s_said[LIVE_TEXT_MAX + 1];   // your words this turn (s_mux): what a lookup is about
#define DELEGS 4
#define DELEG_SETTLE_MS 300                      // the question's last words can come just after (the Mac waits 250 ms)
static EXT_RAM_BSS_ATTR char s_deleg[DELEGS][LT_CALL_ID_MAX + 1];   // lookups for the Mac, to answer on Puffs (s_mux)
static int64_t s_deleg_at[DELEGS];
static int64_t s_turn_at;             // when your turn began (s_mux)

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static EXT_RAM_BSS_ATTR char s_old_sid[201];   // a closed link's session whose hang-up got no answer: tried again (old_hang_up)
static atomic_bool s_turn_tool;       // your words this turn went to a tool already (talk_relink_note)
static int64_t s_again_at;            // a new link inside this talk was begun then (talk_link_again); 0: none
static void why(const char *text)      // the first reason is the real one
{
    if (s_again_at && !atomic_load(&s_up)) text = LIVE_WIFI_DROPPED;   // the new one failed: what broke the talk was the drop
    portENTER_CRITICAL(&s_mux);
    if (!s_why[0]) strlcpy(s_why, text, sizeof(s_why));
    portEXIT_CRITICAL(&s_mux);
}

static void face_back(bool ring_too);   // (call_room, below)

static void let_go(void)   // the screen, the mic and the speaker let go now, as at a tap (live_stop, but nobody's tap)
{
    atomic_store(&s_mic_shut, true);
    atomic_store(&s_flush, true);
    atomic_store(&s_stop, true);
}
static int s_tries;   // links closed before this one (live_link_step)
static live_link_t link_step(void)
{
    int64_t t = now_ms() - s_t0;
    return live_link_step(s_tries, atomic_load(&s_up), atomic_load(&s_down), atomic_load(&s_stop), s_ms_answer > 0 ? t - s_ms_answer : -1,
                          s_again_at ? now_ms() - s_again_at : t);
}

static void words(bool you, const char *t)
{
    portENTER_CRITICAL(&s_mux);
    if (you && !s_words_you) { s_said[0] = 0; s_turn_at = now_ms(); atomic_store(&s_turn_tool, false); }   // a new turn of yours
    if (you != s_words_you || !s_words[0]) { if (you) s_you_turns++; else s_puffs_turns++; }
    if (you) strlcat(s_said, t, sizeof(s_said));
    size_t have = strlen(s_words), add = strlen(t);
    if (you != s_words_you || have + add >= sizeof(s_words)) s_words[0] = 0;   // the other's turn, or full: a new line
    strlcat(s_words, t, sizeof(s_words));
    s_words_you = you;
    s_words_new = true;
    if (you) atomic_store(&s_draw_ask, draw_intent(s_words));
    pa_words(&s_after, you, t, now_ms());
    mynotes_heard(you, t);
    piece_t *p = s_piece_n ? &s_piece[(s_piece_at + s_piece_n - 1) % PIECES] : NULL;
    if (!p || p->you != you || strlen(p->t) + add > LIVE_TEXT_MAX) {
        if (s_piece_n == PIECES) { s_piece_at = (s_piece_at + 1) % PIECES; s_piece_n--; s_piece_drop++; }   // nobody's reading (the Live app)
        p = &s_piece[(s_piece_at + s_piece_n++) % PIECES];
        p->you = you;
        p->t[0] = 0;
    }
    strlcat(p->t, t, sizeof(p->t));
    portEXIT_CRITICAL(&s_mux);
    house_notes_heard(you, t);   // its own mutex: up to 4 KB moved, never with interrupts off
}

// ---- memory: a call's lowest internal RAM, stage by stage, in the battery log (21 Dec: 9 KB left)
#define SMALL_IN_CALL 128              // malloc() keeps only blocks this small in internal RAM during a call (normally 1 KB)
static EXT_RAM_BSS_ATTR char s_mem[96];
static size_t s_ps_low;                // the call's lowest free PSRAM
static size_t s_int_low, s_blk_low;    // the call's lowest free internal RAM and smallest largest block (gallery_talk.c's line)
static size_t s_blk;                   // the smallest "largest block" seen in this stage

#define CALL_PSRAM_MAP_KB 200   // under this free in a call: one map of who holds PSRAM (26 Dec: 38 KB)
static bool s_ps_mapped;
static bool s_volt_said;
static void mem_look(void)
{
    if (!s_volt_said && s_ms_up && now_ms() - s_t0 - s_ms_up > 5000) {   // under load: a dip shows (29 Dec, a power-on start in a talk)
        s_volt_said = true;
        use_log_keep("live power: battery %d mV, 5 s into the talk", power_batt_mv());
    }
    size_t b = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    if (b < s_blk) s_blk = b;
    size_t ps = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (!s_ps_mapped && ps < CALL_PSRAM_MAP_KB * 1024) {   // once a call, at the moment it's short
        s_ps_mapped = true;
        use_log("live mem: PSRAM short in the call, free %u largest %u KB", (unsigned)(ps / 1024),
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        mem_map("call low");
    }
}

static void mem_begin(void)
{
    s_mem[0] = 0;
    s_ps_low = s_int_low = s_blk_low = SIZE_MAX;
    s_ps_mapped = false;
    s_blk = SIZE_MAX;
    heap_caps_monitor_local_minimum_free_size_start();   // (first: the heaps' lowest from here too)
    call_mem_begin();                    // who takes it, from here (call_mem.h)
    heap_caps_malloc_extmem_enable(SMALL_IN_CALL);
}

static void mem_stage(const char *name)   // the stage that just ended: its lowest free / its smallest largest block, KB
{
    mem_look();
    iram_trip_poll();                    // before its lowest is reset: under 12 KB, what was running (once a boot)
    size_t n = strlen(s_mem);
    snprintf(s_mem + n, sizeof(s_mem) - n, " %s %u/%u", name,
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(s_blk / 1024));
    size_t ps = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
    if (ps < s_ps_low) s_ps_low = ps;
    size_t in = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    if (in < s_int_low) s_int_low = in;
    if (s_blk < s_blk_low) s_blk_low = s_blk;
    s_blk = SIZE_MAX;
    heap_caps_monitor_local_minimum_free_size_start();   // again: the next stage has its own lowest
}

static void mem_end(size_t before)
{
    mem_stage("close");
    call_mem_end("live mem");
    heap_caps_monitor_local_minimum_free_size_stop();    // "low" is since boot again
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
    // PSRAM first: the use log keeps a line's first 112 characters, and its end was lost (22 Dec). The stages
    // on a line of their own: with all five the "close" stage was cut off (22 Dec)
    use_log_keep("live mem: psram low %u largest after %u; internal from %u, after %u KB", (unsigned)(s_ps_low / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024),   // the pieces a call leaves
            (unsigned)(before / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    use_log_keep("live mem %s, internal low/blk KB:%s", atomic_load(&s_solo) ? "by itself" : "via Mac", s_mem);
}

// ---- the sound
static void on_sound(const int16_t *x, size_t n)
{
    if (atomic_load(&s_stop)) return;   // hung up: nothing more plays
    if (atomic_exchange(&s_hush_want, false)) live_hush_start(&s_hush, now_ms());
    int most = 0;
    for (size_t i = 0; i < n; i += 4) if (abs(x[i]) > most) most = abs(x[i]);
    if (live_hush_drop(&s_hush, most > 200, now_ms())) return;
    if (most > 200) atomic_store(&s_voice_in_at, (int)(now_ms() - s_t0));
    if (!atomic_load(&s_ms_sound)) atomic_store(&s_ms_sound, (int)(now_ms() - s_t0));
    live_ring_put(&s_ring, x, n);
}
static void on_up(void) { atomic_store(&s_up, true); talk_link_again_up(); }
static void on_down(void) { atomic_store(&s_down, true); }
// Stop while your words are unanswered
// The mic goes quiet, what was kept
// still goes out (silence after it, so OpenAI's turn detection ends the turn), and the call waits for the answer
static atomic_bool s_mic_quiet;
// ...and the speaker goes quiet with it (27 Dec: Stop had to be pressed several times in Messages): Stop
// looks and sounds like a hang-up at once; only the line stays, out of sight, till the answer (and its note) is in
static atomic_bool s_spk_mute;
static atomic_int s_mute_at, s_mute_ms;  // ms into the call of that Stop; from it to the speaker quiet (-1: not yet)
static atomic_int s_unsent_ms;           // kept, not yet sent, when Stop came
static char s_stop_who[24];              // what hung up (for the log)
// your utterance as the mic hears it (live_wave_step): voiced ms, quiet ms since, and which one (never while Puffs is heard)
static atomic_int s_utt_ms, s_utt_quiet;
static atomic_uint s_utt_n;
static void utt_feed(bool voiced, int ms)
{
    if (voiced && !live_speaking()) {
        if (atomic_load(&s_utt_quiet) >= LIVE_UTT_GAP_MS) { atomic_store(&s_utt_ms, 0); atomic_fetch_add(&s_utt_n, 1); }
        atomic_fetch_add(&s_utt_ms, ms);
        atomic_store(&s_utt_quiet, 0);
    } else if (atomic_load(&s_utt_quiet) < 60000) {
        atomic_fetch_add(&s_utt_quiet, ms);
    }
}
void live_mic_voice(int *voiced_ms, int *quiet_ms, unsigned *utt)
{
    *voiced_ms = atomic_load(&s_utt_ms);
    *quiet_ms = atomic_load(&s_utt_quiet);
    *utt = atomic_load(&s_utt_n);
}
static void on_mic(const int16_t *x, size_t n)   // the capture task, from the press on
{
    static EXT_RAM_BSS_ATTR int16_t out[1024];
    static EXT_RAM_BSS_ATTR int16_t hush[1024];   // (zeros: what goes out once Stop has quieted the mic)
    if (n > 1024 || atomic_load(&s_mic_shut)) return;
    bool q = atomic_load(&s_mic_quiet);
    bool up = atomic_load(&s_mic_run);
    s_early.chime = !up && !audio_chime_done(0);
    size_t k = live_early(&s_early, q ? hush : x, n, up, out);
    live_rtc_voiced(!q && s_early.quiet == 0);
    if (k) live_rtc_mic(out, k);
    if (s_early.buf && live_early_drained(&s_early, up)) {   // all of it went out: the 8 s buffer goes back now
        int16_t *big = atomic_exchange(&s_early_big, NULL);
        if (big && s_early.buf == big) { s_early.buf = NULL; heap_caps_free(big); }
        else if (big) atomic_store(&s_early_big, big);   // (not this call's buffer: left for the live task)
    }
    utt_feed(!q && s_early.quiet == 0, (int)(n / 16));   // (live_early: quiet 0 = this piece was voiced)
    if (!q && s_hush.on && !s_early.quiet) s_hush.voice += n;   // you're speaking
}

// The speaker's own queue holds 90 ms. A talk whose ring never ran out can still stutter if this task isn't let in for
// that long (31 Dec: a voice heard as jittery with 2043 of 2043 packets played, "gaps 0"): counted while Puffs speaks
static chime_gap_t s_stut;
static int s_stut_ms;                  // one buffer's
static live_level_t s_level;           // GPT's sound, as loud as the Mac's voices
static void speaker_task(void *arg)
{
    static EXT_RAM_BSS_ATTR int16_t out[FRAME];
    bool waited = false;
    while (atomic_load(&s_spk_run) && !atomic_load(&s_stop)) {
        int64_t t = esp_timer_get_time();
        if (atomic_exchange(&s_flush, false)) __atomic_store_n(&s_ring.r, __atomic_load_n(&s_ring.w, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);   // interrupted: what waited is dropped
        if (atomic_load(&s_spk_mute)) {   // Stopped, the line kept for the answer: whatever comes is dropped, silence plays
            __atomic_store_n(&s_ring.r, __atomic_load_n(&s_ring.w, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
            atomic_store(&s_again_n, 0);
            if (atomic_load(&s_mute_ms) < 0) atomic_store(&s_mute_ms, (int)(now_ms() - s_t0) - atomic_load(&s_mute_at));
            memset(out, 0, sizeof(out));
            s_spk_db = -90;
            if (audio_chime_done(0)) audio_play(out, FRAME);   // (never between a chime's pieces: below)
            if (esp_timer_get_time() - t < 1000) vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        // The start chime has the speaker to itself (29 Dec): the silence played while a call
        // connects went into the same queue, a 20 ms frame between the chime's 16 ms pieces. The queue never ran empty,
        // so the chime's own line said gaps 0. Nothing is lost: sound that comes meanwhile waits in the ring
        if (!audio_chime_done(0)) { waited = true; vTaskDelay(pdMS_TO_TICKS(10)); continue; }
        if (waited) { waited = false; s_stut.pieces = 0; audio_ref_realign(); }   // nothing was written for the canceller meanwhile
        int an = atomic_load(&s_again_n);
        if (an && __atomic_load_n(&s_ring.w, __ATOMIC_ACQUIRE) != __atomic_load_n(&s_ring.r, __ATOMIC_ACQUIRE)) {
            atomic_store(&s_again_n, 0);   // GPT speaks: its words, not the line
            an = 0;
        }
        if (an) {                          // the say-again line, a frame at a time, as GPT's sound would come
            int pos = atomic_load(&s_again_pos), k = an - pos < FRAME ? an - pos : FRAME;
            memcpy(out, s_again_pcm + pos, (size_t)k * 2);
            if (k < FRAME) memset(out + k, 0, (size_t)(FRAME - k) * 2);
            atomic_store(&s_again_pos, pos + k);
            if (pos + k >= an) atomic_store(&s_again_n, 0);
            s_ring.out += FRAME;           // (the gaps' clock goes on)
        } else {
            s_ring.mark = draw_saving();
            live_ring_get(&s_ring, out, FRAME);
        }
        double sq = 0;
        for (int i = 0; i < FRAME; i++) sq += (double)out[i] * out[i];
        s_spk_db = sq > 0 ? 10.0f * log10f((float)(sq / FRAME)) - 90.3f : -90.0f;
        if (s_spk_db > -55) atomic_store(&s_loud_at, (int)(now_ms() - s_t0));
        live_level(&s_level, out, FRAME);
        uint32_t empty = audio_ran_empty(&s_stut_ms);
        chime_gap_piece(&s_stut, s_spk_db > -55 ? empty : 0);
        audio_play(out, FRAME);        // waits for the speaker, which keeps the pace
        if (esp_timer_get_time() - t < 1000) { s_stut.pieces = 0; vTaskDelay(pdMS_TO_TICKS(20)); }   // Silent switched on: it returns at once
    }
    s_spk_db = -90;
    atomic_store(&s_again_n, 0);       // a line left half-said is let go (its task frees it)
    if (atomic_load(&s_stop)) atomic_store(&s_silent_ms, (int)(now_ms() - s_t0) - atomic_load(&s_stop_at));
    atomic_store(&s_spk_gone, true);
    vTaskDeleteWithCaps(NULL);
}

static void live_show_text_n(const char *md, size_t n);
// ---- the Mac
static void on_frame(void *arg, char type, const char *p, size_t n)
{
    if (type == 'S') {
        s_ms_answer = now_ms() - s_t0;
        if (!live_rtc_answer(p)) { why("Couldn't connect to OpenAI. Try again."); atomic_store(&s_stop, true); }
    } else if (type == 'U' || type == 'W') {
        if (n) words(type == 'U', p);
    } else if (type == 'F' && n) {
        char *c = heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM);
        if (c) { memcpy(c, p, n); c[n] = 0; free(atomic_exchange(&s_card, c)); }
    } else if (type == 'D' && n) {   // the whole draft, as the talk path's bubble shows it (21 Dec)
        if (n > 4000) n = 4000;
        char *c = heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM);
        if (c) { memcpy(c, p, n); c[n] = 0; free(atomic_exchange(&s_draft, c)); }
    } else if (type == 'T' && n) {   // a list for their screen, Markdown (show_text)
        live_show_text_n(p, n);
    } else if (type == 'L') {
        cJSON *j = cJSON_ParseWithLength(p, n);
        const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "s"));
        const char *w = cJSON_GetStringValue(cJSON_GetObjectItem(j, "why"));
        if (s && !strcmp(s, "live") && atomic_load(&s_up)) atomic_store(&s_state, LIVE_LISTENING);
        if (s && !strcmp(s, "looking")) { atomic_store(&s_state, LIVE_LOOKING); atomic_store(&s_turn_tool, true); }
        if (s && !strcmp(s, "ended")) { if (w) why(w); atomic_store(&s_stop, true); }
        if (cJSON_IsTrue(cJSON_GetObjectItem(j, "added"))) atomic_store(&s_added, true);
        const char *saved = cJSON_GetStringValue(cJSON_GetObjectItem(j, "saved"));
        if (saved && *saved) {
            size_t sn = strnlen(saved, 80);
            char *c = heap_caps_malloc(sn + 1, MALLOC_CAP_SPIRAM);
            if (c) { memcpy(c, saved, sn); c[sn] = 0; free(atomic_exchange(&s_saved, c)); }
        }
        const char *sid = cJSON_GetStringValue(cJSON_GetObjectItem(j, "sid"));   // for a hang-up of our own (the Mac lost)
        if (live_sid_ok(sid)) strlcpy(s_sid, sid, sizeof(s_sid));
        const char *draw = cJSON_GetStringValue(cJSON_GetObjectItem(j, "draw"));   // the Mac's GPT asked for a drawing
        if (draw && *draw) draw_start_change(draw, cJSON_IsTrue(cJSON_GetObjectItem(j, "animated")), cJSON_GetStringValue(cJSON_GetObjectItem(j, "change")));
        cJSON *find = cJSON_GetObjectItem(j, "find");      // the Mac's GPT was asked for music: Puffs finds and starts it
        if (find && sonos_find_on())
            live_tools_find(cJSON_GetStringValue(cJSON_GetObjectItem(find, "id")), cJSON_GetStringValue(cJSON_GetObjectItem(find, "room")),
                            cJSON_GetStringValue(cJSON_GetObjectItem(find, "query")), cJSON_GetStringValue(cJSON_GetObjectItem(find, "left")),
                            cJSON_IsTrue(cJSON_GetObjectItem(find, "take")));
        cJSON *inc = cJSON_GetObjectItem(j, "include");  // "Include the Den too?": their answer, heard by the Mac's GPT
        if (inc) live_tools_include(cJSON_GetStringValue(cJSON_GetObjectItem(inc, "id")), cJSON_IsTrue(cJSON_GetObjectItem(inc, "yes")),
                                    cJSON_IsTrue(cJSON_GetObjectItem(inc, "own")), cJSON_GetStringValue(cJSON_GetObjectItem(inc, "said")));
        cJSON *first = cJSON_GetObjectItem(j, "first");  // the room music starts in first: Puffs' own setting
        if (first) live_tools_first(cJSON_GetStringValue(cJSON_GetObjectItem(first, "id")), cJSON_GetStringValue(cJSON_GetObjectItem(first, "do")),
                                    cJSON_GetStringValue(cJSON_GetObjectItem(first, "room")));
        cJSON *rem = cJSON_GetObjectItem(j, "remind");   // a reminder or timer: kept on Puffs
        if (rem) live_tools_remind(cJSON_GetStringValue(cJSON_GetObjectItem(rem, "id")), cJSON_GetStringValue(cJSON_GetObjectItem(rem, "do")),
                                   cJSON_GetStringValue(cJSON_GetObjectItem(rem, "when")), cJSON_GetStringValue(cJSON_GetObjectItem(rem, "text")));
        live_tools_go_on(cJSON_GetStringValue(cJSON_GetObjectItem(j, "go_on")));   // "play", said to the Mac's GPT: a request of ours first
        if (cJSON_IsTrue(cJSON_GetObjectItem(j, "vnote"))) vnotes_app_ask();   // the Mac's GPT was asked for a voice note
        const char *wid = cJSON_GetStringValue(cJSON_GetObjectItem(j, "watch"));   // not there: no change; "": answered
        const char *plan = cJSON_GetStringValue(cJSON_GetObjectItem(j, "show"));
        if (wid && strlen(wid) < sizeof(s_prop)) {
            portENTER_CRITICAL(&s_mux);
            strlcpy(s_prop, wid, sizeof(s_prop));
            strlcpy(s_plan, plan ? plan : "", sizeof(s_plan));
            portEXIT_CRITICAL(&s_mux);
            atomic_store(&s_prop_new, true);
        }
        cJSON_Delete(j);
    }
}

// ---- by itself: OpenAI's events on "oai-events" (the Mac's sideband has them otherwise). Words only, never the key
static bool on_puffs(void) { return atomic_load(&s_solo) || atomic_load(&s_carry); }   // the events are ours to act on

static void on_tool(cJSON *j)   // draw(subject), in any call: Puffs draws it itself (draw.h)
{
    cJSON *ev = cJSON_GetObjectItem(j, "event"), *item = cJSON_GetObjectItem(ev, "item");
    const char *type = cJSON_GetStringValue(cJSON_GetObjectItem(ev, "type")), *what = cJSON_GetStringValue(cJSON_GetObjectItem(item, "type"));
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(item, "name")), *call_id = cJSON_GetStringValue(cJSON_GetObjectItem(item, "call_id"));
    if (on_puffs() && what && !strcmp(what, "web_search_call")) mailcal_strangers();   // OpenAI read the web for it
    if (on_puffs() && type && what && !strcmp(type, "response.output_item.done") && !strcmp(what, "function_call") &&
        (live_tools_ask(name, call_id, cJSON_GetStringValue(cJSON_GetObjectItem(item, "arguments"))) ||   // the weather or the speakers, the Mac off
         (atomic_load(&s_carry) && name && strcmp(name, "draw") && live_tools_refuse(call_id)))) {   // one of the Mac's: said in words
        atomic_store(&s_state, LIVE_LOOKING);
        atomic_store(&s_turn_tool, true);
        return;
    }
    if (!on_puffs() && type && name && !strcmp(type, "response.output_item.done") && !strcmp(name, "use_claude"))
        voices_ask_gpt(false);   // the Mac does it and says so; Puffs' own choice moves with it
    if (!draw_is_tool_call(cJSON_GetStringValue(cJSON_GetObjectItem(j, "type")), cJSON_GetStringValue(cJSON_GetObjectItem(ev, "type")),
                           cJSON_GetStringValue(cJSON_GetObjectItem(item, "type")), cJSON_GetStringValue(cJSON_GetObjectItem(item, "name"))))
        return;
    cJSON *args = cJSON_Parse(cJSON_GetStringValue(cJSON_GetObjectItem(item, "arguments")));
    bool started = draw_start_change(cJSON_GetStringValue(cJSON_GetObjectItem(args, "subject")), cJSON_IsTrue(cJSON_GetObjectItem(args, "animated")),
                                     cJSON_GetStringValue(cJSON_GetObjectItem(args, "change")));
    cJSON_Delete(args);
    atomic_store(&s_turn_tool, true);
    if (!atomic_load(&s_tool_due) && draw_tool_output_text(s_tool_out, sizeof(s_tool_out), cJSON_GetStringValue(cJSON_GetObjectItem(item, "call_id")), draw_reply()))
        atomic_store(&s_tool_due, true);
    ESP_LOGI(TAG, "GPT asked for a drawing: %s", started ? "started" : "not now");
}

static void on_event(const char *json, size_t n)
{
    if (atomic_load(&s_solo)) {                         // a talk of Puffs' own, the Mac off or not: what OpenAI's lookups in it cost, as the Mac counts its own
        bool search;
        month_talk_event(json, n, &search);
        if (search) mailcal_strangers();                // it read the web for it (on_tool never sees that one: no function in it)
    }
    if (n > 7 && strstr(json, "\"function_call\"")) {   // (cheap look first: most events are words)
        cJSON *t = cJSON_ParseWithLength(json, n);
        if (t) on_tool(t);
        cJSON_Delete(t);
    }
    if (!on_puffs()) return;
    cJSON *j = cJSON_ParseWithLength(json, n);
    live_ev_t e = live_solo_event(cJSON_GetStringValue(cJSON_GetObjectItem(j, "type")));
    if (e == EV_DELEGATED && atomic_load(&s_carry)) {   // a lookup for the Mac, which is gone: the call's loop answers it
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(j, "delegation"), "id"));
        portENTER_CRITICAL(&s_mux);
        int free_at = -1;
        for (int i = 0; i < DELEGS && id; i++) {
            if (!strcmp(s_deleg[i], id)) { free_at = -2; break; }   // already waiting
            if (!s_deleg[i][0] && free_at == -1) free_at = i;
        }
        if (free_at >= 0 && strlen(id) <= LT_CALL_ID_MAX) { strlcpy(s_deleg[free_at], id, sizeof(s_deleg[0])); s_deleg_at[free_at] = now_ms(); }
        portEXIT_CRITICAL(&s_mux);
        if (free_at >= 0) atomic_store(&s_state, LIVE_LOOKING);
    }
    if (e == EV_YOU || e == EV_PUFFS) {
        const char *d = cJSON_GetStringValue(cJSON_GetObjectItem(j, "delta"));
        if (d && *d) {
            words(e == EV_YOU, d);
            atomic_store(&s_heard_at, (int)(now_ms() - s_t0));
        }
    } else if (e == EV_STARTED) {
        atomic_store(&s_heard_at, (int)(now_ms() - s_t0));
    } else if (e == EV_CLOSED) {
        atomic_store(&s_closed, true);
    } else if (e == EV_ERROR) {
        cJSON *er = cJSON_GetObjectItem(j, "error");
        const char *code = cJSON_GetStringValue(cJSON_GetObjectItem(er, "code"));
        if (!code) code = cJSON_GetStringValue(cJSON_GetObjectItem(er, "type"));
        ESP_LOGW(TAG, "OpenAI: error %.40s", code ? code : "?");
    }
    cJSON_Delete(j);
}

#define OPENAI_SESSIONS "https://api.openai.com/v1/live/sessions"
#define SOLO_REPLY_MAX  32768

// A request to OpenAI with the kept key: TLS checked against the bundle, never redirected (the key goes to OpenAI
// and nowhere else). The header line is made in PSRAM and zeroed at once; esp_http_client keeps its own copy
// OpenAI's door (live_kit_logic.h): one client kept between talks, for its last connection's secrets only. Whoever takes it has it alone;
// no key stays in it, and no connection stays open
#if !CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS
#error "an old build folder: its sdkconfig is from before CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS (sdkconfig.defaults). Make it again"
#endif
static _Atomic(esp_http_client_handle_t) s_door;
static atomic_int s_door_at, s_door_tried;      // seconds since boot, 0: never
static atomic_bool s_door_lost;
esp_tls_client_session_t *__real_esp_tls_get_client_session(esp_tls_t *tls);
esp_tls_client_session_t *__wrap_esp_tls_get_client_session(esp_tls_t *tls)   // ESP-IDF 5.5 keeps pointing at the old secrets, freed, when the
{                                                                                      // new ones couldn't be kept (no memory): that client is let go
    esp_tls_client_session_t *s = __real_esp_tls_get_client_session(tls);
    if (!s) atomic_store(&s_door_lost, true);
    return s;
}
static int up_s(void) { return (int)(now_ms() / 1000) + 1; }
static void door_give(esp_http_client_handle_t c, bool opened)
{
    if (!c) return;
    if (opened && !atomic_exchange(&s_door_lost, false)) {
        esp_http_client_close(c);
        esp_http_client_delete_header(c, "Authorization");
        atomic_store(&s_door_at, up_s());
        c = atomic_exchange(&s_door, c);
    }
    if (c) esp_http_client_cleanup(c);
}
static bool openai_key(esp_http_client_handle_t c, const char *key)
{
    char *b = heap_caps_malloc(KIT_KEY_MAX + 8, MALLOC_CAP_SPIRAM);
    if (!b) return false;
    snprintf(b, KIT_KEY_MAX + 8, "Bearer %s", key);
    const bool ok = esp_http_client_set_header(c, "Authorization", b) == ESP_OK;
    memset(b, 0, KIT_KEY_MAX + 8);
    heap_caps_free(b);
    return ok;
}
static esp_http_client_handle_t openai_client_as(const char *url, const char *key, int timeout_ms, bool async, bool door)
{
    esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = timeout_ms, .buffer_size = 2048,
                                     .buffer_size_tx = 1024, .crt_bundle_attach = esp_crt_bundle_attach,
                                     .disable_auto_redirect = true, .is_async = async, .save_client_session = door };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c || !openai_key(c, key)) {
        if (c) esp_http_client_cleanup(c);
        return NULL;
    }
    esp_http_client_set_header(c, "Content-Type", "application/json");
    return c;
}

static esp_http_client_handle_t openai_client(const char *url, const char *key, int timeout_ms) { return openai_client_as(url, key, timeout_ms, false, false); }
esp_http_client_handle_t live_openai_step(const char *url, const char *key, int timeout_ms) { return month_ok(MO_SEARCH) ? openai_client_as(url, key, timeout_ms, true, false) : NULL; }
esp_http_client_handle_t live_openai_post(const char *url, const char *key, int timeout_ms) { return month_ok(MO_ASK) ? openai_client(url, key, timeout_ms) : NULL; }

// POST /v1/live/sessions/{id}/hangup: the paid session is over even if the close event never got there
#define HANG_UP_MS       8000
#define LIVE_DOOR_AGAIN_MS 6000
#define HANG_UP_QUICK_MS 3000   // a session whose link never came up: ended before anything else goes on
static void hang_up_in(const char *sid, const char *key, int most_ms)
{
    char url[300];
    snprintf(url, sizeof(url), OPENAI_SESSIONS "/%s/hangup", sid);
    esp_http_client_handle_t c = openai_client(url, key, most_ms);
    int status = 0;
    if (c && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0) status = esp_http_client_get_status_code(c);
    if (c) esp_http_client_cleanup(c);
    if (most_ms == HANG_UP_QUICK_MS && (status < 200 || status == 429 || status >= 500)) {   // not heard (Wi-Fi gone again): still open and paid for
        snprintf(s_old_sid, sizeof(s_old_sid), "%s", sid);
        use_log_keep("live: a closed link's session not hung up (%d), to be tried again", status);
    }
    ESP_LOGI(TAG, "by itself: hang-up answered %d", status);
}
// no key and nothing asked for: only the connection
static void door_task(void *arg)
{
    (void)arg;
    const int64_t t0 = now_ms();
    esp_http_client_config_t cfg = { .url = OPENAI_SESSIONS, .method = HTTP_METHOD_HEAD, .timeout_ms = 5000, .buffer_size = 2048,
                                     .buffer_size_tx = 1040 /* just over what stays in fast memory */, .crt_bundle_attach = esp_crt_bundle_attach,
                                     .disable_auto_redirect = true, .save_client_session = true };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    const bool ok = c && esp_http_client_open(c, 0) == ESP_OK;
    door_give(c, ok);
    use_log("live ready: OpenAI's door %s in %d ms", ok ? "known" : "NOT reached", (int)(now_ms() - t0));
    chore_end();
    vTaskDeleteWithCaps(NULL);
}
void live_door_tick(void)
{
    const int now = up_s(), at = atomic_load(&s_door_at), tried = atomic_load(&s_door_tried);
    if (!live_door_due(live_kit_have(), sync_connected(), atomic_load(&s_door) != NULL, at ? now - at : -1, tried ? now - tried : -1)) return;
    if (live_busy() || !chore_begin()) return;
    atomic_store(&s_door_tried, now);
    if (xTaskCreateWithCaps(door_task, "livedoor", 10240, NULL, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) chore_end();
}
static void hang_up(const char *sid, const char *key) { hang_up_in(sid, key, HANG_UP_MS); }
// The Mac's session, its link never up: session.close goes over the link, so it can't end it. With the kept key it is
// hung up here; without one the Mac's quiet minute and OpenAI's own limit do
static void kept_hang_up(const char *sid)
{
    char *key = heap_caps_calloc(1, KIT_KEY_MAX + 1, MALLOC_CAP_SPIRAM);
    char *sess = heap_caps_calloc(1, KIT_SESSION_MAX + 1, MALLOC_CAP_SPIRAM);
    int most_ms = 0;
    if (key && sess && live_kit_take(key, KIT_KEY_MAX + 1, sess, KIT_SESSION_MAX + 1, &most_ms)) hang_up_in(sid, key, HANG_UP_QUICK_MS);
    if (key) memset(key, 0, KIT_KEY_MAX + 1);
    if (sess) memset(sess, 0, KIT_SESSION_MAX + 1);
    heap_caps_free(key);
    heap_caps_free(sess);
}
static void unlinked_hang_up(void)
{
    if (s_sid[0]) kept_hang_up(s_sid);
    s_sid[0] = 0;
}
static void old_hang_up(void)   // as the new link is up, and once more at the talk's end
{
    char sid[sizeof(s_old_sid)];
    if (!s_old_sid[0]) return;
    strlcpy(sid, s_old_sid, sizeof(sid));
    s_old_sid[0] = 0;
    kept_hang_up(sid);
}

// Puffs' own tools in a session's Responses delegation, where function tools go: draw, the weather and the speakers
// (22 Dec), and what to say about them. false: no Responses delegation to add them to
static bool puffs_tools(cJSON *rs, const char *hint)
{
    if (!cJSON_IsObject(rs)) return false;
    cJSON *tools = cJSON_GetObjectItem(rs, "tools");
    if (!cJSON_IsArray(tools)) { cJSON_DeleteItemFromObject(rs, "tools"); tools = cJSON_AddArrayToObject(rs, "tools"); }
    static const char *const MINE[] = { DRAW_TOOL_JSON, LT_WEATHER_JSON, LT_MUSIC_JSON, LT_SHOW_TEXT_JSON, LT_SHOW_PLACE_JSON, FR_TOOL_JSON, RL_TOOL_JSON,
#if CONFIG_PUFFS_VOICE_NOTES
                                        LT_VNOTE_JSON,
#endif
    };
    for (size_t i = 0; i < sizeof(MINE) / sizeof(MINE[0]); i++) {
        cJSON *tool = cJSON_Parse(MINE[i]);
        if (tool && sonos_find_on() && lt_kind(cJSON_GetStringValue(cJSON_GetObjectItem(tool, "name"))) == LT_MUSIC)
            cJSON_ReplaceItemInObject(tool, "description", cJSON_CreateString(LT_MUSIC_ANY));
        if (tools && tool) cJSON_AddItemToArray(tools, tool);
        else cJSON_Delete(tool);
    }
    bool mail = mailcal_ready();   // Fastmail's tools only with its sign-ins here (mailcal.h)
    use_log("live tools: mail and calendar offered: %s", mail ? "yes" : "no, no sign-in");
    cJSON *more = mail ? cJSON_Parse(MC_TOOLS_JSON) : NULL, *one;
    while (tools && more && (one = cJSON_DetachItemFromArray(more, 0))) cJSON_AddItemToArray(tools, one);
    cJSON_Delete(more);
    bool notes = mynotes_ready();   // their notes, only with a whole copy on the card (mynotes.h)
    if (tools && notes) cJSON_AddItemToArray(tools, cJSON_Parse(MN_TOOL_JSON));
    if (tools && notes) cJSON_AddItemToArray(tools, cJSON_Parse(MN_EDIT_JSON));
    if (tools && notes) cJSON_AddItemToArray(tools, cJSON_Parse(RM_TOOL_JSON));   // "remember that..." (remember_logic.h)
    bool clip = house_notes_about();   // a call about a camera video: what they say of it, kept here (house_notes_logic.h)
    if (tools && clip) cJSON_AddItemToArray(tools, cJSON_Parse(HOUSE_TOOL_JSON));
    const char *had = cJSON_GetStringValue(cJSON_GetObjectItem(rs, "instructions"));
    size_t room = (had ? strlen(had) + 1 : 0) + strlen(hint) + 1 + (mail ? sizeof(MC_HINT) : 0) + (notes ? sizeof(MN_HINT RM_HINT) : 0) + (clip ? sizeof(HOUSE_HINT) : 0);
    char *ins = heap_caps_malloc(room, MALLOC_CAP_SPIRAM);
    if (ins) {
        snprintf(ins, room, "%s%s%s%s%s%s", had ? had : "", had ? " " : "", hint, mail ? MC_HINT : "", notes ? MN_HINT RM_HINT : "",
                 clip ? HOUSE_HINT : "");
        if (mail) mc_unsay(ins);
        if (notes) mn_unsay(ins);
        cJSON_DeleteItemFromObject(rs, "instructions");
        cJSON_AddStringToObject(rs, "instructions", ins);
        heap_caps_free(ins);
    }
    return true;
}

// Lookups meant for the Mac while Puffs carries the call on: once your last words are in, each goes to Puffs' own
// tools or gets a short "the Mac isn't reachable" (live_tools_delegate), never left waiting
static void deleg_tick(void)
{
    static EXT_RAM_BSS_ATTR char said[LIVE_TEXT_MAX + 1];
    char id[LT_CALL_ID_MAX + 1];
    for (int i = 0; i < DELEGS; i++) {
        id[0] = 0;
        portENTER_CRITICAL(&s_mux);
        if (s_deleg[i][0] && now_ms() - s_deleg_at[i] >= DELEG_SETTLE_MS) {
            strlcpy(id, s_deleg[i], sizeof(id));
            strlcpy(said, s_said, sizeof(said));
            s_deleg[i][0] = 0;
        }
        portEXIT_CRITICAL(&s_mux);
        if (id[0]) atomic_store(&s_turn_tool, true);
        if (id[0]) live_tools_delegate(id, said, draw_intent(said));
    }
}

void live_you_said(char *out, size_t n)   // your latest words, in a call Puffs hears itself
{
    portENTER_CRITICAL(&s_mux);
    strlcpy(out, s_said, n);
    portEXIT_CRITICAL(&s_mux);
}

unsigned live_your_turn(char *out, size_t n, int64_t *at)   // ...which turn of yours that is, and when it began (ms)
{
    portENTER_CRITICAL(&s_mux);
    strlcpy(out, s_said, n);
    *at = s_turn_at;
    unsigned k = s_you_turns;
    portEXIT_CRITICAL(&s_mux);
    return k;
}

static bool deleg_waiting(void)
{
    bool any = false;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < DELEGS; i++) any = any || s_deleg[i][0];
    portEXIT_CRITICAL(&s_mux);
    return any;
}

// The talk was up, and its link stays dead though Wi-Fi is back: one new link inside the same talk (talk_link.h). What you say meanwhile is
// kept; the words so far go to the new session as an earlier talk's do (earlier_talk.h), and what nobody answered in a note
static bool relink_due(void)
{
    if (atomic_load(&s_stop) || talk_link_again(atomic_load(&s_down)) != RELINK_NOW) return false;
    char said[LIVE_TEXT_MAX + 1] = "";
    portENTER_CRITICAL(&s_mux);
    if (s_words_you) strlcpy(said, s_said, sizeof(said));
    for (int i = 0; i < DELEGS; i++) s_deleg[i][0] = 0;   // (the old session's lookups: no use to the new one)
    portEXIT_CRITICAL(&s_mux);
    talk_link_again_begin();
    live_rtc_mic_stays();
    s_again_at = now_ms();
    atomic_store(&s_up, false);   // (stopped before the new one: the old session is still hung up, run_call)
    place_after_begin();
    live_tools_begin();
    atomic_store(&s_tool_due, false);
    atomic_store(&s_note_due, talk_relink_note(s_note_out, sizeof(s_note_out), said, atomic_load(&s_turn_tool)));
    int was = LIVE_LOOKING;
    atomic_compare_exchange_strong(&s_state, &was, LIVE_LISTENING);
    return true;
}
// The link says it is gone: does the talk end? Not while a new one may still be made, or the hold is still to come or on
static bool link_gone(void) { return atomic_load(&s_down) && (talk_link_over() || talk_link_again(true) == RELINK_NO); }

// The rest of a call Puffs runs itself: one it started (the Mac off), or one it carries on after losing the Mac
// (carry). Its own tools answer, it ends like the Mac's calls (a quiet minute, most_ms), and is closed with
// session.close, then the hang-up when there is a key and an id. talk_at: when the talking began, 0: not yet
// true: its link never came up and is to be made once more (link_step); this session is hung up already
static char *s_tools_ev;   // a carried talk's session.update with Puffs' tools, till the line has taken it
_Static_assert(LIVE_SEND_TAKES(LT_LONG_OUT_MAX) < LIVE_SEND_MAX, "a tool's longest answer fits the line");
static void tools_ev_done(void) { heap_caps_free(s_tools_ev); s_tools_ev = NULL; }
static bool carry_on(const char *sid, const char *key, int64_t began, int64_t talk_at, int most_ms, bool carry, const char *end)
{
    bool again = false;
    live_end_t e = LIVE_GO;
    char *result = NULL;                  // a tool's result on its way out
    bool owed = false, more = false;      // sent: GPT waits for the word to carry on
    bool back = false;                    // the Mac answers again (carry)
    int checks = mac_status_checks();
    while (!atomic_load(&s_stop)) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (audio_incognito()) { why("Silent is on, so I ended the call."); end = "silent"; break; }
        live_link_t link = talk_at ? LIVE_LINK_GO : link_step();
        if (link == LIVE_LINK_AGAIN) { again = true; break; }
        if (link == LIVE_LINK_FAIL) { why("OpenAI didn't answer. Try again."); end = "no link"; break; }
        if (talk_at && relink_due()) { again = true; break; }
        if (link_gone()) { why(talk_link_over() ? LIVE_WIFI_DROPPED : "The connection to OpenAI dropped."); end = "dropped"; break; }
        if (atomic_load(&s_closed)) { end = "closed"; break; }   // OpenAI ended it (the Mac's limit, in a carried call)
        if (live_own_on() && !carry && month_talk_full()) { why(MO_TALK_FULL); end = "month limit"; break; }   // as the Mac ends its own
        mem_look();
        if (!talk_at && atomic_load(&s_up)) {
            talk_at = now_ms();
            mem_stage("connect");
            s_ms_up = talk_at - s_t0;
            if (atomic_load(&s_state) == LIVE_CONNECTING) atomic_store(&s_state, LIVE_LISTENING);
            atomic_store(&s_mic_run, true);
            ESP_LOGI(TAG, "by itself: talking %lld ms after the start", talk_at - began);
            old_hang_up();   // (the sound has its own tasks: only a tool's answer waits for it)
        }
        if (carry && !back && mac_status_checks() != checks) {   // it answers again: the rest of this call stays on Puffs
            back = true;
            use_log_keep("live: Mac back");
        }
        if (s_tools_ev && live_rtc_send(s_tools_ev)) {   // (Wi-Fi may be away just then, which is why the Mac was lost: tried till it goes)
            use_log_keep("live: Puffs' tools asked for, %u of %d bytes", (unsigned)strlen(s_tools_ev), LIVE_SEND_MAX);
            tools_ev_done();
        }
        deleg_tick();                         // lookups meant for the Mac: answered on Puffs
        if (atomic_load(&s_tool_due) && live_rtc_send(s_tool_out)) {   // draw's result, then GPT carries on
            live_rtc_send(DRAW_TOOL_CONTINUE);
            atomic_store(&s_tool_due, false);
        }
        if (atomic_load(&s_note_due) && !atomic_load(&s_tool_due) && live_rtc_send(s_note_out))   // (after draw's own result)
            atomic_store(&s_note_due, false);
        live_tools_tick();                    // the weather and the speakers: each result, then once GPT has them all, on
        bool looking = live_tools_busy();     // (before the result is taken: none is then left behind)
        if (!result) result = live_tools_result(&more);
        if (result && live_rtc_send(result)) { heap_caps_free(result); result = NULL; owed = owed || more; }
        place_after_tick(looking || owed);
        if (owed && !result && !looking && !atomic_load(&s_tool_due) && live_rtc_send(DRAW_TOOL_CONTINUE)) {
            owed = false;
            int was = LIVE_LOOKING;
            atomic_compare_exchange_strong(&s_state, &was, LIVE_LISTENING);
        }
        int64_t heard = s_t0 + (atomic_load(&s_heard_at) > atomic_load(&s_loud_at) ? atomic_load(&s_heard_at) : atomic_load(&s_loud_at));
        if (heard < talk_at) heard = talk_at;
        if (draw_busy()) heard = now_ms();   // a picture on its way: the quiet minute waits for it
        if (looking || owed || deleg_waiting()) heard = now_ms();   // and for the weather or the speakers
        e = live_solo_check(now_ms(), talk_at || !s_again_at ? began : s_again_at, heard, talk_at != 0, most_ms);   // (a second link's own time to come up)
        if (e == LIVE_NO_ANSWER) { why("OpenAI didn't answer. Try again."); end = "no answer"; }
        if (e == LIVE_TOO_LONG) { why(most_ms == 600000 ? "That was ten minutes, so I ended the call." : "That was as long as a call goes, so I ended it."); end = "time limit"; }
        if (e == LIVE_QUIET) { why("It went quiet, so I stopped."); end = "quiet"; }
        if (e != LIVE_GO) break;
    }
    if (again) {   // nothing on the screen changes; the words said so far stay in s_early
        if (sid[0] && key && key[0]) hang_up_in(sid, key, HANG_UP_QUICK_MS);
        tools_ev_done();   // (the new session starts with them)
        heap_caps_free(result);
        return true;
    }
    // the screen and the speaker let go now, as at a tap (live_stop); the session is closed behind them
    atomic_store(&s_mic_shut, true);
    atomic_store(&s_flush, true);
    atomic_store(&s_stop, true);
    if (!atomic_load(&s_down) && live_rtc_send("{\"type\":\"session.close\"}"))
        for (int64_t t = now_ms(); now_ms() - t < LIVE_SOLO_CLOSE_MS && !atomic_load(&s_closed) && !atomic_load(&s_down);)
            vTaskDelay(pdMS_TO_TICKS(50));
    bool can_hang_up = sid[0] && key && key[0];   // an id and the kept key (a carried call may have neither)
    if (!atomic_load(&s_closed) && can_hang_up) hang_up(sid, key);
    heap_caps_free(result);
    tools_ev_done();
    place_after_begin();
    live_tools_begin();                   // what is still being asked is for nobody now
    int secs = talk_at ? (int)((now_ms() - talk_at) / 1000) : 0;
    use_log_keep("live %s: %d s, closed %s, %s", carry ? "carried on" : "by itself", secs, atomic_load(&s_closed) ? "by OpenAI" :
            can_hang_up ? "with the hang-up" : "by session.close", end);
    return false;
}

#define ABOUT_DRAWING_MAX 1024
// Every talk Puffs' own way: what the Mac's lookups had and these didn't (live_tools_logic.h). rs: the session's Responses delegation
static void own_adds(cJSON *rs)
{
    const char *had = cJSON_GetStringValue(cJSON_GetObjectItem(rs, "instructions"));
    cJSON *tools = cJSON_GetObjectItem(rs, "tools");
    if (!had || !cJSON_IsArray(tools)) return;
    cJSON_AddItemToArray(tools, cJSON_Parse(LT_CLAUDE_JSON));
    if (*live_about_alert()) cJSON_AddItemToArray(tools, cJSON_Parse(LT_ALERT_JSON));
    wx_place_t home = { 0 };
    char facts[LIVE_OWN_FACTS_MAX];
    if (mynotes_ready() || mac_live_video()) live_kit_place(&home);   // where they live: only with their yes to personal things (as earlier_talk.c)
    if (!live_own_facts(facts, sizeof(facts), time(NULL), home.ok ? home.city : "")) return;
    const size_t n = strlen(had) + strlen(facts) + 2;
    char *ins = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (!ins) return;
    snprintf(ins, n, "%s %s", had, facts);
    cJSON_ReplaceItemInObject(rs, "instructions", cJSON_CreateString(ins));
    heap_caps_free(ins);
}
// What this call is told of the drawing it's about (gallery.h), or NULL. The caller frees it
static char *about_drawing(void)
{
    uint32_t id = gallery_call_drawing();
    char name[DRAW_SUBJECT_MAX + 1];
    bool anim = false;
    if (!id || !gallery_name(id, name, sizeof(name), &anim)) return NULL;
    char *t = heap_caps_malloc(ABOUT_DRAWING_MAX, MALLOC_CAP_SPIRAM);
    if (t) draw_about_text(t, ABOUT_DRAWING_MAX, name, anim);
    return t;
}
// The call with the Mac off: the kept settings, today's voice and our offer to OpenAI, exactly as the Mac does it
// (companion/puffs_live.py: {"session": {...}, "transport": {"type": "webrtc", "sdp": offer}}; the answer is
// transport.sdp, the id session.id). No sideband, so no lookups on the Mac: the words come on "oai-events".
// Ends like the Mac's calls (a quiet minute, most_seconds) and is closed with session.close, then the hang-up
static char *about_line(const char *offer)   // the offer and that line, PSRAM; NULL: no drawing, or no room
{
    uint32_t id = gallery_call_drawing();
    char name[DRAW_SUBJECT_MAX + 1];
    bool anim = false;
    if (!id || !gallery_name(id, name, sizeof(name), &anim)) return NULL;
    size_t n = strlen(offer), room = n + 40 + 3 * sizeof(name);
    char *o = room <= LIVE_SDP_MAX ? heap_caps_malloc(room, MALLOC_CAP_SPIRAM) : NULL;
    if (!o) return NULL;
    size_t k = (size_t)sprintf(o, "%s%sa=x-puffs-drawing:%s ", offer, n && offer[n - 1] == '\n' ? "" : "\r\n", anim ? "moving" : "still");
    for (const char *p = name; *p; p++) k += (size_t)sprintf(o + k, "%%%02X", (unsigned char)*p);
    strcpy(o + k, "\r\n");
    return o;
}
static bool s_solo_sent;   // run_solo: its session was asked for and may exist, or the month is used up: nobody else starts this talk
static bool run_solo(const char *offer, int64_t began)   // true: as carry_on
{
    s_solo_sent = false;
    const int64_t b0 = now_ms();
    bool again = false, opened = false;
    char *key = heap_caps_calloc(1, KIT_KEY_MAX + 1, MALLOC_CAP_SPIRAM);
    char *sess = heap_caps_calloc(1, KIT_SESSION_MAX + 1, MALLOC_CAP_SPIRAM);
    char *got = heap_caps_malloc(SOLO_REPLY_MAX + 1, MALLOC_CAP_SPIRAM);
    char *body = NULL, sid[201] = "";
    cJSON *req = NULL, *res = NULL;
    esp_http_client_handle_t c = NULL;
    int most_ms = 0;
    if (!key || !sess || !got || !live_kit_take(key, KIT_KEY_MAX + 1, sess, KIT_SESSION_MAX + 1, &most_ms)) {
        why("Not enough memory for a call right now.");
        goto out;
    }
    if (atomic_load(&s_stop)) goto out;   // hung up while the Mac was tried: no paid session for nothing
    atomic_store(&s_solo, true);
    if (!month_ok(MO_START)) { s_solo_sent = true; why(MO_TALK_FULL); goto out; }   // as the Mac refuses one
    ESP_LOGI(TAG, "the Mac didn't take the call: starting it with OpenAI");
    cJSON *s = cJSON_Parse(sess);
    memset(sess, 0, KIT_SESSION_MAX + 1);
    req = cJSON_CreateObject();
    if (!s || !req) { cJSON_Delete(s); why("Couldn't get the call ready. Try again."); goto out; }
    cJSON_AddItemToObject(req, "session", s);
    cJSON *audio = cJSON_GetObjectItem(s, "audio");
    if (!audio) audio = cJSON_AddObjectToObject(s, "audio");
    cJSON *output = cJSON_GetObjectItem(audio, "output");
    if (!output) output = cJSON_AddObjectToObject(audio, "output");
    cJSON_DeleteItemFromObject(output, "voice");
    cJSON_AddStringToObject(output, "voice", s_voice);   // the voice chosen on Puffs
    // draw(subject) for the backend that does what they ask (21 Dec): Puffs
    // handles the call itself (on_tool). Only with Responses delegation, where function tools go
    char *about = about_drawing(), *hint = about ? heap_caps_malloc(sizeof(DRAW_TOOL_HINT LT_HINT) + strlen(about) + 3, MALLOC_CAP_SPIRAM) : NULL;
    if (hint) sprintf(hint, "%s %s", DRAW_TOOL_HINT " " LT_HINT, about);   // (the one that calls draw hears which drawing too)
    puffs_tools(cJSON_GetObjectItem(cJSON_GetObjectItem(s, "delegation"), "responses"), hint ? hint : DRAW_TOOL_HINT " " LT_HINT);
    heap_caps_free(hint);
    heap_caps_free(about);
    const char *said = cJSON_GetStringValue(cJSON_GetObjectItem(s, "instructions"));
    char *mine = said && mailcal_ready() ? heap_caps_malloc(strlen(said) + sizeof(MC_STYLE), MALLOC_CAP_SPIRAM) : NULL;
    if (mine) {   // the kit's words say mail and the calendar wait for the Mac: not with Fastmail's sign-ins here
        strcpy(mine, said);
        mc_unsay(mine);
        strcat(mine, MC_STYLE);
        cJSON_ReplaceItemInObject(s, "instructions", cJSON_CreateString(mine));
        heap_caps_free(mine);
    }
    said = cJSON_GetStringValue(cJSON_GetObjectItem(s, "instructions"));
    char *noted = said && mynotes_ready() ? heap_caps_malloc(strlen(said) + sizeof(MN_STYLE), MALLOC_CAP_SPIRAM) : NULL;
    if (noted) {   // the same for their notes, with a copy of them on the card
        strcpy(noted, said);
        mn_unsay(noted);
        strcat(noted, MN_STYLE);
        cJSON_ReplaceItemInObject(s, "instructions", cJSON_CreateString(noted));
        heap_caps_free(noted);
    }
    // what Puffs was told about the cameras (house_notes.h), and what they asked it to remember (mynotes.h)
    // ...what was said in the talk just before (earlier_talk.h), and the drawing it began over
    char *told[4] = { house_notes_for_call(), mynotes_for_call(), earlier_talk_for_call(), about_drawing() };
    for (int i = 0; i < 4; i++) {
        const char *style = cJSON_GetStringValue(cJSON_GetObjectItem(s, "instructions"));
        size_t n = told[i] && style ? strlen(style) + strlen(told[i]) + 2 : 0;
        char *all = n ? heap_caps_malloc(n, MALLOC_CAP_SPIRAM) : NULL;
        if (all) {
            snprintf(all, n, "%s %s", style, told[i]);
            cJSON_ReplaceItemInObject(s, "instructions", cJSON_CreateString(all));
            memset(all, 0, n);
            heap_caps_free(all);
        }
        if (told[i]) memset(told[i], 0, strlen(told[i]));
        heap_caps_free(told[i]);
    }
    rl_unsay(cJSON_GetStringValue(cJSON_GetObjectItem(s, "instructions")));   // a kit from before Puffs had reminders
    if (live_own_on()) {
        own_adds(cJSON_GetObjectItem(cJSON_GetObjectItem(s, "delegation"), "responses"));
        live_own_words(cJSON_GetStringValue(cJSON_GetObjectItem(s, "instructions")));
        live_own_words(cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(s, "delegation"), "responses"), "instructions")));
    }
    cJSON *tr = cJSON_AddObjectToObject(req, "transport");
    cJSON_AddStringToObject(tr, "type", "webrtc");
    cJSON_AddStringToObject(tr, "sdp", offer);
    body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);   // ~270 small pieces of fast memory (31 Dec: they stayed to the talk's end, and it fell to 7 KB): gone before the
    req = NULL;          // handshake needs that memory. Nothing reads them again: a link made once more starts from the kit
    const int64_t b1 = now_ms();
    c = body ? atomic_exchange(&s_door, NULL) : NULL;
    bool known = c != NULL;
    if (known && (esp_http_client_set_url(c, OPENAI_SESSIONS) != ESP_OK || !openai_key(c, key))) { esp_http_client_cleanup(c); c = NULL; known = false; }
    if (known) {
        esp_http_client_set_method(c, HTTP_METHOD_POST);
        esp_http_client_set_header(c, "Content-Type", "application/json");
        esp_http_client_set_timeout_ms(c, LIVE_SOLO_OPEN_MS);
    } else if (body) c = openai_client_as(OPENAI_SESSIONS, key, LIVE_SOLO_OPEN_MS, false, true);
    if (!c) { why("Couldn't get the call ready. Try again."); goto out; }
    int n = strlen(body), sent = 0, k;
    opened = esp_http_client_open(c, n) == ESP_OK;
    if (!opened && known && now_ms() - b1 < LIVE_DOOR_AGAIN_MS && !atomic_load(&s_stop)) {   // what was kept is no use: as if there were none
        esp_http_client_cleanup(c);
        known = false;
        c = openai_client_as(OPENAI_SESSIONS, key, LIVE_SOLO_OPEN_MS, false, true);
        opened = c && esp_http_client_open(c, n) == ESP_OK;
    }
    if (!opened) { why("Couldn't reach OpenAI. Try again."); goto out; }
    const int64_t b2 = now_ms();
    s_solo_sent = true;
    while (sent < n && (k = esp_http_client_write(c, body + sent, n - sent)) > 0) sent += k;
    cJSON_free(body);
    body = NULL;
    const int64_t b3 = now_ms();
    int len = sent == n ? (int)esp_http_client_fetch_headers(c) : -1, status = esp_http_client_get_status_code(c), have = 0;
    s_ms_mac = now_ms() - s_t0;
    while (len >= 0 && have < SOLO_REPLY_MAX && (k = esp_http_client_read(c, got + have, SOLO_REPLY_MAX - have)) > 0) have += k;
    got[have] = 0;
    use_log("live start: asked with %d bytes (a request of its own: the data line's %d don't count)", n, LIVE_SEND_MAX);
    use_log_keep("live start: request made in %d ms, connected in %d (%s), sent in %d, answered in %d", (int)(b1 - b0), (int)(b2 - b1), known ? "known" : "new",
                 (int)(b3 - b2), (int)(now_ms() - b3));
    door_give(c, true);
    c = NULL;
    if (len < 0 || (status != 200 && status != 201)) {
        ESP_LOGW(TAG, "by itself: OpenAI answered %d", len < 0 ? len : status);
        why(len < 0 ? "Couldn't reach OpenAI. Try again." : status == 401 ? "OpenAI didn't take the key. Turn your Mac on once." :
            status == 429 ? "OpenAI said no: busy, or out of credit." : "OpenAI had a problem. Try again.");
        if (len >= 0) s_solo_sent = !live_refused(status);
        if (status == 401) live_kit_nudge();   // a new key on the Mac: fetched once it answers
        goto out;
    }
    month_talk_begin();   // made, so charged, whatever comes of it
    res = cJSON_Parse(got);
    const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(res, "session"), "id"));
    if (!id) id = cJSON_GetStringValue(cJSON_GetObjectItem(res, "id"));
    const char *answer = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(res, "transport"), "sdp"));
    if (!live_sid_ok(id)) { why("OpenAI sent an unexpected answer."); goto out; }   // no id: nothing to hang up or count
    strlcpy(sid, id, sizeof(sid));
    s_ms_answer = now_ms() - s_t0;
    if (!s_tries) mem_stage("oai");                     // the session asked for over HTTPS: its TLS, then the answer
    const char *end = "hung up";
    if (!answer || strlen(answer) > LIVE_SDP_MAX || !live_rtc_answer(answer)) {
        why(answer ? "Couldn't connect to OpenAI. Try again." : "OpenAI sent an unexpected answer.");
        end = "no answer";
        atomic_store(&s_stop, true);
    }
    cJSON_Delete(res);   // the talk keeps the id and the key, nothing else of all this: 40 KB of PSRAM back
    res = NULL;
    heap_caps_free(got);
    heap_caps_free(sess);
    got = sess = NULL;
    again = carry_on(sid, key, began, 0, most_ms, false, end);
    month_talk_end();
out:
    if (c) esp_http_client_cleanup(c);
    if (key) memset(key, 0, KIT_KEY_MAX + 1);
    heap_caps_free(key);
    heap_caps_free(sess);
    heap_caps_free(got);
    cJSON_free(body);
    cJSON_Delete(req);
    cJSON_Delete(res);
    return again;
}

// The Mac's line dropped mid-call (22 Dec: "Lost your Mac, so I ended the call" at -71 dBm). The
// sound never went through the Mac, so the call goes on: the Mac made the session, so it stays valid. Puffs reads
// OpenAI's events itself from now on, answers the lookups with its own tools, and asks OpenAI to hand it the tools
// for the rest of the call (session.update, with the kept kit's settings). If OpenAI won't, the lookups still come
// as before and are answered here (deleg_tick). The Mac coming back changes nothing until the call ends: handing
// the lookups back mid-call could answer one twice or not at all, and the next call goes through it again
static char *carry_tools(cJSON *s)   // the event that asks for Puffs' tools, from the kept kit's session s; NULL: none to ask for
{
    cJSON *dl = cJSON_DetachItemFromObject(s, "delegation"), *up = NULL;
    char *ev = NULL;
    if (dl && puffs_tools(cJSON_GetObjectItem(dl, "responses"), DRAW_TOOL_HINT " " LT_CARRY_HINT) && (up = cJSON_CreateObject())) {
        cJSON_AddStringToObject(up, "type", "session.update");
        cJSON_AddItemToObject(cJSON_AddObjectToObject(up, "session"), "delegation", dl);
        dl = NULL;
        ev = cJSON_PrintUnformatted(up);
    }
    cJSON_Delete(dl);
    cJSON_Delete(up);
    return ev;
}
static bool carry_from_mac(int64_t began, int64_t talk_at)   // true: as carry_on
{
    char *key = heap_caps_calloc(1, KIT_KEY_MAX + 1, MALLOC_CAP_SPIRAM);
    char *sess = heap_caps_calloc(1, KIT_SESSION_MAX + 1, MALLOC_CAP_SPIRAM);
    int most_ms = KIT_MOST_S * 1000;
    bool kit = key && sess && live_kit_take(key, KIT_KEY_MAX + 1, sess, KIT_SESSION_MAX + 1, &most_ms);
    if (!kit && key) key[0] = 0;
    if (!kit) most_ms = KIT_MOST_S * 1000;
    atomic_store(&s_heard_at, (int)(now_ms() - s_t0));   // the quiet minute starts now
    atomic_store(&s_carry, true);
    month_talk_carry();
    mailcal_strangers();   // the Mac may have read mail or the web into this call: Puffs can't know, so no mail to others
    use_log_keep("live: Mac lost mid-call, carrying on by itself (tools on Puffs)");
    cJSON *s = kit ? cJSON_Parse(sess) : NULL;
    if (sess) memset(sess, 0, KIT_SESSION_MAX + 1);
    tools_ev_done();
    s_tools_ev = carry_tools(s);   // (sent in carry_on)
    cJSON_Delete(s);
    heap_caps_free(sess);
    bool again = carry_on(s_sid, kit ? key : NULL, began, talk_at, most_ms, true, "hung up");
    month_talk_end();
    if (kit) s_sid[0] = 0;   // hung up there
    if (key) memset(key, 0, KIT_KEY_MAX + 1);
    heap_caps_free(key);
    return again;
}

static void own_gave_up(void)
{
    use_log_keep("live own way: no start (%s), so the Mac is asked", s_why);
    portENTER_CRITICAL(&s_mux);
    s_why[0] = 0;
    portEXIT_CRITICAL(&s_mux);
    atomic_store(&s_solo, false);
}
// One link: its opening, the call, its close. true: it never came up and is to be made once more
static bool run_link(char *sdp, int64_t began)
{
    bool again = false;
    static const live_rtc_events_t ev = { .sound = on_sound, .up = on_up, .down = on_down, .event = on_event };
    bool opened = live_rtc_open(&ev);
    s_ms_open = (int)(now_ms() - s_t0);
    const char *offer = opened ? live_rtc_offer(5000) : NULL;
    esp_http_client_handle_t c = NULL;
    sync_seal_t *seal = NULL;
    if (!s_tries) mem_stage("open");   // (a second link: all of it is the "again" stage)
    s_ms_offer = now_ms() - s_t0;
    if (!offer) { why("Couldn't get the call ready. Try again."); goto done; }

    // The Mac off (21 Dec): with a kept kit, at home, Puffs starts the call with OpenAI itself when the
    // Mac doesn't take it within LIVE_MAC_WAIT_MS (no reply headers), or straight away when it's known to be off.
    // A Mac that answered at all is never gone around: it may have opened a paid session already
    bool kit = live_kit_have();
    const bool own = live_own_way(live_own_on(), kit, sync_away());
    if ((own || s_again_at || !live_try_mac(mac_known_offline(), kit)) && live_go_solo(MAC_UNREACHED, kit, sync_away())) {
        s_mac_way = own ? "own way" : s_again_at ? "the same talk" : "known away";
        unlinked_hang_up();   // (a first link's session on the Mac: nothing else ends it now)
        again = run_solo(offer, began);
        if (!live_own_back(own && !s_again_at, s_solo_sent, atomic_load(&s_stop), mac_known_offline(), (int)(now_ms() - began))) goto done;
        own_gave_up();   // (only with the switch on) the Mac takes it, as without the switch
    }
    int64_t m0 = now_ms(), m_open = -1, m_sent = -1;   // one wait in all, the address looked up inside it (29 Dec: 7 s before)
    int way;
    const char *mac_url = sync_bridge_url_call(&way);
    s_mac_way = bridge_way_name(way);
    if (way == BA_NONE && live_go_solo(MAC_UNREACHED, kit, sync_away())) {   // the name isn't there: the Mac is asleep
        s_mac_waited += (int)(now_ms() - m0);
        mac_call_unreached();
        unlinked_hang_up();
        again = run_solo(offer, began);
        goto done;
    }
    char url[176];
    snprintf(url, sizeof(url), "%s/live/call?voice=%s%s%s%s%s", mac_url, s_voice, s_about[0] ? "&about=" : "", s_about,
             sonos_find_on() ? "&find=1&go_on=1" : "",   // music by name comes back here to be started ('L' "find")
             sync_away() ? "" : "&first=1&remind=1");    // so do the first room and reminders ('L' "first", "remind"); /live/found takes its answer at home only
    esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = kit ? bridge_open_ms(way, live_mac_wait_ms(kit), (int)(now_ms() - m0)) : live_mac_wait_ms(kit), .buffer_size = 2048 };
    sync_http_tls(&cfg);
    c = esp_http_client_init(&cfg);
    if (!c) { why("Couldn't get the call ready. Try again."); goto done; }
    esp_http_client_set_header(c, "Content-Type", "application/sdp");
    sync_http_auth(c, HTTP_METHOD_POST, url, true, &seal);
    // the drawing it began over goes to the Mac on a line of its own under the offer, sealed with it (puffs_live_link.py
    // takes it out; an SDP reader leaves an attribute it doesn't know alone)
    char *with = about_line(offer);
    const char *to_mac = with ? with : offer;
    int n = strlen(to_mac);
    int len = -1, status = 0;
    // one wait in all, not one per step (22 Dec: connect, send and headers each took their own 3 s: 10.6 s)
    bool opened_mac = seal && esp_http_client_open(c, sync_http_len(seal, n)) == ESP_OK;
    if (seal && !opened_mac && bridge_open_again(way, now_ms() - m0, LIVE_MAC_RETRY_BEFORE_MS)) {   // refused or reset at once: one more, same wait in all
        sync_bridge_forget();
        esp_http_client_close(c);
        opened_mac = esp_http_client_open(c, sync_http_len(seal, n)) == ESP_OK;
        use_log_keep("live call: the Mac's first connect failed at once, tried again (%s)", opened_mac ? "opened" : "failed too");
    }
    if (opened_mac) {
        m_open = now_ms() - m0;
        if (m_open < live_mac_wait_ms(kit) && sync_http_write(c, seal, to_mac, n, true)) {
            m_sent = now_ms() - m0;
            int left = live_mac_wait_ms(kit) - (int)m_sent;
            if (left > 0 || !kit) {
                if (kit) esp_http_client_set_timeout_ms(c, left < 300 ? 300 : left);
                len = esp_http_client_fetch_headers(c);
                status = esp_http_client_get_status_code(c);
            }
        }
    }
    heap_caps_free(with);
    s_ms_mac = now_ms() - s_t0;
    if (len < 0) use_log_keep("live call: the Mac didn't take it (connect %d, sent %d, gave up at %d ms, %s)", (int)m_open, (int)m_sent,
                         (int)(now_ms() - m0), s_mac_way);
    s_mac_waited += (int)(now_ms() - m0);
    if (len < 0) sync_bridge_forget();   // looked up again at the next check-in
    if (len < 0 && kit) mac_call_unreached();
    if (len < 0 && seal && live_go_solo(MAC_UNREACHED, kit, sync_away())) {
        esp_http_client_close(c);      // nothing reached the Mac's call: no session there to end
        esp_http_client_cleanup(c);
        c = NULL;
        sync_http_done(&seal);
        unlinked_hang_up();
        again = run_solo(offer, began);
        goto done;
    }
    if (!seal || len < 0 || status != 200) {
        ESP_LOGW(TAG, "the Mac answered %d", len < 0 ? len : status);
        why(!seal || len < 0 ? "Your Mac isn't answering. Is it on?" : status == 404 ? "Live voice is off on your Mac." :
            status == 401 ? "Your Mac didn't accept the keychain." : "Your Mac had a problem. Try again.");
        goto done;
    }
    s_sid[0] = 0;   // a first link's session: the Mac ends it as it takes this call (puffs_live_link.py, old.stop)
    esp_http_client_set_timeout_ms(c, LIVE_CONNECT_MS);   // the Mac has it: its usual time to connect
    live_frames_t f = { .buf = sdp };
    char in[256];
    int64_t beat = now_ms();
    bool talking = false, carry = false;
    while (!atomic_load(&s_stop)) {
        int k = sync_http_read(c, seal, in, sizeof(in));   // the Mac says something every second
        if (k <= 0 && live_carry_on(s_ms_answer > 0, atomic_load(&s_stop), talking ? link_gone() : atomic_load(&s_down))) { carry = true; break; }
        if (k <= 0) { why("Lost your Mac, so I ended the call."); break; }   // before OpenAI's answer: no call yet
        beat = now_ms();
        atomic_store(&s_beat_ms, beat);
        if (audio_incognito()) { why("Silent is on, so I ended the call."); break; }   // no sound to talk with, and it costs
        mem_look();
        live_frames_feed(&f, (const uint8_t *)in, k, on_frame, NULL);
        live_link_t link = talking ? LIVE_LINK_GO : link_step();
        if (link == LIVE_LINK_AGAIN) { again = true; break; }
        if (link == LIVE_LINK_FAIL) {
            why("OpenAI didn't answer. Try again.");
            let_go();   // the screen and the speaker first; the session is ended behind them
            break;
        }
        if (talking && relink_due()) { again = true; break; }
        if (link_gone()) { why(talk_link_over() ? LIVE_WIFI_DROPPED : "The connection to OpenAI dropped."); break; }
        if (!talking && atomic_load(&s_up)) {
            talking = true;
            face_back(false);   // up: the face moves again (its read-ahead stays let go till the call ends)
            mem_stage("connect");
            s_ms_up = now_ms() - s_t0;
            esp_http_client_set_timeout_ms(c, LIVE_BEAT_LOST_MS);
            if (atomic_load(&s_state) == LIVE_CONNECTING) atomic_store(&s_state, LIVE_LISTENING);
            atomic_store(&s_mic_run, true);
            ESP_LOGI(TAG, "talking %lld ms after the start", now_ms() - began);
        }
        live_end_t e = live_check(now_ms(), talking || !s_again_at ? began : s_again_at, beat, talking);
        if (e == LIVE_NO_ANSWER) why("OpenAI didn't answer. Try again.");
        if (e == LIVE_TOO_LONG) why("That was ten minutes, so I ended the call.");
        if (e != LIVE_GO) break;
    }
    if (carry) {                       // the Mac's line closes; the call goes on (puffs_live_link.py: the Mac lets go)
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
        c = NULL;
        sync_http_done(&seal);
        again = carry_from_mac(began, talking ? s_t0 + s_ms_up : 0);
    } else if (!atomic_load(&s_down)) {
        live_rtc_send("{\"type\":\"session.close\"}");   // ended here: the session ends at OpenAI, not only the Mac's line
    }
done:
    mem_stage(again ? "again" : "talk");
    if (!again) atomic_store(&s_mic_shut, true);   // (again: what you say is still kept, live_early)
    if (c) { esp_http_client_close(c); esp_http_client_cleanup(c); }   // the Mac sees this; session.close above ended the call
    sync_http_done(&seal);
    if (opened) {
        vTaskDelay(pdMS_TO_TICKS(40));   // a mic frame may still be on its way in
        live_rtc_close();
    }
    return again;
}

#define LIVE_JOIN_WAIT_MS 8000   // a start joins in 6 to 7 s; about what the kept words' buffer holds
static void run_call(char *sdp)
{
    int64_t began = now_ms();
    sync_talk_first();   // no look and no change of access point from here until it's over
    // pressed as Puffs starts, or between two access points: the join is waited for, your words kept meanwhile (30 Dec)
    for (int64_t t = now_ms(); (!sync_connected() || sync_moving()) && sync_enabled() && now_ms() - t < LIVE_JOIN_WAIT_MS && !atomic_load(&s_stop);)
        vTaskDelay(pdMS_TO_TICKS(50));
    if (atomic_load(&s_stop)) return;
    if (!sync_connected()) { why("Not on Wi-Fi. Try again in a moment."); return; }
    began = now_ms();
    s_ms_task = (int)(now_ms() - s_t0);
    s_cpu_mhz = esp_clk_cpu_freq() / 1000000;
    wifi_ps_type_t ps = WIFI_PS_NONE;
    esp_wifi_get_ps(&ps);
    s_ps_was = (int)ps;
    esp_wifi_set_ps(WIFI_PS_NONE);
    talk_link_begin(false);   // a Wi-Fi drop from here is waited through (talk_link.h)
    // Not up: that link is closed whole (its tasks, codecs and buffers given back) before the next one is opened, so the
    // two are never held together
    int first[5] = { -1 };   // the press's own times, for the log at the end
    s_again_at = 0;
    s_old_sid[0] = 0;
    for (s_tries = 0; run_link(sdp, began) && !atomic_load(&s_stop); s_tries++) {
        if (s_again_at) {
            first[0] = s_ms_open; first[1] = s_ms_offer; first[2] = s_ms_mac; first[3] = s_ms_answer; first[4] = s_ms_up;
            use_log_keep("live link: dead after a drop, a new one inside the talk; the old closed in %d ms", (int)(now_ms() - s_again_at));
        } else use_log_keep("live link: not up %d ms after the press, once more; %d ms of your words kept", (int)(now_ms() - s_t0),
                            live_early_ms(&s_early));
        s_ms_answer = 0;
        atomic_store(&s_up, false);
        atomic_store(&s_down, false);
        atomic_store(&s_closed, false);
        atomic_store(&s_solo, false);
        atomic_store(&s_carry, false);
        atomic_store(&s_beat_ms, 0);
    }
    talk_link_end();
    live_rtc_mic_end();   // (stopped before the new link was opened)
    if (s_again_at) {
        if (atomic_load(&s_up)) use_log_keep("live link: the new one was up in %d ms, answered in %d", (int)(s_t0 + s_ms_up - s_again_at), (int)(s_t0 + s_ms_answer - s_again_at));
        else use_log_keep("live link: the new one never came up");
        if (first[0] >= 0) { s_ms_open = first[0]; s_ms_offer = first[1]; s_ms_mac = first[2]; s_ms_answer = first[3]; s_ms_up = first[4]; }
        s_again_at = 0;
    } else if (s_tries && atomic_load(&s_up)) use_log_keep("live link: the second one came up, %d ms after the press", s_ms_up);
    if (!atomic_load(&s_up) && s_sid[0]) {   // failed, or hung up while it was connecting
        let_go();
        unlinked_hang_up();
    }
    if (s_old_sid[0] && sync_connected()) { let_go(); old_hang_up(); }
    if (!draw_busy()) esp_wifi_set_ps(WIFI_PS_MIN_MODEM);   // a drawing still coming in keeps full speed (it puts it back)
}

// Room for the call, before its big pieces and the connection (26 Dec: started from Messages' record screen
// as Messages opened as one 432 KB picture, PSRAM fell to 8 KB and the call ended at once, "Couldn't get the call
// ready"). A sheet moving or holding its picture: wait for it (up to LIVE_GATE_SHEET_MS); still short (a sheet or not:
// Music open and playing left 128 KB): Alerts' picture and the pool's spares go, then the face's read-ahead (the face
// holds its frame till the call is up), one silent wait, then it fails. need: the biggest piece still to take
// (live_gate_block; 27 Dec: after three calls from home with a face playing, largest 54 KB, and the next two
// failed asking for 128 KB the call already kept). This task, no display lock: nav_sheet_busy is an atomic. The mic
// is already kept meanwhile (s_early)
// the call's three big buffers (~176 KB), kept from call to call (live_task; also live_sim's), and freed
// LIVE_KEEP_GRACE_MS after the last one ends (live_keep_tick), or at once when Faces opens (live_keep_free). Taken from
// PSRAM's top (psram_top_alloc, 27 Dec: taken from the big block's bottom, small pieces of the call landed
// above them, and once they went their room no longer joined the big block)
static char *sdp_keep;
static int16_t *ring_keep, *early_keep;
static _Atomic int64_t s_keep_end;   // when the last call (or callsim) ended; 0: none since they were freed or taken
static void keep_ended(void) { int64_t e = now_ms(); atomic_store(&s_keep_end, e > 0 ? e : 1); }
static bool s_face_held;   // this call held the face and has its read-ahead (sprites_call_room)
static void face_back(bool ring_too)
{
    if (!s_face_held) return;
    sprites_hold(SPRITES_HOLD_CALL, false);   // the face moves again (read straight from the card)
    if (ring_too) { sprites_call_room(false); s_face_held = false; }   // its ring is made again at its next start
}
static bool call_room(size_t need)
{
    int64_t t0 = now_ms(), freed_at = 0;
    bool warm = false, face = false, said = false, sheet = false;
    for (;;) {
        live_gate_in_t g = { .stop = atomic_load(&s_stop), .sheet_busy = nav_sheet_busy(), .waited_ms = (int)(now_ms() - t0),
                             .warm_freed = warm, .face_freed = face, .since_free_ms = warm ? (int)(now_ms() - freed_at) : 0,
                             .free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                             .largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), .need_block = need };
        live_gate_t d = live_gate(&g);
        if (d == LIVE_GATE_WAIT) {
            if (!said && g.sheet_busy && !warm) {
                said = sheet = true;
                use_log("live mem: a sheet moves or holds its picture, the call waits; free %u largest %u KB",
                        (unsigned)(g.free / 1024), (unsigned)(g.largest / 1024));
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        unsigned ms = (unsigned)g.waited_ms, fk = (unsigned)(g.free / 1024), lk = (unsigned)(g.largest / 1024);
        if (said || warm) use_log("live mem: waited %u ms for %s; PSRAM free %u largest %u KB (needs %u)", ms,
                                  sheet ? "the sheet's picture" : "room", fk, lk, (unsigned)(need / 1024));
        if (d == LIVE_GATE_GO) return true;
        if (d == LIVE_GATE_STOPPED) { use_log_keep("live mem: hung up while waiting for room (%u ms)", ms); return false; }
        if (d == LIVE_GATE_FAIL) {
            use_log("live mem: still short after Alerts' picture and the face's ring went, free %u largest %u KB: no call",
                    fk, lk);
            why("Call didn't start. Try again.");
            return false;
        }
        if (d == LIVE_GATE_FREE_FACE) {
            use_log("live mem: still short, free %u largest %u KB: the face's read-ahead goes (%s), the face holds", fk, lk,
                    sprites_ra_kept() ? "kept" : "none");
            s_face_held = true;
            sprites_hold(SPRITES_HOLD_CALL, true);
            sprites_call_room(true);
            face = said = true;
            freed_at = now_ms();
            continue;
        }
        use_log("live mem: short for the call, free %u largest %u KB: Alerts' picture goes", fk, lk);   // LIVE_GATE_FREE_WARM
        gallery_talk_give();   // a sent drawing's bubble (163 KB each): read again once there's room
        watch_warm_free();   // (and the pool's spare blocks)
        warm = said = true;
        freed_at = now_ms();
    }
}

static void live_task(void *arg)
{
    size_t in0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), ps0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    s_t0 = now_ms();
    nest_make_room();   // a camera's live view gives its memory back before the call takes any
    live_level_begin(&s_level, s_voice);
    s_ms_offer = s_ms_mac = s_ms_answer = s_ms_up = 0;
    s_volt_said = false;
    s_mac_waited = 0;
    s_mac_way = "not asked";
    s_ms_task = s_ms_open = s_cpu_mhz = s_ps_was = 0;
    atomic_store(&s_ms_sound, 0);
    atomic_store(&s_cut_ins, 0);
    mem_begin();
    mem_map("call start");   // PSRAM's pieces before and after each call (sizes only; 27 Dec fragmentation)
    // the call's three big buffers (~176 KB) are kept from call to call: freeing and taking them each call left PSRAM in
    // pieces (21 Dec: largest 288 KB after a call, the camera clip had no room to play). Since 27 Dec they go
    // back LIVE_KEEP_GRACE_MS after a call (kept for good, they cost Pals and Alerts their room) and are taken again
    // here largest first
    // the first words first: the mic is kept from here, through the wait for room below (26 Dec)
    // 8 s while connecting when PSRAM can spare it (taken only now, let go once sent); else the kept 4 s one. The big one is asked
    // for first and then is the only one: with the 4 s one taken before it there was no room, and 3 s of words were lost (30 Dec)
    // no room for either: the call still works, as before, without the first words
    int16_t *big = NULL;
    if (live_early_big_ok(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)))
        big = heap_caps_malloc(LIVE_EARLY_BIG_CAP * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!big && !early_keep) early_keep = psram_top_alloc(LIVE_EARLY_CAP * sizeof(int16_t));
    atomic_store(&s_early_big, big);
    s_early = big ? (live_early_t){ .buf = big, .cap = LIVE_EARLY_BIG_CAP } : (live_early_t){ .buf = early_keep, .cap = LIVE_EARLY_CAP };
    s_early_kb = s_early.buf ? (unsigned)(s_early.cap * sizeof(int16_t) / 1024) : 0;
    atomic_store(&s_mic_run, false);
    atomic_store(&s_mic_shut, false);
    atomic_store(&s_mic_quiet, false);
    atomic_store(&s_spk_mute, false);
    atomic_store(&s_mute_ms, -1);
    atomic_store(&s_unsent_ms, -1);
    s_stop_who[0] = 0;
    s_spk_db = -90;
    s_hush = (live_hush_t){ 0 };
    atomic_store(&s_loud_at, 0);
    atomic_store(&s_hush_want, false);
    atomic_store(&s_flush, false);
    audio_live(on_mic);
    bool room = call_room(live_gate_block(big ? big : early_keep, ring_keep, sdp_keep, RING * sizeof(int16_t), LIVE_SDP_MAX + 1));
    if (room) {   // largest first (the first-words buffer above), so the small ones never split a big hole
        if (!ring_keep) ring_keep = psram_top_alloc(RING * sizeof(int16_t));
        if (!sdp_keep) sdp_keep = psram_top_alloc(LIVE_SDP_MAX + 1);
    }
    char *sdp = sdp_keep;
    s_ring = (live_ring_t){ .buf = ring_keep, .cap = RING, .lead = LEAD };
    s_stut = (chime_gap_t){ 0 };
    atomic_store(&s_spk_run, true);
    atomic_store(&s_spk_gone, false);
    bool spk = false;
    // over the connection (7), the encoder and the screen (6): 4-5% of a core, and the only one of them that is heard waiting
    if (room && sdp && s_ring.buf) spk = xTaskCreateWithCaps(speaker_task, "livespk", 4096, NULL, 8, NULL, MALLOC_CAP_SPIRAM) == pdPASS;
    if (spk) {
        run_call(sdp);
        audio_live(NULL);
        atomic_store(&s_spk_run, false);
        while (!atomic_load(&s_spk_gone)) vTaskDelay(pdMS_TO_TICKS(5));
        vTaskDelay(pdMS_TO_TICKS(60));   // the canceller goes back on the capture task's next frame
    } else {
        audio_live(NULL);
        atomic_store(&s_spk_run, false);
        vTaskDelay(pdMS_TO_TICKS(60));   // (as above)
        if (room) why("Not enough memory for a call right now.");   // (hung up while waiting: no reason, "hung up")
    }
    face_back(true);      // a face held for the call: moving again, its read-ahead back
    s_early.buf = NULL;   // (kept: see above)
    heap_caps_free(atomic_exchange(&s_early_big, NULL));   // never drained (the mic is off by now): back
    unsigned dry = s_ring.dry, lost = s_ring.lost;
    char gaps[200];
    int gap_n = live_gaps_line(&s_ring, gaps, sizeof(gaps));
    s_ring = (live_ring_t){ 0 };
    mem_end(in0);
    mem_map("call end");
    gallery_talk_end(gt_end_word(s_why, s_you_turns), s_you_turns, s_int_low / 1024, s_blk_low / 1024, s_ps_low / 1024);
    // for tools/fps_report.py. No words from the call in here, ever
    use_log_keep("live offer: task %d open %d offer %d ms; cpu %d MHz, power save was %d (0 none, 1 min, 2 max)", s_ms_task,
            s_ms_open, s_ms_offer, s_cpu_mhz, s_ps_was);
    use_log_keep("live route: %s, %d ms on the Mac (%s)", atomic_load(&s_solo) ? "OpenAI direct" : "the Mac", s_mac_waited, s_mac_way);
    use_log_keep("live call: from %s, offer %d mac %d answer %d up %d sound %d ms, lasted %d s", s_from, s_ms_offer, s_ms_mac,
            s_ms_answer, s_ms_up, atomic_load(&s_ms_sound), (int)((now_ms() - s_t0) / 1000));
    use_log_keep("live early: %u ms said while connecting, %u ms lost, buffer %u KB, %u ms before it left out, backlog %u ms as it came up, gone after %u ms", (unsigned)(s_early.most / 16),
            (unsigned)(s_early.lost / 16), s_early_kb, (unsigned)(s_early.before / 16), (unsigned)(s_early.at_up / 16), (unsigned)(s_early.behind / 16));
    if (s_level.frames)                // (peaks are rounded off, so nothing clips)
        use_log_keep("live level: came at %.0f dBFS, gain %+.1f dB, %.1f%% rounded", live_level_db(&s_level), 20 * log10f(s_level.gain),
                s_level.samples ? 100.0f * s_level.rounded / s_level.samples : 0.0f);
    use_log_keep("live end: gaps %u, lost %u ms, cut-ins %d, %s", dry, lost / 16, atomic_load(&s_cut_ins), s_why[0] ? s_why : "hung up");
    use_log_keep("live speaker: ran empty %d times while Puffs spoke, worst %d ms", s_stut.gaps, (int)s_stut.worst_bufs * s_stut_ms);
    if (gap_n) use_log_keep("live gaps: %d inside an answer; the worst, by when in the talk: %s", gap_n, gaps);
    if (atomic_load(&s_spk_mute))      // Stop with words unanswered: quiet at once, the line closed once the answer was in
        use_log_keep("live stop: tap to quiet %d ms, line closed %d ms after, in the background", atomic_load(&s_mute_ms),
                (int)(now_ms() - s_t0) - atomic_load(&s_mute_at));
    else if (atomic_load(&s_stop_at) > 0)   // a hang-up: from the tap to the speaker quiet, and to the line closed
        use_log_keep("live stop: tap to silence %d ms, tap to closed %d ms (%s)", atomic_load(&s_silent_ms),
                (int)(now_ms() - s_t0) - atomic_load(&s_stop_at), s_stop_who[0] ? s_stop_who : "?");
    ESP_LOGI(TAG, "ended (%s); internal %+d, PSRAM %+d bytes against before", s_why[0] ? s_why : "hung up",
             (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL) - (int)in0, (int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM) - (int)ps0);
    if (!atomic_load(&s_solo) && s_ms_mac) live_kit_nudge();   // after a call through the Mac: its kit, fresh
    house_notes_call_end(!mailcal_read_private());   // after mail or the calendar nothing said is kept, as on the Mac
    atomic_store(&s_state, LIVE_ENDED);
    keep_ended();   // the kept buffers: LIVE_KEEP_GRACE_MS for a redial, then back
    atomic_store(&s_busy, false);
    vTaskDeleteWithCaps(NULL);
}

bool live_start(const char *voice, const char *from, const char *about)
{
    if (audio_incognito() || talk_busy() || atomic_exchange(&s_busy, true)) return false;   // a question has the mics
    atomic_store(&s_keep_end, 0);   // a redial in the grace: the kept buffers are this call's
    mem_rescue_give();   // PSRAM's last-resort block too, for the call's length (taken again after it)
    watch_warm_free();   // Alerts' made-ahead picture (434 KB) and the pool's spare blocks: no pull in a call (26 Dec:
                         // PSRAM down to 38 KB free in a call). Not made again till the call ends (warm_busy)
    gallery_call_room();   // and the Gallery's rows read ahead (up to 580 KB)
    strlcpy(s_voice, voice && *voice ? voice : "marin", sizeof(s_voice));   // always one of live_app.c's list
    strlcpy(s_from, from, sizeof(s_from));
    strlcpy(s_about, about ? about : "", sizeof(s_about));
    if (s_about[strspn(s_about, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")]) s_about[0] = 0;   // it goes in an address
    portENTER_CRITICAL(&s_mux);
    s_why[0] = s_words[0] = s_said[0] = s_sid[0] = 0;
    for (int i = 0; i < DELEGS; i++) s_deleg[i][0] = 0;
    s_words_new = false;
    s_piece_at = s_piece_n = 0;
    s_you_turns = s_puffs_turns = s_piece_drop = 0;
    s_turn_at = 0;
    atomic_store(&s_utt_ms, 0);
    atomic_store(&s_utt_quiet, 60000);
    atomic_store(&s_utt_n, 0);
    portEXIT_CRITICAL(&s_mux);
    atomic_store(&s_added, false);
    free(atomic_exchange(&s_saved, NULL));
    free(live_card());
    free(live_draft());
    free(live_text());
    atomic_store(&s_prop_new, false);
    atomic_store(&s_stop, false);
    atomic_store(&s_stop_at, 0);
    atomic_store(&s_silent_ms, 0);
    atomic_store(&s_up, false);
    atomic_store(&s_down, false);
    atomic_store(&s_beat_ms, 0);
    atomic_store(&s_solo, false);
    atomic_store(&s_carry, false);
    atomic_store(&s_closed, false);
    atomic_store(&s_heard_at, 0);
    atomic_store(&s_voice_in_at, 0);
    atomic_store(&s_tool_due, false);
    atomic_store(&s_again_n, 0);
    atomic_store(&s_note_due, false);   // (a note left from an earlier call never goes to this one)
    atomic_store(&s_draw_ask, false);
    atomic_store(&s_turn_tool, false);
    place_after_begin();
    live_tools_begin();
    house_notes_call_begin(s_about);
    mailcal_call_begin();
    mynotes_call_begin();
    atomic_store(&s_state, LIVE_CONNECTING);
    if (xTaskCreateWithCaps(live_task, "live", 8192, NULL, 5, NULL, MALLOC_CAP_SPIRAM) == pdPASS) return true;
    atomic_store(&s_state, LIVE_OFF);
    atomic_store(&s_busy, false);
    return false;
}

// A hang-up acts at once (21 Dec):
// nothing more goes out, what waited to play is dropped, new sound from OpenAI is dropped, and the speaker
// task lets the speaker go within a frame, so Messages ends the call (chime, "Call ended") before the slow part:
// the Mac's line and WebRTC close behind it on this task
void live_stop_by(const char *who)
{
    if (atomic_load(&s_busy) && !atomic_load(&s_stop) && who) strlcpy(s_stop_who, who, sizeof(s_stop_who));
    live_stop();
}
bool live_finish(void)
{
    if (!atomic_load(&s_busy) || atomic_load(&s_stop) || atomic_load(&s_mic_quiet)) return false;
    atomic_store(&s_unsent_ms, live_early_ms(&s_early));
    atomic_store(&s_mic_quiet, true);
    atomic_store(&s_mute_at, (int)(now_ms() - s_t0));
    atomic_store(&s_mute_ms, -1);
    atomic_store(&s_loud_at, 0);         // not speaking from here: nothing of it is heard
    atomic_store(&s_spk_mute, true);
    atomic_store(&s_flush, true);
    return true;
}
bool live_finishing(void) { return atomic_load(&s_mic_quiet); }
int live_unsent_ms(void) { return atomic_load(&s_unsent_ms); }
int live_kept_ms(void) { return atomic_load(&s_busy) ? live_early_ms(&s_early) : 0; }   // kept, not yet sent, now
void live_stop(void)
{
    if (atomic_load(&s_busy) && !atomic_load(&s_stop)) atomic_store(&s_stop_at, (int)(now_ms() - s_t0));
    atomic_store(&s_mic_shut, true);
    atomic_store(&s_flush, true);
    atomic_store(&s_stop, true);
}
bool live_hung(void) { return atomic_load(&s_stop) && atomic_load(&s_spk_gone); }
live_state_t live_state(void) { return atomic_load(&s_state); }
static atomic_bool s_sim_live;   // a practice call holds its memory
int live_mem_state(void) { return atomic_load(&s_sim_live) ? LIVE_LISTENING : (int)atomic_load(&s_state); }
bool live_busy(void) { return atomic_load(&s_busy); }
// The kept buffers back (27 Dec: kept after every call and callsim, ~176 KB of PSRAM for good; an install, or the face
// coming back short of room, wants them): only between calls (s_busy claimed here so no call starts meanwhile); the
// next call takes them again
bool live_keep_free(void)
{
    if (atomic_exchange(&s_busy, true)) return false;
    atomic_store(&s_keep_end, 0);
    bool any = sdp_keep || ring_keep || early_keep;
    heap_caps_free(sdp_keep);
    heap_caps_free(ring_keep);
    heap_caps_free(early_keep);
    sdp_keep = NULL;
    ring_keep = early_keep = NULL;
    atomic_store(&s_busy, false);
    return any;
}
// The grace over (mem_rescue's task, every 2 s): the kept buffers back, logged with what PSRAM has then
bool live_keep_held(void) { return early_keep || ring_keep || sdp_keep; }
void live_keep_tick(void)
{
    if (!live_keep_due(atomic_load(&s_keep_end), now_ms())) return;
    if (live_keep_free())
        use_log("live keep: the call's buffers back after %d s; PSRAM free %u largest %u KB", LIVE_KEEP_GRACE_MS / 1000,
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}

// "callsim" (27 Dec): a call's memory with no mic, no network and no sound, for a silent soak with a face, the bar,
// Music or Sheets up. In a real call's order: Alerts' picture and the last-resort block go, the first-words buffer,
// the gate (holding the face and freeing its read-ahead if short, as a call), the SDP and speaker buffers, then the
// connection's pieces (TLS 2 x 17 KB, WebRTC 32 KB, LIVE_SIM_SMALL_N x 8 KB: a call's low is ~300 KB under its
// start; internal: a real call's take in its pieces, live_sim_int_kb, never under LIVE_SIM_INT_FLOOR_KB free) held
// LIVE_SIM_HOLD_MS, freed every other one first (as a call's pieces come back out of order), then the rest. Logged:
// the gate, PSRAM before/low/after, internal free/largest before, low (the allocator's minimum over the whole sim;
// the 100 ms samples' low beside it), after, the map
#define LIVE_SIM_SMALL_N 26
#define LIVE_SIM_HOLD_MS 3000
static int s_sim_ms = LIVE_SIM_HOLD_MS;
// "callsim 80" (30 Dec: 7 KB of fast memory left with 80 KB of slow memory free): the rest of slow memory is taken too, down to
// that many KB, while the call's pieces are held. What falls back to fast memory then shows in the call_mem lines
#define LIVE_SIM_FILL_N 96
static int s_sim_leave_kb;   // 0: nothing more is taken
// "callsim drop 5": 2 s into a practice talk Wi-Fi really goes for so many s, while made-up packets of voice come 50 a second. As in a
// talk: held, kept, sent in order once it's back, or ended when the hold runs out. No sound, no call, nothing sent
#define LIVE_SIM_DROP_AT_MS 2000
static int s_sim_drop_ms;    // 0: no drop
// "callsim dead 2": the same with this talk's own kind of link (opened, its offer made, never sent: no call, nothing to pay), which stays dead
// once Wi-Fi is back. It is closed and made again as in a talk; the log says what each one took
#define LIVE_SIM_AGAIN_MS 1500   // OpenAI's part, only waited for: the old session's hang-up, the new one's answer, the handshake
static bool s_sim_dead;
static void sim_sound(const int16_t *x, size_t n) { (void)x; (void)n; }
static void sim_nothing(void) {}
static bool sim_link(const char *which)
{
    static const live_rtc_events_t ev = { .sound = sim_sound, .up = sim_nothing, .down = sim_nothing };
    const int64_t t = now_ms();
    const unsigned i0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024, p0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024;
    const bool ok = live_rtc_open(&ev) && live_rtc_offer(5000);
    use_log("callsim dead: the %s link %s in %d ms; fast memory %u to %u KB, slow %u to %u", which, ok ? "made" : "NOT made", (int)(now_ms() - t), i0,
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), p0, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    return ok;
}
// "callsim": the real list of Puffs' tools made as a carried talk makes it, its size, and as many blocks as the line takes for it, for a second
static void sim_tools(void)
{
    char *key = heap_caps_calloc(1, KIT_KEY_MAX + 1, MALLOC_CAP_SPIRAM), *sess = heap_caps_calloc(1, KIT_SESSION_MAX + 1, MALLOC_CAP_SPIRAM);
    int most_ms = 0;
    const unsigned i0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024;
    heap_caps_malloc_extmem_enable(SMALL_IN_CALL);
    if (key && sess && live_kit_take(key, KIT_KEY_MAX + 1, sess, KIT_SESSION_MAX + 1, &most_ms)) {
        cJSON *s = cJSON_Parse(sess), *rs = NULL;
        char *ev = carry_tools(s), *own = NULL;
        cJSON_Delete(s);
        s = cJSON_Parse(sess);   // a talk Puffs starts: the same tools, and its own way's
        rs = cJSON_GetObjectItem(cJSON_GetObjectItem(s, "delegation"), "responses");
        if (puffs_tools(rs, DRAW_TOOL_HINT " " LT_HINT)) { own_adds(rs); own = cJSON_PrintUnformatted(s); }
        cJSON_Delete(s);
        const int n = ev ? (int)strlen(ev) : 0;
        void *part[LIVE_SEND_MAX / LIVE_SEND_PART + 1] = { 0 };
        for (int i = 0; i * LIVE_SEND_PART < n && i < (int)(sizeof(part) / sizeof(part[0])); i++) part[i] = malloc(LIVE_SEND_PART + 28);
        const unsigned i1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024;
        vTaskDelay(pdMS_TO_TICKS(1000));
        for (size_t i = 0; i < sizeof(part) / sizeof(part[0]); i++) free(part[i]);
        use_log("callsim tools: carried on %d bytes, taking %d of the line's %d; a talk of Puffs' own %u, no limit; fast memory %u, with them %u KB",
                n, LIVE_SEND_TAKES(n), LIVE_SEND_MAX, own ? (unsigned)strlen(own) : 0, i0, i1);
        cJSON_free(ev);
        cJSON_free(own);
    }
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
    if (key) memset(key, 0, KIT_KEY_MAX + 1);
    if (sess) memset(sess, 0, KIT_SESSION_MAX + 1);
    heap_caps_free(key);
    heap_caps_free(sess);
}
static void sim_drop(void)
{
    const int64_t t0 = now_ms();
    int wrong = 0;
    bool went = false;
    int64_t up_at = 0;           // the new link is "up" then
    if (s_sim_dead && !sim_link("first")) { live_rtc_close(); return; }
    live_rtc_practice_begin();
    talk_link_begin(true);
    TickType_t at = xTaskGetTickCount();
    for (int64_t t = 0; t < LIVE_SIM_DROP_AT_MS + s_sim_drop_ms + 16000 && !atomic_load(&s_stop); t = now_ms() - t0) {
        if (!went && t >= LIVE_SIM_DROP_AT_MS) { went = true; if (s_sim_dead) talk_link_practice_dead(); if (!sync_practice_drop(s_sim_drop_ms)) { use_log("callsim drop: not on home's Wi-Fi"); break; } }
        if (went && s_sim_dead && !up_at && talk_link_again(false) == RELINK_NOW) {
            talk_link_again_begin();
            live_rtc_mic_stays();
            live_rtc_close();
            if (!sim_link("second")) break;
            up_at = now_ms() + LIVE_SIM_AGAIN_MS;
            at = xTaskGetTickCount();
        }
        if (up_at && now_ms() >= up_at) talk_link_again_up();
        wrong = live_rtc_practice_frame();
        live_rtc_kept_t k;
        live_rtc_kept(&k);
        if (went && talk_link_over()) { use_log("callsim drop: %d ms: the hold ran out, the talk would end", s_sim_drop_ms); break; }
        if (k.sent && !k.waiting && !talk_link_holding()) { use_log("callsim drop: %d ms: every word out, %d in the wrong order", s_sim_drop_ms, wrong); break; }
        xTaskDelayUntil(&at, pdMS_TO_TICKS(20));
    }
    talk_link_end();
    if (s_sim_dead) live_rtc_close();
    live_rtc_practice_end();
}
static EXT_RAM_BSS_ATTR void *s_fill[LIVE_SIM_FILL_N];
static int sim_fill(int leave_kb)
{
    static const uint16_t KB[] = { 64, 16, 4 };
    int n = 0;
    for (int k = 0; k < 3; k++)
        while (n < LIVE_SIM_FILL_N && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > (size_t)(leave_kb + KB[k]) * 1024) {
            void *p = heap_caps_malloc(KB[k] * 1024u, MALLOC_CAP_SPIRAM);
            if (!p) break;
            s_fill[n++] = p;
        }
    return n;
}
static void sim_unfill(void) { for (int i = 0; i < LIVE_SIM_FILL_N; i++) { heap_caps_free(s_fill[i]); s_fill[i] = NULL; } }
static void sim_task(void *arg)
{
    (void)arg;
    static unsigned round;
    round++;
    size_t f0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), l0 = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    size_t if0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), il0 = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    size_t sim_blk = il0;
    size_t ilow = if0;   // sampled every 100 ms in the hold; the true low (allocator's own minimum) is itrue
    unsigned short_kb = 0, took_kb = 0;
    int filled = 0;
    // 28 Dec: the 100 ms samples said low 26 while the allocator's minimum went to 19 (other tasks' short-lived
    // takes between samples). The allocator's own minimum, reset here and read at the end, catches every dip.
    // (As live.c's call stages: the low since boot is checked first, so a trip before the reset is not lost.)
    iram_trip_poll();
    heap_caps_monitor_local_minimum_free_size_start();
    call_mem_begin();
    mem_map("callsim start");
    atomic_store(&s_sim_live, true);   // the pictures' and the face's buffers keep out of fast memory, as in a real call
    if (!early_keep) early_keep = psram_top_alloc(LIVE_EARLY_CAP * sizeof(int16_t));
    bool room = call_room(live_gate_block(early_keep, ring_keep, sdp_keep, RING * sizeof(int16_t), LIVE_SDP_MAX + 1));
    size_t low = SIZE_MAX;
    unsigned got = 0;
    if (room) {   // largest first, as live_task (no mic here: the first-words buffer is taken again if it found no room)
        if (!early_keep) early_keep = psram_top_alloc(LIVE_EARLY_CAP * sizeof(int16_t));
        if (!ring_keep) ring_keep = psram_top_alloc(RING * sizeof(int16_t));
        if (!sdp_keep) sdp_keep = psram_top_alloc(LIVE_SDP_MAX + 1);
        enum { N = 3 + LIVE_SIM_SMALL_N };
        void *p[N] = { 0 };
        const bool own = s_sim_dead;     // (a link of its own takes these for real)
        if (!own) p[0] = heap_caps_malloc(17 * 1024, MALLOC_CAP_SPIRAM);
        if (!own) p[1] = heap_caps_malloc(17 * 1024, MALLOC_CAP_SPIRAM);
        if (!own) p[2] = heap_caps_malloc(32 * 1024, MALLOC_CAP_SPIRAM);
        for (int i = 3; i < N && !own; i++) { p[i] = heap_caps_malloc(8 * 1024, MALLOC_CAP_SPIRAM); vTaskDelay(pdMS_TO_TICKS(10)); }
        void *q[LIVE_SIM_INT_N] = { 0 };   // internal, a real call's pieces in its order; never the last few KB
        for (int i = 0; i < LIVE_SIM_INT_N && !own; i++) {
            size_t b = live_sim_int_kb[i] * 1024u;
            if (live_sim_int_take(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), b, LIVE_SIM_INT_FLOOR_KB * 1024u))
                q[i] = heap_caps_malloc(b, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (q[i]) took_kb += live_sim_int_kb[i];
            else short_kb += live_sim_int_kb[i];
        }
        for (int i = 0; i < N; i++) got += p[i] != NULL;
        face_back(false);   // "up": the face moves again
        filled = s_sim_leave_kb ? sim_fill(s_sim_leave_kb) : 0;
        if (s_sim_drop_ms) sim_drop();
        else sim_tools();
        for (int t = 0; t < s_sim_ms && !atomic_load(&s_stop); t += 100) {
            size_t f = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), fi = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
            if (f < low) low = f;
            if (fi < ilow) ilow = fi;
            size_t fb = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
            if (fb < sim_blk) sim_blk = fb;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        sim_unfill();
        for (int i = 0; i < N; i += 2) { heap_caps_free(p[i]); p[i] = NULL; }
        for (int i = 0; i < LIVE_SIM_INT_N; i += 2) { heap_caps_free(q[i]); q[i] = NULL; }
        vTaskDelay(pdMS_TO_TICKS(200));
        for (int i = 1; i < N; i += 2) heap_caps_free(p[i]);
        for (int i = 1; i < LIVE_SIM_INT_N; i += 2) heap_caps_free(q[i]);
    }
    iram_trip_poll();   // the sim's own low, before the monitor goes back to since-boot
    size_t itrue = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    heap_caps_monitor_local_minimum_free_size_stop();
    call_mem_end("callsim");
    if (filled) use_log("callsim: slow memory taken down to %u KB, in %d pieces", (unsigned)(low / 1024), filled);
    face_back(true);
    use_log("callsim %u: %s, %u pieces; PSRAM before %u/%u low %u after %u/%u KB", round, room ? "went" : "short: no call",
            got, (unsigned)(f0 / 1024), (unsigned)(l0 / 1024), low == SIZE_MAX ? 0 : (unsigned)(low / 1024),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    use_log("callsim %u internal KB: before %u/%u low %u (sampled %u) after %u/%u, took %u of %u", round,
            (unsigned)(if0 / 1024), (unsigned)(il0 / 1024), (unsigned)(itrue / 1024), (unsigned)(ilow / 1024),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024), took_kb, took_kb + short_kb);
    gallery_talk_end(room ? "practice" : "no-memory", 0, itrue / 1024, sim_blk / 1024, low == SIZE_MAX ? 0 : low / 1024);
    if (short_kb) use_log("callsim: short by %u KB (internal kept over %d KB free)", short_kb, LIVE_SIM_INT_FLOOR_KB);
    atomic_store(&s_sim_live, false);
    mem_map("callsim end");
    keep_ended();
    atomic_store(&s_busy, false);
    vTaskDeleteWithCaps(NULL);
}
static atomic_int s_sim_drop_next;
static atomic_bool s_sim_dead_next;
bool live_sim_dead(int s)
{
    atomic_store(&s_sim_dead_next, true);
    const bool ok = live_sim_drop(s);
    if (!ok) atomic_store(&s_sim_dead_next, false);
    return ok;
}
bool live_sim_drop(int s)
{
    atomic_store(&s_sim_drop_next, s * 1000);
    const bool ok = live_sim_start_full(LIVE_SIM_HOLD_MS, 0);
    if (!ok) atomic_store(&s_sim_drop_next, 0);
    return ok;
}
bool live_sim_start(void) { return live_sim_start_for(LIVE_SIM_HOLD_MS); }
bool live_sim_start_for(int ms) { return live_sim_start_full(ms, 0); }
bool live_sim_start_full(int ms, int leave_kb)
{
    if (audio_incognito() || talk_busy() || atomic_exchange(&s_busy, true)) return false;
    atomic_store(&s_keep_end, 0);
    s_sim_ms = ms;
    atomic_store(&s_stop, false);
    mem_rescue_give();
    watch_warm_free();
    gallery_call_room();
    s_sim_leave_kb = leave_kb;
    s_sim_drop_ms = atomic_exchange(&s_sim_drop_next, 0);
    s_sim_dead = atomic_exchange(&s_sim_dead_next, false);
    if (xTaskCreateWithCaps(sim_task, "callsim", 8192, NULL, 5, NULL, MALLOC_CAP_SPIRAM) == pdPASS) return true;
    atomic_store(&s_busy, false);
    return false;
}
bool live_answering(void)
{
    int at = atomic_load(&s_voice_in_at);
    return atomic_load(&s_busy) && (atomic_load(&s_state) == LIVE_LOOKING || (at && (int)(now_ms() - s_t0) - at <= SPEAKING_MS));
}
bool live_again_play(const int16_t *pcm, int n)
{
    if (!atomic_load(&s_busy) || atomic_load(&s_stop) || atomic_load(&s_spk_mute) || !atomic_load(&s_spk_run) || n <= 0 ||
        atomic_load(&s_again_n) || live_answering()) return false;
    s_again_pcm = (int16_t *)pcm;
    atomic_store(&s_again_pos, 0);
    atomic_store(&s_again_n, n);        // (last: the speaker reads the rest once it sees this)
    return true;
}
int live_again_said(int n)
{
    int pos = atomic_load(&s_again_pos), ms = (pos < n ? pos : n) / 16;
    if (!atomic_load(&s_busy) || pos < n || live_answering()) return ms;   // cut short: GPT hears nothing of it
    if (!atomic_load(&s_note_due)) {    // GPT knows what Puffs just said, so the next turn follows on
        int k = snprintf(s_note_out, sizeof(s_note_out), "{\"type\":\"session.thinking.append\",\"event_id\":\"said_again\","
                         "\"delegation_id\":null,\"content\":\"Their last words did not come through to you, so you just asked "
                         "them to say it again. Don't apologise again; answer what they say next.\"}");
        if (k > 0 && k < (int)sizeof(s_note_out)) atomic_store(&s_note_due, true);
    }
    return ms;
}
bool live_again_playing(void) { return atomic_load(&s_again_n) > 0; }
void live_again_stop(void) { atomic_store(&s_again_n, 0); }
void live_draw_landed(const char *subject, bool ok, bool from_words)   // draw.c, as its picture lands (or it fails for good): in a call, GPT knows
{
    if (!atomic_load(&s_busy) || atomic_load(&s_note_due)) return;
    if (draw_landed_note(s_note_out, sizeof(s_note_out), subject, ok, from_words)) atomic_store(&s_note_due, true);
}
bool live_on_puffs(void) { return on_puffs(); }
const char *live_about_alert(void) { return s_about[0] && !house_notes_about() ? s_about : ""; }
bool live_solo(void) { return atomic_load(&s_solo); }

int64_t live_rx_age_ms(void)
{
    int64_t last = atomic_load(&s_beat_ms), rtc = live_rtc_rx_ms();
    if (rtc > last) last = rtc;
    if (s_t0 > last) last = s_t0;
    return now_ms() - last;
}
void live_link_lost(const char *line)
{
    why(line);
    live_stop_by("the Wi-Fi link");
}
void live_why(char *out, size_t n)
{
    portENTER_CRITICAL(&s_mux);
    strlcpy(out, s_why, n);
    portEXIT_CRITICAL(&s_mux);
}

bool live_puffs_level(float *db)
{
    *db = s_spk_db;
    return atomic_load(&s_busy) && s_ring.playing;
}

char *live_card(void) { return atomic_exchange(&s_card, NULL); }
char *live_saved(void) { return atomic_exchange(&s_saved, NULL); }
void live_place_after(const char *json, bool named_only)
{
    char name[sizeof(s_after.name)];
    size_t n = strlen(json) + 1;
    char *c = place_json_str(json, "name", name, sizeof(name)) || place_json_str(json, "addr", name, sizeof(name)) ? heap_caps_malloc(n, MALLOC_CAP_SPIRAM) : NULL;
    if (!c) return;
    memcpy(c, json, n);
    portENTER_CRITICAL(&s_mux);
    const bool on = pa_hold(&s_after, name, named_only, now_ms());
    if (on) c = atomic_exchange(&s_after_card, c);               // (one asked for before it was said: the newer one)
    portEXIT_CRITICAL(&s_mux);
    heap_caps_free(c);                                           // (shown already, or the one that waits is the same place: that stays)
}
static void place_after_tick(bool looking)                       // the call's loop
{
    static EXT_RAM_BSS_ATTR pa_t now;                            // looked through with interrupts on
    if (!atomic_load(&s_after_card)) return;
    portENTER_CRITICAL(&s_mux);
    now = s_after;
    portEXIT_CRITICAL(&s_mux);
    const int64_t since = now.since, ms = now_ms();
    const size_t had = strlen(now.said);
    const bool theirs = now.theirs;
    const pa_act_t a = pa_tick(&now, looking, ms);
    portENTER_CRITICAL(&s_mux);
    const bool still = s_after.since == since && s_after.theirs == theirs && strlen(s_after.said) == had && !strcmp(s_after.name, now.name);
    if (still) s_after = now;
    portEXIT_CRITICAL(&s_mux);
    if (!still || a == PA_WAIT) return;                          // (a word came meanwhile: looked at again in 100 ms)
    if (a == PA_SAY_LINE) {
        char *l = heap_caps_malloc(sizeof(PA_LINE), MALLOC_CAP_SPIRAM);
        if (l) { memcpy(l, PA_LINE, sizeof(PA_LINE)); free(atomic_exchange(&s_draft, l)); }
        return;
    }
    char *c = atomic_exchange(&s_after_card, NULL);
    if (c) { mapbox_talk_place(c); live_show_card(c); }          // (before the card is made: it keeps the drive's place)
    heap_caps_free(c);
    use_log("live place: its card after the words, %s", now.lined ? "under its line" : "they spoke first");
}
static void place_after_begin(void)                              // a call begins or ends: one still waiting is shown to nobody
{
    portENTER_CRITICAL(&s_mux);
    pa_begin(&s_after);
    portEXIT_CRITICAL(&s_mux);
    heap_caps_free(atomic_exchange(&s_after_card, NULL));
}
void live_show_card(const char *json)
{
    if (atomic_load(&s_draw_ask)) return;   // asking for a picture of the weather: the drawing alone, no card
    size_t n = strlen(json) + 1;
    char *c = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (c) { memcpy(c, json, n); free(atomic_exchange(&s_card, c)); }
}
void live_show_draft(const char *text)
{
    size_t n = strlen(text) + 1;
    char *c = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (c) { memcpy(c, text, n); free(atomic_exchange(&s_draft, c)); }
}
void live_show_line(const char *text)
{
    size_t n = strlen(text) + 1;
    char *c = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (c) { memcpy(c, text, n); free(atomic_exchange(&s_saved, c)); }
}
char *live_draft(void) { return atomic_exchange(&s_draft, NULL); }
char *live_text(void) { return atomic_exchange(&s_text, NULL); }
static void live_show_text_n(const char *md, size_t n)
{
    if (n > 3000) n = 3000;
    char *c = heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM);
    if (c) { memcpy(c, md, n); c[n] = 0; free(atomic_exchange(&s_text, c)); }
}
void live_show_text(const char *md) { live_show_text_n(md, strlen(md)); }
bool live_added(void) { return atomic_exchange(&s_added, false); }

bool live_proposed(char *id, size_t n, char *plan, size_t pn)
{
    if (!atomic_exchange(&s_prop_new, false)) return false;
    portENTER_CRITICAL(&s_mux);
    strlcpy(id, s_prop, n);
    strlcpy(plan, s_plan, pn);
    portEXIT_CRITICAL(&s_mux);
    return true;
}

bool live_speaking(void)
{
    return atomic_load(&s_busy) && atomic_load(&s_loud_at) && (int)(now_ms() - s_t0) - atomic_load(&s_loud_at) <= SPEAKING_MS;
}

bool live_hush(void)
{
    if (!live_speaking()) return false;
    atomic_store(&s_loud_at, 0);         // a second press hangs up
    atomic_store(&s_hush_want, true);
    atomic_store(&s_flush, true);
    return true;
}

void live_note_cut_in(void) { atomic_fetch_add(&s_cut_ins, 1); }

void live_word_counts(unsigned *you, unsigned *puffs, unsigned *dropped)
{
    portENTER_CRITICAL(&s_mux);
    *you = s_you_turns; *puffs = s_puffs_turns; *dropped = s_piece_drop;
    portEXIT_CRITICAL(&s_mux);
}

bool live_next(char *out, size_t n, bool *you)
{
    portENTER_CRITICAL(&s_mux);
    bool any = s_piece_n > 0;
    if (any) {
        strlcpy(out, s_piece[s_piece_at].t, n);
        *you = s_piece[s_piece_at].you;
        s_piece_at = (s_piece_at + 1) % PIECES;
        s_piece_n--;
    }
    portEXIT_CRITICAL(&s_mux);
    return any;
}

bool live_words(char *out, size_t n, bool *you)
{
    portENTER_CRITICAL(&s_mux);
    bool fresh = s_words_new;
    s_words_new = false;
    strlcpy(out, s_words, n);
    if (you) *you = s_words_you;
    portEXIT_CRITICAL(&s_mux);
    return fresh;
}
#endif
