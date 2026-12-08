# Puffs: a privacy-first pocket pal

This page is the full guide to what it does and how to use it. To build
your own, jump to [Build your own](#build-your-own). The same guide, with
every critter pose animated, is `docs/guide.html` (download it and open it
in a browser).

## The idea

Puffs is a privacy-first pocket pal: a round-screen keychain with a fuzzy
critter on it. Ask it things out loud, have it take notes, or let it listen
all day, and everything ends up as Markdown on your Mac. Speech becomes text
on your own Mac (whisper.cpp). The only cloud service is Anthropic (Claude),
and it only ever gets text.

## Ways to talk to your pal

There are three, from quickest to always there.

### 1. Walkie-talkie
![Hold BOOT and talk](docs/guide-images/walkie.jpg)

* **Hold BOOT:** Talk while you hold it, let go when you're done.
  * Your words appear in your chat bubble as you speak.
  * Claude answers out loud from the keychain's own speaker, one sentence at
    a time, while the reply types itself out.
  * If Claude needs a tool, the critter takes out its laptop until it talks.
* **Holding is BOOT's only job:** A quick tap never starts anything. It
  wakes the screen, or stops a note that's recording.

### 2. Note-taking

For anything longer: a meeting, a lecture, a thought you want to ramble
through.
![Swipe up](docs/guide-images/tray.jpg) ![Notetaker, ready](docs/guide-images/notes-ready.jpg) ![Notetaker, recording](docs/guide-images/notes-rec.jpg)

* **Start:** Swipe up, tap Notetaker, then press Start.
* **Stop:** Press Stop, or tap BOOT.
  * It records until you stop it (2 hours at most).
* **Afterwards:** When the Mac syncs it, Claude adds a title, a summary,
  decisions and action items above the full transcript.
  * Only notes get summaries. The always-on recorder never does.

### 3. Always-on
![Always-on recording](docs/guide-images/always-on.jpg) ![Turn it on with PWR](docs/guide-images/pwr.jpg)

* **On and off:** Press PWR.
* **While it's on:** A thin green ring runs around the edge of the screen,
  with "Always-on recording" in green at the top, whenever the screen is
  on. With it off, there's no ring.
  * Other rings (asking, notes) sit just inside the green one, so you can
    always see both.
* **What it keeps:** Only stretches where people are talking, in files up to
  5 minutes long. They land in that day's Daily note.
* **Asleep on battery:** It doesn't record.

## Wake word
![Hey Muse](docs/guide-images/asking.jpg)

> **Only works when plugged in.** On battery it doesn't listen for the word,
> to save power. Hold BOOT instead.

* **Say "Hey Muse", then your question:** A short pause sends it. You get
  the same answer as the walkie-talkie.
* **Private by design:** The word is recognized on the keychain itself, so
  nothing leaves it until it hears "Hey Muse".

## Other gestures

* **Swipe down:** Drag down from anywhere on the screen, the middle too. The chat opens on your latest exchange, with the critter shrunk to the bottom. Drag down to scroll back through older ones.
  ![Swipe down](docs/guide-images/chat.jpg)
* **Swipe up in the chat:** At the newest message, swipe up (or drag up from the small critter) to close the chat.
  ![Swipe up in the chat](docs/guide-images/home.jpg)
* **Tap the screen:** Wakes it and shows the status line for a few seconds.
  ![Tap the screen](docs/guide-images/status.jpg)
* **Double-tap the case:** Also wakes it, even with the screen off or asleep on battery.
  ![Double-tap the case](docs/guide-images/status.jpg)
* **Pick it up:** Lift it and turn it toward you, like a watch. Also wakes it from deep sleep.
  ![Pick it up](docs/guide-images/status.jpg)
* **Shake it:** The critter gets dizzy for a few seconds.
  ![Shake it](docs/guide-images/dizzy.jpg)
* **Shake it hard:** It falls over, lies there a beat, then gets back up: "I'm okay!"
  ![Shake it hard](docs/guide-images/fall.jpg)

### The status line

![Status line](docs/guide-images/status.jpg)

* **What it shows:** Battery, Wi-Fi, and how many files are waiting to sync.
* **When:** For a few seconds whenever it wakes up: a tap, a double-tap,
  picking it up, or BOOT.

### Settings

![Settings](docs/guide-images/settings.jpg)

* **Swipe up, then Settings:** A status screen with battery, Wi-Fi, the Mac
  bridge, files waiting to sync and always-on.
  * It updates every second while it's open. Swipe down to close it.

## Buttons and gestures

| Do this | It does |
|---|---|
| Hold BOOT, talk, let go | **Walkie-talkie:** ask Claude |
| Tap BOOT | Wakes it, or stops a note that's recording |
| Say "Hey Muse", then talk | **Wake word:** ask Claude (plugged in only) |
| Swipe up, Notetaker, Start | **Note-taking** |
| Press PWR | **Always-on** recording on or off |
| Hold PWR several seconds | Power off |
| Tap the screen, double-tap the case, or pick it up | Wakes it and shows the status line |
| Swipe down | **Chat:** your latest exchange, scroll up for older ones |
| Swipe up | **Tray:** Notetaker and Settings |
| Swipe up in the chat, or drag up from the small critter | Closes the chat |
| Swipe down on Notetaker or Settings | Closes it |

Sheets follow your finger and spring open or shut when you let go.

## The critters and their poses

Pick one with `CONFIG_PUFFS_SPRITE_SET`: **Tansy** the fox, **Flurry** the
snowman or **Juniper** the reindeer. All three have the same poses.

| Pose | | When you see it |
|---|---|---|
| Idle | ![Idle](docs/guide-images/tansy-idle.webp) | Nothing's happening. It breathes and blinks. |
| Listening | ![Listening](docs/guide-images/tansy-listening.webp) | You're asking something (holding BOOT, or after "Hey Muse"). |
| Thinking | ![Thinking](docs/guide-images/tansy-thinking.webp) | Waiting for Claude, or syncing with the Mac. |
| Saved | ![Saved](docs/guide-images/tansy-saved.webp) | A note or list item was saved: a hop and a check. |
| Working | ![Working](docs/guide-images/tansy-working.webp) | Claude is using a tool, or a job is running on your Mac. |
| Weather | ![Weather](docs/guide-images/tansy-weather.webp) | It's raining outside: out comes the umbrella. |
| Notes | ![Notes](docs/guide-images/tansy-notes.webp) | The notetaker is recording. |
| Confirm | ![Confirm](docs/guide-images/tansy-confirm.webp) | A yes/no card before anything leaves your machines (not used yet). |
| Sleep | ![Sleep](docs/guide-images/tansy-sleep.webp) | Dozing after 2 idle minutes. |
| Dizzy | ![Dizzy](docs/guide-images/tansy-dizzy.webp) | You shook it. |
| Fall | ![Fall](docs/guide-images/tansy-fall.webp) | You shook it hard. It gets back up. |
| Wake | ![Wake](docs/guide-images/tansy-wake.webp) | Just woke up: the z's fade, it shakes its head and waves. |

![8-color doze](docs/guide-images/tansy-sleep8.png)

While dozing, the screen drops to 8 colors to save power and the critter switches to a dithered picture.

When it's talking, its mouth moves.

## Power and sleep

* **Plugged in:**
  * Never sleeps deeply.
  * Dozes after 2 minutes (dim, 8 colors).
  * Screen off after 10 more minutes.
* **On battery:**
  * Dozes after 2 minutes.
  * Deep sleep after 1 more minute: almost no power.
* **Waking up:**
  * BOOT, a screen tap or picking it up wakes it in a second or two.
  * Each time it wakes, the z's fade, it shakes its head and waves at you.
  * Every 5 minutes it checks for a quarter second whether it's been
    plugged in.
  * Motion is watched by the motion chip itself, not the main processor.

## On your Mac

Two small Python programs in `companion/`:

* **puffs_sync.py:** Collects recordings over Wi-Fi when the keychain is
  plugged in, transcribes them with whisper.cpp, and writes Markdown.
* **puffs_bridge.py:** Answers quick asks.
  * Captions, transcript, Claude, and the voice (macOS voices, played on the
    keychain's speaker).
  * The weather (Apple Weather via a Shortcut called "Puffs Weather") and
    today's suggestion (`Puffs/Today.md`).
  * Mac jobs started with `puffs_bridge.py run -- <command>`, which show the
    working pose and ping when done.

### What lands in your vault (under `Puffs/`)

| File | What's in it |
|---|---|
| `Notes/<date time> <title>.md` | Each note: summary, decisions, action items, transcript |
| `Daily/<date>.md` | Always-on transcripts by time, plus links to that day's notes |
| `Conversations/<date>.md` | Every quick ask: your question and Claude's answer |
| `Log.md` | One line per thing done, and Mac jobs starting and finishing |
| `Today.md` | The suggestion shown on the keychain (you or your morning brief write it) |

Original audio is kept in `~/Puffs/audio`.

## Privacy

* **Speech:** Becomes text on your Mac. No cloud speech services.
* **Claude (Anthropic):** Gets text only, meaning questions and transcripts
  to summarize.
* **Wake word:** Runs on the keychain. Nothing leaves until it hears "Hey Muse".
* **Git:** No keys, Wi-Fi passwords or personal details. Secrets live in
  `firmware/config/secrets.cfg` (ignored) and a pre-commit check blocks leaks.

## Not done yet

* **Later:** Camera, the yes/no card in real use, routing "add to my list"
  into specific lists, and a hi-fi (path-traced) critter.
* **Hardware:** None of this has run on the real board yet. The first test
  is the day-one self-test (`./flash.sh 0`).

## Build your own

* **Hardware:** Waveshare ESP32-S3-Touch-AMOLED-1.75-B (1.75" round 466x466
  AMOLED, two mics, speaker, microSD, case), a 3.7 V 320 mAh LiPo with an
  MX1.25 plug, and a microSD card of 32 GB or less.
* **Status:** The firmware compiles against ESP-IDF 5.5 and Waveshare's
  board package 3.0.1, but hasn't run on real hardware yet.

| Folder | What's in it |
|---|---|
| `firmware/` | ESP-IDF firmware for the board, built in milestones 0 to 6 |
| `companion/` | Mac scripts: collect and transcribe recordings, and the talk-to-Claude bridge |
| `avatar/` | The critters' sprite sheets and the page that renders them |
| `docs/FLASHING.md` | **Start here:** Mac setup, flashing, day-one hardware test |
| `docs/MILESTONES.md` | What each milestone does, controls, design notes |
| `docs/BUILDING.md` | Keeping secrets out of git, critter sprites, credits |

```bash
. ~/esp/esp-idf/export.sh     # after the one-time setup in docs/FLASHING.md
cd firmware
./flash.sh 0                  # day-one self-test
```

This README, docs/GUIDE.md and docs/guide.html are all built by
`python3 tools/build_guide.py`. Edit the text there and rebuild.
