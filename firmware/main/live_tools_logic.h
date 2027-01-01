// What GPT can ask Puffs for in a call it started by itself, the Mac off (22 Dec):
// the forecast and the speakers, and a list for the screen. In a call through the Mac, the Mac's own tools do both.
// The parts that need no hardware (tests/host/test_solo_tools.py). The events are draw(subject)'s (draw_logic.h).
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { LT_NONE, LT_WEATHER, LT_MUSIC, LT_DRAW, LT_MAC_ONLY, LT_TEXT, LT_PLACE, LT_VNOTE, LT_FASTMAIL, LT_NOTES, LT_MEMORY, LT_CAMNOTE, LT_FIRST, LT_REMIND, LT_ADD, LT_EDIT, LT_CLAUDE, LT_ALERT } lt_kind_t;   // LT_FASTMAIL: mailcal_logic.h's own names, never from lt_kind. LT_NOTES, LT_MEMORY, LT_ADD, LT_EDIT: mynotes.h. LT_CAMNOTE: house_notes.h. LT_FIRST: first_room.h. LT_REMIND: remind.h
lt_kind_t lt_kind(const char *name);   // a function tool's name: LT_WEATHER, LT_MUSIC, LT_TEXT, LT_PLACE, LT_VNOTE or LT_NONE

#define LT_CALL_ID_MAX 64
#define LT_TEXT_MAX    1000        // a result's words
#define LT_OUT_MAX     (2 * LT_TEXT_MAX + 256)
#define LT_LONG_MAX    2600        // ...of a tool that reads something out (lt_long): mail, the calendar
#define LT_LONG_OUT_MAX (2 * LT_LONG_MAX + 256)
#define lt_long(kind)  ((kind) == LT_FASTMAIL || (kind) == LT_NOTES || (kind) == LT_MEMORY || (kind) == LT_REMIND || (kind) == LT_ADD || (kind) == LT_EDIT)
// {"type":"response.item.create", ...function_call_output}. text: any words, escaped here. false: a call_id we won't echo
bool lt_output(char *out, size_t n, const char *call_id, const char *text);

// ---- the Mac lost mid-call (22 Dec). A call through the Mac
// asks it for lookups ("client delegation": an id and the talk so far, no tool name). With the Mac gone Puffs answers
// them itself: your last words pick one of its own tools, and anything else gets a short "the Mac isn't reachable".
// draw: draw_intent(words), from the caller (draw_logic.h)
typedef struct { lt_kind_t kind; char a[12], b[128], c[80]; int v; } lt_route_t;   // a, b, c, v: as the tools' args
lt_kind_t lt_route(const char *words, bool draw, lt_route_t *r);
// "never mind", "cancel that", "don't play it": music that waits for the call's end is let go (27 Dec). Only asked
// while one waits (music_later_waiting), so a plain "never mind" otherwise goes on as before
bool lt_cancels(const char *words);
// a plain yes (1) or no (-1) and nothing else, 0: neither. Only asked right after "Include the Den too?"
int lt_yes(const char *words);
// {"type":"session.commentary.append", "delegation_id", "content"}: a lookup's answer, as the Mac sends it
bool lt_commentary(char *out, size_t n, const char *delegation_id, const char *text);
#define LT_NO_MAC_TEXT \
    "The Mac isn't reachable right now, so mail, the calendar, notes, lists and the cameras have to wait until it's " \
    "back. Say that in a few words. Puffs still has the weather, the Sonos speakers and drawing, moving pictures too."
// reminders and timers are nowhere, not on the Mac either: never a promise for when it's back (31 Dec)
bool lt_reminder(const char *words);   // asks for one, or for the ones there are
#define LT_REMIND_RULE "Puffs sets reminders and timers itself: call reminder, and say one is set or cancelled only if its result says so. "
#define LT_NO_LOOKUP_TEXT \
    "The Mac isn't reachable right now, so that can't be looked up. Say that in a few words. Puffs still has the " \
    "weather, the Sonos speakers and drawing, moving pictures too."

#define LT_WEATHER_JSON \
    "{\"type\":\"function\",\"name\":\"weather\",\"description\":\"The weather now, the coming hours and the next days. It " \
    "also shows as a card in Messages. Use it for any weather question, not web search. Not when they ask for a drawing, " \
    "even of the weather: use draw then.\",\"parameters\":{\"type\":\"object\"," \
    "\"properties\":{\"place\":{\"type\":\"string\",\"description\":\"empty for home; else the town, and its state or country " \
    "in full if they said one: Paris, Texas\"}},\"required\":[\"place\"],\"additionalProperties\":false},\"strict\":true}"

#define LT_MUSIC_JSON \
    "{\"type\":\"function\",\"name\":\"music\",\"description\":\"The Sonos speakers at home. play with a query starts " \
    "something they played recently; without one it resumes. cancel: never mind the music that waits for the call's end. " \
    "include and leave_out only answer 'Include the ... too?' after a result had you ask it: yes is include, no is leave_out. volume needs value. now: what is playing, where, how loud.\"," \
    "\"parameters\":{\"type\":\"object\",\"properties\":{" \
    "\"action\":{\"type\":\"string\",\"enum\":[\"now\",\"play\",\"pause\",\"next\",\"previous\",\"louder\",\"quieter\",\"volume\",\"cancel\",\"include\",\"leave_out\"]}," \
    "\"room\":{\"type\":\"string\",\"description\":\"the rooms as they said them, one or more: Den; Den and Loft; upstairs; everywhere but the Den. A group by its name, never its rooms one by one. Puffs works out which speakers those are. Else empty\"}," \
    "\"query\":{\"type\":\"string\",\"description\":\"play: the playlist, album, song or station they named, else empty\"}," \
    "\"value\":{\"type\":\"integer\",\"description\":\"volume: 0 to 100; else 0\"}}," \
    "\"required\":[\"action\",\"room\",\"query\",\"value\"],\"additionalProperties\":false},\"strict\":true}"

// ...and its description with "Find any music" switched on (sonos_find.h)
#define LT_MUSIC_ANY \
    "The Sonos speakers at home. play with a query starts any music by name on them: a song, album, artist, playlist, " \
    "station, or a mood or kind of music (relaxing Christmas music); without one it resumes. Put everything they said " \
    "about the music in query, the artist and the music service too if named, and nothing else. Most music starts only once " \
    "the call is over: say so when the result does. cancel ('never mind', 'don't play it') drops music that still waits " \
    "for that, and changes nothing else; pause drops it too. " \
    "include and leave_out only answer 'Include the ... too?' after a result had you ask it: yes is include, no is leave_out. " \
    "volume needs value. now: what is playing, where, how loud."

// The Mac lost mid-call: the rest of the call uses these (session.update, live.c)
#define LT_CARRY_HINT \
    "The Mac isn't reachable now, so notes, lists, mail, the calendar and the cameras have to wait until it's back; " \
    "say so in a few words if they ask. " LT_REMIND_RULE "Puffs itself has the weather, the Sonos speakers and drawing, moving pictures too: call weather, " \
    "music and draw, and say only what their results say."
// a list for their screen (22 Dec: a recipe's ingredients and steps): the voice can't carry it, so the
// list goes to Messages as Puffs' message for that turn (nav_chat_live_text) and GPT says a short version
#define LT_SHOW_TEXT_JSON \
    "{\"type\":\"function\",\"name\":\"show_text\",\"description\":\"Show a list on their screen in Messages, as " \
    "Puffs' message: for an answer that is naturally a list or steps (a recipe, directions, a checklist). Short Markdown " \
    "only: '## Heading' lines, '- item' lines, '1. step' lines; no tables or links. Then say one or two sentences, never " \
    "the list.\",\"parameters\":{\"type\":\"object\",\"properties\":{\"markdown\":{\"type\":\"string\"}}," \
    "\"required\":[\"markdown\"],\"additionalProperties\":false},\"strict\":true}"
#define LT_SHOWN "It's on their screen. Say in a sentence or two that it's there; never read the list out."

// a place card (22 Dec; the Mac's version, with a plain card as fallback): with the Mac
// off it is the card without its map strip, made here (place_logic.h place_card_json): name, address, hours, chips
#define LT_SHOW_PLACE_JSON \
    "{\"type\":\"function\",\"name\":\"show_place\",\"description\":\"Show a place card in Messages: the name, " \
    "address and up to two short chips. Call it whenever your answer is about one specific place someone could go to (a " \
    "shop, restaurant, park, venue, landmark), with its name and its street address and city if you know them. Then " \
    "say one or two short sentences; don't read the address out.\",\"parameters\":{\"type\":\"object\",\"properties\":{" \
    "\"name\":{\"type\":\"string\"},\"address\":{\"type\":\"string\"}," \
    "\"hours\":{\"type\":\"string\",\"description\":\"opening hours in a few words, else empty\"}," \
    "\"chips\":{\"type\":\"array\",\"items\":{\"type\":\"string\"},\"description\":\"0 to 2 very short tags\"}}," \
    "\"required\":[\"name\",\"address\",\"hours\",\"chips\"],\"additionalProperties\":false},\"strict\":true}"
#define LT_PLACE_SHOWN "Its card comes up under your answer. Name the place in it, with your one reason; don't read out the address."

// a voice note: Puffs' own recorder, so it works with the Mac off too (vnotes_app.c vnotes_app_ask)
#define LT_VNOTE_JSON \
    "{\"type\":\"function\",\"name\":\"voice_note\",\"description\":\"Start recording a voice note or a meeting on " \
    "Puffs. Call it when they ask to take, start or record a voice note, voice memo or meeting. Not for reminders, and not " \
    "for questions about past notes.\",\"parameters\":{\"type\":\"object\",\"properties\":{},\"required\":[]," \
    "\"additionalProperties\":false},\"strict\":true}"
#define LT_VNOTE_SAID "Recording starts as soon as you stop talking. Say exactly: Recording. I'll write it up when you stop. Nothing more."

// Only with every talk Puffs' own way (live_kit.h live_own_on): what until then only the Mac's tools did in a talk
#define LT_CLAUDE_TOOL "use_claude"
#define LT_CLAUDE_JSON \
    "{\"type\":\"function\",\"name\":\"" LT_CLAUDE_TOOL "\",\"description\":\"Switch Puffs from OpenAI (GPT) to Anthropic (Claude), for " \
    "everything, from the next time they press talk. Only when they ask to switch to Anthropic or Claude, or to stop using OpenAI or " \
    "GPT.\",\"parameters\":{\"type\":\"object\",\"properties\":{},\"required\":[],\"additionalProperties\":false},\"strict\":true}"
#define LT_CLAUDE_SAID "Done: Claude answers from the next time they press talk."
#define LT_ALERT_TOOL "alert_done"
#define LT_ALERT_JSON \
    "{\"type\":\"function\",\"name\":\"" LT_ALERT_TOOL "\",\"description\":\"Take the alert this talk is about off their waiting list: " \
    "only when they say no to it, or that it's handled.\",\"parameters\":{\"type\":\"object\",\"properties\":{},\"required\":[]," \
    "\"additionalProperties\":false},\"strict\":true}"
#define LT_ALERT_SAID "Done: that alert is off their list. Say so in a few words."
#define LT_ALERT_NOT  "Nothing was changed: no alert to take off the list now."

#define LT_HINT \
    "The Mac can't be reached now, and notes, lists, mail, the calendar, contacts and camera videos need it. Only if they " \
    "ask for one of those, name it and say it has to wait until the Mac is back; never say it was saved, added, set or sent. " \
    LT_REMIND_RULE "Puffs itself has the weather and the Sonos speakers: call weather and music for those, and say " \
    "only what their results say. Never say something played or changed unless the result says so. Use a short list " \
    "only when the answer is naturally a list or steps (a recipe: ingredients, then numbered steps; directions; a " \
    "checklist): then call show_text with it, and say in a sentence or two that it's on their screen; never read the list " \
    "out. For ordinary back-and-forth, answer in plain sentences and don't call it. When you name a specific place " \
    "someone could go to, call show_place with its name and address. " \
    "Your answer is said aloud: 40 words at most. Normally end it with one specific thought of your own: the thing by name and " \
    "one short reason you confirmed; none after a quick command, thanks or goodnight, or when they're sad. A place is always a " \
    "real one you were given or found by web search (a town or ZIP code only, never an address, a name or an event), right for " \
    "who is going and open then; with none, leave going out until they ask. If they go with a place you named, don't search again."
