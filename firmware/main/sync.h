// Wi-Fi + a tiny HTTP API that the Mac companion uses to collect recordings.
//
//   GET    /api/status          battery, card space, files waiting
//   GET    /api/files           JSON list of finished recordings
//   GET    /api/files/<name>    download one WAV
//   DELETE /api/files/<name>    delete it (after the Mac saved it)
//   POST   /api/time?epoch=N    set the clock (UTC seconds)
//   POST   /api/sync?state=begin|end   shows the "thinking" face
//
// Every request must carry the header  X-Puffs-Token: <CONFIG_PUFFS_SYNC_TOKEN>.
// The device is reachable as http://puffs.local on your home network.
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_http_client.h"

esp_err_t sync_init(void);       // one-time Wi-Fi/mDNS setup (radio stays off)
void sync_enable(bool on);       // turn Wi-Fi + server on/off
bool sync_connected(void);
bool sync_enabled(void);   // Wi-Fi switched on (may still be joining)
bool sync_away(void);      // joined to the away network (phone hotspot), not home Wi-Fi
const char *sync_bridge_url(void);   // the Mac bridge address for the network we're on
// Call before every request to the bridge (again before each reopen): at home it
// adds the X-Puffs-Token header; on the away network, an X-Puffs-Auth signature
// (one-time, so it must be redone per request). url = the full request URL.
void sync_http_auth(esp_http_client_handle_t c, esp_http_client_method_t m, const char *url);
// Lets a bridge request use https (the away address): attaches the CA bundle.
void sync_http_tls(esp_http_client_config_t *cfg);
int sync_rssi(void);   // dBm of the access point, 0 when not connected
