#pragma once
// The drawer's own order and its wiggle frames (owner, 22 Dec 6:50 PM: "a hold-wiggling-move app within the app
// drawer? similar to ios?"; 6:51 PM: "when it takes, trigger a music down haptic"). Maths only, no LVGL: nav.c
// moves the icons, tests/host/test_drawer_edit.py checks this.
#include <stddef.h>
#include <stdint.h>

#define DE_MAX        12     // apps in the drawer at most
#define DE_COLS       3
// An app's unit (icon and name as one picture) and its wiggle, after Apple's (coordinator's research, 22 Dec 8:49 PM:
// owner "The wiggle is SUPER janky. Research apples wiggle curve then apply here"): a sine swing of ±3° (Apple's is
// about ±2°; the owner asked for more), 130 ms each way, no bob (22 Dec 10:27 PM: it read as up and down), each unit at
// its own random phase. Up to 9 tilts, all on the one canvas at scale 1 (nothing grows or shrinks); fewer when PSRAM
// is short (7, 5, 3: never live).
#define DE_UNIT_W     136
#define DE_UNIT_H     152
#define DE_UNIT_ICON_Y 6     // the icon's top in its unit
#define DE_SWING_DEG  3.0f
#define DE_HALF_MS    130
#define DE_SWAY_PX    2      // without memory for tilts: the unit sways side to side this far (never up and down)
#define DE_LEVELS_MAX 9
#define DE_LIFT       1.15f  // the held unit, lifted once it moves: made once at this size
#define DE_LIFT_W     157    // DE_UNIT_W x DE_LIFT
#define DE_LIFT_H     175
#define DE_TICK_MS    10
#define DE_PSRAM_KEEP (512 * 1024)    // PSRAM left free after the tilted pictures
#define DE_DRAG_PX    6      // in edit mode a press lifts its icon once the finger has gone this far

// The saved order ("drawer_order": tile ids, comma separated) read against the apps there are now (`known`, in
// their default order): saved ones first, in their order, unknown and repeated ids dropped; apps not in it (new
// ones) at the end. Returns how many went into order (= nknown).
int de_order_parse(const char *saved, const int8_t *known, int nknown, int8_t *order);
void de_order_format(const int8_t *order, int n, char *out, size_t size);
// One icon from slot `from` to slot `to`, the ones between shifting one place (iOS)
void de_order_move(int8_t *order, int n, int from, int to);
int de_order_find(const int8_t *order, int n, int8_t id);
// The slot under a point on the page: columns at x0 + c * dx, rows at y0 + r * dy; clamped to 0..n-1
// the icon's middle x for a slot of n (a part-filled last row centred), and the slot under a point
int de_slot_x(int slot, int n, int x0, int dx);
int de_slot_at(int x, int y, int n, int x0, int dx, int y0, int dy);
// The swing's angle, and the side-to-side sway (px, only when no tilt fits), ms into the wiggle at a unit's phase
float de_angle(uint32_t ms, uint32_t phase);
int de_sway(uint32_t ms, uint32_t phase);
// The tilts made for `levels` (odd, 1..9): level k's angle, and the level nearest an angle
float de_level_deg(int k, int levels);
int de_level(float deg, int levels);
// How many tilts each of n units gets in `bytes` of PSRAM, frame bytes each (its upright one counted): 9, 7, 5, 3 or 1
int de_levels_for(size_t bytes, int n, size_t frame);
// The order tilts are made in (the far ones first, then halfway): the i-th level to make, -1 past the end
int de_make_order(int i, int levels);

// An RGB565A8 picture (sw x sh, packed: the colours then the alphas) turned by deg about its middle and scaled,
// into a dw x dh one (same layout), bilinear, colours weighted by alpha (no dark fringe)
void de_rotate565a8(const uint8_t *src, int sw, int sh, uint8_t *dst, int dw, int dh, float deg, float scale);
