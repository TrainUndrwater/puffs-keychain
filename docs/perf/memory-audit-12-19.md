# Memory audit, 19 Dec 2026

Asked at 2:36 PM: "Why is my memory too tight all of a sudden? … maybe it's not Bluetooth at all."

This is a read-only analysis. It compares this morning's build (dev 40a012f, 8:04 AM) with today's (5c5891c / c37f60d). Sources:
- the linker map (esp_idf_size)
- the keychain's own battery.log ram lines
- the allocation sites in firmware/main

No code was changed for it.

## Short answer

- **It's not Bluetooth.** CONFIG_BT_ENABLED is not in the shipped build. BLE is only switched on by the optional ble.cfg layer.
- **Internal RAM is better than this morning, not worse.**
  - Static D/IRAM fell from 166,267 B to 152,999 B (−13.3 KB). All of it is libmain, from statics moved to PSRAM.
  - Free internal RAM at rest went from 9–23 KB to 37–45 KB.
- **The tightness is PSRAM, in its biggest free block.** UI v2 keeps about 540 KB for good once it has been switched on, even after going back to Classic. The 464 px camera player takes 841 KB while a clip plays. The Messages camera card keeps a second 242 KB copy of the still.
  - Both "no room" lines today were PSRAM requests: Settings warm wants 424 KB in one block. The earlier OTA "no room for the task" was fixed by the OTA split.

## Internal RAM

### Static, per component

| component | 40a012f (8:04 AM) | today | change |
|---|---|---|---|
| libmain (our code) | 27,827 B | 14,323 B | −13,504 B |
| libspi_flash | 11,262 B | 11,376 B | +114 B |
| libhal | 16,976 B | 17,028 B | +52 B |
| everything else | | | ±0 |
| **total D/IRAM** | 164,061 B | 150,739 B | **−13,322 B** |

### Dynamic (battery.log ram lines; iram = free, low = lowest since boot, blk = largest block, all KB)

| hour | iram min–max | low | blk min–max | note |
|---|---|---|---|---|
| 12:xx | 9–23 | 4 | 7 | before the RAM pass |
| 13:xx | 6–45 | 1 | 2–24 | low 1 / blk 4 at 13:02, the morning's Bluetooth test build retrying a BLE start (failed 257); gone since |
| 14:xx | 19–45 | 7 | 7–29 | after the RAM pass (2007b56) and the OTA split (8a06a38) |

- **low = 7 KB is hit in the first minute after every boot** (it reads 7 at +60 s on all eight boots today). So it is the start-up peak, not something that happens in use.
- No in-use dip below 7 KB was logged after 13:08.

**Per-frame internal allocation during clips:** camplay.c `decode_sz()` opens and closes the JPEG decoder on every frame. The decoder's handle and tables come from internal RAM each time. This churns the internal heap while a clip plays.

## PSRAM

**Logged numbers:**
- 18 Dec 21:19 boot: free 2271 KB, largest 1727 KB.
- 19 Dec 07:51 (9 h up): free 1136 KB, largest 575 KB.
- The ram tick line doesn't carry PSRAM, so I have no matching number for this afternoon. Adding free and largest PSRAM to the tick would fix that cheaply.

### Holders of 50 KB or more (and the small ones that matter)

Column key:
- **Perm.**: Y = kept for good once made. "screen" = made when the screen opens, freed when it closes.
- **Today**: whether the holder was added today, 19 Dec.
- **Cam-covered**: whether it can be released while the full-screen camera player covers everything.

| holder | file | int KB | PSRAM KB | perm. | today | cam-covered | rebuild from, cost; release API today | recommendation |
|---|---|---|---|---|---|---|---|---|
| Pal frame buffers s_buf[2] | sprites.c | – | 2×w×h×2, ≤848 | Y | – | yes | next frame from SD, ~30–55 ms; **none** (cover/hold only pause) | add sprites_release_frames() for the camera swap |
| Quick-ask stills s_talk_still[2] | sprites.c | – | ≤848 | Y | – | yes | 2 SD stills; **sprites_lend_stills(true)** exists | release under the camera player (API exists) |
| Pal v2 stage s_stage | sprites.c | – | ≤426 | Y | – | yes | scratch, re-malloc; none | release with the frames |
| Idle loop cache | sprites.c | – | idle.bin size | only if ≥1.5 MB spare | – | yes | SD; sprites_release_files() (closes files too) | leave: it only exists when there is room |
| Voice arc s_vo_buf | sprites.c | – | 160 | Y | – | yes | computed per frame; none | allocate only while listening (do less) |
| UI v2 clock s_cmem (403×150 ARGB8888) | voicechat_face.c | – | 236 | Y, kept after Classic | **yes** | yes | computed from font, a few ms; none | A8 instead of ARGB8888 (−177 KB); free when leaving UI v2 |
| UI v2 pal still s_big | voicechat.c | – | 183 | Y, kept after Classic | **yes** | yes | SD still + mask (needs a 244 KB temp); none | free when leaving UI v2 |
| UI v2 strip + fold | voicechat.c | – | 99 | Y, kept after Classic | **yes** | yes | computed; none | free when leaving UI v2 |
| Frost mic tmp | voicechat.c | – | 20 | Y | **yes** | yes | computed | keep (small) |
| Moving pal stream | voicechat_pal.c | 4 | 367 | recording only | **yes** | already gone | SD vc250 cache | fine as is |
| Moving pal cache builder | voicechat_pal.c | – | ~1100 peak | once per pal | **yes** | n/a | – | run only when no clip is playing |
| Camera player frames a/b | camplay.c | – | 841 (464 px) / 484 (352 px) | per clip | size grew today | it is the player | – | fine; it already falls back to 352 px / one buffer |
| Camera s_jpg | camplay.c | – | 128 | Y after 1st clip | – | no | scratch | **free after a minute idle (−128)** |
| Camera s_blk | camplay.c | – | 22 | Y | moved today | no | – | keep |
| Camera JPEG decoder (per frame) | camplay.c | unknown, per frame | – | per frame | – | – | – | **open once per clip, reuse** (stops internal churn) |
| cam_alert still s_px (352²) | cam_alert.c | – | 242 | screen | – | no (on screen) | – | keep |
| Messages camera card copy (cam_px_stash) | watch.c → nav.c | – | 242 | Y after 1st camera alert | – | **yes** | SD 99.jpg + 352 px decode, tens of ms; camcard_drop_px (static) | **remove the copy: re-decode from SD (−242)** |
| Chat backdrop bands | nav.c | – | 138 | Y, taken at boot on purpose | – | yes but kept on purpose | computed, <10 ms; ui_backdrop_free() exists, unused | keep (re-taking it failed once when PSRAM was fragmented) |
| Alerts backdrop bands | watch.c | – | 138 | screen | – | yes | computed; ui_backdrop_free() | fine as is |
| Watch-home backdrop (466² blur) | home_watch.c | – | 424 | while Watch layout | – | yes | SD still + blur, ~90 ms; backdrop_free() (static) | release under the camera player |
| Watch stack card pictures | home_watch.c | – | ≤506 (3×169) | Watch face | – | yes | lv_snapshot; pics_free_all() | release under the camera player |
| ui_cache row pictures | ui_cache.c | – | ≤600 budget | drops rows hidden >3 s | – | mostly self-drops | re-rendered on settle; ui_cache_enable(false) | fine as is |
| Glyph cache | glyph_cache.c | – | ≤256 + table | Y, grows | – | yes | re-unpacked from flash; none | keep |
| Pals picker previews | nav.c | – | ~1080 | screen | 270 px size today | n/a | freed on close | fine |
| Settings warm snapshot (RGB565 466²) | nav.c | – | 424 transient | once, 30 s after boot | **yes** | n/a | – | **L8 (212 KB) or I1 (27 KB) snapshot, or skip when blk < 450 KB** |
| Audio stream buffer | audio.c | – | 256 | Y | – | no | – | keep |
| Preroll ring | audio.c | – | 47 | Y | – | no | – | keep |
| PTT question buffer | audio.c | – | ≤1875 | per turn | – | – | freed after the turn | keep |
| LVGL draw buffers | board.c | 65.5 | – | Y | – | no | – | keep |
| Sonos / Music (art, bands, buffers) | music.c, sonos_direct.c | – | ~280 | mixed | – | – | – | out of scope (Music untouched) |
| avatar_pal_blur_keep (dead code) | avatar.c | – | 0 at run time | never called | – | – | – | remove the dead code |

## Recommendations, ranked (remove, do once, do less, cache)

1. **Remove the Messages camera card copy.** Re-decode the still from SD 99.jpg when the card scrolls into view. Saves 242 KB that is otherwise held for good after the first camera alert.
2. **Free UI v2's buffers when leaving UI v2**, and draw the clock as A8 instead of ARGB8888. Saves up to 538 KB in Classic, and 177 KB on the clock alone.
3. **Camera: open the JPEG decoder once per clip**, not once per frame. This removes the per-frame internal RAM churn. Then **free s_jpg after a minute idle** (−128 KB).
4. **Settings warm: snapshot in L8 or I1** (212 KB or 27 KB instead of 424 KB), and skip it when the biggest PSRAM block is under 450 KB. That ends the "no room for the picture" line.
5. **Swap while the camera player covers everything:**
   - Release the talk stills (the API exists).
   - Release the pal frame buffers and stage (needs a new release API).
   - Release the Watch-home backdrop and card pictures.
   - Rebuild all of them on close, from SD and state (~30–150 ms).
   - Together that is up to about 2 MB freed while a clip plays.
6. **s_vo_buf (160 KB):** allocate it only while listening.
7. **Add PSRAM free and largest to the ram tick line**, so the next audit has real numbers.
