// The copy of the Puffs notes on the memory card, and finding the right ones for a question with the Mac off (29 Dec). The parts that need no hardware (tests/host/test_mynotes.py); the packs
// and their format are companion/puffs_mynotes.py's.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MN_PACKS     32
#define MN_NAME      24                    // a pack's name: its IV in hex
#define MN_TAG       16
#define MN_PACK_MAX  (64 * 1024)           // one pack's notes; its file has the tag after them
#define MN_NOTES_MAX 1000
#define MN_TERMS     8
#define MN_BEST      4                     // notes in an answer
#define MN_TEXT_MAX  2400                  // the answer's words
#define MN_STAMP_MAX 16

// ---- files: "<number, 2 digits>-<name>"; anything else in the folder isn't a pack
bool mn_file_name(char *out, size_t n, int pack, const char *name);
int  mn_file_read(const char *file, char name[MN_NAME + 1]);   // its number, -1: not a pack's
bool mn_stamp_ok(const char *stamp);       // lowercase hex, up to MN_STAMP_MAX - 1
bool mn_name_ok(const char *name);
void mn_iv(const char *name, uint8_t iv[MN_NAME / 2]);   // of an mn_name_ok name

// ---- a question's words
typedef struct { char t[MN_TERMS][24]; int n; } mn_terms_t;
void mn_terms(mn_terms_t *q, const char *query);   // small letters, the little words left out; n 0: "the newest"
// "what's on my shopping list", with the Mac lost mid-call: a question the notes may answer. Not adding or changing one
bool mn_wants(const char *words);

// the words that say notes and lists wait for the Mac (live_tools_logic.h, puffs_live.SOLO), without them; before or after mc_unsay
void mn_unsay(char *s);
// what GPT is told about the tool
#define MN_TOOL_JSON \
    "{\"type\":\"function\",\"name\":\"notes\",\"description\":\"Search the person's own notes and lists: voice notes, meeting " \
    "notes, to-dos, shopping lists, what they asked to be remembered. Use it for any question about their own life, people, plans " \
    "or past notes, before the web. Or add to one, only when they ask: add has the things, to says where, query is empty. notes_change " \
    "changes or takes off a line.\",\"parameters\":{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\"," \
    "\"description\":\"two to five telling words, names first; empty for their newest notes\"},\"add\":{\"type\":\"array\",\"items\":{" \
    "\"type\":\"string\"},\"description\":\"in their words; else empty\"},\"to\":{\"type\":\"string\",\"description\":\"as they said it: " \
    "shopping list; note about the garden; else empty\"}},\"required\":[\"query\",\"add\",\"to\"]," \
    "\"additionalProperties\":false},\"strict\":true}"
#define MN_EDIT_TOOL "notes_change"
#define MN_EDIT_JSON \
    "{\"type\":\"function\",\"name\":\"" MN_EDIT_TOOL "\",\"description\":\"Change one line of their lists or notes, or take one off (also: tick off, " \
    "cross off), only when they ask. Use notes first if you don't know the line. remove: the first call has an empty code; it changes nothing and says " \
    "which line, with a code. Ask them, and call again with that code only after their own yes. put_back: undo that, put it back.\"," \
    "\"parameters\":{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"change\",\"remove\",\"put_back\"]}," \
    "\"to\":{\"type\":\"string\",\"description\":\"which list or note, as they said it\"}," \
    "\"line\":{\"type\":\"string\",\"description\":\"the line as it is there now; put_back: words of it, empty for what was just done\"}," \
    "\"new\":{\"type\":\"string\",\"description\":\"change: the whole line as it should be; else empty\"}," \
    "\"code\":{\"type\":\"string\",\"description\":\"remove, the second time; else empty\"}}," \
    "\"required\":[\"action\",\"to\",\"line\",\"new\",\"code\"],\"additionalProperties\":false},\"strict\":true}"
#define MN_HINT \
    " Puffs has a copy of their notes and lists: call notes to look in them or add to one, notes_change to change a line or take one off; " \
    "it's done only if the result says so. Nothing comes off before they've said yes to that line."
#define MN_STYLE " Their notes and lists can be read, added to and changed in this call: your backend does it. Before a line comes off " \
    "it has you ask them: ask, and wait for their yes. " \
    "It also remembers or forgets something when they ask; never say it did unless it says so."

// ---- a pack's notes. at: where to look, moved past the note. false: no more
typedef struct { const char *path, *text; int path_n, text_n; long long changed; } mn_note_t;
bool mn_next(const char *pack, size_t n, size_t *at, mn_note_t *note);

typedef struct { uint8_t pack, count[MN_TERMS], in_path; uint32_t at; long long changed; } mn_seen_t;
void mn_look(const mn_terms_t *q, const mn_note_t *note, mn_seen_t *seen);   // counts each word (to 5)
// the best for q into best (indexes, best first), as the Mac ranks them (puffs_tools.py NoteIndex): rarer words count
// more, one in the note's name more still, then the newest. How many
int  mn_best(const mn_terms_t *q, const mn_seen_t *seen, int n, int best[MN_BEST]);

// one note's part of the answer, onto out at k: its name, its day, and the lines that match with their neighbours (a
// short note whole). Where out ends now; whole letters, never past n
size_t mn_snippet(const mn_terms_t *q, const mn_note_t *note, char *out, size_t k, size_t n);
// What was added here and the Mac hasn't yet (remember_logic.h rm_added), on top of the note it is for (31 Dec)
bool mn_same(const mn_note_t *a, const mn_note_t *b);                        // by its path
void mn_look_more(const mn_terms_t *q, const mn_note_t *more, mn_seen_t *seen);   // its words count as the note's
size_t mn_more(const mn_note_t *more, char *out, size_t k, size_t n);        // after the note's own snippet
// how old the copy is, in words; 0 or less: "unknown"
void mn_age(char *out, size_t n, long long seconds);
// Why a copy from the Mac stopped before it was whole, and in words for the log
typedef enum { MN_SILENT, MN_SAID_NO, MN_CUT, MN_NOT_TAKEN, MN_BAD_LIST, MN_NO_MEMORY, MN_IN_USE } mn_stop_t;
const char *mn_stop_words(mn_stop_t s);
