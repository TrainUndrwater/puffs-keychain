// What the Mac is up to (milestone 5+).
//
// While on Wi-Fi, the keychain asks the Mac bridge for GET /status every
// few seconds. The bridge answers with the background jobs running on the
// Mac (started with `puffs_bridge.py run -- <command>`), and later the
// weather and the morning suggestion. Posts EV_MAC_WORKING (arg 1/0) when
// jobs start or all finish.
#pragma once
#include <stdbool.h>

void mac_status_start(void);
bool mac_working(void);
// The Mac bridge answered recently (false until it does, or without Wi-Fi).
bool mac_online(void);
int mac_status_checks(void);   // check-ins answered since boot (a waiting build in one is being fetched by then)
void mac_status_poll_soon(void);   // check in as soon as Wi-Fi is up (a Bluetooth nudge, main.c)
// The bridge hasn't answered /status 3 times in a row (Wi-Fi up): the Mac is asleep, closed or off.
bool mac_known_offline(void);
void mac_call_unreached(void);   // live.c: a call's Mac didn't answer; known offline until /status answers
// One quick GET /status now: true if the bridge answers within timeout_ms.
bool mac_probe(int timeout_ms);
// Name of the first running job, for the status line. Empty if none.
const char *mac_task_name(void);
int mac_task_count(void);
// "rain", "snow", "sun", "cloud", "storm", "fog" or "" if unknown.
const char *mac_weather_kind(void);
// Short line like "48°F, light rain". Empty if unknown.
const char *mac_weather_text(void);
// A live GPT call may be about a camera video (the Mac says so in /status; what it last said is kept, live_allow.h).
bool mac_live_video(void);
// ...or about any other alert, which can hold mail.
bool mac_live_alerts(void);
// Today's suggestion from your morning update. Empty if none.
const char *mac_suggestion(void);
// "Done: <job>" for the last Mac job that finished (EV_MAC_DONE).
const char *mac_done_text(void);
