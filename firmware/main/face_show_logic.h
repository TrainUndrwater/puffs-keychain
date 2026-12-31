// "face <name>" / "face back" screen commands (nav_show, POST /api/show), without LVGL (host tests compile
// face_show_logic.c). A face shown on home to read its placement, never saved as the owner's choice: back to the
// saved face after FACE_SHOW_MS, at any touch, or with "face back" (26 Dec).
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define FACE_SHOW_MS 60000
typedef struct {
    bool on;
    char shown[24];      // the face shown (unsaved)
    long long at_ms;     // when
} face_show_t;

// A face's name on screen, from its card folder's: the first letter a capital, a dash as a space with a capital
// after it ("fishy-otter" -> "Fishy Otter"; folder names can't hold a space, sync.c safe_word). out: always ended.
void face_title(const char *dir, char *out, size_t n);

// The name a "face <name>" may show: a card folder's name (no '/', no '.', not empty, < 24), on the card in the
// sprites folder (hidden faces are moved out to sprites-retired), and not one of the retired pals.
enum { FACE_OK = 0, FACE_BAD_NAME, FACE_UNKNOWN, FACE_RETIRED };
int face_show_check(const char *name, bool present, bool retired);

// What the caller does next
enum { FACE_ACT_NONE = 0, FACE_ACT_BACK, FACE_ACT_END };   // BACK: show the saved face again (not saved either);
                                                           // END: the show is over, nothing to switch (it was replaced)
void face_show_begin(face_show_t *f, const char *name, long long now_ms);
// Each tick: current is the face playing now; idle_ms the time since the last touch.
int face_show_tick(face_show_t *f, const char *current, long long now_ms, long long idle_ms);
int face_show_back(face_show_t *f, const char *current);   // "face back"
