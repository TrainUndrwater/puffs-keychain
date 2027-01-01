// remind.h. The rules are in remind_logic.c. s_lock is never taken with watch.c's own lock held, only the other way round
#include "remind.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "app.h"
#include "audio.h"
#include "bsp/esp-bsp.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "haptic.h"
#include "live.h"
#include "live_tools_logic.h"
#include "nav.h"
#include "now.h"
#include "ota.h"
#include "remind_logic.h"
#include "sonos_parse.h"
#include "sonos_test.h"
#include "storage.h"
#include "talk.h"
#include "use_log.h"
#include "watch.h"

#define DIR      STORAGE_ROOT "/puffs"
#define PATH     DIR "/reminders.txt"
#define PART     DIR "/reminders.new"
#define STILL_MS 3000              // the card is written between two touches: this long is waited for one to end
#define AGAIN_S  30                // the file didn't take it after three tries: then this often
#define ASKED_S  60                // "when?" was asked: a bare "at 5" answers it
#define OPEN_S   5                 // Now opens over home within this, once the screen is up

static EXT_RAM_BSS_ATTR rl_item_t s_it[RL_MAX];   // s_lock
static EXT_RAM_BSS_ATTR char s_want[RL_TEXT_MAX + 1];   // what "when?" was asked about; the tools' task only
static char s_want_act;
static int64_t s_want_at;
static int s_n;
static unsigned s_ver, s_kept;     // s_lock: changes made, and those in the file
static SemaphoreHandle_t s_lock;
static atomic_uint_least32_t s_next;   // the next one due; 0: none
static atomic_bool s_work;         // the tick has more to do than wait for that
// the main loop's
static int64_t s_job_at, s_held_at, s_open_until, s_felt_at = -1, s_put_at;
static int s_tries;
static int64_t s_base;             // s_lock: when Puffs started, by the clock
static const char *s_held;

static int64_t up_s(void) { return esp_timer_get_time() / 1000000; }
static int64_t now_s(void) { return (int64_t)time(NULL); }
static void changed(void)          // s_lock held
{
    s_ver++;
    atomic_store(&s_next, (uint32_t)rl_next(s_it, s_n));
    atomic_store(&s_work, true);
}
static void cut(int i) { memmove(&s_it[i], &s_it[i + 1], (size_t)(s_n - i - 1) * sizeof(s_it[0])); s_n--; }
static void card_id(char out[24], const rl_item_t *it) { snprintf(out, 24, "rem-%lu", (unsigned long)it->id); }
bool remind_id(const char *id) { return id && !strncmp(id, "rem-", 4); }
int64_t remind_next(void) { return atomic_load(&s_next); }
void remind_cards_changed(void) { atomic_store(&s_work, true); }

static void card(const rl_item_t *it, int64_t now)   // in Alerts and Now
{
    char id[24], title[40], line[RL_TEXT_MAX + 1];
    card_id(id, it);
    rl_title(title, sizeof(title), it, now);
    rl_line(line, sizeof(line), it);
    sp_device_text(line);                                // the letters its font has
    watch_reminder(id, title, *line ? line : title, it->at);
}

// ---------------------------------------------------------------- the file
static bool still(void)            // no finger on the glass, nothing on its way
{
    for (int ms = 0; ms < STILL_MS; ms += 50) {
        if (nav_still()) return true;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return false;
}
static bool save(void)             // never on LVGL's task or the main loop. The whole list, or the file as it was
{
    if (!storage_ready() || !still()) return false;
    char *b = heap_caps_malloc(RL_FILE_MAX, MALLOC_CAP_SPIRAM);
    if (!b) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const unsigned ver = s_ver;
    const size_t n = rl_write(s_it, s_n, b, RL_FILE_MAX);
    bool ok = n > 0;
    mkdir(DIR, 0775);
    FILE *f = ok ? fopen(PART, "wb") : NULL;
    ok = f && fwrite(b, 1, n, f) == n;
    if (f && fclose(f) != 0) ok = false;
    if (f && !ok) unlink(PART);
    if (ok) {
        unlink(PATH);              // FAT's rename takes no name in use; cut off here, PART is read at the start
        ok = rename(PART, PATH) == 0;
    }
    if (ok) s_kept = ver;
    xSemaphoreGive(s_lock);
    heap_caps_free(b);
    if (!ok) use_log("reminders: the SD card didn't take the file");
    return ok;
}
static int load(const char *path, int *bad)
{
    FILE *f = fopen(path, "rb");
    char *b = f ? heap_caps_malloc(RL_FILE_MAX + 1, MALLOC_CAP_SPIRAM) : NULL;
    int n = -1;
    if (b) {
        b[fread(b, 1, RL_FILE_MAX, f)] = 0;
        n = rl_read(b, s_it, RL_MAX, bad);
    }
    if (f) fclose(f);
    heap_caps_free(b);
    return n;
}
void remind_init(void)
{
    int bad = 0;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock || !storage_ready()) return;
    int n = load(PATH, &bad);
    if (n < 0) n = load(PART, &bad);
    if (n < 0) return;
    s_n = n;
    atomic_store(&s_next, (uint32_t)rl_next(s_it, s_n));
    for (int i = 0; i < s_n; i++) if (s_it[i].shown) card(&s_it[i], now_s());   // not put away before the restart: there again, quietly
    if (n || bad) use_log("reminders: %d from the SD card, %d still to come, %d lines not read", n, rl_waiting(s_it, s_n), bad);
}
void remind_job(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = s_n - 1; i >= 0; i--) {
        char id[24];
        card_id(id, &s_it[i]);
        if (s_it[i].shown && !watch_reminder_up(id)) { cut(i); changed(); }
    }
    const bool due = s_ver != s_kept;
    xSemaphoreGive(s_lock);
    if (due && !talk_busy() && !live_busy()) save();     // (else the tick asks again)
}

static void clock_moved(int64_t now)   // put right from the internet or by the Mac: a timer set since the start runs on as long as it was to
{
    const int64_t base = now - up_s(), by = base - s_base;
    const bool knew = s_base && s_base + up_s() > RL_CLOCK_OK;
    if (s_base && llabs(by) <= 2) return;
    s_base = base;
    if (!knew || now < RL_CLOCK_OK) return;
    int k = 0;
    for (int i = 0; i < s_n; i++) {
        if (s_it[i].kind != 'T' || !s_it[i].here || s_it[i].shown) continue;
        s_it[i].at += by;
        k++;
    }
    if (k) { changed(); use_log("reminders: the clock moved by %lld s, %d with it", (long long)by, k); }
}
// ---------------------------------------------------------------- the main loop
static void go_off(int64_t now)        // s_lock held: the one due, if nothing holds it
{
    int k = -1;
    for (int i = 0; i < s_n; i++) if (!s_it[i].shown && s_it[i].at <= now && (k < 0 || s_it[i].at < s_it[k].at)) k = i;
    if (k < 0 || up_s() == s_put_at) return;             // one a second
    if (!s_held_at) s_held_at = up_s();
    const rl_due_t d = { .at = s_it[k].at, .now = now, .held_s = up_s() - s_held_at, .talk = talk_busy() || live_busy(), .rec = audio_note_active(),
                         .install = ota_pulling(), .test = sonos_test_on(), .silent = audio_incognito(), .moving = !nav_still(),
                         .since_s = s_felt_at < 0 ? -1 : up_s() - s_felt_at };
    const rl_go_t g = rl_go(&d);
    if (!g.show) {
        if (s_held != g.why) use_log("reminders: one is due, held by %s", g.why);
        s_held = g.why;
        return;
    }
    card(&s_it[k], now);
    s_it[k].shown = true;
    changed();
    s_put_at = up_s();
    use_log("reminders: one went off %lld s late (held %lld s): %s; %d still to come", (long long)(now - s_it[k].at), (long long)d.held_s, g.why, rl_waiting(s_it, s_n));
    const int64_t next = rl_next(s_it, s_n);
    if (!next || next > now) s_held_at = 0, s_held = NULL;   // (those due with it waited as long)
    if (g.wake) { app_post(EV_REMIND, 0); s_open_until = up_s() + OPEN_S; }
    if (g.sound) audio_chime(true);
    if (g.buzz) haptic_play_named("success");
    if (g.sound || g.buzz) s_felt_at = up_s();
}
static void open_now(void *arg) { (void)arg; if (watch_home_quiet()) watch_open_now(); }   // in LVGL's task: drawn from the main one it left 1.2 KB of its stack (31 Dec)
void remind_tick(void)
{
    const int64_t next = atomic_load(&s_next);
    if (!next && !atomic_load(&s_work)) return;
    const int64_t now = now_s();
    if (!s_lock || xSemaphoreTake(s_lock, 0) != pdTRUE) return;   // the file is being written: the next pass
    clock_moved(now);
    if (atomic_load(&s_next) && atomic_load(&s_next) <= now) go_off(now);
    const bool due = s_ver != s_kept;
    xSemaphoreGive(s_lock);
    if (s_open_until && up_s() > s_open_until) s_open_until = 0;
    if (s_open_until && app_screen_awake() && !talk_busy() && !live_busy() && watch_home_quiet()) {   // Now, with its card on top
        s_open_until = 0;
        bsp_display_lock(-1);
        lv_async_call(open_now, NULL);
        bsp_display_unlock();
    }
    if (!atomic_load(&s_work) || (s_job_at && up_s() < s_job_at)) return;
    atomic_store(&s_work, due || s_open_until);          // (set again by any change)
    watch_reminders_job();
    s_tries = due ? s_tries + 1 : 0;
    s_job_at = up_s() + (s_tries > 3 ? AGAIN_S : 2);
}

// ---------------------------------------------------------------- by voice
static const char NO_CARD[] = "Nothing was set: Puffs' SD card didn't take it. Say just that.";
static void why_not(rl_when_t r, bool timer, char *out, size_t n)
{
    snprintf(out, n, "%s", r == RL_NO_TIME ? timer ? "Nothing is set yet: ask for how long, in one short question." : "Nothing is set yet: ask when, in one short question." :
             r == RL_PAST ? "Nothing was set: that time is over. Say so and ask for another." :
             r == RL_FAR ? "Nothing was set: a year ahead is the most. Say just that." :
             r == RL_REPEAT ? "Nothing was set: Puffs can't repeat a reminder yet, only set one for one time. Say so and offer that." :
             "Nothing was set: that isn't a day and time. Ask when, in one short question.");
}
static void set(bool timer, const char *when, const char *text, bool alarm, char *out, size_t n)
{
    const int64_t now = now_s();
    rl_item_t x = { 0 };
    if (now < RL_CLOCK_OK) { snprintf(out, n, "Nothing was set: Puffs doesn't know the time yet, it gets it over Wi-Fi. Say just that."); return; }
    const rl_when_t r = rl_when(when, now, &x);
    rl_clean(x.text, sizeof(x.text), text);
    if (r != RL_OK) {
        if (r == RL_NO_TIME) { strcpy(s_want, x.text); s_want_act = timer ? 't' : 's'; s_want_at = up_s(); }
        why_not(r, timer, out, n);
        return;
    }
    s_want_act = 0;
    x.here = true;
    if (x.kind == 'T' && !timer) x.wall = rl_wall(x.at);
    char gone[24] = "", at[64], left[64] = "";
    bool twice = false, full = false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    clock_moved(now);              // (not followed while none waited)
    x.id = (uint32_t)now;
    for (int i = 0; i < s_n; i++) {
        twice = twice || (!s_it[i].shown && s_it[i].at == x.at && !strcmp(s_it[i].text, x.text) && rl_timer(&s_it[i]) == rl_timer(&x));
        if (s_it[i].id == x.id) { x.id++; i = -1; }
    }
    if (!twice && s_n == RL_MAX) {                       // the oldest one that already went off makes room
        int o = -1;
        for (int i = 0; i < s_n; i++) if (s_it[i].shown && (o < 0 || s_it[i].at < s_it[o].at)) o = i;
        if (o < 0) full = true;
        else { card_id(gone, &s_it[o]); cut(o); }
    }
    if (!twice && !full) { s_it[s_n++] = x; changed(); }
    xSemaphoreGive(s_lock);
    if (*gone) watch_cam_local_drop(gone);
    if (full) { snprintf(out, n, "Nothing was set: %d are waiting already, the most there can be. Say so and ask which to cancel.", RL_MAX); return; }
    if (!twice && !save()) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        for (int i = 0; i < s_n; i++) if (s_it[i].id == x.id) { cut(i); changed(); break; }
        xSemaphoreGive(s_lock);
        snprintf(out, n, "%s", NO_CARD);
        use_log("reminders: not set, not kept");
        return;
    }
    rl_say_time(at, sizeof(at), x.at, now);
    if (x.kind == 'T') rl_say_left(left, sizeof(left), x.at - now);
    snprintf(out, n, "%s: %s%s%s%s%s. Say %s back in a few words.%s%s", twice ? "That one was set already" : timer ? "The timer is set" : "The reminder is set", left, *left ? ", at " : "", at,
             *x.text ? ", for: " : "", x.text, timer && *left ? "how long" : "that exact time", rl_quiet(x.at) ? " At that hour it only buzzes: say so." : audio_incognito() ? " Silent mode is on: while it is, it only shows a card. Say so." : "",
             alarm ? " It chimes once, it isn't an alarm that keeps ringing: say so." : "");
    use_log("reminders: %s set for %lld s from now, %d wait", timer ? "a timer" : "one", (long long)(x.at - now), rl_waiting(s_it, s_n));
}
static void list(char *out, size_t n)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const int k = rl_waiting(s_it, s_n);
    if (!k) snprintf(out, n, "No reminders or timers are set. Say just that.");
    else {
        size_t l = (size_t)snprintf(out, n, "%d set, the soonest first. Say them shortly: ", k);
        rl_list(out + l, n - l, s_it, s_n, NULL, 0, now_s());
    }
    xSemaphoreGive(s_lock);
}
static void cancel(bool all, char only, const char *when, const char *text, char *out, size_t n)
{
    static EXT_RAM_BSS_ATTR uint32_t ids[RL_MAX];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const int64_t now = now_s();
    const int was = rl_waiting(s_it, s_n), k = was ? rl_match(s_it, s_n, all ? "" : text, all ? "" : when, only, now, ids) : 0;
    size_t l = 0;
    bool gone = false;
    if (!was) snprintf(out, n, "No reminders or timers are set, so nothing was cancelled. Say just that.");
    else if (!k) {
        l = (size_t)snprintf(out, n, "Nothing was cancelled: none fits that. Say so; these are set: ");
        rl_list(out + l, n - l, s_it, s_n, NULL, 0, now);
    } else if (k > 1 && !all) {
        l = (size_t)snprintf(out, n, "Nothing is cancelled yet: %d fit. Ask which one: ", k);
        rl_list(out + l, n - l, s_it, s_n, ids, k, now);
    } else {
        l = (size_t)snprintf(out, n, "Cancelled: ");
        rl_list(out + l, n - l, s_it, s_n, ids, k, now);
        for (int j = 0; j < k; j++) for (int i = 0; i < s_n; i++) if (s_it[i].id == ids[j]) { cut(i); break; }
        changed();
        gone = true;
    }
    xSemaphoreGive(s_lock);
    if (gone) use_log("reminders: %d cancelled, %d wait", k, was - k);
    if (gone && !save()) {
        l = strlen(out);
        snprintf(out + l, n - l, ". The SD card didn't take that yet: after a restart it may be back. Say so.");
    }
}
void remind_tool(const char *act, const char *when, const char *text, char *out, size_t n)
{
    if (n > RL_SAID_MAX) n = RL_SAID_MAX;
    if (!act) act = "";
    if (!when) when = "";
    if (!text) text = "";
    if (!s_lock || !storage_ready()) { snprintf(out, n, "Nothing was done: reminders are kept on Puffs' SD card, and it isn't there. Say just that."); return; }
    if (!strcmp(act, "set") || !strcmp(act, "timer")) set(*act == 't', when, text, false, out, n);
    else if (!strcmp(act, "list")) list(out, n);
    else if (!strncmp(act, "cancel", 6)) cancel(act[6] != 0, strstr(text, "timer") ? 't' : strstr(text, "reminder") ? 'r' : 0, when, act[6] ? "" : text, out, n);
    else snprintf(out, n, "Nothing was done: that isn't something it can do.");
}
static bool asked(const char *words) { rl_item_t x; return s_want_act && up_s() - s_want_at < ASKED_S && strlen(words) < 48 && rl_when(words, now_s(), &x) != RL_NO_TIME; }
bool remind_asks(const char *words)
{
    if (!words) return false;
    return lt_reminder(words) || (atomic_load(&s_next) && rl_left_ask(words)) || asked(words);
}
void remind_words(const char *words, char *out, size_t n)
{
    static EXT_RAM_BSS_ATTR rl_ask_t a;
    if (n > RL_SAID_MAX) n = RL_SAID_MAX;
    if (!s_lock || !storage_ready()) { remind_tool("", "", "", out, n); return; }
    if (!lt_reminder(words) && asked(words)) {
        char text[RL_TEXT_MAX + 1];
        strcpy(text, s_want);
        set(s_want_act == 't', words, text, false, out, n);
        return;
    }
    rl_route(words, &a);
    if (a.repeat) why_not(RL_REPEAT, false, out, n);
    else if (a.act == 'l' || (a.act == 's' && rl_left_ask(words))) list(out, n);
    else if (a.act == 'a' || a.act == 'c') cancel(a.act == 'a', a.only, a.when, a.text, out, n);
    else set(a.act == 't', a.when, a.text, a.alarm, out, n);
}
bool remind_tap(const char *id, const char *word)
{
    const bool snooze = !strcmp(word, "Snooze");
    if (!remind_id(id) || !s_lock || (!snooze && strcmp(word, "Done"))) return false;
    if (snooze) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        clock_moved(now_s());
        for (int i = 0; i < s_n; i++) {
            char c[24];
            card_id(c, &s_it[i]);
            if (strcmp(c, id) || !s_it[i].shown) continue;
            const bool timer = rl_timer(&s_it[i]);
            if (!*s_it[i].text && timer) rl_say_left(s_it[i].text, sizeof(s_it[i].text), s_it[i].secs);
            s_it[i].at = now_s() + RL_SNOOZE_S;
            s_it[i].secs = RL_SNOOZE_S;
            s_it[i].kind = 'T';
            s_it[i].here = true;
            s_it[i].shown = false;
            if (!timer) s_it[i].wall = rl_wall(s_it[i].at);
            changed();
            break;
        }
        xSemaphoreGive(s_lock);
    }
    watch_cam_local_drop(id);      // (put away: remind_job takes it out of the list)
    use_log("reminders: %s", snooze ? "one again in 10 minutes" : "one done");
    return true;
}
static const char PRACTICE[] = "water the plants";
bool remind_practice(int minutes)
{
    static EXT_RAM_BSS_ATTR char out[RL_SAID_MAX];
    if (!s_lock || minutes < 0 || minutes > 99) return false;
    if (minutes) {
        char when[24];
        snprintf(when, sizeof(when), "in %d minutes", minutes);
        remind_tool("set", when, PRACTICE, out, sizeof(out));
        return !strncmp(out, "The reminder is set", 19);
    }
    char gone[24];
    for (bool more = true; more;) {
        more = false;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        for (int i = 0; i < s_n && !more; i++) {
            if (strcmp(s_it[i].text, PRACTICE)) continue;
            card_id(gone, &s_it[i]);
            cut(i);
            changed();
            more = true;
        }
        xSemaphoreGive(s_lock);
        if (more) watch_cam_local_drop(gone);
    }
    return save();
}
