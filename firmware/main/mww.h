// "Hey Puffs": a microWakeWord model (trained on the Mac with
// tools/train_hey_puffs, see docs/BUILDING.md) run with TensorFlow Lite Micro.
// The model file lives on the card (puffs/wake/hey_puffs.tflite), not in git.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Loads the model and its settings (hey_puffs.json beside it); false if missing.
bool mww_load(const char *dir);
bool mww_ready(void);
// 16 kHz mono samples; true once the word is heard (then it starts over).
bool mww_feed(const int16_t *samples, size_t n);
void mww_reset(void);
float mww_cutoff(void);
int mww_last_peak(void);   // the highest averaged probability (0-255) since the last call

#ifdef __cplusplus
}
#endif
