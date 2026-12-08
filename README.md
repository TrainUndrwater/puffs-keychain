# Puffs: a privacy-first pocket pal

A DIY take on an always-listening AI keychain, like Meta's Muse, where
**everything stays yours**. The keychain records to its own microSD card.
Your Mac collects the audio over your home Wi-Fi, transcribes it locally
with whisper.cpp, and writes Markdown (straight into Obsidian if you like).
No cloud for your audio. Only text goes to Claude: the questions you ask,
and your meeting notes so Claude can summarize them.

Hold the button to talk to Claude. Your Mac turns your voice into text,
asks Claude, and the answer plays from the keychain's own speaker.

A small fuzzy critter lives on the round screen and shows what's
happening: listening, thinking, taking notes, working on your Mac, or
dozing off. Pick one of three:

| Tansy the fox | Flurry the snowman | Juniper the reindeer |
|:---:|:---:|:---:|
| ![Tansy](docs/guide-images/tansy-idle.webp) | ![Flurry](docs/guide-images/flurry-idle.webp) | ![Juniper](docs/guide-images/juniper-idle.webp) |

## How it works

| Walkie-talkie | Note-taking | Always-on |
|:---:|:---:|:---:|
| ![Hold BOOT and talk](docs/guide-images/live.jpg) | ![Notetaker](docs/guide-images/notes-rec.jpg) | ![Always-on recording](docs/guide-images/always-on.jpg) |
| Hold BOOT, ask, let go. Claude answers out loud while the reply types itself out. | Swipe up, tap Notetaker, press Start. Claude adds a summary and action items. | Press PWR. It keeps only the stretches where people talk, with a green ring while it's on. |

Plugged in, you can also just say **"Hey Muse"** and ask.

**[Read the full guide](docs/GUIDE.md)** for every gesture, pose and
setting, and for what lands in your vault.

## Hardware

* Waveshare ESP32-S3-Touch-AMOLED-1.75-B: a 1.75" round 466x466 AMOLED,
  two mics, a speaker, microSD and a case.
* A 3.7 V 320 mAh LiPo with an MX1.25 plug.
* A microSD card of 32 GB or less.

## What's in the repo

| Folder | What's in it |
|---|---|
| `firmware/` | ESP-IDF firmware for the board, built in milestones 0 to 6 |
| `companion/` | Mac scripts: collect and transcribe recordings, and the talk-to-Claude bridge |
| `avatar/` | The critters' sprite sheets and the page that renders them |
| `docs/FLASHING.md` | **Start here:** Mac setup, flashing, day-one hardware test |
| `docs/GUIDE.md` | Everything it does, with pictures |
| `docs/MILESTONES.md` | What each milestone does, controls, design notes |

## Quick start

```bash
. ~/esp/esp-idf/export.sh     # after the one-time setup in docs/FLASHING.md
cd firmware
./flash.sh 0                  # day-one self-test
```
