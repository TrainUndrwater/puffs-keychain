# The Puck: the full manual

How to build, set up and use The Puck. [guide.html](guide.html) is the showcase
page; this is the full manual, for The Puck as shipped
(`firmware/config/shipped.cfg`). Features that are off or still on a branch
are under [Experimental](#experimental-not-in-the-shipped-build) at the end,
and what changed when is in [CHANGELOG.md](../CHANGELOG.md). The pictures live
in [guide-images/](guide-images/); some show an older look. This file is
written by hand: edit it here.

## What it is

The Puck is a small round screen for around the house: an animated character on
a 1.75-inch AMOLED, built on Waveshare's ESP32-S3 board. Press a
button and talk. A small program on your Mac hears you, asks Claude, and the
puck answers out loud.

* **Your Mac does the listening:** With Mac + Anthropic, speech becomes text
  on your Mac, with whisper.cpp. Only text goes to Claude.
* **Or GPT does:** With OpenAI chosen in Settings, Voice, live sound goes from
  The Puck to OpenAI during a call. What a question needs from your notes,
  mail or cameras goes to the model you chose.
* **The Puck stays home:** It talks to your Mac over your home Wi-Fi,
  and to OpenAI only during a GPT call.
* **Drafts, never sent:** The Puck writes email drafts, and you send them
  yourself. The one thing it can send is a drawing, when you ask, to you or to
  people on your own list.
* **Secrets stay out of git:** Wi-Fi details and tokens live in files git
  ignores.

# Using it: your pal day to day

## The faces

A face is a character that lives on home, standing in front of the clock:
Pip the penguin, Juniper the hare, Finn the orca and Ollie the otter. Each
one plays a single loop. Pick yours in Faces.

## Buttons and gestures

The keychain is held with the USB-C port on the side. The **top button**
talks and the **side button** rests.

| Do this | It does |
|---|---|
| Press the top button (or tap the mic on home) | Start talking; press again to send now, or to cancel if you haven't said anything |
| Press the top button while The Puck talks | Cut in: the voice stops and it listens to you |
| Swipe up on home | The apps |
| Swipe up on home while The Puck talks | Stops it with two falling notes; the apps don't open |
| Pull down on home | Now: your next long event or a fresh alert, the weather, your music |
| Push Now back up | Home |
| Push firmly on home | Switch faces, or put a drawing on home |
| Push firmly on a drawing in Gallery | Its Delete button |
| Push firmly on a speaker's tile | The Puck controls that room instead |
| Pull down on any app | Home. Each app slides up from the bottom, and a pull down takes it back |
| Swipe right on a page | Back one page, following your finger |
| Press the side button | Rest the screen |
| Tap, press a button or pick it up | Wakes it |
| Hold the top button several seconds | Power off (press it to turn on) |

* **A push is one firm press:** It isn't a long press: a light finger that
  stays does nothing. One buzz tells you it took. The Force app teaches the
  puck your own press. How it works: [PUSH.md](PUSH.md).
* **Pick it up:** Lift it and turn it toward you, like a watch, to wake it.
  If a Sonos speaker is playing, it opens on Now playing.

## Home

![Home](guide-images/shots/home-face.webp)

* **The look:** A big clock behind your character, a mic to talk and a Sonos
  button below, and a voice strip that shows your words as you talk.
* **The top of home:** Empty unless something is live, like music starting.
* **The weather card:** Hourly and five-day forecasts.
* **Resting:** After about a minute of nothing, only the time is left, in dim
  grey. See [Battery and sleep](#battery-and-sleep).
  * Tap the screen, press a button or pick it up to wake it. The face plays
    on from where it was.

## Now

* **Pull down on home:** What matters now, as cards: an event over an hour
  long or a fresh alert, the weather with today's high and low, and your music with a play
  button.
  * Tap an event for a card in Messages with its place and notes.
  * Scroll up for brightness.
* **Push it back up** to close it.

## The app drawer

![The app drawer](guide-images/shots/apps.webp)

* **Swipe up on home:** The apps: Chat, Faces, Sonos, Cameras, Settings,
  Notes, Guide, Gallery, Force and Alerts. Scroll for the rest. Haptics is in Settings.
  * Each icon squishes when you tap it.
  * Hold an icon to move it.
* **Close it:** Pull down from anywhere. The grabber at the top shows where.
* **Silent:** The switch above the apps turns the sound off: no chimes,
  clicks or spoken replies. Press to talk as usual, and the answer comes as
  text, with a soft double buzz when it arrives.
  * On, the switch turns orange. It stays on after a restart.
  * Live calls don't start, and turning Silent on ends one.
  * Camera alerts still wake the screen and show the picture, without
    reading it aloud. Buzzes stay on.
  * Sonos music isn't affected. Voice notes don't play back.
  * Chats are saved, but new memories aren't: it answers "Not saved:
    Silent is on."

### Chat (Messages)

![Messages](guide-images/chat.jpg)

* **Your conversation:** Your words in blue on the right, The Puck's on the
  left, newest at the bottom, like iOS Messages.
  * Tap Chat in the apps to open it. When you ask something, the answer
    opens here too.
  * Drag to scroll back. The history is kept on the card, so it's still
    there after a restart.
  * Email drafts land here as cards you can tap. A camera alert does only if
    you add context to it.
  * Music you ask for by voice shows as a thin card, and the talk ends by
    itself once it starts.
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

The Puck controls the Sonos speakers on your home Wi-Fi directly, with no Sonos
account. To ask for any song by voice while your Mac is off, sign in to Sonos
once: `python3 companion/puffs_sonos_signin.py`.
The Sonos button on home opens it too.

* **Four pages, side by side:** Swipe sideways to move between them. Pull
  down to go home.
  * **Now playing:** The cover, the song and the artist, with previous,
    play/pause and next. Long titles scroll on one line.
  * **Controls:** Shuffle, repeat, the transport buttons and volume.
    * Tap the volume pill for a slider per speaker.
    * Half of each slider's travel covers 0 to 20%, where most listening
      happens.
  * **Speakers:** A tile for every room. Tap one to join or leave the group.
    Push one to control that room instead.
  * **Recent:** The playlists and albums played lately, from Apple Music,
    Spotify or anything else your Sonos plays.
    * Tap one to start it again on the same speakers. The volume isn't touched.
    * It works with your Mac off.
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
  full screen with one line on what happened, then goes. It isn't kept in
  Alerts, Now or Messages. Camera alerts never wake the screen at night.
* **Add context:** While an alert is up, tap Add context and say what it was.
* **The Cameras app:** Each camera's last picture, today's events (tap to
  replay), and pause for an hour.
* **Just tell it:** Say "that's us" and it learns.

### Gallery

* **Every drawing The Puck made for you,** newest first. Tap one to open it.
* **Change it by voice:** With one open, press the top button and say what to
  change, or "send this to me". Changes are made by OpenAI from the picture
  itself, so the character keeps its look.
* **Delete one:** Push it, then tap Delete. Undo stays up for 6 seconds.

### Force

* **A test app for the push:** Teach it your press, practise, and pick how the
  buzz feels.

### Guide

* A QR code that opens the showcase page, for showing The Puck to a friend.

### Settings

See [Settings](#settings) below.

## Alerts

* **Open them:** Swipe up on home, then tap Alerts. Pull down to close it.
* **What it watches:** The Mac looks at your to-do list (`Lists/To-Do.md` in
  the vault) every 15 minutes, and Claude picks out what needs you. It
  doesn't check for new mail. Ask "any new email?" when you want to know.
* **Clear all:** At the end of the list, with 6 seconds to undo.
* **A card:** Tap it. The Puck asks its question out loud.
  * Answer with the buttons (No is red, Yes is green), or press the top
    button and answer out loud.
  * You can also say things like "that's done" or "remind me tomorrow".
  * Swipe a card sideways to clear it.
* **Yes makes a draft:** The draft is saved to your mail's drafts folder.
* **Changing a draft by voice:** Tap Change, or press the top button, and
  ask ("make it shorter"). The draft updates. Ask a question and The Puck just
  answers it.
* **Looks good:** Marks it done. The draft waits in your drafts folder.
* **Nothing is ever sent:** The Puck only makes drafts. You send them yourself,
  from your mail app.
* **Your own watches:** Ask The Puck to keep an eye on something, like "watch
  for concert tickets in Chicago".
  * It says its plan and asks first. Say yes, no or a change ("check it
    hourly").
  * To-do watches are checked every 15 minutes, web watches daily
    (or hourly). A one-off watch ends once it finds what you asked for.
  * Up to 10 at a time. A hit joins your alerts.

## Talking to your pal

![Listening](guide-images/shots/v2-listening.webp)

* **Press the top button and talk:** Two rising notes, and the pal leans in
  to listen. On home you can tap the mic instead.
  * You can start talking as you press. The moment before is kept.
* **It never listens on its own:** The mics open only when you press, tap,
  or after its chime for a follow-up. There's no wake word in the shipped
  build.
* **While it listens:** A voice strip shows your words as you say them.
* **Stopping:** A short pause after you finish sends it.
  * Press the top button again to send at once. If you haven't said
    anything yet, that cancels instead.
  * If you never start talking, it gives up after 15 seconds.
  * Two falling notes mean it has stopped listening.
* **Thinking:** The Mac and Claude find the answer.
* **The answer:** The Puck says it out loud, and the words appear in Messages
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
* **Reminders and timers (with OpenAI chosen):** Say "remind me at 5 to
  call the plumber", "set a timer for 20 minutes", "what are my reminders?"
  or "cancel the 6 o'clock one".
  * The Puck keeps them itself, 20 at most, over a restart and with your Mac
    off. They don't repeat.
  * One comes up as a card with a chime. With Silent on it's the card only.
    Between 9:30 PM and 7 AM it makes a sound only if you set it for then.
* **Short answers:** Ask about your day and it tells you what matters, and it
  may suggest one place to go, with its card under the words.
* **If Wi-Fi drops in a live talk:** It waits a few seconds, keeps your words
  and connects again. This has only been tried in practice drops.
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
* **Resting:** After a minute idle, only the time is left, in dim grey: a
  little brighter by day than after sunset. Press the side button to rest it
  straight away.
  * **On battery:** The screen goes fully off 10 minutes later (3 at night),
    and the chip naps with Wi-Fi on lightly, so a camera alert still arrives
    in seconds. If your Mac can't be reached, Wi-Fi goes off and The Puck
    checks every 5 minutes. Overnight (9:30 PM to 7 AM) it checks in once an
    hour instead: no alerts, no sound.
  * **On the charger:** The time stays on.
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
  The Puck, with every setting in `config/shipped.cfg`. The steps in between
  were stepping stones while it was built, and you can skip them. `6` adds
  the experimental wake word.
* **Later updates:** Over Wi-Fi, no cable: `tools/preflash.sh`, then
  `python3 tools/puffs_ota.py`. See [OTA.md](OTA.md).
* **Closing the log:** The flash ends in a live log. Quit it with Ctrl+].

## Your Mac: the bridge

The bridge is a small Python program, `companion/puffs_bridge.py`. It hears
what you said, asks Claude, speaks the answer, and keeps an eye on your mail.
The Mac app in the menu bar runs it for you and restarts it if it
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
.venv/bin/python puffs_bridge.py  # a first test; after that the Mac app runs it
```

* **Settings file:** `~/.config/puffs/config.json`, on your Mac only.
  * `token` must match the firmware's (`set_sync_token.py` does this).
  * `vault` is the folder The Puck writes to, `~/Documents/Puffs` by default.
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
* **Email drafts:** What you write is only ever a draft. You send it yourself.
  * "Draft a reply saying Friday works" makes one draft. Ask for changes
    and the same draft is updated, so there's only ever one version.
  * Every draft is saved in the vault's `Drafts/` folder.
  * To also put it in your Gmail or Fastmail drafts folder, list your
    accounts under `"mail_accounts"`. The setup for each is in
    [companion/README.md](https://github.com/TrainUndrwater/puffs-keychain/blob/main/companion/README.md).
  * With several accounts, say which: "from my work email".
  * Asking about your mail needs an account the Mac can read: a Gmail app
    password or a Fastmail token with mail access.
* **Calendar:** Ask "what's on tomorrow?". The Puck reads the Calendar app,
  never changes it.
  * Build the small calendar reader once with `companion/calendar/build.sh`
    (it needs Apple's command-line tools).
  * The first time, macOS asks whether Puffs Calendar may use your
    calendars. Say yes.
* **Email and calendar with the Mac off (optional, Fastmail only):**
  `python3 tools/puffs_fastmail.py setup` asks for two sign-ins made only for
  The Puck. It then reads mail and calendar, saves drafts and emails drawings
  by itself, with OpenAI on.
  * It can also change a draft (the one before stays in Drafts), answer an
    invite once you've clearly said yes, and add to, change or take lines out
    of your lists and notes. These have only been tried in tests so far.
  * It never deletes mail, and sends drawings only to people on your list, ten
    a day. Those limits are in The Puck's own software, not in the sign-ins.
  * The sign-ins sit in The Puck's memory without encryption. If it's lost or
    stolen, remove both at Fastmail. `puffs_fastmail.py forget` erases them.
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
  of waiting for its next Wi-Fi check. Parked: light Wi-Fi while
  resting made it unneeded. [BLE.md](BLE.md).
* **Away from home:** Reach your Mac from your phone's hotspot. Built in,
  but off until you set it up: [AWAY.md](AWAY.md).
