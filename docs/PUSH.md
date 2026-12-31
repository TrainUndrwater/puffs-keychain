# The push

**A push, never a long press** (30 Dec).
A finger may rest one second or seven: nothing opens, nothing buzzes, no tap follows. It opens when the finger pushes, whenever that is.

One way to press harder on Puffs, the same on every screen: home (the faces), Practice in Force, Gallery (a drawing as a card with Delete, `gallery_menu.h`), and Speakers (take over a room that isn't in the music).
New screens use this one and nothing of their own.

## What it feels like

1. A finger rests, still, for about a quarter of a second. (It may also land hard: that counts from 0.3 s.)
2. It pushes. One firm buzz, "Silent on" as edited in Haptics, at the moment it's taken, and the screen answers.
3. The finger lifts. Nothing more happens: no tap underneath.

A tap, a scroll or a swipe is never held up or changed. A finger that only rests is nothing: what gave under it eases back. After 8 s
of rest the chip goes back to its normal work and that touch can't push any more. Only "Push to switch" off in Settings > Display brings
a plain hold of half a second in its place. Near the edge, or while Puffs is being carried, nothing is looked for.

A push never deletes or changes anything by itself. It offers; a second tap decides.

## How a push is told

The touch chip's own signal (`touch_sig.c`), not the size of the touch. Two rules, either is enough:

- after a rest of any length, the signal climbs and the finger's middle shifts with it, both within the last moments (0.4 s and 0.2 s).
  Nothing is measured from the landing, so a slow creep never adds up to a push;
- within 0.3 s of the chip's first reading, the signal is as high as a firm finger's (2400; a light one rests at 1350 to 1700). A firm finger
  that only stays pops too, but not one that moves (5 px in the last 0.15 s): it is a hard press (30 Dec).

Their three numbers are learned on the Mac from marked presses (`companion/puffs_forcefit.py`), and Puffs takes new ones without
an install. A press nobody marked is kept and never moves them. The rule before is one step back: `tools/puffs_force_rule.py back`.

## Using it

```c
static bool pushed(lv_obj_t *o, int how) { ...; return true; }   // it popped: open what's ready (false: nothing opened, it eases back)
static void gives(lv_obj_t *o, float size) { ... }                // draw it this large, 1 = as it was, from a picture you already have
static const press_kind_t MY_PUSH = { .then = pushed, .most = PRESS_MOST_TILE, .give = gives };
press_force_arm(tile, &MY_PUSH);                                  // as the thing is made
```

A new screen says only that, and joins everything else. `.most`, how small it gets under a firm finger: `PRESS_MOST` for a face or a whole picture, `PRESS_MOST_TILE` for a small thing.
If the pop needs something made, `.ready(o, true)` comes as the finger rests, before anything moves, and `.ready(o, false)` when it's over.
`.no` says why a push would open nothing now (then nothing gives either). What popped goes on with `press_force_spring`.
A test (`test_push_motion.py`, run before every install) fails if a screen has its own numbers, its own hold timer or its own pop.

`press_force.c` does the rest: when a finger counts as resting, the buzz, the lift that does nothing. `pushed` runs in LVGL's task, so
it only shows what's ready. A screen whose own code follows the finger (home) calls `press_force_touch()` as it lands and `press_force_left()`
when it moves or lifts. Practice, which has the chip to itself, calls `press_force_practice()` each tick.

## The pop, and what counts as a push here

- One buzz a push, from `press_force.c` alone. Which one: Force > Feel (Double, Hard, Down + up, Tick + hard; `ui_micro_pop`).
- One rule for home, the Gallery and Practice (`tr_push`, `touch_sig_logic.h`). A pop on a finger that only rests is worse than a push that
  has to be made again. A rest that ended with nothing is kept without a label; if the same place is pressed again within 2 s and
  that one pops, the first counts as a missed push, weakly (`puffs_forcefit.missed`).
- The log: `pop: ... told to seen, motor, first frame` after each push; `press: ...` how far each touch got.

## How it moves (29 Dec)

- It follows the finger (30 Dec): from the chip's first reading on, a light finger presses the thing in to 0.98, a firm one to 0.88, as hard as it presses in between. A light finger that then pushes is shown how close it is to the pop. No waiting, no steps, no buzz (`push_motion.h`, one motion for all of it). Never for a tap or a swipe; if it drags, or lets go, it springs back.
- A thin light ring, the switcher's own, comes in round the face with the first few steps, so it's seen on black.
- Then the pop: a spring from where it is, a little too far once, with the buzz.
- The same on home, in the Gallery, on a speaker's tile (which grew under the finger, and goes back in) and on Practice's ring.
- One ready picture is drawn smaller; nothing is made while it moves. No picture: nothing gives, the push still works.
- A tile in the Gallery, which is little, goes to 0.82. A drawing open full screen goes to 0.88, as a face does.
- A test's push: `press` (light, then it pops) or `press firm` (hard for a while first), then a `stroke` that stays.
