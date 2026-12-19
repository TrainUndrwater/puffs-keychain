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
int storage_count_inbox(void);
// One line in /sdcard/puffs/events.log (boots, failed recordings, power):
// evidence for what happened while no logger was attached.
void storage_event(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
// adds text to /sdcard/puffs/<name> (kept under 512 KB: one old copy as <name>.old)
void storage_append(const char *name, const char *text);
void storage_events_tail(int n);
// every events.old/events.log line holding `what` onto serial (at most max, the latest)
void storage_events_grep(const char *what, int max);
