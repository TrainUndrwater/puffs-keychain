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

**Frame count.** Each animation is a 2.6 second loop. The sheets in
`avatar/sheets/` have 12 frames per loop, which plays at under 5 fps and looks
choppy. For smooth motion, render the sheet again from `avatar/characters.html`
with 48 frames (the default there now), 320 px, then convert it as above
(about 115 MB per character). The card's single data line delivers about
3.4 MB/s, which is around 16 frames a second at 320 px, so a 48-frame loop
plays in about 2.9 seconds instead of 2.6. Choose the character with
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
