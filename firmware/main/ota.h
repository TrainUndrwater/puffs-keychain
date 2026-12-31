// Flashing over Wi-Fi (19 Dec): the bridge on the Mac holds a new build and offers it in
// the /status check-in; the keychain fetches it, writes it to the spare app slot and restarts into it. A build that doesn't stay up and
// reach the Wi-Fi is rolled back by the bootloader on the next restart. USB flashing still works.
#pragma once
#include "esp_http_server.h"

void ota_boot_check(void);                       // once at boot: marks a new build good once it's healthy
void ota_offer(long size, const char *sha256_hex, bool now); // mac_status: the bridge holds a new build; fetch it (NULL: none
                                                 // offered). now: the owner said push (tools/puffs_ota.py --now)
void ota_poll(void);                              // mac_status after each check-in: a pending report goes out
bool ota_settling(void);                          // a new build being checked, or a report waiting: mac_status doesn't hold
bool ota_pulling(void);                           // a build is coming in over Wi-Fi: main keeps Wi-Fi up
void ota_room_wait(void);                         // the watch worker, before an alert's picture: up to 5 s for an install to give its buffers back
bool ota_take_close(void);                        // main's loop: an install wants the room the open app holds (resting)
bool ota_close_any(void);                         // ...an install taken (27 Dec): closed awake too (never in a talk)
void ota_close_done(bool closed);                 // ...main closed it (nav_close_extras), or not: in use again
bool ota_restart_wanted(void);                    // main's loop: write battery.log, then esp_restart()
esp_err_t ota_get_handler(httpd_req_t *req);     // GET /api/ota: what runs now, and its state
