#include "live_chat.h"
#include <stdio.h>
#include <string.h>
#include "audio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "haptic.h"
#include "live.h"
#include "live_app.h"
#include "live_logic.h"
#include "mac_status.h"
#include "nav.h"
#include "sync.h"
#include "talk.h"
#include "ui_micro.h"
#include "use_log.h"
#include "voicechat.h"
#include "voices.h"
#include "watch.h"

#if CONFIG_PUFFS_LIVE_VOICE
#define WAKE_ALONE_MS 12000
#define PLAN_QUIET_MS 1200
#define PLAN_LATE_MS  6000
#define TURN_TEXT 1600                 // what a turn keeps for the history; the bubbles show all of it
#define SOLO_LINE "Mac is off: no notes, mail or cameras"   // owner, 21 Dec 6:59 PM: calls go on with the Mac off
static bool s_on, s_opened, s_any, s_wake, s_was_open, s_solo_said;
static int64_t s_since, s_word_at, s_prop_at, s_talk_at;   // s_talk_at: the call came up (0: not yet)
static size_t s_you_from;              // where in s_you the newest message starts
static char s_prop[24];                // the watch waiting for Cancel / Watch it
static bool s_prop_wait, s_prop_said;  // its buttons aren't up yet; its plan is being said
static char s_then_id[24], s_then_word[24];   // a button that needs the usual way: tapped again once the call is over
static live_turns_t s_turns;
static EXT_RAM_BSS_ATTR char s_you[TURN_TEXT], s_puffs[TURN_TEXT], s_bit[LIVE_TEXT_MAX + 1], s_why[200];

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
bool live_chat_on(void) { return s_on; }
bool live_chat_listening(void) { return s_on && live_state() == LIVE_LISTENING; }

bool live_chat_press(const char *from)
{
    // GPT off never starts a call. Silent has no sound to talk with: asked the usual way
    if (!voices_gpt() || audio_incognito() || !sync_connected()) return false;
    // Tell Puffs on a camera video, or Ask on an alert, goes into the call if the Mac allows that kind (alerts
    // can hold mail: its own yes). If not, Claude is asked
    if (talk_about_alert() && !(nav_chat_camera_has(talk_about_id()) ? mac_live_video() : mac_live_alerts())) return false;
    if (!live_start(live_voice_id(), from, talk_about_id())) return false;
    talk_ask_about(NULL);              // the call has it; the next question isn't about it
    audio_chime(true);                 // from here on you are heard: words said while it connects are kept
    s_on = true;
    s_opened = s_any = s_prop_wait = false;
    s_prop[0] = s_then_id[0] = 0;
    s_wake = !strcmp(from, "wake");
    s_was_open = nav_chat_open();
    s_since = now_ms();
    s_turns = (live_turns_t){ 0 };
    s_you[0] = s_puffs[0] = 0;
    s_you_from = 0;
    s_talk_at = 0;
    s_solo_said = false;
    voicechat_live(true);              // the waveform first, and Messages slides up behind it
    nav_chat_live_call(true);
    return true;
}

void live_chat_again(void)
{
    if (s_on && live_hush()) { live_note_cut_in(); nav_chat_flush(); }   // its words all show, as when you cut in before
    else live_stop();
}

static void turn_done(void)            // both sides of it into the history
{
    if (s_puffs[0]) nav_chat_end(s_you[0] ? s_you : "(not heard)", s_puffs);
    s_you[0] = s_puffs[0] = 0;
    s_you_from = 0;
}

bool live_chat_tap(const char *id, const char *word)
{
    if (!s_on) return false;
    if (s_prop[0] && !strcmp(id, s_prop)) {
        watch_answer(id, !strcmp(word, "Watch it"));
        s_prop[0] = 0;
        return true;
    }
    strlcpy(s_then_id, id, sizeof(s_then_id));       // about another alert: this call ends, then as ever
    strlcpy(s_then_word, word, sizeof(s_then_word));
    live_stop();
    return true;
}

// what a lookup did, shown as after a question: the green tick, and a watch's Cancel / Watch it under its plan
static void extras_in(void)
{
    static EXT_RAM_BSS_ATTR char plan[200];
    char id[24];
    if (live_added()) ui_micro_added(233, 196);
    char *card = live_card();
    if (card) { nav_chat_live_card(card); free(card); }
    char *draft = live_draft();
    if (draft) { nav_chat_live_draft(draft); free(draft); }
    char *list = live_text();   // a list for the screen: it stands in for this turn's words (show_text)
    if (list) { nav_chat_live_text(list); free(list); }
    if (live_proposed(id, sizeof(id), plan, sizeof(plan))) {
        watch_propose_gone();                        // answered, or a newer one
        strlcpy(s_prop, id, sizeof(s_prop));
        s_prop_wait = s_prop[0];
        s_prop_said = false;
        s_prop_at = now_ms();
        if (s_prop[0]) watch_propose(s_prop, "", plan);
    }
    // the buttons wait for the turn to be over: Puffs has said the plan and is quiet
    if (s_prop_wait && s_puffs[0] && !live_speaking() && now_ms() - s_word_at > PLAN_QUIET_MS &&
        (s_prop_said || now_ms() - s_prop_at > PLAN_LATE_MS)) {
        s_prop_wait = false;
        turn_done();
    }
}

static void words_in(void)
{
    bool you;
    while (live_next(s_bit, sizeof(s_bit), &you)) {
        if (!s_bit[0]) continue;
        s_any = true;
        s_word_at = now_ms();
        if (!you) s_prop_said = true;
        live_turn_t t = live_turn(&s_turns, you, now_ms());
        if (t == LIVE_TURN_NEW) {      // you again: the answer before this is finished (or you cut in)
            // a cut-in only while Puffs is still heard: a new turn after Puffs finished is just the next turn (21 Dec
            // 7:04 PM call: 5 counted, OpenAI saw none; every turn after a reply was counted)
            if (s_puffs[0] && live_speaking()) live_note_cut_in();
            turn_done();
        }
        if (t == LIVE_TURN_NEXT) {     // you paused and went on: a message of its own, the same question to the history
            nav_chat_live_break();
            if (s_bit[0] != ' ') strlcat(s_you, " ", sizeof(s_you));
            s_you_from = strlen(s_you);
        }
        if (you) {
            strlcat(s_you, s_bit, sizeof(s_you));
            const char *w = s_you + s_you_from;
            while (*w == ' ') w++;
            if (*w) nav_chat_live_you(w, s_turns.who == 1 && !s_turns.sent);
        } else {
            strlcat(s_puffs, s_bit, sizeof(s_puffs));
            nav_chat_live_say(s_bit);
        }
    }
}

void live_chat_tick(void)
{
    if (!s_on) return;
    if (nav_chat_open()) s_opened = true;
    else if (s_opened) live_stop();    // Messages put away: the call is over, as an ask would be
    else if (live_busy() && now_ms() - s_since < 3000) nav_chat_live_open();   // (an app was still closing)
    if (!s_talk_at && live_state() == LIVE_LISTENING) s_talk_at = now_ms();
    if (!s_solo_said && live_solo() && !live_hung()) { s_solo_said = true; nav_chat_live_line(SOLO_LINE); }
    words_in();
    if (live_pause(&s_turns, now_ms())) nav_chat_live_sent();
    extras_in();
    // the wake word misheard something: nobody spoke, so it doesn't stay on the line (a call is paid)
    if (s_wake && !s_any && live_state() == LIVE_LISTENING && now_ms() - s_since > WAKE_ALONE_MS) live_stop();
    // hung up: the call ends here (chime, "Call ended") as soon as the speaker is let go, while the line still closes
    // behind it (owner, 21 Dec 2:11 PM: it went on 1-2 s after stop). A tap meanwhile finds live_busy() and only stops
    if (live_busy() && !live_hung()) return;
    words_in();
    live_why(s_why, sizeof(s_why));
    bool failed = s_why[0] && !s_any;
    if (failed) {                      // as a failed question: the line, the falling notes, Error's buzz
        nav_chat_live_fail(s_why);
        audio_error_cue();
        if (!haptic_busy()) ui_micro_buzz("Error", false);
    } else {
        if (s_any && s_talk_at) {      // a small white line under the last answer, and why if it wasn't you
            int s = (int)((now_ms() - s_talk_at) / 1000);
            size_t n = strlen(s_why);
            snprintf(s_why + n, sizeof(s_why) - n, "%sCall ended • %d:%02d", n ? "\n" : "", s / 60, s % 60);
        }
        if (s_why[0]) nav_chat_call_over(s_why);
        if (s_puffs[0]) turn_done();
        else nav_chat_live_done();
    }
    if (!failed) audio_chime(false);
    if (s_wake && !s_any && !failed && !s_was_open && nav_chat_open()) nav_home();   // it opened for nothing: back to the pal
    nav_chat_live_call(false);
    voicechat_live(false);
    s_on = false;
    unsigned ticks, skipped;
    ui_micro_text_stats(&ticks, &skipped);   // the text ticks of this call (no words in the log, only counts)
    use_log("live ticks: %u text ticks, %u let go", ticks, skipped);
    if (s_then_id[0]) nav_chat_tap_inject(s_then_id, s_then_word);
}
#endif
