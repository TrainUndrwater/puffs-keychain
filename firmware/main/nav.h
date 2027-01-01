// Screens beyond the home critter, and swipe gestures between them.
//
//   home --drag up-->     tray card over the dimmed critter: Notetaker, Settings
//   home --drag down-->   chat sheet slides down from the top (from anywhere,
//                         mid-screen included): opens on the newest exchange,
//                         drag down to scroll back through older ones; the
//                         critter shrinks to the bottom. During a quick ask the
//                         reply types itself out there as it's spoken.
//   Both sheets follow the finger, then spring open or shut on release
//   (flick speed or past halfway).
//   Close chat: swipe up (at the newest message) or drag up from the small
//   critter. Close the tray: swipe down or tap outside it.
//   apps --swipe down--> home
//
// BOOT has one job: hold it to talk (walkie-talkie). Notes start only from
// the tray: Notetaker, then Start. A BOOT tap stops a recording note.
#pragma once
#include "cam_alert_logic.h"   // media_pic_t
#include <stdbool.h>
#include "lvgl.h"
#include "ui_backdrop.h"   // ui_backdrop_t (nav_chat_bands)

void nav_init(lv_obj_t *home);
void nav_tick(void);                       // ~10x per second: timer, button state
void nav_home(void);
lv_obj_t *nav_bright_cell(lv_obj_t *page, int x, int y, int w, int h);   // Now's last cell: Settings' slider, the same one value (display lock held)
void nav_bright_still(void);   // it's its own size at once: Now's page is about to move
void nav_bright_at(int y);     // ... and where it is now
bool nav_bright_held(void);                // a finger drives it: no page moves under it
int nav_brightness(void);                  // the Apps slider, 10-100 % (saved)
void nav_bright_wake(void);                // the screen comes on: the slider goes to what was learned for now (display lock held)
void nav_bright_rest(bool used);           // it rests: a level someone used is learned (display lock held)
// voice notes (vnotes_app.c), all with the display lock held
void nav_notes_open(void);                 // the app slides up: a recording's screen, else the list
bool nav_notes_showing(void);
void nav_notes_to_chat(void);              // back to Messages, where the note was asked for
void nav_chat_vnote(const char *id);       // its card there
bool nav_on_home(void);
bool nav_de_in_psram(void);   // the drawer editor's state (3.6 KB) sits in PSRAM, not internal .data (27 Dec iram-1)
// One line per app open (27 Dec, no warms): "open <alerts|messages|settings>: first frame N ms, complete N ms,
// PSRAM -K KB, cold|warm". LVGL task. begin: a tap or a pull starts it; warm: it found its list or picture already
// built (default: warm after its first open since boot); end: settled, opened (the line) or back shut (none).
enum { NAV_OPEN_NOW, NAV_OPEN_MESSAGES, NAV_OPEN_SETTINGS, NAV_OPEN_N };
void nav_open_log_begin(int which);
void nav_open_log_warm(int which, bool warm);
void nav_open_log_end(int which, bool opened);
bool nav_home_settled(void);   // home's buttons may show: home the active screen, no app or sheet open, showing or moving
bool nav_tray_open(void);                  // the app drawer is up, even part way (no camera heads-up over it)
bool nav_panel_open(void);                 // an app, the chat or the Apps page is up                    // home with the tray closed
// Back to home but leave the chat open if it is (asking from the chat view).
void nav_close_extras(void);
const char *nav_app_name(void);   // the open app ("Music", "Settings", "drawer"...), NULL at home: any task
void nav_close_sheets(void);   // the drawer and the chat down, whatever panel is up stays
// A short note at the bottom of any screen (white on a grey pill), gone after ~2.5 s.
void nav_toast(const char *text);
// Adds one exchange to the chat history (newest at the bottom).
// Live chat while a quick ask plays out (safe from any task):
//   listen:  you started talking; your bubble appears
//   partial: rough caption of what you've said so far
//   heard:   the Mac's transcript; the pal's typing bubble appears
//   say:     one spoken sentence and how long its audio lasts; it types out
//            a few words at a time over that long, in step with the voice
//   end:     the whole answer (fills in anything not streamed), or NULL
void nav_chat_listen(void);
void nav_chat_queue_add(void);    // a recording waits its turn: its bubble at the end of the chat
void nav_chat_queue_next(void);   // its turn: the next nav_chat_listen uses the oldest waiting bubble
void nav_chat_partial(const char *text);
// Talking from home (27 Dec): a press on home stays on home under the glass bar; Messages opens on the
// first recognized words (or anything of Puffs' to show), your words then fill your bubble a group at a time
void nav_talk_home_begin(void);           // this turn starts on home (before nav_chat_listen / the call's first words)
bool nav_talk_home_waiting(void);         // still on home: no words yet
void nav_talk_home_open(const char *why); // Messages in now (no-op once open or not waiting)
void nav_talk_home_cancel(void);          // stop waiting (the turn ended, or home was left)
void nav_talk_home_log(void);             // the turn is over: one battery.log line of timings and counts
void nav_chat_heard(const char *you);
void nav_chat_say(const char *sentence, int ms);
void nav_chat_flush(void);   // every word of the answer so far, now
void nav_chat_live_saved(const char *you, const char *claude);   // a talk's turn into the history: its rows are up already
void nav_chat_end(const char *you, const char *claude);
// Puffs' answer is the weather card (frame 'F'): it takes the place of the reply bubble
void nav_chat_weather(const char *json);
void nav_chat_card_now(const char *json);   // Now's weather or calendar cell was tapped: its card on its own, part of no answer
// A live call in Messages (live_chat.c): your words so far, Puffs' next words, and how it ended
// Your turn as a voice message: made as your voice ends with no words yet (folds out of the strip);
// your words replace it. lost: its words can't come (the line is down), one line in its place
void nav_chat_live_wave(void);
bool nav_chat_live_waiting(void);
void nav_chat_grew(void);                    // your bubble took its size: still above the bar
bool nav_chat_live_turn_none(void);          // your next words would start a row of their own
unsigned nav_chat_live_old_fills(void);      // words put in an earlier turn's waiting bubble, since last asked
void nav_chat_live_wave_lost(const char *line);
void nav_chat_live_you(const char *all, bool faint);   // your words so far; faint while you are still speaking
void nav_chat_live_sent(void);                         // you paused: they float up as a message
void nav_chat_live_break(void);                        // your next words are a message of their own
void nav_chat_live_open(void);                         // Messages slides up, as from its tile (nothing if it is on its way)
void nav_chat_live_call(bool on);                      // a call in Messages: its label, and room for the waveform
void nav_chat_live_say(const char *more);
void nav_chat_live_draft(const char *text);            // an email draft: one whole Puffs bubble, one tick
void nav_chat_live_text(const char *md);              // a list (show_text): Puffs' bubble for this turn, laid out
void nav_chat_live_card(const char *json);             // a weather card, above the words that go with it
void nav_chat_live_done(void);
void nav_chat_live_fail(const char *msg);
void nav_chat_live_line(const char *text);
void nav_chat_stopped(void);                     // Stop with an answer still to come: your words all show at once
void nav_chat_call_over(const char *text);         // under the last message of a call: white, with room above it
void nav_chat_note(const char *text, bool list);   // under this answer: a small grey note, or a Puffs bubble that isn't spoken
// the same from the Mac's test route (POST /api/card): opens the chat without listening
void nav_chat_card_preview(const char *json);
// Push-to-talk (milestone 5):
//   released: BOOT let go; the pal's typing bubble (three bouncing dots) goes under yours
//   show:     the answer has started: if the chat is shut it springs down
//             (say does this too); the reply types out in the pal's grey bubble
//   open:     the chat sheet is out (any amount)
// While BOOT is held with the chat open, the purple voice arc, level bars and
// mic badge show over it (nav_tick). The open chat goes back to the pal on a
// swipe up or after ~20 s with nothing happening.
void nav_chat_released(void);
void nav_chat_show(void);
bool nav_sheets_moving(void);   // a finger or a spring has a sheet or an app (display lock held)
void nav_alerts_made(lv_obj_t *sheet);   // watch.c: Now's, Alerts' and Watching's list, made; freed after its close as every app (apps_free)
bool nav_still(void);           // nothing moves and no finger is down: only then may a screen open by itself
// Messages in from the right, card (or NULL) in it already; begin: the other screen's own picture. false: not now
bool nav_chat_push(void (*begin)(void), void (*under)(int32_t x), void (*done)(void), const char *card);
bool nav_chat_settled(void);              // Messages fully in and still: safe to build into it
bool nav_sheet_busy(void);                // any task: a sheet moves or holds its opening picture (a call waits)
bool nav_chat_ready_for_voice(void);      // Messages is open and quiet: hands-free may listen
void nav_chat_handsfree(bool armed);      // shows the mic badge while it waits for you
bool nav_chat_open(void);
void nav_talk_give(void);        // display lock held: a talk short of room gets most of Faces' small pictures; back after it
// Messages' gradient bands (PUFFS_PURPLE_*): Alerts, the drawer and Voice notes draw the same ones. Held only while a
// view of them shows (27 Dec, chat_bands_logic.h): take them first at an open; a tick frees them once none shows
ui_backdrop_t *nav_chat_bands(void);
bool nav_chat_bands_take(void);           // display lock held: true = made (taken now if missing, rescue included)
void nav_chat_bands_view(lv_obj_t *o);    // display lock held: an object that draws them (one showing keeps them)
bool nav_chat_bands_ok(void);             // made, or to be had at an open (the last take didn't fall flat)
bool nav_chat_leaving(void);   // Messages is being pulled or springing down (the call strip hides at once)
void nav_chat_open_now(void);    // Voice chat (beta): Messages in place at once (under its record screen)
void nav_chat_open_over(void);          // the same, over an open app: the app closes first
void nav_chat_newest(void);             // Messages at its newest row
bool nav_chat_fold_in(const char *id, const char *title, const char *sub, uint16_t *still, int *cx, int *cy,
                      void (*step)(float v, const uint16_t *still, bool drawn), void (*done)(void));   // a video's frame into its card (cam_alert.c); still is taken
void nav_chat_fold_landed(void);
bool nav_chat_fold_moving(void);
int nav_chat_off(lv_obj_t *o);       // px it's outside Messages' list, 0: on the glass (display lock held)
bool nav_chat_moving(void);          // Messages scrolls, glides or slides (display lock held)
void nav_chat_mid_end(void);   // you've stopped talking: the video's words and Tell Puffs pill are back under it
void nav_home_drag_attach(lv_obj_t *o);   // a top-layer control over home also drives its pull down / up
bool nav_over_drawing(void);              // a Gallery drawing is full screen, nothing over it (29 Dec: a talk starts over it, as on home)
bool nav_talk_base(void);                 // home, or an open drawing: where a talk waits for its first words
bool nav_last_was_drag(void);             // the press just released was a drag, not a tap
// Watching in the one chat (11 Dec): an alert as Puffs' message with two
// pills under it. Returns false while a turn is on (try again later). A tap greys
// both pills and posts EV_CHAT_TAP; nav_chat_take_tap gives the alert id and word.
bool nav_chat_alert(const char *id, const char *text, const char *no, const char *yes);
// a camera alert: its media bubble in Messages (a still the size of the widest text bubble, 4:3, a blue play badge;
// a tap opens the player)
// Added when the alert arrives (focus false) or when opened (focus true); its picture comes from
// the worker with nav_chat_camera_set (px: CAM_STILL_PX squared RGB565, taken and freed once the bubble's
// picture is made from it; sub: the player's new second line)
bool nav_chat_camera(const char *id, const char *title, const char *sub, const char *when, bool focus);
bool nav_chat_camera_has(const char *id);
bool nav_chat_camera_has_px(const char *id);
void nav_chat_camera_drop_px(void);   // the camera player covers everything: the bubbles' pictures go (decoded again on open)
void nav_chat_camera_told(const char *id);    // you are talking about it: its Tell Puffs button goes
int nav_chat_glide_off(void);   // px Messages is still gliding (ui_motion)
bool nav_chat_camera_focus(const char *id);   // its card to the top of the view
void nav_chat_camera_set(const char *id, uint16_t *px, const char *sub);
// A drawing (draw.c), the camera bubble's twin: made loading (a small spinner in it), then its state (draw_logic.h dcard_t)
// with a failure's words (a new picture opens full screen once by itself: draw_card_reveal), and draw.c's picture,
// decoded straight into a bubble buffer, made its bubble (bind takes it). look: Messages open, off-glass pixels go; want names a drawn card in view
// without them. All take the display lock (look never waits for it)
bool nav_chat_drawing(const char *id, const char *subject, const char *when);
void nav_chat_drawing_state(const char *id, int state, const char *words);
void nav_chat_drawing_wait(const char *id, int permille, const char *line);   // its waiting tiles, bar and line
void nav_chat_drawing_forget(const char *id);   // replaced by a newer ask: its waiting bubble goes
void nav_chat_drawing_small(const char *id, const uint16_t *px, int side);   // full screen opens with px: the bubble's small picture from it
int nav_chat_drawing_shows(const char *id);     // 2 its picture, 1 the small one, 0 black, -1 no picture bubble
void nav_chat_drawing_drop_all(void);
void nav_chat_drawing_order(char *out, size_t n);   // the drawings in Messages, top to bottom, for the log
void nav_chat_drawing_drop_others(const char *id);   // full screen is opening: the other drawings' pictures go, this one's stays
// pic: the bubble's four parts (cam_alert_logic.h media_pic_t), RGB565 filled. true: looked at (taken if its card is
// there: pic emptied); false: no such card, pic stays the caller's
bool nav_chat_drawing_bind(const char *id, media_pic_t *pic);
void nav_chat_drawing_anim(const char *id);     // an animated drawing: its badge shows a play mark (it loops when opened)
bool nav_chat_drawing_lend(const char *id, media_pic_t *m);   // its enlarged preview's parts, to decode its picture over
bool nav_chat_drawing_lent(const char *id, media_pic_t *m, bool ok);   // ...done: its picture (false: its bubble let go meanwhile; m freed)
void nav_chat_drawing_noroom(const char *id);   // still no room for its picture: "Tap to show the drawing", at the bottom
void nav_chat_drawing_reveal_later(const char *id);   // no room to show it full screen now: once the call or ask is over
void nav_chat_drawing_placeholder(const char *id);   // its full screen is up: the card in, dark, its picture after
void nav_chat_drawing_closed(const char *id);   // its big reveal closed: Messages at it, where it landed
const char *nav_chat_scroll_why(void);           // what the last move to the newest row did ("scrolled", "not scrolled (why)")
void nav_chat_media_drop_all(void);   // any task: every card's pixels go (decoded again when seen)
int nav_chat_bubble_r(void);          // a text bubble's corner radius (the media bubble's too)
bool nav_chat_drawing_look(char *want, size_t n);
bool nav_chat_alert3(const char *id, const char *text, const char *no, const char *yes, const char *ask);
void nav_chat_reminders_gone(bool (*up)(const char *id));   // those put away elsewhere: their answers go from Messages
void nav_chat_watch_pills_gone(void);   // a watch answered by voice: its Cancel / Watch it row goes
bool nav_chat_take_tap(char *id, size_t idn, char *word, size_t wn);
void nav_chat_tap_inject(const char *id, const char *word);   // as if that pill was tapped (Tell Puffs: "Ask")
bool nav_show(const char *what);
int nav_chat_rows(void);            // the rows Messages shows (any task)
bool nav_practice_rows(bool on);    // Messages for its own rows alone, then as it was (any task)
void nav_talk_practice(bool on);   // gallery_talk.c: the made-up bar and words over an open drawing, and all of it gone
void nav_card_count_poll(int64_t now_ms);
int nav_card_scan_ms(void);       // how long the last count of the recordings took, -1 none yet
int nav_card_count(void);         // the last count (-1 none yet)   // main loop, no display lock: Settings' recordings count
#if CONFIG_PUFFS_TEST_HOOKS
#include "cJSON.h"
void nav_test_dump(cJSON *o);   // chat state and the newest rows, for tests (GET /api/test/state)
#endif   // "home", "apps", "chat", "pals", "settings", "watching" (POST /api/show)
bool nav_chat_take_timed_out(void);
bool nav_chat_take_swiped_away(void);  // the chat was swiped away by hand since the last call (read once)
bool nav_pull_down_on(void);   // the pull down that closes apps has the finger
void nav_chat_fail(const char *you, const char *msg);   // a failed ask: the dots become a grey line saying so   // the last close was the 20 s idle close (read once)
extern bool (*nav_talking_hook)(void);   // set by main: is the pal speaking?
bool nav_take_swipe_hush(void);          // a swipe up asked to stop it
#define NAV_TAIL_OUT 13   // how far a bubble's tail sticks out past its side
const lv_image_dsc_t *nav_tail(uint32_t rgb, int radius, bool left);   // iMessage tail, shared
// Music (music.c): open it on Now playing (the chat's card, a wake while music plays, /api/show "music")
void nav_on_screen_task(void (*fn)(void *), void *arg);   // done on return; what draws a whole screen, from the main loop: never on its small stack
void nav_open_music(void);
void nav_open_music_locked(void);         // the same, display lock already held (home's Sonos button)
bool nav_music_open(void);
// a vertical swipe on Music, handed to the drawer (up) or the chat (down): 0 start, 1 move, 2 let go
bool nav_music_sliding(void);   // Music is on its way in (any task): nothing else is done in that half second
void nav_music_sheet(int phase, int dy, float v);
bool nav_drawer_edit_button(void);   // the button while the drawer wiggles: Done; false when it isn't
// LVGL task: the Pals sheet is moving (its slide up or down, the glide between faces, the pick on its way home), and
// a few ms after, for the move's last frame: board.c's TE hold paces those refreshes (27 Dec)
bool nav_pals_moving(void);
bool nav_messages_up(void);   // Messages is out (any part of it): board.c skips its TE hold (it's for home's face frames)
bool nav_sheet_covers_home(void);   // Messages or the drawer all the way up: home not seen at all (any task, a read)
bool nav_fold_settling(void);       // the Tell Puffs fold out of the camera player moving or settling (any task, a read)
