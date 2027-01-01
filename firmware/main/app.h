// Shared types for the Puffs firmware.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "sdkconfig.h"

#define PUFFS_FW_VERSION "0.1.0"
#define MILESTONE CONFIG_PUFFS_MILESTONE
#ifdef CONFIG_PUFFS_WAKE_WORD
#define CONFIG_PUFFS_WAKE_WORD_OR_0 1
#else
#define CONFIG_PUFFS_WAKE_WORD_OR_0 0
#endif

// What the critter is showing.
typedef enum {
    MOOD_IDLE = 0,      // breathing, blinking
    MOOD_LISTENING,     // always-on capture caught voice: soft ring
    MOOD_NOTE,          // recording a note: red ring + timer
    MOOD_THINKING,      // syncing with the Mac: bubbles
    MOOD_MUTED,         // privacy mode: eyes closed, zz
    MOOD_ERROR,         // e.g. no SD card: worried face + message
    MOOD_ASKING,        // holding BOOT, talking to Claude: ears up, bright ring
    MOOD_TALKING,       // Claude's reply is playing: mouth moves
    MOOD_WORKING,       // a job is running on the Mac: orbiting dots
    MOOD_SLEEP,         // idle for a while: dozing, screen dimmed
    MOOD_WAKE,          // just woke from dozing or sleep: head shake, a wave
    MOOD_COUNT
} mood_t;

typedef enum {
    EV_BTN_NOTE,         // BOOT button short press
    EV_BTN_PWR,          // PWR button short press
    EV_TOUCH,            // screen tapped
    EV_REC_STARTED,      // arg: rec_kind_t
    EV_REC_SAVED,        // arg: rec_kind_t
    EV_REC_FAILED,       // arg: rec_kind_t
    EV_SYNC_ACTIVE,      // Mac is collecting files
    EV_SYNC_IDLE,
    EV_PTT_START,        // BOOT held: start asking Claude (milestone 5)
    EV_PTT_END,          // BOOT released after a hold
    EV_TALK_SPEAKING,    // reply audio started playing
    EV_TALK_DONE,        // arg: 1 = ok, 0 = failed, 2 = too short
    EV_TALK_CAPTION,     // talk_caption() changed
    EV_MAC_WORKING,      // arg: 1 = Mac jobs running, 0 = all done
    EV_RAISE,            // picked up / turned toward you
    EV_MAC_DONE,         // a Mac job finished: mac_done_text() says which
    EV_TAP,              // arg 2: double-tap on the case (motion chip)
    EV_WAKE_WORD,        // the wake word was heard (shelf mode)
    EV_VOICE_BARGE,      // you talked over the answer (echo canceller, CONFIG_PUFFS_TALK_OVER)
    EV_CHAT_TAP,         // a No / Yes pill under a Puffs message was tapped (nav_chat_take_tap)
    EV_CAMERA_WAKE,      // a camera alert while plugged in: wake the screen for it (cam_alert.c)
    EV_HW_VOL,          // Messages' buttons as volume (hw_volume.h): arg HWVOL_EV_UP / DOWN / DONE / UNDO
    EV_REMIND,          // a reminder went off: wake the screen for it (remind.c)
} app_event_type_t;

typedef enum { REC_NOTE = 0, REC_AMBIENT = 1 } rec_kind_t;

typedef struct {
    app_event_type_t type;
    int arg;
} app_event_t;

// Post an event to the main loop. Safe from any task (not from ISRs).
void app_post(app_event_type_t type, int arg);
int64_t app_idle_ms(void);   // since the last press, tap, raise or ask
bool app_screen_awake(void); // full brightness, not dozing or dark
bool app_on_battery(void);   // not on USB power
bool app_alert_only(void);  // awake for a camera alert alone, untouched: nothing else opens or is made
bool app_screen_fading(void); // on its way to the time
bool app_screen_dark(void);  // the screen's off: nothing to draw
// Wait for the next event. Returns false on timeout.
bool app_get_event(app_event_t *ev, TickType_t wait);
