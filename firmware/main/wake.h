// Wake word: say "Hey Puffs" (our own model) or "Hey Muse" (Espressif's) instead
// of holding BOOT. Runs Espressif's WakeNet on the chip itself, so nothing
// leaves the device until the word is heard; then it's a normal quick ask.
//
// The word is picked in menuconfig under ESP Speech Recognition > Load
// Multiple Wake Words (see config/m6-wake.cfg). Up to 5 can be loaded.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t wake_start(void);       // loads the model from the "model" partition
bool wake_available(void);        // model loaded
void wake_arm(bool on);           // listen for the word (off while busy or on battery)
bool wake_enabled(void);          // a wake word is chosen (not off)
int wake_choice(void);            // Settings > Sound > Wake word: 0 off, 1 Hey Muse, 2 Hey Puffs
void wake_set_choice(int c);
bool wake_puffs_available(void);  // the Hey Puffs model is on the card
const char *wake_word(void);      // e.g. "Hi,Jolly", "" if none
// Audio frames from the capture task (16 kHz mono). Never blocks.
void wake_feed(const int16_t *samples, size_t n);
