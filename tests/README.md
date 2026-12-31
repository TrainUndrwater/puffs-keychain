# The Puck tests

How changes are made, and the gate before every flash: [docs/MAINTENANCE.md](../docs/MAINTENANCE.md).

## Before every flash

```bash
tools/preflash.sh
```

It runs the host regression tests (`tests/host/`, the keychain's listening rules
replayed on made-up audio with the start chime, real voice levels and noisy rooms)
and the Mac bridge's tests. Any failure stops it, and nothing gets flashed.

## On-device tests (`tests/device/`)

The keychain is tested the way a person uses it: BOOT presses, swipes, taps,
wake words and spoken questions, on the real hardware. The Mac drives it over
Wi-Fi and checks what it does after every step. Nothing is played aloud. The
questions are made into audio files with the Mac's voice, and the keychain
hears them in place of its microphones.

### What's covered

**Regression suite.** One test for each bug that has been fixed, so it stays
fixed:

- a BOOT ask opens the chat with your words and the reply, with one start
  chime and one end chime
- a follow-up with pauses mid-sentence is recorded to the end and shown as
  your bubble, even when you start late in the 4.5 s window
- the listening arc goes when the follow-up window ends, including after a
  long question
- swiping the chat away stops the mic and the arc at once, and a late answer
  doesn't bring the chat back
- a swipe up on an idle home screen makes no sound; a swipe up while
  listening cancels with the falling chime and sends nothing
- swiping down shows the history without listening
- silence after BOOT, or after a wake word, cancels quietly with no error
  sound and no leftover typing dots
- if the Mac drops out or is too slow, a grey "Try again" line appears with
  the error cue, never stuck dots
- replies that list things show bullet points, and "Looking that up." is
  heard but not shown
- pressing BOOT while The Puck talks interrupts it
- Silent (once called Incognito) plays no chimes and no voice
- the volume can't go below 10 %
- new turns are added below the old ones

**Chaos soak.** Random sequences of all of the above, plus noise, rapid
open/close, Wi-Fi drops and the Mac going away, for as long as you like.
After every step it checks that:

- the keychain didn't reboot
- the arc shows only while it's listening
- typing dots never hang
- a swipe up closes the chat
- memory isn't leaking
- no task stack is close to full

### Replaying a failure

Every chaos run has a seed and logs each step to
`results/chaos-<seed>.jsonl`. Running the same seed again gives the same
sequence. `--replay` plays a logged run back step by step, so a failure can be
reproduced and then checked once it's fixed.

### Running

1. Build the firmware with `CONFIG_PUFFS_TEST_HOOKS=y` (debug builds only).
   This adds `/api/test`, which needs the same token as the sync API.
2. Start the test bridge on the Mac. It is a second bridge with canned
   replies, so the tests cost nothing in API calls and write nothing to your
   notes:

   ```bash
   companion/.venv/bin/python companion/puffs_bridge.py --test --port 8790
   ```

3. Run the tests:

   ```bash
   python3 tests/device/run_tests.py regression
   python3 tests/device/run_tests.py chaos --minutes 60 --seed 7
   python3 tests/device/run_tests.py chaos --replay tests/device/results/chaos-7.jsonl
   ```

The runner points the keychain at the test bridge and swaps its microphones
for test audio. When it finishes it puts both back, and a reboot resets them
too. Logs, screenshots of failures and the generated audio go to
`tests/device/results/` and `tests/device/audio-cache/`, which git ignores.
