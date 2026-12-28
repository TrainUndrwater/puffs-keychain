// live_tools.h. Everything here is in PSRAM but a few words; the answers are read in place (forecast_logic.h).
#include "live_tools.h"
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
#include "live.h"
#include "live_kit.h"
#include "live_tools_logic.h"
#include "place_logic.h"
#include "music.h"
#include "sonos_find.h"
#include "sonos_parse.h"
#include "use_log.h"
#include "watch.h"
#include "vnotes_app.h"

#define ASKS     4                 // waiting at once; more than GPT sends
#define NET_MS   6000

typedef struct {
    lt_kind_t kind;                // LT_NONE: free
    unsigned call;                 // which call asked
    char id[LT_CALL_ID_MAX + 1], a[12], b[64], c[80];   // weather: b the place. music: a the action, b the room, c the query
    int v;
    bool taken;
    bool deleg;                    // a lookup meant for the Mac (the Mac lost mid-call): answered as commentary
    bool mac;                      // asked by the Mac in a call through it: the words go back to the Mac
    bool lookup;                   // LT_MAC_ONLY for a lookup none of Puffs' tools fits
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
    char *old[ASKS] = { 0 };
    portENTER_CRITICAL(&s_mux);
    s_call++;
    for (int i = 0; i < ASKS; i++) {
        old[i] = s_ask[i].out;
        if (old[i] || !s_ask[i].taken) s_ask[i] = (ask_t){ 0 };   // one being answered is let go by the task
    }
    portEXIT_CRITICAL(&s_mux);
    for (int i = 0; i < ASKS; i++) heap_caps_free(old[i]);
}

static void queue(ask_t *a)
{
    bool ok = false;
    portENTER_CRITICAL(&s_mux);
    a->call = s_call;
    for (int i = 0; i < ASKS && !ok; i++)
        if (s_ask[i].kind == LT_NONE) { s_ask[i] = *a; ok = true; }
    portEXIT_CRITICAL(&s_mux);
    if (!ok) use_log("live tools: too many asks at once, one dropped");
}

bool live_tools_ask(const char *name, const char *call_id, const char *args)
{
    lt_kind_t kind = lt_kind(name);
    if (kind == LT_NONE || !call_id || strlen(call_id) > LT_CALL_ID_MAX) return false;
    ask_t a = { .kind = kind };
    strlcpy(a.id, call_id, sizeof(a.id));
    cJSON *j = args ? cJSON_Parse(args) : NULL;
    const char *s;
    if (kind == LT_WEATHER) {
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "place")))) strlcpy(a.b, s, sizeof(a.b));
    } else if (kind == LT_VNOTE) {
        vnotes_app_ask();   // starts once the answer's been said
    } else if (kind == LT_TEXT) {   // the list goes to Messages now; the task only answers "it's on their screen"
        if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "markdown"))) && *s) live_show_text(s);
    } else if (kind == LT_PLACE) {   // the place card, Mac off: no map, no drive time (place_logic.h); the task answers
        const char *chips[PLACE_CHIPS] = { 0 };
        cJSON *cs = cJSON_GetObjectItem(j, "chips");
        int nc = 0;
        for (int i = 0; i < cJSON_GetArraySize(cs) && nc < PLACE_CHIPS; i++)
            if ((s = cJSON_GetStringValue(cJSON_GetArrayItem(cs, i))) && *s) chips[nc++] = s;
        char *card = heap_caps_malloc(PLACE_CARD_JSON_MAX, MALLOC_CAP_SPIRAM);
        if (card && place_card_json(card, PLACE_CARD_JSON_MAX, cJSON_GetStringValue(cJSON_GetObjectItem(j, "name")),
                                    cJSON_GetStringValue(cJSON_GetObjectItem(j, "address")),
                                    cJSON_GetStringValue(cJSON_GetObjectItem(j, "hours")), chips, nc))
            live_show_card(card);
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
    if (a.kind == LT_NONE) a.kind = LT_MAC_ONLY, a.lookup = true;
    if (a.kind == LT_VNOTE) vnotes_app_ask();
    if (a.kind == LT_DRAW) strlcpy(a.c, words ? words : "", sizeof(a.c));   // the subject: what they said
    else strlcpy(a.c, r.c, sizeof(a.c));
    strlcpy(a.id, delegation_id, sizeof(a.id));
    strlcpy(a.a, r.a, sizeof(a.a));
    strlcpy(a.b, r.b, sizeof(a.b));
    queue(&a);
    use_log("live tools: a lookup for the Mac, answered on Puffs (%s)", a.kind == LT_WEATHER ? "weather" : a.kind == LT_MUSIC ?
            "music" : a.kind == LT_DRAW ? "draw" : a.kind == LT_VNOTE ? "voice note" : a.lookup ? "can't look up" : "needs the Mac");   // never the words
    return true;
}

void live_tools_find(const char *id, const char *room, const char *query)
{
    if (query && !*query) { music_later_cancel(); return; }   // "never mind", or pause, in a call through the Mac: its pill goes too
    if (!id || !query || strlen(id) > LT_CALL_ID_MAX) return;
    ask_t a = { .kind = LT_MUSIC, .mac = true };
    strlcpy(a.id, id, sizeof(a.id));
    strlcpy(a.a, "play", sizeof(a.a));
    strlcpy(a.b, room ? room : "", sizeof(a.b));
    strlcpy(a.c, query, sizeof(a.c));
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
    if (!body || watch_post("/live/found", body, got, sizeof(got), 4000) <= 0) use_log("live tools: the Mac didn't take the music's answer");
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

static void tools_task(void *arg)
{
    (void)arg;
    static EXT_RAM_BSS_ATTR char text[LT_TEXT_MAX];
    for (;;) {
        ask_t a = { 0 };
        int at = -1;
        portENTER_CRITICAL(&s_mux);
        for (int i = 0; i < ASKS && at < 0; i++)
            if (s_ask[i].kind != LT_NONE && !s_ask[i].taken) { s_ask[i].taken = true; a = s_ask[at = i]; }
        portEXIT_CRITICAL(&s_mux);
        if (at < 0) break;
        text[0] = 0;
        if (a.kind == LT_WEATHER) weather(a.b, text, sizeof(text));
        else if (a.kind == LT_MUSIC) music_voice(a.a, a.b, a.c, a.v, text, sizeof(text));
        else if (a.kind == LT_TEXT) strlcpy(text, LT_SHOWN, sizeof(text));
        else if (a.kind == LT_VNOTE) strlcpy(text, LT_VNOTE_SAID, sizeof(text));
        else if (a.kind == LT_PLACE) strlcpy(text, LT_PLACE_SHOWN, sizeof(text));
        else if (a.kind == LT_DRAW) { draw_start(a.c); strlcpy(text, draw_reply(), sizeof(text)); }   // started, changed, waiting or the same
        else strlcpy(text, a.lookup ? LT_NO_LOOKUP_TEXT : LT_NO_MAC_TEXT, sizeof(text));   // never ends the call
        if (a.mac) tell_mac(a.id, text);
        char *out = a.mac ? NULL : heap_caps_malloc(LT_OUT_MAX, MALLOC_CAP_SPIRAM);
        if (out && !(a.deleg ? lt_commentary(out, LT_OUT_MAX, a.id, text) : lt_output(out, LT_OUT_MAX, a.id, text))) { heap_caps_free(out); out = NULL; }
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
