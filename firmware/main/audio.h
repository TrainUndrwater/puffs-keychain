// Microphone capture, voice detection, and WAV recording to microSD.
//
// Two tasks:
//   capture: reads the ES7210 mics in 20 ms frames, mixes to mono, measures
//            level, runs a simple voice detector, keeps a short pre-roll,
//            and decides when recordings start and stop.
//   writer:  drains audio to the SD card so a slow card never stalls the mics.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t audio_init(void);    // codecs; fails if the ES7210 doesn't answer
esp_err_t audio_start(void);   // starts the capture + writer tasks

void audio_note_toggle(void);        // BOOT button
void audio_set_ambient(bool on);     // always-on capture on/off
bool audio_ambient_enabled(void);

bool audio_note_active(void);
bool audio_ambient_active(void);     // an always-on segment is being written
uint32_t audio_session_ms(void);     // length of the current recording

float audio_level_dbfs(void);        // latest mono level, about -90..0
float audio_level_ch_dbfs(int ch);   // 0 = mic 1, 1 = mic 2 (self-test)
uint32_t audio_dropped_bytes(void);  // audio lost because the card was slow

void audio_beep(int freq_hz, int ms);   // short chirp on the speaker, if fitted
