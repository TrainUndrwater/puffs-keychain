<p align="center"><img src="docs/guide-images/readme-hero.png" width="320" alt="The Puffs Keychain: a round screen with a pal waving and the purple listening arc"></p>

<h1 align="center">Puffs Keychain</h1>
<p align="center"><b>A little AI pal on your keys.</b><br>
Press once and ask for anything. Build it yourself from three parts, and it runs through your own Mac.</p>

<p align="center"><a href="https://trainundrwater.github.io/puffs-keychain/guide.html"><b>See the showcase page ›</b></a> &nbsp;·&nbsp; <a href="docs/GUIDE.md">Full manual</a> &nbsp;·&nbsp; <a href="docs/BUILDING.md">Building it</a></p>

<p align="center"><img src="docs/guide-images/readme-screens.png" width="760" alt="Five keychain screens: listening, a chat that saves to memory, the notification list, an email draft, and the weather card"></p>

## Contents

1. [What Puffs is](#what-puffs-is)
2. [The Puffs Keychain](#the-puffs-keychain)
   1. [Hardware: parts and assembly](#hardware-parts-and-assembly)
3. [Apps](#apps)
   1. [Messages](#messages)
   2. [Pals](#pals)
   3. [Sonos](#sonos)
   4. [Cameras](#cameras)
   5. [Notifications](#notifications)
   6. [Haptics](#haptics)
   7. [Settings](#settings)
4. [Talking to Puffs](#talking-to-puffs)
5. [Puffs for Mac](#puffs-for-mac)
6. [Syncing and flashing: Wi-Fi or USB](#syncing-and-flashing-wi-fi-or-usb)
7. [Privacy and security](#privacy-and-security)
8. [Automated unit tests](#automated-unit-tests)
9. [Install](#install)
10. [Tech specs](#tech-specs)
11. [All the docs](#all-the-docs)
12. [Release notes, credits and licences](#release-notes-credits-and-licences)

## What Puffs is

Puffs is a round AI pal you carry on your keys. You talk to it, and it answers out loud. It's made of a few pieces that work together:

* **The keychain:** What you hold. A round touchscreen, two mics, a speaker and a buzz motor. It hears its wake word by itself and does everything else through your Mac.
* **The Mac bridge:** Where the brains run. It turns your speech into text, asks Claude, makes the voice, and talks to everything else.
* **Puffs for Mac:** A menu bar app that runs the bridge and turns each feature on or off.
* **Your home:** Claude for answers, your Sonos speakers, your Nest cameras, and your mail, calendar and to-dos.

```
 Puffs Keychain  ──Wi-Fi──>  Mac bridge (in Puffs for Mac)  ──>  Claude
                                         │
                                         ├──>  Sonos speakers (home Wi-Fi)
                                         ├──>  Nest cameras (Google Home)
                                         └──>  Mail, calendar, to-dos
```

## The Puffs Keychain

Build your AI assistant with off-the-shelf parts from Amazon.

<p><img src="docs/guide-images/device-angle.webp" width="300" alt="The Waveshare round AMOLED board in its case"> <img src="docs/guide-images/battery.webp" width="260" alt="The EEMB 320 mAh battery"></p>

* **$85, three parts:** You're the key. No custom boards. No 3D printer. Optional upgrades add touch feedback, clearer sound and a bigger battery (see [Hardware](#hardware-parts-and-assembly) below).
* **Buttons and gestures:** The top button talks and the side button rests. Swipe up for apps, pull down for Messages, and swipe back from the edge on every page.
* **Home:** Your pal, or a Watch-style clock face if you'd rather. A status strip sits at the top of every screen, and the weather card shows hourly and five-day forecasts.
* **Rest and battery:** Put it down and it rests: Z's, then a small green dot that saves battery. On battery the green dot naps between checks with Wi-Fi off; a pick-up, a touch or a button wakes it. Raise it and the pal wakes with a wave. On the charger it never deep sleeps. Settings has a Battery page.

More: [the full manual](docs/GUIDE.md).

### Hardware: parts and assembly

**The base build (about $85):**

| Part | What it does | Price | Buy |
|---|---|---|---|
| Waveshare ESP32-S3 1.75″ round AMOLED, with case (B version) | The whole device: round touchscreen, two mics, speaker, microSD slot, motion sensor, battery charger | $53 | [Amazon](https://www.amazon.com/dp/B0F7XTJ7JW) |
| EEMB 320 mAh LiPo battery (LP402535, MX1.25 plug) | About an hour of heavy use | $10 | [Amazon](https://www.amazon.com/dp/B08215N9R8) |
| SanDisk 32 GB microSD card, formatted FAT32 | Pals, chat history and camera clips | $22 | [Amazon](https://www.amazon.com/dp/B00M55C0NS) |

**Optional upgrades:**

| Part | What it does | Buy |
|---|---|---|
| SparkFun Qwiic Haptic Driver (ROB-17590): a DA7280 driver and an LRA coin motor | iOS-style taps and buzzes | [SparkFun](https://www.sparkfun.com/products/17590) |
| SparkFun Qwiic to breadboard jumper cable (PRT-17912) and a right-angle male header (PRT-00553) | Connects the motor to the keychain's header | [Cable](https://www.sparkfun.com/products/17912), [header](https://www.sparkfun.com/products/553) |
| PUI Audio ASE02008MS-LW100-R speaker (20 × 20 mm, 8 Ω) | Clearer, fuller voice than the stock speaker | [DigiKey](https://www.digikey.com/en/products/result?keywords=ASE02008MS-LW100-R) |
| YTKavq 102535 LiPo, about 800 mAh | Roughly two and a half times the battery; fills the back of the case | [Amazon](https://www.amazon.com/s?k=YTKavq+102535) |

**Putting it together:**

* **Battery:** Check that the red wire lines up with the `+` mark on the board's battery socket before you plug it in. A reversed battery can destroy the charger chip. To swap a reversed plug, lift the plug's latch with a needle and swap the two pins. The YTKavq cell comes with a larger PH2.0 plug, so solder the small MX1.25 plug onto it instead, red to `+`.
* **Speaker:** The PUI speaker has bare leads. Cut the stock speaker's leads and splice the PUI to the same colours, so the polarity is kept.
* **Haptic motor:** Four wires go into the 8-pin header on the back: ground, 3.3 V and two data pins. Never use the right-most pin (5 V). Tape the motor flat against the inside of the case, or you'll barely feel it. Wiring diagram and pin map: [HAPTIC.md](docs/HAPTIC.md).
* **Layout:** The battery covers most of the back, with the speaker beside it and the motor under the cell. Use tape, not hot glue, on the battery.

## Apps

Swipe up on home for the apps.

| App | What it does | Talks to |
|---|---|---|
| [Messages](#messages) | Your chat with your pal | Claude, through your Mac |
| [Pals](#pals) | Pick who lives on your keys | The microSD card |
| [Sonos](#sonos) | Play music on any room or group | Sonos speakers on your Wi-Fi |
| [Cameras](#cameras) | Your Nest cameras and today's events | Google Home, through your Mac |
| [Notifications](#notifications) | What needs you: mail, invites, to-dos, cameras | Your mail, calendar and lists, through your Mac |
| [Haptics](#haptics) | How taps and buzzes feel | The buzz motor |
| [Settings](#settings) | Wi-Fi, sound, battery and the rest | The keychain and your Mac |

### Messages

<p align="center"><img src="docs/guide-images/chat.jpg" width="300" alt="A chat with the pal on the keychain"></p>

* **One place for every conversation:** Newest at the bottom, like iOS Messages. Pull down from home to open it.
* **Everything lands here:** Answers, email drafts, and camera cards that you tap to replay.
* **Silent:** One tap turns off chimes and spoken replies. Answers come as text only.

### Pals

<p align="center"><img src="docs/guide-images/pals.jpg" width="300" alt="The pal picker"></p>

* **Tap to pick:** Each pal idles, listens, talks and naps in its own way.
* **Make your own:** The steps are in [BUILDING.md](docs/BUILDING.md).

### Sonos

Puffs finds the Sonos speakers on your home Wi-Fi and controls them directly. No Sonos account, no sign-in, no cloud.

<p align="center"><img src="docs/guide-images/readme-music.png" width="760" alt="Four Sonos screens: Now playing, the Speakers list, Recently played, and Controls"></p>

* **Now playing:** When music is on, raise the keychain to see the song and its cover.
* **Every room, any group:** Play in one room or group several, each with its own volume.
* **Recently played:** Tap to start it again on the same speakers. Apple Music & Spotify, side by side.
* **Controls:** Play, skip, shuffle, repeat, and volume. Or just ask: "Hey Puff, play Debussy in the kitchen."

### Cameras

Puffs works with Google Nest cameras through Google Home. When one spots a person or a car, the keychain wakes and plays a short clip with one line on what happened. Faces are checked on your Mac and never leave it.

<p align="center"><img src="docs/guide-images/readme-cameras.jpg" width="760" alt="Four camera screens: a Nest notification full screen, the notification list, a camera card in Messages, and telling Puffs that was you"></p>

* **Wakes up and shows you:** A short clip plays full screen, with one line on what happened.
* **Says what happened:** Claude looks at the clip: a car pulling in, a UPS driver at the door. It never guesses who a person is.
* **The Cameras app:** Each camera's last picture, today's events, and pause for an hour.
* **Just tell it:** Say "that's us" and it learns, so it won't bother you next time. Quiet at night.
* **Setup:** Google's Device Access for your Nest account, a one-time $5 fee paid to Google. Details: [CAMERAS.md](docs/CAMERAS.md).

### Notifications

<p align="center"><img src="docs/guide-images/watch-card.jpg" width="300" alt="A notification card on the keychain"></p>

* **What needs your attention:** Important emails, invites, to-dos and camera events wait behind a small orange badge, newest on top. Pull down anywhere on home to open them; the list is ready ahead of time and scrolls smoothly.
* **Act with a tap:** Accept or decline an invite. Open an email draft and change it by voice.
* **What Puffs keeps an eye on:** Ask it to watch for something, and manage those watches here: pause or delete them.

### Haptics

* **Feel the taps:** A small motor inside gives iOS-style taps: a click as you press, soft detents as a slider moves, a buzz when something fails.
* **The Haptics app:** Try every pattern in the Library, set Strength and Click volume, and make your own.
* Wiring and parts: [HAPTIC.md](docs/HAPTIC.md).

### Settings

<p align="center"><img src="docs/guide-images/settings.jpg" width="300" alt="Settings on the keychain"></p>

* **iOS-style:** Wi-Fi, sound and voice, brightness, home style (pal or Watch face), and Silent.
* **Battery:** Charge, how long it lasts, and how it rests.

## Talking to Puffs

Puffs runs on Claude through your Mac. You can talk to it from anywhere on the keychain.

* **Just ask:** Press the top button or say "Hey Puff", and it answers out loud. Talk turn by turn, or talk over it to interrupt.
* **Learns as you use it:** Tell it once and it remembers.
* **Writes your emails:** In your style, saved as a draft. Edit it by voice, then send it yourself. Puffs never sends anything.
* **Sends big jobs to your Mac:** Research and plans run in the background and come back when they're ready.
* **Great with kids:** Playful, patient, and honest that it's an AI.

## Puffs for Mac

<p align="center"><img src="docs/guide-images/readme-mac.jpg" width="760" alt="The Puffs menu bar app open on a Mac desktop, next to the keychain"></p>

* **The menu bar app:** A dot that tells you how it's doing: green when it's answering, orange while it starts, red if it's stuck, grey when you stopped it. Start, Stop and Restart in one click. More: [mac/README.md](mac/README.md).
* **Every feature, one switch:** Cameras, mail watching, Sonos, Mac jobs and away access. Pause cameras for an hour without a restart.
* **The Mac bridge:** Speech to text with whisper.cpp, answers from Claude, voices made on your Mac, plus mail, calendar, Sonos, cameras and Mac jobs. More: [companion/README.md](companion/README.md).
* **Away from home:** Reach your Mac from your phone's hotspot, with signed, sealed requests. Off until you set it up: [AWAY.md](docs/AWAY.md).
* **A monthly budget:** Puffs stays under $5 a month of Claude use and stops at the limit.

## Syncing and flashing: Wi-Fi or USB

| | Over Wi-Fi | Over USB |
|---|---|---|
| Everyday sync (answers, notifications, notes) | Yes, the normal way | No |
| Flashing new firmware | Yes, with automatic rollback | Yes: the first time, and as a backup |
| Battery log | Yes, into `~/Documents/Puffs/Logs` | Yes |
| Other logs and screen captures | No | Yes |

* **Everyday sync:** The keychain checks in with your Mac over home Wi-Fi. At home the Mac holds each check open until something changes, so news arrives at once. On battery, Wi-Fi rests during the green dot and checks in every 5 minutes, and stays off overnight.
* **Notes and recordings:** Voice notes land on your Mac as Markdown in `~/Documents/Puffs`, transcribed there.
* **Flashing over USB:** The first flash, and the backup: [FLASHING.md](docs/FLASHING.md).
* **Flashing over Wi-Fi:** No cable. The new build goes into a second slot, and if it doesn't start cleanly the keychain goes back to the one before: [OTA.md](docs/OTA.md).
* **The microSD card:** Pals, chat history, and camera clips (kept for 48 hours).

## Privacy and security

* **Your voice stays private:** The wake word is heard on the keychain itself. Speech becomes text on your own Mac (whisper.cpp), and only that text goes to Claude. No recordings leave your house.
* **Talks only to your Mac:** The keychain talks to your Mac over home Wi-Fi, with signed requests.
* **Locked down on the Mac:** The bridge and the voices run in a macOS sandbox, limited to one folder. Sign-ins live in the macOS Keychain. Every Python package is pinned and hash-checked.
* **Nothing secret in the repo:** Wi-Fi details and keys live in files git ignores, and a secret scan runs before every push.

## Automated unit tests

* **A gate before every flash:** `tools/preflash.sh` runs the host tests and the Mac bridge's tests. Any failure stops the flash.
* **Every bug gets a test:** Each fixed bug gets a regression test so it stays fixed.
* **On a real keychain:** On-device tests press, swipe and talk like a person would, plus a chaos monkey that hunts for what breaks.
* **With no cable:** A light screen test runs over Wi-Fi: it opens and scrolls each screen, including the camera player, and reports how smooth each one is. It never taps, plays a sound, speaks or clears an alert, and a touch stops it.
* More: [tests/README.md](tests/README.md).

## Install

Plan on about an hour the first time, most of it waiting for downloads. Everything is built from this repo on your Mac: there's no download-and-run installer yet.

**What you need:** A Mac, a USB-C cable that carries data (not a charge-only one), a Claude account, a 2.4 GHz home Wi-Fi network, and the parts listed under [Hardware](#hardware-parts-and-assembly), put together.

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
python3 tools/set_sync_token.py                 # makes the key the keychain and the Mac share
```

* Your Mac's address looks like `http://your-mac.local:8765`. The name is in System Settings, General, Sharing, Local hostname.
* Git ignores this file, so your Wi-Fi password and keys never reach GitHub.

### 3. Flash the keychain over USB

Plug the keychain into your Mac with the data cable, with the microSD card in.

```bash
. ~/esp/esp-idf/export.sh                       # once per Terminal window
cd ~/puffs-keychain/firmware
./flash.sh 0                                    # a hardware self-test: all rows should turn green
./flash.sh 5                                    # the full Puffs firmware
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

### 5. Install Puffs for Mac

```bash
cd ~/puffs-keychain
python3 tools/puffs_install.py                  # installs this version of the bridge
mac/build.sh                                    # builds the menu bar app into ~/Applications and opens it
```

* The app adds itself to your login items and starts the bridge. Look for the Puffs dot in the menu bar: green means it's answering.
* The first time, macOS asks whether Puffs can use your local network and your Documents folder. Allow both, or the keychain can't reach it.

### 6. Add the pals

* Make pal files with `tools/sprites_to_sd.py` and copy them onto the microSD card, or send them over Wi-Fi with `tools/puffs_upload_pals.py`. The steps are in [the manual](docs/GUIDE.md#making-your-own-pals).

### 7. Say hi

* Press the top button, or say "Hey Puff", and ask.

### Updating later

* **The keychain, over Wi-Fi:** `tools/preflash.sh` (the tests), then `python3 tools/puffs_ota.py`. No cable needed. See [OTA.md](docs/OTA.md).
* **The Mac side:** `git pull`, then `python3 tools/puffs_install.py`, then Restart from the Puffs menu. `python3 tools/puffs_install.py rollback` goes back one version.

The [full manual](docs/GUIDE.md) covers every screen, setting and gesture, and fixes for the usual snags.

## Tech specs

| | |
|---|---|
| Display | 1.75-inch round AMOLED touchscreen, 466 × 466 |
| Chip | ESP32-S3: two 240 MHz cores, Wi-Fi, 8 MB PSRAM |
| Listening | Two microphones; the wake word is heard on the keychain itself |
| Sound | Built-in speaker (optional PUI Audio upgrade); voices are made on your Mac |
| Haptics | Optional DA7280 driver and LRA motor (SparkFun Qwiic Haptic Driver) |
| Sonos | Sonos speakers, over your home Wi-Fi. No Sonos account |
| Cameras | Google Nest cameras through Google Home (Device Access, $5 once). Faces checked on your Mac |
| Sensors | Motion sensor: raise to wake |
| Storage | microSD (32 GB, FAT32) for pals, chat history and camera clips |
| Flashing | USB-C, or over Wi-Fi with automatic rollback |
| Battery | 320 mAh LiPo (optional 800 mAh), USB-C charging, stops at 4.1 V |
| AI | Claude, through the Mac bridge on your Mac |
| Speech to text | whisper.cpp, on your Mac |
| License | MIT |

## All the docs

| Doc | What it's for |
|---|---|
| [docs/GUIDE.md](docs/GUIDE.md) | The full manual: every screen, setting and gesture, plus troubleshooting |
| [docs/BUILDING.md](docs/BUILDING.md) | The firmware, the wake word and making your own pals |
| [docs/FLASHING.md](docs/FLASHING.md) | Flashing over USB |
| [docs/OTA.md](docs/OTA.md) | Flashing over Wi-Fi |
| [docs/CAMERAS.md](docs/CAMERAS.md) | Nest cameras: how it works and setup |
| [docs/HAPTIC.md](docs/HAPTIC.md) | The buzz motor: parts and wiring |
| [docs/AWAY.md](docs/AWAY.md) | Reaching your Mac away from home |
| [docs/MAINTENANCE.md](docs/MAINTENANCE.md) | How changes are made and tested |
| [mac/README.md](mac/README.md) | Puffs for Mac, the menu bar app |
| [companion/README.md](companion/README.md) | The Mac bridge |
| [tests/README.md](tests/README.md) | The tests |
| [CHANGELOG.md](CHANGELOG.md) | Release notes |

## Release notes, credits and licences

What changed in each release, in plain words: [CHANGELOG.md](CHANGELOG.md) and the repo's Releases page.

* **Inter** (titles, labels, buttons and speech bubbles on the keychain):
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

Puffs itself is MIT licensed (see [LICENSE](LICENSE)). The fonts keep their
own licence.

Puffs Keychain is a personal project, not a product, and isn't affiliated with or endorsed by Sonos, Apple, Spotify or Google. Google, Nest and Google Home are trademarks of Google LLC. Claude is made by Anthropic. The ESP32-S3 board is made by Waveshare.
