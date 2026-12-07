# Puffs: a privacy-first keychain recorder

A DIY take on an always-listening AI keychain, where **everything stays
yours**. The keychain records to its own microSD card. Your Mac collects
the audio over your home Wi-Fi, transcribes it locally with whisper.cpp,
and writes Markdown (straight into Obsidian if you like). No cloud for your
recordings; only questions you choose to ask Claude leave your Mac.

Hold the button to talk to Claude: your Mac turns your voice into text,
asks Claude, and the answer plays from the keychain's speaker.

A small fuzzy critter lives on the round screen and shows what's
happening: idle, listening, recording a note, syncing, saved.

**Hardware:** Waveshare ESP32-S3-Touch-AMOLED-1.75-B (1.75" round 466×466
AMOLED, two mics, microSD, case) + 3.7 V 320 mAh LiPo (MX1.25 plug).

| Folder | What's in it |
|---|---|
| `firmware/` | ESP-IDF firmware for the board, built as milestones 0 to 5 |
| `companion/` | Mac scripts: collect + transcribe recordings, and the talk-to-Claude bridge |
| `docs/FLASHING.md` | **Start here**: Mac setup, flashing, day-one hardware test |
| `docs/MILESTONES.md` | What each milestone does, controls, design notes |

## Quick start

```bash
. ~/esp/esp-idf/export.sh     # after the one-time setup in docs/FLASHING.md
cd firmware
./flash.sh 0                  # day-one self-test
```

## Status

The firmware compiles against ESP-IDF 5.5 and Waveshare's board package
3.0.1, but has **not run on real hardware yet**. Expect some tuning on
day one (mic gain, voice-detector threshold, screen layout on the round
glass). The companion script has an automated test against a fake device.

## Credits

Pin map and board support from Waveshare's official repository
(Apache-2.0). `firmware/components/XPowersLib` is Lewis He's MIT-licensed
power-management library, vendored unchanged from Waveshare's examples.
