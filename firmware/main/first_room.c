#include "first_room.h"
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "nvs.h"
#include "first_logic.h"
#include "music.h"
#include "pwrsleep.h"
#include "use_log.h"

#define KEY     "first_room"
#define WAIT_MS 3000
static EXT_RAM_BSS_ATTR char s_name[FR_NAME_MAX + 1];   // s_mux, with s_how and s_asked going up
static const char *s_how = "";
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static atomic_uint s_asked = 1, s_kept = 1, s_failed;   // changes so far: made, written, not taken by flash
static atomic_bool s_known, s_set, s_never, s_queued;   // s_set: one was set since the start, so no load brings the old one back
static atomic_int s_fails;
static atomic_llong s_next;                             // no try before

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

void first_room_load(void)
{
    nvs_handle_t h;
    char v[FR_NAME_MAX + 1] = "";
    size_t l = sizeof(v);
    esp_err_t e = nvs_open("puffs", NVS_READONLY, &h);
    if (e == ESP_OK) {
        e = nvs_get_str(h, KEY, v, &l);
        nvs_close(h);
    }
    if (e != ESP_OK || (*v && !fr_name_ok(v))) v[0] = 0;
    portENTER_CRITICAL(&s_mux);
    const bool late = s_set;
    if (!late) strcpy(s_name, v);
    portEXIT_CRITICAL(&s_mux);
    if (late) return;
    s_never = e == ESP_ERR_NVS_NOT_FOUND;
    s_known = e == ESP_OK || s_never;
    if (s_known) use_log("music: first room: loaded from Puffs: %s", *v ? "yes" : "none");
    else use_log("music: first room: not readable (%d), none till it is set again", (int)e);
}
bool first_room_get(char *out, size_t n)
{
    char v[sizeof(s_name)];
    portENTER_CRITICAL(&s_mux);
    memcpy(v, s_name, sizeof(v));
    portEXIT_CRITICAL(&s_mux);
    snprintf(out, n, "%s", v);
    return s_known;
}
unsigned first_room_change(void) { return s_asked; }
bool first_room_never(void) { return s_never; }
bool first_room_saved(void) { return s_kept == s_asked; }

first_room_t first_room_set(const char *name, const char *how, int wait_ms)
{
    if (*name && !fr_name_ok(name)) return FIRST_NO_SUCH;
    portENTER_CRITICAL(&s_mux);
    const bool same = s_known && !s_never && s_kept == s_asked && !strcmp(s_name, name);   // (not kept yet: written again)
    if (!same) {
        strcpy(s_name, name);
        s_how = how;
        s_set = s_known = true;
        s_never = false;
        s_next = 0;
        s_asked++;
    }
    const unsigned mine = s_asked;
    portEXIT_CRITICAL(&s_mux);
    if (same) return FIRST_KEPT;
    pwrsleep_light_poke();                              // the main loop has it kept
    for (const int64_t end = now_ms() + wait_ms;; vTaskDelay(pdMS_TO_TICKS(50))) {
        if ((int)(s_kept - mine) >= 0) return FIRST_KEPT;
        if ((int)(s_failed - mine) >= 0) return FIRST_NOT_KEPT;
        if (now_ms() >= end) return FIRST_LATER;
    }
}
first_room_t first_room_pick(const char *said, const char *how, char *names, size_t n)
{
    char room[FR_NAME_MAX + 1];
    if (!music_room_names(names, n, WAIT_MS)) return FIRST_NO_ROOMS;
    return fr_find(names, said, room, sizeof(room)) ? first_room_set(room, how, WAIT_MS) : FIRST_NO_SUCH;
}

bool first_room_due(void) { return s_kept != s_asked && !s_queued && now_ms() >= s_next; }
static void save(void *arg)   // LVGL's own task (an internal stack), as rest_level.c's
{
    (void)arg;
    char v[sizeof(s_name)];
    portENTER_CRITICAL(&s_mux);
    memcpy(v, s_name, sizeof(v));
    const char *how = s_how;
    const unsigned upto = s_asked;
    portEXIT_CRITICAL(&s_mux);
    nvs_handle_t h;
    esp_err_t e = nvs_open("puffs", NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = nvs_set_str(h, KEY, v);                     // ("" too: none, unlike never set)
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    if (e == ESP_OK) {
        s_fails = 0;
        s_kept = upto;
        use_log("music: first room: %s (%s), kept", *v ? "set on Puffs" : "none any more", how);
    } else {
        const int ms = fr_retry_ms(++s_fails);
        portENTER_CRITICAL(&s_mux);
        if (upto == s_asked) s_next = now_ms() + ms;    // (set again meanwhile: at once)
        portEXIT_CRITICAL(&s_mux);
        s_failed = upto;
        use_log("music: first room: not kept (%d), tried again in %d s", (int)e, ms / 1000);
    }
    s_queued = false;
}
void first_room_save(void)
{
    if (!first_room_due()) return;
    s_queued = true;
    if (lv_async_call(save, NULL) != LV_RESULT_OK) s_queued = false;   // (no room: the next pass)
}

const char *first_room_cmd(const char *what, bool *kept)
{
    char names[FR_NAMES_MAX];
    const first_room_t r = !strcmp(what, "none") ? first_room_set("", "by remote", WAIT_MS) : first_room_pick(what, "by remote", names, sizeof(names));
    *kept = r != FIRST_NOT_KEPT;
    const char *no = r == FIRST_NO_ROOMS ? "no rooms known yet, try again" : r == FIRST_NO_SUCH ? "no such room" : NULL;
    use_log("remote: " FIRST_ROOM_CMD "...%s%s", no ? " refused: " : "", no ? no : "");
    return no;
}
void first_room_tool(const char *action, const char *room, char *text, size_t n)
{
    char names[FR_NAMES_MAX] = "", now[FR_NAME_MAX + 1], there[FR_NAME_MAX + 1], was[FR_NAME_MAX + 1];
    if (!strcmp(action, "which")) {
        const bool known = first_room_get(now, sizeof(now));
        // (as sonos_direct.c finds it: its case alone doesn't matter)
        if (*now && music_room_names(names, sizeof(names), WAIT_MS) && !(fr_find(names, now, there, sizeof(there)) && !strcasecmp(there, now)))
            snprintf(text, n, "The first room is set to %s, but Puffs can't find that room now: it may be renamed or off. Until it's back, or another is set, music starts as if no room was set. Nothing changed.", now);
        else if (*now) snprintf(text, n, "Music starts in %s first whenever it is one of the rooms, then the others join. Nothing changed.", now);
        else snprintf(text, n, "%s Nothing changed.", known ? "No fixed room is set: music starts in all the rooms they ask for together." : "Puffs couldn't read that setting. It can be set again.");
        return;
    }
    const bool set = !strcmp(action, "set");
    if (!set && strcmp(action, "none")) { snprintf(text, n, "Nothing changed: that isn't clear. Ask what they want in one short question."); return; }
    if (set && !*room) { snprintf(text, n, "Not set, nothing changed: ask in one short question which room."); return; }
    if (!set && *room) {                                // "don't always start music in the attic": no word about the one that is set
        const bool known = first_room_get(now, sizeof(now));
        if (!known || !fr_find(now, room, there, sizeof(there))) {
            if (*now) snprintf(text, n, "Nothing changed: the room music starts in first is %s, not that one. Say so, and ask whether they want no fixed room at all.", now);
            else snprintf(text, n, "Nothing changed: %s", known ? "no fixed room is set." : "Puffs couldn't read that setting. It can be set again.");
            return;
        }
    }
    first_room_get(was, sizeof(was));
    const first_room_t r = set ? first_room_pick(room, "by voice", names, sizeof(names)) : first_room_set("", "by voice", WAIT_MS);
    if (r == FIRST_NO_ROOMS) { snprintf(text, n, "Not set, nothing changed: Puffs hasn't found the Sonos rooms yet. It works once Puffs is on the home Wi-Fi and has seen them; they can ask again in a moment."); return; }
    if (r == FIRST_NO_SUCH) {
        for (char *p = names; *p; p++) if (*p == '|') *p = ';';
        snprintf(text, n, "Not set, nothing changed: there's no one room called %.60s. The rooms are: %s. Ask which one they mean.", room, names);
        return;
    }
    first_room_get(now, sizeof(now));
    int k = set ? snprintf(text, n, "Set: whenever %s is one of the rooms, music starts there first, then the others join.", now)
                : snprintf(text, n, "Done: no fixed room any more%s%s. Music starts in all the rooms they ask for together.", *was ? "; it was " : "", was);
    if (k > 0 && (size_t)k < n)
        snprintf(text + k, n - k, "%s Nothing plays now. Say it in a few words.", r == FIRST_NOT_KEPT ? " But it couldn't be saved: Puffs tries again by itself, and a restart before that forgets it. Say that too." :
                 r == FIRST_LATER ? " It is still being saved." : "");
}
