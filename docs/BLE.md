# Bluetooth LE nudges

Owner, 19 Dec 11:30 AM: "cut a new branch for option Bluetooth low energy ... battery savings,
especially on battery, would be huge." Branch `feature/ble-nudges` (off dev fe93410).

## What changes

- On battery, while the screen rests (the Z's and the green dot), Wi-Fi stays off as long as the
  Mac is linked over Bluetooth.
  - When the Mac has something (a camera event, a new alert, a build to flash, a finished job), it
    nudges the keychain over Bluetooth; Wi-Fi comes up, fetches it the usual way, and goes off again.
  - A safety check over Wi-Fi still runs every 30 minutes, in case a nudge was missed.
- No link (the Mac out of range, PuffsBar or the bridge not running, Bluetooth off): exactly the old
  rules. The Z's keep Wi-Fi on; the dot checks every 5 minutes. Losing the link checks at once.
- Unchanged: awake (Wi-Fi on), on the charger (Bluetooth off, Wi-Fi on), quiet hours 9:30 PM to
  7 AM (Wi-Fi off but for an hourly check for the log and a waiting build; nudges are ignored while resting).

## Keychain (firmware/main/ble.c, rules in ble_logic.c)

- NimBLE peripheral, one connection, no pairing or bonds. Bluetooth runs only on battery while the
  screen rests (owner, 19 Dec 12:05 PM): nobody is using it then, so the controller's buffers never
  meet Music, an ask or a camera clip. Awake or on the charger, Wi-Fi is on anyway; Bluetooth stops
  (its memory freed) after 10 s, so a quick glance doesn't drop the link.
- Logging: every start, stop, connect and drop writes `bluetooth <what> <code> iram <free> low
  <lowest> blk <largest> psram <free>` (KB) to battery.log (start/stop also to events.log). With the
  boot's reset reason and core dump summary, a crash shows where memory stood just before.
- Service `A4FC14B0-E5C5-4D37-8030-EC4826FD6A6B`, one characteristic `913802D7-C8A7-4043-86CF-A67AA8028F54`
  (write, write without response). Advertises the service and the name "Puffs", every 1 s for
  2 minutes after a start or a drop, then every 2 s.
- After connecting it asks for a 480-500 ms interval, 2 skipped events, 6 s timeout (inside Apple's
  accessory rules). A nudge waits at most about 1.5 s.
- Nudge, 20 bytes: version 1, kind, seq (the Mac's clock in 1/10 s, little-endian), 6 zero bytes,
  then the first 8 bytes of HMAC-SHA-256(k_ble, the first 12). k_ble = HMAC-SHA-256(home key hex,
  "puffs-ble-v1"); the home key is made from the sync token, so nothing new to configure.
- Refused: a bad signature, an older seq, and (with the clock set) a seq more than 10 minutes off.
  Nudges within 5 s share one Wi-Fi window.
- The link counts as the Mac only while signed hellos arrive (on connect, then every 5 minutes; stale
  after 15). A connection that sends nothing signed in 10 s is dropped, so a phone can't take the slot.
- battery.log: `ble off|advertising|connected|linked` on every tick, `bluetooth: Mac linked`,
  `bluetooth nudge: camera`, and `ble 0|1` in the boot settings line. `tools/battery_report.py`
  reports "(Mac linked)" stages on their own rows.

## Mac

- `companion/puffs_ble.py`: the bridge signs nudges. Sources: camera pokes, new alerts (watch hits
  and picked mail/to-dos), a staged Wi-Fi build, a finished Mac job. `GET /ble/next?wait=25&hello=1`,
  127.0.0.1 only, long poll.
- PuffsBar (`KeychainLink.swift`, CoreBluetooth) is the central. It finds the keychain by its
  service, remembers it, keeps a pending connection (macOS reconnects whenever it is in range), and
  carries frames from `/ble/next`. It never holds the token. No new Python packages, and the bridge
  sandbox is unchanged.
- Off in PuffsBar unless switched on, because the shipped build has no Bluetooth (it scanned all day for nothing,
  26 Dec). For a Bluetooth test build: `defaults write is.puffs.bar bluetoothNudges -bool true`, then open the app again.
- Permission: macOS asks once to allow Bluetooth for PuffsBar (`NSBluetoothAlwaysUsageDescription`).
  An ad hoc rebuild may ask again (a guess, like Local Network).
- The panel shows "Bluetooth: linked · N nudges sent", or why not.

## Memory (the open question)

Internal RAM is the tight one (Music has run down to 16 KB free with a 15 KB floor). The test build
puts the NimBLE host in PSRAM and the controller's code in flash (`BT_CTRL_RUN_IN_FLASH_ONLY`,
Espressif: "saving over 20K bytes"). The controller's buffers come from the heap only while Bluetooth
runs. Measured at build time (19 Dec, Mac compile check): static internal RAM +13.4 KB (IRAM code +8.6,
.data +3.7, .bss +1.0); app +299 KB (2.61 -> 2.91 MB, fine in 5 MB slots). RUN_IN_FLASH_ONLY took
(libbtdm_app_flash). Most of it is the shared radio code the S3 keeps in IRAM once Bluetooth is
compiled in: libphy +7.4 KB, hw support/timer/coex/esp_phy ~1.9 KB; controller + host only ~3.3 KB.
No Bluetooth option removes that; Wi-Fi's IRAM options are already off in sdkconfig.defaults.
`config/ble.cfg` stays a test build, and shipped.cfg is unchanged until the keychain's real lows say
it fits: battery.log's tick line now carries `iram <free> low <lowest since boot> blk <largest>` (KB),
so a day on dev gives the baseline and a day on the Bluetooth build the comparison.
Code in flash can miss link events while flash is written (NVS, Wi-Fi flashing); if the link drops,
the old Wi-Fi rules take over until it comes back.

Build: `SDKCONFIG_DEFAULTS="sdkconfig.defaults;config/shipped.cfg;config/ble.cfg;config/secrets.cfg"`,
in a fresh build folder.

## Power (guesses until battery.log says otherwise)

- Measured: resting on battery ~13 %/h (~105-115 mA on 800 mAh), with the processor never sleeping.
- Guess: Wi-Fi idling connected costs ~15-30 mA of that, so the Z's could save roughly 15-25 %.
  The dot already has Wi-Fi off most of the time; it saves only the 5-minute windows (a few mA).
- Guess: an idle Bluetooth link at ~1.5 s costs well under 1 mA in radio time.
- The big win comes with the processor sleeping between events (light sleep, option 1): then Wi-Fi
  idling would be most of what's left, and Bluetooth replaces it.
- How to know: two battery rounds, a day each, same rest settings, Bluetooth on and off, then
  `tools/battery_report.py`.

## Range

Bluetooth LE from a small chip antenna: guess 10-30 m indoors, less through walls. Out of range,
away from home, or the Mac asleep with Bluetooth off: the old Wi-Fi rules, so nothing is missed.

## Tests

`tests/host/test_ble.py` (rules, frames from the bridge through the firmware's parser, UUIDs match
PuffsBar, presence) and `companion/tests/test_ble.py` (signing, long poll, hello timing, wiring).
