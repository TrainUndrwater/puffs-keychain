# Puffs: the guide

How to build, set up and use Puffs. [guide.html](guide.html) is the showcase
page; this is the full manual, for the keychain as shipped
(`firmware/config/shipped.cfg`). Features that are off or still on a branch
are under [Experimental](#experimental-not-in-the-shipped-build) at the end,
and what changed when is in [CHANGELOG.md](../CHANGELOG.md). The pictures live
in [guide-images/](guide-images/); some show an older look. This file is
written by hand: edit it here.

## What it is

Puffs is a privacy-first pocket pal: a little animated character on a round
1.75-inch AMOLED keychain, built on Waveshare's ESP32-S3 board. Press a
button and talk. A small program on your Mac hears you, asks Claude, and the
pal answers out loud.

* **Your Mac does the listening:** With Mac + Anthropic, speech becomes text
  on your Mac, with whisper.cpp. Only text goes to Claude.
* **Or GPT does:** With OpenAI chosen in Settings, Voice, live sound goes from
  Puffs to OpenAI during a call. What a question needs from your notes,
  mail or cameras goes to the model you chose.
* **The keychain stays home:** It talks to your Mac over your home Wi-Fi,
  and to OpenAI only during a GPT call.
* **Drafts, never sent:** Puffs can write email drafts for you. It never
  sends anything.
* **Secrets stay out of git:** Wi-Fi details and tokens live in files git
  ignores.

# Using it: your pal day to day

## The pals and their moods

Every pal has the same moods. These pictures are the older Tansy sheet in
`avatar/sheets/` (Tansy is retired from the picker now).

| Pose | | When you see it |
|---|---|---|
| Idle | ![Idle](guide-images/tansy-idle.webp) | Nothing's happening. It breathes and blinks. |
| Listening | ![Listening](guide-images/tansy-listening.webp) | The mic is open: you pressed the top button or tapped the mic, or it's waiting for a follow-up. |
| Thinking | ![Thinking](guide-images/tansy-working.webp) | Working on its laptop while the Mac and Claude find the answer. |
| Sleep | ![Sleep](guide-images/tansy-sleep.webp) | Resting after a minute of nothing, with Z's drifting up. |
| Wake | ![Wake](guide-images/tansy-wake.webp) | Just woke up: it shakes off the Z's and waves. |

## Buttons and gestures

The keychain is held with the USB-C port on the side. The **top button**
talks and the **side button** rests.

| Do this | It does |
|---|---|
| Press the top button (or tap the mic on home) | Start talking; press again to send now, or to cancel if you haven't said anything |
| Press the top button while Puffs talks | Cut in: the voice stops and it listens to you |
| Swipe up on home | The apps |
| Swipe up on home while Puffs talks | Stops it with two falling notes; the apps don't open |
| Pull down on home | Notifications |
| Push Notifications back up | Home |
| Pull down on any app | Home. Each app slides up from the bottom, and a pull down takes it back |
| Swipe right on a page | Back one page, following your finger |
| Press the side button | Rest the screen |
| Tap, press a button or pick it up | Wakes it |
| Hold the top button several seconds | Power off (press it to turn on) |

* **Pick it up:** Lift it and turn it toward you, like a watch, to wake it.
  If a Sonos speaker is playing, it opens on Now playing.

## Home

![Home](guide-images/home.jpg)

* **Your pal, or a clock:** Settings, Appearance, Home screen picks Pals (your
  pal on black) or Watch (a Watch-style clock face).
* **The look:** Settings, Appearance, UI picks Classic or UI v2. UI v2 puts a
  big clock behind your pal, a mic to talk and a Sonos button below, and a
  voice strip that shows your words as you talk.
* **The pill at the top:** Shows how many notifications wait on you, and the
  battery. Pull down to open them.
* **The weather card:** Hourly and five-day forecasts.
* **Resting:** After about a minute of nothing, the screen goes dark except
  for the Z's drifting up. See [Battery and sleep](#battery-and-sleep).
  * Tap the screen, press a button or pick it up to wake it. It shakes off
    the Z's and waves.

## The app drawer

![The app drawer](guide-images/apps.jpg)

* **Swipe up on home:** The apps: Chat, Pals, Sonos, Haptics, Settings,
  Cameras and Guide. Scroll for the third row.
  * Each icon squishes when you tap it.
* **Close it:** Pull down from anywhere. The grabber at the top shows where.
* **Silent:** The pill above the apps turns all sound off: no chimes, no
  spoken replies. You still talk to it as usual, and the answers come as
  text only. The Mac doesn't make the voice at all, so answers arrive
  sooner.
  * On, the pill turns white.
  * Chats and memories are still saved; only the sound is off.
  * It stays on after a restart until you tap it again.

### Chat (Messages)

![Messages](guide-images/chat.jpg)

* **Your conversation:** Your words in blue on the right, Puffs' on the
  left, newest at the bottom, like iOS Messages.
  * Tap Chat in the apps to open it. When you ask something, the answer
    opens here too.
  * Drag to scroll back. The history is kept on the card, so it's still
    there after a restart.
  * Camera alerts and email drafts land here as cards you can tap.
* **Talking in Messages:** Press the top button or tap the frosted mic.
  After each answer it listens again for a follow-up, like a call.
* **Close it:** Pull down from the top. On the bubbles, a pull always
  scrolls. Leaving Messages while it listens cancels the ask; a late answer
  is still saved.

### Pals

![Pals](guide-images/pals.jpg)

* **Browse:** Swipe left or right. The pal in view is big in the middle,
  its neighbours small at the sides.
* **Choose:** Tap the pal in the middle. The keychain remembers it.
* **Close it:** Pull down.

### Sonos

Puffs controls the Sonos speakers on your home Wi-Fi. Your Mac finds them by
itself and talks to them directly: no Sonos account, no sign-in, no cloud.
On UI v2's home, the Sonos button opens it too.

* **Four pages, side by side:** Swipe sideways to move between them. Pull
  down to go home.
  * **Now playing:** The cover, the song and the artist, with previous,
    play/pause and next. Long titles scroll on one line.
  * **Controls:** Shuffle, repeat, the transport buttons and volume.
    * Tap the volume pill for a slider per speaker.
    * Half of each slider's travel covers 0 to 20%, where most listening
      happens.
  * **Speakers:** Every room. Tap a room to add it to the group or take it
    out. A green check means it's playing.
  * **Recent:** The playlists and albums played lately, from Apple Music,
    Spotify or anything else your Sonos plays.
    * Tap one to start it again on the same speakers. The volume isn't touched.
    * The list starts with your Sonos favorites and fills in as you listen.
* **Now playing comes first:** Raise the keychain while a speaker is playing
  and it opens on Now playing, not the pal.
* **Or just ask:** "Play Kids Dance Party in the kitchen", "skip this song",
  "turn it down", "what's playing?"
* **Settings on the Mac** (optional, in `~/.config/puffs/config.json`):
  * `"sonos": false` turns Sonos off.
  * `"sonos_hosts": ["<speaker ip>"]` skips the search for speakers.
  * `"sonos_room": "<room>"` is the room used until you pick one.

### Haptics

Needs the optional buzz motor ([HAPTIC.md](HAPTIC.md)).

* **Feel the taps:** iOS-style taps: a click as you press, soft detents as
  a slider moves, a buzz when something fails.
* **Plug it in:** A quick purr as USB goes in (never at night).
* **The Haptics app:** Strength and Click volume (0% means no click sound)
  at the top; then the Library to try every pattern,
  and Make and Explore to make your own.

### Cameras

Google Nest cameras, through Google Home and your Mac. Setup and details:
[CAMERAS.md](CAMERAS.md).

* **An alert:** When a camera sees something that matters, a short clip plays
  full screen with one line on what happened. Swipe it up to put it away; it
  waits in Notifications. Camera alerts never wake the screen at night.
* **The Cameras app:** Each camera's last picture, today's events (tap to
  replay), and pause for an hour.
* **Just tell it:** Say "that's us" and it learns.

### Guide

* A QR code that opens the showcase page, for showing Puffs to a friend.

### Settings

See [Settings](#settings) below.

## Notifications

![A notification card](guide-images/watch-card.jpg) ![Changing a draft](guide-images/draft-talk.jpg)

* **Open them:** Pull down on home. The list comes down with your finger.
  Push it back up to close it.
* **What it watches:** The Mac looks at your new mail and your to-do list
  (`Lists/To-Do.md` in the vault) every 15 minutes.
  * Claude picks out what needs you: a real person asking something, or a
    to-do an email would move along. Newsletters, receipts and
    notifications are skipped.
  * Camera alerts and calendar invites join the same list.
* **A card:** Tap it. Puffs asks its question out loud.
  * Answer with the buttons (No is red, Yes is green), or press the top
    button and answer out loud.
  * You can also say things like "I already replied", "remind me
    tomorrow" or "stop flagging these".
  * Swipe a card sideways to clear it.
  * Invites: Accept or Decline with a tap.
* **Yes makes a draft:** The draft is saved to your mail's drafts folder.
* **Changing a draft by voice:** Tap Change, or press the top button, and
  ask ("make it shorter"). The draft updates. Ask a question and Puffs just
  answers it.
* **Looks good:** Marks it done. The draft waits in your drafts folder.
* **Nothing is ever sent:** Puffs only makes drafts. You send them yourself,
  from your mail app.
* **Your own watches:** Ask Puffs to keep an eye on something, like "tell
  me if I get an email from Dana" or "watch for concert tickets in
  Seattle".
  * It says its plan and asks first. Say yes, no or a change ("check it
    hourly").
  * Mail and to-do watches are checked every 15 minutes, web watches daily
    (or hourly). A one-off watch ends once it finds what you asked for.
  * Up to 10 at a time. A hit joins your notifications.
* **What it needs:** A mail account it can read: Gmail with an app password,
  or Fastmail with a token that has mail access. A drafts-only Gmail
  sign-in can't read mail, so it's skipped.

## Talking to your pal

![Listening](guide-images/listening.jpg) ![Thinking](guide-images/thinking.jpg) ![Speaking](guide-images/speaking.jpg)

* **Press the top button and talk:** Two rising notes, and the pal leans in
  to listen. On home you can tap the mic instead.
  * You can start talking as you press. The moment before is kept.
* **It never listens on its own:** The mics open only when you press, tap,
  or after its chime for a follow-up. There's no wake word in the shipped
  build.
* **While it listens:** Classic shows a purple arc round the rim, with dots
  that bounce with your voice. UI v2 shows a voice strip with your words as
  you say them.
* **Stopping:** A short pause after you finish sends it.
  * Press the top button again to send at once. If you haven't said
    anything yet, that cancels instead.
  * If you never start talking, it gives up after 15 seconds.
  * Two falling notes mean it has stopped listening.
* **Thinking:** The pal works on its laptop while the Mac and Claude find
  the answer.
* **The answer:** Puffs says it out loud, and the words appear in Messages
  as they're spoken.
* **Follow-ups:** After each answer the rising chime plays, then it listens
  for you, like a call. The mic opens only once the chime has finished, so
  it never hears itself. Keep talking, or say nothing and it stops with two
  falling notes.
* **Cut in:** Press the top button while it's talking. The voice stops, the
  whole answer appears, and it listens to you straight away.
* **Stop it:** Swipe up on home, or leave Messages, while it listens, thinks
  or speaks. It stops with two falling notes. While it's listening, nothing
  is sent.
* **Big jobs:** Research and plans run on your Mac in the background, and
  the answer comes back in Messages when it's ready.
* **If something's wrong:** A short message shows for a few seconds, like
  "Can't reach your Mac" or "Not on Wi-Fi".

## Settings

![Settings](guide-images/settings.jpg)

* **Getting around:** Tap a row to open its page. Swipe right to go back:
  the page follows your finger, and it goes back once you let go past about
  a third (or flick). Short pages stretch and spring back. Pull down to go
  home.
* **Connectivity:** The Wi-Fi network, and whether the Mac is Online or
  Not found.
* **Appearance:**
  * Brightness: a slider.
  * Dark mode: on by default. Off switches the apps to light. Home stays
    black.
  * Home screen: Pals or Watch.
  * UI: Classic or UI v2.
* **Sound & voice:**
  * Volume, with a chime so you hear the level.
  * Boost: louder than the top of the volume slider.
  * Chime: the sound it makes before it listens.
  * Voice: the voices your Mac offers. Tap one and it says hello in it.
* **Battery:** The charge, the voltage, where charging stops (4.1 V), USB
  power, the charge current (400 mA) and the charger chip's status.
* **Device:** Live status for Wi-Fi, battery, Mac and card.

## Making your own pals

* **The sheet:** One PNG with four rows, in this order: idle, listening,
  talking, wake.
  * Every frame is a square cell: 288, 320, 380 or 466 px. The current
    pals use 380.
  * Each row is one 2.6 second loop. About 48 frames a row plays smoothly;
    12 looks choppy.
  * Draw on pure black. Black is "off" on this screen, and it's what home
    looks like around your pal.
  * Thinking and sleep are made for you: thinking reuses listening, and
    sleep is a dimmed idle.
  * Wake plays once, when the pal wakes from a doze.
* **Its name:** The Pals page lists every folder under `puffs/sprites/` on
  the card, named after the folder. Name your sheet (or use `--name`) the way
  you want it to show.
* **Convert it:** `tools/sprites_to_sd.py` turns the sheet into the files
  the keychain plays, in `puffs/sprites/<name>/` under the folder you give.

```bash
/usr/bin/python3 -m pip install --user pillow numpy   # once
python3 tools/sprites_to_sd.py zip.png ~/Puffs/pals            # into a folder on the Mac
python3 tools/sprites_to_sd.py zip.png /Volumes/<your card>    # or straight onto the card
```

* **Upload over Wi-Fi:** The card can stay in the keychain.

```bash
python3 tools/puffs_upload_pals.py --src ~/Puffs/pals zip
```

* **How the upload works:** The files go to `puffs/sprites/zip.new` and
  swap in once they've all arrived.
  * The old set is kept beside it as `zip.old-1`. Nothing is deleted.
  * It reads the token from your Mac's settings file and never prints it.
* **Finding the keychain:** The tool tries `puffs.local` first, then the
  address the bridge last saw. `--host <address>` overrides both.
* **Then pick it:** Swipe up, Pals, and tap it.

## Battery and sleep

* **The battery:** An 850 mAh LiPo that fills the back of the case.
  * Resting on battery, a full charge lasts about 10 hours (measured
    overnight). Talking and scrolling use it faster: heavy use is closer to
    2 to 3 hours (an estimate, not measured).
* **Charging:** Plug in USB-C. The board's charger chip does the rest.
  * It charges at 400 mA, about half the cell's rating, and starts a flat
    cell gently.
  * It slows down by itself if it gets hot.
* **Full is 4.1 V:** Charging always stops there, a little short of the
  cell's 4.2 V, which is kinder to a battery that often sits plugged in.
* **How full:** Settings, Battery shows it, like "85% - Charging", in steps
  of 5, with 4.1 V as 100%.
  * The charger chip's fuel gauge learns a new battery over its first full
    charge. Until then the percentage is estimated from the voltage.
* **Resting:** After a minute idle, everything goes dark except the Z's
  floating up. Press the side button to rest it straight away.
  * **On battery:** Three minutes later only a small green dot is left. The
    chip naps and keeps Wi-Fi on lightly, so a camera alert still arrives
    in seconds. If your Mac can't be reached, Wi-Fi goes off and Puffs
    checks every 5 minutes. Overnight (9:30 PM to 7 AM) it checks in once an
    hour instead, only to send its battery log and pick up an update:
    no alerts, no sound. From 10:30 PM to 7 AM the green dot goes out
    too: the screen is off. A pick-up, a touch or the side button wakes it at once.
  * **On the charger:** Just the Z's. It never goes to the green dot or deep
    sleep.
* **Low battery:** Resting on battery at 10% or below, it sleeps deeply
  until you charge it or pick it up. Below 3.3 V it finishes what it's doing
  and turns itself off cleanly.
* **The status pill:** The battery fills with the charge left, with a small
  bolt while it charges, and turns red at 20% or below on battery.
* **Battery polarity:** If you ever swap the battery, check the red wire
  against the `+` mark again before plugging it in. Some batteries come wired
  the other way round, and the plug still fits: if the keychain shows "No
  battery", unplug it and check the wires.

# Setup: build it, flash it, connect your Mac

## Parts and assembly

Three parts and no 3D printing. The only soldering is the battery's plug.
You also need a USB-C cable that carries data, not just charge. The buzz
motor and a fuller speaker are optional upgrades: see the
[README](../README.md#hardware-parts-and-assembly).

| Part | What it's for | Link | Price |
|---|---|---|---|
| Waveshare ESP32-S3-Touch-AMOLED-1.75-B, with case | The whole device: round touchscreen, two mics, speaker, microSD slot, motion sensor, battery charger | [Amazon](https://www.amazon.com/dp/B0F7XTJ7JW) | $53.05 |
| YTKavq 3.7 V 850 mAh LiPo (102535) | The battery. It fills the back of the case | [Amazon](https://www.amazon.com/s?k=YTKavq+102535) | $8.99 |
| SanDisk Ultra 32 GB microSDHC | Holds the pals' animations and your chat history | [Amazon](https://www.amazon.com/dp/B00M55C0NS) | $21.77 |
| **Total** | | | **$83.81** |

Prices are in US dollars, before tax.

* **The board:** It ships in its case. Leave it in there.
* **Speaker:** It comes in the box.
  * The board has two small 2-pin sockets that look alike: one for the
    speaker, one for the battery.
  * Check the labels printed beside them and plug the speaker into its own.
* **Battery:** It comes with a larger PH2.0 plug. Cut it off and solder a
  small MX1.25 2-pin plug on instead, red to `+`. Hold it in with tape, not
  hot glue. Then check the polarity before you plug it in.
  * The red wire must line up with the `+` mark on the board's battery
    socket.
  * Small battery plugs aren't standard, and some cells come wired the
    other way round. A reversed battery can destroy the charger chip.
  * If it's reversed, don't force it. Swap the two pins in the plug (a pin
    or needle lifts the little latch), or use another cell.
* **microSD card:** 32 GB or smaller, formatted FAT32.
  * Bigger cards come as exFAT, which the keychain can't read.
  * On a Mac: Disk Utility, View, Show All Devices. Pick the card itself,
    then Erase as MS-DOS (FAT) with Master Boot Record.
  * It holds the pals' animations and your last 20 chats.

## Flashing the firmware

The full walk-through, with fixes for common problems, is in
[FLASHING.md](https://github.com/TrainUndrwater/puffs-keychain/blob/main/docs/FLASHING.md).

* **Tools, once (about 30 minutes):** Apple's command-line tools, a few
  Homebrew packages and Espressif's ESP-IDF 5.5.5.

```bash
xcode-select --install
brew install cmake ninja dfu-util python3
mkdir -p ~/esp && cd ~/esp
git clone -b v5.5.5 --recursive https://github.com/espressif/esp-idf.git
cd ~/esp/esp-idf && ./install.sh esp32s3
```

* **Your private settings:** Copy `firmware/config/secrets.cfg.example` to
  `firmware/config/secrets.cfg` and fill it in.
  * Your Wi-Fi name and password. It must be a 2.4 GHz network.
  * A sync token: a long random string the keychain and the Mac share.
    `python3 tools/set_sync_token.py` makes one and writes it to both places.
  * Your Mac's address, for example `http://your-mac.local:8765`. The name is
    in System Settings, General, Sharing, Local hostname.
  * Git ignores this file, so it never ends up on GitHub.
* **Flash it:** Plug the board in with the data cable, then:

```bash
. ~/esp/esp-idf/export.sh     # once per Terminal window
cd firmware
./flash.sh 0                  # day one: a self-test of screen, touch, mics, card and buttons
./flash.sh 5                  # the keychain as shipped
```

* **What the numbers mean:** `0` is a hardware check. `5` is the full
  Puffs, with every setting in `config/shipped.cfg`. The steps in between
  were stepping stones while it was built, and you can skip them. `6` adds
  the experimental wake word.
* **Later updates:** Over Wi-Fi, no cable: `tools/preflash.sh`, then
  `python3 tools/puffs_ota.py`. See [OTA.md](OTA.md).
* **Closing the log:** The flash ends in a live log. Quit it with Ctrl+].

## Your Mac: the bridge

The bridge is a small Python program, `companion/puffs_bridge.py`. It hears
what you said, asks Claude, speaks the answer, and keeps an eye on your mail.
Puffs for Mac, the menu bar app, runs it for you and restarts it if it
stops ([mac/README.md](../mac/README.md)). Set it up once:

```bash
brew install whisper-cpp
mkdir -p ~/Puffs/models
curl -L -o ~/Puffs/models/ggml-base.en.bin \
  https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.en.bin
cd companion
python3 -m venv .venv && .venv/bin/pip install --require-hashes -r requirements.txt
mkdir -p ~/.config/puffs && cp config.example.json ~/.config/puffs/config.json
ant auth login                    # or set ANTHROPIC_API_KEY
.venv/bin/python puffs_bridge.py  # a first test; after that Puffs for Mac runs it
```

* **Settings file:** `~/.config/puffs/config.json`, on your Mac only.
  * `token` must match the firmware's (`set_sync_token.py` does this).
  * `vault` is the folder Puffs writes to, `~/Documents/Puffs` by default.
    Open it in Obsidian as a vault if you like.
* **First run:** macOS asks whether Puffs can use your local network and
  your Documents folder. Allow both, or the keychain can't reach it.
* **Speech to text:** whisper.cpp turns your voice into text on the Mac.
  * Your words show up on the keychain while you're still talking.
  * With Mac + Anthropic, no audio leaves your Mac. Only the text goes to
    Claude. A GPT call sends live sound to OpenAI instead.
* **Spoken replies:** The bridge turns each sentence into speech and sends
  it to the keychain's speaker as it goes.
  * By default it uses the Mac's own voice (`"voice"` picks one; `say -v '?'`
    lists them).
  * For a warmer voice, set `"tts": "kokoro"` and put the Kokoro package in
    its own environment, `companion/.venv-tts`. The bridge starts the voice
    server itself, and falls back to the Mac voice if it isn't there.
  * With Kokoro you can pick Ava, Bella, Michael or Emma on the keychain.
* **Email drafts:** Drafts only, never sent. Puffs has no way to send mail.
  * "Draft a reply saying Friday works" makes one draft. Ask for changes
    and the same draft is updated, so there's only ever one version.
  * Every draft is saved in the vault's `Drafts/` folder.
  * To also put it in your Gmail or Fastmail drafts folder, list your
    accounts under `"mail_accounts"`. The setup for each is in
    [companion/README.md](https://github.com/TrainUndrwater/puffs-keychain/blob/main/companion/README.md).
  * With several accounts, say which: "from my work email".
  * Notifications also need to read your mail: a Gmail app password or a
    Fastmail token with mail access.
* **Calendar:** Ask "what's on tomorrow?". Puffs reads the Calendar app,
  never changes it.
  * Build the small calendar reader once with `companion/calendar/build.sh`
    (it needs Apple's command-line tools).
  * The first time, macOS asks whether Puffs Calendar may use your
    calendars. Say yes.
* **Other things it can do:** Search and add to your notes in the vault,
  keep lists like `Lists/Shopping.md`, and search the web (at most two
  searches a question).
* **Your style:** Put writing rules in `Style.md` in the vault, and answers
  and drafts follow them.

## Troubleshooting

* **"Can't reach your Mac", or Mac says Not found:**
  * Is the Puffs dot in the menu bar green? If not, choose Restart from it.
  * Are the keychain and the Mac on the same Wi-Fi?
  * Does `CONFIG_PUFFS_BRIDGE_URL` in `secrets.cfg` match your Mac's Local
    hostname, with port 8765? Flash again after changing it.
  * Did macOS ask about incoming connections for Python? Allow it in System
    Settings, Network, Firewall.
  * Is the token the same in `secrets.cfg` and your Mac's settings file?
    `python3 tools/set_sync_token.py` sets both, then flash again.
* **"Not on Wi-Fi":** Check the Wi-Fi name and password in `secrets.cfg`. It
  must be a 2.4 GHz network.
* **No voice, only text:**
  * Was it built with the speaker off (`CONFIG_PUFFS_SPEAKER=n`)? It's on by default.
  * Is Silent off (the pill at the top of the apps), and the volume up in
    Settings, Sound & voice?
  * Is the speaker in the speaker socket, not the battery one?
* **The voice list says "Mac offline":** The keychain can't reach the
  bridge. See the first item.
* **A plainer voice than you picked:** The Kokoro voice server isn't
  running, so the bridge used the Mac voice. Check that
  `companion/.venv-tts` exists and the bridge's log.
* **"No card", "Not on card", or a simple drawn critter instead of your pal:**
  * The card must be 32 GB or smaller and FAT32.
  * The pal's files must be in `puffs/sprites/<name>/` on the card.
* **Notifications stay empty:**
  * They need a mail account the Mac can read (see Notifications).
  * Is mail watching switched on in the Puffs menu?
* **"Gmail sign-in expired":** Run `python3 puffs_mail.py login <account>`
  in `companion/` again.
* **Calendar questions fail:** Allow Puffs Calendar in System Settings,
  Privacy & Security, Calendars.
* **The upload tool can't find the keychain:** Pass `--host` with its
  address, or let the bridge see it once.
* **The Mac can't find the board when flashing:** Try another USB-C cable
  (data, not charge-only), straight into the Mac.
  * Still stuck: hold the side (BOOT) button while you plug it in, then
    flash again.
  * More fixes are in [FLASHING.md](https://github.com/TrainUndrwater/puffs-keychain/blob/main/docs/FLASHING.md).

# Experimental: not in the shipped build

These are off in `config/shipped.cfg`, or live on their own branch. They may
change or go away.

* **Wake word:** Say "Hey Muse" (or our own "Hey Puffs") instead of pressing
  the button, while it's plugged in. Off, because it needs internal memory
  that now goes to smoother drawing. `./flash.sh 6` builds it in; then
  Settings, Sound & voice, Wake word switches between them. Details:
  [BUILDING.md](BUILDING.md#hey-muse-milestone-6-experimental).
* **Bluetooth LE nudges:** The Mac taps the keychain over Bluetooth instead
  of waiting for its next Wi-Fi check. Parked: the green-dot naps made it
  unneeded. [BLE.md](BLE.md).
* **Away from home:** Reach your Mac from your phone's hotspot. Built in,
  but off until you set it up: [AWAY.md](AWAY.md).
