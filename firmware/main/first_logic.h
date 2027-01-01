// The room music always starts in first (first_room.h): the parts that need no hardware (tests/host/test_first_room.py)
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define FR_NAME_MAX  46            // bytes, as Sonos has it
#define FR_NAMES_MAX 704           // every room Puffs knows, "Den|Loft"
bool fr_name_ok(const char *name); // 1 to FR_NAME_MAX bytes, no "|", no line break
// name's room among names ("Den|Loft"), in Sonos' spelling; upper and lower case, a leading "the" and a curly apostrophe don't matter
bool fr_find(const char *names, const char *name, char *out, size_t n);
int  fr_retry_ms(int fails);       // a save that failed that often: the next try

// A lookup's words while Puffs carries a call on (live_tools_delegate): 's' "always start music in the den", 'n' "no fixed room",
// 'w' "which room does it start in", 0: none of these ("start music in the den" plays). room: as said; with 'n' the one
// they don't want ("don't always start music in the den"), or ""
char fr_route(const char *words, char *room, size_t n);

#define FR_TOOL "first_room"
#define FR_TOOL_JSON \
    "{\"type\":\"function\",\"name\":\"" FR_TOOL "\",\"description\":\"The setting for which room music always starts in first. set: 'always start " \
    "music in the den'. none: 'no fixed room'. which: 'which room does it start in'. It plays nothing; 'start music in the den' is music.\"," \
    "\"parameters\":{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"set\",\"none\",\"which\"]}," \
    "\"room\":{\"type\":\"string\",\"description\":\"set: the one room. none: the room they named, if any. Else empty\"}},\"required\":[\"action\",\"room\"]," \
    "\"additionalProperties\":false},\"strict\":true}"
