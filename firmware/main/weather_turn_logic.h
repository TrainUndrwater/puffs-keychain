// A weather turn in Messages: the card shows alone, with no text bubble, and Puffs' first words wait a moment when
// your words look like a weather ask. No LVGL or ESP-IDF, so it runs on the Mac (tests/host/test_no_rooms.py).
// (Moved here from the weather rooms' logic when the sky backgrounds and fog went: owner, 22 Dec 12:00 PM.)
#pragma once
#include <stdbool.h>

// Your words look like a weather ask (they name the weather): Puffs' first words are held back a moment (nav.c
// CHAT_WEATHER_HOLD_MS) so a weather card arriving just after them shows alone, with no flash of text before it.
// The words, one list: WEATHER_ASK_WORDS in weather_turn_logic.c. Whole words or their start ("raining",
// "forecasts"). A drawing ask (draw_intent) is never a weather ask.
bool weather_turn_ask(const char *you);
