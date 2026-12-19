// The Watch home screen's rules, with no LVGL (host tests compile this file):
// the Smart Stack's order, the clock and date words, and when a drag flips a card.
// (owner approved the Watch home screen, 18 Dec 2026 8:37 PM: "Build it")
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { HW_CARD_ALERT = 0, HW_CARD_UPNEXT, HW_CARD_WEATHER, HW_CARD_MUSIC } hw_kind_t;
typedef struct { uint8_t kind; int8_t alert; } hw_ref_t;   // alert: index into the alerts given (else -1)

#define HW_MAX_ALERTS 6                     // the newest six alerts; the rest wait in Watching
#define HW_MAX_CARDS  (HW_MAX_ALERTS + 3)
#define HW_FLIP_PX    24                    // a drag past this flips a card (the playground's rule)
#define HW_CARD_PX    118                   // the card's height: a drag this long is a whole flip

// The stack, top first: unread alerts newest first (by `at`, the Mac's time; else by age),
// then Up next, Weather, Now playing. Returns how many cards went into out.
int hw_stack_order(const int64_t *alert_at, const int *alert_age_min, int n_alerts,
                   bool upnext, bool weather, bool music, hw_ref_t *out, int max);
// "9:05", "12:59": 12-hour, no AM/PM, no leading zero
void hw_clock_text(int hour24, int min, char *buf, size_t n);
// "SAT\nDEC\n19" (tm_wday 0 = Sunday, tm_mon 0 = January)
void hw_date_text(int wday, int mon, int mday, char *buf, size_t n);
// On letting go after a drag of dy px (up is negative) at v px/ms: +1 the next card, -1 the
// previous one, 0 stay. Never past either end of n cards.
int hw_flip(int dy, float v_px_ms, int idx, int n);
// How far through a flip a drag of dy px is (0..1); past either end it only gives a little.
float hw_drag_t(int dy, int idx, int n);
