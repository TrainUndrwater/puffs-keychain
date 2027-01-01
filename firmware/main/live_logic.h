// Live voice, the parts that need no hardware (tested on the Mac, tests/host/test_live_logic.py):
// reading the Mac's side of a call, when to hang up, and the sound waiting to be played.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- the Mac's frames: [type][length, 3 bytes little-endian][payload] (companion/puffs_live_link.py)
#define LIVE_SDP_MAX  16384
#define LIVE_TEXT_MAX 512     // a longer piece of text is cut; an SDP too long is dropped
typedef struct {
    uint8_t head[4];
    int head_n;
    uint32_t len, got;
    char *buf;                // LIVE_SDP_MAX + 1 bytes, the caller's (PSRAM)
} live_frames_t;
typedef void (*live_frame_cb)(void *arg, char type, const char *payload, size_t n);   // payload ends in 0
void live_frames_feed(live_frames_t *f, const uint8_t *data, size_t n, live_frame_cb cb, void *arg);

// ---- hanging up: a paid call never runs on alone
#define LIVE_WIFI_DROPPED  "Wi-Fi dropped — try again"   // the link died in (or just before) a call
#define LIVE_WIFI_UNHEARD  "Wi-Fi was too weak to hear you. Try again"   // you spoke, no words came back
#define LIVE_BEAT_LOST_MS  5000             // the Mac sends something every second
#define LIVE_CONNECT_MS    20000            // from the press to talking
#define LIVE_MOST_MS       (10 * 60000 + 15000)   // the Mac ends it at ten minutes; this is if it doesn't
typedef enum { LIVE_GO, LIVE_NO_MAC, LIVE_NO_ANSWER, LIVE_TOO_LONG, LIVE_QUIET } live_end_t;   // QUIET: a call by itself only (live_kit_logic.h)
live_end_t live_check(int64_t now, int64_t began, int64_t last_beat, bool talking);

// ---- as loud as the Mac's voices (21 Dec: GPT's were quieter). The Mac levels its own to this
// (companion/speaker_eq.py: speech at -19 dBFS, peaks rounded off under 0.35); GPT's sound never passes the Mac
#define LIVE_LEVEL_TARGET  0.1334f          // -17.5 dBFS: -19.5 to -20 once its loud syllables are turned down (measured on two real voices)
#define LIVE_LEVEL_LEAST   0.5f             // -6 dB
#define LIVE_LEVEL_MOST    5.6f             // +15 dB
typedef struct {
    float gain, now;          // towards the target, kept while the voice is the same; and with loud syllables turned down
    char voice[12];
    float top;                // the loudest frame
    double pow;               // speech frames, as they came
    uint32_t frames, samples, rounded;
} live_level_t;
void live_level_begin(live_level_t *l, const char *voice);   // a new call: measured afresh, from the gain this voice had last
void live_level(live_level_t *l, int16_t *x, size_t n);   // one 20 ms frame, in place
float live_level_db(const live_level_t *l); // how loud its speech came, dBFS

// ---- sound from OpenAI, waiting for the speaker: one writer, one reader
#define LIVE_GAPS_KEPT 5
#define LIVE_GAP_MOST  24000   // 1.5 s at 16 kHz
typedef struct {
    int16_t *buf;
    uint32_t cap;             // a power of two
    volatile uint32_t w, r;
    uint32_t lead;            // samples to hold before starting (evens out Wi-Fi)
    bool playing;
    uint32_t dry, lost;       // times it ran out (each answer's end counts too); samples dropped, no room
    // the gaps: it ran out and went on within LIVE_GAP_MOST (longer is an answer's end). The worst few, longest first
    uint32_t out, dry_at;     // samples given out so far, and when it ran out (0: it hasn't)
    bool mark, marked;        // set by the reader: a drawing is being saved now; and whether one was in this gap
    int gaps;
    struct { uint32_t at, n; bool mark; } worst[LIVE_GAPS_KEPT];
} live_ring_t;
size_t live_ring_put(live_ring_t *q, const int16_t *x, size_t n);   // what didn't fit is dropped; returns what did
void live_ring_get(live_ring_t *q, int16_t *out, size_t n);         // always fills out: silence when there's nothing
int live_gaps_line(const live_ring_t *q, char *out, size_t n);      // "12.3 s 240 ms saving a drawing, ..."; returns how many gaps

// ---- what you say while the call connects (owner's 21 Dec calls: the first words were lost). Everything from
// the press is kept, and once the call is up it goes out at the normal pace: as much leaves as arrives. The
// delay is made up in your pauses, whose quiet isn't sent, so soon it is live. One task only
#define LIVE_EARLY_CAP   65536      // 4 s of speech (pauses take no room)
#define LIVE_EARLY_QUIET 3200       // 200 ms of a pause is kept: words don't run together
#define LIVE_EARLY_PRE   3200       // 200 ms ahead of the first word is kept: its soft start
#define LIVE_EARLY_SURE  1280       // 80 ms of voice is a word, less is a click or the start chime's tail
#define LIVE_EARLY_BREAK 1600       // 100 ms without any ends what wasn't one yet
#define LIVE_EARLY_HUSH  4800       // 300 ms of quiet goes ahead of the kept words: OpenAI hears them begin (31 Dec: a first sentence lost)
#define LIVE_EARLY_MOST  (16000 * 30)   // still behind 30 s after the call came up: the rest is dropped (10 s lost 1.3 s of words, 21 Dec)
typedef struct {
    int16_t *buf;                   // LIVE_EARLY_CAP samples (PSRAM)
    uint32_t cap, r, n;             // where the oldest is, how many wait
    uint32_t quiet;                 // the pause so far
    uint32_t behind;                // samples since the call came up with some still waiting
    uint32_t most, lost;            // the most that waited; dropped, no room
    float floor_db;                 // the room's own level, followed
    bool heard;                     // floor_db is set
    // until your first word: the start chime and the room aren't kept, only the last LIVE_EARLY_PRE
    bool chime;                     // set by the caller: the start chime plays now, so voice alone isn't yours yet
    bool spoke;                     // your first word came
    uint32_t run, run_voice, run_quiet;   // what may be it: its length, the voice in it, the quiet at its end
    uint32_t before, hush, at_up;   // left out before it; quiet sent ahead; how much waited as the call came up (samples)
} live_early_t;
int live_early_ms(const live_early_t *e);   // your words kept and not yet sent
size_t live_early(live_early_t *e, const int16_t *x, size_t n, bool up, int16_t *out);   // out: up to n samples to send now
// A longer one while connecting (27 Dec: a 4.2 s connect lost 84 ms of the first words): LIVE_EARLY_BIG_CAP
// (8 s), taken at the press only when PSRAM has it to spare, let go once it has all gone out; else the kept 4 s one
#define LIVE_EARLY_BIG_CAP    (16000 * 8)
#define LIVE_EARLY_BIG_SPARE  (512 * 1024)   // PSRAM still free with it taken (a call needs ~300 KB of its own)
bool live_early_big_ok(size_t psram_free, size_t psram_largest);
bool live_early_drained(const live_early_t *e, bool up);   // the call is up and nothing waits: the buffer can go

// ---- the sound's own link to OpenAI (WebRTC). 28 Dec: OpenAI answered 0.7 s after the press and the link never came
// up, 20 s of nothing. A good one is up ~1 s after the answer (21 calls: median 1.0, slowest 2.0). Not up in
// LIVE_LINK_WAIT_MS, or failed sooner: that link alone is closed and made once more (a new offer, so a new session; the
// first is ended), what you said kept. The second gets the same wait, and nothing outlasts LIVE_LINK_MOST_MS
#define LIVE_LINK_WAIT_MS     5000
#define LIVE_LINK_AGAIN_BY_MS 9000     // after the press: later than this there's no time left for a second try
#define LIVE_LINK_MOST_MS     14000    // after the press: a second try still not up ends here
typedef enum { LIVE_LINK_GO, LIVE_LINK_AGAIN, LIVE_LINK_FAIL } live_link_t;
// tries: links closed before this one (0 or 1). since_answer: ms, -1 before OpenAI's answer. since_press: ms
live_link_t live_link_step(int tries, bool up, bool down, bool stopping, int64_t since_answer, int64_t since_press);
const char *live_link_stuck(int state);   // the furthest esp_peer state it got to, in words for the log

// ---- a press while Puffs speaks: that answer is silent from now on, the call goes on. OpenAI still sends the
// rest until it hears you, so its sound is dropped until a gap: a short one once you have spoken (it stopped
// for you), a long one if you haven't (the answer simply ended)
#define LIVE_HUSH_YOU_MS  200
#define LIVE_HUSH_MS      1500
#define LIVE_HUSH_VOICE   4000      // samples of your voice that count as speaking (250 ms)
typedef struct { bool on; uint32_t voice; int64_t loud_at; } live_hush_t;
void live_hush_start(live_hush_t *h, int64_t now);
bool live_hush_drop(live_hush_t *h, bool loud, int64_t now);   // a piece of Puffs' sound: true, don't play it

// ---- whose bubble the next words go in. Words of yours that arrive just after Puffs starts belong to
// the question being answered (OpenAI's transcript runs a little behind), later ones are a new turn
#define LIVE_LATE_MS 700
// Your words are faint while you speak and float up as a message once you pause (owner's mock-up, 21 Dec).
// More words soon after still belong to it; later ones, with no answer in between, are the next message
#define LIVE_PAUSE_MS 900
#define LIVE_JOIN_MS  2500
// Puffs began on a pause in your sentence:
// your words within LIVE_SHORT_MS of its start, while it has said under LIVE_SHORT_WORDS, still join your row,
// and its reply goes on in its own row, not split in three
#define LIVE_SHORT_WORDS 3
#define LIVE_SHORT_MS    3000
typedef struct { int who; int64_t puffs_at, you_at; bool sent; int puffs_words; bool mid; } live_turns_t;   // who: 0 nobody yet, 1 you, 2 Puffs
void live_turn_said(live_turns_t *s, const char *bit);          // Puffs' words, counted (after live_turn)
typedef enum { LIVE_TURN_MORE, LIVE_TURN_NEW, LIVE_TURN_NEXT } live_turn_t;    // NEW: the turn before is finished first; NEXT: your next message
bool live_pause(live_turns_t *s, int64_t now);                 // you paused: true, once per message
live_turn_t live_turn(live_turns_t *s, bool you, int64_t now);

// Your turn as a voice message
// In a live call, once your voice ends (LIVE_WAVE_VOICED_MS of it, then
// LIVE_WAVE_QUIET_MS quiet) with no words of this turn yet, the 24 newest pills fold out of the strip into your bubble;
// its words replace them. LIVE_WAVE_MISSED_MS with none: "Didn't catch that" (a late transcript still replaces it).
// One bubble per turn, however many pauses; never for Puffs' own voice or noise under LIVE_WAVE_VOICED_MS.
#define LIVE_WAVE_VOICED_MS 500
#define LIVE_WAVE_QUIET_MS  400
#define LIVE_WAVE_MISSED_MS 8000
#define LIVE_UTT_GAP_MS     1500   // quiet this long: the next voice is a new utterance
typedef struct { int st; long long at; unsigned utt; } live_wave_t;   // st: 0 none, 1 waiting, 2 missed
typedef enum { LW_NONE, LW_SHOW, LW_MISSED } live_wave_act_t;
// turn_words: a piece of your words came this turn. voiced_ms/quiet_ms/utt: the mic's utterance (live_mic_voice)
live_wave_act_t live_wave_step(live_wave_t *w, long long now, bool turn_words, int voiced_ms, int quiet_ms, unsigned utt);
// The voice message got no words in LIVE_WAVE_MISSED_MS. GPT-Live won't
// speak unprompted, so the voice said its "say that again?" lines once on the Mac
// (puffs_live.again_make) and one is played: at random, never the last two (LIVE_AGAIN_SKIP).
// Each one the Mac hands over stays on the card (voice_clip.h), and is played from there.
// At most once since your last transcribed words. A lookup or Puffs' answer ends the wait for good, and lets go a line on
// its way; so does a late transcript. GPT is told it was said (a thinking note), if it was heard to its end.
#define LIVE_AGAIN_SKIP 2
#define LIVE_AGAIN_MAX_MS 4000          // the longest line kept (128 KB of PSRAM while it plays)
#define LIVE_AGAIN_TEXT "Sorry, that didn't come through. Say it again?"   // only if the voice has none: shown, not said
#define LIVE_LOST_LINE "Lost the connection. Try again?"

// ---- Stop means "I'm done"
// A Stop sends instead of hanging up while your words are unanswered: a turn of yours past Puffs' answers, or an
// utterance past them that is fresh; Puffs not speaking, not already sending. A second Stop hangs up.
// Fresh: heard after Puffs' last words and at most LIVE_SEND_FRESH_MS ago, or not all sent yet. Six noises on a walk counted
// as words nobody had answered, and the line stayed open 11 s for an answer that wasn't coming (30 Dec). A noise just before
// Stop still did, three talks in a row that evening: it takes LIVE_SEND_VOICED_MS of voice too
#define LIVE_SEND_FRESH_MS 5000
#define LIVE_SEND_VOICED_MS 400
bool live_stop_fresh(int voiced_ms, long long quiet_ms, long long since_puffs_ms, int kept_ms);   // since_puffs_ms: -1, no words of Puffs' yet
#define LIVE_SEND_MAX_MS   10000   // the most the line waits for the answer to START after Stop
#define LIVE_SEND_TALK_MS  30000   // once it has started: it finishes, but no call outlasts this after Stop
#define LIVE_SEND_QUIET_MS 800     // Puffs' answer over, and quiet this long: the call ends
bool live_stop_sends(bool speaking, bool sending, bool fresh, unsigned utt, unsigned you_turns, unsigned puffs_turns);
// Stop while Puffs is looking something up ("one sec", then a slower helper: a Tell Puffs note, a search) waits for
// that answer too: the wait starts again from when the lookup ends, and no call outlasts LIVE_SEND_LOOK_MS after Stop.
#define LIVE_SEND_LOOK_MS  60000
bool live_stop_waits(bool sending, bool looking);
// Once a Stop has sent (the bar gone, mic and speaker quiet, the line kept out of sight for the answer), any further
// Stop changes nothing: no second hang-up that loses the note, nothing back on (27 Dec)
bool live_stop_once(bool sending, bool finishing);
bool live_send_over(long long since_first_stop_ms);
bool live_send_done(long long since_ms, unsigned puffs_at_stop, unsigned puffs_now, bool speaking, long long quiet_ms, bool started);
