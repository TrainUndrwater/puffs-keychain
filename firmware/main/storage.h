// microSD card: mounting, folders, file names.
//
// Layout on the card:
//   /sdcard/puffs/inbox/20261208T171503Z_note.wav    finished, waiting for sync
//   /sdcard/puffs/inbox/20261208T171503Z_note.wav.part  still being written
//
// The Mac companion only collects *.wav (never *.part), then deletes them.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

#define STORAGE_ROOT   "/sdcard"
#define STORAGE_INBOX  "/sdcard/puffs/inbox"

esp_err_t storage_init(void);
bool storage_ready(void);
uint64_t storage_free_bytes(void);
uint64_t storage_total_bytes(void);
// Builds "<inbox>/<stamp>_<kind>.wav". kind is "note" or "amb".
void storage_new_name(char *out, size_t len, const char *kind);
// the recordings waiting for the Mac, at most STORAGE_INBOX_COUNT_MAX (23 Dec: 3,766 old clips made counting them at boot
// take longer than the freeze check allows; past the cap it stops looking: "500+")
#define STORAGE_INBOX_COUNT_MAX 500
int storage_count_inbox(void);
// One line in /sdcard/puffs/events.log (boots, failed recordings, power):
// evidence for what happened while no logger was attached.
void storage_event(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
// adds text to /sdcard/puffs/<name> (kept under 512 KB: one old copy as <name>.old)
void storage_append(const char *name, const char *text);
// storage_event and storage_append queue their text; a writer task puts it on the card (never the caller: 23 Dec).
// storage_drain waits up to ms for the queue to empty (before a restart, power off or deep sleep).
bool storage_drain(int ms);
uint32_t storage_dropped(void);   // lines lost to a full queue since boot
void storage_events_tail(int n);
// every events.old/events.log line holding `what` onto serial (at most max, the latest)
void storage_events_grep(const char *what, int max);
