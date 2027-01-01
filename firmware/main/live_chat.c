#include "live_chat.h"
#include <stdio.h>
#include <string.h>
#include "audio.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdint.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "haptic.h"
#include "live.h"
#include "live_app.h"
#include "live_logic.h"
#include "owner_guard.h"
#include "mac_status.h"
#include "live_tools.h"
#include "music.h"
#include "nav.h"
#include "sync.h"
#include "talk_link.h"
#include "talk.h"
#include "ui_micro.h"
#include "use_log.h"
#include "voicechat.h"
#include "voices.h"
#include "app.h"
#include "talk_home_logic.h"
#include "watch.h"
#include "wifi_roam_logic.h"   // the call's link watch (27 Dec)

#if CONFIG_PUFFS_LIVE_VOICE
#define WAKE_ALONE_MS 12000
#define PLAN_QUIET_MS 1200
#define PLAN_LATE_MS  6000
#define TURN_TEXT 1600                 // what a turn keeps for the history; the bubbles show all of it
static bool s_on, s_opened, s_any, s_wake, s_was_open;
static bool s_home;   // pressed on home (27 Dec): the bar on home, Messages only once words (or Puffs') come
// that call still on home: Messages never opened for it (nothing of it goes into Messages while so)
static bool home_hold(void) { return s_home && !s_opened && !nav_chat_open(); }
static unsigned s_you_rows;
static bool s_you_ended;               // you ended it yourself (Stop, a second press, Messages or home left): a quiet end
static bool s_sending;                 // Stop came while your words were unanswered: the answer is awaited (live_chat_stop)
static int64_t s_send_at, s_spoke_at, s_send_first;   // s_send_first: the Stop itself (s_send_at moves on past a lookup)
static int64_t s_puffs_at;             // Puffs' newest words came (after Stop the answer is read, never heard: live_finish)
static unsigned s_send_pt;
static int s_send_unsent = -1;
// "heard 4, shown 3" with all 4 answered and 3 exchanges in the history. Heard counts each change of
// speaker; words of yours landing just after Puffs starts (LIVE_LATE_MS) join the question being answered, a run that
// heard counted as a turn. Counted apart so a real miss stands out; and the first turn's words against the speech
// said while connecting (that call: 2.6 s said, 1 word in its row)
static unsigned s_you_late, s_first_words;
static bool s_last_you, s_first_done;
// your turn as a voice message
static live_wave_t s_wv;
static bool s_wave_due;   // your voice ended with no words yet: the bubble (and its fold) waits for them
static unsigned s_wave_empty, s_wave_old;   // bubbles left empty; words put in an earlier turn's bubble (both 0 now)
static bool s_turn_words, s_asked;   // words of yours this turn; Puffs asked again since your last words
static volatile bool s_again_busy, s_again_off;  // a say-again line on its way or playing; an answer or your words came first
static int s_again_last[LIVE_AGAIN_SKIP] = { -1, -1 };

// one say-again line: from the Mac or the card (voices_again_fetch) in the call's voice (at random, never the last two), said through the call's speaker
// and shown as Puffs' bubble; words alone in Silent or after a hang-up; LIVE_AGAIN_TEXT only if the voice has none
static void again_task(void *arg)
{
    bool sound = (bool)(intptr_t)arg;
    char skip[24], words[160];
    int num = -1;
    int16_t *pcm = NULL;
    snprintf(skip, sizeof(skip), "%d,%d", s_again_last[0], s_again_last[1]);
    int n = voices_again_fetch(skip, !sound, words, sizeof(words), &num, &pcm);
    if (n < 0 || !words[0]) snprintf(words, sizeof(words), "%s", LIVE_AGAIN_TEXT);
    bool said = false;
    // looked at once more here, a second or so after the wait ran out: an answer or a lookup begun meanwhile has the turn,
    // and then nothing is said, shown or told to GPT
    if (!s_again_off && n > 0 && pcm && !(said = live_again_play(pcm, n))) s_again_off = true;
    if (!s_again_off) {
        nav_talk_home_open("say again");   // (from home with no words yet: Messages for the line)
        nav_chat_live_say(words);
        nav_chat_live_break();         // its own turn: what you say next is a new one
        if (num >= 0) { s_again_last[1] = s_again_last[0]; s_again_last[0] = num; }
    } else if (!said) s_asked = false;     // nothing was asked
    while (said && live_again_playing()) {
        if (s_again_off) live_again_stop();
        vTaskDelay(pdMS_TO_TICKS(40));
    }
    int heard = said ? live_again_said(n) : 0;   // GPT is told, if all of it was heard
    use_log("live words: none came for your turn in %d s; Puffs asked again (line %d, %s, %d of %d ms heard)", LIVE_WAVE_MISSED_MS / 1000, num,
            s_again_off ? "no: an answer or your words came" : said ? "said and shown" : "shown", heard, n > 0 ? n / 16 : 0);
    voices_again_done(pcm);
    heap_caps_free(pcm);
    s_again_busy = false;
    vTaskDeleteWithCaps(NULL);
}
static bool again_start(bool sound)
{
    if (s_again_busy) return false;
    s_again_busy = true;
    s_again_off = false;
    if (xTaskCreatePinnedToCoreWithCaps(again_task, "again", 6144, (void *)(intptr_t)sound, 4, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_again_busy = false;
        return false;
    }
    return true;
}   // your turns given a row this call (live words: in the log)
static int64_t s_since, s_word_at, s_prop_at, s_talk_at;   // s_talk_at: the call came up (0: not yet)
static size_t s_you_from;              // where in s_you the newest message starts
static char s_prop[24];                // the watch waiting for Cancel / Watch it
static bool s_prop_wait, s_prop_said;  // its buttons aren't up yet; its plan is being said
static char s_then_id[24], s_then_word[24];   // a button that needs the usual way: tapped again once the call is over
static live_turns_t s_turns;
static unsigned s_mus_n;               // the music asked for in this call (music_over)
static int64_t s_mus_at, s_mus_heard, s_mus_you;
static EXT_RAM_BSS_ATTR char s_you[TURN_TEXT], s_puffs[TURN_TEXT], s_bit[LIVE_TEXT_MAX + 1], s_why[200];

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static int64_t s_link_at;   // the link watch's last look (every second in a call)
static bool s_link_said;    // this call already ended for its link
bool live_chat_on(void) { return s_on; }
bool live_chat_listening(void) { return s_on && live_state() == LIVE_LISTENING; }

#define CALL_CHIME_WAIT_MS 100
bool live_chat_press(const char *from)
{
    // GPT off never starts a call. Silent has no sound to talk with: asked the usual way
    owner_mark("call");   // a talk press: remote tests give way (owner_guard.h)
    // Wi-Fi still joining is the call's to wait for (run_call): the way through the Mac needs the same Wi-Fi, shows no words
    // till the Mac has them, and lost two asks 2 s after a restart (30 Dec). Wi-Fi turned off: as before
    if (!voices_gpt() || audio_incognito() || (!sync_connected() && !sync_enabled())) return false;
    // Tell Puffs on a camera video, or Ask on an alert, goes into the call if the Mac allows that kind (alerts
    // can hold mail: its own yes). If not, Claude is asked
    if (talk_about_alert() && !(nav_chat_camera_has(talk_about_id()) ? mac_live_video() : mac_live_alerts())) return false;
    // a press on home (not a wake, not about an alert, not in Messages): it stays on home until words come (27 Dec)
    // (Alerts still sliding away from the press: as before, Messages at once). Over an open drawing the same (29 Dec)
    bool home = !strcmp(from, "talk") && !talk_about_alert() && !nav_chat_open() && nav_talk_base() && !watch_active();
    if (talk_busy() || live_busy()) return false;   // (live_start's own refusals, before any chime)
    // the start chime first, its first 60 ms in the speaker's queue before the call takes the CPU, the card and PSRAM
    // (27 Dec: the chime choppy as a call started just after a restart); at most CALL_CHIME_WAIT_MS added
    audio_chime(true);                 // from here on you are heard: words said while it connects are kept
    int cushion_ms = audio_chime_cushion(CALL_CHIME_WAIT_MS);
    if (!live_start(live_voice_id(), from, talk_about_id())) return false;
    use_log_keep("live chime: its cushion in %d ms, then the call", cushion_ms);
    sync_rssi_min_begin();   // the call's weakest signal (a call nobody heard: roam_call_unheard)
    s_link_said = false;
    talk_ask_about(NULL);              // the call has it; the next question isn't about it
    s_on = true;
    s_opened = s_any = s_prop_wait = false;
    s_you_ended = false;
    s_prop[0] = s_then_id[0] = 0;
    s_wake = !strcmp(from, "wake");
    s_was_open = nav_chat_open();
    s_since = now_ms();
    music_ask_t ask;
    s_mus_n = music_ask_status(&ask);   // one that waits from before: not this call's to end for
    s_mus_at = 0;
    s_turns = (live_turns_t){ 0 };
    s_wv = (live_wave_t){ 0 };
    s_turn_words = s_asked = false;
    s_you[0] = s_puffs[0] = 0;
    s_you_from = 0;
    s_talk_at = 0;
    s_home = home;
    if (home) { nav_talk_home_begin(); voicechat_call_home(true); }   // before both: no rise, no Messages yet
    else nav_talk_home_cancel();
    voicechat_live(true);              // the waveform first, and Messages slides up behind it (from home: not yet)
    nav_chat_live_call(true);
    return true;
}

bool live_chat_stop(const char *who)
{
    unsigned yt, pt, dr, utt;
    int v, q;
    live_word_counts(&yt, &pt, &dr);
    live_mic_voice(&v, &q, &utt);
    bool looking = live_state() == LIVE_LOOKING;
    if (s_on) voicechat_hang();   // the screen first: the bar and the square go at once, whatever follows
    // Stopped already, the answer awaited out of sight (the bar gone, the speaker quiet): another press changes nothing,
    // never a second hang-up that would lose the note it waits for (27 Dec: Stop pressed again and again)
    if (s_on && s_sending && !live_hung() && live_stop_once(s_sending, live_finishing())) {
        use_log("tell puffs: %s again while the answer was awaited: nothing changes", who);
        return true;
    }
    // Held for lost Wi-Fi, nothing can go out to be answered: Stop ends it at once
    // Stop on home before any words: the call just ends, the bar goes, home stays (27 Dec); nothing waits in Messages
    if (s_on && !talk_link_holding() && !home_hold() && (live_stop_waits(s_sending, looking) || live_stop_sends(live_speaking(), s_sending, live_stop_fresh(v, q, s_puffs_at ? now_ms() - s_puffs_at : -1, live_kept_ms()), utt, yt, pt)) && live_finish()) {
        s_sending = true;
        s_send_at = s_send_first = now_ms();
        s_send_pt = pt;
        s_send_unsent = live_unsent_ms();
        nav_chat_stopped();
        use_log("tell puffs: %s while %s: sending (%d ms kept not yet sent)", who,
                looking ? "Puffs was looking it up" : "your words were unanswered", s_send_unsent);
        return true;
    }
    if (s_on) s_you_ended = true;
    if (s_on && !s_sending) s_send_unsent = live_kept_ms();   // a hang-up says what it left unsent too (~1.8 s)
    live_stop_by(who);
    return false;
}

void live_chat_again(void)
{
    if (s_on && !s_sending && live_hush()) { live_note_cut_in(); nav_chat_flush(); }   // its words all show, as when you cut in before
    else live_chat_stop("a second press");
}

static void turn_done(void)            // both sides of it into the history
{
    if (s_puffs[0]) nav_chat_live_saved(s_you[0] ? s_you : "(not heard)", s_puffs);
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
    if (live_added()) { nav_talk_home_open("added"); ui_micro_added(233, 196); }
    char *saved = live_saved();   // shown however the voice ends: written by the Mac, not GPT
    if (saved) { nav_chat_live_line(saved); free(saved); }
    char *card = live_card();
    if (card) { nav_chat_live_card(card); free(card); }
    card = music_ask_card();   // music asked for by voice: its own thin card (29 Dec)
    if (card) { nav_talk_home_open("music"); nav_chat_live_card(card); free(card); }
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
        if (s_prop[0]) { nav_talk_home_open("a plan"); watch_propose(s_prop, "", plan); }
    }
    // the buttons wait for the turn to be over: Puffs has said the plan and is quiet
    if (s_prop_wait && s_puffs[0] && !live_speaking() && now_ms() - s_word_at > PLAN_QUIET_MS &&
        (s_prop_said || now_ms() - s_prop_at > PLAN_LATE_MS)) {
        s_prop_wait = false;
        turn_done();
    }
}

// Music was asked for: it starts once this call is over, so the call ends by itself when they say no more (29 Dec). The Mac's calls too: they end here as well
static void music_over(void)
{
    music_ask_t st;
    unsigned n = music_ask_status(&st);
    if (n != s_mus_n) { s_mus_n = n; s_mus_at = s_mus_heard = now_ms(); }
    if (live_speaking()) s_mus_heard = now_ms();
    if (!s_mus_at || s_sending || live_hung()) return;
    int voiced, quiet;
    unsigned utt;
    live_mic_voice(&voiced, &quiet, &utt);
    int64_t puffs = s_puffs_at > s_mus_heard ? s_puffs_at : s_mus_heard;
    ma_end_t e = { .waits = st == MUSIC_ASK_WAITING, .asked = music_include_open(10 * 60 * 1000), .speaking = live_speaking(),
                   .busy = live_state() != LIVE_LISTENING || live_tools_busy() || s_prop_wait || s_prop[0],
                   .puffs_since = s_puffs_at > s_mus_at, .unanswered = s_mus_you > s_mus_at && s_mus_you > s_puffs_at,
                   .since_ms = now_ms() - s_mus_at, .puffs_quiet_ms = now_ms() - puffs, .you_quiet_ms = quiet };
    if (!ma_end_talk(&e)) return;
    s_mus_at = 0;
    live_stop_by("the music starts now");
}

static void words_in(void)
{
    bool you;
    while (live_next(s_bit, sizeof(s_bit), &you)) {
        if (!s_bit[0]) continue;
        s_any = true;
        s_word_at = now_ms();
        // from home: your first real words, or Puffs' first, open Messages under the bar (27 Dec, talk_home_logic.h)
        if (nav_talk_home_waiting() && tw_event_opens(you ? TW_EV_YOU : TW_EV_PUFFS, s_bit))
            nav_talk_home_open(you ? "your words" : "Puffs spoke");
        bool on_home = home_hold();   // still home: kept for your bubble, nothing in Messages yet
        if (!you) { s_prop_said = true; s_puffs_at = now_ms(); }
        if (you) {
            s_mus_you = now_ms();
            s_turn_words = true; s_asked = false; s_again_off = true;   // its words came: no line, the row is text
        }
        else { s_wv.st = 0; s_again_off = true; s_turn_words = false; }   // Puffs answers: nothing was missed
        live_turn_t t = live_turn(&s_turns, you, now_ms());
        if (!you) live_turn_said(&s_turns, s_bit);
        if (!you && s_you[0] && !s_first_done) {   // the first answer begins: the first turn's words so far
            s_first_done = true;
            for (const char *w = s_you; *w; w++) if (*w != ' ' && (w == s_you || w[-1] == ' ')) s_first_words++;
        }
        if (t == LIVE_TURN_NEW) {      // you again: the answer before this is finished (or you cut in)
            // a cut-in only while Puffs is still heard: a new turn after Puffs finished is just the next turn (21 Dec
            //  call: 5 counted, OpenAI saw none; every turn after a reply was counted)
            if (s_puffs[0] && live_speaking()) live_note_cut_in();
            turn_done();
        }
        if (t == LIVE_TURN_NEXT) {     // you paused and went on: a message of its own, the same question to the history
            nav_chat_live_break();
            if (s_bit[0] != ' ') strlcat(s_you, " ", sizeof(s_you));
            s_you_from = strlen(s_you);
        }
        // no bubble from sound alone: the voice message's fold runs now, as its words arrive (never into a Messages that isn't up yet), and
        // under the turn before it, which is over by here
        if (you && s_wave_due && !on_home) { s_wave_due = false; if (nav_chat_live_turn_none()) nav_chat_live_wave(); }
        if (you) {
            if (!s_last_you && t == LIVE_TURN_MORE && s_you[0]) s_you_late++;
            if (t != LIVE_TURN_MORE || !s_you[0]) s_you_rows++;
            strlcat(s_you, s_bit, sizeof(s_you));
            const char *w = s_you + s_you_from;
            while (*w == ' ') w++;
            if (*w && !on_home) nav_chat_live_you(w, s_turns.who == 1 && !s_turns.sent);
        } else {
            size_t pn = strlen(s_puffs);   // two replies back to back: a space between
            if (pn && strchr(".!?", s_puffs[pn - 1]) && s_bit[0] >= 'A' && s_bit[0] <= 'Z') {
                strlcat(s_puffs, " ", sizeof(s_puffs));
                nav_chat_live_say(" ");
            }
            strlcat(s_puffs, s_bit, sizeof(s_puffs));
            nav_chat_live_say(s_bit);
        }
        s_last_you = you;
    }
}

// the mic heard your voice end with no words yet: the voice message; none in LIVE_WAVE_MISSED_MS: Puffs asks you to say
// it again (once since your last words), or with the line down, one line in its place. Runs on after a hang-up
static void wave_tick(void)
{
    int64_t now = now_ms();
    bool up = s_on && live_busy() && !live_hung();
    int v = 0, q = 60000;
    unsigned u = s_wv.utt;
    if (up) live_mic_voice(&v, &q, &u);
    if (up && s_wv.st == 1 && live_state() == LIVE_CONNECTING) s_wv.at = now;   // not up yet: your words are kept, none can come back
    live_wave_act_t a = live_wave_step(&s_wv, now, s_turn_words, v, q, u);
    if (a == LW_SHOW) {
        s_wave_due = true;   // the bubble comes with its words (words_in), never before them
    }
    // A lookup or Puffs' answer at any moment of the wait: the turn was understood, so it is over for good, and a line on its
    // way is let go. Looked at only as the 8 s ran out, a cough in a 14.8 s lookup got the line between the lookup's end and
    // the answer's first word, over the answer (31 Dec)
    if (up && live_answering()) { s_wv.st = 0; s_again_off = true; }
    else if (a == LW_MISSED && s_wave_due) {
        s_wave_due = false;
        if (!up) {
            if (s_why[0]) nav_chat_live_line(LIVE_LOST_LINE);   // the call broke: nobody will ask
            else if (!s_asked && again_start(false)) s_asked = true;  // you hung up: the line in words only
        } else if (!s_sending && !s_asked) {
            if (again_start(!audio_incognito())) s_asked = true;
        }
    }
}

void live_chat_tick(void)
{
    wave_tick();
    if (!s_on) return;
    // the link, every second (27 Dec: the call came up at -82 dBm, nothing was heard and nothing said): Wi-Fi lost, or
    // nothing in for 3 s on a weak signal, or your words never coming back: the call ends with its line on the bar
    if (live_busy() && !live_hung() && !s_link_said && now_ms() - s_link_at >= 1000) {
        s_link_at = now_ms();
        int lv, lq;
        unsigned lu, lyt, lpt, ldr;
        live_mic_voice(&lv, &lq, &lu);
        live_word_counts(&lyt, &lpt, &ldr);
        live_state_t st = live_state();
        int rssi = sync_rssi();
        int64_t rx = live_rx_age_ms();
        call_link_t l = roam_call_link(sync_connected(), rssi, rx, st == LIVE_LISTENING || st == LIVE_LOOKING, lu, lq,
                                       lyt + lpt);
        if (l == LINK_DROPPED && !talk_link_over()) l = LINK_OK;   // held: up to 10 s for it to come back (talk_hold_logic.h)
        if (l == LINK_UNHEARD && (talk_link_holding() || talk_link_fresh())) l = LINK_OK;   // the words are kept, or on their way
        if (l != LINK_OK) {
            s_link_said = true;
            use_log("live link: %s at %d dBm, nothing in for %lld ms, %u said, %u heard", l == LINK_DROPPED ? "dropped" : "unheard",
                    rssi, (long long)rx, lu, lyt);
            live_link_lost(l == LINK_DROPPED ? LIVE_WIFI_DROPPED : LIVE_WIFI_UNHEARD);
        }
    }
    if (nav_chat_open()) s_opened = true;
    else if (nav_music_sliding()) {}   // Music slides over Messages: the hang-up comes as it lands (music_slid)
    else if (s_opened && !s_sending) { s_you_ended = true; live_stop_by("Messages put away"); }   // Messages put away: the call is over (after a Stop that sent: the answer still lands)
    else if (s_home) {   // on home, no words yet: leaving home ends it as leaving Messages does (a call is paid)
        if (nav_talk_home_waiting() && !live_hung() &&
            tw_home_left(nav_talk_base(), false, watch_active(), app_screen_dark())) {
            nav_talk_home_cancel();
            s_you_ended = true;
            live_stop_by("left home before any words");
        }
    }
    else if (live_busy() && now_ms() - s_since < 3000) nav_chat_live_open();   // (an app was still closing)
    if (!s_talk_at && live_state() == LIVE_LISTENING) s_talk_at = now_ms();
    if (s_sending && live_busy() && !live_hung()) {   // after Stop: the answer (and its note) first, then the line closes
        // nothing of it is heard (live_finish): its words tell when it started and when it is over
        unsigned yt, pt, dr;
        live_word_counts(&yt, &pt, &dr);
        if (live_state() == LIVE_LOOKING) {   // its answer is still coming: wait for it from when the lookup ends
            s_send_at = now_ms(); s_send_pt = pt; s_spoke_at = 0;
        } else if (!s_spoke_at && (pt > s_send_pt || s_puffs_at > s_send_at)) {
            s_spoke_at = now_ms();
        }
        int64_t quiet = s_spoke_at ? now_ms() - (s_puffs_at > s_spoke_at ? s_puffs_at : s_spoke_at) : 0;
        unsigned seen = s_spoke_at && pt <= s_send_pt ? s_send_pt + 1 : pt;   // its words came before its turn was counted
        if (live_send_over(now_ms() - s_send_first))
            live_stop_by("looked up for 60 s after Stop");
        else if (live_send_done(now_ms() - s_send_at, s_send_pt, seen, false, quiet, s_spoke_at != 0))
            live_stop_by(s_spoke_at ? (now_ms() - s_send_at >= LIVE_SEND_TALK_MS ? "answer over 30 s after Stop" : "answered after Stop")
                                    : "no answer 10 s after Stop");
    }
    words_in();
    if (live_pause(&s_turns, now_ms())) nav_chat_live_sent();
    extras_in();
    music_over();
    // the wake word misheard something: nobody spoke, so it doesn't stay on the line (a call is paid)
    if (s_wake && !s_any && live_state() == LIVE_LISTENING && now_ms() - s_since > WAKE_ALONE_MS) live_stop();
    // hung up: the call ends here (chime, "Call ended") as soon as the speaker is let go, while the line still closes
    // behind it (21 Dec: it went on 1-2 s after stop). A tap meanwhile finds live_busy() and only stops
    if (live_busy() && !live_hung()) return;
    words_in();
    live_why(s_why, sizeof(s_why));
    unsigned e_yt, e_pt, e_dr, e_utt;
    int e_v, e_q;
    live_word_counts(&e_yt, &e_pt, &e_dr);
    live_mic_voice(&e_v, &e_q, &e_utt);
    // you spoke and none of it came back as words: said, never a silent end
    // started and stopped on purpose (27 Dec: the old "not saved, try again" line made an intended start-stop look
    // broken): no line, no error sound or buzz, home stays. A failure you didn't end yourself keeps its own line.
    if (s_you_ended && !s_any) s_why[0] = 0;
    // you spoke, nothing came back as words, on a weak signal: said (never silence), and a look for a better one
    if (!s_any && roam_call_unheard(e_utt, e_yt + e_pt, sync_rssi_min())) {
        if (!s_why[0] || strcmp(s_why, LIVE_WIFI_DROPPED)) strlcpy(s_why, LIVE_WIFI_UNHEARD, sizeof(s_why));
        sync_look_soon(ROAM_LOOK_UNHEARD);
        use_log("live: %u said, none heard, weakest %d dBm: a Wi-Fi look next", e_utt, sync_rssi_min());
    }
    bool failed = s_why[0] && !s_any;
    bool home_only = home_hold();   // from home, Messages never opened: home stays, no rows
    nav_talk_home_cancel();
    if (home_only && failed) {         // on home: the line as a toast over the face, the falling notes, Error's buzz
        nav_toast(s_why);
        audio_error_cue();
        if (!haptic_busy()) ui_micro_buzz("Error", false);
    } else if (home_only) {
        // nothing said and nothing to show: the bar goes, home stays (no empty bubble, no "Call ended")
    } else if (failed) {               // as a failed question: the line, the falling notes, Error's buzz
        nav_chat_live_fail(s_why);
        audio_error_cue();
        if (!haptic_busy()) ui_micro_buzz("Error", false);
    } else {
        if (s_any && s_talk_at) {      // a small white line under the last answer, and why if it wasn't you
            size_t n = strlen(s_why);
            snprintf(s_why + n, sizeof(s_why) - n, "%sCall ended", n ? "\n" : "");   // no length (30 Dec)
        }
        if (s_why[0]) nav_chat_call_over(s_why);
        if (s_puffs[0]) turn_done();
        else nav_chat_live_done();
    }
    if (!failed && !s_sending) audio_chime(false);   // after a Stop that waited: its click was the end, no chime seconds later
    if (s_wake && !s_any && !failed && !s_was_open && nav_chat_open()) nav_home();   // it opened for nothing: back to the pal
    nav_chat_live_call(false);
    voicechat_live(false);
    nav_talk_home_log();
    s_home = false;
    s_on = false;
    unsigned ticks, skipped;
    ui_micro_text_stats(&ticks, &skipped);   // the text ticks of this call (no words in the log, only counts)
    use_log("live ticks: %u text ticks, %u let go", ticks, skipped);
    unsigned yt, pt, dr;
    live_word_counts(&yt, &pt, &dr);   // a turn of yours heard but no row: lost on Puffs; none heard: lost before it
    if (nav_chat_live_waiting()) s_wave_empty++;
    s_wave_old = nav_chat_live_old_fills();
    use_log_keep("live words: your turns heard %u, shown %u (%u late words joined); Puffs' turns %u; pieces let go %u; "
            "bubbles left empty %u, words in an earlier turn's bubble %u", yt, s_you_rows, s_you_late, pt, dr, s_wave_empty, s_wave_old);
    s_wave_empty = s_wave_old = 0;
    s_wave_due = false;
    use_log("live first turn: %u words before the first answer", s_first_words);
    use_log_keep("tell puffs: from %s, spoke %u, heard %u, shown %u, answered %u, stop %s%s, unsent at stop %d ms", s_wake ? "wake" : "press",
            e_utt, e_yt, s_you_rows, e_pt, s_sending ? "sent" : "hung up", e_utt && !e_yt ? ", none of it came back as words" : "", s_send_unsent);
    s_sending = false;
    s_send_unsent = -1;
    s_spoke_at = s_puffs_at = 0;
    s_you_rows = s_you_late = s_first_words = 0;
    s_last_you = s_first_done = false;
    if (s_then_id[0]) nav_chat_tap_inject(s_then_id, s_then_word);
}
#endif
