<p align="center"><img src="docs/guide-images/readme-hero.webp" width="320" alt="The puck: a round screen with Pip the penguin moving in front of the clock"></p>

<h1 align="center">Meet the puck.</h1>
<p align="center"><b>The remote that talks back.</b><br>
Play music in any room, see who just pulled in, or ask for a drawing of a fox. Build it yourself from three parts.</p>

<p align="center"><a href="https://trainundrwater.github.io/puffs-keychain/guide.html"><b>See the showcase page ›</b></a> &nbsp;·&nbsp; <a href="docs/GUIDE.md">Full manual</a> &nbsp;·&nbsp; <a href="docs/BUILDING.md">Building it</a></p>

<p align="center"><img src="docs/guide-images/readme-screens.png" width="760" alt="Five screens on the puck: listening, a chat that saves to memory, the notification list, an email draft, and the weather card"></p>

## Contents

1. [What the puck is](#what-the-puck-is)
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
4. [Talking to the puck](#talking-to-the-puck)
5. [Privacy and security](#privacy-and-security)
6. [Automated unit tests](#automated-unit-tests)
7. [The Mac app](#the-mac-app)
8. [Syncing and flashing: Wi-Fi or USB](#syncing-and-flashing-wi-fi-or-usb)
9. [Install](#install)
10. [Tech specs](#tech-specs)
11. [Experimental: not in the shipped build](#experimental-not-in-the-shipped-build)
12. [All the docs](#all-the-docs)
13. [Release notes, credits and licences](#release-notes-credits-and-licences)

## What the puck is

The puck is a small round screen for around the house, named after its shape. It plays music on your Sonos, shows you what your Nest cameras see, keeps an eye on your mail, and answers out loud when you talk to it. It has four characters to pick from. It's made of a few pieces that work together:

* **The puck:** What you hold, about 51 mm across. A round touchscreen, two mics, a speaker and an optional buzz motor. Press the top button and talk.
* **The AI:** Anthropic or OpenAI, picked with one switch. With OpenAI, the puck talks to GPT live, and your Mac looks things up for it. With Mac + Anthropic, your Mac turns your speech into text, asks Claude and makes the voice.
* **The Mac app:** A menu bar app that runs the bridge, which handles mail, calendar, cameras and voice notes. It turns each feature on or off.
* **Your home:** Your Sonos speakers, your Nest cameras, and your mail, calendar and to-dos.

You'll still see its first name, Puffs, in the repo's address, the Mac app, folder names and commands.

```
 The puck  ──────Wi-Fi──>  Mac bridge (in the Mac app)  ──>  Anthropic (Claude)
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
* **Home:** Your face, or a Watch-style clock face if you'd rather. The top of home stays empty unless something is live, and the weather card shows hourly and five-day forecasts.
* **Now:** Pull down on home for what matters now: your next long event or a fresh alert, the weather, and your music with a play button. Scroll up for brightness.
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
| [Messages](#messages) | Your chat with the puck | Anthropic (Claude) through your Mac, or OpenAI (GPT) |
| [Notes](#notes) | Record a voice note or a meeting; read the write-up and tick off its to-dos | Your Mac, which writes it up with Claude |
| [Faces](#faces) | Pick the face on your screen | The microSD card |
| [Sonos](#sonos) | Play music on any room or group | Sonos speakers on your Wi-Fi |
| [Cameras](#cameras) | Your Nest cameras and today's events | Google Home, through your Mac |
| [Alerts](#alerts) | What needs you: to-dos and the things you asked it to watch for | Your lists and the web, through your Mac |
| Guide | A QR code that opens the showcase page | Nothing: it's built in |
| Gallery | The drawings the puck made for you, full screen. Moving drawings play. Push one to delete it | OpenAI, when you change a drawing |
| Force | A test app for the firm push: teach it your press, practise, and pick how it feels | Your Mac, which works out the setting |
| [Settings](#settings) | Wi-Fi, sound, battery and the rest | The puck and your Mac |

### Messages

<p align="center"><img src="docs/guide-images/chat.jpg" width="300" alt="A chat on the puck"></p>

* **One place for every conversation:** Newest at the bottom, like iOS Messages. Tap Chat in the apps to open it, or just ask: the answer opens here. Pull down from the top to close it.
* **Everything lands here:** Answers, email drafts, drawings, and camera cards that you tap to replay.
* **Drawings:** Ask for a picture and a card waits in Messages with your whole request until it's ready. The drawing fills the screen once, then stays in the chat and in Gallery. Ask for a change while it's drawing and it starts over with both asks. Open one in Gallery and press the top button to change it by voice, or to email it to yourself.
* **Silent:** The pill at the top of the apps turns off chimes and spoken replies. Answers come as text only.

### Notes

Voice notes for an idea, a list or a whole meeting.

* **Start one:** Tap Notes in the apps, or ask the puck to take a note or record a meeting. The puck answers first, then the recording screen slides up.
* **While it records:** A white waveform and the time, with Pause. A note can run up to 4 hours. Pull down to use the rest of the puck and it keeps recording, with a red pill at the top of every screen that brings you back. The side button darkens the screen and keeps recording, with a big clock for long meetings; a touch lights it again. The top button brings the note back, and a second press stops it.
* **Written up on your Mac:** Your Mac turns the recording into text with whisper.cpp, then writes it up: a title, a short summary for longer notes, and the to-dos it heard. Each note is a Markdown file in `~/Documents/Puffs/Notes`, so you can read and edit it in Obsidian too.
* **On the puck:** The newest 30 notes as cards. Open one for its summary, to-dos you can tick (they're ticked on the Mac too), the transcript, and the recording to play back.
* **Ask about them:** "What were the to-dos from this morning's meeting?" The puck looks through your notes to answer.

### Faces

<p align="center"><img src="docs/guide-images/readme-faces.webp" width="760" alt="Four screens on the puck: Pip the penguin, Juniper the hare, Finn the orca and Ollie the otter, each moving in front of the clock"></p>

* **Four characters:** Pip the penguin, Juniper the hare, Finn the orca and Ollie the otter. The one you pick stands in front of the clock on home. Their face files aren't in this repository.
* **Tap to pick:** Each face plays its own loop on home. Push firmly on home to switch without opening the app, or to put one of your drawings there.
* **Make your own:** The steps are in [BUILDING.md](docs/BUILDING.md).

### Sonos

The puck finds the Sonos speakers on your home Wi-Fi and controls them directly, with no Sonos account. To ask for any song by voice while your Mac is off, sign in to Sonos once with `companion/puffs_sonos_signin.py`.

<p align="center"><img src="docs/guide-images/readme-music.png" width="760" alt="Four Sonos screens: Now playing, the Speakers list, Recently played, and Controls"></p>

* **Now playing:** When music is on, raise the puck to see the song and its cover.
* **Every room, any group:** Play in one room or group several. Tap the speaker names at the top of Now playing for a tile per room: tap a tile to join or leave, push one to control that room instead. Tap the volume ring while rooms are grouped to see each speaker's own volume as a %.
* **Recently played:** Tap to start it again on the same speakers. Apple Music & Spotify, side by side. Works with your Mac off.
* **Volume ring:** Drag the ring around the edge of Now playing to set the volume. It stops at the limit set on your Mac. While Sonos is open, the top button turns it up and the side button turns it down, 2% a press; hold to keep going.
* **Controls:** Play, skip, shuffle and repeat. Or ask from home: "Play Debussy in the kitchen."

### Cameras

The puck works with Google Nest cameras through Google Home. When one sees something, the puck wakes, plays a short clip with one line on what happened, then goes back to what it was doing. You choose what counts: anything that moves (a burst from one camera is one alert), or only deliveries, and whether people your Mac recognises are skipped. Faces are checked on your Mac and never leave it.

<p align="center"><img src="docs/guide-images/readme-cameras.jpg" width="760" alt="Four camera screens: a Nest notification full screen, the notification list, a camera card in Messages, and telling the puck that was you"></p>

* **Wakes up and shows you:** A short clip plays full screen, with one line on what happened.
* **Says what happened:** The AI you picked looks at pictures from the clip (OpenAI only if you allow pictures): a car pulling in, a UPS driver at the door. It never guesses who a person is.
* **The Cameras app:** Each camera's last picture, today's events, pause for an hour, and the settings: full screen or not, deliveries only, skip family, and quiet hours at night.
* **Just tell it:** On an alert, tell the puck what it was ("that's us") and it remembers, so it won't bother you next time. Quiet at night.
* **Setup:** Google's Device Access for your Nest account, a one-time $5 fee paid to Google. Details: [CAMERAS.md](docs/CAMERAS.md).

### Alerts

* **What needs your attention:** To-dos and the things you asked it to watch for, newest on top. It doesn't check for new mail: ask "any new email?" when you want to know. The app's icon shows how many are waiting.
* **Clear them:** Swipe one away, or use Clear all. Undo stays up for 6 seconds.
* **Camera alerts aren't kept here:** They play full screen, then go. Today's events are in the Cameras app.
* **What the puck keeps an eye on:** Ask it to watch for something on the web or in your to-dos, and pause or delete it later.

### Settings

<p align="center"><img src="docs/guide-images/settings.jpg" width="300" alt="Settings on the puck"></p>

* **iOS-style pages:** Connectivity (Wi-Fi and the Mac), Appearance (brightness, dark mode, home screen Faces or Watch, and the look: Classic or UI v2), Sound & voice (volume, boost, chime, voice), Battery and Device.
* **Battery:** The charge, voltage, where charging stops, USB power, the charge current and the charger chip's status.
* **Haptics:** A small motor inside gives iOS-style taps: a click as you press, soft detents as a slider moves, a buzz when something fails. Set Strength and Click volume, try every pattern in the Library, and make your own. Wiring and parts: [HAPTIC.md](docs/HAPTIC.md).

## Talking to the puck

The puck runs on Mac + Anthropic (Claude through your Mac) or on OpenAI (GPT): one switch in Settings, Voice, that powers every feature. You can talk to it from any screen.

* **Live with OpenAI:** A press starts a call. It listens the whole time, so there's nothing to send, and you can talk over it. Your words appear in a bubble as they arrive. Tap the stop button when you're done: the puck sends what you said, lets the answer finish, then hangs up. If it heard you but caught no words, it asks you to say it again. It needs your own OpenAI API key, and OpenAI charges for each minute.

* **Just ask:** Press the top button, or tap the mic on home, and it answers out loud. Press again to send. Talk turn by turn, or press while it talks to cut in.
* **Learns as you use it:** Tell it once and it remembers.
* **Takes notes:** "Take a note" starts a voice note; ask about your notes any time. See [Notes](#notes).
* **Draws for you:** Ask for a picture and it lands in Messages and Gallery.
* **Writes your emails:** In your style, saved as a draft. Edit it by voice, then send it yourself. The one thing the puck sends by itself is a picture you ask for, to you or to people on your own list.
* **Great with kids:** Playful, patient, and honest that it's an AI.

## Privacy and security

* **Your voice stays private:** The mics open only when you press the top button or tap the mic. With Mac + Anthropic, speech becomes text on your own Mac (whisper.cpp), and only that text goes to Claude. With OpenAI, live sound goes from the puck to OpenAI for as long as the call lasts.
* **Voice notes:** The recording is turned into text on your Mac, and only that text goes to Anthropic (Claude) to write the title, summary and to-dos, whichever provider you picked. If you ask about a note in chat while OpenAI is on, that note's text goes to OpenAI.
* **What the model sees:** Your notes, mail, calendar and camera clips are kept on your Mac. What a question needs from them goes to the provider you chose, Anthropic or OpenAI. So do pictures from a camera clip, to say what happened, after your Mac's own face check. OpenAI gets pictures only if you allow it.
* **Talks to your Mac:** The puck talks to your Mac over home Wi-Fi, with signed requests. During an OpenAI call it also talks to OpenAI directly.
* **With your Mac off (optional):** With OpenAI on, the puck can read your Fastmail mail and calendar itself, save drafts and email a drawing. You make two sign-ins just for it (`tools/puffs_fastmail.py setup`). Its own software never deletes mail and only sends drawings, to you or people on your list, ten a day. **Those sign-ins are kept in the puck's memory without encryption,** so if it's lost or stolen, remove both at Fastmail.
* **Locked down on the Mac:** The bridge and the voices run in a macOS sandbox, limited to one folder. Sign-ins live in the macOS Keychain. Every Python package is pinned and hash-checked.
* **Nothing secret in the repo:** Wi-Fi details and keys live in files git ignores, and a secret scan runs before every push.

## Automated unit tests

* **A gate before every flash:** `tools/preflash.sh` runs the host tests and the Mac bridge's tests. Any failure stops the flash.
* **Every bug gets a test:** Each fixed bug gets a regression test so it stays fixed.
* **On a real puck:** On-device tests press, swipe and talk like a person would, plus a chaos monkey that hunts for what breaks.
* **With no cable:** A light screen test runs over Wi-Fi: it opens and scrolls each screen, including the camera player, and reports how smooth each one is. It never taps, plays a sound, speaks or clears an alert, and a touch stops it.
* More: [tests/README.md](tests/README.md).

## The Mac app

<p align="center"><img src="docs/guide-images/readme-mac.jpg" width="760" alt="The menu bar app, next to the puck"></p>

* **The menu bar app:** A dot that tells you how it's doing: green when it's answering, orange while it starts, red if it's stuck, grey when you stopped it. Start, Stop and Restart in one click. More: [mac/README.md](mac/README.md).
* **Anthropic or OpenAI, one tap:** Pick what the puck runs on, and turn cameras and away access on or off. Pause cameras for an hour without a restart.
* **The Mac bridge:** Speech to text with whisper.cpp, answers from Claude, voices made on your Mac, plus mail, calendar, Sonos and cameras when you ask. With OpenAI on, it sets up each live call and answers GPT's lookups; your API key stays on the Mac. More: [companion/README.md](companion/README.md).
* **Away from home:** Reach your Mac from your phone's hotspot, with signed, sealed requests. Off until you set it up: [AWAY.md](docs/AWAY.md).
* **A monthly budget:** Anthropic and OpenAI each have their own estimated limit, $15 a month each unless you change it, and the puck stops using one when it reaches its limit.

## Syncing and flashing: Wi-Fi or USB

| | Over Wi-Fi | Over USB |
|---|---|---|
| Everyday sync (answers, notifications, notes) | Yes, the normal way | No |
| Flashing new firmware | Yes, with automatic rollback | Yes: the first time, and as a backup |
| Battery log | Yes, into `~/Documents/Puffs/Logs` | Yes |
| Event log and screen captures, for debugging | Yes | Yes |

* **Everyday sync:** The puck checks in with your Mac over home Wi-Fi. At home the Mac holds each check open until something changes, so news arrives at once. On battery, Wi-Fi stays on lightly by day while it rests, so a camera alert arrives in seconds; away from your Mac it checks in every 5 minutes, and overnight once an hour.
* **Voice notes:** Recorded on the puck and kept on its card until your Mac has them. When your Mac is asleep, the puck hands them over as soon as it answers again. They're transcribed and written up there, as Markdown in `~/Documents/Puffs/Notes`.
* **Flashing over USB:** The first flash, and the backup: [FLASHING.md](docs/FLASHING.md).
* **Flashing over Wi-Fi:** No cable. The new build goes into a second slot, and if it doesn't start cleanly the puck goes back to the one before: [OTA.md](docs/OTA.md).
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
python3 tools/set_sync_token.py                 # makes the key the puck and the Mac share
```

* Your Mac's address looks like `http://your-mac.local:8765`. The name is in System Settings, General, Sharing, Local hostname.
* Git ignores this file, so your Wi-Fi password and keys never reach GitHub.

### 3. Flash the puck over USB

Plug the puck into your Mac with the data cable, with the microSD card in.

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
* The first time, macOS asks whether Puffs can use your local network and your Documents folder. Allow both, or the puck can't reach it.

### 6. Add the faces

* Make face files with `tools/sprites_to_sd.py` and copy them onto the microSD card, or send them over Wi-Fi with `tools/puffs_upload_pals.py`. The steps are in [the manual](docs/GUIDE.md#making-your-own-pals).

### 7. Say hi

* Press the top button and ask.

### Updating later

* **The puck, over Wi-Fi:** `tools/preflash.sh` (the tests), then `python3 tools/puffs_ota.py`. No cable needed. See [OTA.md](docs/OTA.md).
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

Everything above is the puck as shipped (`firmware/config/shipped.cfg`). These are off, or live on their own branch, and may change or go away:

* **Wake word ("Hey Muse", or our own "Hey Puffs"):** Off. It needs internal memory that now goes to smoother drawing. `./flash.sh 6` builds it in: [BUILDING.md](docs/BUILDING.md#hey-muse-milestone-6-experimental).
* **Bluetooth LE nudges from the Mac:** Parked on its own branch. Light Wi-Fi while resting made it unneeded for now: [BLE.md](docs/BLE.md).
* **Away from home:** Built in, but off until you set it up: [AWAY.md](docs/AWAY.md).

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

* **Inter** (titles, labels, buttons and speech bubbles on the puck):
  Inter v4.1 by Rasmus Andersson ([rsms/inter](https://github.com/rsms/inter),
  official release), under the SIL Open Font License 1.1. Converted to LVGL
  fonts with lv_font_conv 1.5.3 as `firmware/main/inter_*.c`.
* **Montserrat** (icons, a fallback for symbols Inter lacks, LVGL's
  built-in sizes and the guide's pictures): SIL Open Font License 1.1.
* **Icons** (the symbols in Settings and elsewhere, built into LVGL's fonts,
  and the copies in `tools/guide-assets/`): Font Awesome Free by Fonticons,
  icons under CC BY 4.0.
* **Board support:** pin map and board package from Waveshare (Apache-2.0);
  XPowersLib by Lewis He (MIT).
* **Cover art in the Sonos pictures:** public-domain paintings from The Metropolitan Museum of Art's Open Access collection (CC0): Hokusai, Van Gogh and Monet.
* **Product photos:** the board photos are Waveshare's and the battery photo is from its Amazon listing; they'll be taken down on request.

The puck itself is MIT licensed (see [LICENSE](LICENSE)). The characters are not: see [ART-LICENSE.md](ART-LICENSE.md). The fonts keep their
own licence.

The puck is a personal project, not a product, and isn't affiliated with or endorsed by Sonos, Apple, Spotify or Google. Google, Nest and Google Home are trademarks of Google LLC. Claude is made by Anthropic. GPT is made by OpenAI. The ESP32-S3 board is made by Waveshare.
