# perf/30fps: results (13 Dec 2026)

Branch `perf/30fps`, rebased on dev fe2e91a. Final build 4690b1b, a measurement build
(config/perf-serial.cfg: serial command channel on), flashed 10:38 AM and left on the keychain.
Not merged, not pushed. Every number is one run on the keychain; single runs vary by a few ms.

## Before and after (draw time per frame, frames a second while moving)

Baseline 191b92a (7:36 AM) against final 4690b1b (10:42 AM), scenarios with 5 or more frames.

| Scenario | draw ms before | draw ms after | fps before | fps after |
|---|---|---|---|---|
| alerts/drag | 15.7 | 11.7 | 47.9 | 44.0 |
| alerts/scroll-up | 60.4 | 15.6 | 14.9 | 22.1 |
| alerts/swipe-away | 20.2 | 14.5 | 36.0 | 41.4 |
| alerts/tap-to-chat | 35.8 | 23.3 | 16.4 | 13.9 |
| apps/swipe-left | 21.9 | 20.9 | 21.4 | 31.5 |
| apps/swipe-right | 27.9 | 22.1 | 20.7 | 19.6 |
| apps/swipe-up | 33.6 | 28.6 | 19.1 | 21.1 |
| chat/open | 43.4 | 28.0 | 7.9 | 15.4 |
| chat/scroll-v0 | 67.1 | 28.5 | 14.0 | 28.8 |
| chat/scroll-v1 | 21.4 | 18.5 | 39.0 | 44.2 |
| chat/scroll-v2 | 57.3 | 22.5 | 16.2 | 34.6 |
| chat/scroll-v3 | 62.3 | 29.0 | 14.8 | 28.6 |
| chat/scroll-v4 | 28.8 | 20.7 | 30.6 | 39.8 |
| chat/swipe-down | 69.7 | 37.4 | 13.6 | 19.4 |
| chat/swipe-up | 69.4 | 13.6 | 13.6 | 21.9 |
| home/swipe-left | 14.0 | 14.3 | 13.8 | 13.8 |
| home/swipe-right | 14.3 | 14.8 | 13.9 | 14.0 |
| home/swipe-up | 21.2 | 19.6 | 34.5 | 38.5 |
| music/open | 29.6 | 16.0 | 26.7 | 42.1 |
| music/page-to-controls | 45.5 | 51.8 | 18.9 | 16.2 |
| music/page-to-now | 49.3 | 21.7 | 18.8 | 36.4 |
| music/page-to-recent | 77.9 | 28.1 | 10.8 | 20.4 |
| music/page-to-speakers | 61.1 | 56.5 | 14.4 | 8.7 |
| music/recent-down | 26.9 | 37.1 | 24.6 | 16.1 |
| music/recent-up | 74.3 | 4.5 | 11.2 | 36.0 |
| music/speakers-down | 62.0 | 22.4 | 13.8 | 23.5 |
| music/speakers-up | 59.0 | 12.5 | 8.5 | 21.9 |
| music/swipe-left | 42.6 | 50.9 | 15.4 | 12.7 |
| music/swipe-right | 37.2 | 29.1 | 20.9 | 29.1 |
| music/vol-scroll | 21.9 | 18.9 | 34.4 | 35.8 |
| pals/open | 116.7 | 72.0 | 7.0 | 4.8 |
| pals/swipe-down | 25.4 | 41.7 | 17.0 | 21.0 |
| pals/swipe-left | 21.7 | 18.6 | 28.7 | 22.9 |
| pals/swipe-right | 28.7 | 14.9 | 17.5 | 18.4 |
| settings/open | 22.4 | 17.5 | 23.7 | 25.7 |
| settings/swipe-down | 22.3 | 19.4 | 28.3 | 43.2 |
| settings/swipe-up | 22.5 | 19.8 | 23.9 | 45.9 |
| watching/swipe-down | 48.2 | 37.2 | 18.4 | 23.4 |
| watching/swipe-up | 42.3 | 34.1 | 21.7 | 25.6 |

Headline: chat scroll 67 -> 28.5 ms (14 -> 29 fps); alerts list 60 -> 16 ms; Music Recent
74 -> 4.5 ms and Speakers 59-62 -> 12-22 ms once rows are pictured; settings 22 -> 19.5 ms
(24-28 -> 43-46 fps); alert swipe-away 20 -> 14.5 ms; alert tap into chat 36 -> 23 ms.

Not better, or worse in this run: Music page changes in the first seconds after opening
(page-to-controls 45 -> 52 ms, swipe-left 43 -> 51 ms, page-to-speakers 61 -> 57 ms: rows are
not pictured yet and two pages are on screen; later page changes drew in 13 ms), Music
recent-down 27 -> 37 ms, pals swipe up/down 25 -> 42 ms (one run each; cause not looked into),
home left/right unchanged (14 ms, paced by the pal animation, not by drawing).

## Memory

| | before | after |
|---|---|---|
| internal RAM, lowest since boot at idle | 19.8 KB | 24.4 KB |
| internal RAM, lowest at end of run | 16.6 KB | 20.9 KB |
| internal RAM free at idle | 67.5 KB | 63.5 KB |
| PSRAM free at idle | 1875 KB | 1910 KB |
| PSRAM lowest during the run | 754 KB | 456 KB (row pictures, up to 600 KB, given back when lists close) |
| LVGL task stack left, worst | 252 bytes | 4260 bytes |

## What was adopted (ladder rung)

- Row pictures, `ui_cache` (rung 2, do it once): each settled chat bubble, alert card, Music
  Recent/Speakers row is drawn once, kept as run-length lines in PSRAM and replayed. Every
  picture proves itself pixel-exact against normal drawing before use; rows that fail are
  drawn the old way. Screen checksums equal with pictures on and off.
- Gradient backdrop library, `ui_backdrop` (rung 1, remove the work): opaque dithered bands,
  one row copy per line. Music moved onto it with identical pixels (checksums 5a06ad34,
  412f23d3 before and after). Chat, alerts and Watching use it with the pal's own colours at
  65% (owner's decisions, 13 Dec); the 434 KB blurred-pal pictures and their 90-140 ms blur at
  every open are gone. One commit per surface, each can be reverted alone.
- Chat soft fades removed (rung 1; owner's decision).
- LV_OS_NONE (no draw thread), 12 KB LVGL stack, fast fills and letter blends, glyph cache,
  translate fast path, layout pass counter (earlier commits; see git log).

## Later the same day (after the first sign-off table)

- Watching and alerts over the gradient: no black bars behind rows and titles; every text
  over a gradient has Music's soft shadow (`ui_backdrop_text_shadow`; chat's loose labels too).
  Rows with a shadowed title are two see-through layers, so the row-picture proof refuses
  them and they are drawn normally.
- A question that came from mail shows the envelope instead of "?" (`alert_icon_kind`).
- Second full run (027867a, 80 MHz): chat scroll 29.3 ms, chat open 27.4, alerts swipe-away
  14.5, alert tap to chat 22.2, Watching 33.1, Music open 13.3, page to Controls 40.8,
  Music swipe 36.6, Recent up 52.8, Speakers up 37.7, settings 20.2, home swipe 19.6.

## 120 MHz flash and PSRAM (config/perf-120mhz.cfg; owner's go, 13 Dec 11:47 AM)

**Not kept.** Owner, 12:30 PM: no 120 MHz. Rolled back at 12:33 PM to the 80 MHz set of the final
commit (boot log: "esp_psram: Speed: 80MHz", app c8b9c57). The cfg file stays on the branch, unused.

Flashed 12:01 PM with its own bootloader. Boot: "esp_psram: Speed: 120MHz", "SPI SRAM memory
test OK". One full run: 0 restarts, 0 panic/watchdog lines, 0 PSRAM/flash/cache error lines.

| draw time per frame | 80 MHz | 120 MHz |
|---|---|---|
| chat scroll | 29.3 ms | 27.9 ms |
| chat open | 27.4 | 25.0 |
| home swipe | 19.6 | 18.4 |
| Music open | 13.3 | 11.0 |
| Music page to Controls | 40.8 | 35.0 |
| Music swipe | 36.6 | 33.2 |
| Music Recent up | 52.8 | 47.1 |
| apps | 31.3 | 27.5 |
| alerts scroll / swipe-away | 37.0 / 14.5 | 39.7 / 15.8 |
| Music Speakers up | 37.7 | 39.1 |

Cost: lowest free internal RAM in the run 10-11.5 KB (80 MHz: 21-25 KB). Not measured: a warm
or cold keychain (IDF: octal PSRAM at 120 MHz "works when the temperature is stable"; the
build follows the chip's temperature sensor). A 120 MHz app needs the 120 MHz bootloader and
the other way round: always flash bootloader and app of the same build.

The saved 80 MHz set (bootloader, partition table, app of perf/30fps c8b9c57, the build now on
the keychain) and the command that restored it,
from the perf worktree, no other flash or serial program running:

    ~/.espressif/python_env/idf5.5_py3.15_env/bin/python -m esptool --chip esp32s3 \
      -p /dev/cu.usbmodem2101 -b 460800 write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB \
      0x0 firmware/build/rollback-80mhz/bootloader.bin \
      0x8000 firmware/build/rollback-80mhz/partition-table.bin \
      0x10000 firmware/build/rollback-80mhz/puffs.bin

(The speech models at 0x610000 are untouched by all of this.) If the board will not take a
flash: hold BOOT, tap RESET, release BOOT, run the command again, then tap RESET.

## Next, from Meta's gadget SDK (16 Dec)

Full ranking with gain, cost and risk: docs/research/muse-sdk-compare.md, section 0.
Already in: 40 MHz panel link and panel commands held until the last strip is out (f965d35);
neither cleared the bottom band. Queued, one quick measure each:

1. Upright panel (Meta's rotation 0, no MADCTL MV): the decisive bottom-band test.
2. Render in panel byte order (RGB565_SWAPPED): the 4.6 ms swap above goes away.
3. Free internal RAM (Wi-Fi TX 10 -> 8, MXIC flash driver off, HW AES off, I2S DMA 3 x 160),
   then taller internal strips (48 lines measured 37 vs 41 ms).
4. LVGL and the SPI bus set up on core 1, off the Wi-Fi core.
5. Semaphore flush wait and a whole-screen redraw when a strip is lost.
6. Tall PSRAM bands with a copy task (our own code): spike first. The 96-line PSRAM result
   above went through the SPI driver's per-flush copy, not this design.
7. Two draw units again only after 4 and 6.

The cache is not a lever: Meta uses the same 32 KB / 64 KB as we do.

## Tried and not adopted

- Refresh period 10 ms: home swipe 36 -> 50 fps, but the Pals screen froze the UI for 20 s and
  the keychain restarted itself once (10:31 AM). Hypothesis, not proven: the LVGL task never
  sleeps when frames are longer than the period. A test now holds 20 ms.
- One 48-line draw strip instead of two of 24: chat 42-45 -> 40.3 ms. Left as a switch
  (config/perf-single-strip.cfg, off): on 10 Dec it left a doubled strip at the bottom of the
  glass, which only eyes on the panel can judge.
- Strips in PSRAM (96 lines): the display stops working (the SPI driver needs an equal copy in
  internal RAM and cannot allocate it).
- Row windowing in chat: 54 rows 47.6 ms, 84 rows 44.2 ms; off-screen rows cost nothing
  measurable. Not built.
- Byte swap: 4.6 ms a full screen, LVGL's routine is already word-at-a-time. Avoiding it means
  rendering in swapped RGB565, which every direct-draw path here would have to follow. Not done.
- The panel's sync signal (TE, GPIO13, 60 pulses a second), two ways, both left as switches
  that are off: (1) the display library's TE mode (config/perf-te-sync.cfg) draws whole 434 KB
  frames, which only fit in PSRAM: 64-77 ms a frame and hundreds of failed display writes.
  (2) Our own wait before each frame's first strip (config/perf-te-wait.cfg): 0 timeouts, no
  failed writes, but the wait averages 8 ms a frame (home swipe 18.4 -> 26.7 ms, chat scroll
  27.9 -> 38.9 ms).
- LV_OS_NONE and Music's clip-corner removal gave no speed by themselves.

## Findings, code unchanged

- The chat bubble tail is clipped at the row edge in today's firmware (owner: fine as is).
- Task watchdog warnings: nearly all were IDLE1 starved by the measurement-only screenshot
  printer; IDLE0 is starved when the LVGL task draws flat out for more than 5 s.
- The keychain made ambient recordings by itself during testing; flashes waited for them.
  Ambient recording was never paused or changed.
- A flattened picture of two overlapping see-through draws is not bit-exact (Music Recent
  cover over its placeholder): those rows are refused by the proof and drawn normally.
- secrets.cfg was only referenced in place by the build, never read or copied.
- The serial command channel and test hooks exist only in builds with config/perf-serial.cfg.

## Sign-off build (13 Dec 12:33 PM)

perf/30fps c8b9c57 on dev fb776bf, 80 MHz, measurement build (config/perf-serial.cfg).
tools/preflash.sh: all passed (12:13 PM). One full run 12:34-12:37 PM: 0 restarts, 0 panic or
watchdog lines; lowest free internal RAM 19.2 KB, PSRAM 529 KB. Numbers: docs/perf/c8b9c57-final80.md.

Switches that exist and are off unless their cfg file is listed in the build:
config/perf-single-strip.cfg (one 48-line strip), config/perf-te-sync.cfg (library's TE mode),
config/perf-te-wait.cfg (our TE wait), config/perf-120mhz.cfg (120 MHz flash and PSRAM),
config/perf-serial.cfg (serial test channel; on in the sign-off build, off in normal builds).

## Open item: alerts, Music Recent and Speakers scroll at 40-50 ms (13 Dec 1:05 PM)

At 10:42 AM these measured 15.6, 4.5 and 12.5 ms; since about 11 AM they measure 41, 50 and
39-46 ms. Ruled out by measurement: the title shadow (a test build without it: 42.5, 74.7,
45.6 ms), free PSRAM (1.1-1.3 MB free), and the far-row stop fixed in 326c772 (no change).
With the draw-once cache switched off alerts scroll at 48.8 ms against 44 ms with it on, so
the cache is not replaying these rows. Not yet known why. Two leads, unmeasured: the 10:42
alerts figure used a made-up card type from my test seed (real types may be taller than the
200-line picture limit or hold something the cache refuses), and Music's rows changed on dev
after 10:42. The cache counters in that run: made 141, dropped 134, refused 177, not exact 28.
