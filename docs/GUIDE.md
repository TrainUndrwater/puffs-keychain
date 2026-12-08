# Puffs: what it does

A plain-language guide in two parts: Software (what the keychain and your Mac
do, and how to use them) and Hardware (the parts, flashing, and how it talks
to Claude).
[guide.html](guide.html) is the same guide with every critter pose animated;
the pictures here live in [guide-images/](guide-images/). For flashing, see
[FLASHING.md](FLASHING.md); for build milestones, [MILESTONES.md](MILESTONES.md).

This file, guide.html and the repo's README are built by
`python3 tools/build_guide.py`. Edit the text there
and rebuild whenever a feature changes.
## The idea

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

There are three, from quickest to always there.

### 1. Walkie-talkie
![Hold BOOT and talk](guide-images/walkie.jpg)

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
![Swipe up](guide-images/tray.jpg) ![Notetaker, ready](guide-images/notes-ready.jpg) ![Notetaker, recording](guide-images/notes-rec.jpg)

* **Start:** Swipe up, tap Notetaker, then press Start.
* **Stop:** Press Stop, or tap BOOT.
  * It records until you stop it (2 hours at most).
* **Afterwards:** When the Mac syncs it, Claude adds a title, a summary,
  decisions and action items above the full transcript.
  * Only notes get summaries. The always-on recorder never does.

### 3. Always-on
![Always-on recording](guide-images/always-on.jpg) ![Turn it on with PWR](guide-images/pwr.jpg)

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
![Hey Muse](guide-images/asking.jpg)

> **Only works when plugged in.** On battery it doesn't listen for the word,
> to save power. Hold BOOT instead.

* **Say "Hey Muse", then your question:** A short pause sends it. You get
  the same answer as the walkie-talkie.
* **Private by design:** The word is recognized on the keychain itself, so
  nothing leaves it until it hears "Hey Muse".

## Other gestures

* **Swipe down:** Drag down from anywhere on the screen, the middle too. The chat opens on your latest exchange, with the critter shrunk to the bottom. Drag down to scroll back through older ones.
  ![Swipe down](guide-images/chat.jpg)
* **Swipe up in the chat:** At the newest message, swipe up (or drag up from the small critter) to close the chat.
  ![Swipe up in the chat](guide-images/home.jpg)
* **Tap the screen:** Wakes it and shows the status line for a few seconds.
  ![Tap the screen](guide-images/status.jpg)
* **Double-tap the case:** Also wakes it, even with the screen off or asleep on battery.
  ![Double-tap the case](guide-images/status.jpg)
* **Pick it up:** Lift it and turn it toward you, like a watch. Also wakes it from deep sleep.
  ![Pick it up](guide-images/status.jpg)
* **Shake it:** The critter gets dizzy for a few seconds.
  ![Shake it](guide-images/dizzy.jpg)
* **Shake it hard:** It falls over, lies there a beat, then gets back up: "I'm okay!"
  ![Shake it hard](guide-images/fall.jpg)

### The status line

![Status line](guide-images/status.jpg)

* **What it shows:** Battery, Wi-Fi, and how many files are waiting to sync.
* **When:** For a few seconds whenever it wakes up: a tap, a double-tap,
  picking it up, or BOOT.

### Settings

![Settings](guide-images/settings.jpg)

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
| Idle | ![Idle](guide-images/tansy-idle.webp) | Nothing's happening. It breathes and blinks. |
| Listening | ![Listening](guide-images/tansy-listening.webp) | You're asking something (holding BOOT, or after "Hey Muse"). |
| Thinking | ![Thinking](guide-images/tansy-thinking.webp) | Waiting for Claude, or syncing with the Mac. |
| Saved | ![Saved](guide-images/tansy-saved.webp) | A note or list item was saved: a hop and a check. |
| Working | ![Working](guide-images/tansy-working.webp) | Claude is using a tool, or a job is running on your Mac. |
| Weather | ![Weather](guide-images/tansy-weather.webp) | It's raining outside: out comes the umbrella. |
| Notes | ![Notes](guide-images/tansy-notes.webp) | The notetaker is recording. |
| Confirm | ![Confirm](guide-images/tansy-confirm.webp) | A yes/no card before anything leaves your machines (not used yet). |
| Sleep | ![Sleep](guide-images/tansy-sleep.webp) | Dozing after 2 idle minutes. |
| Dizzy | ![Dizzy](guide-images/tansy-dizzy.webp) | You shook it. |
| Fall | ![Fall](guide-images/tansy-fall.webp) | You shook it hard. It gets back up. |
| Wake | ![Wake](guide-images/tansy-wake.webp) | Just woke up: the z's fade, it shakes its head and waves. |

![8-color doze](guide-images/tansy-sleep8.png)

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
    today's suggestion (`Today.md` in the vault).
  * Mac jobs started with `puffs_bridge.py run -- <command>`, which show the
    working pose and ping when done.

### What you can ask it to do

* **Your notes:** "What did Dana say about Friday?" It searches and reads
  your vault, past conversations included.
  * "Add that to my trip notes" adds to a note, or updates it and keeps
    the rest.
* **Lists:** "Add a Lego set to the Christmas list."
* **Email drafts:** "Draft a reply to Dana saying Friday works."
  * Ask for changes and it revises the same draft, so there's only ever
    one version.
  * Drafts land in the vault, and in Fastmail's Drafts folder if you set
    that up. Nothing is ever sent.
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
| `Notes/<date time> <title>.md` | Each note: summary, decisions, action items, transcript |
| `Daily/<date>.md` | Always-on transcripts by time, plus links to that day's notes |
| `Conversations/<date>.md` | Every quick ask: your question and Claude's answer |
| `Log.md` | One line per thing done, and Mac jobs starting and finishing |
| `Today.md` | The suggestion shown on the keychain (you or your morning brief write it) |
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
  `firmware/config/secrets.cfg` (ignored) and a pre-commit check blocks leaks.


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

* **Later:** Camera, the yes/no card in real use, routing "add to my list"
  into specific lists, and a hi-fi (path-traced) critter.
* **Hardware:** None of this has run on the real board yet. The first test
  is the day-one self-test (`./flash.sh 0`).
