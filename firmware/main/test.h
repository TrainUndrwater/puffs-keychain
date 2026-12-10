// Test hooks for automated tests from the Mac (CONFIG_PUFFS_TEST_HOOKS). See test.c.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"

#if CONFIG_PUFFS_TEST_HOOKS
#define TEST_PCM_MAX (16000 * 30)   // 30 s of injected audio at most

typedef struct {   // what main's loop is doing, copied every pass
    int talk, screen, mood;
    bool arc, mic_recording, home_listening, chat_listening, followup;
    int voice_run_ms, asks, loop_ms_max;
} test_main_t;
extern test_main_t g_test_main;

bool test_boot_down(void);
void test_audio_frame(int16_t *in, int frames, int channels);   // capture: replace the mics
int16_t *test_pcm_buffer(void);   // fill it, then test_pcm_start
void test_pcm_start(size_t samples);
bool test_pcm_load(const int16_t *pcm, size_t n);
void test_note_chime(int kind);   // 0 end, 1 start, 2 error cue
bool test_command(const char *cmd, char *reply, size_t reply_n);
char *test_state_json(void);      // free() it
#else
static inline bool test_boot_down(void) { return false; }
static inline void test_note_chime(int kind) { (void)kind; }
#endif
