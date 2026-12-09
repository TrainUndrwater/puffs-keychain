# Puffs: a privacy-first pocket pal

**[See the illustrated guide, with every critter animated](https://trainundrwater.github.io/puffs-keychain/)**

Puffs is a DIY, always-listening AI keychain, similar to Meta's Muse, where
**everything stays yours**. A fuzzy critter lives on its round screen. The
keychain records to its own microSD card. Your Mac collects the audio over
your home Wi-Fi, transcribes it locally with whisper.cpp, and writes
Markdown (straight into Obsidian if you like). No cloud for your audio. Only
text goes to Claude: the questions you ask, and your notes so Claude can
summarize them.

# Software: using your pal

What the keychain and your Mac do, and how to use them.

## Ways to talk to your pal

Puffs is talk-only for now, like Muse: hold a button to ask, and let
Recording catch everything else.

### 1. Walkie-talkie
![Hold BOOT and talk](docs/guide-images/talk.jpg) ![One sec](docs/guide-images/talk-wait.jpg) ![The answer types out](docs/guide-images/chat.jpg)

* **Tap the pal:** It bounces and a few hearts float up. A tap anywhere else reminds you to hold BOOT to talk.
* **Hold BOOT and talk:** The pal leans in to listen.
  * A purple voice arc on the top-right edge, with five big bars that
    bounce with your voice and a mic badge.
  * It keeps listening while you hold, even if the Mac can't be reached,
    and tells you why when you let go.
* **Let go:** The pal thinks, with a "One sec…" bubble by its head and the
  words it heard along the bottom.
* **The answer:** The chat slides down and Claude's reply types itself out.
  * Swipe up, or wait about 20 seconds, to go back to the pal.
  * Holding BOOT again over the open chat works the same way.
* **Holding is BOOT's only job:** A quick tap never starts anything. It
  just wakes the screen.
* **Text only for now:** The speaker is off in this build
  (`CONFIG_PUFFS_SPEAKER`), so answers are read, not heard.

### 2. Always-on
![Recording](docs/guide-images/recording.jpg) ![Turn it on with PWR](docs/guide-images/pwr.jpg)

* **On and off:** Press PWR. A press that only wakes a dozing screen
  doesn't change it.
* **While it's on:** Home shows a thick green ring round the edge and a
  black slice across the bottom with **Recording** in heavy green letters. The ring
  sits on top of the slice.
  * Inside the apps the ring and slice are hidden. A green dot in the Apps
    status bar shows it's still on.
* **What it keeps:** Only stretches where people are talking, in files up to
  5 minutes long. They land in that day's Daily note.
  * A question you ask Claude isn't also written into the recording.
* **Asleep on battery:** It doesn't record.

### 3. Note-taking (off for now)

The Notetaker is still in the code but switched off while Puffs is
talk-only (`CONFIG_PUFFS_NOTETAKER`). With it on, Claude gives each note a
title, a summary, decisions and action items above the full transcript.

## Wake word

> **Milestone 6, plugged in only.** It's off in the milestone 5 build, and
> on battery it doesn't listen for the word, to save power. Hold BOOT instead.

* **Say "Hey Muse", then your question:** A short pause sends it. You get
  the same answer as the walkie-talkie.
* **Private by design:** The word is recognized on the keychain itself, so
  nothing leaves it until it hears "Hey Muse".

## Gestures

Hold it like a stopwatch: USB plug at the bottom, buttons on top. The
whole picture and touch are turned 90° by the screen controller (setting
`PUFFS_ROTATION`, 90 by default; use 270 if a board comes out upside down).

* **Swipe up:** From anywhere on home. The Apps page follows your finger in: Chat, Pals, Recording, Settings and Light/Dark. Pull it down from anywhere (the grabber pill at the top shows where) to close it.
  ![Swipe up](docs/guide-images/apps.jpg)
* **Swipe down:** From anywhere on home, the middle too. The chat slides down over the pal, on your latest exchange. Drag to scroll back through older ones. Your last 20 exchanges are kept on the card, so they are still there after a restart.
  ![Swipe down](docs/guide-images/chat.jpg)
* **Swipe up in the chat:** At the newest message, or drag up from the grabber at the bottom, to close the chat. It also closes by itself after about 20 quiet seconds.
  ![Swipe up in the chat](docs/guide-images/home.jpg)
* **Tap the screen:** Wakes it.
* **Double-tap the case:** Also wakes it, even with the screen off or asleep on battery.
* **Pick it up:** Lift it and turn it toward you, like a watch. Also wakes it from deep sleep.
* **Shake it:** Keep shaking for about 2.5 seconds and the pal gets dizzy.
  ![Shake it](docs/guide-images/dizzy.jpg)
* **Keep shaking:** About 4 seconds of shaking and it falls over, lies there a beat, then gets back up.
  ![Keep shaking](docs/guide-images/fall.jpg)

### How it moves

Everything you drag follows your finger one to one, like an iPhone. Let go
and it carries on at your finger's speed: a quick flick opens or closes
from a short drag, pulling past the end stretches like a rubber band, and
a soft spring settles it without a jump. The Apps page, the chat, the
panels and the Pals pages all move this way. The chat coasts after a
flick and stretches at either end, like Messages.

## Apps

### Apps page

![Apps page](docs/guide-images/apps.jpg)

* **Swipe up on home:** The Apps page covers the pal.
  * **Status bar:** Wi-Fi, the time (from the internet) and battery (just
    a bolt while it charges), plus a green dot while Recording is on.
  * **Tiles:** Chat, Pals and Recording on top; Settings and Light/Dark
    below. Each one squishes when you press it.
  * **Recording:** Turns always-on listening on (green tile) or off (grey).
    It starts off, and your choice is kept after a restart. The power
    button still toggles it too.
  * **Light/Dark:** Switches Apps, Pals, Settings and the chat between
    iOS-style dark and light. Home stays black (the pals are drawn on
    black). The choice is kept after a restart.
* **Close it:** A grabber pill sits at the top, above Wi-Fi. Pull down
  from anywhere.

### Pals

![Pals](docs/guide-images/pals.jpg)

* **Swipe left or right:** Cover Flow style: your pal big in the middle,
  the others smaller and dimmer at the sides. Drag and the next one grows
  into the middle with your finger; its name follows the one in view.
* **Choose:** Makes that pal yours, and the keychain remembers it. Your
  current pal has a green check instead.
  * A pal that isn't on the card yet says "Not on card".
* **Close it:** Swipe up from the bottom.

### Settings

![Settings](docs/guide-images/settings.jpg)

* **A status screen:** Battery, Wi-Fi, the Mac bridge, files waiting to
  sync, and Recording.
  * It updates every second while it's open.
* **Close it:** Swipe up from the bar at the bottom.

## Buttons and gestures

| Do this | It does |
|---|---|
| Hold BOOT, talk, let go | **Walkie-talkie:** ask Claude |
| Tap BOOT | Wakes the screen. It never starts anything |
| Press PWR | **Recording** (always-on) on or off |
| Hold PWR several seconds | Power off |
| Tap the screen, double-tap the case, or pick it up | Wakes it |
| Swipe up | **Apps:** Chat, Pals, Recording, Settings and Light/Dark |
| Pull down on Apps | Closes it |
| Swipe down | **Chat:** your latest exchange, drag for older ones |
| Swipe up in the chat | Closes it |
| Swipe left or right on Pals | The next pal |
| Swipe up from the bottom of Pals or Settings | Back home |
| Say "Hey Muse", then talk | **Wake word:** ask Claude (milestone 6, plugged in) |

## The critters and their poses

Pick one on the Pals page: **Tansy** the fox, **Flurry** the snowman or
**Juniper** the reindeer. All three have the same cartoon poses.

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

Dozing in 8 colors saves power, with the critter as a dithered picture. It's off by default for now (`CONFIG_PUFFS_DOZE_8_COLOR`).

## Power and sleep

* **Plugged in:**
  * Never sleeps deeply.
  * Dozes after 1 minute (dimmed).
  * Screen off after 10 more minutes.
* **On battery:**
  * Dozes after 1 minute.
  * Deep sleep after 1 more minute: almost no power.
* **Waking up:**
  * BOOT, a screen tap or picking it up wakes it in a second or two.
  * Each time it wakes, the z's fade, it shakes its head and waves at you.
  * Every 5 minutes it checks for a quarter second whether it's been
    plugged in.
  * Motion is watched by the motion chip itself, not the main processor.

## On your Mac

Two small Python programs in `companion/`, run from their own virtual
environment. Sign in to Claude once with `ant auth login` (or set
`ANTHROPIC_API_KEY`).

```bash
cd companion
python3 -m venv .venv && .venv/bin/pip install --require-hashes -r requirements.txt
ant auth login
.venv/bin/python puffs_bridge.py     # leave it running
.venv/bin/python puffs_sync.py       # collects recordings while it's plugged in
```

* **puffs_sync.py:** Collects recordings over Wi-Fi when the keychain is
  plugged in, transcribes them with whisper.cpp, and writes Markdown.
  * It copies the audio over even before whisper.cpp is set up; the
    keychain keeps its copy until it's transcribed.
* **puffs_bridge.py:** Answers quick asks.
  * Captions, transcript and Claude.
  * The weather (Apple Weather via a Shortcut called "Puffs Weather") and
    today's suggestion (`Today.md` in the vault).
  * Mac jobs started with `puffs_bridge.py run -- <command>`, which show the
    working pose and ping when done.
  * Each time the keychain checks in, the bridge notes its address in
    `~/.config/puffs/board_ip`.

### Tools

In `tools/`, run with `python3`:

* **puffs_upload_pals.py:** Sends new pal animations over Wi-Fi, so the
  card can stay in the keychain.
  * Files go to `puffs/sprites/<pal>.new` and swap in once they've all
    arrived. The old set is kept as `<pal>.old-N`; nothing is deleted.
* **puffs_wifi_test.py:** Status, the file list, and a copy of one
  recording. It never deletes anything or prints secrets.
* **set_sync_token.py:** Writes one random sync token to both the firmware
  settings and the Mac config.
* **Finding the keychain:** The tools try `puffs.local` first, then the
  address the bridge last saw (`board_ip`), because the router can hand
  out a new one. `--host` overrides both. Nothing is hardcoded.

### What you can ask it to do

* **Your notes:** "What did Dana say about Friday?" It searches and reads
  your vault, past conversations included.
  * "Add that to my trip notes" adds to a note, or updates it and keeps
    the rest.
* **Lists:** "Add a Lego set to the Christmas list."
* **Email drafts:** "Draft a reply to Dana saying Friday works."
  * Ask for changes and it revises the same draft, so there's only ever
    one version.
  * Drafts land in the vault, and in Gmail's or Fastmail's Drafts folder if
    you set up mail accounts. Nothing is ever sent.
  * With several accounts, say which: "from my work email".
* **Calendar:** "What's on tomorrow?" It reads Calendar.app on your Mac.
* **The web:** "When does the hardware store close?" At most two searches
  a question.
* **Your style:** Put your writing rules in `Style.md` in the vault, and
  drafts and answers follow them. Answers stay short for the small screen.

### What lands in your Puffs vault

Puffs gets its own Obsidian vault, `~/Documents/Puffs` by default (in
Obsidian: "Open folder as vault"). Every conversation, note and transcript
lands there. Change the path in `~/.config/puffs/config.json` on your Mac.

| File | What's in it |
|---|---|
| `Daily/<date>.md` | Always-on transcripts by time |
| `Conversations/<date>.md` | Every quick ask: your question and Claude's answer |
| `Log.md` | One line per thing done, and Mac jobs starting and finishing |
| `Today.md` | The suggestion shown on the keychain (you or your morning brief write it) |
| `Notes/<date time> <title>.md` | Each note, when the Notetaker is on: summary, decisions, action items, transcript |
| `Lists/<name>.md` | Your lists, as checklists |
| `Drafts/<name>.md` | Email drafts, one file per draft, updated in place |
| `Style.md` | Your writing rules, if you keep them (you write this one) |

Original audio is kept in `~/Puffs/audio`.

## Privacy

* **Speech:** Becomes text on your Mac. No cloud speech services.
* **Claude (Anthropic):** Gets text only: your questions, transcripts to
  summarize, and the bits of your notes, lists or calendar it looks up to
  answer you.
* **Wake word:** Runs on the keychain. Nothing leaves until it hears "Hey Muse".
* **Git:** No keys, Wi-Fi passwords or personal details. Secrets live in
  `firmware/config/secrets.cfg` and `~/.config/puffs/config.json` (both
  ignored), and a pre-commit check blocks leaks.


# Hardware: building your own

## Parts list

Three parts, no soldering and no 3D printing. You also need a USB-C cable
that carries data, not just charge.

| Part | What it's for | Link | Price |
|---|---|---|---|
| Waveshare ESP32-S3-Touch-AMOLED-1.75-B, with case | The whole device: round touchscreen, two mics, speaker, microSD slot, motion sensor, battery charger | [Amazon](https://www.amazon.com/dp/B0F7XTJ7JW) | $53.05 |
| EEMB 3.7 V 320 mAh LiPo (LP402535), MX1.25 2-pin plug | The battery | [Amazon](https://www.amazon.com/dp/B08215N9R8) | $9.94 |
| SanDisk Ultra 32 GB microSDHC | Storage for recordings | [Amazon](https://www.amazon.com/dp/B00M55C0NS) | $21.77 |
| **Total** | | | **$84.76** |

Prices are what we paid in December 2026, tax included.

## Putting it together

* **Battery:**
  * The board has two small 2-pin sockets that look alike: one for the
    battery, one for the speaker. Check the labels printed beside them.
  * Before plugging it in, check that the red wire lines up with the `+`
    mark. A reversed battery can destroy the charger chip.
* **Speaker:** It comes in the box. Plug it into the other socket.
* **microSD card:** 32 GB or smaller, formatted FAT32. Bigger cards come as
  exFAT, which the firmware can't read.
* **Case:** The board ships in its case. Don't pry it out.

## Flashing the firmware

The firmware is built up in steps called milestones. Each one adds a
feature, so you can check the hardware a piece at a time. The full
walk-through is in [FLASHING.md](https://github.com/TrainUndrwater/puffs-keychain/blob/main/docs/FLASHING.md).

* **Once, on your Mac:** Install Espressif's ESP-IDF 5.5 tools (about 30
  minutes).
* **Day one:** `./flash.sh 0` runs a self-test of the screen, touch, mics,
  speaker, card and sensors.
* **Your private settings:** Your Wi-Fi name and password, and your Mac's
  address, go in `firmware/config/secrets.cfg`.
  * Git ignores that file, so it never ends up on GitHub.
* **Then each milestone in turn:**

| Run | It adds |
|---|---|
| `./flash.sh 1` | The critter on screen |
| `./flash.sh 2` | Notes recorded to the card |
| `./flash.sh 3` | Always-on voice capture |
| `./flash.sh 4` | Wi-Fi sync to your Mac |
| `./flash.sh 5` | Talking to Claude |
| `./flash.sh 6` | The "Hey Muse" wake word |

```bash
. ~/esp/esp-idf/export.sh     # after the one-time setup
cd firmware
./flash.sh 0                  # day-one self-test
```

### What's in the repo

| Folder | What's in it |
|---|---|
| `firmware/` | The keychain's firmware |
| `companion/` | The Mac side: collects and transcribes recordings, and the bridge to Claude |
| `avatar/` | The critters' sprite sheets and the page that draws them |
| `docs/` | This guide, the flashing walk-through and design notes |

## How it talks to Claude

**Keychain** → home Wi-Fi → **your Mac** (speech becomes text) → **Claude**
(text only) → **your Mac** (text becomes a voice) → **keychain speaker**

* **The keychain:** Records your voice and sends the audio to your Mac over
  your home Wi-Fi. It never talks to the internet itself.
* **Your Mac:** A small program, `puffs_bridge.py`, turns the audio into
  text with whisper.cpp, on the Mac.
* **Claude:** The bridge sends just that text to Anthropic's Claude API,
  with the last 15 minutes of chat so follow-ups make sense.
  * Your Claude sign-in or API key lives on the Mac, never on the keychain.
  * Each question costs a fraction of a cent.
* **Claude's helpers:** When it needs your notes, lists, calendar or an
  email draft, Claude asks the bridge, and the bridge does it on your Mac
  and hands back only the result. Web searches run at Anthropic.
* **Back to you:** A built-in macOS voice reads the answer, and the bridge
  streams it to the keychain's speaker a sentence at a time while the text
  types itself out on screen.
* **Notes take the slow road:** They wait on the card until the keychain is
  plugged in. Then the Mac collects them, transcribes them, asks Claude for
  a summary and writes Markdown into your vault.

## Not done yet

* **Later:** Camera, the speaker, the yes/no card in real use, and routing
  "add to my list" into specific lists.
* **Security:** Signed requests, so the sync token never crosses Wi-Fi, are
  built but not merged. Flash encryption is still undecided.
* **On the board:** The milestone 5 talk build runs with Wi-Fi, at about
  35 to 37 frames a second with about 90 KB of fast memory free.

## Credits / licences

* **Inter** (titles, labels, buttons, chat bubbles and timestamps, the
  status-bar clock and the Recording word): Inter v4.1 by Rasmus Andersson
  ([rsms/inter](https://github.com/rsms/inter), official release), under
  the SIL Open Font License 1.1. Converted to LVGL fonts with lv_font_conv
  1.5.3 as `firmware/main/inter_*.c` (Bold 28, SemiBold 16/20/22/26/36,
  Regular 22 for chat bubbles, and Black 24 for the Recording word).
* **Montserrat** (icons, a fallback for symbols Inter lacks, the "One sec…"
  bubble, LVGL's built-in sizes
  and the guide's pictures): SIL Open Font License 1.1.
* **Board support:** pin map and board package from Waveshare (Apache-2.0);
  XPowersLib by Lewis He (MIT).

Puffs itself is MIT licensed (see [LICENSE](LICENSE)). The fonts keep their
own licence.
