# Meta Muse Gadget SDK vs Puffs: display, LVGL, config, peripherals

Read-only comparison, 16 Dec. Their tree: the muse-gadget-sdk clone (outside this repo) at
`edd5ca1fef1e60796e6fb69c857f69b13fbc05de` (Apache-2.0); paths below starting `esp32/` are theirs.
Ours: this repo; paths starting `firmware/` or `docs/` are ours.
`firmware/build/final/sdkconfig` is the shipped config (built 11:45, so it predates the
bottom-band test commits f0d16a4, e2e3c50 and b11d8d0).

Labels: **MEASURED** means someone measured it (the place is given). **GUESSED** means it is
reasoning only. "Rung" is the ladder: do less / do it once / cache / faster code / more hardware.

Scope notes:
- Their board file covers the **1.75C** and, untested, our **1.75**: "the 1.75C's board file, not
  run on a 1.75" (`esp32/devices/README.md:142`). Their 1.75 notes (PWR read from the PMU key
  latch, `board_waveshare_s3_175c.c:23-27`) do not match our board code, which reads PWR on the
  TCA9554, P4 (`firmware/main/board.c:31-32`). Both use the same Waveshare BSP,
  `waveshare/esp32_s3_touch_amoled_1_75` 3.0.1 (`esp32/components/muse/idf_component.yml:81-84`,
  `firmware/main/idf_component.yml`).
- Stacks differ. Theirs: ESP-IDF 6.0.x, LVGL 9.6.0, esp_lvgl_adapter 0.6.4
  (`idf_component.yml:37-38,69-70`). Ours: ESP-IDF 5.5.5, LVGL 9.4.0, adapter 0.6.4.
- Our repo has no `docs/board/`. The only official Waveshare references nearby are the links in
  `esp32/devices/README.md:51,56` (wiki and GitHub; not downloaded).
- Their UI is an avatar plus captions, much lighter than our chat. Their render numbers do not
  carry over to chat scroll.

---

## 0. Ranked learnings (read this first)

Gain is per item, GUESSED unless marked MEASURED. Cost: S = a config flip or one flash,
M = a day or less, L = several days. Risk: what could break.

| # | Learning | Expected gain | Cost | Risk | Label |
|---|---|---|---|---|---|
| 1 | Stale band: a tear lasts one refresh, so a band that stays stale is a lost or overwritten write. Test in order: 40 MHz QSPI, test 2, a ROTATION_0 build, one gap 6 vs 8 photo (6.1) | Finds the bottom-band cause | S x4 | none (test builds, roll back) | GUESSED |
| 2 | Never send a panel command while a strip is on the wire; route brightness, IDM, sleep and margin writes through the LVGL task after the last strip's done, with a settle after SLPIN/SLPOUT (6.2) | Likely fix for the stale band; removes the bus-lock hang Meta saw | M | low; brightness changes land one frame later | GUESSED |
| 3 | Render in panel byte order (RGB565_SWAPPED) and drop the per-strip swap (6.3) | ~4 ms a chat frame (41 -> ~37); swap itself is 4.6 ms a full screen, MEASURED | M | wrong colours wherever we read pixels (fbtrace, screenshots) until updated | MEASURED cost, GUESSED gain |
| 4 | Free internal RAM (I2S DMA 3 x 160, MXIC flash driver off, HW AES off, Wi-Fi TX 8) and spend it on 48-line strips (6.4) | ~4 ms a frame; 48 lines MEASURED 37 vs 41 ms | S-M | DMA RAM floor while Wi-Fi joins; keep the 15 KB rule | MEASURED for strips, GUESSED for the RAM |
| 5 | LVGL and SPI bus init on core 1, away from Wi-Fi (6.5) | steadier frames under network load | M | the 8 Dec ISR crash class if the init task is not pinned | GUESSED |
| 6 | Semaphore flush wait plus redraw-all on a lost strip (6.6) | no stuck UI after a lost done; less spinning | S-M | low | GUESSED |
| 7 | Tall PSRAM bands with a copy task, our own code (6.7) | 4 bands not 13; ~52 KB internal freed; maybe under 41 ms | L | can be slower than today; spike first | GUESSED |
| 8 | Two draw units only after 5 and 7, internal stacks (6.8). Why it helps Meta: 4 bands not 13, few large blits, LVGL off the Wi-Fi core. Ours MEASURED slower: 64 vs 52 ms | maybe a few ms | S once 5 and 7 are in | slower again | MEASURED (ours) |
| 9 | Battery: light sleep with Wi-Fi MAX_MODEM while dark, AXP2101 rails cut, charge-dark boot, low-cell shutdown at 3.3 V, power-test profiles (section 4) | measured battery numbers; stays reachable while dark | M | Meta notes light sleep left Wi-Fi under 16 KB DMA RAM | GUESSED |
| 10 | Audio: I2S DMA 3 x 160 frames (30 ms) not 6 x 240 (90 ms); barge-in clears TX; Opus instead of WAV | ~60 ms less latency each way; less upload | M | codec faults if DMA buffers do not fit (Meta saw LoadProhibited) | GUESSED; Opus timing MEASURED by Meta |
| 11 | Boot: PSRAM memtest off | ~0.5-1 s faster boot | S | misses a bad PSRAM chip | GUESSED |
| 12 | Wake word, if it returns: microWakeWord only | ~650 KB PSRAM and ~13 KB internal saved | M | detection quality untested | MEASURED (both sides, different boards) |
| 13 | Feature ideas: phone mirror of the screen, "latest reply" swipe screen, reply options as tap targets, passcode lock, crash report after abnormal reset, signed OTA with rollback, LVGL profiler split by draw-task type (section 5) | product, not speed | M each | low | GUESSED |

**Corrections to what we believed.**
- Cache: Meta does **not** use twice our cache. Both run 32 KB I-cache and 64 KB D-cache with
  64 B data lines (their `devices/sdkconfig.muse-waveshare-s3-175`; our shipped sdkconfig; the
  I-cache line is ESP-IDF's 32 B default on both). Nothing to gain here.
- Meta's 1.75 (our board, not the 1.75C) config is untested by them, sets two draw units, PM and
  tickless idle, and keeps PSRAM at 80 MHz like us.

**Waveshare's own docs** (wiki and the GitHub hardware reference, read 16 Dec): on-board are the
CO5300 panel with **TE on GPIO13**, CST9217 touch, AXP2101 PMU, QMI8658 IMU, PCF85063 RTC, ES8311
+ NS4150B speaker amp, ES7210 with **two mics**, microSD (1-bit), TCA9554 expander, an 8-pin header
(UART0, GPIO16-18), no motor. The pages give no QSPI clock, rotation, gap or power numbers, and no
display errata; the BSP source is the reference for those. Unused by us today: the second mic
(beamforming / AEC reference, which Meta's opt-in AEC uses), TE (off on purpose while rotated),
and the header GPIOs.

---

## 1. Display pipeline

### 1.1 Side by side

| | Meta (1.75C / 1.75) | Puffs |
|---|---|---|
| Draw buffers | 2 x 118 lines in **PSRAM** (220 KB), "four bands to the screen" (`board_waveshare_s3_175c.c:60`; `muse_lcd_bands.c:850-852`) | 2 x 36 lines in **internal** RAM (67 KB) (`firmware/main/board.c:365,371`; `build/final/sdkconfig` `PUFFS_LCD_BUF_LINES=36`) |
| Bands per full frame | 4 (3 x 118 + 112) | 13 (12 x 36 + 34) |
| Path to the wire | LVGL's flush only queues the band (`queue_band`, `muse_lcd_bands.c:286-303`). A send task copies it out of PSRAM, 8 rows at a time, into one of two 7,456 B internal DMA chunks, while the other chunk is on the wire (`:737-784`, chunks `:839-840`) | The adapter calls `esp_lcd_panel_draw_bitmap` from the LVGL task with the internal buffer itself (`lvgl_bridge_v9.c:2312`) |
| Window per piece | Each 8-row piece gets its own CASET/RASET/RAMWR (`:775`). Video uses one window plus 2Ch/3Ch, because a window per piece costs "about a third of the frame" (`:902-908`) | One window per 36-line strip, sent as one SPI transaction (the BSP's `max_transfer_sz` is the whole screen, `esp32_s3_touch_amoled_1_75.c:521`) |
| Byte order | **LVGL renders in panel order**: `lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED)` (`muse_lcd_bands.c:859`). The adapter then skips its swap (`lvgl_bridge_v9.c:2294-2297` swaps only when the format is plain RGB565) | Plain RGB565, so the adapter swaps every strip in the LVGL task (`lv_draw_sw_rgb565_swap`, `lvgl_bridge_v9.c:2296`) |
| Flush wait | `lv_display_set_flush_wait_cb(flush_wait)`: a semaphore with a 100 ms x 10 timeout, never a spin (`muse_lcd_bands.c:322-332,368-388,858`) | LVGL's default spin, `while(disp->flushing);` (`lvgl__lvgl/src/core/lv_refr.c:1442-1443`). flushwatch wakes the LVGL task after 500 ms with no done (`firmware/main/flushwatch.c:38-47`) |
| Lost piece or band | Piece waits are bounded at 500 ms (`:78`, `take_chunk :248-268`). A loss gives the band up, settles for 200 ms, writes off late dones (`piece_lost :214-244`) and redraws the **whole screen** via `lv_async_call(redraw_all)` (`:305-311,384-387`). Test: `tests/test_lcd_bands_recovery.py` (AGENTS.md:2913-2919) | Failed writes are counted and logged (`flushwatch.c:81-88`). No redraw-all on a loss |
| Other panel commands | All go through the send task, between bands, with the wire idle: brightness, sleep, frames (`muse_lcd_bands_run`, `.h:56-61`, `.c:865-881`; `board_waveshare_s3_175c.c:206-229`) | Sent from the main task under `bsp_display_lock` (`firmware/main/main.c:254-262,284-307`). The lock does not mean the wire is idle (see 1.4) |
| QSPI clock | BSP default, 40 MHz (`esp_lcd_co5300.h:124`). Their StopWatch runs the same 466 px CO5300 at 80 MHz (`board_m5stack_stopwatch.c:108,1118-1120`) | 80 MHz (`firmware/main/board.c:57-60`; Kconfig `PUFFS_LCD_PCLK_MHZ`) |
| Rotation | `ESP_LV_ADAPTER_ROTATE_0`, panel gap (6, 0) (`board_waveshare_s3_175c.c:166,172`) | MADCTL MV\|MX (0x60), gap (0, 8) (`firmware/main/board.c:66-75,217-245`; Kconfig `PUFFS_ROTATION_ROW_GAP` 8) |
| Rounder | Even x1/y1, odd x2/y2, on `LV_EVENT_INVALIDATE_AREA` (`board_waveshare_s3_175c.c:134-142,182`) | Same arithmetic, through the adapter's rounder hook (`firmware/main/board.c:258-265,417`) |
| Render mode | Partial. Video and frames bypass LVGL and write the panel directly | Partial |
| TE | GPIO13 any-edge ISR, period and blank learnt (`muse_lcd_bands.c:1297-1319`), per-band hold (`te_band :672-710`) | Off (`PUFFS_LCD_TE_GPIO=-1`, `PUFFS_LCD_TE_WAIT` n). Experimental code in `firmware/main/board.c:290-355,380-404` |
| Send task | `lcd_send`, priority UI+1 (6), pinned to the UI core 1, 4 KB stack (`muse_lcd_bands.c:797,842`) | none |
| SPI ISR core | The bus is set up from a task pinned to the UI core so the ISR lands there (`muse_lcd_bands.h:37-45`; boot task pinned at `esp32/main/muse_glue.c:1004`) | LVGL is pinned to core 0 *because* the ISR is on core 0 (`firmware/main/main.c:427-430`, crash of 8 Dec 21:31) |

### 1.2 How they get PSRAM bands to the wire fast

- **Why tall bands.** LVGL walks every widget once per band. "A full screen in 4 tall bands
  rather than 40-odd short ones is what lets a swipe keep up" (`muse_lcd_bands.h:29-35`).
  GUESSED for us, but it fits our own curve. MEASURED (ours, `docs/MAINTENANCE.md:156-157`):
  24-line strips gave 52 ms a frame, 36 lines 41 ms, 48 lines 37 ms, and one 72-line strip
  41 ms. Per-strip overhead is real.
- **Why the copy task.** The SPI DMA cannot read PSRAM fast enough while both cores draw, so a
  task copies each band out a few rows at a time (`muse_lcd_bands.h:31-34`). That is Meta's
  statement, with no numbers. The BSP's own PSRAM buffers need a fresh 46 KB internal DMA bounce
  buffer per flush, which "can't be had once Wi-Fi and BLE are up" (`board_waveshare_s3_175c.c:144-149`).
- **Why our PSRAM test was slow.** Our 96-line PSRAM test (69 ms, `docs/MAINTENANCE.md:156`)
  went through exactly that bounce. With a PSRAM buffer, ESP-IDF's spi_master mallocs an internal
  DMA buffer and memcpys the whole strip in the calling task, the LVGL task, before queuing it
  (`esp-idf/components/esp_driver_spi/src/gpspi/spi_master.c:1186-1196`). Meta's design
  differs in four ways:
  - the copy runs in 7 KB pieces on a separate task;
  - it overlaps the wire;
  - nothing is allocated per flush;
  - LVGL renders the next band meanwhile.
  So our 69 ms does not disprove Meta's design. GUESSED.
- ESP-IDF 5.5.5 also has `esp_lcd_panel_io_spi_config_t.flags.psram_dma_direct`, which DMAs
  from PSRAM with no bounce (`esp_lcd/include/esp_lcd_io_spi.h:41`, `esp_lcd_panel_io_spi.c:375-377`).
  Meta's note above suggests underruns while both cores draw. Untested by either side.
- **Chunk size.** `LCD_CHUNK_BYTES = 466 * 8 * 2` (7,456 B). Pieces are whole even row counts
  (`muse_lcd_bands.c:743`). 9 KB chunks "left 1 KB free while Wi-Fi joined"
  (`board_waveshare_s3_175c.c:147-148`).
- **One piece in flight.** Before each `draw_bitmap` they wait until nothing is on the wire
  (`wire_idle(1)`, `:771`). The reason is in `:165-176`: ESP-IDF's `spi_bus_lock` hand-over from
  the ISR is occasionally lost when a task acquires the bus while a queued transfer is still
  going ("once in tens of thousands of frames", on IDF 6.0.1), and the UI hangs for good.
  The next piece is still filled while the last is on the wire.
- **ISR yield fix.** esp_lcd ignores the done callback's return value, so they call
  `portYIELD_FROM_ISR()` themselves. Otherwise each piece would wait up to 1 ms for the next
  tick (`:156-162`).

### 1.3 TE scheduling (their model and measurements)

- **Model.** The panel reads its memory top to bottom once a refresh, starting as TE falls:
  16.2 ms of scan in a 16.8 ms period on the CO5300 (`muse_lcd_bands.c:390-400`). MEASURED by
  Meta (filmed at 60 fps on the same glass on another board). The scan starts about 0.24 ms
  before TE's falling edge; they use 300 us (`:413-420`; `board_m5stack_stopwatch.c:1062-1072`).
- **`te_meets(t0, w, y1, y2, fall, p, scan)`** (`:401-411`). A write of rows [y1, y2) starting at
  t0 and lasting w meets a scan if one of them reaches y1 first and the other reaches y2 first.
  Five scans around now are checked.
- **`te_hold`** (`:592-613`), used on the 1.75C, which sets no phase. It searches forward in
  0.5 ms steps over two periods for a start time that stays clear for w at -spread%, w and
  +spread% (50% for UI bands), then sleeps that long. Up to three tries. "Clear now, or never"
  means it does not hold.
- **`start_behind`** (`:474-525`), used only when a measured phase is set (the StopWatch). It
  starts each band behind the scan at its own first row:
  - at least `max(600 us, scan_rows - fastest_write + 400 us)`;
  - at most so that the slowest write (w x 1.15 + 400 us) ends before the next scan reaches its
    last row, and never within 3 ms of the next scan.

  If it wakes late it looks again; on the third try it spins instead of sleeping.
- **Write-time estimate.** Learnt online as a least-squares line, `fixed_us + bytes * ns_per_kb`,
  from the real duration of each band (`te_band :672-710`). Stats are logged every 1000 bands as
  "N of M held for the scan, K met it" (`te_log :1072-1083`).
- **Measured tear rate (video only):** a whole 466 px frame takes 26 ms to write at their clock,
  which is longer than a refresh. So it can start only in the first ~6 ms of a scan: at most
  29.8 fps, 20-25 ms more latency, and **0.35% of frames still meet the scan**
  (`protocols/VIDEO.md:441-448`). No UI-band tear rate is published.
- **Ours, MEASURED** (`docs/perf/RESULTS.md:153-157`):
  - the adapter's TE mode needs whole 434 KB frames in PSRAM: 64-77 ms a frame and hundreds of
    failed writes;
  - our first-strip wait costs about 8 ms a frame (chat 27.9 -> 38.9 ms).

  Both are off.

### 1.4 Rotation: what MADCTL 90 means for TE and for the stale last strip

- **TE is wrong under MV.** Meta switches TE timing off on a turned screen. "MADCTL turns only
  the writes, and the panel still scans its own rows top to bottom while the bands are timed by
  the picture's" (`board_m5stack_stopwatch.c:1062-1072`).
  - Under our MV|MX, an LVGL strip (full-width rows 432-465) is a band of physical **columns**
    across **all** 466 physical rows. Every strip whose 0.84 ms write misses the ~0.6 ms blank is
    crossed by the scan.
  - Our TE pace (`firmware/main/board.c:290-355`) models LVGL rows as scan rows (466 rows, top to
    bottom), which is wrong when rotated. GUESSED: keep it off while rotated (rung: do less).
- **A tear cannot be a persistent stale band.** A tear shows the new and old picture split for
  **one refresh** (16.8 ms). The next scan reads the completed memory. A band that stays stale on
  a still screen means the panel's memory holds old pixels: the write never landed, or something
  overwrote it. GUESSED but follows from the model above.
  - Our test c (e2e3c50, `firmware/main/board.c:267-287`) says "if the band clears, it was a
    tear". That reading is reversed. If the 60 ms redraw clears the band, the first write was
    lost or overwritten and the redraw is only a workaround. If it does not clear, the panel
    rejects writes to that window.
- **Gap table disagreement.** Meta's StopWatch table, same CO5300 glass and the same
  `esp_lcd_co5300` driver (`board_m5stack_stopwatch.c:67,984-991`), gives:
  - swap + mirror_x (MV\|MX, our 90) -> gap_y **6**;
  - swap + mirror_y -> gap_y 8.

  We use MV\|MX with gap 8 (`firmware/main/Kconfig.projbuild` `PUFFS_ROTATION_ROW_GAP` help:
  "8 if the memory is 480 wide"). Their offsets were "found by eye". Our margin probe "showed
  nothing on the glass" (commit b2a7aaa), which is weak evidence on a round glass. If 6 were
  right, LVGL rows 464-465 would sit at invisible controller rows 472-473, and 2 never-written
  rows would sit at the LVGL top edge. That does not explain a stale 34-row band, but it is
  worth one photo (rung: do it once).

### 1.5 Anything in their code that explains or fixes a stale or never-landing last band

Nothing in their tree names this symptom. These mechanisms are the relevant ones:

1. **No panel command while a transfer is in flight, and all commands serialized with the frame
   stream** (`muse_lcd_bands.c:165-176,771,865-881`; board `:206-229`).
   - Ours: LVGL releases the display lock with the frame's **last strip still on the wire**.
     `draw_buf_flush` waits only for the *previous* strip (`lv_refr.c:1366-1368`).
   - Main then sends 0x51/0x38/0x39 under the same lock (`main.c:254-262,284-307`). esp_lcd's
     `tx_param` drains the in-flight strip first (`esp_lcd_panel_io_spi.c:216-224`), so the data
     is not cut. But this is the "acquire while queued" path Meta saw hang.
   - Our own log shows the CO5300 can drop a window that follows a command too closely: "a
     display-on here was followed at once by the next strip's window, and the bottom band went
     stale" (`firmware/main/board.c:137-139`).
   - Meta also waits 120 ms after SLPIN/SLPOUT before the next command
     (`board_waveshare_s3_175c.c:225-229`).

   GUESSED as a cause. It matches "the last strip" because only the last strip is followed by
   idle time in which other tasks can talk to the panel.
2. **A lost piece triggers a whole-screen redraw** (`:202-244,305-311,384-387`). It covers dones
   that never come back, not writes the panel silently ignores. It would not fire for us, because
   our log shows the done.
3. **Small pieces, each with its own window** (`:743-775`). If the CO5300 mishandles one long
   RAMWR whose window ends at the last visible row under MV, 8-row pieces change that. GUESSED.
   Counter-evidence: on 16 Dec 9:52 our last strip was already two windows (432-455, 456-465)
   and the band still went stale (`docs/perf/bottom-strip-2026-12-16-0952.txt`).
4. **QSPI clock.** Waveshare's BSP and Meta's 1.75C run 40 MHz; the StopWatch runs 80 MHz on
   the same glass. A misread opcode or window at 80 MHz would make the controller ignore a whole
   RAMWR, which looks exactly like a stale band. GUESSED, and cheap to test.
5. **No rotation.** Meta never uses MV on this board. A ROTATION_0 build would show whether MV
   is involved. GUESSED.

### 1.6 Bus and core note

- **Their note** (`muse_lcd_bands.h:37-45`): an SPI interrupt on the other core from the
  waiting task can make the bus lock lose the waiter forever ("screen half drawn"). The fix is
  to set the bus up from a task pinned to the UI core, so the ISR lands there.
- **Ours.** We hit the same family on 8 Dec (`resume_dev_in_isr` crash, `firmware/main/main.c:427-429`)
  and solved it the other way round: LVGL moved to core 0, where Wi-Fi and lwIP live. Meta keeps
  LVGL off the network core (`esp32/components/muse/muse_mem.h:61-68`: UI on core 1, priority 5).

---

## 2. LVGL configuration

| Setting | Meta (`devices/sdkconfig.muse`, `-175c`) | Puffs (`firmware/sdkconfig.defaults`, shipped) |
|---|---|---|
| LVGL version | 9.6.0 | 9.4.0 |
| OS | `LV_OS_FREERTOS` (`sdkconfig.muse:42`) | `LV_OS_FREERTOS` (`sdkconfig.defaults:35`), `LV_USE_FREERTOS_TASK_NOTIFY=n` (`:41`) |
| SW draw units | **2** (`sdkconfig.muse-waveshare-s3-175c:38`) | **1** (`:54`). Two MEASURED slower: 64 vs 52 ms (`docs/MAINTENANCE.md:157`) |
| Draw thread priority / stack | defaults (draw thread unpinned, `lv_freertos.c:93`) | priority 3 raised to 6 at run time (`firmware/main/main.c:445-455`), stack 6 KB |
| LVGL task core / priority | core 1 / 5 (`muse_mem.h:61-68`; `board_waveshare_s3_175c.c:153-154`) | core 0 / 6 (`main.c:430`; adapter default) |
| Refresh period | 15 ms (`sdkconfig.muse:46`) | 20 ms (`:48`). 10 ms froze Pals (`RESULTS.md:141-143`) |
| Style cache | `LV_OBJ_STYLE_CACHE=y` | same |
| Malloc | custom (`LV_USE_CUSTOM_MALLOC`) | custom, PSRAM (`firmware/main/lv_mem_psram.c`) |
| Colour format | `RGB565_SWAPPED` (`muse_lcd_bands.c:859`) | RGB565 + adapter swap |
| Blend acceleration | none | `LV_DRAW_SW_ASM_CUSTOM` -> `puffs_blend.h` (RGB565 hooks only, `firmware/main/lvfast/puffs_blend.h:159-162`) |
| SW formats | I1, L8, AL88, RGB888, XRGB8888, ARGB8888-premul off, about 80 KB flash saved (`sdkconfig.muse:73-83`) | all on |
| Layer buffer | default 24 KB | 24 KB (`LV_DRAW_LAYER_SIMPLE_BUF_SIZE=24576`) |
| Image cache | default (0) | 0 (`LV_CACHE_DEF_SIZE=0`) |
| Circle / shadow cache | default | circle 16, shadow 0 (`:58-59`) |
| Log / asserts | log WARN, asserts on (`:56-92`) | log off, ASSERT_NULL/MALLOC on |
| Sysmon / perf monitor | off | on (`:62-64`), numbers to the log (`main.c:507-512,594-600`) |
| Render mode, buffers | partial, 2 x 118 PSRAM | partial, 2 x 36 internal |
| Flush wait | semaphore `flush_wait_cb` | LVGL spin |
| Profiler | `CONFIG_LV_USE_PROFILER` hooks split per draw task type (`components/muse/lvprof/muse_lv_profiler.h`) | own perf.c sampling |

**RGB565_SWAPPED on our LVGL 9.4.** With Kconfig present, `LV_DRAW_SW_SUPPORT_RGB565_SWAPPED`
is 0 unless `CONFIG_LV_DRAW_SW_SUPPORT_RGB565_SWAPPED` is defined, and 9.4's Kconfig has no such
option (`lvgl__lvgl/src/lv_conf_internal.h:424-433`). It would need a compile definition on the
lvgl component. The swapped blender has its own hook names
(`lv_draw_sw_blend_to_rgb565_swapped.c:90-166`), so `puffs_blend` would need a swapped twin.

**Why two draw units may pay for Meta and not for us.** All GUESSED unless noted.
- 4 bands a frame vs our 13: the per-band dispatch and join cost of a second unit is paid 3x
  less often, and each band holds more independent tasks to split.
- Their UI is a few large blits (avatar, captions). Our chat is many small label and glyph tasks,
  and our two-unit build added a **glyph lock** (`docs/MAINTENANCE.md:160`) that serializes text
  between units.
- Our two-unit build put the draw threads' stacks in **PSRAM** (`MAINTENANCE.md:160`), so every
  local access went through cache to PSRAM. LVGL creates its threads with plain `xTaskCreate`
  (internal stacks) unless told otherwise.
- Their LVGL task sits on core 1 away from Wi-Fi, so a draw thread has a less contended core to
  land on. Ours shares core 0 with Wi-Fi and lwIP.
- MEASURED (ours, `MAINTENANCE.md:157-158`, commit 93fbf08): chat 64 vs 52 ms a frame; all 50
  scenarios 1861 vs 1425 ms.

---

## 3. sdkconfig differences that matter

Theirs = `esp32/sdkconfig.defaults` + `esp32/devices/sdkconfig.muse` + `-175c` (or `-175`).
Ours = `firmware/build/final/sdkconfig`.

| Option | Meta | Puffs | Note |
|---|---|---|---|
| CPU | 240 MHz (`sdkconfig.defaults:20`) | 240 | same |
| Compiler | -O2 PERF (`:41`) | -O2 PERF, assertions on | same speed |
| Flash | QIO 80 MHz (`:48-49`), 32 MB on the 1.75C, 16 MB on the 1.75 | QIO 80 MHz, 16 MB | same |
| PSRAM | octal 80 MHz, XIP + rodata from PSRAM (`-175c:27-32`) | same. 120 MHz tried and rejected by the owner (`RESULTS.md:100-122`) | same |
| PSRAM memtest | off (`:237`) | **on** | boot time. GUESSED ~0.5-1 s |
| I-cache / D-cache | 32 KB / 64 KB, 64 B lines (`-175c:34-36`) | 32 KB 8-way 32 B / 64 KB 8-way 64 B | same |
| FreeRTOS tick | 1000 Hz (`:229-230`) | 1000 Hz | same |
| LCD trans queue | BSP default; one piece at a time anyway | `BSP_LCD_TRANS_QUEUE_DEPTH=10` | irrelevant for us (one strip = one transaction) |
| SPI master ISR in IRAM | default | y | — |
| Task WDT | **off** (`:78-79`) | on, 5 s | ours catches freezes; keep |
| Internal reserve | `SPIRAM_MALLOC_RESERVE_INTERNAL=0` plus their own 64 KB DMA reserve (`:61-70`) | 32 KB | — |
| Malloc to PSRAM above | 1024 B (`-175c:83`) | 1024 B | same |
| BSS in PSRAM | y, plus a linker fragment moving UI statics to PSRAM (`components/muse/linker.lf`) | y (`sdkconfig.defaults:103`), no fragment | internal-RAM lever |
| Task stacks in PSRAM | `FREERTOS_TASK_CREATE_ALLOW_EXT_MEM`, setup tasks in PSRAM | same flag plus `SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY` | — |
| Wi-Fi RX static / dynamic | 8 / 32 (`sdkconfig.muse:117-118`) | 6 / 16 | ours leaner |
| Wi-Fi TX static | 8 (`-175c:50`) | 10 | 2 x 1.6 KB internal |
| BA windows | 16 / 16 | 6 / 6 | throughput only |
| Wi-Fi / lwIP IRAM opt | off (`sdkconfig.muse:113-116`) | off | same |
| lwIP TCP snd / wnd | 16 KB / 16 KB (`:203-204`) | 32 KB / 16 KB | — |
| mbedTLS HW AES | **off**: it bounces PSRAM records through internal DMA RAM (`sdkconfig.muse:129-132`) | on | internal-RAM spikes. GUESSED |
| Octal MXIC flash driver | off, saves IRAM (`sdkconfig.muse:121-123`) | **on** | free IRAM |
| BLE | NimBLE, external alloc, scanner off (`sdkconfig.muse:99-107`) | BT off | — |
| Power management | `PM_ENABLE`, tickless idle, light sleep when the screen is off on battery (`-175c:52-72`) | PM off; deep sleep on battery idle (`firmware/main/pwrsleep.c`) | see 4 |
| Memprot | default | `ESP_SYSTEM_MEMPROT_FEATURE=y` | GUESSED: small IRAM/DRAM split loss |

Meta also measured that PM costs little on this board with the screen on (video panel write
10.5-10.9 ms with PM vs 10.3-10.4 without) (`AGENTS.md:1376-1384`). MEASURED (Meta).

---

## 4. Audio, wake word, Wi-Fi power, PMU, touch, IMU, RTC, haptics, SD

| Area | Meta | Puffs | Better / different |
|---|---|---|---|
| I2S | The board builds a duplex channel with **3 x 160-frame DMA (30 ms)**, not IDF's 6 x 240 (90 ms) (`board_waveshare_s3_175c.c:250-316`; `muse_audio_dma.h`). Codec opens only when the new DMA buffers fit; otherwise esp_codec_dev faults (LoadProhibited seen on the 1.75C, `muse_audio_dma.h:28-36`) | BSP `bsp_audio_codec_*_init` with IDF defaults (`firmware/main/audio.c:171-176`; BSP `esp32_s3_touch_amoled_1_75.c:210`) | Theirs: 60 ms less latency each way. GUESSED: ~7 KB less internal DMA RAM |
| Mic gain | ES7210 in 3 dB steps; esp_codec_dev rounds 33 dB down to 30, so they ask for 34.5 (`:318-324`) | fixed `CONFIG_PUFFS_MIC_GAIN_DB` (`audio.c:200`) | small fix if gain is ever 33 |
| Barge-in | A barge-in clears the TX DMA (`:283`, `muse_audio_tx.h`) | — | product idea |
| Echo cancellation | ESP-SR full-duplex AEC, opt-in (`docs/software-aec.md`) | — | product idea |
| Codec | Opus: 4.7 ms encode, 1.7 ms decode per 20 ms on the 1.75C (`AGENTS.md:1539-1545`). MEASURED (Meta) | WAV uploads (GUESSED from `talk.c`) | bandwidth |
| Wake word | microWakeWord detector + microfrontend on ExecuTorch/ESP-NN: **2.5 ms CPU per 30 ms, 14 KB internal, 29 KB + 133 KB PSRAM, 23 KB model** (`components/muse_wakeword/README.md`). MEASURED on a Watcher (same S3) | esp-sr WakeNet (`firmware/main/wake.c`) with an mww path. Off since 16 Dec; listening cost **812 KB PSRAM + 27 KB internal** (`config/m6-wake.cfg`). MEASURED (ours) | If it comes back, the microWakeWord-only path is far cheaper |
| Wi-Fi power | Three levels: NONE (held), MIN_MODEM (doze), MAX_MODEM with ~1 s listen interval (rest) (`components/muse/muse_link.c:402-445`). Rejoin skips the DHCP ARP check (`sdkconfig.muse:134-137`) | NONE while talking or syncing, MIN_MODEM otherwise (`sync.c:337,1099`; `talk.c:349,476`) | MAX_MODEM when dark: GUESSED battery gain |
| Sleep | Screen off on battery: CPU to XTAL, light sleep between button polls, BLE modem sleep on the main XTAL, GPIO state kept (`-175c:52-72`). LVGL paused (`muse_lvgl_hold`, `board_waveshare_s3_175c.c:236-248`) | Deep sleep when idle on battery; wake on BOOT, touch INT, IMU INT2, a 5-min USB check (`pwrsleep.c:17-46`) | Theirs stays connected while dark; ours saves more |
| PMU (AXP2101) | Power-key latch and press/release (`muse_pmu.h`); rails cut to DCDC1 + ALDO1 on the 1.75C (`board_waveshare_s3_175c.c:124-130`); charge-done from REG01[2:0] (`muse_pmu.c:251-254`); low-cell shutdown 3.3 V; **charge-dark** boot on a low cell (`muse_charge_dark.h`); PMU power-off | XPowersLib: TS off, 200 mA at 4.1 V (`firmware/main/power.cpp:22-41`) | Rails off and charge-dark are worth a look; the 1.75's rails need its schematic |
| Touch | CST9217 into deep sleep (cmd `0xD1 0x05`) while the screen is off; reset pulse to wake (`board_waveshare_s3_175c.c:231-248`) | Touch INT is a deep-sleep wake source (`pwrsleep.c:19`) | Only useful if we add a dark-but-awake state |
| Panel sleep | Plain SLPIN/SLPOUT, 120 ms settle; the driver's deep standby is avoided because its wake pulses a reset line shared with touch (`:218-229`) | DISPOFF + SLPIN (`firmware/main/board.c:455-462`) | same idea; add the settle wait |
| IMU (QMI8658) | motion gestures (`CONFIG_MUSE_MOTION_GESTURES`, `qmi8658_motion.h`) | raise, shake, tap, any-motion wake (`firmware/main/motion.c`) | ours richer |
| RTC (PCF85063) | not used (`devices/README.md:594` for XIAO; no 1.75C use) | used (`firmware/main/wallclock.c`) | ours ahead |
| SD | not used on the 1.75 (GPIO 1-3 noted as the SD slot) | used, bus at 40 MHz (`firmware/main/board.c:427-445`) | ours ahead |
| Haptics | board has no motor (none in their board file) | weak `ui_haptic_tap` stub (`firmware/main/ui_press.c:11`) | none on this board |

---

## 5. Board features and product ideas from their tree

All GUESSED value for Puffs; each points at their implementation.

- **Video to the panel** (H.264/VP8, TE-chased, windowed redraws of only the changed cells,
  2x upscale on round panels) (`AGENTS.md:1225-1240,1350-1360`; `protocols/VIDEO.md`). We have
  an H.264 test (`esp_h264`); theirs is the production path, including direct panel frames that
  bypass LVGL (`muse_lcd_bands_frame`, `.h:87-99`).
- **Mirror**: a phone sees the gadget's screen (`docs/mirror.md`, `components/muse_mirror`).
- **Latest reply** swipe screen (`README.md:635-640`) and **reply options** as tap targets
  (`docs/reply-option-selection.md`). Close to our chat; a "reread last answer" panel is cheap.
- **Passcode lock** on touch boards (`AGENTS.md:2775`).
- **Charge dark** and **low-battery shutdown** policy (`muse_charge_dark.h`, `muse_battery_policy.c`).
- **Error report after an abnormal reset**, with no logs or identifiers (`sdkconfig.defaults:34-36`),
  and **signed OTA with rollback** (`:101-115`).
- **Power-test profiles** for measuring current per state (`components/muse/muse_power_test.c`,
  `devices/sdkconfig.muse-waveshare-s3-175c-power-test`, `docs/power/`). Battery life would be
  measured, not guessed.
- **LVGL profiler split by draw-task type** (`components/muse/lvprof`). This would show where
  chat's 41 ms goes: fill vs image vs label.
- **Touch/talk latency lines**: interrupt -> read -> first flush -> frame done
  (`AGENTS.md:245-250`).

---

## 6. Ranked changes for Puffs (gain/effort, the first ones for the stale band and chat scroll)

1. **Make the stale-band tests decisive (one flash each, no code).**
   - Re-read test c with 1.4 in mind: if the 60 ms redraw clears the band, a write was lost or
     overwritten (it was not a tear). If it does not clear, the panel refuses that window.
   - Then, in order:
     - (a) `PUFFS_LCD_PCLK_MHZ=40` (Waveshare's and Meta's 1.75C clock; wire time goes from
       ~11 to ~22 ms a full frame but stays hidden behind 41 ms of render);
     - (b) test 2 (`PUFFS_LAST_WINDOW_PAST_EDGE`, already built);
     - (c) a ROTATION_0 build (Meta's configuration);
     - (d) one probe photo, to settle the gap 8 vs 6 disagreement.

   GUESSED gain: finds the cause. Effort: low. Rung: do it once.

2. **Serialize every panel command with the strip stream, and never send one while a strip is in
   flight.** This is Meta's `muse_lcd_bands_run` and `wire_idle` (`muse_lcd_bands.c:165-176,771,865-881`).
   - Ours: route brightness, IDM on/off, DISPOFF/SLPIN and the margin writes
     (`main.c:254-307`; `board.c:101-143,447-462`) through one job that runs in the LVGL task
     after `wait_for_flushing` (or after the last strip's done), never straight from main.
   - Add a short settle after mode commands, as Meta's 120 ms after sleep.

   GUESSED: removes the one class of event our own log has tied to a stale bottom band
   (`board.c:137-139`) and the bus-lock hang Meta saw. Effort: low-medium. Rung: do it once.

3. **Render in panel byte order** (`LV_COLOR_FORMAT_RGB565_SWAPPED`, as `muse_lcd_bands.c:859`).
   - MEASURED (ours, `RESULTS.md:151`): the swap is 4.6 ms a full screen, about 10% of the LVGL
     task.
   - Needs: the swapped blender compiled in on 9.4 (a compile definition, see section 2); a
     swapped twin of `puffs_blend` hooks (`lv_draw_sw_blend_to_rgb565_swapped.c:90-166`); and our
     byte readers updated (fbtrace, margin copies, snapshot/screenshot).

   Expected gain: up to ~4 ms a chat frame (41 -> ~37). Effort: medium. Rung: do less.

4. **Free internal RAM, then spend it on taller internal strips.**
   - MEASURED (ours): 48 lines gave 37 ms vs 41 at 36 lines (`MAINTENANCE.md:157`). 36 -> 48
     lines needs about 22 KB.
   - Candidates from Meta:
     - I2S DMA 3 x 160 (`board_waveshare_s3_175c.c:261-269`; GUESSED ~7 KB);
     - `SPI_FLASH_SUPPORT_MXIC_OPI_CHIP=n` (IRAM);
     - `MBEDTLS_HARDWARE_AES=n` (DMA RAM spikes);
     - a linker fragment moving UI statics to PSRAM (`components/muse/linker.lf`);
     - Wi-Fi static TX 10 -> 8.
   - Keep the 15 KB internal floor rule.

   Expected gain: ~4 ms a frame. Effort: low-medium. Rung: more hardware.

5. **Move LVGL (and the SPI bus init) to core 1, away from Wi-Fi and lwIP**, by initialising the
   display from a task pinned to core 1 so the SPI ISR lands there (`muse_lcd_bands.h:37-45`;
   `esp32/main/muse_glue.c:1004`). This also removes the reason for our core-0 pin
   (`main.c:427-430`). GUESSED: steadier frame times under network load; unknown on idle chat.
   Effort: low-medium. Rung: more hardware.

6. **Bounded flush wait plus redraw-all on a lost strip.** Use `lv_display_set_flush_wait_cb`
   with a semaphore given from the done ISR, ending with `portYIELD_FROM_ISR`
   (`muse_lcd_bands.c:156-162,322-388`). This replaces flushwatch's notify-after-500 ms
   (`flushwatch.c:38-47`), which the adapter does not wait on in mode NONE. GUESSED: robustness,
   and small CPU savings when render is faster than the wire. Effort: low. Rung: do it once.

7. **Tall PSRAM bands with a copy task** (rewrite the design in our own code; do not copy Meta's source or assets into this repo).
   - 4 bands instead of 13 a frame; frees ~52 KB internal (2 x 7.5 KB chunks instead of 67 KB).
   - Our 69 ms PSRAM result used the SPI driver's per-flush bounce, not this design (1.2).

   GUESSED: could beat 41 ms if per-strip overhead outweighs PSRAM render cost. Measure with a
   quick spike first. Effort: high. Rung: faster code.

8. **Two draw units, retried only after 5 and 7**, with internal (not PSRAM) draw-thread stacks
   and the glyph lock measured. GUESSED. Effort: low once the rest is in. Rung: more hardware.

9. **Keep TE pacing off while rotated** (`board_m5stack_stopwatch.c:1062-1072`). If tearing ever
   matters under MV, model the scan along LVGL x, not y. Effort: none now. Rung: do less.

10. **Wake word, if it returns:** use only the microWakeWord path (Meta: 2.5 ms per 30 ms, 14 KB
    internal, ~160 KB PSRAM, `components/muse_wakeword/README.md`) instead of WakeNet (ours
    812 KB PSRAM, 27 KB internal). Effort: medium. Rung: faster code.
