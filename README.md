# Puffs: a privacy-first keychain recorder

**New here? Read [docs/GUIDE.md](docs/GUIDE.md)** (or open `docs/guide.html` in a browser for pictures of every pose): what Puffs does, every gesture, mode and setting, and what lands in your vault.

A DIY take on an always-listening AI keychain, where **everything stays
yours**. The keychain records to its own microSD card. Your Mac collects
the audio over your home Wi-Fi, transcribes it locally with whisper.cpp,
and writes Markdown (straight into Obsidian if you like). No cloud for your
audio; only text goes to Claude: questions you ask, and the transcripts of
notetaker recordings so Claude can summarize them.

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

## Keeping secrets out of git

Your Wi-Fi password, sync token and bridge address live only in
`firmware/config/secrets.cfg`, and your Claude sign-in and token live only in
`~/.config/puffs/config.json`. Git ignores both, along with build output
(which has your Wi-Fi password baked in), `sdkconfig` and recordings.

Turn on the secret scan once per clone. It blocks a commit or push that
contains an API key, a real Wi-Fi password or token, a private key, a
personal email address or a Mac home folder path:

```bash
git config core.hooksPath .githooks
python3 tools/check_secrets.py --all   # scan the whole history
```

The sync token must be 16 or more random characters, and `flash.sh`, the
keychain and the Mac all refuse the example value.

## Hi-fi characters

Ready-made sheets for Tansy, Flurry and Juniper are in `avatar/sheets/`
(re-render them from `avatar/characters.html` if you change the art). Copy
them to the microSD card with:

```bash
pip3 install pillow
for c in tansy flurry juniper; do
  python3 tools/sprites_to_sd.py avatar/sheets/$c.png /Volumes/<your SD card>   # add --rows 8 for 8-row sheets
done
```

The keychain streams them from the card (milestone 2 and up) and falls back
to the simple drawn critter if they are missing. Choose the character with
`CONFIG_PUFFS_SPRITE_SET` (tansy, flurry or juniper).

## Status

The firmware compiles against ESP-IDF 5.5 and Waveshare's board package
3.0.1, but has **not run on real hardware yet**. Expect some tuning on
day one (mic gain, voice-detector threshold, screen layout on the round
glass). The companion script has an automated test against a fake device.

## Credits

Pin map and board support from Waveshare's official repository
(Apache-2.0). `firmware/components/XPowersLib` is Lewis He's MIT-licensed
power-management library, vendored unchanged from Waveshare's examples.
The chat font `firmware/main/puffs_font_bold_22.c` is Montserrat Bold (SIL Open Font
License 1.1), converted with lv_font_conv.
