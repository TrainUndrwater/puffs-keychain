// live_tools.h. Everything here is in PSRAM but a few words; the answers are read in place (forecast_logic.h).
#include "live_tools.h"
#include "talk.h"   // talk_busy
#include "bsp/esp-bsp.h"
#include "storage.h"
#include <unistd.h>
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "draw.h"
#include "draw_logic.h"
#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "forecast_logic.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "house_notes.h"
#include "live.h"
#include "live_kit.h"
#include "live_tools_logic.h"
#include "place_logic.h"
#include "mailcal.h"
#include "mailcal_logic.h"
#include "mynotes.h"
#include "mynotes_logic.h"
#include "remember_logic.h"
#include "notes_add_logic.h"
#include "first_room.h"
#include "first_logic.h"
#include "remind.h"
#include "remind_logic.h"
#include "music.h"
#include "sonos_find.h"
#include "sonos_parse.h"
#include "use_log.h"
#include "watch.h"
#include "vnotes_app.h"
#include "voices.h"
#include "sonos_rooms_logic.h"

#define ASKS     4                 // waiting at once; more than GPT sends
#define NET_MS   6000

typedef struct {
    lt_kind_t kind;                // LT_NONE: free
    unsigned call;                 // which call asked
    char id[LT_CALL_ID_MAX + 1], a[16], b[128], c[80];   // weather: b the place. music: a the action, b the room, c the query
    int v;
    bool taken;
    bool deleg;                    // a lookup meant for the Mac (the Mac lost mid-call): answered as commentary
    bool mac;                      // asked by the Mac in a call through it: the words go back to the Mac
    bool lookup;                   // LT_MAC_ONLY for a lookup none of Puffs' tools fits
    char *args;                    // LT_REMIND: what about, or all they said (deleg). LT_FASTMAIL: as GPT sent them (a: which tool). LT_NOTES: what to look for. LT_ADD: what to add, a line each (b: to what). LT_EDIT: the line, then the new one (a: what, b: in what, c: the code). LT_MEMORY: what to remember or forget. The task's to free once taken
    char *out;                     // its event, once answered
} ask_t;
static EXT_RAM_BSS_ATTR ask_t s_ask[ASKS];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static unsigned s_call;            // s_mux
static atomic_bool s_task_on;

// the last forecast, for the same place asked again
static EXT_RAM_BSS_ATTR wx_place_t s_wx_at;
static EXT_RAM_BSS_ATTR char s_wx_card[640], s_wx_words[LT_TEXT_MAX];
static int64_t s_wx_ms;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

void live_tools_begin(void)
{
    char *old[ASKS] = { 0 }, *args[ASKS] = { 0 };
    portENTER_CRITICAL(&s_mux);
    s_call++;
    for (int i = 0; i < ASKS; i++) {
        old[i] = s_ask[i].out;
        if (!s_ask[i].taken) args[i] = s_ask[i].args;
        if (old[i] || !s_ask[i].taken) s_ask[i] = (ask_t){ 0 };   // one being answered is let go by the task
    }
    portEXIT_CRITICAL(&s_mux);
    for (int i = 0; i < ASKS; i++) { heap_caps_free(old[i]); heap_caps_free(args[i]); }
}

static void queue(ask_t *a)
{
    bool ok = false;
    portENTER_CRITICAL(&s_mux);
    a->call = s_call;
    for (int i = 0; i < ASKS && !ok; i++)
        if (s_ask[i].kind == LT_NONE) { s_ask[i] = *a; ok = true; }
    portEXIT_CRITICAL(&s_mux);
    if (!ok) { heap_caps_free(a->args); use_log("live tools: too many asks at once, one dropped"); }
}

static char *kept(const char *s)
{
    size_t n = strlen(s) + 1;
    char *c = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (c) memcpy(c, s, n);
    return c;
}

bool live_tools_ask(const char *name, const char *call_id, const char *args)
{
    lt_kind_t kind = mailcal_ready() && mc_is_tool(name) ? LT_FASTMAIL : mynotes_ready() && name && !strcmp(name, "notes") ? LT_NOTES :
                     mynotes_ready() && name && !strcmp(name, "memory") ? LT_MEMORY :
                     mynotes_ready() && name && !strcmp(name, MN_EDIT_TOOL) ? LT_EDIT :
                     house_notes_about() && name && !strcmp(name, HOUSE_TOOL) ? LT_CAMNOTE : name && !strcmp(name, FR_TOOL) ? LT_FIRST :
                     name && !strcmp(name, RL_TOOL) ? LT_REMIND : live_own_on() && name && !strcmp(name, LT_CLAUDE_TOOL) ? LT_CLAUDE :
                     live_own_on() && name && !strcmp(name, LT_ALERT_TOOL) ? LT_ALERT : lt_kind(name);
    if (kind == LT_NONE || !call_id || strlen(call_id) > LT_CALL_ID_MAX) return false;
    ask_t a = { .kind = kind };
    strlcpy(a.id, call_id, sizeof(a.id));
    if (kind == LT_FASTMAIL) {
        strlcpy(a.a, name, sizeof(a.a));
        a.args = kept(args ? args : "{}");
        queue(&a);
        return true;
    }
    cJSON *j = args ? cJSON_Parse(args) : NULL;
    const char *s;
    if (kind == LT_NOTES) {
        cJSON *add = cJSON_GetObjectItem(j, "add"), *one;
        size_t room = 1;
        cJSON_ArrayForEach(one, add) room += (s = cJSON_GetStringValue(one)) ? strlen(s) + 1 : 0;
        const char *to = cJSON_GetStringValue(cJSON_GetObjectItem(j, "to")), *ask = cJSON_GetStringValue(cJSON_GetObjectItem(j, "query"));
        if (room > 1 || (to && *to && !(ask && *ask))) {
            a.kind = LT_ADD;
            strlcpy(a.b, to ? to : "", sizeof(a.b));
            if ((a.args = heap_caps_malloc(room, MALLOC_CAP_SPIRAM))) {
                a.args[0] = 0;
                cJSON_ArrayForEach(one, add) if ((s = cJSON_GetStringValue(one))) { strlcat(a.args, s, room); strlcat(a.args, "\n", room); }
            }
        } else a.args = kept(ask ? ask : "");
    } else if (kind == LT_EDIT) {
        const char *line = cJSON_GetStringValue(cJSON_GetObjectItem(j, "line")), *now = cJSON_GetStringValue(cJSON_GetObjectItem(j, "new"));
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "action")))) strlcpy(a.a, s, sizeof(a.a));
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "to")))) strlcpy(a.b, s, sizeof(a.b));
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "code")))) strlcpy(a.c, s, sizeof(a.c));
        const size_t ln = line ? strlen(line) : 0, room = ln + (now ? strlen(now) : 0) + 2;
        if ((a.args = heap_caps_malloc(room, MALLOC_CAP_SPIRAM))) {
            snprintf(a.args, room, "%s\n%s", line ? line : "", now ? now : "");
            for (size_t i = 0; a.args[i]; i++) if (i != ln && (unsigned char)a.args[i] < ' ') a.args[i] = ' ';
        }
    } else if (kind == LT_MEMORY) {
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "action")))) strlcpy(a.a, s, sizeof(a.a));
        a.args = kept((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "text"))) ? s : "");
    } else if (kind == LT_REMIND) {
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "action")))) strlcpy(a.a, s, sizeof(a.a));
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "when")))) strlcpy(a.b, s, sizeof(a.b));
        a.args = kept((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "text"))) ? s : "");
    } else if (kind == LT_CAMNOTE) {
        a.args = kept((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "words"))) ? s : "");
    } else if (kind == LT_WEATHER) {
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "place")))) strlcpy(a.b, s, sizeof(a.b));
    } else if (kind == LT_VNOTE) {
        vnotes_app_ask();   // starts once the answer's been said
    } else if (kind == LT_TEXT) {   // the list goes to Messages now; the task only answers "it's on their screen"
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "markdown"))) && *s) live_show_text(s);
    } else if (kind == LT_PLACE) {   // the place card, Mac off: its map and drive time come after the talk (mapbox.c); the task answers
        const char *chips[PLACE_CHIPS] = { 0 };
        cJSON *cs = cJSON_GetObjectItem(j, "chips");
        int nc = 0;
        for (int i = 0; i < cJSON_GetArraySize(cs) && nc < PLACE_CHIPS; i++)
            if ((s = cJSON_GetStringValue(cJSON_GetArrayItem(cs, i))) && *s) chips[nc++] = s;
        char *card = heap_caps_malloc(PLACE_CARD_JSON_MAX, MALLOC_CAP_SPIRAM);
        if (card && place_card_json(card, PLACE_CARD_JSON_MAX, cJSON_GetStringValue(cJSON_GetObjectItem(j, "name")),
                                    cJSON_GetStringValue(cJSON_GetObjectItem(j, "address")),
                                    cJSON_GetStringValue(cJSON_GetObjectItem(j, "hours")), chips, nc))
            live_place_after(card, false);   // once its name has been said
        heap_caps_free(card);
    } else {
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "action")))) strlcpy(a.a, s, sizeof(a.a));
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "room")))) strlcpy(a.b, s, sizeof(a.b));
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "query")))) strlcpy(a.c, s, sizeof(a.c));
        cJSON *v = cJSON_GetObjectItem(j, "value");
        a.v = cJSON_IsNumber(v) ? v->valueint : 0;
    }
    cJSON_Delete(j);
    queue(&a);
    return true;
}

// Any other function in a call Puffs carries on (the Mac lost): the Mac's tools aren't here, so the model is told
// that in words and the call goes on
bool live_tools_refuse(const char *call_id)
{
    if (!call_id || strlen(call_id) > LT_CALL_ID_MAX) return false;
    ask_t a = { .kind = LT_MAC_ONLY };
    strlcpy(a.id, call_id, sizeof(a.id));
    queue(&a);
    return true;
}

bool live_tools_delegate(const char *delegation_id, const char *words, bool draw)
{
    lt_route_t r;
    if (!delegation_id || strlen(delegation_id) > LT_CALL_ID_MAX) return false;
    ask_t a = { .kind = lt_route(words, draw, &r), .deleg = true, .v = r.v };
    if (!draw && music_later_waiting() && lt_cancels(words)) {   // "never mind" while music waits for the call's end (27 Dec)
        a.kind = LT_MUSIC;
        strlcpy(r.a, "cancel", sizeof(r.a));
        r.b[0] = r.c[0] = 0;
    }
    int yes = !draw && music_include_open(60 * 1000) ? lt_yes(words) : 0;   // "Include the Den too?", just asked
    if (yes) {
        a.kind = LT_MUSIC;
        strlcpy(r.a, yes > 0 ? "include" : "leave_out", sizeof(r.a));
        r.b[0] = r.c[0] = 0;
    }
    char keep[RM_TEXT_MAX + 1], op = !draw && mynotes_ready() ? rm_route(words, keep, sizeof(keep)) : 0;   // "remember that..." before a word in it picks a tool
    na_ask_t *put = !draw && mynotes_ready() ? heap_caps_malloc(sizeof(*put), MALLOC_CAP_SPIRAM) : NULL;   // "add milk to the shopping list"
    const char add = put ? na_route(words, put) : 0;
    const bool none = a.kind == LT_NONE, adds = add == 'x' || (add && (*put->to || none));
    heap_caps_free(put);
    char room[sizeof(r.b)], first = draw ? 0 : fr_route(words, room, sizeof(room));   // "always start music in...": no music, nothing to remember
    if (!draw && remind_asks(words)) {       // before a word in it picks a tool: "remind me at 5 to play..."
        a.kind = LT_REMIND;
        a.args = kept(words);
        r.a[0] = r.b[0] = r.c[0] = 0;
    } else if (first) {
        a.kind = LT_FIRST;
        strlcpy(r.a, first == 's' ? "set" : first == 'n' ? "none" : "which", sizeof(r.a));
        strlcpy(r.b, room, sizeof(r.b));
        r.c[0] = 0;
    } else if (op) { a.kind = LT_MEMORY; strlcpy(r.a, op == 'R' ? "remember" : "forget", sizeof(r.a)); a.args = kept(keep); }
    else if (adds || (!draw && (none || a.kind == LT_MAC_ONLY) && mynotes_ready() && mynotes_add_answers(words))) {
        a.kind = LT_ADD;
        strlcpy(r.a, adds ? "words" : "more", sizeof(r.a));
        r.b[0] = r.c[0] = 0;
        a.args = kept(words);
    } else if ((a.kind == LT_NONE || a.kind == LT_MAC_ONLY) && house_notes_about() && house_told(words)) {   // about the video they just watched
        a.kind = LT_CAMNOTE;
        a.args = kept(words);
    }
    if (a.kind == LT_NONE) a.kind = LT_MAC_ONLY, a.lookup = true;
    char args[64];
    bool notes = a.kind == LT_MAC_ONLY && mynotes_ready() && mn_wants(words);   // their notes and lists, from the copy here
    const char *mail = a.kind == LT_MAC_ONLY && !notes && mailcal_ready() ? mc_route(words, args, sizeof(args)) : NULL;
    if (mail) { a.kind = LT_FASTMAIL; a.lookup = false; a.args = kept(args); }
    mn_terms_t q;
    if (!notes && a.lookup && mynotes_ready()) { mn_terms(&q, words); notes = q.n > 0; }   // anything else: they may have written it down
    if (notes) { a.kind = LT_NOTES; a.args = kept(words); }
    if (a.kind == LT_VNOTE) vnotes_app_ask();
    if (a.kind == LT_DRAW) strlcpy(a.c, words ? words : "", sizeof(a.c));   // the subject: what they said
    else strlcpy(a.c, r.c, sizeof(a.c));
    strlcpy(a.id, delegation_id, sizeof(a.id));
    strlcpy(a.a, mail ? mail : r.a, sizeof(a.a));
    strlcpy(a.b, r.b, sizeof(a.b));
    queue(&a);
    use_log("live tools: a lookup for the Mac, answered on Puffs (%s)", a.kind == LT_WEATHER ? "weather" : a.kind == LT_MUSIC ?
            "music" : a.kind == LT_DRAW ? "draw" : a.kind == LT_VNOTE ? "voice note" : a.kind == LT_FASTMAIL ? "mail or calendar" : a.kind == LT_NOTES ? "notes" :
            a.kind == LT_CAMNOTE ? "a camera note" : a.kind == LT_MEMORY ? "remember or forget" : a.kind == LT_ADD ? "a list or a note" : a.kind == LT_FIRST ? "the first room" : a.kind == LT_REMIND ? "a reminder" : a.lookup ? "can't look up" : "needs the Mac");   // never the words
    return true;
}

void live_tools_include(const char *id, bool yes, bool own, const char *said)
{
    if (!id || strlen(id) > LT_CALL_ID_MAX) return;
    ask_t a = { .kind = LT_MUSIC, .mac = true };
    strlcpy(a.id, id, sizeof(a.id));
    strlcpy(a.a, yes ? "include" : "leave_out", sizeof(a.a));
    a.v = own;
    if (said && *said) a.args = kept(said);      // (no memory: nobody heard them, and it stays out)
    queue(&a);
    live_tools_tick();
}

void live_tools_first(const char *id, const char *action, const char *room)
{
    if (!id || !action || strlen(id) > LT_CALL_ID_MAX) return;
    ask_t a = { .kind = LT_FIRST, .mac = true };
    strlcpy(a.id, id, sizeof(a.id));
    strlcpy(a.a, action, sizeof(a.a));
    strlcpy(a.b, room ? room : "", sizeof(a.b));
    queue(&a);
    live_tools_tick();
}

void live_tools_remind(const char *id, const char *action, const char *when, const char *what)
{
    if (!id || !action || strlen(id) > LT_CALL_ID_MAX) return;
    ask_t a = { .kind = LT_REMIND, .mac = true };
    strlcpy(a.id, id, sizeof(a.id));
    strlcpy(a.a, action, sizeof(a.a));
    strlcpy(a.b, when ? when : "", sizeof(a.b));
    a.args = kept(what ? what : "");
    queue(&a);
    live_tools_tick();
}

void live_tools_go_on(const char *id)
{
    if (!id || strlen(id) > LT_CALL_ID_MAX) return;
    ask_t a = { .kind = LT_MUSIC, .mac = true, .a = "go_on" };
    strlcpy(a.id, id, sizeof(a.id));
    queue(&a);
    live_tools_tick();
}

void live_tools_find(const char *id, const char *room, const char *query, const char *left, bool take)
{
    if (query && !*query) { music_later_cancel(); return; }   // "never mind", or pause, in a call through the Mac: its pill goes too
    if (!id || !query || strlen(id) > LT_CALL_ID_MAX) return;
    ask_t a = { .kind = LT_MUSIC, .mac = true };
    strlcpy(a.id, id, sizeof(a.id));
    strlcpy(a.a, "play", sizeof(a.a));
    if (room && *room) snprintf(a.b, sizeof(a.b), "%c%s%s", SR_AS_GROUPED, take ? SR_TAKE : "", room);   // the Mac grouped them: its leader, that group as it is
    strlcpy(a.c, query, sizeof(a.c));
    if (left && *left && !(a.args = kept(left))) return;   // (no memory to know which: nothing is started)
    queue(&a);
    live_tools_tick();
}

static void tell_mac(const char *id, const char *text)   // POST /live/found: its GPT says it
{
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "id", id);
    cJSON_AddStringToObject(b, "text", text);
    char *body = cJSON_PrintUnformatted(b), got[64];
    cJSON_Delete(b);
    if (!body || watch_post("/live/found", body, got, sizeof(got), 4000) <= 0) use_log("live tools: the Mac didn't take the answer");
    cJSON_free(body);
}

bool live_tools_busy(void)
{
    bool b = false;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < ASKS; i++) b = b || (s_ask[i].kind != LT_NONE && s_ask[i].call == s_call);
    portEXIT_CRITICAL(&s_mux);
    return b;
}

char *live_tools_result(bool *more)
{
    char *out = NULL;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < ASKS && !out; i++)
        if (s_ask[i].out) { out = s_ask[i].out; *more = !s_ask[i].deleg; s_ask[i] = (ask_t){ 0 }; }
    portEXIT_CRITICAL(&s_mux);
    return out;
}

// ---- the weather
static int get(const char *url, char *buf, int cap)   // its status, 0: no answer or cut short
{
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = NET_MS, .buffer_size = 2048, .buffer_size_tx = 1024,
                                     .crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true,
                                     .user_agent = "puffs" };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return 0;
    int status = 0, n = 0, k = 0;
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0) {
        status = esp_http_client_get_status_code(c);
        while (n < cap - 1 && (k = esp_http_client_read(c, buf + n, cap - 1 - n)) > 0) n += k;
        if (k < 0 || n >= cap - 1) status = 0;
    }
    buf[n] = 0;
    esp_http_client_cleanup(c);
    return status;
}

static void weather(const char *asked, char *text, size_t n)
{
    wx_place_t at = { 0 };
    char url[448], town[64], region[48];
    char *buf = heap_caps_malloc(WX_BODY_MAX, MALLOC_CAP_SPIRAM);
    int64_t t0 = now_ms();
    int status = 200;
    wx_town_split(asked, town, sizeof(town), region, sizeof(region));
    if (!buf) { snprintf(text, n, "Not enough memory for the forecast right now."); return; }
    if (!*town) {
        if (!live_kit_place(&at)) snprintf(text, n, "Puffs doesn't know where home is yet: it learns that from the Mac once. Ask which town they want.");
    } else {
        if (wx_town_url(url, sizeof(url), town) < 0 || (status = get(url, buf, WX_BODY_MAX)) != 200)
            snprintf(text, n, "The weather service didn't answer. Try again in a moment.");
        else if (!wx_town_pick(buf, region, &at)) snprintf(text, n, "The weather service doesn't know a place called %s.", asked);
    }
    if (at.ok) {
        bool kept = s_wx_at.ok && s_wx_at.lat == at.lat && s_wx_at.lon == at.lon && now_ms() - s_wx_ms < WX_KEEP_MS;
        if (!kept) {
            s_wx_at.ok = false;
            sp_device_text(at.city);   // only letters the screen can draw
            if (wx_url(url, sizeof(url), &at) > 0 && (status = get(url, buf, WX_BODY_MAX)) == 200 &&
                wx_build(buf, at.city, s_wx_card, sizeof(s_wx_card), s_wx_words, sizeof(s_wx_words))) {
                s_wx_at = at;
                s_wx_ms = now_ms();
            }
        }
        if (s_wx_at.ok) {
            strlcpy(text, s_wx_words, n);
            live_show_card(s_wx_card);
        } else snprintf(text, n, "The weather service didn't answer. Try again in a moment.");
        use_log("live weather: %s, %d in %d ms", s_wx_at.ok ? kept ? "kept" : "fetched" : "failed", status, (int)(now_ms() - t0));   // never where
    }
    heap_caps_free(buf);
}

// ---- Now's forecast: the answer as it came (~3 KB, PSRAM), read again at each open, so its words fit the hour
static char *_Atomic s_fc_new;       // the task's, taken in by lt_forecast_now's caller
static EXT_RAM_BSS_ATTR char *s_fc, s_fc_city[48];
static int64_t s_fc_ms, s_fc_try;
static bool s_fc_save;               // it's newer than the card's
#define FC_PATH STORAGE_ROOT "/puffs/now_forecast.txt"
#define FC_OK   1735689600            // the clock is set
static atomic_bool s_fc_on;
static void forecast_task(void *arg)
{
    (void)arg;
    static EXT_RAM_BSS_ATTR char url[448];
    wx_place_t at = { 0 };
    char *buf = live_kit_place(&at) ? heap_caps_malloc(WX_BODY_MAX, MALLOC_CAP_SPIRAM) : NULL;
    if (buf) {
        int64_t t0 = now_ms();
        int st = wx_url(url, sizeof(url), &at) > 0 ? get(url, buf, WX_BODY_MAX) : 0;
        use_log("now forecast: %d in %d ms", st, (int)(now_ms() - t0));   // never where
        size_t n = strlen(buf) + 1;
        char *keep = st == 200 ? heap_caps_malloc(n, MALLOC_CAP_SPIRAM) : NULL;
        if (keep) { memcpy(keep, buf, n); heap_caps_free(atomic_exchange(&s_fc_new, keep)); }
        heap_caps_free(buf);
    }
    atomic_store(&s_fc_on, false);
    vTaskDeleteWithCaps(NULL);
}
void lt_forecast_ask(void)   // display lock held, as the two below
{
    wx_place_t at = { 0 };
    int64_t now = now_ms();
    if ((s_fc && now - s_fc_ms < WX_NOW_FRESH_MS) || (s_fc_try && now - s_fc_try < 60000)) return;   // no answer: not at every open
    if (atomic_load(&s_fc_on) || live_busy() || talk_busy() || !live_kit_place(&at)) return;
    s_fc_try = now;
    snprintf(s_fc_city, sizeof(s_fc_city), "%s", at.city);
    atomic_store(&s_fc_on, true);
    if (xTaskCreateWithCaps(forecast_task, "forecast", 10240, NULL, 3, NULL, MALLOC_CAP_SPIRAM) != pdPASS) atomic_store(&s_fc_on, false);
}
static bool forecast_kept(void)
{
    char *in = atomic_exchange(&s_fc_new, NULL);
    if (in) { heap_caps_free(s_fc); s_fc = in; s_fc_ms = now_ms(); s_fc_save = true; }
    return s_fc && now_ms() - s_fc_ms < WX_NOW_MAX_MS;
}
// Kept on the card, so the first pull after a restart has it (29 Dec): read once, as the clock is set; written when there's a new
// one. The watch task, on a quiet home, the display lock not held
void lt_forecast_card_sync(void)
{
    static bool read;
    const time_t t = time(NULL);
    if (!storage_ready() || t < FC_OK) return;
    if (!read) {
        read = true;
        FILE *f = fopen(FC_PATH, "r");
        long long at = 0;
        char city[48] = "", *b = f ? heap_caps_malloc(WX_BODY_MAX, MALLOC_CAP_SPIRAM) : NULL;
        size_t n = b && fscanf(f, "PFC1 %lld %47[^\n]", &at, city) == 2 && fgetc(f) == '\n' ? fread(b, 1, WX_BODY_MAX - 1, f) : 0;
        if (f) fclose(f);
        if (b) b[n] = 0;
        bsp_display_lock(-1);
        if (n && !forecast_kept() && t >= at && (t - at) * 1000 < WX_NOW_MAX_MS) {
            char *less = heap_caps_realloc(b, n + 1, MALLOC_CAP_SPIRAM);
            s_fc = less ? less : b;
            b = NULL;
            s_fc_ms = now_ms() - (t - at) * 1000;
            snprintf(s_fc_city, sizeof(s_fc_city), "%s", city);
        }
        bsp_display_unlock();
        heap_caps_free(b);
    }
    bsp_display_lock(-1);
    char *b = NULL, city[48];
    int64_t at = 0;
    if (forecast_kept() && s_fc_save && (b = heap_caps_malloc(strlen(s_fc) + 1, MALLOC_CAP_SPIRAM))) {
        strcpy(b, s_fc);
        snprintf(city, sizeof(city), "%s", *s_fc_city ? s_fc_city : "-");
        at = t - (now_ms() - s_fc_ms) / 1000;
        s_fc_save = false;
    }
    bsp_display_unlock();
    if (!b) return;
    FILE *f = fopen(FC_PATH ".new", "w");
    bool ok = f && fprintf(f, "PFC1 %lld %s\n%s", (long long)at, city, b) > 0;
    if (f && fclose(f) != 0) ok = false;
    if (ok) { unlink(FC_PATH); ok = rename(FC_PATH ".new", FC_PATH) == 0; }
    heap_caps_free(b);
}
bool lt_forecast_now(wx_now_t *out)
{
    char at[20];
    time_t t = time(NULL);
    struct tm tm;
    if (!forecast_kept() || t < 1735689600) return false;
    localtime_r(&t, &tm);
    strftime(at, sizeof(at), "%Y-%m-%dT%H:%M", &tm);
    return wx_now(s_fc, at, out);
}
bool lt_forecast_card(char *out, size_t n)
{
    char words[LT_TEXT_MAX];
    if (!forecast_kept()) return false;
    sp_device_text(s_fc_city);
    return wx_build(s_fc, s_fc_city, out, n, words, sizeof(words));
}

static void tools_task(void *arg)
{
    (void)arg;
    static EXT_RAM_BSS_ATTR char text[LT_LONG_MAX];
    _Static_assert(MC_TEXT_MAX <= LT_LONG_MAX, "mail's answers fit");
    _Static_assert(MN_TEXT_MAX <= LT_LONG_MAX, "the notes' answers fit");
    for (;;) {
        ask_t a = { 0 };
        int at = -1;
        portENTER_CRITICAL(&s_mux);
        for (int i = 0; i < ASKS && at < 0; i++)
            if (s_ask[i].kind != LT_NONE && !s_ask[i].taken) { s_ask[i].taken = true; a = s_ask[at = i]; }
        portEXIT_CRITICAL(&s_mux);
        if (at < 0) break;
        text[0] = 0;
        if (a.kind == LT_FASTMAIL) { mailcal_do(a.a, a.args, text, sizeof(text)); heap_caps_free(a.args); }
        else if (a.kind == LT_NOTES) {
            mailcal_strangers();   // a meeting's notes hold other people's words: after them a picture goes only to the owner
            bool found = mynotes_find(a.args, text, sizeof(text));
            if (!found && a.lookup) strlcpy(text, LT_NO_LOOKUP_TEXT, sizeof(text));   // (never asked for by "notes")
            heap_caps_free(a.args);
        }
        else if (a.kind == LT_MEMORY) { mynotes_memory(a.a, a.args, text, sizeof(text)); heap_caps_free(a.args); }
        else if (a.kind == LT_ADD) { mynotes_add(a.a, a.b, a.args ? a.args : "", text, sizeof(text)); heap_caps_free(a.args); }
        else if (a.kind == LT_EDIT) {
            char *now = a.args ? strchr(a.args, '\n') : NULL;
            if (now) *now++ = 0;
            mynotes_edit(a.a, a.b, now ? a.args : "", now ? now : "", a.c, text, sizeof(text));
            heap_caps_free(a.args);
        }
        else if (a.kind == LT_CAMNOTE) { house_notes_tool(a.args, text, sizeof(text)); heap_caps_free(a.args); }
        else if (a.kind == LT_FIRST) first_room_tool(a.a, a.b, text, sizeof(text));
        else if (a.kind == LT_REMIND) {
            if (a.deleg) remind_words(a.args ? a.args : "", text, sizeof(text));
            else remind_tool(a.a, a.b, a.args, text, sizeof(text));
            heap_caps_free(a.args);
        }
        else if (a.kind == LT_WEATHER) weather(a.b, text, sizeof(text));
        else if (a.kind == LT_MUSIC) {
            static EXT_RAM_BSS_ATTR char said[512];
            live_you_said(said, sizeof(said));
            bool on = (!strcmp(a.a, "go_on") || (!strcmp(a.a, "play") && !*a.c)) && music_play_on(a.b, said, text, sizeof(text));   // "play it": what they asked for before
            if (!on && !strcmp(a.a, "play")) {
                music_ask_first(a.mac ? a.args : NULL, a.mac ? NULL : said);
            }
            if (!strcmp(a.a, "include") || !strcmp(a.a, "leave_out"))     // only their own words answer that (music.c)
                music_include(*a.a == 'i', a.mac && a.v, a.mac ? a.args ? a.args : "" : said, text, sizeof(text));
            else if (!on && strcmp(a.a, "go_on")) music_voice(a.a, a.b, a.c, a.v, text, sizeof(text));
            heap_caps_free(a.args);
        }
        else if (a.kind == LT_CLAUDE) { voices_ask_gpt(false); strlcpy(text, LT_CLAUDE_SAID, sizeof(text)); }
        else if (a.kind == LT_ALERT) strlcpy(text, watch_done_said(live_about_alert()) ? LT_ALERT_SAID : LT_ALERT_NOT, sizeof(text));
        else if (a.kind == LT_TEXT) strlcpy(text, LT_SHOWN, sizeof(text));
        else if (a.kind == LT_VNOTE) strlcpy(text, LT_VNOTE_SAID, sizeof(text));
        else if (a.kind == LT_PLACE) strlcpy(text, LT_PLACE_SHOWN, sizeof(text));
        else if (a.kind == LT_DRAW) { draw_start(a.c); strlcpy(text, draw_reply(), sizeof(text)); }   // started, changed, waiting or the same
        else strlcpy(text, a.lookup ? LT_NO_LOOKUP_TEXT : LT_NO_MAC_TEXT, sizeof(text));   // never ends the call
        if (a.kind == LT_MAC_ONLY && mailcal_ready()) mc_unsay(text);
        if (a.kind == LT_MAC_ONLY && mynotes_ready()) mn_unsay(text);
        if (a.mac) tell_mac(a.id, *text ? text : "none");
        const size_t most = lt_long(a.kind) ? LT_LONG_OUT_MAX : LT_OUT_MAX;
        char *out = a.mac ? NULL : heap_caps_malloc(most, MALLOC_CAP_SPIRAM);
        if (out && !(a.deleg ? lt_commentary(out, most, a.id, text) : lt_output(out, most, a.id, text))) { heap_caps_free(out); out = NULL; }
        portENTER_CRITICAL(&s_mux);
        if (a.call == s_call && out) { s_ask[at].out = out; out = NULL; }
        else s_ask[at] = (ask_t){ 0 };   // its call is over (or it can't be answered): let go
        portEXIT_CRITICAL(&s_mux);
        heap_caps_free(out);
    }
    atomic_store(&s_task_on, false);     // one that came meanwhile: the next tick starts it again
    vTaskDeleteWithCaps(NULL);
}

void live_tools_tick(void)
{
    bool want = false;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < ASKS; i++) want = want || (s_ask[i].kind != LT_NONE && !s_ask[i].taken);
    portEXIT_CRITICAL(&s_mux);
    if (!want || atomic_load(&s_task_on)) return;
    atomic_store(&s_task_on, true);
    if (xTaskCreateWithCaps(tools_task, "livetools", 10240, NULL, 4, NULL, MALLOC_CAP_SPIRAM) != pdPASS) atomic_store(&s_task_on, false);
}
#endif
