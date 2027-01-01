idf_component_register(
    SRCS
        "main.c"
        "now.c" "gallery_talk.c" "gallery_talk_logic.c" "now_logic.c" "now_pic.c" "now_scroll.c" "now_bars.c" "alerts_clear_logic.c" "face_show_logic.c" "ui_press.c" "ui_grow.c" "ui_grow_logic.c" "ui_status.c" "ui_status_logic.c" "status_bubble.c" "speaker_tiles.c" "status_bubble_logic.c" "ui_card.c" "ui_card_fmt.c" "cam_alert.c" "camplay.c" "camplay_logic.c" "bigbuf.c" "bigbuf_logic.c" "arena.c" "arena_logic.c" "mem_note.c" "ptt_rec.c" "cam_alert_logic.c" "cameras_app.c" "icons_z.c" "icons_inflate.c" "gallery.c" "gallery_menu.c" "gallery_logic.c" "vnotes.c" "vnotes_app.c" "vnotes_logic.c" "note_icons.c" "inter_semibold_62_clock.c" "inter_semibold_150_vol.c" "inter_semibold_85_clock.c" "drawer_edit_logic.c" "guide_qr.c" "pals_logic.c" "fbtrace.c" "margin.c" "haptic.c" "haptic_logic.c" "haptic_bus_logic.c" "haptic_event.c" "haptic_lab.c" "haptic_lab_logic.c" "icon_haptics.c" "drag_logic.c" "lockwatch.c" "lv_mask_keep.c" "flushwatch.c" "layer_fail_logic.c" "freeze_snap.c" "freeze_snap_logic.c" "batlog_tail_logic.c" "ui_touch_tick.c"
        "ui_drag.c" "ui_pager.c" "ui_carousel.c" "ui_sheet_pull.c" "ui_fps.c" "ui_meas.c" "core_load.c" "core_load_logic.c" "touch_note.c" "touch_note_logic.c" "force_app.c" "press_force.c" "push_motion.c" "touch_sig.c" "touch_sig_logic.c" "music_ask_card.c" "music_ask_logic.c" "sonos_word.c" "ui_motion.c" "plug_logic.c" "wifi_weak_logic.c" "dot_nap_logic.c" "ota_retry_logic.c" "batlog_push_logic.c" "screen_pass.c" "owner_guard.c" "upload_guard_logic.c" "use_log.c" "bright_learn.c" "iram_logic.c" "iram_trip.c" "chores.c" "mycal.c" "mycal_logic.c" "notice_logic.c" "ready_place.c" "ready_logic.c" "rest_level.c" "first_room.c" "first_logic.c" "remind.c" "remind_logic.c" "heap_rec.c" "mapbox.c" "maps_logic.c" "png_rows.c" "png_rows_logic.c" "call_mem.c" "call_mem_line.c" "jpeg_mem.c" "perf.c" "perf_logic.c" "glyph_cache.c" "glyph_cache_logic.c" "translate_fast.c" "ui_cache.c" "ui_backdrop.c" "ui_drain.c" "mem_rescue.c" "mem_rescue_logic.c" "psram_top.c" "psram_top_logic.c" "psram_top_take.c" "ui_shot.c" "ui_slide.c" "live_allow.c" "month_count.c" "month_logic.c" "cam_own.c" "cam_own_logic.c"
        "lv_mem_psram.c"
        "board.c"
        "power.cpp"
        "wallclock.c"
        "buttons.c" "hw_volume.c" "hw_volume_logic.c"
        "storage.c"
        "wav.c"
        "audio.c" "audio_logic.c" "chime_gap_logic.c"
        "icon_bell.c" "bell_anim.c" "micro_anim.c" "ui_micro.c"
        "avatar.c"
        # the drawer's 8 icons and the z's: icons_z.c (tools/deflate_icons.py); their makers' app_icons.c, icon_music.c,
        # icon_cameras.c, icon_guide.c, icon_gallery.c, icon_notes.c are its sources, not built (27 Dec)
        "vplay.c" "h264_still.c" "nest_logic.c" "nest.c" "nest_rtc.c"
        "selftest.c"
        "sync.c" "again.c" "again_logic.c" "bridge_addr_logic.c" "wifi_roam_logic.c" "face_watch_logic.c" "calm_call_logic.c" "sheet_split_logic.c" "ota.c" "ota_guard_logic.c" "ota_inuse_logic.c" "ota_space_logic.c" "ble.c" "ble_logic.c"
        "seal.c"
        "talk.c" "talk_home_logic.c" "live_logic.c" "place_after_logic.c" "live_gate_logic.c" "live.c" "live_rtc.c" "talk_hold_logic.c" "talk_link.c" "live_kit.c" "live_kit_logic.c" "live_tools.c" "live_tools_logic.c" "forecast_logic.c" "mailcal.c" "mailcal_logic.c" "house_notes.c" "house_notes_logic.c" "mynotes.c" "mynotes_logic.c" "remember_logic.c" "notes_add_logic.c" "notes_edit_logic.c" "earlier_talk.c" "earlier_logic.c" "live_app.c" "live_chat.c" "draw.c" "draw_logic.c" "draw_anim.c" "gif_logic.c" "clip8_logic.c" "clip8.c" "draw_wait.c" "draw_wait_logic.c"
        "voices.c" "voice_clip.c"
        "watch.c" "music.c" "music_logic.c" "sonos_parse.c" "sonos_direct.c" "sonos_test.c" "sonos_rooms_logic.c" "recents_logic.c" "wishes_logic.c" "music_log.c" "sonos_find.c" "sonos_find_logic.c" "weather_card.c" "place_card.c" "place_logic.c" "event_logic.c" "inter_bold_26.c" "inter_regular_19.c" "chat_fmt_logic.c" "weather_turn_logic.c" "inter_regular_80_num.c"
        "mww.cc"
        "mac_status.c" "status_text.c"
        "sprites.c"
        "sprites_lend.c"
        "nav.c" "voicechat.c" "voicechat_logic.c" "voicechat_pal.c" "voicechat_face.c" "home_mic.c" "home_picker.c" "home_picker_logic.c" "home_drawing.c" "home_drawing_logic.c" "home_mic_logic.c" "panel_logic.c" "ui_glass_logic.c" "home_tiles.c" "ui_frost.c" "ui_frost_logic.c" "vc_icons.c" "ui_arcbar.c" "ui_arcbar_logic.c" "place_qr.c" "saved_tick.c" "saved_tick_logic.c"
        "oswald_180_clock.c" "inter_semibold_29.c" "inter_semibold_21.c" "inter_medium_22.c" "oswald_74_time.c" "oswald_54_time.c" "oswald_38_time.c" "oswald_58_time.c" "inter_semibold_27.c"
        "gesture_physics.c"
        "motion.c" "motion_carry_logic.c"
        "wake.c"
        "pwrsleep.c"
        "inter_bold_28.c"
        "inter_semibold_22.c"
        "test.c"
        "inter_regular_22.c"
        "inter_regular_26.c"
        "inter_regular_28.c" "inter_regular_23.c" "inter_regular_21.c" "inter_regular_15.c" "inter_semibold_15.c" "inter_regular_17.c" "inter_semibold_17.c"
        "inter_semibold_16.c"
        "inter_semibold_20.c"
        "inter_semibold_26.c" "inter_semibold_24.c"
        "montserrat_48_cut.c" "montserrat_36_cut.c" "montserrat_28_cut.c" "montserrat_22_cut.c" "montserrat_16_cut.c"
    INCLUDE_DIRS "."
    LDFRAGMENTS "extram.lf"
    REQUIRES
        esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_sdmmc esp_timer nvs_flash fatfs vfs
        esp_wifi esp_netif esp_event esp_http_server esp_http_client esp-tls json mbedtls app_update
        XPowersLib bt   # bt: Bluetooth LE nudges (docs/BLE.md); builds nothing unless config/ble.cfg turns it on
    PRIV_REQUIRES espcoredump esp_peer esp_audio_codec esp-sr esp_h264 esp_new_jpeg esp-tflite-micro microfrontend   # esp_new_jpeg 1.0.2: already in dependencies.lock (via esp-dl), no new download
)
# psram_top.c finds PSRAM's heap (heap_private.h, in the heap component's own folder)
idf_component_get_property(heap_dir heap COMPONENT_DIR)
set_source_files_properties("psram_top.c" PROPERTIES INCLUDE_DIRECTORIES "${heap_dir}" COMPILE_DEFINITIONS MULTI_HEAP_FREERTOS)   # as the heap itself is built
# the symbols of LVGL's Montserrat 28, 22 and 16 (tools/cut_montserrat.py): lvgl.h declares them, as it did LVGL's own
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    "LV_FONT_CUSTOM_DECLARE=LV_FONT_DECLARE(lv_font_montserrat_28) LV_FONT_DECLARE(lv_font_montserrat_22) LV_FONT_DECLARE(lv_font_montserrat_16)")
# The program is copied into slow memory at every start (XIP), so its size is memory gone for good: 28 to 30 Dec it grew by
# 0.5 MB. What only talks to the network, reads answers or keeps lists is built small (-Os); what draws, sounds, touches,
# plays video or carries a talk's sound stays built fast (-O2). (Cut-off texts are meant there: -Os warns about more of them.)
set_source_files_properties(
    "main.c" "power.cpp" "sync.c" "nest.c" "nest_logic.c" "selftest.c" "seal.c"
    "ota.c" "storage.c" "mac_status.c" "voices.c" "voice_clip.c" "live_kit.c" "live_kit_logic.c" "live_tools.c" "place_after_logic.c"
    "live_tools_logic.c" "forecast_logic.c" "mailcal.c" "mailcal_logic.c" "house_notes.c" "house_notes_logic.c" "mynotes.c"
    "mynotes_logic.c" "chores.c" "mycal.c" "mycal_logic.c" "notice_logic.c" "ready_place.c" "ready_logic.c" "remember_logic.c" "notes_add_logic.c" "notes_edit_logic.c" "earlier_talk.c" "earlier_logic.c" "wishes_logic.c" "recents_logic.c" "event_logic.c" "month_count.c" "month_logic.c" "cam_own.c" "cam_own_logic.c"
    "place_logic.c" "mapbox.c" "maps_logic.c" "music_logic.c" "music_log.c" "sonos_parse.c" "sonos_direct.c"
    "sonos_rooms_logic.c" "sonos_find.c" "sonos_find_logic.c" "sonos_test.c" "wifi_roam_logic.c" "talk_link.c" "draw_logic.c"
    PROPERTIES COMPILE_OPTIONS "-Os;-Wno-format-truncation")
# board.c catches the display's panel IO handle (for the CO5300 Idle mode).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_lcd_new_panel_io_spi")
# board.c also moves LVGL's draw buffers from PSRAM to internal RAM (faster drawing).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_lv_adapter_register_display")
# lockwatch.c notes who holds the display lock (freeze restarts on battery, 13 Dec).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=bsp_display_lock" "-Wl,--wrap=bsp_display_unlock")
# lv_mask_keep.c: the circle cache is never wiped at a refresh's end.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=lv_draw_sw_mask_cleanup" "-Wl,-u,__wrap_lv_draw_sw_mask_cleanup")   # -u: nothing else in main pulls the file in
# flushwatch.c watches the display's sending: failed writes, a lost "sent", layers without memory.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_lcd_panel_draw_bitmap" "-Wl,--wrap=esp_lcd_panel_io_tx_param" "-Wl,--wrap=esp_lcd_panel_io_register_event_callbacks" "-Wl,--wrap=lv_draw_layer_alloc_buf" "-Wl,--wrap=lv_draw_sw_rgb565_swap")
# call_mem.c notes the order of PSRAM's takes and frees through a talk (31 Dec). 0: none of it is built.
set(PUFFS_HEAP_REC 1)
target_compile_definitions(${COMPONENT_LIB} PRIVATE CALL_MEM_REC=${PUFFS_HEAP_REC})
if(PUFFS_HEAP_REC)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=multi_heap_malloc" "-Wl,--wrap=multi_heap_aligned_alloc_offs" "-Wl,--wrap=multi_heap_realloc" "-Wl,--wrap=multi_heap_free")
endif()
# board.c also mounts the microSD card at 40 MHz instead of 20.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_vfs_fat_sdmmc_mount")
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_tls_get_client_session")   # live.c: were the secrets kept?
# the address clash check, left out of a move within home (sync.c, 31 Dec)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=acd_start")
# the speaker channel's empty-buffer callback, hooked as the board package enables it (audio.c, chime gaps 27 Dec)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=i2s_channel_enable")
# the touch chip's spare byte and how many fingers, seen as the driver reads them (touch_note.c)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_lcd_panel_io_rx_param")

# jpeg_mem.c: the JPEG library's tables internal only while there's room, PSRAM otherwise (22 Dec, internal RAM at 6 KB)
foreach(f jpeg_calloc_inner jpeg_calloc_align_inner jpeg_calloc jpeg_calloc_align jpeg_free jpeg_free_align)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${f}")
endforeach()
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u __wrap_jpeg_calloc_inner")
# lv_mem_psram.c is only reached from LVGL's library: pull it in explicitly
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")
# wake.c sends the speech library's setup allocations to PSRAM (Hey Muse builds only).
if(CONFIG_PUFFS_WAKE_WORD)
    foreach(f heap_caps_malloc heap_caps_calloc heap_caps_aligned_alloc heap_caps_aligned_calloc malloc calloc)
        target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${f}")
    endforeach()
endif()
# every built-in-format font's letters come through glyph_cache.c (kept unpacked)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=lv_font_get_bitmap_fmt_txt")
# a translate change moves its object at once instead of costing a layout pass (translate_fast.c)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=lv_obj_set_style_translate_x" "-Wl,--wrap=lv_obj_set_style_translate_y")
# measurement builds count layout passes (perf.c wraps lv_obj_update_layout)
if(CONFIG_PUFFS_PERF_SERIAL)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=lv_obj_update_layout")
endif()
