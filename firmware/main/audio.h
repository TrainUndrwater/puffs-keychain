// Microphone capture, voice detection, and WAV recording to microSD.
//
// Two tasks:
//   capture: reads the ES7210 mics in 20 ms frames, mixes to mono, measures
//            level, runs a simple voice detector, keeps a short pre-roll,
//            and decides when recordings start and stop.
//   writer:  drains audio to the SD card so a slow card never stalls the mics.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "ptt_rec.h"
#include "vnotes_logic.h"

esp_err_t audio_init(void);    // codecs; fails if the ES7210 doesn't answer
esp_err_t audio_start(void);   // starts the capture + writer tasks

// Voice notes. Each only asks: the capture task does it within a frame.
void audio_note_start(bool chat);    // chat: asked for in Messages (the log line's "from")
void audio_note_stop(vn_end_t why);
void audio_note_toggle(void);
void audio_note_pause(bool on);      // the file stays open and nothing is kept
bool audio_note_paused(void);
int audio_note_level(void);          // the loudest 0..100 since the last call: one bar of the live wave
void audio_note_on_done(void (*cb)(const vn_rec_t *));   // on the writer's task, once the file is closed (or lost)
void audio_set_ambient(bool on);     // always-on capture on/off
bool audio_ambient_enabled(void);
void audio_set_ambient_saved(bool on);   // and remember it (NVS)
bool audio_ambient_saved(void);          // the remembered choice (off by default)
bool audio_incognito(void);          // Incognito: no chimes, no voice, speaker muted (saved)
void audio_set_incognito(bool on);
// The start / end chime (kalimba up or down; bubble with CONFIG_PUFFS_CHIME_BUBBLE). Plays in the background.
void audio_chime(bool rising);
int audio_chime_cushion(int max_ms);   // after audio_chime: wait (max_ms at most) till its start is in the speaker's queue
void audio_chime_warm(void);   // make the chime sounds at boot
int audio_chime_style(void);              // Settings > Chime: 0 kalimba, 1 bubble (louder), 2 beep, 3 bubble, 4 marimba, 5 glass bell, 6 breath
const char *audio_chime_name(int style);
int64_t audio_chime_played_at(void);    // ms (esp_timer) when a chime last started playing
void audio_set_chime_style(int style);    // saved; plays the new start chime
void audio_chime_loud(bool rising);   // the same, louder (the hands-free "your turn")
bool audio_click(void);   // a tiny tick with the Click buzz; false (nothing played) in Silent or over another sound
int audio_click_lead_ms(void);
void audio_click_warm(void);
bool audio_click_at(bool tap);   // tap: half as loud (every control tap)
bool audio_click_ready(void);
int audio_click_volume(void);          // 0-100 %, of the volume setting (Haptics app)
float audio_click_gain(int pct);       // Click volume as a sample gain: -24 dB at 1% to -6 dB at 100% (click_curve.h)
void audio_set_click_volume(int pct);    // the speaker is awake: a tick plays at once   // the Haptics app is open: keep the speaker awake 30 s, so a tick isn't lost   // the tick sounds this long after audio_click (the amplifier waking)
void audio_error_cue(void);           // two soft falling notes: an ask failed (silent in Incognito)
int audio_chime_settle_ms(void);       // from a start chime to opening the mic
bool audio_chime_done(int tail_ms);    // no chime asked for or playing, and tail_ms since the last one ended
void audio_ref_realign(void);         // the voice writes again after waiting for a chime (live.c)
// Speaker volume 0-100 % (Settings > Sound), saved in NVS.
int audio_volume(void);
void audio_set_volume(int pct, bool save);
void audio_volume_apply(void);   // the voice is playing: the speaker takes the new level now (Messages' buttons)
// Volume boost past max (software gain with a soft limiter), off by default.
bool audio_boost(void);
void audio_set_boost(bool on);

bool audio_note_active(void);
unsigned audio_filebuf_internal(void);   // bytes of internal RAM a recording's write buffer holds now (0 between them)
bool audio_ambient_active(void);     // an always-on segment is being written
uint32_t audio_session_ms(void);     // length of the current recording

// How long since the voice detector last heard someone (for ending wake-word asks).
uint32_t audio_quiet_ms(void);
bool audio_ask_voice_heard(void);   // this question: the mics heard you (near-field), not only the Mac
float audio_level_dbfs(void);        // latest mono level, about -90..0
float audio_level_ch_dbfs(int ch);   // 0 = mic 1, 1 = mic 2 (self-test)
uint32_t audio_dropped_bytes(void);  // audio lost because the card was slow

void audio_beep(int freq_hz, int ms);
// Before deep sleep: ends any recording cleanly, then turns the codecs off.
void audio_power_down(void);   // short chirp on the speaker, if fitted

// The mics are open only while something listens (owner's battery work, 17 Dec): an
// ask, a note, a follow-up window, the voice playing (talk-over), or a hold below. Otherwise the
// ES7210 is off and nothing reads it. The speaker's amplifier is off after 5 s of quiet.
#define AUDIO_MIC_MAIN     1   // main: a follow-up window is open or coming, or a turn is on
#define AUDIO_MIC_SELFTEST 2
void audio_mic_hold(int who, bool on);
bool audio_mic_on(void);      // the mics are open
bool audio_amp_on(void);      // the speaker's amplifier is powered
int audio_amp_on_ms_ago(void); // ms since the amplifier was last powered; -1 while it is off
void audio_poke(void);   // the mics' task: look now
void audio_rest(void);   // the green dot naps: the speaker's codec off until the next sound or the mics
int audio_mic_open_ms(void);  // how long the last reopening took

// Push-to-talk capture into memory (not the SD card), for asking Claude.
void audio_ptt_begin(void);
bool audio_ptt_ok(void);         // the last audio_ptt_begin has room to record
ptt_rec_t *audio_ptt_take(size_t *samples);   // the recording ends and is yours (audio_ptt_drop it); NULL: nothing in it
void audio_ptt_drop(ptt_rec_t *r);   // NULL is fine
void audio_ptt_release(void);    // after the question is sent or dropped: the buffer goes back
void audio_mono_to_stereo(const int16_t *m, int16_t *st, size_t n);   // n frames, left = right (audio_logic.c)
void audio_ptt_begin_preroll(void);   // same, starting with the last moment before (hands-free asks)
int audio_voice_run_ms(void);          // how long voice has been going (0 when quiet)
// Stops capture: how many mono 16-bit samples it has.
void audio_ptt_end(size_t *samples);
// While capturing: the samples so far (for streaming them to the Mac).
const ptt_rec_t *audio_ptt_peek(size_t *samples);

// A live call (CONFIG_PUFFS_LIVE_VOICE): mic gets every 20 ms of the mics with the speaker's own sound
// taken out, on the capture task (return at once); play with audio_play all the time, silence too.
// NULL ends it. Silent mode: nothing plays, so check audio_incognito() before a call.
void audio_live(void (*mic)(const int16_t *mono, size_t n));

// Speaker output for spoken replies (mono 16-bit at CONFIG_PUFFS_SAMPLE_RATE).
void audio_speaker_on(bool on);
bool audio_speaker_quiet(int tail_ms);   // the voice is done with the speaker, tail_ms ago or more
void audio_speaker_sample(bool on);   // a Settings voice sample: held, without the echo canceller
void audio_play(const int16_t *samples, size_t n);
uint32_t audio_ran_empty(int *ms_each);   // buffers the speaker played with nothing new in them since the last ask (a talk's stutter, live.c)
void audio_play_raw(const int16_t *samples, size_t n);   // test hooks only: no voice gain
