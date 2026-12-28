// sheet_hold_logic.h: Messages quiet (27 Dec evening). Messages' real-use fps fell (close 33.9 -> 20.0 fps at 124 us a
// row, glide 25.6 -> 17.2 at 143, the call screen 34.5 -> 21.5) on the same moved area; quiet tests close at 37.7 fps,
// 77 us a row. Every slow one ran beside other work: a call, the home face reloading or decoding from the card, Music
// opening. So while a sheet (Messages, the drawer) is moving or over home, nothing else competes:
//  - the home face holds its last frame outright (SPRITES_HOLD_SHEET): no card read, unpack or swap, not even the
//    one-off frames an ordinary hold lets through (a new face's first frame, home's frame back after the Faces guest).
//    Only a rebuild after a lend still shows its one frame (the buffers are new: home must never show them unfilled).
//    Bounded: SHEET_HOLD_MAX_US after its last set (each sheet step, scroll or glide sets it again) it lapses to the
//    ordinary hold, so a stuck bit can never keep a chosen face off for good.
//  - the glass keeps its last blur and takes no capture while Messages moves (ui_frost_motion); one re-blur after.
//  - no TE hold while Messages is up (it's for home's face frames; board.c).
// No LVGL, no IDF: host tests run it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SHEET_HOLD_MAX_US 20000000LL   // 20 s since the last set

// the sheet hold is in force: its bit, set within the bound
static inline bool sheet_hold_on(bool bit, int64_t since_us, int64_t now_us)
{
    return bit && since_us > 0 && now_us - since_us <= SHEET_HOLD_MAX_US;
}

// The sheet hold keeps back a one-off frame the ordinary hold would let through (sprites.c: checked just before it)
static inline bool sheet_defers_one_off(bool held, bool sheet, bool rebuilt_show, bool own_back, bool face_new, bool face_pending)
{
    return held && sheet && !rebuilt_show && (own_back || face_new || face_pending);
}
// The home player holds this pass (held: any hold or a pause). An ordinary hold lets the one-off frames through (a
// new face, home's own frame back after the guest, a rebuild); the sheet hold lets only the rebuild through.
static inline bool sheet_player_holds(bool held, bool sheet, bool rebuilt_show, bool own_back, bool face_new, bool face_pending)
{
    if (!held) return false;
    if (rebuilt_show) return false;
    if (sheet) return true;
    return !own_back && !face_new && !face_pending;
}

// One line per Messages motion: "messages <open|close|glide|scroll>: face held y/n, glass reused y/n, area kpx/fr".
// Face held: no home frame was shown during it. Glass reused: no blur ran during it.
static inline char sheet_yn(bool b) { return b ? 'y' : 'n'; }
static inline bool sheet_face_held(uint32_t frames0, uint32_t frames1) { return frames0 == frames1; }
static inline int sheet_kpx_fr(int64_t px, int frames) { return frames > 0 ? (int)(px / frames / 1000) : 0; }
