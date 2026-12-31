// A weather turn's rules (weather_turn_logic.h). No LVGL or ESP-IDF: tests/host/test_no_rooms.py runs them on the Mac.
#include "weather_turn_logic.h"
#include "draw_logic.h"
#include <ctype.h>
#include <stddef.h>

// What makes your words a weather ask (owner's ask, 22 Dec: weather, rain, temperature, forecast, snow and the like)
static const char *const WEATHER_ASK_WORDS[] = {
    "weather", "rain", "temperature", "forecast", "snow", "umbrella", "sunny", "foggy", "storm", "degrees", "humid",
};

bool weather_turn_ask(const char *you)
{
    if (!you || draw_intent(you)) return false;   // asking for a picture of the weather: a drawing, no weather
    for (const char *p = you; *p; p++) {
        if (p > you && isalpha((unsigned char)p[-1])) continue;   // only where a word starts
        for (size_t i = 0; i < sizeof(WEATHER_ASK_WORDS) / sizeof(WEATHER_ASK_WORDS[0]); i++) {
            const char *w = WEATHER_ASK_WORDS[i];
            size_t k = 0;
            while (w[k] && p[k] && tolower((unsigned char)p[k]) == w[k]) k++;
            if (!w[k]) return true;
        }
    }
    return false;
}
