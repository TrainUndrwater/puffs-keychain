<p align="center"><img src="docs/guide-images/readme-hero.png" width="320" alt="The Puffs Keychain: a round screen with a pal waving and the purple listening arc"></p>

<h1 align="center">Puffs Keychain</h1>
<p align="center"><b>A little AI pal on your keys.</b><br>
Press once and ask for anything. Build it yourself from three parts, and it runs through your own Mac.</p>

<p align="center"><a href="https://trainundrwater.github.io/puffs-keychain/guide.html"><b>See the showcase page ›</b></a> &nbsp;·&nbsp; <a href="docs/GUIDE.md">Full manual</a> &nbsp;·&nbsp; <a href="docs/BUILDING.md">Building it</a></p>

<p align="center"><img src="docs/guide-images/readme-screens.png" width="760" alt="Five keychain screens: listening, a chat that saves to memory, the Alerts list, an email draft, and the weather card"></p>

## Puffs for Mac: the brains live on your Mac

A small menu bar app runs the Mac bridge. One look tells you Puffs is answering. One click restarts it.

<p align="center"><img src="docs/guide-images/readme-mac.jpg" width="760" alt="The Puffs menu bar app open on a Mac desktop, next to the keychain"></p>

* **A dot that tells you:** Green when it's answering, orange while it starts, red if it's stuck, grey when you stopped it.
* **Every feature, one switch:** Cameras, mail watching, Sonos, Mac jobs and away access. Pause cameras for an hour without a restart.
* **Starts with your Mac:** It runs the bridge at login and keeps it running. Stop means stopped until you press Start.

## Software: your AI pal, more personal and more helpful

Puffs runs on Claude through your Mac. It helps you get things done, remembers what matters to you, and hands off bigger stuff to your Mac.

* **Just ask:** Press the side button or say "Hey Puff", and it answers out loud.
* **Learns as you use it:** Tell it once and it remembers.
* **Tells you what needs your attention:** Important emails, invites & to-dos wait behind a small orange badge. Accept or decline an invite with a tap.
* **Writes your emails:** In your style, saved as a draft. Edit it by voice right on the keychain, then send it yourself. Puffs never sends anything.
* **Sends big jobs to your Mac:** Research and plans run in the background.
* **The forecast, at a glance:** Hourly & five-day preview.
* **Silent:** One tap turns off chimes & spoken replies.
* **Naps, but still listens:** It dozes when you put it down and wakes when you need it.
* **Great with kids:** Playful, patient, and honest that it's an AI.

## Music: control your music, on every Sonos speaker

Puffs finds the Sonos speakers on your home Wi-Fi and controls them directly. No Sonos account, no sign-in, no cloud.

<p align="center"><img src="docs/guide-images/readme-music.png" width="760" alt="Four Music screens: Now playing, the Speakers list, Recently played, and Controls"></p>

* **Now playing:** When music is on, raise the keychain to see the song and its cover.
* **Every room, any group:** Play in one room or group several, each with its own volume.
* **Recently played:** Tap to start it again on the same speakers. Apple Music & Spotify, side by side.
* **Controls:** Play, skip, shuffle, repeat, and volume. Or just ask: "Hey Puff, play Debussy in the kitchen."

## Cameras: your Nest cameras, right on your keys

Puffs works with Google Nest cameras through Google Home. When one spots a person or a car, the keychain wakes and plays a short clip with one line on what happened. Faces are checked on your Mac and never leave it.

<p align="center"><img src="docs/guide-images/readme-cameras.jpg" width="760" alt="Four camera screens: a Nest alert full screen, the Alerts list, a camera card in Messages, and telling Puffs that was you"></p>

* **Wakes up and shows you:** A short clip from your Nest camera plays full screen, with one line on what happened.
* **Waits with your alerts:** Newest on top, and the thumbnail plays the clip. Tap it to see more.
* **Says what happened:** Claude looks at the clip: a car pulling in, a UPS driver at the door. It never guesses who a person is.
* **Just tell it:** Say "that's us" and it learns, so it won't alert you next time. No wake-ups at night.
* **Setup:** Google's Device Access for your Nest account, a one-time $5 fee paid to Google. Pictures come straight from the camera to your Mac.

## Device: small, round, full of life

Build your AI assistant with off-the-shelf parts from Amazon.

<p><img src="docs/guide-images/device-angle.webp" width="300" alt="The Waveshare round AMOLED board in its case"> <img src="docs/guide-images/battery.webp" width="260" alt="The EEMB 320 mAh battery"></p>

* **$85, three parts:** You're the key. No custom boards. No 3D printer.
* **1.75″ round AMOLED:** Bright round touchscreen, 466 × 466.
* **ESP32-S3:** Two 240 MHz cores, Wi-Fi & 8 MB of memory.
* **320 mAh battery:** About 4 hours (estimated, not yet measured). Intelligent charging over USB-C.
* **2 mics & a speaker:** Two mics to hear you clearly, and a speaker to answer.
* **Motion sensor:** Raise it and the pal wakes with a wave.

## How it works: private, built by you, tested hard

* **Your voice stays private:** The wake word is heard on the keychain itself. Speech becomes text on your own Mac (whisper.cpp), and only that text goes to Claude. No recordings leave your house, and nothing goes to Meta.
  * The Puffs Keychain talks only to your Mac, over your home Wi-Fi.
  * Wi-Fi details and keys live in files git ignores.
* **Tested hard:** 21 automated regression tests run on a real Puffs Keychain over USB, pressing, swiping and talking like a person would. Plus a 365-step chaos monkey that hunts for what breaks. Zero crashes.
  * The tests live in [tests/device](tests/device) (see [tests/README.md](tests/README.md)).
* **Open source:** MIT licensed. Every line is in the repo.

## Getting started: up and running in four steps

**What to buy** (about $85 in all):

| Part | Price | Link |
|---|---|---|
| Waveshare ESP32-S3 1.75″ round AMOLED, with case | ($53) | [Amazon](https://www.amazon.com/dp/B0F7XTJ7JW) |
| EEMB 320 mAh LiPo battery (LP402535, MX1.25 plug); check the plug's polarity first | ($10) | [Amazon](https://www.amazon.com/dp/B08215N9R8) |
| SanDisk 32 GB microSD card | ($22) | [Amazon](https://www.amazon.com/dp/B00M55C0NS) |

1. **Flash the keychain:** Plug it into your Mac over USB-C and flash the firmware ([FLASHING.md](docs/FLASHING.md)).
2. **Copy the pals:** Put the pal files on the microSD card and slide it in.
3. **Start the Mac bridge:** Install it, add your Claude key, and the Puffs menu bar app starts it with your Mac.
4. **Join Wi-Fi and say hi:** Pick your network on the keychain, press the side button and ask.

The [full manual](docs/GUIDE.md) walks through each step, every screen, setting and gesture, and fixes for the usual snags.

## Tech specs

| | |
|---|---|
| Display | 1.75-inch round AMOLED touchscreen, 466 × 466 |
| Chip | ESP32-S3: two 240 MHz cores, Wi-Fi, 8 MB PSRAM |
| Listening | Two microphones; the wake word is heard on the keychain itself |
| Sound | Built-in speaker; voices are made on your Mac |
| Music | Sonos speakers, over your home Wi-Fi. No Sonos account |
| Cameras | Google Nest cameras through Google Home (Device Access, $5 once). Faces checked on your Mac |
| Sensors | Motion sensor: raise to wake |
| Storage | microSD (32 GB, FAT32) for pals and chat history |
| Battery | 320 mAh LiPo, USB-C charging, stops at 4.1 V; about 4 hours (estimated) |
| AI | Claude, through the Mac bridge on your Mac |
| Speech to text | whisper.cpp, on your Mac |
| License | MIT |

## Go deeper

* **[The full manual](docs/GUIDE.md):** Every screen, setting and gesture, plus flashing, the Mac bridge and troubleshooting.
* **[Building it](docs/BUILDING.md):** The firmware, the wake word and making your own pals.
* **[Away from home](docs/AWAY.md):** Reaching your Mac from your phone's hotspot.

## Credits and licences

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
* **Cover art in the Music pictures:** public-domain paintings from The Metropolitan Museum of Art's Open Access collection (CC0): Hokusai, Van Gogh and Monet.
* **Product photos:** the board photos are Waveshare's and the battery photo is from its Amazon listing; they'll be taken down on request.

Puffs itself is MIT licensed (see [LICENSE](LICENSE)). The fonts keep their
own licence.

Puffs Keychain is a personal project, not a product, and isn't affiliated with or endorsed by Sonos, Apple, Spotify or Google. Google, Nest and Google Home are trademarks of Google LLC. Claude is made by Anthropic. The ESP32-S3 board is made by Waveshare.
