<p align="center"><img src="docs/guide-images/readme-hero.webp" width="320" alt="The Puck: a round screen with Pip the penguin moving in front of the clock"></p>

<h1 align="center">Meet The Puck.</h1>
<p align="center"><b>The remote that talks back.</b><br>
Play music in any room, see who just pulled in, or ask for a drawing of a fox. Build it yourself from three parts.</p>

<p align="center"><a href="https://trainundrwater.github.io/puffs-keychain/guide.html"><b>See the showcase page ›</b></a> &nbsp;·&nbsp; <a href="docs/GUIDE.md">Full manual</a> &nbsp;·&nbsp; <a href="docs/BUILDING.md">Building it</a></p>

<p align="center"><img src="docs/guide-images/readme-screens.webp" width="760" alt="Five screens on The Puck: Now with the weather and a song, a question and answer in Messages, the face switcher, a drawing of a fox, and the time-only rest screen"></p>

## Contents

1. [What The Puck is](#what-the-puck-is)
2. [The device](#the-device)
   1. [Hardware: parts and assembly](#hardware-parts-and-assembly)
3. [Apps](#apps)
   1. [Messages](#messages)
   2. [Notes](#notes)
   3. [Faces](#faces)
   4. [Sonos](#sonos)
   5. [Cameras](#cameras)
   6. [Alerts](#alerts)
   7. [Settings](#settings)
4. [Talking to The Puck](#talking-to-the-puck)
5. [Privacy and security](#privacy-and-security)
6. [Automated unit tests](#automated-unit-tests)
7. [Harness and logging](#harness-and-logging) (for agents and reviewers)
8. [The Mac app](#the-mac-app)
9. [Syncing and flashing: Wi-Fi or USB](#syncing-and-flashing-wi-fi-or-usb)
10. [Install](#install)
11. [Tech specs](#tech-specs)
12. [Experimental: not in the shipped build](#experimental-not-in-the-shipped-build)
13. [All the docs](#all-the-docs)
14. [Release notes, credits and licences](#release-notes-credits-and-licences)

## What The Puck is

The Puck is a small round screen for around the house, named after its shape. It plays music on your Sonos, shows you what your Nest cameras see, keeps an eye on your mail, and answers out loud when you talk to it. It has a handful of characters to pick from. It's made of a few pieces that work together:

* **The Puck:** What you hold, about 51 mm across. A round touchscreen, two mics, a speaker and an optional buzz motor. Press the top button and talk.
* **The AI:** Anthropic or OpenAI, picked with one switch. With OpenAI, The Puck talks to GPT live, and your Mac looks things up for it. With Mac + Anthropic, your Mac turns your speech into text, asks Claude and makes the voice.
* **The Mac app:** A menu bar app that runs the bridge, which handles mail, calendar, cameras and voice notes. It turns each feature on or off.
* **Your home:** Your Sonos speakers, your Nest cameras, and your mail, calendar and to-dos.

You'll still see its first name, Puffs, in the repo's address, the Mac app, folder names and commands.

```
 The Puck  ──────Wi-Fi──>  Mac bridge (in the Mac app)  ──>  Anthropic (Claude)
   │                                     │
   │                                     ├──>  Sonos speakers (home Wi-Fi)
   │                                     ├──>  Nest cameras (Google Home)
   │                                     └──>  Mail, calendar, to-dos
   │
   └──── live call, when OpenAI is on ────>  OpenAI (GPT); the Mac sets it up and does the lookups
```

## The device

Build it with off-the-shelf parts from Amazon.

<p><img src="docs/guide-images/device-angle.webp" width="300" alt="The Waveshare round AMOLED board in its case"> <img src="docs/guide-images/battery.webp" width="260" alt="A LiPo battery"></p>

* **$85, three parts:** You're the key. No custom boards. No 3D printer. Optional upgrades add touch feedback and clearer sound (see [Hardware](#hardware-parts-and-assembly) below).
* **Buttons and gestures:** The top button talks and the side button rests. On home, swipe up for the apps and pull down for Now. Push firmly on home to switch faces. Every app slides up from the bottom, and a pull down takes it home. Swipe right to go back a page. In Sonos, the two buttons set the volume instead.
* **Home:** Your face, in front of the clock. The top of home stays empty unless something is live, and the weather card shows hourly and five-day forecasts.
* **Now:** Pull down on home for what matters now: your next event with a map and the drive time, or a fresh alert; the weather; and your music with a play button. Tap any of them to open it. Scroll up for brightness.
* **Rest and battery:** An 850 mAh battery fills the back of the case. Put it down and after a minute only the time is left, in dim grey. On battery the screen goes fully off 10 minutes later (3 at night); on the charger the time stays. A pick-up, a touch or a button wakes it. Resting on battery below 10%, it sleeps deeply until you charge it.

More: [the full manual](docs/GUIDE.md).

### Hardware: parts and assembly

**The base build (about $85):**

| Part | What it does | Price | Buy |
|---|---|---|---|
| Waveshare ESP32-S3 1.75″ round AMOLED, with case (B version) | The whole device: round touchscreen, two mics, speaker, microSD slot, motion sensor, battery charger | $53 | [Amazon](https://www.amazon.com/dp/B0F7XTJ7JW) |
| YTKavq 102535 LiPo, 850 mAh | Fills the back of the case. About 10 hours resting (measured); heavy use is closer to 2 to 3 hours (estimated) | $9 | [Amazon](https://www.amazon.com/s?k=YTKavq+102535) |
| SanDisk 32 GB microSD card, formatted FAT32 | The faces, chat history, voice notes and camera clips | $22 | [Amazon](https://www.amazon.com/dp/B00M55C0NS) |

**Optional upgrades:**

| Part | What it does | Buy |
|---|---|---|
| SparkFun Qwiic Haptic Driver (ROB-17590): a DA7280 driver and an LRA coin motor | iOS-style taps and buzzes | [SparkFun](https://www.sparkfun.com/products/17590) |
| SparkFun Qwiic to breadboard jumper cable (PRT-17912) and a right-angle male header (PRT-00553) | Connects the motor to the board's header | [Cable](https://www.sparkfun.com/products/17912), [header](https://www.sparkfun.com/products/553) |
| PUI Audio ASE02008MS-LW100-R speaker (20 × 20 mm, 8 Ω) | Clearer, fuller voice than the stock speaker | [DigiKey](https://www.digikey.com/en/products/result?keywords=ASE02008MS-LW100-R) |

**Putting it together:**

* **Battery:** Check that the red wire lines up with the `+` mark on the board's battery socket before you plug it in. A reversed battery can destroy the charger chip. The YTKavq cell comes with a larger PH2.0 plug, so solder a small MX1.25 plug onto it instead, red to `+`. To swap a reversed plug, lift the plug's latch with a needle and swap the two pins. The firmware charges it at 400 mA and stops at 4.1 V.
* **Speaker:** The PUI speaker has bare leads. Cut the stock speaker's leads and splice the PUI to the same colours, so the polarity is kept.
* **Haptic motor:** Four wires go into the 8-pin header on the back: ground, 3.3 V and two data pins. Never use the right-most pin (5 V). Tape the motor flat against the inside of the case, or you'll barely feel it. Wiring diagram and pin map: [HAPTIC.md](docs/HAPTIC.md).
* **Layout:** The battery covers most of the back, with the speaker beside it and the motor under the cell. Use tape, not hot glue, on the battery.

## Apps

Swipe up on home for the apps: Chat (Messages), Faces, Sonos, Cameras, Settings, Guide, Notes, Gallery, Force and Alerts. Each one slides up from the bottom, and a pull down takes it home.

| App | What it does | Talks to |
|---|---|---|
| [Messages](#messages) | Your chat with The Puck | Anthropic (Claude) through your Mac, or OpenAI (GPT) |
| [Notes](#notes) | Record a voice note or a meeting; read the write-up and tick off its to-dos | Your Mac, which writes it up with Claude |
| [Faces](#faces) | Pick the face on your screen | The microSD card |
| [Sonos](#sonos) | Play music on any room or group | Sonos speakers on your Wi-Fi |
| [Cameras](#cameras) | Your Nest cameras and today's events | Google Home, through your Mac |
| [Alerts](#alerts) | What needs you: to-dos and the things you asked it to watch for | Your lists and the web, through your Mac |
| Guide | A QR code that opens the showcase page | Nothing: it's built in |
| Gallery | The drawings The Puck made for you, full screen. Moving drawings play. Push one to delete it | OpenAI, when you change a drawing |
| Force | A test app for the firm push: teach it your press, practise, and pick how it feels | Your Mac, which works out the setting |
| [Settings](#settings) | Wi-Fi, sound, battery and the rest | The Puck and your Mac |

### Messages

<p align="center"><img src="docs/guide-images/chat.jpg" width="300" alt="A chat on The Puck"></p>

* **One place for every conversation:** Newest at the bottom, like iOS Messages. Tap Chat in the apps to open it, or just ask: the answer opens here. Pull down from the top to close it.
* **Everything lands here:** Answers, email drafts, drawings, and camera cards that you tap to replay.
* **Drawings:** Ask for a picture and a card waits in Messages with your whole request until it's ready. The drawing fills the screen once, then stays in the chat and in Gallery. Ask for a change while it's drawing and it starts over with both asks. Open one in Gallery and press the top button to change it by voice, or to email it to yourself.
* **Silent:** The pill at the top of the apps turns off chimes and spoken replies. Answers come as text only.

### Notes

Voice notes for an idea, a list or a whole meeting.

* **Start one:** Tap Notes in the apps, or ask The Puck to take a note or record a meeting. The Puck answers first, then the recording screen slides up.
* **While it records:** A white waveform and the time, with Pause. A note can run up to 4 hours. Pull down to use the rest of The Puck and it keeps recording, with a red pill at the top of every screen that brings you back. The side button darkens the screen and keeps recording, with a big clock for long meetings; a touch lights it again. The top button brings the note back, and a second press stops it.
* **Written up on your Mac:** Your Mac turns the recording into text with whisper.cpp, then writes it up: a title, a short summary for longer notes, and the to-dos it heard. Each note is a Markdown file in `~/Documents/Puffs/Notes`, so you can read and edit it in Obsidian too.
* **On The Puck:** The newest 30 notes as cards. Open one for its summary, to-dos you can tick (they're ticked on the Mac too), the transcript, and the recording to play back.
* **Ask about them:** "What were the to-dos from this morning's meeting?" The Puck looks through your notes to answer.

### Faces

<p align="center"><img src="docs/guide-images/readme-faces.webp" width="760" alt="Four screens on The Puck: Pip the penguin, Bramble the owl, Marky Skateboard and Ollie the otter, each in front of the clock"></p>

* **Who you can pick:** Pip the penguin, Bramble the owl, Marky Skateboard, Ollie the otter and more. The one you pick stands in front of the clock on home. Their face files aren't in this repository.
* **Tap to pick:** Each face plays its own loop on home. Push firmly on home to switch without opening the app, or to put one of your drawings there.
* **Make your own:** The steps are in [BUILDING.md](docs/BUILDING.md).

### Sonos

The Puck finds the Sonos speakers on your home Wi-Fi and controls them directly, with no Sonos account. To ask for any song by voice while your Mac is off, sign in to Sonos once with `companion/puffs_sonos_signin.py`.

<p align="center"><img src="docs/guide-images/readme-music.png" width="760" alt="Four Sonos screens: Now playing, the Speakers list, Recently played, and Controls"></p>

* **Now playing:** When music is on, raise The Puck to see the song and its cover.
* **Every room, any group:** Play in one room or group several. Tap the speaker names at the top of Now playing for a tile per room: tap a tile to join or leave, push one to control that room instead. Each room's tile fills with its volume and shows the percent.
* **Recently played:** Tap to start it again on the same speakers. Apple Music & Spotify, side by side. Works with your Mac off.
* **Volume ring:** Drag the ring around the edge of Now playing to set the volume. It stops at the limit set on your Mac. While Sonos is open, the top button turns it up and the side button turns it down, 2% a press; hold to keep going.
* **Controls:** Play, skip, shuffle and repeat. Or ask from home: "Play Debussy in the kitchen."

### Cameras

The Puck works with Google Nest cameras through Google Home. When one sees something, The Puck wakes, plays a short clip with one line on what happened, then goes back to what it was doing. You choose what counts: anything that moves (a burst from one camera is one alert), or only deliveries, and whether people your Mac recognises are skipped. Faces are checked on your Mac and never leave it.

<p align="center"><img src="docs/guide-images/readme-cameras.jpg" width="760" alt="Four camera screens: a Nest notification full screen, the notification list, a camera card in Messages, and telling The Puck that was you"></p>

* **Wakes up and shows you:** A short clip plays full screen, with one line on what happened.
* **Says what happened:** The AI you picked looks at pictures from the clip (OpenAI only if you allow pictures): a car pulling in, a UPS driver at the door. It never guesses who a person is.
* **The Cameras app:** Each camera's last picture, today's events, pause for an hour, and the settings: full screen or not, deliveries only, skip family, and quiet hours at night.
* **Just tell it:** On an alert, tell The Puck what it was ("that's us") and it remembers, so it won't bother you next time. Quiet at night.
* **Setup:** Google's Device Access for your Nest account, a one-time $5 fee paid to Google. Details: [CAMERAS.md](docs/CAMERAS.md).

### Alerts

* **What needs your attention:** To-dos and the things you asked it to watch for, newest on top. It doesn't check for new mail: ask "any new email?" when you want to know. The app's icon shows how many are waiting.
* **Clear them:** Swipe one away, or use Clear all. Undo stays up for 6 seconds.
* **Camera alerts aren't kept here:** They play full screen, then go. Today's events are in the Cameras app.
* **What The Puck keeps an eye on:** Ask it to watch for something on the web or in your to-dos, and pause or delete it later.

### Settings

<p align="center"><img src="docs/guide-images/settings.jpg" width="300" alt="Settings on The Puck"></p>

* **iOS-style pages:** Connectivity (Wi-Fi and the Mac), Appearance (brightness), Sound & voice (volume, boost, chime, voice), Battery and Device.
* **Battery:** The charge, voltage, where charging stops, USB power, the charge current and the charger chip's status.
* **Haptics:** A small motor inside gives iOS-style taps: a click as you press, soft detents as a slider moves, a buzz when something fails. Set Strength and Click volume, try every pattern in the Library, and make your own. Wiring and parts: [HAPTIC.md](docs/HAPTIC.md).

## Talking to The Puck

The Puck runs on Mac + Anthropic (Claude through your Mac) or on OpenAI (GPT): one switch in Settings, Voice, that powers every feature. You can talk to it from any screen.

* **Live with OpenAI:** A press starts a call. It listens the whole time, so there's nothing to send, and you can talk over it. Your words appear in a bubble as they arrive. Tap the stop button when you're done: The Puck sends what you said, lets the answer finish, then hangs up. If it heard you but caught no words, it asks you to say it again. It needs your own OpenAI API key, and OpenAI charges for each minute.

* **Just ask:** Press the top button, or tap the mic on home, and it answers out loud. Press again to send. Talk turn by turn, or press while it talks to cut in.
* **Learns as you use it:** Tell it once and it remembers.
* **Reminders and timers (live with OpenAI):** "Remind me at 5 to call the plumber" or "set a timer for 20 minutes". The Puck keeps them itself, up to 20, over a restart and with your Mac off. They don't repeat. Between 9:30 PM and 7 AM one only makes a sound if you set it for then.
* **Notices your day:** Ask about your day and it can point out a last or first day of something, and suggest one place to go with its card.
* **Takes notes:** "Take a note" starts a voice note; ask about your notes any time. See [Notes](#notes).
* **Draws for you:** Ask for a picture and it lands in Messages and Gallery.
* **Writes your emails:** In your style, saved as a draft. Edit it by voice, then send it yourself. The one thing The Puck sends by itself is a picture you ask for, to you or to people on your own list.
* **Great with kids:** Playful, patient, and honest that it's an AI.

## Privacy and security

* **Your voice stays private:** The mics open only when you press the top button or tap the mic. With Mac + Anthropic, speech becomes text on your own Mac (whisper.cpp), and only that text goes to Claude. With OpenAI, live sound goes from The Puck to OpenAI for as long as the call lasts.
* **Voice notes:** The recording is turned into text on your Mac, and only that text goes to Anthropic (Claude) to write the title, summary and to-dos, whichever provider you picked. If you ask about a note in chat while OpenAI is on, that note's text goes to OpenAI.
* **What the model sees:** Your notes, mail, calendar and camera clips are kept on your Mac. What a question needs from them goes to the provider you chose, Anthropic or OpenAI. So do pictures from a camera clip, to say what happened, after your Mac's own face check. OpenAI gets pictures only if you allow it.
* **Talks to your Mac:** The Puck talks to your Mac over home Wi-Fi, with signed requests. During an OpenAI call it also talks to OpenAI directly.
* **With your Mac off (optional):** With OpenAI on, The Puck can read your Fastmail mail and calendar itself, save drafts and email a drawing. It can also change a draft, answer an invite after you say yes, and change your lists and notes. Those newer ones have only been tried in tests so far. You make two sign-ins just for it (`tools/puffs_fastmail.py setup`). Its own software never deletes mail and only sends drawings, to you or people on your list, ten a day. **Those sign-ins are kept in The Puck's memory without encryption,** so if it's lost or stolen, remove both at Fastmail.
* **Locked down on the Mac:** The bridge and the voices run in a macOS sandbox, limited to one folder. Sign-ins live in the macOS Keychain. Every Python package is pinned and hash-checked.
* **Nothing secret in the repo:** Wi-Fi details and keys live in files git ignores, and a secret scan runs before every push.

## Automated unit tests

* **A gate before every flash:** `tools/preflash.sh` runs the host tests and the Mac bridge's tests. Any failure stops the flash.
* **Every bug gets a test:** Each fixed bug gets a regression test so it stays fixed.
* **On a real puck:** On-device tests press, swipe and talk like a person would, plus a chaos monkey that hunts for what breaks.
* **With no cable:** A light screen test runs over Wi-Fi: it opens and scrolls each screen, including the camera player, and reports how smooth each one is. It never taps, plays a sound, speaks or clears an alert, and a touch stops it.
* More: [tests/README.md](tests/README.md), and [Harness and logging](#harness-and-logging) below for how it all fits together.

## Harness and logging

How The Puck records what it does, how problems are found from those records, and how changes are tested. It's written for coding agents first, and for people reviewing the code. In the code, The Puck is still called Puffs or "the keychain".

> **What's in this repository:** All of it: the firmware's logging, the Mac's copy of the log, the tests, the speed report, the screen pass, and the bug-finding harness in `tools/harness/`. The full logs, the harness's results and its screenshots stay on the Mac.

**On this page:** [The short version](#the-short-version) · [Where everything is](#where-everything-is) · [The logs](#the-logs) · [Reading battery.log](#reading-batterylog) · [How a line travels](#how-a-line-travels) · [Crashes and freezes](#crashes-and-freezes) · [Privacy in the logs](#privacy-in-the-logs) · [The checks, layer by layer](#the-checks-layer-by-layer) · [The bug-finding harness](#the-bug-finding-harness) · [Stutter and low-memory triggers](#stutter-and-low-memory-triggers) · [Measuring speed](#measuring-speed) · [How we approach a problem](#how-we-approach-a-problem) · [Recipes](#recipes) · [Known gaps](#known-gaps)

### The short version

```
 real use  ──> use_log() ─────┐
 a script  ──> screen_pass.c ─┴─> battery.log on the card ──> the Mac's copy
                                                                   │
        ┌──────────────────────────┬───────────────────────────────┤
  fps_report.py              harness.py look                    watch.py
  speed                      known bugs, daily                  stutters and memory, hourly
        └──────────────────────────┴───────────────────────────────┤
                                                                   ▼
 the next install <── preflash.sh <── test and fix <── one issue per cause
```

* **The log is the evidence:** The Puck can't be watched all day, so it writes one line for each thing that matters: every timed animation, every call, every restart, and its memory once a minute.
* **The harness only finds:** It reads the log, runs the tests and says what it saw. It never fixes or installs anything.
* **Silence is never a pass:** Something that didn't come up is "untested", not "fine". This one rule shapes most of the design.
* **Every bug leaves three things behind:** a regression test, a line in the log that would show it again, and a check that reads that line.

Rules that are easy to break without knowing:

* Don't open The Puck's USB serial port to read logs in normal use: it restarts The Puck. Use the Mac's copy.
* Don't log from inside a hot path with anything other than `use_log()`. It only copies a short string, and never waits for the card.
* Don't put what someone said, a name or a message in a log line. Use an id, a count, a time or yes/no.
* Don't change the wording of a log line without searching for what reads it. The readers are regular expressions.
* Don't drive The Puck remotely while someone is using it. The firmware refuses for 2 minutes after a touch, a button, undocking or a call (`owner_guard.h`), and a script should stop at the first refusal.

### Where everything is

| Path | What it does |
|---|---|
| `firmware/main/use_log.c` | The queue any task can write a line to |
| `firmware/main/main.c` (the `battery.log` part) | Stamps lines, writes the once-a-minute `tick`, saves to the card, sends to the Mac |
| `firmware/main/storage.c` | The card's writer task, `events.log`, and swapping full files out |
| `firmware/main/batlog_push_logic.c` | What waits for the Mac, and what is dropped when it can't |
| `firmware/main/batlog_tail_logic.c` | The last 2 KB of the log, kept through a freeze |
| `firmware/main/ui_meas.c` | Times one animation and logs its frames |
| `firmware/main/iram_trip.c` | Says what was running when internal memory got low |
| `firmware/main/freeze_snap.c` | Where each important task was when The Puck froze |
| `firmware/main/screen_pass.c` | The scripted, silent tour of the screens |
| `companion/puffs_sync.py` | The Mac's copy of the log, and one file per day |
| `companion/puffs_bridge.py` (`/batlog`) | Takes The Puck's lines, and passes back "run a screen pass" |
| `tools/fps_report.py` | Speed per screen and per version, buzzes, calls and OpenAI requests |
| `tools/screen_pass.py`, `tools/tear_pass.sh` | Start a screen pass; run the tear test |
| `tools/battery_report.py` | Battery used per hour in each kind of rest |
| `tools/puffs_events.py`, `tools/puffs_screen.py` | Read `events.log`; save a picture of the screen |
| `tools/preflash.sh`, `tools/preflash_tests.sh` | The gate before every install |
| `tests/host/`, `companion/tests/`, `tests/device/` | The tests |
| `tools/harness/` | The bug-finding harness |

### The logs

**On The Puck's card, in `/puffs`:**

| File | What's in it | Size limit |
|---|---|---|
| `battery.log` | Nearly everything: the minute tick, speed, calls, camera, drawings, memory, start-up. It began as a battery test and kept the name | 512 KB, then it becomes `battery.log.old`; one old copy |
| `events.log` | Starts, crashes, Wi-Fi, power and failed recordings. For working out what happened when nothing else survived | 256 KB, then `events.old`; one old copy |

**On the Mac:**

| File | What's in it | How long it's kept |
|---|---|---|
| `~/Documents/Puffs/Logs/puffs-battery.log` | The Mac's copy of `battery.log`. **Every other tool reads this one** | Replaced by the card's own log every 30 minutes when The Puck can be reached, so it goes back about a day |
| `~/Documents/Puffs/Logs/battery-days/puffs-battery-YYYY-MM-DD.log` | The same lines, one file a day (Pacific time), each line once | 60 days or 100 MB |
| `~/Documents/Puffs/Logs/live-calls.jsonl` | One line per live call: times, counts, tool names and cost | The last 1,000 calls |
| `~/Documents/Puffs/Logs/openai-requests.jsonl` | One line per OpenAI request outside a call: ids, times, limits, tokens and cost | 2 MB, then one old copy |
| `~/Library/Logs/puffs-bridge.log` | What the Mac bridge did | Not trimmed |

For anything older than a day, use the day files. The main copy will have lost it.

### Reading battery.log

Every line has the same shape: local time, seconds since start-up, then the text.

```
2026-01-15 09:30:00 +3600s tick 82% 3950mV usb 0 chg 0 stage awake wifi 1 rssi -58 cpu 240 bright 60 mic 0 amp 0 iram 61 low 34 blk 31 ble off psram 1510 pblk 896 nap 0 taps 4 mstk 2100
2026-01-15 09:30:12 +3612s sheet messages on pals: 34.0 fps (17 frames in 500 ms, max 38 ms; ...)
```

(Made-up examples, in the real format.)

**Two traps when parsing:**

* **The clock isn't set at start-up.** The first lines after a start carry `-` instead of a time, or a time in UTC. Trust the `+N s` part, and work out the real time from the next good line of the same start. `logwatch.parse()` does this, and `file_battery_days()` in `puffs_sync.py` handles it for the day files. Skipping `-` lines once merged two starts into one and invented a bug.
* **Lines can arrive twice.** If The Puck doesn't hear the Mac's "ok" it sends the same lines again. The Mac removes the overlap, but a reader shouldn't assume two equal starts are two restarts.

**The tick.** Once a minute, and the backbone of every trend:

| Field | Meaning |
|---|---|
| `82%`, `3950mV`, `usb`, `chg` | Battery level, voltage, on USB power, charging |
| `stage` | `awake`, `zzz` (resting with the Z's) or `dot` (the green dot) |
| `wifi`, `rssi` | Connected or not, and the signal in dBm (0 when off) |
| `cpu`, `bright`, `mic`, `amp` | Processor speed in MHz, screen brightness, microphones on, speaker amplifier on |
| `iram`, `low`, `blk` | Fast (internal) memory in KB: free now, **the lowest since start-up**, and the largest single piece |
| `psram`, `pblk` | Slow (external) memory in KB: free now, and the largest single piece |
| `ble` | Bluetooth's state |
| `nap` | Percent of that minute spent asleep under the green dot |
| `taps` | Quick buzzes in that minute |
| `mstk` | Bytes the main task's stack has never used. Close to 0 means a crash is near |

`low` never goes back up until a restart, so a low number tells you it happened, not when. The largest piece matters as much as the total: a full-size picture needs 421 KB in one piece, and fails with a megabyte free if no piece is that big.

**Lines by their first words.** The common ones, and what to look for:

| Starts with | Says | Look for |
|---|---|---|
| `boot (wake reason N) build X` | A start, and which version. Everything after it belongs to that version | Starts nobody asked for |
| `reset reason ...` | Why the chip restarted, with the last crash's task and address | `panic`, any `wdt`, `brownout` |
| `power chip: on by ..., off by ...` | The power chip's own record of who switched it on and off | `off by 0x00` after a power-on: the battery's connection went |
| `<screen>: N fps, ...` | One timed animation (see [Measuring speed](#measuring-speed)) | A slow `max`, not only a low average |
| `iram low`, `iram low+` | Fast memory went under 12 KB (once per start), or reached a new low under 16 KB, with what was running | Which parts are on in every one |
| `stacks left ...` | The unused stack of each task, once an hour | Under 700 bytes |
| `psram rescue: N failed allocs` | A request for slow memory was refused, and the reserve was used | The size asked for against the largest piece |
| `card: face ...` | Card reads in the last minute, the slowest one, and recordings waiting | Reads of a second or more |
| `pal: ...`, `face ...` | A face loading, playing its loop, or giving its memory to another screen | `no room`, `didn't read`, `not shown` |
| `live call:`, `live end:`, `live words:`, `live mem` | One call: connecting, gaps in the sound, your turns heard and shown, memory | `up` at 0 or less, lost sound, heard more than shown |
| `tell puffs:` | One "Add context" on a camera alert, from the press to the end | Heard 0 after someone spoke |
| `vnote id=...` | One voice note, however it ended. The Mac writes `vnote-mac` with the same id | `saved=no`, `lost_ms` over 0 |
| `camera alert`, `camera clip` | An alert arriving, and a clip's frames | `no picture`, `never started` |
| `drawing ...`, `gallery: ...` | A drawing being made, shown and opened | `failed`, `no room`, `stays still` |
| `buzz: ...`, `buzz slow / cut short / fault` | The minute's buzzes, and each one that went wrong | Any line of the second kind |
| `...: fault: ...` | The Puck noticed something wrong by itself. At most one per kind every 10 minutes (`fail_log.h`) | All of them |
| `st begin` to `st end` | A screen pass. **Not real use:** leave it out of real-use numbers | `st aborted`, `refused` |
| `use log: N lines dropped`, `batlog push: N lines left out` | The log itself lost lines | Don't call anything after it proven |

### How a line travels

1. **Any task calls `use_log("...")`.** The line is copied into a queue in slow memory: 24 lines of up to 159 characters. A full queue drops the line and counts it. A call's few summary lines use `use_log_keep()`, which has 16 more places of its own, because calls tend to end in the same busy second as something else.
2. **The main loop takes the lines out** when it reads the battery (about every 2 seconds), adds the time, and keeps them in a 6 KB buffer.
3. **To the card, every 5 minutes**, and also with each send to the Mac, when the buffer fills, before a restart for an update, before deep sleep and before a low-battery power-off. A separate writer task does the actual write. The main loop never waits for the card: when it did, a slow card looked like a freeze and The Puck restarted itself.
4. **To the Mac, every 2 minutes** while Wi-Fi is up, by `POST /batlog`. It goes early (at most every 20 seconds) once half of its 15 KB buffer is waiting. When the Mac is away, the newest whole lines are kept, and the number left out is logged when there's room again.
5. **The Mac checks and appends.** It takes signed requests of whole text lines, up to 16 KB, skips what it already has, and files each line in its day file.
6. **Every 30 minutes the Mac copies the card's whole log** and replaces its own. A hole in the Mac's copy can therefore fill in later, so a gap only counts as lost after 40 minutes.

The Puck sends to the Mac, and not the other way round, because a resting puck has Wi-Fi off and can't be reached. The same reply carries requests back: `ok selftest 2` means "run two rounds of the screen pass".

### Crashes and freezes

| What happens | What The Puck does | Where to look |
|---|---|---|
| **Crash** (a panic or a chip watchdog) | Saves a core dump to flash and restarts. The next start logs the task, the address and the call chain, once | `reset reason ...; last crash in task ...` and `crash detail:` in `battery.log`. For the full dump, `idf.py coredump-info` over USB |
| **Freeze** (the main loop stuck for 20 seconds) | Notes the step it was in, who held the display lock and where eight tasks were, then restarts | `boot: restarted after a freeze, N ms in '<step>'`, then `was:` lines with the last 2 KB of the log. Task positions are in `events.log` |
| **Freezes in a row** | After one, home falls back to the built-in set of faces. After two, no face is read from the card, so Wi-Fi and updates come up and the loop can be fixed | `(N in a row)` |
| **Power loss** | Nothing can be saved | `reset reason poweron`, and the `power chip:` line |
| **A bad update** | A new version is marked good after 60 seconds up with Wi-Fi. If it fails before that, the one before it comes back | `ota: ...` lines, and [OTA.md](docs/OTA.md) |

The freeze record lives in RTC memory, which survives a restart but not a power loss. It needs no card, because the card is sometimes what froze. The Mac bridge also writes a warning to its own log when it sees a new freeze.

To turn an address into a line of code, use the `.elf` file from the **same build**: `xtensa-esp32s3-elf-addr2line -pfiaC -e puffs.elf 0x42001234`.

### Privacy in the logs

The logs stay on the card and on your Mac, and no code here sends them anywhere else. A coding agent you ask to read them does see what's in them. The only pieces in this repository are a few test extracts in `docs/perf/`.

* **The rule:** Ids, counts, times, sizes and yes/no. Never what was said, a message, a mail subject or a person's name.
* **The exceptions in `battery.log`:** A `drawing "..."` line holds the subject of the drawing, as asked, which is how the same drawing made twice is spotted. Face lines hold the face's file name, which may be a person's.
* **`events.log` holds your Wi-Fi network's name and The Puck's local address.** Remove both before pasting any of it into an issue.
* **`puffs-bridge.log` is the most private one.** It can hold camera names and what an alert said. Treat it like the clips themselves.
* **The harness's results** hold sentences written in the code, plus times, counts and the file names of faces. The log lines it keeps around a problem (`evidence/`) and its screenshots (`shots/`) can show real content, so they stay on the Mac.
* **Before sharing a log:** read it. "The rule says it's clean" isn't enough.

### The checks, layer by layer

| Layer | Runs on | Catches | When |
|---|---|---|---|
| Host tests, `tests/host/` | The Mac. The C logic files are compiled and called from Python; other tests check the source for a pattern that must stay | Decisions, limits, parsing, and mistakes made before | Every install |
| Bridge tests, `companion/tests/` | The Mac | Mail, cameras, Sonos, voice notes, calls, the sandbox | Every install |
| Device tests, `tests/device/` | A real puck with a debug build | Listening, chat and gestures, plus random "chaos" runs with a seed that can be replayed | By hand, with a debug build |
| Screen pass, `screen_pass.c` | The Puck in normal use | Screens that don't open, slow animations, memory lows | When started from the Mac |
| Bug-finding harness | The Mac, reading the log | Known bugs coming back in real use | Daily |

**The gate: `tools/preflash.sh`.** Each step stops the install if it fails:

1. The build is there and comes from this exact commit (`check_image_fresh.py`).
2. It has the settings it should (`check_build_config.py`).
3. A fresh build folder gives the same settings, so none exist only on one Mac (`check_regen.py`).
4. The downloaded components are the pinned ones (`check_fw_lock.py`).
5. The host and bridge tests pass (`preflash_tests.sh`, up to six at a time). A pass is stamped with the commit's tree, and reused only for that same, clean tree.
6. The real-use speed report is printed. This one informs and never blocks.

**Why so many files end in `_logic.c`:** The decision is kept apart from the hardware, so it can be tested on the Mac in milliseconds. New firmware behaviour should follow the same split: a pure `thing_logic.c` that is given the time and the state, and a thin `thing.c` that does what it says.

**The screen pass.** `python3 tools/screen_pass.py arm --rounds 2` asks for it, and `python3 tools/screen_pass.py summary --since 09:30` reads the results. The Puck starts it only on the charger, after 2 minutes untouched, outside quiet hours (9:30 PM to 7 AM), and within 10 minutes of being asked. It makes no sound and answers nothing. A touch, button or call ends it for good: it never starts again by itself.

### The bug-finding harness

It looks for every bug that has bitten The Puck before, and says what it saw.

| File | Job |
|---|---|
| `bugs.json` | The list: each bug in plain words, what it felt like, when it happened, and which checks, tests and screen-pass steps would catch it |
| `logwatch.py` | Reads `battery.log`; one function per kind of trouble |
| `tellpuffs.py`, `voicenotes.py` | Follow one action from start to finish, across The Puck and the Mac |
| `unit_tests.py` | Runs every test file against copies of the exact commits on The Puck and the Mac |
| `puffs_run.py` | Decides if The Puck may be used, starts the screen pass, and looks for proof of each step |
| `trends.py` | Compares versions, with real use and the screen pass kept apart |
| `issues.py` | The issue log: one entry per bug, from found to closed |
| `watch.py` | [Stutters and low memory](#stutter-and-low-memory-triggers) |
| `test_harness.py` | The harness's own tests: bad days that must be found |

```bash
python3 -B tools/harness/harness.py look --mac <commit>     # read the log, run the tests, write the results
python3 -B tools/harness/harness.py puffs --rounds 2        # the silent run on The Puck
python3 -B tools/harness/harness.py issues                  # what's new and needs someone
python3 -B tools/harness/harness.py sent <id> --note "..."  # someone has it
python3 -B tools/harness/harness.py report --mac <commit>   # put the results together again, run nothing
```

`<commit>` is the version the Mac bridge runs. The Puck's own version is read from its log.

**What each result means:**

| State | When | What it doesn't mean |
|---|---|---|
| `problem` | It went wrong on the version that's on The Puck now, or one of its tests fails, or its issue is still open | |
| `quiet` | It went wrong on an earlier version, came up on this one, and gave no trouble | Not proof that it's fixed |
| `fine` | It came up on this version, and never went wrong in the log | Only as far back as the log goes |
| `untested` | It hasn't come up on this version | **Never counted as fine, even when its tests pass** |

**How an issue lives:**

```
 found ──> new ──> sent ─────> closed      sent:    someone is looking
            ▲  └─> waiting ──> closed      waiting: known, the fix comes later
            │
            └── a new kind of trouble, or it came back after closing
```

* One issue per bug, however often it happens. The numbers are removed before comparing, so "for 30 min" and "for 74 min" are the same trouble.
* It goes back to `new` only when a kind of trouble appears that wasn't seen before, or when it returns after being closed. A bug marked `every` in `bugs.json` is sent each time.
* **A new version doesn't close anything.** It takes two runs in which the bug came up and behaved, on a newer version that has been on for 6 hours or more.

**The limits it uses today** (all in `logwatch.py`, unless noted):

| Check | A problem when |
|---|---|
| Fast memory | The lowest is under 10 KB |
| Memory in pieces | No piece of 421 KB for 5 minutes or more |
| Memory leak | More than 3 KB an hour lost while resting, over 2 hours or more, and 8 KB in all |
| Stacks | A task has under 700 bytes left |
| Card | One read takes a second or more, or 50 recordings are waiting |
| Face after a camera clip | Away for more than 5 seconds while home is in view |
| Camera clip | Under 3 fps |
| Call | Never connects, or takes over 3.5 seconds; any lost sound; 5 or more gaps |
| Wi-Fi | -80 dBm or worse for 10 minutes |
| Battery | More than 3% an hour at rest, over 3 hours or more |
| Buzz | Cut short, faulty, or more than 40 ms over its planned length |
| Screens | The median of 3 or more timings is under its floor: 25 fps for the app drawer, Alerts and Settings, 20 for Gallery and the camera player opening, 18 for Messages |
| Faces | Under 90% of the speed the face was made for, over 3 loops or more |
| The log itself | Lines dropped, or a silence of over 75 seconds within one start |
| Trends (`trends.py`) | A screen 15% slower than the last five versions, or clearly less memory. The first day is a note, a second day is a bug |

**The silent run.** `puffs_run.py` is stricter than the firmware. It won't start:

* between 9:10 PM and 7 AM
* when The Puck is off its charger, or hasn't been heard from in 5 minutes
* within 10 minutes of a start, or of a face upload
* when anyone used The Puck in the last 3 minutes, or Music is open
* when something else holds the lock file (an install takes it too)

Afterwards it looks for **proof**: a line that only the real screen writes. The command having been sent isn't proof. A Gallery test once looked fine while opening nothing. A step with no proof gets a screenshot, unless someone has picked The Puck up since.

### Stutter and low-memory triggers

**(New on 29 December 2026, so the limits may still move.)** `watch.py` runs every hour from 7:12 AM to 9:12 PM. It reads only the log, so it can't cause a stutter itself. These open an investigation without anyone asking:

| Trigger | Opens when | Left out on purpose |
|---|---|---|
| Stutter | One picture of a movement took 150 ms or more, or the whole movement ran at 7 fps or less because of drawing | The wait before the first picture, a finger that barely moved, camera clips and moving drawings |
| Broken sound | Any gap in the listening chime, the chime taking over 10% longer to play than it should (something cut in between its pieces), or 10 or more gaps in the voice | |
| Fast memory | Under 20 KB free, or no piece of 12 KB | |
| Slow memory | A request of 100 KB or more was refused and still doesn't fit after memory is freed, or no piece of 200 KB is left, or Alerts had no room for its picture and was drawn live | A screenshot's large request to fast memory, which falls back to strips |

* **Why the slowest picture and not the average:** A movement that averaged over 17 fps once hid a stop of half a second. The average looked passable, but the freeze was plain to see.
* **One cause, one investigation:** Things within 90 seconds of each other are one moment. A cause that's already open is counted, not opened again.
* **Our own tests don't count:** Lines from a screen pass, a practice call or a screenshot are skipped.
* **Closing:** `watch.py fixed "<cause>" --build <commit> --note "..."`. It opens again if it happens after that.
* **Not fixed, cause unknown:** `watch.py again "<cause>" --note "..."`. The next time it happens is investigated again, not only counted. Don't mark a cause fixed because it went quiet.
* **What it can't see yet:** a stop *between* two pictures. It only sees a picture that was slow to draw.

These limits are tighter than the daily check's on purpose. The daily check asks "is this broken?", and this one asks "is this about to be?"

### Measuring speed

* **Speed is reported in fps**, and only while something moves. Waiting for data to load is logged separately and never mixed in.
* **`ui_meas_begin("name")` and `ui_meas_end("name")`** around an animation are enough to get a line. Anything under 60 ms is ignored, and only one measurement runs at a time.

```
gallery grow: 32.0 fps, 210 kpx/fr (16 frames in 500 ms, max 41 ms, first 30 ms; render 430 ms: draw 330, flush wait 100)
```

| Part | What it tells you |
|---|---|
| `max` | The slowest picture. This is the stutter people feel |
| `first` | The wait before anything moved. A loading problem, not a drawing one |
| `kpx/fr` | Thousands of pixels redrawn per picture. High means too much of the screen is redrawn |
| `draw` | Time spent drawing. High: draw less, or keep the result |
| `flush wait` | Time waiting for the link to the screen. High: send fewer pixels. Faster drawing won't help |
| Low fps with little `render` | Nothing was drawing. The finger was still, or something held the display lock |

`python3 tools/fps_report.py` gives each screen's median and worst tenth, per version. It flags a change of 9% or more when both versions have 3 timings, and five Faces and Gallery movements have a fixed reference they may not fall below.

**Comparing fairly:**

* Compare the same movement only. Opening and closing the app drawer redraw very different amounts, and mixing them once looked like a slowdown that was mostly not there.
* Keep real use and scripted runs apart.
* When what's measured changes, give the line a new name. Otherwise the old and new numbers get compared.
* Two or three runs are enough for a direction. Ship a clear gain, and measure the next thing.

### How we approach a problem

**1. Find out what happened, from the log.** Go to the minute it happened. Read the lines before it, not only the bad one. Check which version was on: the last `boot ... build` line above it. Then look for what happened at the same moment: a call, a drawing being saved, weak Wi-Fi, low memory.

**2. Say what's known and what's a guess.** "Most likely the power button" is a fine finding when it's labelled. A guess written as a fact costs the next person hours.

**3. Suspect the check too.** Several "bugs" turned out to be the harness misreading a line. Read the raw lines before reporting anything.

**4. Pick the fix by walking down this ladder, and stop at the first step that works:**

1. **Remove.** Why does this work exist at all? Can the cause be deleted?
2. **Do it once.** Can it happen at build time, at start-up, or when the thing is created?
3. **Do less.** Only what changed, only what's visible.
4. **Remember.** Keep the result.
5. **Only then make the same work faster.**

Say which step you stopped at, and why the ones above it don't work. If you can't write that line, the plan isn't ready.

**5. Look for the same cause elsewhere.** A mistake on one screen is usually on its neighbours too.

**6. Fix only what was reported.** Leave working behaviour alone, and name the price of every gain: a faster screen that takes 10 KB of fast memory isn't free.

**7. Prove it on The Puck.** Tests passing isn't the same as working. Look for a line that only the new version can write, take a screenshot for anything visual, and then let the harness close the issue after real use.

**A worked example.** The Puck restarted over and over before reaching Wi-Fi:

* **It looked like** the update installed just before it. It wasn't: the version before it, put back automatically, restarted too.
* **The start-up log said** the main loop was stuck waiting for the card. It was counting saved recordings while the face was being read from the same card.
* **The likely reason** was thousands of old recordings that nothing had collected. Why it began that day was never proven, and the notes say so.
* **The fix was steps 1 and 3, remove and do less:** the main loop doesn't touch the card for this any more, and the count stops at 500.
* **What stayed behind:** simpler faces after a freeze, a `card:` line every minute, a warning on the Mac when recordings pile up, and tests.

### Recipes

**Add a log line**

* Use `use_log("area: what happened, %d ms", ms)`. Start with the area's existing first word, and keep it under 160 characters.
* Write one line when a thing ends, not one per frame or per step.
* Log the failures and the cancelled ones too. A feature that only logs success looks perfect.
* Something that should never happen gets `area: fault: ...` through `fail_due()`, so it can't flood the log.
* If the Mac does half the work, both sides log the same id.

**Fix a bug**

* Write a test that fails first, named after what went wrong: `tests/host/test_<bug>.py`, or `companion/tests/test_<bug>.py`.
* Both kinds are found by name, so there is no list to add yours to. They run before every install: a test must never touch the running bridge, the network, mail, speakers or The Puck.
* If nothing in the log would have shown the bug, add the line that would.
* Add it to `bugs.json` with a check in `logwatch.py`, and a sample of the bad line in `test_harness.py`.
* Run `tools/preflash.sh`.

**Add a feature**

* Before the first install: a short test plan, tests for the odd cases, one log line per use (including failed and cancelled), a visible success or failure on The Puck, and its checks in the harness.

**Review a change**, and ask:

* Would the log show it if this broke in someone's hand?
* Does anything wait for the card, the network or the display lock on the main loop?
* What does it take from fast memory, and does it give it back?
* Does it change the words of a log line that something reads?
* Which step of the ladder is this, and was a higher one possible?

### Known gaps

* **A thing that never happened leaves no line.** A camera alert that never arrived, or a swipe that did nothing, can't be found in the log. Only tests and the screen pass cover those.
* **Tearing, and true colours, can't be seen in a screenshot.** The picture is taken before it reaches the glass. `tear_pass.sh` estimates the risk of tearing; a photo settles it.
* **A power loss takes the last lines with it:** about 2 minutes' worth with Wi-Fi up, up to 5 without.
* **The screen pass and the tear test leave Music out**, because a stray touch there would reach real speakers.
* **The harness checks that a camera note was kept, not that it's right.** It never reads the note.

## The Mac app

<p align="center"><img src="docs/guide-images/readme-mac.jpg" width="760" alt="The menu bar app, next to The Puck"></p>

* **The menu bar app:** A dot that tells you how it's doing: green when it's answering, orange while it starts, red if it's stuck, grey when you stopped it. Start, Stop and Restart in one click. More: [mac/README.md](mac/README.md).
* **Anthropic or OpenAI, one tap:** Pick what The Puck runs on, and turn cameras and away access on or off. Pause cameras for an hour without a restart.
* **The Mac bridge:** Speech to text with whisper.cpp, answers from Claude, voices made on your Mac, plus mail, calendar, Sonos and cameras when you ask. With OpenAI on, it sets up each live call and answers GPT's lookups; your API key stays on the Mac. More: [companion/README.md](companion/README.md).
* **Away from home:** Reach your Mac from your phone's hotspot, with signed, sealed requests. Off until you set it up: [AWAY.md](docs/AWAY.md).
* **A monthly budget:** Anthropic and OpenAI each have their own estimated limit, $15 a month each unless you change it, and The Puck stops using one when it reaches its limit. What The Puck spends at OpenAI with your Mac off counts toward the same OpenAI limit.

## Syncing and flashing: Wi-Fi or USB

| | Over Wi-Fi | Over USB |
|---|---|---|
| Everyday sync (answers, notifications, notes) | Yes, the normal way | No |
| Flashing new firmware | Yes, with automatic rollback | Yes: the first time, and as a backup |
| Battery log | Yes, into `~/Documents/Puffs/Logs` | Yes |
| Event log and screen captures, for debugging | Yes | Yes |

* **Everyday sync:** The Puck checks in with your Mac over home Wi-Fi. At home the Mac holds each check open until something changes, so news arrives at once. On battery, Wi-Fi stays on lightly by day while it rests, so a camera alert arrives in seconds; away from your Mac it checks in every 5 minutes, and overnight once an hour.
* **Voice notes:** Recorded on The Puck and kept on its card until your Mac has them. When your Mac is asleep, The Puck hands them over as soon as it answers again. They're transcribed and written up there, as Markdown in `~/Documents/Puffs/Notes`.
* **Flashing over USB:** The first flash, and the backup: [FLASHING.md](docs/FLASHING.md).
* **Flashing over Wi-Fi:** No cable. The new build goes into a second slot, and if it doesn't start cleanly The Puck goes back to the one before: [OTA.md](docs/OTA.md).
* **The microSD card:** The faces, chat history, voice notes, drawings, and camera clips (kept for 48 hours).

## Install

Plan on about an hour the first time, most of it waiting for downloads. Everything is built from this repo on your Mac: there's no download-and-run installer yet.

**What you need:** A Mac, a USB-C cable that carries data (not a charge-only one), an Anthropic account (Claude) or your own OpenAI API key, a 2.4 GHz home Wi-Fi network, and the parts listed under [Hardware](#hardware-parts-and-assembly), put together.

### 1. Get the code and the tools (once, about 30 minutes)

```bash
git clone https://github.com/TrainUndrwater/puffs-keychain.git ~/puffs-keychain
xcode-select --install                          # Apple's command-line tools
brew install cmake ninja dfu-util python3 whisper-cpp
mkdir -p ~/esp && cd ~/esp
git clone -b v5.5.5 --recursive https://github.com/espressif/esp-idf.git
cd ~/esp/esp-idf && ./install.sh esp32s3        # Espressif's toolchain for the chip
```

No USB drivers are needed: the Mac sees the board as `/dev/cu.usbmodem…`.

### 2. Add your private settings

```bash
cd ~/puffs-keychain
cp firmware/config/secrets.cfg.example firmware/config/secrets.cfg
open -e firmware/config/secrets.cfg             # Wi-Fi name and password, and your Mac's address
python3 tools/set_sync_token.py                 # makes the key The Puck and the Mac share
```

* Your Mac's address looks like `http://your-mac.local:8765`. The name is in System Settings, General, Sharing, Local hostname.
* Git ignores this file, so your Wi-Fi password and keys never reach GitHub.

### 3. Flash The Puck over USB

Plug The Puck into your Mac with the data cable, with the microSD card in.

```bash
. ~/esp/esp-idf/export.sh                       # once per Terminal window
cd ~/puffs-keychain/firmware
./flash.sh 0                                    # a hardware self-test: all rows should turn green
./flash.sh 5                                    # the full firmware, as shipped (config/shipped.cfg)
```

* The first build takes about 5 minutes. Quit the live log at the end with Ctrl+].
* Board not found, or the battery plug looks reversed? See [FLASHING.md](docs/FLASHING.md).

### 4. Set up the Mac bridge

```bash
mkdir -p ~/Puffs/models
curl -L -o ~/Puffs/models/ggml-base.en.bin \
  https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.en.bin
cd ~/puffs-keychain/companion
python3 -m venv .venv && .venv/bin/pip install --require-hashes -r requirements.txt
mkdir -p ~/.config/puffs && cp config.example.json ~/.config/puffs/config.json
ant auth login                                  # signs in to Claude (or set ANTHROPIC_API_KEY)
```

* Mail, calendar, Sonos, cameras and warmer voices are optional extras, each set up in [companion/README.md](companion/README.md).

### 5. Install the Mac app

```bash
cd ~/puffs-keychain
python3 tools/puffs_install.py                  # installs this version of the bridge
mac/build.sh                                    # builds the menu bar app into ~/Applications and opens it
```

* The app adds itself to your login items and starts the bridge. Look for the Puffs dot in the menu bar: green means it's answering.
* The first time, macOS asks whether Puffs can use your local network and your Documents folder. Allow both, or The Puck can't reach it.

### 6. Add the faces

* Make face files with `tools/sprites_to_sd.py` and copy them onto the microSD card, or send them over Wi-Fi with `tools/puffs_upload_pals.py`. The steps are in [the manual](docs/GUIDE.md#making-your-own-pals).

### 7. Say hi

* Press the top button and ask.

### Updating later

* **The Puck, over Wi-Fi:** `tools/preflash.sh` (the tests), then `python3 tools/puffs_ota.py`. No cable needed. See [OTA.md](docs/OTA.md).
* **The Mac side:** `git pull`, then `python3 tools/puffs_install.py`, then Restart from the Puffs menu. `python3 tools/puffs_install.py rollback` goes back one version.

The [full manual](docs/GUIDE.md) covers every screen, setting and gesture, and fixes for the usual snags.

## Tech specs

| | |
|---|---|
| Display | 1.75-inch round AMOLED touchscreen, 466 × 466 |
| Chip | ESP32-S3: two 240 MHz cores, Wi-Fi, 8 MB PSRAM |
| Listening | Two microphones. They open only when you press the top button or tap the mic |
| Sound | Built-in speaker (optional PUI Audio upgrade); voices are made on your Mac |
| Haptics | Optional DA7280 driver and LRA motor (SparkFun Qwiic Haptic Driver) |
| Sonos | Sonos speakers, over your home Wi-Fi. No Sonos account |
| Cameras | Google Nest cameras through Google Home (Device Access, $5 once). Faces checked on your Mac |
| Sensors | Motion sensor: raise to wake |
| Storage | microSD (32 GB, FAT32) for faces, chat history, voice notes, drawings and camera clips |
| Flashing | USB-C, or over Wi-Fi with automatic rollback |
| Battery | 850 mAh LiPo, USB-C charging at 400 mA, stops at 4.1 V. About 10 hours resting (measured) |
| AI | Mac + Anthropic (Claude, through the Mac bridge) or OpenAI (GPT, live): one switch |
| Speech to text | whisper.cpp, on your Mac (OpenAI during an OpenAI call) |
| License | MIT for the code. The characters are all rights reserved ([ART-LICENSE.md](ART-LICENSE.md)) |

## Experimental: not in the shipped build

Everything above is The Puck as shipped (`firmware/config/shipped.cfg`). These are off, or live on their own branch, and may change or go away:

* **Wake word ("Hey Muse", or our own "Hey Puffs"):** Off. It needs internal memory that now goes to smoother drawing. `./flash.sh 6` builds it in: [BUILDING.md](docs/BUILDING.md#hey-muse-milestone-6-experimental).
* **Bluetooth LE nudges from the Mac:** Parked on its own branch. Light Wi-Fi while resting made it unneeded for now: [BLE.md](docs/BLE.md).
* **Away from home:** Built in, but off until you set it up: [AWAY.md](docs/AWAY.md).
* **Every talk straight from The Puck:** Off. With OpenAI on, a live talk can run without your Mac even while the Mac is on. It hasn't been proven in everyday use, and such a talk has no contacts, Gmail or web watches.

What changed and when is in [CHANGELOG.md](CHANGELOG.md), not here.

## All the docs

| Doc | What it's for |
|---|---|
| [docs/GUIDE.md](docs/GUIDE.md) | The full manual: every screen, setting and gesture, plus troubleshooting |
| [docs/BUILDING.md](docs/BUILDING.md) | The firmware and making your own faces (plus the experimental wake word) |
| [docs/FLASHING.md](docs/FLASHING.md) | Flashing over USB |
| [docs/OTA.md](docs/OTA.md) | Flashing over Wi-Fi |
| [docs/CAMERAS.md](docs/CAMERAS.md) | Nest cameras: how it works and setup |
| [docs/HAPTIC.md](docs/HAPTIC.md) | The buzz motor: parts and wiring |
| [docs/AWAY.md](docs/AWAY.md) | Reaching your Mac away from home |
| [docs/MAINTENANCE.md](docs/MAINTENANCE.md) | How changes are made and tested, and the flash log (history) |
| [docs/BLE.md](docs/BLE.md) | Bluetooth LE nudges (experimental, parked) |
| [docs/MILESTONES.md](docs/MILESTONES.md) | How the firmware was built up, step by step (history) |
| [mac/README.md](mac/README.md) | The Mac app |
| [companion/README.md](companion/README.md) | The Mac bridge |
| [tests/README.md](tests/README.md) | The tests |
| [CHANGELOG.md](CHANGELOG.md) | Release notes |

## Release notes, credits and licences

What changed in each release, in plain words: [CHANGELOG.md](CHANGELOG.md) and the repo's Releases page.

* **Inter** (titles, labels, buttons and speech bubbles on The Puck):
  Inter v4.1 by Rasmus Andersson ([rsms/inter](https://github.com/rsms/inter),
  official release), under the SIL Open Font License 1.1. Converted to LVGL
  fonts with lv_font_conv 1.5.3 as `firmware/main/inter_*.c`.
* **Montserrat** (icons, a fallback for symbols Inter lacks, LVGL's
  built-in sizes and the guide's pictures): SIL Open Font License 1.1.
* **Icons** (the symbols in Settings and elsewhere, built into LVGL's fonts,
  and the copies in `tools/guide-assets/`): Font Awesome Free by Fonticons,
  icons under CC BY 4.0.
* **Mapbox logo** (on every map, as Mapbox's terms ask): from Mapbox GL JS 1.13.3,
  Copyright (c) 2020 Mapbox, BSD 3-clause: [its licence](docs/licenses/Mapbox-GL-JS-1.13.3.txt).
  Map data © Mapbox and © OpenStreetMap contributors.
* **Board support:** pin map and board package from Waveshare (Apache-2.0);
  XPowersLib by Lewis He (MIT).
* **Cover art in the Sonos pictures:** public-domain paintings from The Metropolitan Museum of Art's Open Access collection (CC0): Hokusai, Van Gogh and Monet.
* **Product photos:** the board photos are Waveshare's and the battery photo is from its Amazon listing; they'll be taken down on request.

The Puck itself is MIT licensed (see [LICENSE](LICENSE)). The characters are not: see [ART-LICENSE.md](ART-LICENSE.md). The fonts keep their
own licence.

The Puck is a personal project, not a product, and isn't affiliated with or endorsed by Sonos, Apple, Spotify, Mapbox or Google. Google, Nest and Google Home are trademarks of Google LLC. Claude is made by Anthropic. GPT is made by OpenAI. The ESP32-S3 board is made by Waveshare.
