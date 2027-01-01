// voice_clip.h: the chosen GPT voice's short clips, kept on the card as the Mac hands them over (31 Dec): its "say that
// again?" lines and its hello. One file each, with its words and a checksum; at most VC_LINES + 1 a voice, VC_MAX_BYTES each
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "live_logic.h"
#define VC_LINES 12                       // as many as the Mac makes (puffs_live.AGAIN_N)
#define VC_ALL   ((1u << VC_LINES) - 1)
#define VC_HELLO VC_LINES                 // the hello's number
#define VC_MAX_BYTES (16000 * 2 * LIVE_AGAIN_MAX_MS / 1000)
#define VC_WORDS 160
uint32_t voice_clip_mask(const char *voice);                                  // the lines there, a bit each. Reads the card, as load does: never on the LVGL task
int voice_clip_choose(uint32_t have, int last, int before, uint32_t rnd);     // one of them, not the last two unless that's all; -1: none
int voice_clip_load(const char *voice, int num, char *words, int wcap, int16_t **pcm);   // samples (the caller frees), 0: none. pcm NULL: its words alone
void voice_clip_keep(const char *voice, int num, const char *words, const int16_t *pcm, int n);   // copied; on the card once nothing goes on
void voice_clip_tick(void);                                                   // the main loop
