# Haptics, phase 2: Apple-style feel

Owner, 17 Dec 12:46 PM: "be ambitious… I like Apple in general… I'll defer to you." Phase 2 starts once
today's bugs are closed (one clean tap every time, no long tails, motor always found).

The sources below are from memory. Check each one (link, licence) before building on it.

## Where we are

- The motor is a G1040003D coin LRA, driven by a DA7280. It measures 158 Hz in the closed case, and that value is now fixed.
- Patterns are step lists played in DRO mode: a level and a time per step, a kick start, and a half-cycle reverse brake.
- The Haptics app has presets, an Edit page (strength, tempo, sharpness, Crisp stop), Make your own, and Volume feel.
- Every buzz leaves one line in events.log.

## The plan: four pieces, in this order

### 1. One haptic vocabulary, like Core Haptics

Apple describes every haptic with two kinds of event:
- **transient:** a tap, with *intensity* and *sharpness*
- **continuous:** a buzz with a duration, with intensity and sharpness that can change over time through curves

We already have strength and sharpness. Phase 2 makes this model the native format:
- A pattern is a short list of events: `tap(i, s, at)` and `buzz(i, s, at, dur, curve)`. This replaces raw step lists.
- The player turns events into the chip's drive (DRO now, waveform memory later). A tap always gets kick start, a fixed drive length and the half-cycle brake. This is today's working tap, applied the same way every time.
- Sharpness maps to two things: drive frequency within the LRA's useful band, around 145 to 175 Hz near 158, and the brake's strength. A soft tap has no brake and rings a little; a sharp tap brakes hard.
- The Haptics app's Edit page becomes an event editor. For example, a tap at 0 ms (0.8, 0.9), then a buzz from 30 ms (0.4, 0.2, 120 ms, fade out).

### 2. A small named set of UI taps, like iOS and Android

iOS gives apps a few named feedbacks: selection, light/medium/heavy/soft/rigid impact, and success/warning/error.
Android has primitives: CLICK, TICK, LOW_TICK, THUD, SPIN, QUICK_RISE, QUICK_FALL. TI's DRV2605 ships about 120 tuned
effects (strong click, sharp tick, double click, and so on).

For Puffs, about eight names, each one event list from piece 1:
- `selection`: dials, sliders, the Volume feel B detent. The lightest and sharpest; one per step.
- `tap`: buttons, today's UI (every tap).
- `impact.soft` and `impact.rigid`: landing in the pal switcher, a sheet settling.
- `success`, `warning`, `error`: the outcome of an action.
- `silent.on` and `silent.off`: the ring switch.

Every screen asks for a name, never a raw pattern. That makes the feel consistent across the keychain, and one place
tunes it. The shared UI library (ui_press, ui_drag) plays them.

### 3. Closed-loop drive: the chip watches the motor

The DA7280 senses back-EMF, the motor's own motion. Research on LRA braking agrees on three points:
- A reverse pulse timed to the swing stops the motor fastest. We have that now.
- Measuring the actual amplitude and stopping the brake the moment the motion is gone works better still: it doesn't overshoot, and the tail stays short at every strength.
- A short overdrive at the start (our kick) gives a crisp onset. It has to be the same length every time.

Phase 2 work:
- Use the IMU to measure the tail (settle time) for every tap at 10 strengths, and fit the brake length and level to strength rather than one fixed value.
- Read the chip's sensed amplitude after each tap. Log it, and stop the brake early when it falls below a threshold.
- Move the named taps into the chip's waveform memory, so each one plays with exact timing and no I2C writes in the middle of a tap.

### 4. Haptics and sound as one event

Apple pairs each haptic event with an audio event on the same timeline. We already line up the clack with the tap.

Phase 2:
- Each named tap carries its sound: the clack for `tap` and `selection`, a softer one for `impact.soft`, and nothing for `silent.on`.
- A single scheduler starts both, with the speaker's wake-up lead taken into account. That removes today's special cases for "tap" and "Click".

## How we know it's better

Each piece ships only with an IMU check:
- a tap's peak, its settle time (target: under 40 ms, against the glued baseline of 36 ms), and the spread over 20 presses (target: within 10%)
- a presence test for each new name

One measure per change, keep what's clearly better, and move on.

## References (to verify)

- Apple Human Interface Guidelines: Playing haptics; Core Haptics (CHHapticEvent, intensity and sharpness, AHAP files).
- Android `VibrationEffect.Composition` primitives, and the Android haptics design guidelines.
- Renesas (Dialog) DA7280 datasheet, its application notes, and the Linux `da7280` input driver.
- TI DRV2605 and DRV2605L datasheets: the effect library and LRA auto-calibration.
- Papers and app notes on LRA active braking and back-EMF closed-loop drive.
