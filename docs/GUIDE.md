# Puffs: what it does

A plain-language guide to everything the keychain and the Mac side can do.
For pictures of every pose, and a picture of each gesture next to the screen it leads to, open [guide.html](guide.html) in a browser
(the pictures are built into the page, so it opens on its own). For flashing, see
[FLASHING.md](FLASHING.md); for build milestones, [MILESTONES.md](MILESTONES.md).

**Keep this file and guide.html up to date whenever a feature changes.**
Rebuild the pictures in guide.html with `python3 tools/make_guide_images.py`.

## The idea

Puffs is a privacy-first pocket pal: a round-screen keychain with a fuzzy
critter on it. You can ask it things out loud, have it take notes in a
meeting, or let it listen all day, and everything ends up as Markdown on
your Mac. Speech is turned into text on your own Mac (whisper.cpp).
The only cloud service is Anthropic (Claude), and it only ever gets text.

## The critters

Pick one with `CONFIG_PUFFS_SPRITE_SET`: **Tansy** the fox, **Flurry** the
snowman or **Juniper** the reindeer. All three have the same poses.

## Poses

| Pose | When you see it |
|---|---|
| Idle | Nothing's happening. It breathes and blinks. |
| Listening | You're asking a question (holding BOOT or after "Hey Muse"), or the always-on recorder hears voices (soft teal ring). |
| Thinking | Waiting for Claude's answer, or syncing files with the Mac. |
| Saved | Something was saved: a note, or something Claude added to a list. A little hop and a check mark. |
| Working | Claude is doing work rather than talking: using a tool, or a job running on your Mac. It has its laptop out. |
| Weather | It's raining (from Apple Weather on your Mac): it holds an umbrella. |
| Notes | The notetaker is recording. It types notes on its laptop. |
| Confirm | A yes/no card before anything that would leave your machines. Built, but nothing uses it yet. |
| Sleep | Dozing after 2 idle minutes. Uses the screen's 8-color low-power mode with its own dithered picture. |
| Dizzy | You shook it. |
| Fall | You shook it hard: it falls over and gets back up ("I'm okay!"). |

When it's talking, its mouth moves. In privacy mode its eyes close.

## Buttons and gestures

| Do this | It does |
|---|---|
| Hold BOOT, talk, let go | **Quick ask** to Claude |
| Say "Hey Muse", then talk (plugged in) | **Quick ask** without a button; a short pause sends it |
| Tap BOOT | Start or stop a **note** (notetaker) |
| Hold BOOT 1.5 s (no Claude milestone) | Battery, files waiting, Wi-Fi |
| Press PWR | Always-on recording on or off (privacy mode) |
| Hold PWR several seconds | Power off |
| Tap the screen | Wake it and show the status line |
| Double-tap the case | Same, even with the screen off |
| Pick it up / turn it toward you | Wakes up (raise to wake) |
| Swipe down (anywhere, mid-screen too) | **Chat**: bubbles above, small critter at the bottom |
| Swipe up | **Tray**: Camera (soon), Notetaker, Settings |
| Drag up from the small critter, or press BOOT | Back home |

Sheets follow your finger and spring open or shut when you let go.

## Quick ask (most of the use)

1. Hold BOOT (or say "Hey Muse") and talk. Your words appear in your chat
   bubble as you speak: rough captions made by whisper on the Mac.
2. Let go. The screen shows what the Mac heard.
3. Claude answers. The voice comes out of the keychain's own speaker, one
   sentence at a time, so it starts talking as soon as the first sentence is
   ready. In the chat, the reply types itself out in step with the voice.
4. A one-line result stays on screen for a moment, like "Added to Christmas
   list", and the exchange is saved to your vault.

If Claude uses a tool (for example the `claude-code` brain reading your
vault), the critter takes its laptop out until it starts talking.

## Notetaker (meetings)

Tap BOOT, or open Notetaker from the tray and press Start. It records until
you stop it (or 10 s of silence). When the Mac syncs it, the note gets a
title, a summary, decisions and action items (checkboxes) written by
Claude, above the full transcript. Only notetaker recordings get summaries;
the always-on recorder never does.

## Always-on recording

From milestone 3, it records whenever people talk (and only then), in files
up to 5 minutes long. PWR turns it off and on. It runs while the keychain is
awake or plugged in; it doesn't run while asleep on battery.

## Wake word and shelf mode

Plugged in (say, on a shelf at home), it listens for **"Hey Muse"**. The word
is recognized on the keychain itself, so nothing is sent anywhere until it
hears it. On battery it doesn't listen for the word, to save power; BOOT
still works.

## Power and sleep

* **Plugged in:** never sleeps deeply. Dozes after 2 minutes (dim, 8 colors),
  screen off after 10 more.
* **On battery:** dozes after 2 minutes, then after 1 more minute goes into
  deep sleep: almost no power. BOOT, a screen tap, a double-tap or picking it
  up wakes it in a second or two. A bump that nobody follows up on puts it
  back to sleep after 8 seconds. Every 5 minutes it checks for a quarter
  second whether it's been plugged in.
* Motion is watched by the motion chip itself, not the main processor.

## On your Mac

Two small Python programs in `companion/`:

* **puffs_sync.py** collects recordings over Wi-Fi when the keychain is
  plugged in, transcribes them with whisper.cpp, and writes Markdown.
* **puffs_bridge.py** answers quick asks: captions, transcript, Claude, and
  the voice (macOS voices, sent to the keychain's speaker). It also passes
  along the weather (Apple Weather via a Shortcut called "Puffs Weather"),
  today's suggestion (`Puffs/Today.md`), and Mac jobs started with
  `puffs_bridge.py run -- <command>`, which show the working pose and ping
  when done.

### What lands in your vault (under `Puffs/`)

| File | What's in it |
|---|---|
| `Notes/<date time> <title>.md` | Each notetaker recording: summary, decisions, action items, transcript |
| `Daily/<date>.md` | Always-on transcripts by time, plus links to that day's notes |
| `Conversations/<date>.md` | Every quick ask: your question and Claude's answer |
| `Log.md` | One line per thing done, and Mac jobs starting and finishing |
| `Today.md` | (You or your morning brief write this) the suggestion shown on the keychain |

Original audio is kept in `~/Puffs/audio`.

## Privacy

* Speech becomes text on your Mac. No cloud speech services.
* Claude (Anthropic) gets text only: questions and transcripts to summarize.
* The wake word runs on the keychain; nothing leaves until it hears "Hey Muse".
* No keys, Wi-Fi passwords or personal details go into git: secrets live in
  `firmware/config/secrets.cfg` (ignored) and a pre-commit check blocks leaks.

## Not done yet

Camera; the yes/no card being used for real; routing "add to my list" into
specific lists; a hi-fi (path-traced) critter. None of this has run on the
real board yet: the first test is the day-one self-test (`./flash.sh 0`).
