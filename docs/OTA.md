# Flashing over Wi-Fi

Since 19 Dec the keychain can take a new build over Wi-Fi, with no USB cable.

## One time, over USB

- The flash chip is split into two app slots (`firmware/partitions.csv`): the build runs from one, and the next one is written to the other.
  - Settings (nvs) stay where they were, so they survive the switch.
- The bootloader gets rollback (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`).
- Both arrive with one normal USB flash (`./flash.sh 5`). After that, USB still works as a backup.

## Every flash after that

```
tools/preflash.sh                 # the same gate as before a USB flash
python3 tools/puffs_ota.py        # sends firmware/build/mem/puffs.bin
python3 tools/puffs_ota.py --status
```

- The Mac signs the request with the home key, like every other `/api` call. The build's size and sha256 ride in the signed query.
  - The keychain hashes what arrives and throws it away if it doesn't match, so a build swapped on the Wi-Fi is never started.
  - It also refuses anything that isn't a valid Puffs image.
- On battery alone it refuses below 30 %.
- The keychain saves battery.log, closes a note that's recording, and restarts into the new build. It's a software restart, so there's no chime or buzz.
- A new build starts as "checking". After 60 s up with Wi-Fi it's marked good.
  - If it restarts before that, for any reason, the bootloader goes back to the build before it.
  - battery.log gets a line either way (`ota: ...`).
- While a new build is still being checked, another Wi-Fi flash is refused for that minute.
- The tool waits until the new build is up and marked good, and prints how long it all took.

## Needs

- The keychain on Wi-Fi. Resting on battery Wi-Fi is off between checks: every 5 minutes on the green dot, once an hour in quiet hours (9:30 PM to 7 AM). Wake it or plug it in to go at once. An offer lasts 15 minutes, so for an hourly check it has to be renewed.
- Don't flash while someone is using it: it restarts, as with USB.
