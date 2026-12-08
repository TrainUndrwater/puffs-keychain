idf_component_register(
    SRCS
        "main.c"
        "board.c"
        "power.cpp"
        "wallclock.c"
        "buttons.c"
        "storage.c"
        "wav.c"
        "audio.c"
        "avatar.c"
        "selftest.c"
        "sync.c"
        "talk.c"
        "mac_status.c"
        "sprites.c"
        "nav.c"
        "motion.c"
        "wake.c"
        "pwrsleep.c"
        "puffs_font_bold_22.c"
    INCLUDE_DIRS "."
    REQUIRES
        esp_driver_gpio esp_driver_i2c esp_timer nvs_flash fatfs vfs
        esp_wifi esp_netif esp_event esp_http_server esp_http_client json
        XPowersLib
    PRIV_REQUIRES esp-sr
)
# board.c catches the display's panel IO handle (for the CO5300 Idle mode).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_lcd_new_panel_io_spi")
