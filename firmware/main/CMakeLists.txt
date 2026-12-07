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
    INCLUDE_DIRS "."
    REQUIRES
        esp_driver_gpio esp_driver_i2c esp_timer nvs_flash fatfs vfs
        esp_wifi esp_netif esp_event esp_http_server json
        XPowersLib
)
