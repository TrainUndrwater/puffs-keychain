// Any music by name, from Puffs itself
// The parts that need no hardware (tests/host/test_sonos_find.py); sonos_find.c does the network.
//
// Two requests to OpenAI with Sonos' own MCP server attached. In the first every tool needs approval, so nothing runs:
// OpenAI fetches Sonos' tools as they are now, and proposes one call. sf_vet checks that call against those
// definitions here, on Puffs. Only then does the second request approve that one call.
// No tool name is written down anywhere: Sonos' terms (MCP addendum 4.3 and 7) want them looked up each time.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define SF_MODEL     "gpt-6-luna"                    // the small one, as house_notes_logic.h
#define SF_SERVER    "https://mcp.ws.sonos.com/mcp"
#define SF_TOKEN_URL "https://mcp.ws.sonos.com/mcp-oauth/token"
#define SF_ID_MAX      32
#define SF_CLIENT_MAX  256
#define SF_REFRESH_MAX 2048
#define SF_ACCESS_MAX  4096
#define SF_KEEP_MAX    (SF_ID_MAX + SF_CLIENT_MAX + SF_REFRESH_MAX + 4)   // one NVS string (its limit is 4000)
#define SF_GROUP_MAX   64
#define SF_APPROVAL_MAX 128

// ---- JSON read in place: Sonos' ~34 tool definitions are thousands of small cJSON blocks, which a call would take
// from internal RAM (live.c SMALL_IN_CALL)
typedef struct { const char *p, *e; } js_t;          // one value's text, [p, e)
js_t js_of(const char *s, size_t n);                 // the value at the start of s; p NULL: not whole
js_t js_get(js_t obj, const char *key);              // a member's value; p NULL: none
bool js_next(js_t arr, js_t *it);                    // it->p NULL first; false: no more
bool js_is(js_t v, const char *word);                // the string "word"
bool js_str(js_t v, char *out, size_t n);            // a string, its escapes undone; false: not one, or too long
// spaces between values dropped as the answer comes in (OpenAI indents it). Returns the bytes left
typedef struct { bool str, esc; } js_pack_t;
size_t js_pack(js_pack_t *k, char *b, size_t n);

// ---- the requests
bool sf_ask_body(char *out, size_t n, const char *query, const char *group, const char *token);
// Both say so when the words name no station (30 Dec, "relaxing piano": a station was picked, and a second search took 5 to 7 s). Did it
// pick one all the same? It goes: the words may be a station's own name
bool sf_word(const char *s, const char *word);         // that whole word is in it, big letters or small
bool sf_station_unasked(const char *answer, size_t n, const char *query);
// The second one, around the first answer's own "output" (sent from where it is, not copied): head, inside, tail
bool sf_go_body(char *head, size_t hn, char *tail, size_t tn, const char *query, const char *group, const char *token, const char *approval);

typedef enum {
    SF_OK,          // approval: what to approve
    SF_BAD,         // not an answer
    SF_NO_TOOLS,    // Sonos didn't give its tools (signed out, or down)
    SF_NO_PICK,     // nothing was proposed
    SF_REFUSED,     // something else than starting music in this group: never approved
} sf_vet_t;
sf_vet_t sf_vet(const char *answer, size_t n, const char *group, char *approval, size_t an, js_t *output);
typedef enum { SF_RAN, SF_FAILED, SF_UNSURE } sf_ran_t;
sf_ran_t sf_ran(const char *answer, size_t n, const char *approval);
// For the log only (27 Dec: Sonos said done, the speaker had nothing loaded): which tool ran, how long its own
// words were (-1: none) and whether they sound like trouble. Never the words themselves: they name the music
int sf_said(const char *answer, size_t n, const char *approval, char *tool, size_t tn, bool *trouble);
// What was sent and what came back, without the music: the arguments' names (a switch with its value), the music service
// Sonos named, and how long the title was. "group_id, playlist, shuffle=false; on Apple Music, a title of 11 B"
// The title Sonos says it started, and any other name, as a number: letters and digits only, small. 0: none
unsigned sf_name(const char *s, size_t n);
unsigned sf_title(const char *answer, size_t n, const char *approval);
void sf_shape(const char *answer, size_t n, const char *approval, char *out, size_t on);

// ---- did an order change anything? (29 Dec: Sonos said it played, the leader was silent for 17 s, then stood there with its
// old queue; the next order to the same group worked at once.) One reading of the group's leader, whole or not ok
typedef struct { bool ok; char state[20], group[SF_GROUP_MAX], lead[40], uri[160], pos[16]; unsigned update; int songs, track; bool error; } sf_mark_t;   // error: its transport reports one
#define SF_AGAIN_MS 60000   // a second order only this soon after the first
#define SF_UNSURE_MS 15000  // no answer to the order at all (Wi-Fi went): once more only after this long with nothing new on the leader
#define SF_PRESS_MS  3000   // the music went in and the leader stands still: Play is sent to it this long after the order
bool sf_failed(const sf_mark_t *was, const sf_mark_t *is);   // the leader says itself that it couldn't play it: nothing to wait for
// NULL: the same order may go out once more. Else why not. started: Sonos said it had; other: a press, a call or another ask since
// Does the leader play, and something else than before the order? Its old music going on, or its next song, isn't that
bool sf_new_music(const sf_mark_t *was, const sf_mark_t *is);
// The new music is loaded, and twice in a row (seen, is) the leader stood still with it: one Play is due
bool sf_press_play(const sf_mark_t *was, const sf_mark_t *seen, const sf_mark_t *is, long long age_ms);
const char *sf_again_no(const sf_mark_t *was, const sf_mark_t *is, bool started, bool other, long long age_ms);

// ---- the sign-in: "id\nclient\nrefresh", one NVS string, so a power cut leaves the old one or the new one whole
typedef struct { char id[SF_ID_MAX + 1], client[SF_CLIENT_MAX + 1], refresh[SF_REFRESH_MAX + 1]; } sf_keep_t;
bool sf_keep_read(sf_keep_t *k, const char *line);
bool sf_keep_line(char *out, size_t n, const sf_keep_t *k);
bool sf_keep_json(sf_keep_t *k, const char *json, size_t n);        // {"id","client_id","refresh_token"}, from the Mac
bool sf_refresh_form(char *out, size_t n, const sf_keep_t *k);
// Sonos' answer to it. *turned: it gave a new refresh token, now in k. false: no pass in it (k unchanged)
bool sf_token(const char *json, size_t n, sf_keep_t *k, char *access, size_t an, int *secs, bool *turned);

// Is this Recent entry surely what they named? Every telling word both ways ("harbor" isn't "Harbor Jazz Night")
bool sf_same(const char *query, const char *title);
