# Puffs: the guide

How to build, set up and use Puffs. [guide.html](guide.html) is the showcase
page; this is the full manual. The pictures live in
[guide-images/](guide-images/). This file is built by
`python3 tools/build_guide.py`. Edit the text there and rebuild.

## What it is

Puffs is a privacy-first pocket pal: a little animated character on a round
1.75-inch AMOLED keychain, built on Waveshare's ESP32-S3 board. Press a
button and talk. A small program on your Mac hears you, asks Claude, and the
pal answers out loud.

* **Your Mac does the listening:** Speech becomes text on your Mac, with
  whisper.cpp. Only text goes to Claude.
* **The keychain stays home:** It talks only to your Mac, over your home
  Wi-Fi.
* **Drafts, never sent:** Puffs can write email drafts for you. It never
  sends anything.
* **Secrets stay out of git:** Wi-Fi details and tokens live in files git
  ignores.

# Using it: your pal day to day

## The pals and their moods

Pick one to see its moods. These are the older Tansy, Flurry and Juniper
sheets in `avatar/sheets/`; every pal has the same moods.

| Pose | | When you see it |
|---|---|---|
| Idle | ![Idle](guide-images/tansy-idle.webp) | Nothing's happening. It breathes and blinks. |
| Listening | ![Listening](guide-images/tansy-listening.webp) | The mic is open: you pressed BOOT, or it's waiting for a follow-up. |
| Thinking | ![Thinking](guide-images/tansy-working.webp) | Working on its laptop while the Mac and Claude find the answer. |
| Sleep | ![Sleep](guide-images/tansy-sleep.webp) | Dozing after a minute of nothing, with Z's drifting up. |
| Wake | ![Wake](guide-images/tansy-wake.webp) | Just woke up: it shakes off the Z's and waves. |

## Buttons and gestures

* **Press BOOT:** Start talking. Press it again to send right away, or to cancel if you haven't said anything.
  ![Press BOOT](guide-images/listening.jpg)
* **Swipe up on home:** Opens the app drawer. Pull it back down to close it.
  ![Swipe up on home](guide-images/apps.jpg)
* **Swipe up while Puffs talks:** Stops it mid-sentence with two falling notes. You stay on home; the drawer doesn't open.
* **Swipe down on home:** Opens Chat on your latest exchange.
  ![Swipe down on home](guide-images/chat.jpg)
* **Double-tap the case:** Wakes it, even with the screen off.
* **Pick it up:** Lift it and turn it toward you, like a watch, to wake it.


| Do this | It does |
|---|---|
| Press BOOT | Start talking; press again to send now or cancel |
| Swipe up on home | The app drawer |
| Swipe up while Puffs talks | Stops it, stays on home |
| Swipe down on home | Chat |
| Tap, double-tap the case, pick it up, or press BOOT | Wakes it |
| Swipe up from the bottom of Pals or Settings | Back home |
| Swipe right on a page | Back, following your finger |
| Press PWR once | Rest the screen: just a small green dot |
| Hold PWR several seconds | Power off |

## Home

![Home](guide-images/home.jpg)

* **Your pal:** It lives on pure black and breathes and blinks while
  nothing's happening.
* **The orange badge:** The number at the top counts Watching items, things
  waiting on you. Tap it to go through them.
* **Dozing:** After about a minute of nothing, the screen dims, the pal
  falls asleep and Z's drift up from its head.
  * Tap the screen, press BOOT, double-tap the case or pick it up to wake
    it. It shakes off the Z's and waves.

## The app drawer

![The app drawer](guide-images/apps.jpg)

* **Swipe up on home:** The apps: Chat, Pals, Music, Watching, Haptics and Settings.
  * Each icon squishes when you tap it.
  * The red number on Watching is how many items wait on you.
* **Close it:** Pull down from anywhere. The grabber at the top shows where.
* **Silent:** The pill above the apps turns all sound off: no chimes, no
  spoken replies. You still talk to it as usual, and the answers come as
  text only. The Mac doesn't make the voice at all, so answers arrive
  sooner.
  * On, the pill turns white, and a small hat-and-glasses icon sits beside
    the battery number on home.
  * Chats and memories are still saved; only the sound is off.
  * It stays on after a restart until you tap it again.

### Chat

![Chat](guide-images/chat.jpg)

* **Your conversation:** Your words in blue on the right, Puffs' in grey on
  the left, with the time above.
  * Swipe down on home is a shortcut to it.
  * Drag to scroll back. Your last 20 exchanges are kept on the card, so
    they're still there after a restart.
* **Talking in Chat:** Press BOOT, or just speak. When Chat is open and
  quiet it chimes once and listens for a few seconds. Later turns don't
  chime: it just listens again after each answer.
  * While your words are being written down, a blue bubble with three
    white dots stands in for them.
  * The purple arc shows while it listens, like on home.
* **Close it:** Drag up from the grabber at the bottom. It also closes by
  itself after about 20 quiet seconds.
  * Closing it while Puffs talks stops the voice. The answer is still saved.

### Pals

![Pals](guide-images/pals.jpg)

* **Browse:** Swipe left or right. The pal in view is big in the middle,
  its neighbours small at the sides.
* **Choose:** Makes it your pal, and the keychain remembers it.
  * Your current pal has a green check instead.
  * A pal whose files aren't on the card says "Not on card".
  * Pals come in different sizes. Switching to one of another size
    restarts the keychain once.
* **The pals:** Tansy, Moss, Pip, Fox, Zip, Flurry the snowman and
  Juniper the reindeer.
  * Moss, Pip and Fox are tall head-and-shoulders pals that sit on the
    bottom edge of the screen.
* **Close it:** Swipe up from the bottom.

### Music

Puffs controls the Sonos speakers on your home Wi-Fi. Your Mac finds them by
itself and talks to them directly: no Sonos account, no sign-in, no cloud.

* **Four pages, side by side:** Swipe sideways to move between them. Swipe up
  is still the app drawer and swipe down is still Chat.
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
* **Music is home while it plays:** Raise the keychain while a speaker is
  playing and it opens on Now playing, not the pal. When the music stops, home
  is the pal again.
* **Or just ask:** "Play Kids Dance Party in the kitchen", "skip this song",
  "turn it down", "what's playing?"
* **Settings on the Mac** (optional, in `~/.config/puffs/config.json`):
  * `"sonos": false` turns Music off.
  * `"sonos_hosts": ["<speaker ip>"]` skips the search for speakers.
  * `"sonos_room": "<room>"` is the room used until you pick one.

### Haptics

* **Feel the taps:** A small motor inside gives iOS-style taps: a click as
  you press, soft detents as a slider moves, a buzz when something fails.
* **The Haptics app:** Try every pattern in the Library, tune how strong
  taps feel in Settings, and make your own in Make and Explore.

### Watching

![A Watching item](guide-images/watch-card.jpg) ![Changing a draft](guide-images/draft-talk.jpg)

* **What it watches:** Every 15 minutes the Mac looks at your new mail and
  your to-do list (`Lists/To-Do.md` in the vault).
  * Claude picks out what needs you: a real person asking something, or a
    to-do an email would move along. Newsletters, receipts and
    notifications are skipped.
  * Each one becomes a short spoken question.
* **An item:** Tap the orange badge, or a row in Watching. Puffs asks the
  question out loud.
  * Tap No (red) or Yes (green), or press BOOT and answer out loud.
  * You can also say things like "I already replied", "remind me
    tomorrow" or "stop flagging these".
  * Swipe left to skip to the next one. Swipe up to go home; it stays
    waiting.
* **Yes makes a draft:** "Writing your draft…", then the draft itself, saved
  to your mail's drafts folder.
* **Changing a draft by voice:** Tap Change, or press BOOT. It works like
  Chat.
  * The draft dims behind the conversation.
  * Your words appear in blue on the right, Puffs' answers in grey on the
    left, and Puffs says them out loud.
  * A pulsing purple mic at the bottom means it's listening.
  * Ask for a change ("make it shorter") and the draft updates. Ask a
    question and Puffs just answers it.
* **Looks good:** Marks it done. The draft waits in your drafts folder.
* **The buttons:** One style everywhere: No is red, Yes and Looks good are
  green.
* **Nothing is ever sent:** Puffs only makes drafts. You send them yourself,
  from your mail app.
* **Your own watches:** Ask Puffs to keep an eye on something, like "tell
  me if I get an email from Dana" or "watch for concert tickets in
  Seattle".
  * It says its plan and asks "Watch it?". Tap Watch it (green) or Cancel
    (red), or just say yes, no or a change ("check it hourly").
  * Once it's saved, Puffs says "Sounds good, I'll take it from here."
  * Mail and to-do watches are checked every 15 minutes, web watches daily
    (or hourly). A one-off watch ends once it finds what you asked for.
  * Up to 10 at a time. A hit joins the items waiting on you.
* **The Watching app:** The items waiting on you, your watches under
  Keeping an eye on (tap one to hear how it's going, with Stop and Keep),
  "+ New watch", the drafts it made, and Watching settings.
  * Swipe up anywhere to close it, once the list is at its end.
  * Mail, To-do list and Drafts can each be switched off.
  * How often: 5, 15 or 60 minutes, and when it last checked.
* **What it needs:** A mail account it can read: Gmail with an app password,
  or Fastmail with a token that has mail access. A drafts-only Gmail
  sign-in can't read mail, so Watching skips it and says so.

## Talking to your pal

![Listening](guide-images/listening.jpg) ![Thinking](guide-images/thinking.jpg) ![Speaking](guide-images/speaking.jpg)

* **Or just say "Hey Muse":** While it's plugged in, saying "Hey Muse" (or
  "Hi Muse") does the same as pressing BOOT. Then ask your question; a pause
  sends it. It works from across the room.
  * Settings, Sound & voice, Wake word: tap it to switch between Hey Muse,
    Hey Puffs and Off.
  * "Hey Puffs" is our own word, trained on the Mac. It appears once its model
    is on the card (see BUILDING.md) and is still being tested.
  * The word is heard on the keychain itself: nothing leaves it until then.
* **Press BOOT and talk:** Two rising notes, and the pal leans in to listen.
  * You can start talking as you press. The moment before is kept.
  * Holding BOOT while you talk and letting go works too.
* **The purple arc:** A thick purple arc round the top-right of the rim,
  with white dots that bounce with your voice, means it's listening.
  * It shows on home and in Chat, only while the mic is open.
* **Your words:** They appear a word at a time in a blue bubble as you speak.
* **Stopping:** A short pause after you finish sends it.
  * Press BOOT again to send at once. If you haven't said anything yet,
    that cancels instead.
  * If you never start talking, it gives up after 15 seconds.
  * Two falling notes mean it has stopped listening.
* **Thinking:** The pal works on its laptop with a "One sec…" bubble.
* **The answer:** Puffs says it out loud, and the words appear in a white
  bubble as they're spoken.
  * A long answer grows, then scrolls with the words.
  * To read answers in Chat instead, turn on Settings, Sound & voice,
    Replies in chat.
* **Follow-ups:** In Chat, after each answer the rising chime plays, then
  it listens for you, like a call. The mic opens only once the chime has
  finished, so it never hears itself. Just keep talking, or say nothing and
  it stops with two falling notes. On home, follow-ups listen without a
  chime.
* **Turn by turn:** It never listens while it's talking, and it never
  listens on its own: the mic opens only when you press, tap or speak after
  its chime.
* **Cut in:** Press BOOT while it's talking. The voice stops, the whole
  answer appears, and it listens to you straight away, with no chime. Pause
  when you're done and it answers that.
* **Pauses:** While you talk, it waits for a real pause (over a second) once
  the words have stopped coming in, so a breath mid-sentence doesn't cut you
  off.
* **Stop it:** Swipe up at any point: while it listens, thinks or speaks.
  It stops with two falling notes and home goes back to the plain pal.
  While it's listening, nothing is sent.
* **If something's wrong:** A short message shows for a few seconds, like
  "Can't reach your Mac" or "Not on Wi-Fi".

## Settings

![Settings](guide-images/settings.jpg)

* **Getting around:** Tap a row to open its page. Swipe right to go back:
  the page follows your finger with the last one sliding in underneath, and
  it goes back once you let go past about a third (or flick). The same works
  in Haptics and Watching, and short pages stretch and spring back.
  Swipe up from the bar at the bottom to go home.
* **Connectivity:** The Wi-Fi network, and whether the Mac is Online or
  Not found.
* **Appearance:**
  * Brightness: a slider. Dozing dims relative to it.
  * Dark mode: on by default. Off switches the drawer, Pals, Settings,
    Chat and Watching to light. Home stays black.
* **Sound & voice:**
  * Volume, with a chime so you hear the level.
  * Boost: louder than the top of the volume slider.
  * Volume and Boost show when the speaker is turned on in the
    firmware.
  * Voice: the voices your Mac offers. Tap one and it says hello in it.
  * Replies in chat: off by default, so Puffs answers on home. On sends
    answers to Chat.
* **Watching:** Opens the Watching app.
* **Device:** Live status for Wi-Fi, battery, Mac and card.
  * Always on is an experiment, off by default.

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
* **Which slot:** The Pals page lists a fixed set of names: tansy, moss,
  pip, fox, zip, flurry and juniper. Name your sheet after one, or use `--name`,
  to put your art in that slot.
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
* **Then pick it:** Swipe up, Pals, Choose.

## Battery and sleep

* **Charging:** Plug in USB-C. The board's charger chip does the rest.
  * It charges gently, at 200 mA, and starts a flat cell at 25 mA.
  * It slows down by itself if it gets hot.
* **Full is 4.1 V:** Charging always stops there, a little short of the
  cell's 4.2 V, which is kinder to a battery that mostly sits plugged in.
* **How full:** Settings, Device, Battery shows it, like "85% - Charging",
  in steps of 5, with 4.1 V as 100%.
  * The charger chip's fuel gauge learns a new battery over its first full
    charge. Until then the percentage is estimated from the voltage.
* **Low battery:** Below 3.3 V on battery, Puffs finishes what it's doing
  and turns itself off cleanly. Plug it in to charge.
* **Resting, plugged in or not:** After a minute idle, everything goes dark
  except the Z's floating up. Three minutes later only a small green dot is
  left, so you know it's still on.
  * Press PWR once to rest it straight away: just the green dot.
* **The status bar:** The battery icon is white and fills with the charge
  left, with a small bolt while it charges. It turns red at 20% or below on
  battery.
* **On battery:** It never turns itself off just for sitting idle.
  * A tap, BOOT or the wake word brings it back.
  * It only powers off by itself when the battery is truly empty (below
    3.3 V).
* **Battery polarity:** If you ever swap the battery, check the red wire
  against the `+` mark again before plugging it in. Some batteries come wired
  the other way round, and the plug still fits: if the keychain shows "No
  battery", unplug it and check the wires.


# Setup: build it, flash it, connect your Mac

## Parts and assembly

Three parts, no soldering and no 3D printing. You also need a USB-C cable
that carries data, not just charge.

| Part | What it's for | Link | Price |
|---|---|---|---|
| Waveshare ESP32-S3-Touch-AMOLED-1.75-B, with case | The whole device: round touchscreen, two mics, speaker, microSD slot, motion sensor, battery charger | [Amazon](https://www.amazon.com/dp/B0F7XTJ7JW) | $53.05 |
| EEMB 3.7 V 320 mAh LiPo (LP402535), MX1.25 2-pin plug | The battery | [Amazon](https://www.amazon.com/dp/B08215N9R8) | $9.94 |
| SanDisk Ultra 32 GB microSDHC | Holds the pals' animations and your chat history | [Amazon](https://www.amazon.com/dp/B00M55C0NS) | $21.77 |
| **Total** | | | **$84.76** |

Prices are in US dollars, before tax.

* **The board:** It ships in its case. Leave it in there.
* **Speaker:** It comes in the box.
  * The board has two small 2-pin sockets that look alike: one for the
    speaker, one for the battery.
  * Check the labels printed beside them and plug the speaker into its own.
* **Battery:** Check the polarity before you plug it in.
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
./flash.sh 5                  # the everyday firmware
```

* **What the numbers mean:** `0` is a hardware check. `5` is the full
  Puffs. The steps in between were stepping stones while it was built, and
  you can skip them.
* **Closing the log:** The flash ends in a live log. Quit it with Ctrl+].

## Your Mac: the bridge

The bridge is a small Python program, `companion/puffs_bridge.py`. It hears
what you said, asks Claude, speaks the answer, and keeps an eye on your mail.
Leave it running while you use Puffs.

```bash
brew install whisper-cpp
mkdir -p ~/Puffs/models
curl -L -o ~/Puffs/models/ggml-base.en.bin \
  https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.en.bin
cd companion
python3 -m venv .venv && .venv/bin/pip install --require-hashes -r requirements.txt
mkdir -p ~/.config/puffs && cp config.example.json ~/.config/puffs/config.json
ant auth login                    # or set ANTHROPIC_API_KEY
.venv/bin/python puffs_bridge.py  # leave it running
```

* **Settings file:** `~/.config/puffs/config.json`, on your Mac only.
  * `token` must match the firmware's (`set_sync_token.py` does this).
  * `vault` is the folder Puffs writes to, `~/Documents/Puffs` by default.
    Open it in Obsidian as a vault if you like.
* **First run:** macOS may ask whether Python can accept incoming
  connections. Allow it, or the keychain can't reach the bridge.
* **Speech to text:** whisper.cpp turns your voice into text on the Mac.
  * Your words show up on the keychain while you're still talking.
  * No audio leaves your Mac. Only the text goes to Claude.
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
  * Watching (below) also needs to read your mail: a Gmail app password or
    a Fastmail token with mail access.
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
  * Is `puffs_bridge.py` running?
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
  * Is Silent off, and the volume up, in Settings, Sound & voice?
  * Is the speaker in the speaker socket, not the battery one?
* **The voice list says "Mac offline":** The keychain can't reach the
  bridge. See the first item.
* **A plainer voice than you picked:** The Kokoro voice server isn't
  running, so the bridge used the Mac voice. Check that
  `companion/.venv-tts` exists and the bridge's log.
* **"No card", "Not on card", or a simple drawn critter instead of your pal:**
  * The card must be 32 GB or smaller and FAT32.
  * The pal's files must be in `puffs/sprites/<name>/` on the card.
* **Watching stays empty:**
  * It needs a mail account it can read (see Watching).
  * Watching settings shows when it last checked, and a note if a mail
    account was skipped.
* **"Gmail sign-in expired":** Run `python3 puffs_mail.py login <account>`
  in `companion/` again.
* **Calendar questions fail:** Allow Puffs Calendar in System Settings,
  Privacy & Security, Calendars.
* **The upload tool can't find the keychain:** Pass `--host` with its
  address, or let the bridge see it once.
* **The Mac can't find the board when flashing:** Try another USB-C cable
  (data, not charge-only), straight into the Mac.
  * Still stuck: hold BOOT while you plug it in, then flash again.
  * More fixes are in [FLASHING.md](https://github.com/TrainUndrwater/puffs-keychain/blob/main/docs/FLASHING.md).

