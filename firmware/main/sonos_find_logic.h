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
// For the log only (27 Dec 5:00 PM: Sonos said done, the speaker had nothing loaded): which tool ran, how long its own
// words were (-1: none) and whether they sound like trouble. Never the words themselves: they name the music
int sf_said(const char *answer, size_t n, const char *approval, char *tool, size_t tn, bool *trouble);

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
