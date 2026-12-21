# Building Puffs

Notes for building and maintaining it yourself. Setup and flashing are in
[FLASHING.md](FLASHING.md), and what each build milestone does is in
[MILESTONES.md](MILESTONES.md).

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

The keychain streams them from the card (milestone 1 and up) and falls back
to the simple drawn critter if they are missing.

**Over Wi-Fi instead (milestone 4 and up).** With the keychain on Wi-Fi, the
card can stay in it:

```bash
python3 tools/puffs_upload_pals.py              # every pal in ~/Puffs/sd-staging-v3
python3 tools/puffs_upload_pals.py tansy        # just one
python3 tools/puffs_upload_pals.py --src <folder holding puffs/sprites/>
```

Each pal's files go to `puffs/sprites/<pal>.new` on the card. When all of
them have arrived, the keychain swaps the folder in and keeps the old set as
`<pal>.old-N`, so nothing is deleted. The tool reads the sync token from
`~/.config/puffs/config.json` and never prints it. Pick the pal on the
keychain afterwards: swipe up, Pals, Choose.

**Finding the keychain.** The Mac tools (`puffs_upload_pals.py`,
`puffs_wifi_test.py`) try `puffs.local` first. If that name doesn't resolve,
they use the address the bridge last saw the keychain at, which
`puffs_bridge.py` writes to `~/.config/puffs/board_ip` each time the keychain
checks in. `--host <address>` overrides both. No address is hardcoded,
because the router can hand out a new one at any time.

**Frame count.** Each animation is a 2.6 second loop. The sheets in
`avatar/sheets/` have 12 frames per loop, which plays at under 5 fps and looks
choppy. For smooth motion, render the sheet again from `avatar/characters.html`
with 48 frames (the default there now), 320 px, then convert it as above
(about 115 MB per character). The card's single data line delivers about
3.4 MB/s, which is around 16 frames a second at 320 px, so a 48-frame loop
plays in about 2.9 seconds instead of 2.6. Choose the character with
`CONFIG_PUFFS_SPRITE_SET` (tansy, flurry or juniper).

## Fonts

Titles, labels, buttons, chat bubbles and timestamps, the status-bar clock
and the Recording word use
Inter v4.1 (the official rsms/inter release), converted to LVGL C fonts with
lv_font_conv 1.5.3. lv_font_conv is installed locally in
`~/Puffs/tools/lv_font_conv` (an npm project, nothing global). To make a
font again, run it on the matching TTF from the Inter release, for example:

```bash
cd ~/Puffs/tools/lv_font_conv
npx lv_font_conv --font Inter-Bold.ttf \
  -r 0x20-0x7E,0xB0,0x2018,0x2019,0x201C,0x201D,0x2026,0x2022 \
  --size 28 --bpp 4 --format lvgl --lv-include lvgl.h --no-compress \
  --lv-fallback lv_font_montserrat_28 -o inter_bold_28.c
```

The exact options for each font are in the comment at the top of its
`firmware/main/inter_*.c` file. `inter_black_24_rec.c` holds only the
letters of "Recording".

## Screen rotation

The keychain is held with the USB plug on the side, the panel's own
direction, so `CONFIG_PUFFS_ROTATION` defaults to 0 and nothing is turned.
Turning the picture cost about half of every frame. An older build folder
keeps its old choice in its `sdkconfig`: move that file aside (or run
`idf.py menuconfig`) to pick up the default.

## Hey Muse (milestone 6, experimental)

Off in the shipped build (`config/shipped.cfg`): the wake word's internal RAM
pays for taller draw strips instead, which made scrolling smoother. To try it,
build `config/m6-wake.cfg` on top of the talk build (or `./flash.sh 6`):

```bash
idf.py -B build/m11 -D SDKCONFIG=build/m11/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/m5-talk.cfg;config/m6-wake.cfg;config/secrets.cfg" build
```

* The word model is set up with its memory in PSRAM (`wake.c` redirects the
  speech library's allocations during setup only). A flag in flash skips the
  wake word for one boot if its setup ever crashed, so it can't crash-loop.
* `main/extram.lf` puts the fixed buffers of the screen, chat, Watching and
  talk code in PSRAM (31 KB of internal RAM back, for every build).
* Measured (9 Dec): internal RAM free 81 KB, lowest 40 KB; listening costs
  7 ms per 32 ms of sound (22% of one core); 46 to 50 FPS.
* It listens while plugged in. Settings, Sound, Wake word taps through
  Hey Puffs, Hey Muse and Off (`POST /api/wake/choice` with 0, 1 or 2 does
  the same over Wi-Fi). Each minute of listening logs its cost.

## Hey Puffs (our own wake word)

A [microWakeWord](https://github.com/OHF-Voice/micro-wake-word) model, run
with `esp-tflite-micro`. `components/microfrontend` is TensorFlow's micro
audio front end, copied unchanged from the `pymicro-features` 2.0.2 source
package (the one microWakeWord trains with), so the keychain's features match
training. The model is not in git: it lives on the card as
`puffs/wake/hey_puffs.tflite`, with `hey_puffs.json` beside it (cutoff and
averaging window). Without it the keychain uses Hey Muse.

Training (on the Mac, about half an hour, no GPU needed): Piper voices say
"hey puffs" 3,000 times plus near misses ("hey pups", "hey buffs", ...) and
random phrases as negatives, mixed with room echoes and noise, following
microWakeWord's training notebook. The training sets have mixed licences, so a
model trained with them is for personal use only. Put a model on the card with:

```bash
python3 tools/puffs_upload_wake.py ~/Puffs/wakeword/out
```

and restart the keychain.

## Status

The firmware builds against ESP-IDF 5.5 and Waveshare's board package
3.0.1 and runs on the board. The milestone 5 talk build with Wi-Fi was
measured at about 90 KB of internal RAM free (lowest about 49 KB) and 35 to
37 frames a second. The companion has automated tests against a fake
device.

## If the card is lost: a fresh card in three steps

Nearly everything on the card is a copy of something the Mac keeps:

| On the card | Where else it lives |
|---|---|
| `puffs/sprites/<pal>/` (pals, video clips) | `~/Puffs/sd-staging-v6-380` (and the older staging folders); made from `avatar/` with `tools/` |
| `puffs/chat.txt` (Messages history) | backed up to `<vault>/Keychain/chat.txt` on each sync |
| `puffs/Conversations/` (talk logs) | the bridge writes each exchange to `<vault>/Conversations/` |
| `puffs/inbox/` (recordings) | collected into the vault by each sync |

Wi-Fi, the token and the settings live in the keychain's own memory, and
the firmware on the chip, so neither needs the card. To set up a new card:

1. Format it FAT32 on the Mac (Disk Utility: MS-DOS (FAT), Master Boot Record).
2. Put it in the keychain and turn it on; it makes its own folders.
3. Run `python3 tools/puffs_restore_card.py --host <keychain IP>`. It sends the
   pals and puts the Messages history back (restart to see it).

Only recordings made since the last sync would be lost.

## Tests in progress (not in the default build)

* **Pal video** (`config/video.cfg`): a pal state plays `<state>.h264` from
  the pal's folder when it's there, streamed from the card a piece at a time
  and decoded with Espressif's `esp_h264` (version 1.5.1, pinned in
  `main/idf_component.yml`), then scaled up to the frame. In the light theme
  it plays `<state>-light.h264` (the pal on white). Make clips with
  `tools/pals_to_h264.py` (ffmpeg with libx264). Build with
  `-D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/m5-talk.cfg;config/video.cfg;config/secrets.cfg"`.
* **RAM tests**, one at a time, each measured (reset reason, internal heap
  minimum, frame rate): `config/ram-wifi-tx8.cfg` (two fewer Wi-Fi transmit
  buffers) and `config/ram-reserve16.cfg` (smaller internal reserve).
* **Gestures:** the character page has four one-shots (nod, shrug, little
  wave, lean in) as rows 13 to 16 of the sheet; `tools/sprites_to_sd.py`
  reads 16-row sheets. While a reply shows, the pal plays the gestures it has
  in turn.

## Credits

Pin map and board support from Waveshare's official repository
(Apache-2.0). `firmware/components/XPowersLib` is Lewis He's MIT-licensed
power-management library, vendored unchanged from Waveshare's examples.
The chat font `firmware/main/puffs_font_bold_22.c` is Montserrat Bold (SIL Open Font
License 1.1), converted with lv_font_conv. The `firmware/main/inter_*.c`
fonts are Inter v4.1 by Rasmus Andersson (https://github.com/rsms/inter),
SIL Open Font License 1.1, converted with lv_font_conv 1.5.3.
The Watch home screen's clock `firmware/main/oswald_110_clock.c` is Oswald (Vernon Adams and
contributors, https://github.com/google/fonts ofl/oswald), SIL Open Font License 1.1: only the
digits and the colon, baked from `firmware/fonts/Oswald-wght.ttf` (licence beside it,
`firmware/fonts/OFL-Oswald.txt`) with lv_font_conv 1.5.3 (options at the top of the file).
`inter_medium_40_date.c` (digits and capitals) and `inter_semibold_27.c` are Inter, as above.
