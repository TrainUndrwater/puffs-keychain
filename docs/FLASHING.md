# Flashing the Puffs keychain from a Mac

For the **Waveshare ESP32-S3-Touch-AMOLED-1.75-B** (the "with case"
version). Plan on about 45 minutes the first time, most of it waiting for
installs. After that, flashing a new milestone takes about one minute.

## What you need

* The board, and a **USB-C data cable**. Some cables only charge; if the
  Mac never sees the board, try another cable first.
* A **microSD card, 32 GB or smaller**, formatted FAT32. Larger cards
  come as exFAT, which this firmware can't read. *(You haven't bought one
  yet; the day-one test will just show microSD as failed until you do.)*
* The battery is optional for flashing. Read the warning below before
  you plug it in.

### Battery and speaker warning

The board has **two small 2-pin MX1.25 sockets**: one for the battery and
one for the little speaker that came in the box. They look alike. Check
the labels printed next to each socket on the board.

Before plugging in the EEMB battery, check that its **red wire lines up
with the `+` mark** on the battery socket. Small LiPo connectors are not
standardised, and a reversed battery can destroy the charger chip.
If the polarity is reversed, don't force it. Swapping the two pins in
the plug with a pin or needle is a common fix.

## Step 1: Look before you flash (2 minutes)

The board ships with Waveshare's demo firmware. Plug it in with USB-C,
before installing anything.

* The screen should light up with a loading screen, then a launcher.
* Swipe and tap around: touch should respond.

If the screen stays black, try another cable and USB port, then press
PWR once. If it's still black, it may be a dead unit, so start a return
now while you set up the rest.

## Step 2: Install the tools (one time, ~30 minutes)

We use **ESP-IDF**, Espressif's official toolchain. Waveshare's board
support, audio drivers and examples for this board are written for it,
and it gives us the low-level audio control a recorder needs. (Arduino
would also work for simple sketches, but Waveshare's mic + echo-reference
setup and display driver are maintained for ESP-IDF.)

Open **Terminal** and run these one at a time.

1. Apple's command-line tools (skip if already installed):
   ```bash
   xcode-select --install
   ```
2. Homebrew packages. If you don't have Homebrew, install it from
   https://brew.sh first.
   ```bash
   brew install cmake ninja dfu-util python3
   ```
3. ESP-IDF v5.5.5 (the release Waveshare tests against):
   ```bash
   mkdir -p ~/esp && cd ~/esp
   git clone -b v5.5.5 --recursive https://github.com/espressif/esp-idf.git
   cd ~/esp/esp-idf
   ./install.sh esp32s3
   ```
4. Make a shortcut so every new Terminal window can turn ESP-IDF on:
   ```bash
   echo "alias get_idf='. \$HOME/esp/esp-idf/export.sh'" >> ~/.zshrc
   source ~/.zshrc
   ```
   From now on, type `get_idf` in any new Terminal window before
   building.

**Drivers:** none needed. This board uses the ESP32-S3's built-in USB,
which macOS supports out of the box. It appears as
`/dev/cu.usbmodem…`.

## Step 3: Get the code

Copy the `puffs-keychain` folder to your Mac (or `git clone` it once it
is on GitHub), then:

```bash
cd ~/puffs-keychain/firmware
chmod +x flash.sh
```

## Step 4: Day-one hardware test (milestone 0)

Plug in the board and run:

```bash
get_idf
./flash.sh 0
```

The first build downloads Waveshare's board package and LVGL and
compiles everything, which takes about 5 minutes. Later builds take
seconds.

When it finishes, the screen shows **"Puffs self-test"** with a
checklist, and the Terminal shows the same results. Then:

| Row | What to do | Passes when |
|---|---|---|
| Screen | Look at it. The 4 dots should be red, green, blue and white. | Automatically |
| Touch | Tap the screen | Tap seen |
| Mic 1, Mic 2 | Talk or clap near the board | Each level bar jumps above -38 dB |
| microSD | Insert a FAT32 card **before** flashing | Write + read 1 MB works |
| BOOT button | Press it (you'll hear a beep if the speaker is plugged in) | Press seen |
| PWR button | Short tap only (holding it powers the board off) | Press seen |
| Battery/charger | Nothing | The charger chip answers |
| Onboard chips | Nothing | All 7 chips answer on the I2C bus |

**All 9 green = a healthy board.** If a row fails, the Terminal says why
(for example `I2C 0x40 (ES7210) did not answer` means a mic chip
problem). Take a photo of the screen and copy the Terminal text. That's
what Waveshare or Amazon will want for a return.

Quit the monitor with **Ctrl+]**.

## Step 5: Later milestones

```bash
./flash.sh 1     # critter on screen; BOOT cycles moods
./flash.sh 2     # BOOT records notes to the card
./flash.sh 3     # always-on voice-activated capture
```

For **milestone 4** (Wi-Fi sync), first put your Wi-Fi details in a
private settings file. Git ignores it, so it never gets committed:

```bash
cp config/secrets.cfg.example config/secrets.cfg
open -e config/secrets.cfg      # fill in Wi-Fi name, password, token
./flash.sh 4
```

Your Wi-Fi must be **2.4 GHz** (most home routers broadcast both). Then
set up the Mac side: see `companion/README.md`.

**Milestone 5** (talk to Claude) also needs your Mac's address in
`config/secrets.cfg` (`CONFIG_PUFFS_BRIDGE_URL`) and `puffs_bridge.py`
running on the Mac (set it up with `.venv/bin/python` and `ant auth login`,
see `companion/README.md`); then `./flash.sh 5`. That's the keychain as
shipped: milestone 5 plus every setting in `config/shipped.cfg`. Answers are
spoken through the speaker (`CONFIG_PUFFS_SPEAKER`, on by default) and shown
in Messages.

**Milestone 6 (experimental, not shipped)** is milestone 5 plus a wake word
for when it sits plugged in on a shelf: `./flash.sh 6`, then say "Hey Muse"
and your question.
The first flash also writes the wake word model, so it takes a bit longer.

To change other settings (critter, screen timeout, voice sensitivity),
add lines to `config/secrets.cfg`. The names are in
`firmware/main/Kconfig.projbuild`. For example:
```
CONFIG_PUFFS_CRITTER_SPROUT=y
CONFIG_PUFFS_SCREEN_TIMEOUT_SEC=30
```

## If something goes wrong

**Board not found / "No board found"**
* Use a different USB-C cable (data, not charge-only) and plug directly
  into the Mac, not a hub.
* Run `ls /dev/cu.*` with the board unplugged, then plugged in. The new
  entry is the board. Pass it explicitly: `./flash.sh 0 /dev/cu.usbmodem1101`.

**"Failed to connect" or "Wrong boot mode" while flashing**
Put the board into download mode by hand:
1. Unplug USB (and the battery, if connected; or hold PWR until it turns off).
2. Hold **BOOT**, plug USB back in, then release BOOT.
3. Run the flash command again. After flashing, unplug and replug to run
   the new firmware.

**Builds fail with a download error** for `components.espressif.com`:
the first build needs internet to fetch the board package. Check your
connection and run it again.

**Back to factory firmware.** Waveshare publishes the original image.
Download `ESP32-S3-Touch-AMOLED-1.75_FactoryOnly_20260824.bin` from the
`firmware/` folder of https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75 and run:
```bash
python -m esptool --chip esp32s3 --port /dev/cu.usbmodem1101 --baud 460800 \
  write_flash 0x0 ESP32-S3-Touch-AMOLED-1.75_FactoryOnly_20260824.bin
```

**Formatting the microSD on a Mac:** Disk Utility, then View, then Show
All Devices. Select the card itself (not the volume under it), click
Erase, and choose Format **MS-DOS (FAT)** and Scheme **Master Boot
Record**. This erases the card.

## Where these facts come from

Pin assignments, chip addresses, the ESP-IDF version, flashing steps and
the factory image are from Waveshare's official repository for this
board, including its schematic-checked `HARDWARE_REFERENCE.md`:
https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75
