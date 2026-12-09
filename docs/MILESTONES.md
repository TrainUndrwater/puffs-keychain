# Milestones

Each milestone is a separate build of the same code, selected with
`./flash.sh <number>`. Every milestone includes the ones before it.

| # | What you get | How to tell it works |
|---|---|---|
| 0 | **Day-one self-test.** Checks screen, touch, both mics, microSD, both buttons, the charger chip and all 7 onboard chips. | Screen title turns green: "All 9 passed!" |
| 1 | **Avatar.** The critter breathes and blinks. Press BOOT to cycle through every mood (idle, listening, note, thinking, saved, muted, error). | You see each mood. Tap the screen for a status line. |
| 2 | **Notes.** (The Notetaker is switched off by default while Puffs is talk-only; turn it on with `CONFIG_PUFFS_NOTETAKER=y`.) Swipe up, tap Notetaker, press Start: a chirp, and the REC timer runs (the recording includes the 1.5 s before you pressed). Press Stop, or tap BOOT, to save. It runs until you stop it (2 hours at most). | The critter hops with a green check. A `*_note.wav` file appears in `puffs/inbox` on the card. |
| 3 | **Always-on.** Voice-activated capture. Audio is saved in up-to-5-minute files when anyone talks. **PWR short press turns it on or off.** While it's on, home shows a thick green ring and a black slice across the bottom with "Recording" in green; inside the apps a green dot in the status bar shows it instead. | `*_amb.wav` files appear while people talk, none in silence. |
| 4 | **Wi-Fi sync.** When plugged into USB the device joins your Wi-Fi as `puffs.local`. The Mac companion collects the files, transcribes them locally, and writes Markdown. | `python3 companion/puffs_sync.py --once` prints the files it synced, and notes appear in your vault. |
| 5 | **Talk to Claude.** Hold BOOT and speak: a purple voice arc with bouncing bars. Let go: "One sec…" and the words heard, then the chat slides down and the answer types out. The speaker is off by default (`CONFIG_PUFFS_SPEAKER`), so the answer is text. Needs `companion/puffs_bridge.py` running on the Mac. Wi-Fi stays on in this milestone. | The answer types out in the chat, and the exchange appears in `Puffs/Conversations/` (also on the card in `puffs/Conversations/`). |
| 6 | **Wake word (shelf mode).** Everything in 5, plus: while it's plugged in, say "Hey Muse" and then your question, no button needed. A short pause ends the question. The word is heard on the chip itself (Espressif WakeNet), so nothing leaves the keychain until it triggers. On battery it doesn't listen for the word (BOOT still works), to save the battery. | Say "Hey Muse": a chirp and the listening face, then an answer. The serial log shows `wake: heard "Hi/Hey Muse"` (the exact name comes from the model). |

## Controls (milestone 2 and up)

| Input | Action |
|---|---|
| BOOT hold (milestone 5) | Walkie-talkie: talk to Claude, release to send. The screen shows what it heard, then the answer types out in the chat. This is BOOT's only job. |
| BOOT tap | Wakes the screen, or stops a note that's recording. It never starts anything. |
| Swipe up, Notetaker, Start | Note-taking, when the Notetaker is built in: records until you press Stop |
| Tap screen, double-tap the case, pick it up | Wake the screen (the home status line is off by default: `CONFIG_PUFFS_HOME_STATUS_LINE`) |
| PWR short press | Always-on capture on/off (milestone 3+). A press that only wakes a dozing screen doesn't toggle it. While it's on, home shows the green Recording ring and slice. |
| PWR hold (several seconds) | Hardware power off, handled by the AXP2101 chip |

The screen turns off after 20 s of nothing happening (it stays on while
recording a note or syncing). Recording continues with the screen off.

## Design choices worth knowing

* **Audio format:** 16 kHz, 16-bit mono WAV, both mics mixed. That is
  exactly what whisper.cpp wants, so the Mac never converts anything.
  About 115 MB per hour; a 32 GB card holds roughly 270 hours.
* **Nothing is lost on power cuts:** files are written as `.wav.part`
  and renamed when finished. After a crash the next boot renames
  leftovers, and the companion repairs their headers.
* **Slow cards don't drop audio silently:** an 8-second buffer sits
  between the mics and the card. If it ever overflows, the lost bytes
  are counted (`audio_dropped_bytes()`).
* **Voice detector:** simple energy-based detector that learns the room's
  background level. It triggers on any loud sound, not just speech;
  whisper filters out noise later, and the companion drops clips with
  no words. Tune it under `idf.py menuconfig` -> Puffs -> Recording.
* **Wi-Fi only while charging (default):** Wi-Fi drains the small
  battery fast, so the device acts like it has a dock. Change with
  `CONFIG_PUFFS_SYNC_ONLY_WHEN_CHARGING`.
* **Battery charging is set to 200 mA** for the 320 mAh EEMB cell (about
  0.6C). Waveshare's example uses 400 mA, which is more than this cell's
  1C rating.
* **Clock:** the PCF85063 RTC keeps UTC time. The Mac sets it on every
  sync, so filenames carry real timestamps after the first sync. Before
  that, files are named `bootNNNNN-NNNN_*.wav` and the Mac uses the time
  it collected them.

## Battery life (estimate, not measured yet)

The 320 mAh cell is small. Rough guesses until we measure on the real
board: in use with the screen on, around 2 to 3 hours. Deep sleep on battery
should stretch standby to days rather than hours, but the board's other
chips (screen, codecs, motion sensor) still sip power while the S3 sleeps,
so measure it with the PMU's battery gauge before trusting a number.

## Screens (milestone 1 and up)

| Gesture | Opens |
|---|---|
| Swipe up on home | The Apps page follows the finger in: a status bar (Wi-Fi, time, battery, a green dot while recording) and tiles for Chat, Pals and Settings. Pull down anywhere to close. |
| Swipe down on home (from anywhere, mid-screen too) | The chat, like iMessage: black, your bubbles blue on the right, the pal's dark grey on the left, one timestamp per conversation, typing dots while the pal thinks. Swipe up at the newest message, or drag up from the grabber at the bottom, to close; it also closes after about 20 quiet seconds. |
| Pals (from Apps) | One pal per page, full size; swipe left or right and the next slides in with the finger (a turn needs at least 24 px of drag). Choose saves the pick; the current pal has a green check. |
| Settings (from Apps) | A status screen: battery, Wi-Fi, Mac, files waiting to sync, Recording, and charging. |
| Swipe up from the bottom of Pals or Settings | Closes it |

Every drag uses the same iOS-style physics (`firmware/main/gesture_physics.c`):
the finger's speed over the last ~70 ms, a projection of where a flick would
come to rest (UIScrollView deceleration), a rubber band past the ends, and a
damped spring that starts at the finger's speed. A quick flick opens or
closes from a short drag.

Layouts follow the
mocks in the avatar thread (`avatar/nav/`).

## Sleep, raise to wake, shakes, taps

- After 2 idle minutes the critter dozes. The screen dims to 25% and drops
  into its 8-color low-power mode, and the critter plays its 8-color sleep
  loop (`sleep8.bin`, made from `<name>-sleep8.png` by
  `tools/sprites_to_sd.py`). Anything you do brings full color back.
- **Plugged in:** it never sleeps deeper than that, and listens for "Hey
  Muse" (milestone 6). After 10 more minutes the screen turns off.
- **On battery:** after dozing for 1 minute it goes into deep sleep. Mics,
  speaker, Wi-Fi and screen are off, and the chip draws almost nothing.
  BOOT, a tap on the screen, a double-tap on the case or picking it up wakes
  it (a fresh boot, about a second or two). If it woke from motion but
  nobody looks at it, presses or taps within 8 seconds, it goes back to
  sleep. Every 5 minutes it checks for about a quarter second whether it's
  been plugged in. Always-on recording doesn't run while it's asleep.
- Motion uses the QMI8658's own engines: Any-Motion and Tap run inside the
  chip and signal on GPIO21, so the S3 only reads the accelerometer for a
  moment after something moves. While asleep it only wakes for a real
  pick-up, not a sway in a pocket.
- Shake it and the critter gets dizzy. A big, long shake knocks it over and
  it gets back up. Double-tap the case to see battery and status.
- Thresholds in `firmware/main/motion.c` are first guesses; tune on the board.
  Settings: `PUFFS_BATTERY_DEEP_SLEEP`, `PUFFS_DEEP_SLEEP_AFTER_DOZE_SEC`,
  `PUFFS_MOTION_WAKE_GRACE_SEC`, `PUFFS_USB_CHECK_MIN`, `PUFFS_DOZE_8_COLOR`,
  `PUFFS_RAISE_TO_WAKE`.

## Wake word

`./flash.sh 6` builds milestone 5 with a wake word. Change the word in
`firmware/config/m6-wake.cfg`; free English choices include Hey Muse (current), Hey Buddy, Hi
Muse, Hey Nova, Hi Jolly and Hi Fairy. A custom word like "Hey Tansy" is a
paid model from Espressif. The model lives in its own `model` flash
partition, which `flash.sh` writes for you.

The word is only listened for when the critter is idle, privacy mode is
off and (by default) USB power is connected. Turn off
`PUFFS_WAKE_PLUGGED_IN_ONLY` in menuconfig to listen on battery too, at a
battery cost. After the word: up to 5 s to start talking, and 0.9 s of
quiet ends the question.

## Yes/no card

Before anything that would leave your machines or can't be undone (sending
an email, for example), the keychain shows the question with an X and a
check button. The card and its buttons are built in, but nothing asks one
yet, since nothing Puffs does leaves your machines today.

## Later

* **Hi-fi critter:** render fuzzy body sprites (from the avatar design
  canvas), convert with LVGL's image converter, and pass them to
  `avatar_set_body_image()`. Eyes, mouth and effects stay LVGL-drawn so
  every mood keeps working.
* **Smarter voice detection:** swap the energy detector for ESP-SR's
  VADNet or WebRTC VAD.
* **Power:** light sleep between frames, lower CPU clock while idle.
* **On-device summaries:** not planned; the Mac does all the AI.
