// panel_logic.h: the books for the app panels on home (no LVGL: host tests run it). One app is open; while it slides
// in, the one it slid over stays up under it, then hides. Every way an app opens, lands, leaves or is taken over by the
// drawer goes through here, so no panel is ever left showing with nothing that owns it (owner, 22 Dec 10:23 AM: Cameras
// stayed on screen under home's buttons once the app over it was pulled away before it landed, and no pull took it).
// Panels are nav.c's objects; here they're only pointers.
#pragma once
#include <stdbool.h>

typedef struct {
    void *open;    // the open app, or NULL on home
    void *under;   // the app it is sliding in over, or NULL
} pl_t;

// An app slides in over whatever is open. Returns one to hide at once, or NULL: an app still left under the open one
// (it never landed), now under two.
void *pl_go(pl_t *s, void *t);
// Home: the open app leaves. Returns the one under it to hide at once (the app over it never landed), or NULL.
void *pl_leave(pl_t *s);
// The open app has slid in: returns the one under it to hide, or NULL.
void *pl_landed(pl_t *s);
// t (the drawer, up) is the open panel now, at once: *a and *b are what to hide (the app it covered and the one under that).
void pl_take(pl_t *s, void *t, void **a, void **b);
// Haptics slides over Settings and back sideways: t opens, the other one stays up under it till the slide ends.
void pl_swap(pl_t *s, void *t);
// May p show? The open one; the one under it while the open one still moves; or one sliding away on its own.
bool pl_may_show(const pl_t *s, const void *p, bool open_moving, bool p_moving);
// Home's own buttons (mic, Sonos) show only on home itself, settled: no app open or under one, none still showing, no
// sheet open or moving, home the active screen, nothing full screen over it.
bool pl_home_settled(const pl_t *s, bool any_showing, bool sheet_open, bool sheet_moving, bool home_active, bool covered);
