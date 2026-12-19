# Maintenance: how changes are made

Rules for every change to the keychain and the Mac bridge.

- Fix only what the bug report names:
  - Use the smallest change that fixes it.
  - Example: "it cut me off at 15 s" means raise the 15 s limit, not write a new end-of-speech detector.
- Leave working behaviour alone:
  - Don't rework, "improve" or refactor anything that works and has no bug report.
  - Propose the idea instead, and build it only once it's approved.
- Every reported bug gets a regression test:
  - Name the test after the report.
  - Host and simulation tests go in `tests/host/`, bridge tests in `companion/tests/`, device tests in `tests/device/`.
- The tests gate every flash:
  - Run `tools/preflash.sh` before flashing (host, simulation and bridge tests).
  - A failure blocks the flash. Device tests run too whenever a debug build with test hooks is on the board.
- Simulate the real setup:
  - Include the start chime at the beginning of an ask.
  - Use real voice levels (-45 to -50 dBFS), quiet rooms and noisy rooms (a furnace, people talking).
  - Cover long dictations with pauses (40 s and more).
- Never interrupt a test:
  - Don't flash, restart the bridge or send USB commands while the owner is testing.
  - Before they start, confirm the bridge is running and the keychain reaches it.
- Record every flash in the changelog below:
  - Give the commit, the time, what changed and which tests ran.

## Branches

How a change reaches the keychain (owner, 11 Dec 6:37; replaces the per-topic test branches). All of it is local git.

- `dev` is the one development branch:
  - Every bug fix and feature is built there, and the keychain is flashed from there.
  - A large change may be built on its own feature branch first, then merged into `dev` once its gate passes.
- `main` is the stable line:
  - `dev` merges into `main` only after the owner says it has been stable for a day or two.
  - `main` is what goes to GitHub, and only when the owner says so in words (run `tools/check_secrets.py` first).
- `claude/project-thread-uhlarv` is retired as the working line: kept as it is, not deleted.
- Before every flash:
  - `tools/preflash.sh` passes (the regression gate), and every bug fixed has its regression test.
  - Flash without asking first (owner, 11 Dec 6:11: "flash without my approval"), never while they're testing something.
- Every flash gets a changelog entry with its numbered check list. Items stay in the table below until they pass.

## Touch: shared drag and press

Every screen uses the same touch code; new screens must too.

- Buttons: `ui_press_add(o)`, or `ui_press_add_then(o, cb, ud)` when the action should wait for the squish (`firmware/main/ui_press.c`). No local press animations.
- Drags, swipes and flicks: `ui_drag_t` with `ui_drag_begin / move / release`, `ui_drag_velocity`, `ui_drag_past_half`, `ui_drag_project` (`firmware/main/ui_drag.c`), on top of `gesture_physics`. No screen keeps its own finger tracker or projection.
- Edge swipes over lists (`ui_drag_edge`) are opt-in per screen, with the owner's yes.
- Cards in any list (alerts, Music Recent and Speakers): `ui_card_create(parent, w)`, then `ui_card_lead` (80 px slot for art or an icon), `ui_card_set_top` (grey 21 px line, left words and right-aligned age), `ui_card_set_main` (Inter Semibold 24, white, 2 px above the sub line) and `ui_card_set_sub` (Inter Regular 23, #B4B4B9) (`firmware/main/ui_card.c`). `ui_card_set_lead` / `ui_card_set_trail` resize the slot and the right gutter; `ui_card_top_icon` puts a small icon at the start of the top line (Alerts, with a 20 px lead). 108 tall, 14 apart, radius 26, rgba(36,36,40,.94). Ages come from `ui_card_age`: the time today, "Yesterday", the weekday within a week, then "Dec 2". Press it with `ui_press_add` or, for cards with their own finger code, `ui_press_squeeze` / `ui_press_reset`. Never `transform_scale` an object with children: LVGL scales a whole layer every frame (janky, and a freeze when PSRAM is short).
- Host tests check these files directly; device tests drive gestures only through `Device.swipe()` in `tests/device/puffs_device.py`.

## Test sheet triage

The owner marks each check on the test sheet (owner, 11 Dec 9:38). After each round:

- Pass with no note: accepted. It moves to the Accepted section and isn't tested again.
- Fail, Not sure, or Pass with a note: read the note and decide. Either it needs a fix, or it doesn't (say why in one line on the item).
- A fix that's flashed stays open for the next round: its result is cleared, the owner's note is kept, and one line says what changed.
- Not sure with no note means untested: it comes back next round and never counts as passing for a merge.

## Test watches

Whenever a flash or bridge restart changes Watching, seed a fresh set of made-up
watches and alerts so the change can be tried on the keychain (owner, 11 Dec 7:46):
stop the bridge, run `tools/seed_test_watches.py --seed`, start the bridge. When
testing is done, do the same with `--clear`. They're all marked [TEST]: their
replies go to example.com, so a Yes only writes a vault note and never a mailbox
draft, and [TEST] watches never run a check.

## On dev, not yet in main

| # | What to check | Since | Result |
|---|---|---|---|
| 18 Dec 10:55 AM | anim/micro (this commit), not flashed here | Equalizer bars anti-aliased (person, 18 Dec: "super jagged ... high resolution"): vbar gives each pixel near a bar the share of it the bar covers (sides and square ends), at sub-pixel precision, into the overlay's alpha; same 12 px square bars, lengths, clamp, unfurl. About 3x the old hard fill on the host (~40 vs ~13 us a frame for 25 loud bars), still a sliver of a 33 ms frame | preflash passed; compiled from build/mem's sdkconfig |
| 13 Dec 12:33 PM | perf/30fps c8b9c57 on dev fb776bf, 80 MHz, with its bootloader and partition table (measurement build) | Sign-off build: 120 MHz rolled back on the owner's word (12:30 PM); everything else of perf/30fps | tools/preflash.sh: all passed; boot log "Speed: 80MHz"; one full run, 0 restarts, 0 panic lines, internal RAM low 19.2 KB |
| 13 Dec 12:01 PM | perf/30fps abee6ed + config/perf-120mhz.cfg, with its bootloader | Flash and PSRAM at 120 MHz (owner's go 11:47 AM). 12:11 PM: the same with the TE wait (8 ms a frame slower, taken back out) | tools/preflash.sh: all passed; boots, memory test OK, one full run without error lines. Roll back: docs/perf/RESULTS.md |
| 13 Dec 10:50 to 11:43 AM | perf/30fps e109afd to abee6ed (9 flashes) | Bars gone and text shadow over gradients, mail envelope icon, rebases on dev; 11:35 to 11:43 the library's TE mode (screen too slow, failed writes), normal build back at 11:43 | tools/preflash.sh: all passed before each flash |
| 13 Dec 10:38 AM | perf/30fps 4690b1b (measurement build, config/perf-serial.cfg) | Final perf build left on for sign-off: row pictures (ui_cache), gradient backdrop library on chat, Music, alerts, Watching, chat fades gone, refresh period 20 ms | tools/preflash.sh: all passed; one full perf run: 0 restarts, 0 panic or watchdog lines |
| 13 Dec 10:30 AM | perf/30fps de5193f | Refresh period 10 ms: the Pals screen froze 20 s and the keychain restarted itself once; taken back out | tools/preflash.sh: all passed before the flash |
| 13 Dec 7:21 to 10:19 AM | perf/30fps, about 25 intermediate flashes (191b92a baseline to 6575a30) | Perf experiments, each measured once: see docs/perf/RESULTS.md. 9:40 AM: strips in PSRAM, display did not work, flashed back at 9:43 | tools/preflash.sh: all passed before every flash |
| 1 | Drawer names, Incognito, Settings rows, Watching list, home reply, weather line and battery % all in the chat's Regular 26 | 6:13 PM | Waiting |
| 2 | Settings, Voice and Chime rows not cut off | 6:13 PM | Waiting |
| 3 | Watching list and home reply in the new font | 6:13 PM | Waiting |
| 4 | Weather line and battery % in the new font | 6:13 PM | Waiting |
| 5 | A long alert shows every line | 6:20 PM | Failed 6:15, fixed 6:20, waiting |
| 6 | One listening chime each time Messages starts listening | 6:13 PM | Waiting |
| 7 | Invites ask "Should I accept on your behalf?" | 6:44 PM (bridge restarted) | Waiting |
| 8 | A draft turn with no words adds nothing and stops listening | 6:26 PM | Waiting |
| 9 | Picking a chime shows only the dots until it plays | 6:26 PM | Failed 7:38 (dots came late; a green wave beside the name). Fixed on dev 89e97b7: dots on the glass before the save, no wave. Waits for a flash |
| 10 | A side-button press that stops listening ends the conversation: the falling notes, then nothing listens again until you press or say Hey Puff | 6:41 PM | Waiting |
| 11 | Messages left alone a minute slides away to the pal by itself, with no sound | 6:41 PM | Waiting |
| 12 | An alert arrives in Messages as Puffs' message with No and Yes; the badge opens Messages | 6:44 PM | Waiting |
| 13 | Tapping No takes it off; tapping Yes on a mail alert writes the draft in Messages | 6:44 PM | Waiting |
| 14 | Answering an alert by voice ("yes", "no, I handled it") right after it shows | 6:44 PM | Waiting |
| 15 | Changing that draft by voice in Messages | 6:44 PM | Waiting |
| 16 | A watch set up by voice gets Cancel and Watch it under the plan | 6:44 PM | Waiting |
| 17 | Watching app: the list, a watch's page with Pause and Delete, New watch goes to Messages | 6:44 PM | Waiting |
| 18 | Weather for a named town shows that town's card, and Claude answers in time | dev 89e97b7 (bridge) | Waits for a bridge restart |
| 19 | Messages: a follow-up turn that hears no words ends the conversation (falling notes) instead of listening again | 7:48 PM | Waiting |
| 20 | [TEST] watches and alerts: list, a watch's page, Pause/Delete; the alerts' No/Yes, voice answer, the invite, "already handled" | bridge | Waits for a bridge restart with the seed |

## Morning summary, 13 Dec (overnight, everything silent)

Flashed in order, each through tools/preflash.sh, each booting clean (no panics), nothing aloud:
- 10:24 PM ff092c9: Music opens as home only when something is playing now (Sonos thread). The draw thread now runs at priority 6, and the perf log records frame gaps.
- 10:31 PM a12f7af: Music Recent covers at 92 px (ui_card_set_lead).
- 10:46 PM 61b6bea: alert cards with the icon on the top line and no lead slot. Every card's main text is Inter Semibold 24 with 2 px under it. The equalizer has one soft shadow behind the whole arc; the per-bar shadows are gone.
- 10:58 PM 0b40ab7: Pals by tapping the pal (no Choose button). A side tap brings that pal to the middle, a swipe never picks, and retired pals are hidden. Switching to a pal of another size no longer restarts (#35). A picture that failed for memory is retried.
- 11:05 PM 64f607a: iOS redesign merged (nine screens, no conflicts).
- 11:12 PM fe811e5: fbtrace, a copy of exactly what LVGL sent to the panel, for the red line and sliver.

Left as is:
- Shadow cache: internal RAM bottoms out near 20 KB and only Music's knob casts a shadow.
- RGB565_SWAPPED: not clearly safe.

Still open:
- Red line in the drawer, weather sliver, fox line (#36, #43). Next time one shows, run `show fbtrace on`, then `tools/puffs_screen.py out.png --fb`. If the mark is not in that picture, LVGL never drew it.

Untested on the glass (the owner was asleep):
- Pals tap-to-pick and switching between sizes.
- The 300 px pictures' memory.
- The redesign's arc while listening.

Waiting on the owner: `tools/bridge.sh restart` (92 px art, Music fixes).

## Stale bottom band: what is ruled out (16 Dec, f965d35)

Symptom: on the glass, the band of the frame's last LVGL strip (rows 432-465 at 36-line strips, 456-465 at 24) shows old pixels or other screens' pixels, cut by a hard line; it follows the last strip's height. The log (flushwatch_bottom_log, fbtrace) shows that strip sent with the right colours, accepted, and its done-callback seen, every time.

Ruled out, each by the owner's eyes on the glass:
- the margin rows' writes inside the last strip's flush, and DISPON as a wait (df4b4e2)
- any runtime margin write at all (f0d16a4: black from boot only)
- a tear: a redraw of the bottom strip 60 ms after the screen goes still did not clear it (e2e3c50); a tear lasts one refresh anyway
- the 80 MHz panel link (40 MHz in f965d35)
- panel commands (brightness, idle) landing mid-transfer (f965d35: they wait for the last strip; 0 waits seen)
- the window ending at controller row 473 (f965d35: it ends at 475)
- window parity: every window is even-aligned (round_even), the gap 8 keeps it, CASET/RASET checked from the driver
- SPI bus set up on another core than the LVGL task (both core 0)

Ready, not flashed: CONFIG_PUFFS_SPLIT_LAST_STRIP (config/test-split-last.cfg), and the screen upright as Meta runs it (config/test-rotation0.cfg). Every Meta measurement is for an upright screen; ours is turned 90 degrees with MADCTL MV, the one display difference left. The display rewrite from Meta's findings (docs/research/muse-sdk-compare.md) is owned by its own thread.

## Speed work: one quick measure per change (owner, 16 Dec 11:17)

One quick measurement per change (chat scroll and home, one run). If it is meaningfully faster
(about 9% is the heuristic, judgement not a hard bar) and stable (boots, no crash, internal RAM
low point at 15 KB or more), keep it, flash it and move to the next lever; if not, drop it and
move on. No variant sweeps, reruns or full suites unless the owner asks. A gain that further
tries can't beat is shipped as the best for now. An idle core is a lead to measure, not a gain
to promise (two draw units measured slower, 16 Dec).

## Flash changelog

| When | Commit | What changed | Tests |
|---|---|---|---|
| 17 Dec 2:05 PM | anim/micro (this commit), not flashed here | Listening equalizer bars thick with right angles (person, 17 Dec 9:58 PM): 12 px wide (was 7.5), square ends, each bar a rectangle along its radius; same purple, span, lengths (quiet 14, loud ~39 px), status-row clamp and unfurl / retract. Overlay 402 x 136 (~160 KB, was 398 x 134, 156 KB) for the wider corners at the overshoot | preflash passed; compiled from build/mem's sdkconfig |
| 16 Dec 10:25 PM | anim/micro (this commit), not flashed here | Action animations (person, 17 Dec 06:13: 1, 2, 9; E and G added by the coordinator's brief): every green answer pill squishes, its word fades, a white tick draws, it bounces; every red one does the same with an X and a two-shake shake-off; Draft reply carries an envelope whose flap shuts with a tick seal, Snooze an alarm clock that rattles and lets one z drift up (their words stay); a to-do's Done ticks off its bubble (checkbox fills green, a line across, grey text). All inside the pill or the bubble; the tap's action fires at once; Click on every tap, Success on Done in Silent | preflash passed; compiled from build/mem's sdkconfig (2,793,648 bytes) |
| 16 Dec 7:15 PM | anim/micro (this commit), not flashed here | Listening arc bars taller and thicker (person, 7:05 PM: "kind of hard to see"): 7.5 px wide (was 5), quiet 14 px (was a 6 px dot), loud up to ~39 px (was 28), out to the glass's edge; bars over the status row stop at y 40 so they never touch the % or the badge | preflash passed (586 host); compiled from build/mem's sdkconfig (2,777,024 bytes); arc buffer 398 x 134, 156 KB PSRAM (was 152) |
| 16 Dec 6:40 PM | anim/micro (this commit), not flashed here | Micro-animations #2, #3, #4, #5, #10 (person, 17 Dec): Added! tick + confetti when the Mac did something (bridge sends `added` in the R frame: needs `tools/bridge.sh restart`), Nope shake on a failed ask, bolt pop + ring on USB in, squishy Settings switches, listening arc unfurls / retracts with no band or shadow (bars purple on black). One-shot each, Silent rule as the answer buzz (Success, Failure only in Silent; Tap, Click always) | preflash passed in the worktree (host 546, companion); compiled from build/mem's sdkconfig (2,771,328 bytes, on top of 6644363); arc overlay 225 + 75 KB PSRAM -> 152 KB. Flash and boot numbers: the haptics thread, after merging |
| 16 Dec 4:20 PM | dev (chat speed + swipe commit) (app only) | Turned picture: one strip-sized internal buffer, sent as one window, LVGL freed at once (one LVGL draw buffer); swipe down opens the chat from 40 px; includes 8513019 album-art logging | preflash passed (gated); chat scroll v0 59 -> 44.7 ms (14 -> 18 fps), v1 31 -> 21.5 ms (27 -> 37 fps); boot clean, 50 FPS, internal RAM lowest 27 KB (was 17). Two perf-serial flashes before it (4:00-4:15 PM); one went out stale after a build error (the chain checked grep, not the build: a build script now gates it) |
| 16 Dec 3:40 PM | d97167f (app only) | LVGL pinned to core 0 with 12 KB again; panel link 80 MHz | preflash passed; boot clean, 46 FPS |
| 16 Dec 2:36 PM | dev (live conversation commit) (app only) | Live conversation: follow-up mic open 20 s after each answer (was 4.5 s); talk-over from d1ee366 included | preflash passed (gated script); boot clean; 43 FPS; internal RAM lowest 18 KB |
| 16 Dec 2:41 PM | dev d1ee366 (app only) | Talk over the answer: ESP-SR echo canceller while the voice plays, barge-in by voice; capture stack 6 KB in PSRAM | preflash passed; boot clean; internal RAM lowest 17 KB. (An earlier flash of this build went out with one source-text test failing: the chain didn't stop. Fixed the test; flashes now go through a gated script.) |
| 16 Dec 2:23 PM | dev 1f131d0 (app only) | Boot loop fixed: auto-rotate off (its display-lock hold in the motion task froze the screen and restarted it four times 2:17-2:19). Panel upright for good (the bottom-band cause was MADCTL MV; owner 1:59 "no lines"), picture turned in software to the old view; Meta's RAM/boot settings (Wi-Fi TX 8, MXIC OPI off, HW AES off, no PSRAM test); no 10 s full repaints; full redraw after a lost strip | preflash passed; boot clean; 45 s at 46-50 FPS, no freeze; internal RAM lowest 21 KB |
| 16 Dec 2:10 PM | dev a021bd3 (app only) | Upright panel + software rotation + accelerometer auto-rotate | preflash passed; boot clean; later boot-looped on turns (fixed 2:23) |
| 16 Dec 1:04 PM | dev 6aaeee2 + config/test-rotation0.cfg (app only) | Bottom-band test: panel upright as Meta runs it. Owner 1:59: band gone | preflash passed; boot clean |
| 11 Dec 9:58 AM | dev 31bbce3 | Music: Play fix, backdrop hidden while swiping, fresh connection when a speaker closed one | tools/preflash.sh: all passed; Music swipes max 34 ms, none over 50 ms (was 145 ms) |
| 11 Dec 10:12 AM | dev 589ffe7 | Music fixes from the Sonos thread | tools/preflash.sh: all passed |
| 11 Dec 10:24 AM | dev f3caee3 | Music Recent: plays where it last played, names the room | tools/preflash.sh: all passed |
| 11 Dec 10:46 AM | dev 896b9d3 | Music: a refused Apple Music replay says to sign in again in the Sonos app; bridge restarted | tools/preflash.sh: all passed |
| 11 Dec 10:56 AM | dev 878b8f1 | Music Speakers: a tap anywhere on a card picks it | tools/preflash.sh: all passed |
| 11 Dec 11:03 AM | dev 66e642b | Music: speaker ticks follow Sonos's real groups; shuffle/repeat white; room label white, 26 | tools/preflash.sh: all passed; boots clean |
| 11 Dec 11:09 AM | dev fc33201 | Music Speakers: ticks wait for new groups on the Mac too and when the leader leaves; room label in the chat font; bridge restarted | tools/preflash.sh: all passed; boots clean |
| 11 Dec 11:24 AM | dev 2f7a28a | Music Recent: every room it played on; art kept (PSRAM: Pals open 204 KB free, largest 136) | tools/preflash.sh: all passed; boots clean |
| 11 Dec 11:32 AM | dev 2725b4d | Music v5: Now playing is home while Sonos plays; blurred cover behind pages; kept art freed for other apps; bridge restarted | tools/preflash.sh: all passed; boots clean |
| 11 Dec 12:16 PM | dev 166b568 | Music home: dozes on Now playing; Sonos playing in any room counts (owner's card yes) | tools/preflash.sh: all passed; boots clean, 811 KB PSRAM free |
| 11 Dec 12:51 PM | dev 2c1f98a | Music: Speakers cards sorted, playing Recent first, dimming returns to Now playing; bridge restarted | tools/preflash.sh: all passed; boots clean, 811 KB free; warning: backdrop drawn 3x (no 424 KB block, largest 376) |
| 11 Dec 12:57 PM | dev 77bb14e | Music backdrop in strips | tools/preflash.sh: all passed; boots clean, 810 KB free; backdrop still 3x: free 559 KB < 424 KB + 200 KB spare |
| 11 Dec 1:04 PM | dev 786e1c6 | Music backdrop: three cover-colour glows, no blur picture; art cache keeps one | tools/preflash.sh: all passed; boots clean, 811 KB free; Music open 717 KB, largest 376, no 3x warning |
| 11 Dec 1:22 PM | dev d43628f (with 41687a0) | Music: opaque dithered band gradient, safer Volume panel, cover edge crop; bridge restarted | tools/preflash.sh: all passed; boots clean, 810 KB free; backdrop 37 bands 269 KB, Music open 432 KB free (largest 376) |
| 11 Dec 1:27 PM | dev a08b5c1 | On battery the screen goes dark with the green dot even while Sonos plays | tools/preflash.sh: all passed; boots clean, 810 KB free; Music open 433 KB (largest 376) |
| 16 Dec 12:56 PM | dev f965d35 (app only) | Bottom band, everything stacked: panel link 40 MHz (was 80 since 8 Dec), panel commands from other tasks wait for LVGL's last strip, last strip's window 2 rows past the edge (test 2), bottom strip redrawn 60 ms after the screen goes still (test c), margins black from boot only (test 1), margins after the frame with a NOP wait (df4b4e2). Owner 12:59: "Screen line is still there" | preflash passed; idle gate; boot clean; 50 FPS idle; command waits 0 |
| 16 Dec 12:33 PM | dev e2e3c50 (app only) | Bottom band test c (redraw the bottom strip when still); owner 12:50 "still there" | preflash passed; idle gate |
| 16 Dec 11:46 AM | dev f0d16a4 (app only) | Bottom band test 1 (margins black from boot only); owner 12:30 lines still there | preflash passed; idle gate |
| 16 Dec 11:41 AM | dev c2e2cd9 (app only) | Bottom band stale (owner photos 11:33-11:36; the log showed the last strip sent, finished, right colours): margins written after the frame, not inside the last strip's flush, and waited for with a NOP instead of display-on (df4b4e2); Sonos thread's chat music card cover retry (5cfeda5) | tools/preflash.sh: all passed; idle gate passed; boot clean; 50 FPS idle; internal RAM lowest 20 KB; owner to check chat's bottom band |
| 16 Dec 11:34 AM | dev 93df2ae (app only) | Rollback: an 11:29 measurement build (row pictures + perf serial) had been left on; the owner saw doubled bubble text (row pictures' overlap bug, reproduced under LV_OS_FREERTOS: the cache writes into the strip from the lvgl task while the draw thread draws it) and the pal froze during this flash. Row pictures stay off; measurement builds now go straight back to the normal build | flash only; boot clean |
| 16 Dec 11:20-11:33 AM | measurement builds (perf serial) | PSRAM 96-line strips (chat 69 ms, dropped), one 72-line strip (41 ms, no gain, dropped), row pictures (25 ms, broken on the glass, dropped) | each put back to the normal build except row pictures (see 11:34) |
| 16 Dec 11:17 AM | dev dbcc2f9 (app only) | Speed: one draw unit again (two measured slower: chat 64 against 52 ms a frame); Espressif's vector blend dropped (slower in chat by about 15 ms; owner "just kill it", parked on perf/simd); wake word off (owner's card; frees 812 KB PSRAM, 27 KB internal); draw strips 36 lines (chat scroll 52 -> 41 ms); chat scroll-end colour log at most once a second | tools/preflash.sh: all passed; idle gate passed; boot clean, "2 x 36 lines in internal RAM"; 50 FPS idle; internal RAM lowest 23 KB |
| 16 Dec 10:01-11:10 AM | measurement builds (PERF_SERIAL) | Automated A/B runs: two units with and without vector code, one unit, wake core, chat 8, no wake word, strips 24/36/40/48 (owner: "do automated tests yourself") | no crash or freeze guard in any run; results in ~/puffs-keychain-perf/docs/perf/8ffa3e8-*.md |
| 16 Dec 9:56 AM | perf/simd 1285583 (app only) | Espressif S3 vector blend on its switch, boot check against plain C (640 fills and copies matched) | preflash passed; boot clean; later measured slower and dropped |
| 16 Dec 9:48 AM | dev b78d3ee (app only) | Two draw units (PSRAM stacks), glyph lock, wake word on core 1, chat Sonos card centred | preflash passed; boot clean, 50 FPS, internal low 24 KB; later measured slower in chat and reverted |
| 16 Dec 9:30 AM | dev 22d0c21 (app only; with a4274b1) | Follow-ups: arc and bars show with the chime, not 500 ms later (home follow-ups stay quiet); Pals switcher reorders its pictures only when the front one changes (was a full-screen redraw every swipe frame); glide frames logged | tools/preflash.sh: all passed; owner at the device asked to flash: idle gate skipped, no recording running; boot clean, USB, 4063 mV; 50 FPS; internal RAM low 11 KB |
| 16 Dec 9:08 AM | dev 6c75c84 (app only; with 7bb5b60) | Chat music card, Sonos resume on the group, bridge-side lists in context; every ask's end goes into events.log with why | tools/preflash.sh: all passed; gates: idle 158 s, last recording saved; boot clean |
| 13 Dec 7:24 PM | dev b2a7aaa (app only) | Music volume on a curve (half the travel 0-20%); Speakers page grey text white; no margin probe at boot | tools/preflash.sh: all passed; gates: idle 573 s, last recording saved; boot clean |
| 13 Dec 7:16 PM | dev 947a641 (app only) | Drawer: at scroll end, log the colour LVGL last sent for rows 420-465 and redraw the drawer once (pink Music piece under black, 2:22 PM photo) | tools/preflash.sh: all passed; gates: idle 120 s, last recording saved; boot clean |
| 13 Dec 7:08 PM | dev 82e56ce (app only) | Chimes and error cue -4 dB (in line with the voice); answer-voice line into events.log; margin probe colours 60 s from the first lit frame | tools/preflash.sh: all passed; owner asked for this flash at once (idle gate skipped; a recording was in progress); boot clean; probe on at 9.9 s uptime, off at 69.9 s |
| 13 Dec 3:04 PM | dev 50b3f89 (app only) | Bottom line: a changed edge row inside the 100 ms gap is written after it (was dropped: Music's pink stayed under the drawer); margin probe colours the first 20 s after boot; magnifier for watch alerts; equalizer bars taller, arc shadow half; swdraw 6 KB; boot-log rings in PSRAM | tools/preflash.sh: all passed; boot clean, USB, 3770 mV (25%); 50 FPS; swdraw 4420 B of 6144 left; internal RAM 43 KB (lowest 7 KB); PSRAM 1800 KB; panel/late/layer fails 0 |
| 13 Dec 2:13 PM | dev 54b15d6 (app only) | Freezes: LVGL back on FreeRTOS with its draw thread (swdraw 8 KB, priority 6; LVGL draw wait on a semaphore), the main loop waits for the display lock at priority 7, the pal yields when behind, display-lock holder and all-task backtraces on a freeze, battery number waits 2 s at most, panel-write back-off and lost-"sent" rescue, every freeze on record printed at boot | tools/preflash.sh: all passed; boot clean, USB, 4063 mV; 50 FPS; swdraw 6468 B of 8192 left; internal RAM 42 KB (lowest 7 KB); PSRAM 1813 KB; panel/late/layer fails 0 |
| 13 Dec (next) | dev fa92f4b | A pal switch never restarts the keychain: refused up front when PSRAM is short (the picker frees Music's pictures first, then stays on the current pal), or back to the old pal if the new frames still don't fit; events.log tail on serial at boot; battery mV in events.log every 10 s while speaking on battery | tools/preflash.sh: all passed |
| 13 Dec 1:50 PM | dev 600e797 (app only) | Safe build (row pictures off, pacing off, 80 MHz) plus the gesture fixes (Messages swipe-home only from the home bar or at the list's end; sheets complete past a quarter), bottom-line margin copies, runtime margin probe | tools/preflash.sh: all passed; boot clean, reset reason USB, 4078 mV; PSRAM 1828 KB free at 31 s; internal 64 KB (lowest 24 KB) |
| 13 Dec 1:41 PM | perf safe build (flashed by the perf thread) | Row pictures and prefetch off, procedural gradient, caches released during asks, pacing off | see the perf thread's notes |
| 13 Dec ~1:16 PM | dev 480c373 (beta, again) | The edge-redraw variant flashed back to the plain beta | boot clean |
| 13 Dec ~1:12 PM | build/edge (6feb36c, CONFIG_PUFFS_EDGE_REDRAW_LOG=y, app only) | Edge-redraw log variant for about 10 s: 0,0-1,(11..27) redrawn 22-73/s; the object filter named nothing | capture only |
| 13 Dec 1:10 PM | dev 480c373 (beta, full flash) | perf/30fps merged into dev: LV_OS_NONE, custom blend, MbedTLS in PSRAM, 80 MHz | tools/preflash.sh: all passed; boot clean, 50 FPS, PSRAM 1533 KB free at 60 s |
| 13 Dec 7:10 AM | dev 5c0c431 (with f5ad8dc) | Music iOS redesign: Now playing with the transport, Controls, Volume panel pill sliders (Sonos thread) | tools/preflash.sh: all passed; boots clean; small pal pictures 256-337 ms each (previews already 300 px), PSRAM free 1877 KB after; internal RAM lowest 18 KB |
| 13 Dec 7:00 AM | dev 0d3358c | Pals: every pal's 80 px picture made after boot and kept; a slot shows it (or another size) until its real size is ready, never the name circle | tools/preflash.sh: all passed; boots clean; all 7 small pictures ready 30-47 s after boot (87 KB; first boot also re-made each 300 px preview.bin, 1.8-3.0 s each), PSRAM free 1876 KB after |
| 12 Dec 11:12 PM | dev fe811e5 | fbtrace (off by default): a copy of what LVGL flushed, GET /api/screen?fb=1 after show "fbtrace on" | tools/preflash.sh: all passed; boots clean; wake word 2039 KB free |
| 12 Dec 11:05 PM | dev 64f607a (merge feature/ios-redesign, 9 commits) | iOS redesign: home status row, low battery / no Wi-Fi capsule, listening arc 10 to 2, thinking bubble, chat, speaking padding, weather panels, watch-confirm pills, Watching on ui_card | tools/preflash.sh: all passed (real secrets); boots clean; wake word 2039 KB free, idle 1971 KB; internal RAM lowest 20 KB (25 before the pal flash). Listening, Pals and Music not opened: no screen drives |
| 12 Dec 10:58 PM | dev 0b40ab7 | Pals: tap the pal to pick (300 px middle, no Choose), side tap centres, swipe never picks, retired pals hidden; #35: a new pal size re-sizes the player (no restart), failed pictures retried | tools/preflash.sh: all passed; boots clean; wake word 2125 KB free. Untested on the glass: the owner is asleep |
| 12 Dec 10:46 PM | dev 61b6bea (with 887c145) | Alert cards: icon on the top line, no lead slot; ui_card main text 24 + 2 px gap (all cards); equalizer: one soft shadow behind the arc, per-bar shadows gone | tools/preflash.sh: all passed; pal work stashed; boots clean; wake word 2125 KB free |
| 12 Dec 10:31 PM | dev a12f7af (with 8996924, 725aee7) | Music Recent: 92 px covers, ui_card_set_lead (Sonos thread) | tools/preflash.sh: all passed; my pal work stashed; boots clean; home check skips stopped and paused |
| 12 Dec 10:24 PM | dev ff092c9 (with d3358f5, c637955, e27ae6f) | Music opens as home only for music playing now (Sonos thread); Music Recent covers; swdraw at priority 6 and frame gaps in the perf log | tools/preflash.sh: all passed; built from the commit (my unfinished pal work stashed); boots clean; home check: stopped -> skip; wake word 2148 KB free |
| 12 Dec 10:14 PM | dev 14f637f (with e517da0) | Music Recent and Speakers on ui_card (Sonos thread); ui_card set_trail and main_label. Baseline build for the perf work | tools/preflash.sh: all passed; boots clean; wake word 2148 KB free, Music open 1898 KB |
| 12 Dec 10:10 PM | dev d2d1aa5 (with 40813e2) | ui_card and alerts on it; card press without a scaled layer (big objects 96%); a shadow under each equalizer bar; Music swipes not rebuilt mid-swipe (Sonos thread) | tools/preflash.sh: all passed; boots clean; wake word 2137 KB free, Music open 1895 KB (largest 1888) |
| 12 Dec 10:01 PM | dev c6f6d4e (with 081a20d, acf1742) | Question buffer per ask (given back after); Music flat colour when PSRAM is short; Now playing only for real music; test_ask reads the day's chat file | tools/preflash.sh: all passed; boots clean; wake word 2177 KB free (was 289), Music open 1934 KB (largest 1920). Bridge restart left to the owner. An ambient recording that had just started was cut off by the flash |
| 11 Dec 1:35 PM | dev c5c1abc (with 8fd7aeb) | Music idle return stays open; bands 138 KB; pal fade snapshot freed when covered | tools/preflash.sh: all passed; boots clean, 810 KB free; Music open 568 KB (largest 376) |
| 11 Dec 9:51 AM | dev 37945bd | Music Play fix; direct-control buffers smaller | tools/preflash.sh: all passed |
| 11 Dec 9:47 AM | dev d893941 | Frame meter (show fpsswipe), PSRAM marks at start-up and on panels | tools/preflash.sh: all passed |
| 11 Dec 9:00 AM | dev bc8aaff | Music talks to the Sonos speakers directly from the keychain (falls back to the Mac when internal RAM is low) | tools/preflash.sh: all passed |
| 11 Dec 8:51 AM | dev fec5ca6 | Music edge swipe (top/bottom edge opens chat/drawer mid-list), ui_drag_edge, every surface on ui_press / ui_drag, device tests on Device.swipe | tools/preflash.sh: all passed |
| 11 Dec 10:50 PM | dev 1791f7c | Cleanup only, no behaviour change: five unused fonts to firmware/attic, four functions nothing called removed, 20 merged branches deleted. Same size (2,847,104 bytes) | tools/preflash.sh: all passed; host 77, companion 138 |
| 11 Dec 10:37 PM | dev 6b516e9 | The red behind a dragged alert card shows (it was 0 px tall) and the card slides past its slot instead of being cut | tools/preflash.sh: all passed; alertdrag 49.5 fps |
| 11 Dec 10:33 PM | dev 10a905d, bridge reseeded | Alert cards as the mockup (line icon, source, time, Inter 20); red only in the gap with one bin; lighter dim behind Alerts (65%, chat keeps 50%); drawer names 14 px under icons; "quiet"/"loud" show hook for Incognito; keychain left in Incognito overnight | tools/preflash.sh: all passed |
| 11 Dec 9:46 PM | dev 276e403 | Round 3 from the test sheet: drawer gaps, alert at the top of Messages, Ask carries the alert, every screen back to the pal after a minute idle | tools/preflash.sh: all passed; alertdrag 45.8 fps |
| 11 Dec 8:29 PM | dev 682e4ce, bridge restarted | Alert stack: swipe-away cards, three buttons per alert type | tools/preflash.sh: all passed |
| 11 Dec 6:44 PM | dev 361b222, bridge restarted | Chat-only Watching: alerts, answers, drafts and new watches in Messages; Watching app manage-only; invite wording live | tools/preflash.sh: all passed |
| 11 Dec 6:41 PM | fix/boot-end-idle-close 5277f3b (dev before chat-only Watching) | A press that stops listening ends the conversation; Messages closes itself after a minute idle | tools/preflash.sh: all passed |
| 11 Dec 6:26 PM | test/batch-1210-evening 9332cc7 | Batch again: a draft turn with no words adds nothing (it replayed the last reply); a chime pick shows only the dots until it plays | tools/preflash.sh: all passed |
| 11 Dec 6:20 PM | test/batch-1210-evening d804cf8 | Batch again: alert bubble fixed width past 340 px so its last line shows (6:13 build still clipped it); invite alerts ask "Should I accept on your behalf?" (bridge, needs a bridge restart) | tools/preflash.sh: all passed |
| 11 Dec 6:13 PM | test/batch-1210-evening c28badd | Test batch: body text Inter Regular 26 everywhere; whole alert text in a scrolling area; chime on every listening start in Messages | tools/preflash.sh: all passed; device check list sent, results pending |
| 11 Dec 6:00 PM | (this commit) | Chat text Inter Regular 24 (was Medium 22); swiping away an idle chat is silent; 30 s to answer a draft holds; a long dictation isn't cut when the Mac's words lag | tools/preflash.sh: all passed |
| 11 Dec 5:50 PM | fffeae4 | Asks back to the original pause detection, a press can run 58 s, new words noticed past 200 characters | tools/preflash.sh: all passed |
| 11 Dec 5:34 PM | 29aeb59 | Drafts in chat, whole dictations, 30 s draft wait, plain-paragraph drafts, "Couldn't reach your Mac", near-field voice check (rolled back 5:50) | Bridge tests only (no simulation of the chime: missed the 15 s cancel) |
