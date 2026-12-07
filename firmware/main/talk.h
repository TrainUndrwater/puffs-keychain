// Milestone 5: ask Claude out loud.
//
// The question audio (from audio_ptt_*) is POSTed as a WAV to the Mac
// bridge (companion/puffs_bridge.py). The bridge transcribes it, asks
// Claude, turns the answer into speech, and streams a WAV back, which is
// played on the speaker as it arrives.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Starts a background request. Posts EV_TALK_SPEAKING when the reply
// starts playing and EV_TALK_DONE (arg 1 ok / 0 failed) at the end.
bool talk_ask(const int16_t *samples, size_t n);
bool talk_busy(void);
const char *talk_last_error(void);
// Short text to show after an answer (e.g. the weather). Empty if none.
const char *talk_show_text(void);
