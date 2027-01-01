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
#include "esp_http_server.h"

esp_err_t sync_init(void);       // one-time Wi-Fi/mDNS setup (radio stays off)
void sync_enable(bool on);       // turn Wi-Fi + server on/off
bool sync_connected(void);
bool sync_face_upload(void);      // a face's files are on their way in, or just were
void sync_shot_wanted(long id, const char *screen);  // mac_status.c: the bridge asked for a screenshot of a screen (sent to it, once per id)
const char *sync_home_key(void);   // 64 hex characters from the sync token, or NULL without a real one
bool sync_enabled(void);   // Wi-Fi switched on (may still be joining)
bool sync_away(void);      // joined to the away network (phone hotspot), not home Wi-Fi
const char *sync_bridge_url(void);   // the Mac bridge address for the network we're on
// Talking to the bridge. At home a request carries the X-Puffs-Token header and
// nothing else changes. On the away network it's signed (X-Puffs-Auth, single
// use) and every body, both ways, is sealed with the away key (seal.h): the home
// token is never sent there, and nothing is sent at all if the away settings
// are incomplete.
//
//   sync_seal_t *seal = NULL;
//   sync_http_auth(c, method, url, has_body, &seal);   // before EVERY open, also a retry
//   open with sync_http_len(seal, n) as the length; send with sync_http_write
//   (or sync_http_record for a streamed upload); read with sync_http_read
//   sync_http_done(&seal);
//
// seal stays NULL at home, and every call accepts NULL and then does the plain thing.
typedef struct sync_seal sync_seal_t;
void sync_http_auth(esp_http_client_handle_t c, esp_http_client_method_t m, const char *url,
                    bool body, sync_seal_t **seal);
// Length on the wire of one sync_http_write of n bytes (n itself at home).
int sync_http_len(sync_seal_t *seal, int n);
// Sends n bytes of body; last = nothing follows. False if the connection broke.
bool sync_http_write(esp_http_client_handle_t c, sync_seal_t *seal, const void *data, int n, bool last);
// For a streamed upload: seals up to 4096 bytes and gives back the record to
// send (valid until the next call). 0 on error. Only when seal isn't NULL.
int sync_http_record(sync_seal_t *seal, const void *data, int n, bool last, const uint8_t **out);
// Like esp_http_client_read: bytes read, 0 at the end, below 0 on failure. Away,
// that is the opened answer; a forged or cut-short answer gives -1 from then on.
int sync_http_read(esp_http_client_handle_t c, sync_seal_t *seal, char *buf, int len);
// After reading: true at home; away, only if the whole answer arrived intact.
bool sync_http_complete(sync_seal_t *seal);
void sync_http_done(sync_seal_t **seal);
// Lets a bridge request use https (the away address): attaches the CA bundle.
void sync_http_tls(esp_http_client_config_t *cfg);
bool sync_authorized_signed_only(httpd_req_t *req);   // signed by the Mac, never the plain token (sends the 401 itself when not)
int sync_rssi(void);
char sync_ap(void);                                // the access point it is on, by its letter in the log; '-': none
void sync_talk_first(void);   // the live task, as a call starts: a look for a better access point is dropped, none starts until it's over
void sync_talk_on(bool on);   // a talk is on: a lost join is looked for on home's channels first, and no Wi-Fi mark changes on the screen
// several times a second in a talk that is up (talk_hold_logic.h): the look for a better access point, and the move to it
void sync_talk_tick(int rssi, int64_t sound_ms, bool carried, bool hold, bool began, bool speaking);
bool sync_practice_drop(int ms);   // callsim: Wi-Fi really off for so long, then joined again. false: not on home's Wi-Fi
int64_t sync_lost_at(void);   // ms since boot when Wi-Fi was last lost, a move to another access point too; 0: not since it started
bool sync_moving(void);       // between two access points (a move begun before the press): the call waits for it
// The weakest signal since sync_rssi_min_begin (0: none read; sync_rssi and the 5 s roam tick read it): a call's
void sync_rssi_min_begin(void);
int sync_rssi_min(void);
// A look as soon as nothing's busy, whatever the gaps (after a call nobody heard on a weak signal: ROAM_LOOK_UNHEARD)
void sync_look_soon(int kind);
void sync_bridge_checkin(bool ok);   // mac_status: a check-in's result (keeps or drops the Mac's address)
const char *sync_bridge_url_call(int *way);   // a talk's address for the Mac, 1.5 s at most (bridge_way_t; BA_NONE: not found, the name)
void sync_bridge_forget(void);       // a request to the Mac failed: its name is looked up again   // dBm of the access point, 0 when not connected
#include <stdint.h>
uint32_t sync_screen_crc(void (*row)(const uint8_t *px, int y, int bytes), int *w, int *h);   // perf runs: a checksum of the screen
