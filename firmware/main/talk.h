// Milestone 5: quick asks to Claude, out loud.
//
// While BOOT is held, the question streams to the Mac bridge
// (companion/puffs_bridge.py) as it is spoken, so nothing is left to upload
// on release. While you talk, rough captions come back from GET /partial
// (whisper on the Mac). The bridge transcribes it, the echo shows what it
// heard, and the spoken answer streams back a sentence at a time; it plays
// on the keychain's own speaker while the text types out in the chat.
//
// Reply stream: frames of [type:1][length:3, little-endian][payload]:
//   'T' what the Mac heard (the echo)    'A' 16 kHz mono 16-bit audio
//   'R' result JSON {state, show, done}, sent before the speech
//   'Z' the whole answer as text, at the end (for the chat screen)
//   'S' text to show at the end (e.g. the weather)
//   'W' one sentence: "<ms>\t<text>", typed out while its audio plays
//   'P' pose: "working" while Claude uses a tool
//   'C' reserved: a yes/no question before an action that leaves your
//       machines or can't be undone (nothing sends it yet)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ptt_rec.h"

// Call right after audio_ptt_begin(). Streams until talk_finish().
bool talk_start(void);
// Call after audio_ptt_end(). Short presses (< 0.25 s) are dropped quietly.
void talk_finish(size_t total_samples);
// A tapped answer in Messages (a No / Yes pill under an alert): the word goes to the
// Mac as your turn, with no audio; the reply comes back like any other. alert: its id.
bool talk_start_text(const char *word, const char *alert);
bool talk_start_take(ptt_rec_t *rec, size_t n, const char *alert);   // ask a recording made earlier (take_queue.h); rec is talk's once true
bool talk_sent(void);   // this ask's audio is all with the Mac: its buffer isn't read any more
const char *talk_about_id(void);   // which one, or ""
bool talk_about_alert(void);   // the next spoken question is about an alert
void talk_ask_about(const char *alert);   // the next spoken question is about this alert (Ask)
// Stop speaking the current answer now (Messages swiped away); its text still arrives.
void talk_hush(void);
// A video was opened while Puffs speaks (or is about to): silent at once, no answer aloud; the words keep coming
void talk_quiet(void);
bool talk_hushed(void);         // this answer comes in as text only
bool talk_take_quieted(void);   // main.c, once: a video quieted this one, so no mic opens after it
void talk_interrupt(void);   // BOOT mid-answer: stop the voice, show all the words
bool talk_busy(void);
// Claude is doing work (a tool, a Mac job) rather than talking: show the laptop pose.
bool talk_working(void);
// Voice chat (beta): the mic is open for this ask (talk_start .. talk_finish); the samples talk_finish sent
bool talk_listening(void);
size_t talk_sent_samples(void);

// Posts EV_TALK_CAPTION when the request's title arrives, EV_TALK_SPEAKING when audio starts and
// EV_TALK_DONE at the end (arg 1 ok, 0 failed, 2 too short / cancelled).
const char *talk_caption(void);
const char *talk_last_error(void);
// Short text to show after an answer (e.g. the weather). Empty if none.
const char *talk_show_text(void);

// Claude's result for the last answer (R frame): one screen line and the
// pose to strike, "idle", "saved", "working" or "weather". Empty if none.
const char *talk_result_show(void);
const char *talk_result_state(void);
const char *talk_result_watch(void);   // a watch to confirm (its id), or ""
const char *talk_result_plan(void);    // its plan line ("... Watch it?")
bool talk_result_added(void);          // the Mac did something this ask (a list item, a draft, a note): Added!
const char *talk_result_draft(void);   // an email draft to show and revise (its id), or ""
// What the Mac heard (T frame) and the full spoken answer (Z frame), for the chat screen.
const char *talk_heard(void);
const char *talk_answer(void);
// The newest rough caption (GET /partial) while you held BOOT. Empty if none.
const char *talk_partial(void);

// EV_TALK_SPEAKING now means "the answer has started": its first sentence
// (W), the whole text (Z) or audio (A), whichever comes first. With the
// speaker off (CONFIG_PUFFS_SPEAKER, the default) audio frames are read and
// dropped.

// Conversation log on the card: /sdcard/puffs/Conversations/<date time>.md,
// one file per conversation (first answer until the chat goes back to the pal).
void talk_log_exchange(const char *you, const char *claude);   // main task (SD writes)
bool talk_conversation_active(void);
void talk_conversation_end(void);                              // the next answer starts a new file
