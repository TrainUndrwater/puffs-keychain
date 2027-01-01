// A drawing, start to card to full screen: see draw.h. The rules are in draw_logic.c (tested on the Mac).
//
// Memory (21 Dec: RAM is the crash source; PSRAM's largest block was 288 KB after a call): nothing is kept. The JPEG
// goes from OpenAI's stream to its file on the SD card DRAW_OUT_BUF bytes at a time, and is read back into a buffer its
// own size (60-90 KB) only to decode it, freed at once (22 Dec: PSRAM fell to 95 KB in a call with a drawing; the
// kept 192 KB buffer is gone). With no SD card it is held in PSRAM, its own size, until the next drawing. The card's
// picture is decoded straight into its media bubble's four parts (379 x 274 with its tail, 217 KB, the largest 78 KB:
// cam_alert_logic.h media_pic_t), taken only once the drawing exists and freed when its card drops it (the three most
// recently seen keep theirs while Messages is out and PSRAM has room: nav.c, draw_logic.h draw_pic_drop). Its card goes
// into the chat only once that picture is whole (22 Dec):
// till then the status pill's "Drawing" says it's coming; then it's the newest row, at the end. No room: once in the log, then again calmly (1, 2, 4,
// 8 s, and at once when a call ends or Messages opens), the pill still on; after 20 s the card lands as "Tap to show
// the drawing" (22 Dec: 45 tries in 22 s, the card loading for good). The full-screen picture is the camera
// player's own buffer (taken as a camera still's is, freed by the player when it closes). The task's stack
// is in PSRAM; nothing here is in internal RAM but a few words. The key is never logged; the subject at most 40 chars.
#include "call_mem.h"
#include "bigbuf.h"
#include "draw.h"
#include "gallery.h"
#include "gallery_logic.h"   // GALLERY_SAMPLE_*: the practice's drawings
#include "gallery_talk.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "cam_alert.h"
#include "cam_alert_logic.h"
#include "camplay.h"
#include "draw_anim.h"
#include "draw_logic.h"
#include "live.h"
#include "live_kit.h"
#include "live_kit_logic.h"
#include "month_count.h"
#include "nav.h"
#include "talk.h"
#include "esp_wifi.h"
#include "ui_status.h"
#include "storage.h"
#include "sync.h"
#include "use_log.h"
#include "watch.h"

static const char *TAG = "draw";
#define DRAWS    8                       // as many as Messages keeps cards
#define DRAWDIR  STORAGE_ROOT "/puffs/draw"
#define CHUNK    2048
#define LOOK_MS  300

typedef struct {
    uint32_t seq;                        // 0: free
    char subject[DRAW_SUBJECT_MAX + 1];
    dcard_t st;
    draw_outcome_t why;
    bool card, dirty;                    // its card is in Messages; its state isn't shown yet
    bool anim;                           // asked to move: a GIF asked for, its frames made (draw_anim.h)
    uint32_t gid;                        // its number in the Gallery once kept (an animation's clip: "g" + it)
    bool test;                           // the screen test's: its GIF from the Mac (draw_test_gif), never OpenAI
    bool ram;                            // no SD card took it: held in memory till the next drawing (s_ram)
    bool drop;                           // replaced by a newer ask after its waiting bubble was made: draw_tick takes it out
    int64_t t0;                          // asked at (the estimate counts from here)
    draw_bar_t bar;                      // how far its waiting bubble has come
    uint32_t from;                       // a change: the Gallery drawing it's made from (0: a new drawing)
    char change[DRAW_CHANGE_MAX + 1];    // ...and what's different
    bool fell;                           // ...that couldn't be made from it: drawn from its words
    uint32_t talk;                       // the drawing the talk was about when it was asked (0: none): once here, it's that talk's "this"
    char line[DRAW_RING_LINE_MAX];       // under the ring: "Drawing <subject>" or "Adding <change>"
} drawing_t;
static EXT_RAM_BSS_ATTR draw_times_t s_times;    // how long the last ones took, by kind (TIMES_FILE: kept across restarts)
static atomic_int s_dl_rx, s_dl_need;    // the one coming in: bytes here, and those its picture needs (0: not coming in, or not known)
static atomic_uint s_dl_seq;             // and which that is (a replaced one's bytes are nobody else's)
static EXT_RAM_BSS_ATTR drawing_t s_d[DRAWS];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_seq;
static atomic_uint s_job_draw, s_job_open, s_job_show, s_bind, s_job_gid;   // a drawing's seq, 0: none
static atomic_uint s_job_mine;           // a sent drawing's bubble to read (gallery_talk.c)
static atomic_uint s_reveal;             // the open job is that drawing's big reveal (nav_chat_drawing_state)
static atomic_bool s_task_on, s_drawing;
// One drawing at a time, the newest wins (22 Dec: the old one goes hazy while it
// drew): a new ask replaces the one being drawn. Its connection is shut from the asking task (s_sock, s_mux; s_sock_held
// while that shutdown runs, so the socket is never closed and reused under it) and it leaves no card
static atomic_uint s_now;                // the drawing being asked of OpenAI, 0: none
static atomic_uint s_cancel;             // the one being replaced
static int s_sock = -1;                  // s_mux: its connection's socket while it is open
static bool s_sock_held;
#define DRAW_STACK 12288                 // PSRAM. An animated one nests: the reply's TLS, the frame maker and the reveal (29 Dec)
static atomic_bool s_bringing;           // the one being asked is coming in (draw_saving)

// no SD card: the last drawing's JPEG, its own size, freed when the next one comes (the draw task's only)
static uint8_t *s_ram;
static size_t s_ram_n;
static uint32_t s_ram_seq;
// the card's picture is taken when shown and given back when its card drops it, as a camera still's (21 Dec:
// a second kept 242 KB was too much with memory the crash cause)
static media_pic_t s_card_pic;          // decoded, waiting for its card (bound or freed by draw_tick; s_mux): its four
                                        // parts' RGB565 filled, the corners' alpha nav's to make
static atomic_uint s_pending;           // drawn, its picture not yet in the chat (or "Tap to show"): the pill stays on
static int64_t s_pending_ms;            // since when (s_mux): after PENDING_MAX_MS it lands as "Tap to show" whatever
#define PENDING_MAX_MS 30000            // happened (the pill never sticks: 22 Dec, the thinking icon stuck)
// Full screen first (owner via the coordinator, 22 Dec 11:5x: no blank bubble before the reveal): a new picture is
// decoded straight to full screen; its card goes into the chat under it as a dark placeholder (s_full) and takes its
// picture once full screen closes. No room for full screen even then (s_nofull): the bubble first, the reveal later
static atomic_uint s_full, s_nofull;
static atomic_uint s_up_seq;        // the drawing full screen shows, till it has closed (closed_look)
static atomic_uint s_revealed;      // the last drawing revealed full screen by itself: never again (draw_reveal_take)
static void card_pic_set(media_pic_t *m)   // any task: the waiting picture replaced (an older one never bound goes)
{
    media_pic_t old;
    portENTER_CRITICAL(&s_mux);
    old = s_card_pic;
    if (m) { s_card_pic = *m; *m = (media_pic_t){ 0 }; }
    else s_card_pic = (media_pic_t){ 0 };
    portEXIT_CRITICAL(&s_mux);
    media_pic_free(&old);
}
static media_pic_t card_pic_take(void)
{
    portENTER_CRITICAL(&s_mux);
    media_pic_t m = s_card_pic;
    s_card_pic = (media_pic_t){ 0 };
    portEXIT_CRITICAL(&s_mux);
    return m;
}
// No room for a card's picture (s_mux): which drawing, since when, the next try, logged, gave up (its card says "Tap to
// show the drawing"; tried again on a tap, a call ending or Messages opening), told nav
#define NOROOM_FIRST_MS  1000
#define NOROOM_MAX_MS    8000
#define NOROOM_GIVEUP_MS 20000
static struct { uint32_t seq; int64_t since, next; int wait; bool logged, gave_up, told; } s_nr;
static EXT_RAM_BSS_ATTR char s_chunk[CHUNK + 1], s_body[DRAW_EDIT_BODY_MAX], s_key[KIT_KEY_MAX + 1];

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static bool cancelled(uint32_t seq) { return seq && atomic_load(&s_cancel) == seq; }
static void sock_set(int fd)             // the draw task: its socket open (fd), or about to be closed (-1)
{
    for (;;) {
        portENTER_CRITICAL(&s_mux);
        bool held = s_sock_held;
        if (!held) s_sock = fd;
        portEXIT_CRITICAL(&s_mux);
        if (!held) return;
        vTaskDelay(1);                   // a shutdown is running on it: a moment
    }
}
static void id_of(uint32_t seq, char *id, size_t n) { snprintf(id, n, "draw%u", (unsigned)seq); }
static uint32_t seq_of(const char *id) { return id && !strncmp(id, "draw", 4) ? (uint32_t)strtoul(id + 4, NULL, 10) : 0; }
static drawing_t *find(uint32_t seq)   // s_mux held
{
    for (int i = 0; i < DRAWS; i++) if (seq && s_d[i].seq == seq) return &s_d[i];
    return NULL;
}
static void event(uint32_t seq, dcev_t e, draw_outcome_t why)   // any task: the card's next state, shown by draw_tick
{
    dact_t a = DA_NONE;
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d) {
        dcard_t n = draw_card_next(d->st, e, &a);
        if (n != d->st) { d->st = n; d->why = why; d->dirty = true; }
        if (n == DC_LOADING && e == DE_TAP) { d->t0 = now_ms(); d->bar = (draw_bar_t){ 0 }; }   // tried again: its bar starts over
    }
    portEXIT_CRITICAL(&s_mux);
    if (a == DA_DRAW) atomic_store(&s_job_draw, seq);
    if (a == DA_OPEN) atomic_store(&s_job_open, seq);
}

static void replaced(uint32_t seq)       // gone without a trace: its slot freed before any card was made
{
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d && !d->card) *d = (drawing_t){ 0 };
    else if (d) d->drop = true;   // its waiting bubble goes (draw_tick): the newer one's takes its place at the bottom
    portEXIT_CRITICAL(&s_mux);
    use_log("drawing %u: replaced by a newer ask", (unsigned)seq);
}

// ---- the SD card: the JPEG kept for drawing it again (DRAW_KEEP of them, by number)
static uint32_t s_prac_lo, s_prac_hi;     // the talk practice's drawings, by number: files of their own, never over a real one's
#define PRACDIR STORAGE_ROOT "/puffs/practice"   // its own folder: nothing real is ever in it
static void path_of(uint32_t seq, char *p, size_t n)
{
    if (s_prac_lo && seq >= s_prac_lo && seq <= s_prac_hi) snprintf(p, n, PRACDIR "/practice%u.jpg", (unsigned)(seq % DRAWS));
    else snprintf(p, n, DRAWDIR "/%u.jpg", (unsigned)(seq % DRAW_KEEP));
}
// an animated one's GIF while its frames are made (one at a time: the draw task's), and where they're made before
// they move in beside the drawing in the Gallery (gallery/a<number>, camplay_gallery_clip)
#define ANIM_GIF DRAWDIR "/anim.gif"
#define ANIM_DIR DRAWDIR "/anim"
static void clip_of(uint32_t gid, char *id, size_t n) { snprintf(id, n, "g%08u", (unsigned)gid); }

// where the answer's JPEG goes as it comes: a .part file, renamed to its own when whole (no SD card: PSRAM, grown)
typedef struct {
    FILE *f;
    uint8_t *ram;
    size_t n, cap;
    const char *why;          // why a write failed
} sink_t;
static bool sink_write(void *ctx, const uint8_t *p, size_t n)
{
    sink_t *k = ctx;
    if (k->f) {
        if (fwrite(p, 1, n, k->f) == n) return true;
        k->why = ", couldn't write it to the SD card";
        return false;
    }
    if (k->n + n > k->cap) {
        size_t cap = k->cap ? k->cap * 2 : 96 * 1024;
        while (cap < k->n + n) cap *= 2;
        if (cap > DRAW_RAM_MAX) cap = DRAW_RAM_MAX;
        uint8_t *r = k->n + n <= cap ? heap_caps_realloc(k->ram, cap, MALLOC_CAP_SPIRAM) : NULL;
        if (!r) { k->why = k->n + n > DRAW_RAM_MAX ? ", too big with no SD card" : ", no room for it in PSRAM"; return false; }
        k->ram = r;
        k->cap = cap;
    }
    memcpy(k->ram + k->n, p, n);
    k->n += n;
    return true;
}

// its JPEG for the decoder, in a buffer its own size: give it back with jpeg_drop straight after
static uint8_t *jpeg_get(uint32_t seq, int *n)
{
    if (s_ram && s_ram_seq == seq) { *n = (int)s_ram_n; return s_ram; }
    char p[64];
    path_of(seq, p, sizeof(p));
    FILE *f = storage_ready() ? fopen(p, "rb") : NULL;
    if (!f) return NULL;
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *b = len > 4 && len <= DRAW_RAM_MAX && fseek(f, 0, SEEK_SET) == 0 ? heap_caps_malloc(len, MALLOC_CAP_SPIRAM) : NULL;
    if (b && fread(b, 1, len, f) != (size_t)len) { heap_caps_free(b); b = NULL; }
    else if (!b && len > 4) use_log("drawing: no room to read its JPEG (%ld KB, PSRAM largest %u KB)", len / 1024,
                                    (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    fclose(f);
    *n = b ? (int)len : 0;
    return b;
}
bool draw_card_reloads(const char *id)
{
    const uint32_t seq = seq_of(id);
    portENTER_CRITICAL(&s_mux);
    const drawing_t *d = find(seq);
    const bool ram = d && d->ram;
    portEXIT_CRITICAL(&s_mux);
    return ram ? s_ram_seq == seq : storage_ready();
}
static void jpeg_drop(uint8_t *b) { if (b != s_ram) heap_caps_free(b); }

static int s_first_r = -2;   // the first look at an animated one (reveal_now); -2: not shown yet
// ---- the answer coming in: a piece read, its base64 decoded into the sink (a file, and for a GIF the frame maker too)
typedef struct {
    esp_http_client_handle_t c;
    uint32_t seq;
    draw_scan_t sc;
    draw_fmt_t fmt;
    sink_t sk;
    long long clen, rx, left;   // the answer's length (-1: chunked), bytes read; left unread at the picture's end
    int k;                      // the last read's result
    bool call, over;
    uint8_t *gif;               // a GIF's bytes on their way to the frame maker (GIF_PEND), n of them, at the next
    size_t n, at;
    draw_usage_t *use;          // a change: what it used, after the picture (tail_read)
} dl_t;
#define GIF_PEND (DRAW_OUT_BUF + 1024)   // the scan hands over DRAW_OUT_BUF at a time, at most once a piece read
static void while_it_comes(void);
static bool dl_more(dl_t *d)   // the next piece; false: the picture's end, a cut, or it was replaced
{
    if (d->over) return false;
    d->k = cancelled(d->seq) ? 0 : esp_http_client_read(d->c, s_chunk, draw_read_chunk(d->call, CHUNK));
    if (d->k <= 0) { d->over = true; return false; }
    if (d->call && (d->call = live_busy())) vTaskDelay(pdMS_TO_TICKS(draw_read_gap_ms(true)));   // paced: the call first
    draw_scan_feed(&d->sc, s_chunk, d->k);
    draw_fmt_feed(&d->fmt, s_chunk, d->k);
    if (d->use) draw_usage_feed(d->use, s_chunk, d->k);
    d->rx += d->k;
    atomic_store(&s_dl_rx, (int)d->rx);
    // stop at the picture's end: the answer goes on for megabytes after it (22 Dec: Content-Length
    // 1.9 MB for a 98 KB JPEG, 3.0 MB for 166 KB; about 100 KB/s here, so most of each drawing's wait)
    if (draw_scan_complete(&d->sc)) { d->left = d->clen > 0 ? d->clen - d->rx : -1; d->over = true; }
    if (d->sc.bad) d->over = true;
    if (!d->over && s_first_r != -2) while_it_comes();   // shown already: a tap on it, or its bubble's picture, doesn't wait for the rest
    return true;
}
static bool dl_sink(void *ctx, const uint8_t *p, size_t n)   // a GIF: to its file, and kept for gif_in till it asks
{
    dl_t *d = ctx;
    if (!sink_write(&d->sk, p, n)) return false;
    if (d->gif && n <= GIF_PEND) {
        if (d->at) { memmove(d->gif, d->gif + d->at, d->n - d->at); d->n -= d->at; d->at = 0; }
        if (d->n + n > GIF_PEND) { heap_caps_free(d->gif); d->gif = NULL; d->n = 0; return true; }   // (never expected; the file has it all)
        memcpy(d->gif + d->n, p, n);
        d->n += n;
    }
    return true;
}
static size_t gif_in(void *ctx, uint8_t *b, size_t n)   // the frame maker's next bytes, waiting for them (draw_anim_stream)
{
    dl_t *d = ctx;
    while (d->gif && d->at == d->n) {
        if (dl_more(d)) continue;
        if (!draw_scan_complete(&d->sc) || !d->sc.k || !draw_scan_done(&d->sc)) return 0;   // the last piece, under DRAW_OUT_BUF
    }
    if (!d->gif) return 0;
    if (n > d->n - d->at) n = d->n - d->at;
    memcpy(b, d->gif + d->at, n);
    d->at += n;
    return n;
}
static void anim_first(void *arg);
static void anim_room(void);
static bool s_anim_made;     // its frames were made as the GIF came in: s_anim has their numbers
static draw_anim_t s_anim;

// ---- asking OpenAI: one try. Its status (0: no reply headers); unsent: the request never went out whole (no
// connection, or the write failed), so nothing can have been made or paid for. A picture is on the SD card (or in
// s_ram with no card) when got; bytes: its size. An animated one's frames are made as it comes in and it's shown at its
// first (29 Dec): cut off after that, it's kept as far as it came, never asked for again
static const char *s_why = "";   // ask(): why an answer brought no picture
// A change's request: s_body's head, the picture off the SD card as base64 a piece at a time, the tail. Never whole in RAM
typedef struct { uint32_t from; const char *name, *change; } edit_t;
static esp_http_client_handle_t s_tail;   // a change's answer, its picture here, what it used still to come (tail_read)
static EXT_RAM_BSS_ATTR draw_usage_t s_use;
static long s_tail_rx;
static FILE *edit_open(const edit_t *e, long *bytes)
{
    char p[64];
    FILE *f = gallery_file(e->from, false, p, sizeof(p)) ? fopen(p, "rb") : NULL;   // (a moving one's is its first frame)
    *bytes = f && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (f && (*bytes <= 4 || *bytes > DRAW_RAM_MAX || fseek(f, 0, SEEK_SET) != 0)) { fclose(f); f = NULL; }
    return f;
}
static bool put_all(esp_http_client_handle_t c, const char *b, int n)
{
    for (int k; n > 0; b += k, n -= k) if ((k = esp_http_client_write(c, b, n)) <= 0) return false;
    return true;
}
static bool edit_send(esp_http_client_handle_t c, uint32_t seq, int head_n, FILE *f, long bytes, const char *tail)
{
    uint8_t *raw = heap_caps_malloc(DRAW_EDIT_RAW, MALLOC_CAP_SPIRAM);
    char *b64 = raw ? heap_caps_malloc(DRAW_EDIT_RAW / 3 * 4, MALLOC_CAP_SPIRAM) : NULL;
    bool ok = b64 && put_all(c, s_body, head_n);
    for (long left = bytes; ok && left > 0 && !cancelled(seq);) {
        size_t n = left < DRAW_EDIT_RAW ? (size_t)left : DRAW_EDIT_RAW;
        ok = fread(raw, 1, n, f) == n && put_all(c, b64, (int)draw_b64(b64, raw, n));
        left -= n;
        if (live_busy()) vTaskDelay(pdMS_TO_TICKS(DRAW_EDIT_GAP_MS));   // paced: the call first
    }
    ok = ok && !cancelled(seq) && put_all(c, tail, strlen(tail));
    heap_caps_free(raw);
    heap_caps_free(b64);
    return ok;
}
static int ask(uint32_t seq, const char *key, int body_n, bool anim, const edit_t *ed, bool *unsent, bool *got, int *bytes)
{
    *unsent = true;
    *got = false;
    *bytes = 0;
    s_why = "";
    s_chunk[0] = 0;
    s_anim_made = false;
    int64_t t_ask = now_ms();
    atomic_store(&s_bringing, false);
    atomic_store(&s_dl_need, 0);
    atomic_store(&s_dl_rx, 0);
    char etail[256] = "";
    long src_n = 0;
    FILE *src = NULL;
    if (ed) {
        src = edit_open(ed, &src_n);   // before anything is connected: gone, and it's drawn from its words
        if (!src || draw_edit_tail(etail, sizeof(etail), anim) < 0) { if (src) fclose(src); s_why = ", its picture isn't on the SD card"; return 0; }
        draw_usage_init(&s_use);
        s_tail_rx = 0;
    }
    esp_http_client_handle_t c = live_openai_post(ed ? DRAW_EDIT_URL : DRAW_URL, key, DRAW_READ_MS);
    if (!c) { if (src) fclose(src); return 0; }
    int status = 0, sent = 0, k = 0, whole = ed ? body_n + (int)draw_b64_len(src_n) + (int)strlen(etail) : body_n;
    if (esp_http_client_open(c, whole) == ESP_OK) {
        sock_set(esp_http_client_get_socket(c));
        if (cancelled(seq)) sock_set(-1);   // replaced while it connected: nothing is sent
        else if (ed) sent = edit_send(c, seq, body_n, src, src_n, etail) ? body_n : 0;
        else while (sent < body_n && (k = esp_http_client_write(c, s_body + sent, body_n - sent)) > 0) sent += k;
        *unsent = sent < body_n;
        if (sent == body_n && esp_http_client_fetch_headers(c) >= 0) status = esp_http_client_get_status_code(c);
    }
    if (src) fclose(src);
    int64_t t_answer = now_ms();   // OpenAI's own time is up to here, the download after it
    if (status == 200) {
        atomic_store(&s_bringing, true);
        char p[64], tmp[72];
        dl_t *d = heap_caps_calloc(1, sizeof(*d), MALLOC_CAP_SPIRAM);
        uint8_t *out = heap_caps_malloc(DRAW_OUT_BUF, MALLOC_CAP_SPIRAM);
        if (anim) strlcpy(p, ANIM_GIF, sizeof(p));   // (its frames made from it as it comes; kept for an email)
        else path_of(seq, p, sizeof(p));
        snprintf(tmp, sizeof(tmp), "%s.part", p);
        if (!d || !out) {
            heap_caps_free(d);
            heap_caps_free(out);
            s_why = ", no room for its out buffer";
            use_log("drawing answer: not read%s", s_why);
            sock_set(-1);
            esp_http_client_cleanup(c);
            return status;
        }
        if (storage_ready()) {
            mkdir(STORAGE_ROOT "/puffs", 0775);
            mkdir(DRAWDIR, 0775);
            d->sk.f = fopen(tmp, "wb");
        }
        d->c = c;
        d->seq = seq;
        d->clen = esp_http_client_get_content_length(c);
        d->left = -1;
        atomic_store(&s_dl_seq, seq);
        atomic_store(&s_dl_need, (int)draw_times_need(&s_times, draw_time_kind(ed != NULL, anim), (long)d->clen));   // the bar: by what's here from now on
        d->call = live_busy();
        d->use = ed ? &s_use : NULL;
        // the picture, base64 in the JSON, decoded to its file as it comes (never whole in RAM)
        draw_scan_init(&d->sc, out, DRAW_OUT_BUF, dl_sink, d);
        d->sc.gif = anim;
        if (anim && d->sk.f && s_first_r == -2 && (d->gif = heap_caps_malloc(GIF_PEND, MALLOC_CAP_SPIRAM))) {
            char still[64];
            path_of(seq, still, sizeof(still));
            anim_room();   // (its blocks are taken now, before the picture comes in)
            s_anim_made = draw_anim_stream(gif_in, d, ANIM_DIR, still, &s_anim, anim_first, (void *)(uintptr_t)seq);
            if (s_anim.canvas) s_anim_made = false;   // from its file, once it's all here (anim_frames)
            heap_caps_free(d->gif);
            d->gif = NULL;
        }
        while (dl_more(d)) {}   // a still; or what's left of a GIF
        k = d->k;
        *got = draw_scan_done(&d->sc);
        heap_caps_free(out);
        if (d->sk.f && fclose(d->sk.f) != 0 && *got) { *got = false; d->sk.why = ", couldn't write it to the SD card"; }
        if (*got && d->sk.f) {   // over the old one of that number (FAT won't rename onto a file)
            unlink(p);
            if (rename(tmp, p) != 0) { *got = false; d->sk.why = ", couldn't write it to the SD card"; }
        }
        if (d->sk.f && !*got) unlink(tmp);
        if (*got && d->sk.f && !anim) {   // kept in the Gallery too, its thumbnail made once (22 Dec)
            char name[DRAW_SUBJECT_MAX + 1] = "";
            portENTER_CRITICAL(&s_mux);
            drawing_t *dd = find(seq);
            if (dd) memcpy(name, dd->subject, sizeof(name));
            portEXIT_CRITICAL(&s_mux);
            if (name[0] >= 'a' && name[0] <= 'z') name[0] -= 32;   // "a fox" -> "A fox"
            uint32_t gid = gallery_add(p, name);
            portENTER_CRITICAL(&s_mux);
            if ((dd = find(seq))) dd->gid = gid;
            portEXIT_CRITICAL(&s_mux);
        }
        if (*got) {   // a new picture: the no-card copy of the last one goes
            heap_caps_free(s_ram);
            s_ram = NULL;
            s_ram_seq = 0;
        }
        if (*got && !d->sk.f) {   // no SD card: held, its own size, till the next drawing
            s_ram = heap_caps_realloc(d->sk.ram, d->sc.n, MALLOC_CAP_SPIRAM);
            if (!s_ram) s_ram = d->sk.ram;
            s_ram_n = d->sc.n;
            s_ram_seq = seq;
            portENTER_CRITICAL(&s_mux);
            drawing_t *rd = find(seq);
            if (rd) rd->ram = true;
            portEXIT_CRITICAL(&s_mux);
        } else heap_caps_free(d->sk.ram);
        if (*got) *bytes = (int)d->sc.n;
        // why a 200 brought no picture, in the use log (22 Dec: two "failed, 200 ... 0 KB" with no reason)
        s_why = *got ? "" : d->sk.why ? d->sk.why : draw_scan_why(&d->sc, k < 0);
        if (!*got) ESP_LOGW(TAG, "the answer brought no picture%s (%u bytes in)", s_why, (unsigned)d->sc.n);
        // what came, per drawing (22 Dec drawn at 78 KB, 7:51 one past 192 KB): does OpenAI skip jpeg sometimes?
        use_log("drawing answer: %lld KB long, read %lld KB (%lld left), %u B decoded, %02X%02X%02X%02X %s, format %s",
                d->clen / 1024, d->rx / 1024, d->left / 1024, (unsigned)d->sc.n, d->sc.head[0], d->sc.head[1], d->sc.head[2], d->sc.head[3],
                draw_magic(&d->sc), d->fmt.v[0] ? d->fmt.v : "not seen");
        // which part of the wait is whose (29 Dec: a moving one took 50-107 s, OpenAI and the download in one number)
        use_log("drawing time: OpenAI %.1f s, download %.1f s%s; its stack left %u of %d", (t_answer - t_ask) / 1000.0, (now_ms() - t_answer) / 1000.0,
                d->call ? " (paced for the call)" : "", (unsigned)uxTaskGetStackHighWaterMark(NULL), DRAW_STACK);
        // cut off once it was shown: what came of it stays (another ask would be paid for, for a drawing already here)
        if (!*got && s_first_r != -2 && !cancelled(seq)) { *got = true; *bytes = (int)d->sc.n; }
        if (ed && *got && !d->sc.bad && draw_scan_complete(&d->sc) && d->k > 0) { s_tail = c; s_tail_rx = d->rx; }   // read on once it's shown
        heap_caps_free(d);
    } else if (status > 0) {   // an error's JSON (its code says whether it was refused); never logged whole
        int n = 0;
        while (n < CHUNK && (k = esp_http_client_read(c, s_chunk + n, CHUNK - n)) > 0) n += k;
        s_chunk[n] = 0;
    }
    sock_set(-1);
    if (s_tail != c) esp_http_client_cleanup(c);
    return status;
}
// What a change used, for the month's $15 count: OpenAI says so at the very end of its answer, past megabytes nobody
// needs. Read only once the picture is shown, in a call at the call's own pace, and dropped the moment anything else is
// asked of this task (the bridge then counts its estimate). One "drawing paid" line per change that may have been paid
static void paid(bool anim)
{
    if (s_use.done) use_log("drawing paid: %s change, text %ld image %ld out %ld", anim ? "moving" : "still", s_use.text_in, s_use.image_in, s_use.out);
    else use_log("drawing paid: %s change, not read", anim ? "moving" : "still");
    month_spend(s_use.done ? MO_CHANGE_OF(s_use.text_in, s_use.image_in, s_use.out) : MO_CHANGE);
}
static bool s_tail_anim;
static void tail_read(void)
{
    esp_http_client_handle_t c = s_tail;
    if (!c) return;
    int64_t t0 = now_ms();
    bool in_call = live_busy();
    esp_http_client_set_timeout_ms(c, 3000);
    while (!s_use.done && s_tail_rx < DRAW_USAGE_MOST && now_ms() - t0 < DRAW_USAGE_MS && !atomic_load(&s_job_draw) && !atomic_load(&s_job_open) &&
           !atomic_load(&s_job_show) && !atomic_load(&s_job_gid)) {
        bool call = live_busy();
        if (call && !in_call) break;     // a call starting: its memory first
        int k = esp_http_client_read(c, s_chunk, draw_read_chunk(call, CHUNK));
        if (k <= 0) break;
        s_tail_rx += k;
        draw_usage_feed(&s_use, s_chunk, k);
        if (call) vTaskDelay(pdMS_TO_TICKS(draw_read_gap_ms(true)));
    }
    s_tail = NULL;
    esp_http_client_cleanup(c);
    paid(s_tail_anim);
    ESP_LOGI(TAG, "a change's usage: %s after %ld KB more", s_use.done ? "read" : "not read", s_tail_rx / 1024);
}

// Room for the bubble's parts: what can be rebuilt goes first (the Alerts picture and words made ahead, other cards'
// pixels: one card holds pixels at a time anyway), then once more
static bool card_pic_alloc(media_pic_t *m, int r)
{
    if (media_pic_alloc(m, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, r, MEDIA_BUBBLE_TAIL)) return true;
    watch_warm_free();
    nav_chat_media_drop_all();
    return media_pic_alloc(m, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, r, MEDIA_BUBBLE_TAIL);
}
static void noroom(uint32_t seq, int r, bool never)   // the draw task: no room (never: it won't decode); when next
{
    int64_t now = now_ms();
    portENTER_CRITICAL(&s_mux);
    if (s_nr.seq != seq) s_nr = (typeof(s_nr)){ .seq = seq, .since = now, .wait = NOROOM_FIRST_MS };
    else s_nr.wait = s_nr.wait * 2 > NOROOM_MAX_MS ? NOROOM_MAX_MS : s_nr.wait * 2;
    s_nr.next = now + s_nr.wait;
    if (never || now - s_nr.since >= NOROOM_GIVEUP_MS) { s_nr.gave_up = true; s_nr.next = INT64_MAX; }   // till a tap or a kick
    bool log = !s_nr.logged;
    s_nr.logged = true;
    portEXIT_CRITICAL(&s_mux);
    if (log && !never)
        use_log("drawing %u: no room for its card picture (%u KB in 4 parts, the largest %u KB; PSRAM free %u KB, largest %u KB): trying again calmly",
                (unsigned)seq, (unsigned)(media_pic_bytes(MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, r, MEDIA_BUBBLE_TAIL) / 1024),
                (unsigned)(media_pic_largest(MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, r, MEDIA_BUBBLE_TAIL) / 1024),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
typedef struct { media_pic_t *m; int r; } rows_ctx_t;
static void put_row(void *ctx, int y, const uint16_t *row)
{
    rows_ctx_t *c = ctx;
    media_pic_put_row(c->m, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, c->r, MEDIA_BUBBLE_TAIL, y, row);
}
static bool picture_over(uint32_t seq, int r)   // over its enlarged preview, in the bubble's own parts. false: it has none
{
    char id[16];
    media_pic_t m;
    id_of(seq, id, sizeof(id));
    if (!nav_chat_drawing_lend(id, &m)) return false;
    int jn = 0;
    int64_t t = now_ms();
    uint8_t *jpg = jpeg_get(seq, &jn);
    rows_ctx_t c = { &m, r };
    bool ok = jpg && camplay_decode_rows(jpg, jn, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, put_row, &c);
    bool its = nav_chat_drawing_lent(id, &m, jpg != NULL);   // (one that won't decode keeps what it has: never asked again)
    if (!jpg) { noroom(seq, r, false); return true; }        // the preview stays, tried again calmly
    jpeg_drop(jpg);
    portENTER_CRITICAL(&s_mux);
    if (s_nr.seq == seq) s_nr = (typeof(s_nr)){ 0 };
    portEXIT_CRITICAL(&s_mux);
    use_log("drawing %u: bubble picture %s over its preview, %d KB in %d ms (PSRAM free %u KB, largest %u KB)", (unsigned)seq,
            !ok ? "failed" : its ? "made" : "made, let go meanwhile", jn / 1024, (int)(now_ms() - t),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    return true;
}
static void show_card_picture(uint32_t seq)   // its JPEG (the SD card, read for the moment) into the card's picture
{
    int r = nav_chat_bubble_r();
    if (picture_over(seq, r)) return;
    media_pic_t m;
    if (!card_pic_alloc(&m, r)) { noroom(seq, r, false); return; }   // (taken before the JPEG: the bigger ask first)
    int jn = 0;
    int64_t tr = now_ms();
    bool from_ram = s_ram && s_ram_seq == seq;
    uint8_t *jpg = jpeg_get(seq, &jn);
    int read_ms = (int)(now_ms() - tr);
    if (!jpg) { media_pic_free(&m); ESP_LOGW(TAG, "drawing %u: no JPEG to show", (unsigned)seq); noroom(seq, r, false); return; }
    int64_t t0 = now_ms();
    rows_ctx_t c = { &m, r };   // the picture's middle rows decoded straight into the bubble's parts
    bool ok = camplay_decode_rows(jpg, jn, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, put_row, &c);
    jpeg_drop(jpg);   // decoded: the JPEG goes at once
    if (ok) {
        card_pic_set(&m);
        atomic_store(&s_bind, seq);
        portENTER_CRITICAL(&s_mux);
        if (s_nr.seq == seq) s_nr = (typeof(s_nr)){ 0 };   // room again: the calm tries are over
        portEXIT_CRITICAL(&s_mux);
    } else {
        media_pic_free(&m);
        use_log("drawing: its JPEG didn't decode (%d bytes)", jn);
        noroom(seq, r, true);   // never will: its card says so ("Tap to show the drawing") rather than wait
    }
    use_log("drawing %u: bubble picture %s, %s %d KB in %d ms, decode %d ms (PSRAM free %u KB, largest %u KB)", (unsigned)seq,
            ok ? "made" : "failed", from_ram ? "kept JPEG" : "SD read", jn / 1024, read_ms, (int)(now_ms() - t0),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}

// The screen test's GIF (owner OK'd the animated drawings card, 23 Dec: tried with a sample, no paid request): the
// Mac's bridge hands over a GIF a Mac tool left for it (/draw/test, TEST_PIECE bytes a piece), written as ANIM_GIF as
// an answer's would be. false: none there, or the SD card wouldn't take it
#define TEST_PIECE (48 * 1024)
static bool test_gif(void)
{
    char *buf = heap_caps_malloc(TEST_PIECE + 16, MALLOC_CAP_SPIRAM), path[40];   // (+16: the reader keeps a byte for a 0)
    FILE *f = buf && storage_ready() ? fopen(ANIM_GIF, "wb") : NULL;
    int total = 0, n = 0;
    for (int part = 0; f && part < 64; part++) {
        snprintf(path, sizeof(path), "/draw/test?part=%d", part);
        n = watch_request(path, false, buf, TEST_PIECE + 16, 8000);
        if (n <= 0 || fwrite(buf, 1, n, f) != (size_t)n) break;
        total += n;
        if (n < TEST_PIECE) { n = 0; break; }   // the last piece
    }
    bool ok = f && fclose(f) == 0 && total > 6 && n == 0;
    heap_caps_free(buf);
    if (!ok) unlink(ANIM_GIF);
    use_log("drawing test: %s GIF from the Mac, %d KB", ok ? "a" : "no", total / 1024);
    return ok;
}

// An animated drawing's GIF (ANIM_GIF) made into frames: frame 0 is the drawing's still (path_of: its card and full
// screen as any drawing's), kept in the Gallery, and the frames move in beside it there (gallery/a<number>); the GIF
// goes. false: not even frame 0 came out. A short clip (it stopped part way) plays what it has
static int full_show(uint32_t, bool);   // (below: full screen through the player)
// Frame 0 on the card: the drawing shown now, as any drawing (its card, full screen), the rest made behind it; it moves
// once they're all there (cam_alert_anim_late). s_first_r -2: not shown this way
static int64_t s_first_at;                // when it was on the screen: the wait ends there (the next one's estimate)
static int s_first_kb;                    // and how much of the answer that took
static void reveal_now(uint32_t seq)
{
    s_first_kb = atomic_load(&s_dl_rx) / 1024;
    portENTER_CRITICAL(&s_mux);
    s_pending_ms = now_ms();
    portEXIT_CRITICAL(&s_mux);
    atomic_store(&s_pending, seq);     // the pill stays on till its picture is in the chat
    event(seq, DE_PICTURE, DRAW_OK);   // its JPEG is on the SD card already (ask, or frame 0)
    s_first_r = full_show(seq, true);  // full screen first; its card goes in under it (draw_tick)
    s_first_at = now_ms();
}
static void shown(uint32_t seq, int r);
static void anim_first(void *arg)
{
    uint32_t seq = (uint32_t)(uintptr_t)arg;
    atomic_store(&s_now, 0);             // shown: a change asked for now waits its turn, it doesn't replace this one
    if (cancelled(seq)) return;          // replaced just before: never shown
    reveal_now(seq);
    shown(seq, s_first_r);
}
static bool s_nokeep;                     // the practice's: never into the real Gallery
// A moving one's frames need about 200 KB of PSRAM in a few blocks, and the chat's drawings hold up to 217 KB each (30 Dec:
// the third in a call found no room, and what had been paid for was gone). Those are extras, read again from the SD card
// once they're seen: they go before its frames are made
#define ANIM_ROOM (320 * 1024)
static void anim_room(void)
{
    size_t was = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    if (was >= ANIM_ROOM) return;
    nav_chat_drawing_drop_all();
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < ANIM_ROOM) gallery_talk_give();
    use_log("drawing: the chat's pictures let go for a moving one's frames (PSRAM largest %u KB, then %u KB)", (unsigned)(was / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
static bool anim_noroom(const draw_anim_t *a) { return a->frames == 0 && strstr(a->why, "no room") != NULL; }
// Its frames into the Gallery beside its still: its number there, dir where they are now (0: they stay in ANIM_DIR)
static uint32_t anim_into_gallery(const char *still, char *name, char *dir, size_t n)
{
    if (name[0] >= 'a' && name[0] <= 'z') name[0] -= 32;
    uint32_t gid = gallery_add(still, name);
    if (!gid) return 0;
    snprintf(dir, n, STORAGE_ROOT "/puffs/gallery/a%08u", (unsigned)gid);
    draw_anim_remove(dir);   // (a stale one by that number)
    if (rename(ANIM_DIR, dir) != 0) return 0;
    gallery_mark_anim(gid);
    return gid;
}
// One whose frames couldn't be made even so: its GIF stays on the SD card, its name beside it, and goes into the Gallery
// once there's room, after a restart too (kept_make). Never deleted before that, never asked for (or paid) again
#define KEPTDIR DRAWDIR "/kept"
#define KEPTS   16
static uint32_t s_kept_seq[KEPTS];        // whose card each one is, since the last restart
static uint32_t s_kept_not;               // bit per slot: failed for more than room, not tried again before a restart
static atomic_bool s_kept_any = true, s_job_kept;   // (looked for once after a restart)
static void kept_path(int i, const char *end, char *p, size_t n) { snprintf(p, n, KEPTDIR "/%02d.%s", i, end); }
static void anim_keep(uint32_t seq, const char *name)
{
    char p[64];
    mkdir(KEPTDIR, 0775);
    for (int i = 0; i < KEPTS; i++) {
        kept_path(i, "gif", p, sizeof(p));
        if (access(p, F_OK) == 0) continue;
        if (rename(ANIM_GIF, p) != 0) break;
        s_kept_seq[i] = seq;
        s_kept_not &= ~(1u << i);
        kept_path(i, "txt", p, sizeof(p));
        FILE *f = fopen(p, "wb");
        if (f) { fputs(name, f); fclose(f); }
        atomic_store(&s_kept_any, true);
        use_log("drawing %u: its GIF kept on the SD card (%d), into the Gallery once there's room", (unsigned)seq, i);
        return;
    }
    use_log("drawing %u: its GIF couldn't be kept", (unsigned)seq);
}
static bool kept_take(uint32_t seq)       // its card tapped again: that GIF, not a new one
{
    char p[64];
    for (int i = 0; i < KEPTS; i++) {
        if (!seq || s_kept_seq[i] != seq) continue;
        kept_path(i, "gif", p, sizeof(p));
        unlink(ANIM_GIF);
        s_kept_seq[i] = 0;
        if (rename(p, ANIM_GIF) != 0) return false;
        kept_path(i, "txt", p, sizeof(p));
        unlink(p);
        return true;
    }
    return false;
}
static void kept_make(void)               // the draw task, nobody talking: the first one kept
{
    char p[64], t[64], still[64], dir[64], name[DRAW_SUBJECT_MAX + 1] = "";
    int i = 0;
    for (; i < KEPTS; i++) {
        kept_path(i, "gif", p, sizeof(p));
        if (!(s_kept_not >> i & 1u) && access(p, F_OK) == 0) break;
    }
    if (i == KEPTS) { atomic_store(&s_kept_any, false); return; }
    kept_path(i, "txt", t, sizeof(t));
    FILE *f = fopen(t, "rb");
    if (f) { if (!fgets(name, sizeof(name), f)) name[0] = 0; fclose(f); }
    if (!name[0]) snprintf(name, sizeof(name), "A drawing");
    uint32_t seq = s_kept_seq[i];
    portENTER_CRITICAL(&s_mux);
    if (!find(seq)) seq = 0;
    portEXIT_CRITICAL(&s_mux);
    if (seq) path_of(seq, still, sizeof(still));
    else kept_path(i, "jpg", still, sizeof(still));
    draw_anim_t a;
    anim_room();
    bool ok = draw_anim_convert(p, ANIM_DIR, still, &a, NULL, NULL);
    uint32_t gid = ok ? anim_into_gallery(still, name, dir, sizeof(dir)) : 0;
    if (!seq) unlink(still);
    use_log("drawing kept (%d): %s%s", i, gid ? "in the Gallery now" : "not yet: ", gid ? "" : ok ? "the Gallery didn't take it" : a.why);
    if (!gid) {
        if (ok) draw_anim_remove(ANIM_DIR);
        if (!anim_noroom(&a)) s_kept_not |= 1u << i;
        return;
    }
    char to[80];
    snprintf(to, sizeof(to), "%s/" DRAW_ANIM_GIF, dir);
    rename(p, to);
    unlink(t);
    s_kept_seq[i] = 0;
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d && d->st == DC_FAILED) { d->gid = gid; d->anim = true; d->st = DC_PICTURE; d->dirty = true; }   // its card has it too
    portEXIT_CRITICAL(&s_mux);
}
static int s_frames;                      // how many the one just made has (0: a still)
static bool anim_frames(uint32_t seq, const char *said)
{
    char still[64], name[DRAW_SUBJECT_MAX + 1] = "";
    path_of(seq, still, sizeof(still));
    draw_anim_t a;
    bool live = s_anim_made, ok = live;   // made as it came in; else from its file (the screen test's, one that needs a canvas)
    if (live) a = s_anim;
    else for (int again = 0;; again++) {   // no room: it waits for some, 30 s at most, its bubble still at work
        anim_room();
        ok = draw_anim_convert(ANIM_GIF, ANIM_DIR, still, &a, s_first_r == -2 ? anim_first : NULL, (void *)(uintptr_t)seq);
        if (ok || !anim_noroom(&a) || again == 10 || cancelled(seq)) break;
        if (!again) use_log("drawing %u: %s, waiting for some", (unsigned)seq, a.why);
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
    s_anim_made = false;
    s_frames = ok ? a.frames : 0;
    if (ok) rename(ANIM_GIF, ANIM_DIR "/" DRAW_ANIM_GIF);   // kept with its frames, never made again: an email carries it (25 Dec)
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d) memcpy(name, d->subject, sizeof(name));
    portEXIT_CRITICAL(&s_mux);
    if (!ok && !s_nokeep) anim_keep(seq, name);
    unlink(ANIM_GIF);   // (still here only when it wasn't moved)
    uint32_t gid = 0;
    char dir[64] = "";
    if (ok) {
        gid = s_nokeep ? 0 : anim_into_gallery(still, name, dir, sizeof(dir));
        if (!gid) draw_anim_remove(ANIM_DIR);   // no Gallery: the still alone
    }
    portENTER_CRITICAL(&s_mux);
    if ((d = find(seq))) { d->gid = gid; if (ok || s_first_r != -2) d->anim = gid != 0; if (gid && d->card) d->dirty = true; }   // (its play mark: draw_tick)
    portEXIT_CRITICAL(&s_mux);
    if (gid && s_first_r > 0) {   // shown as its still at frame 0: the player showing it starts its frames now
        char id[16], clip[12];
        id_of(seq, id, sizeof(id));
        clip_of(gid, clip, sizeof(clip));
        cam_alert_anim_late(id, clip);
    }
    // the first real one's numbers (the coordinator's ask): the wait is in the drawing line after this
    use_log("drawing \"%s\": %d of its frames made in %d ms (frame 0 shown at %d ms), %dx%d, %d ms a frame%s%s (PSRAM low %u KB)%s%s", said, a.frames, a.ms,
            a.first_ms, a.w, a.h, a.gap_ms, *a.why ? ", stopped: " : "", a.why, a.psram_low_kb, live ? "; as it came in" : "", ok && !gid ? "; not in the Gallery, so a still" : "");
    use_log("drawing frames: %s %d ms, JPEG encode %d ms, card write %d ms, yields %d ms, GIF decode and the rest %d ms",
            live ? "waiting for it" : "card read", a.read_ms, a.enc_ms, a.write_ms, a.yield_ms, a.ms - a.read_ms - a.enc_ms - a.write_ms - a.yield_ms);
    return ok || s_first_r != -2;   // (shown at its frame 0 already: it stays, as a still, never "couldn't draw that")
}

static bool file_copy(const char *from, const char *to)
{
    char *b = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    FILE *in = b ? fopen(from, "rb") : NULL, *out = in ? fopen(to, "wb") : NULL;
    size_t n = 0, all = 0;
    bool ok = in && out;
    while (ok && (n = fread(b, 1, 4096, in)) > 0) { ok = fwrite(b, 1, n, out) == n; all += n; }
    if (in) fclose(in);
    if (out) ok = fclose(out) == 0 && ok;
    heap_caps_free(b);
    return ok && all > 0;
}
// The practice's change: the picture it's made from, once more, as if OpenAI had sent it back (a moving one: test_gif)
static bool test_change(uint32_t seq, uint32_t from)
{
    char p[64], to[64];
    path_of(seq, to, sizeof(to));
    vTaskDelay(pdMS_TO_TICKS(2500));
    atomic_store(&s_dl_rx, 0);           // and coming in, as one does: 2 s of a made-up answer's bytes
    atomic_store(&s_dl_seq, seq);
    atomic_store(&s_dl_need, 100 * 1024);
    atomic_store(&s_bringing, true);
    for (int i = 1; i <= 20; i++) { vTaskDelay(pdMS_TO_TICKS(100)); atomic_store(&s_dl_rx, i * 5 * 1024); }
    mkdir(DRAWDIR, 0775);
    return gallery_file(from, false, p, sizeof(p)) && file_copy(p, to);
}
// How long they take (draw_logic.h draw_times_t), kept on the SD card with the drawings: read once, written after each
#define TIMES_FILE DRAWDIR "/times"
static void times_read(void)
{
    static bool once;
    if (once || !storage_ready()) return;
    once = true;
    draw_times_t t;
    FILE *f = fopen(TIMES_FILE, "rb");
    if (f && fread(&t, 1, sizeof(t), f) == sizeof(t) && draw_times_ok(&t)) s_times = t;
    if (f) fclose(f);
}
static void times_keep(int kind, int ms, int kb)
{
    draw_times_add(&s_times, kind, ms, kb);
    mkdir(DRAWDIR, 0775);
    FILE *f = storage_ready() ? fopen(TIMES_FILE, "wb") : NULL;
    if (f) { fwrite(&s_times, 1, sizeof(s_times), f); fclose(f); }   // (cut off: draw_times_ok says so, the first values again)
}
#define TEST_EST_MS 5000                 // the practice's: it's 4.5 s of waiting
static int est_of(bool test, bool change, bool moving) { return test ? TEST_EST_MS : draw_times_est(&s_times, draw_time_kind(change, moving)); }
static void draw_one(uint32_t seq)
{
    times_read();
    char subject[DRAW_SUBJECT_MAX + 1] = "", said[DRAW_LOG_CHARS * 4 + 4], change[DRAW_CHANGE_MAX + 1] = "", was[DRAW_SUBJECT_MAX + 1] = "";
    uint32_t from = 0;
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d) memcpy(subject, d->subject, sizeof(subject));
    bool anim = d && d->anim && storage_ready();   // (frames need the SD card: with none, a still)
    bool asked_moving = d && d->anim, was_moving = false;
    bool test = d && d->test;
    uint32_t talk = d ? d->talk : 0;
    if (d) { from = d->from; memcpy(change, d->change, sizeof(change)); d->fell = false; }
    portEXIT_CRITICAL(&s_mux);
    if (!*subject) return;
    draw_log_subject(said, sizeof(said), subject);
    int64_t t0 = now_ms();
    atomic_store(&s_bringing, false);
    atomic_store(&s_dl_need, 0);
    atomic_store(&s_dl_rx, 0);
    s_first_r = -2;
    s_anim_made = false;
    s_first_at = 0;
    s_nokeep = test && from;
    s_tail_anim = anim;
    const edit_t e = { from, was, change };
    const edit_t *ed = from && !test ? &e : NULL;
    if (from) gallery_name(from, was, sizeof(was), &was_moving);
    bool fell = false;
words:;
    int body_n = ed ? draw_edit_head(s_body, sizeof(s_body), was, change, anim)
               : anim ? draw_body_anim(s_body, sizeof(s_body), subject) : draw_body(s_body, sizeof(s_body), subject);
    draw_outcome_t o = DRAW_FAIL;
    int status = 0, tries = 0, bytes = 0;
    if (test && from && !anim) { o = test_change(seq, from) ? DRAW_OK : DRAW_FAIL; status = o == DRAW_OK ? 200 : 0; tries = 1; }
    else if (test) { o = anim && test_gif() ? DRAW_OK : DRAW_FAIL; status = o == DRAW_OK ? 200 : 0; tries = 1; }
    else if (anim && kept_take(seq)) { o = DRAW_OK; status = 200; tries = 1; }   // here already, paid for: its frames alone
    else if (body_n < 0) o = DRAW_FAIL;
    else if (!live_kit_key(s_key, sizeof(s_key))) o = DRAW_NOKEY;   // the Mac hasn't handed over its key yet
    else if (!sync_connected()) o = DRAW_FAIL;
    else if (!month_ok(MO_DRAW)) { o = DRAW_LIMIT; s_why = ", the month's limit"; }
    else
        for (int attempt = 0; attempt < 2 && !cancelled(seq); attempt++) {
            bool unsent, got;
            tries++;
            s_use.done = false;
            atomic_store(&s_now, seq);
            esp_wifi_set_ps(WIFI_PS_NONE);   // full speed while ~1 MB comes in, as an update (a call ending mid-download put
                                             // power save back on; Wi-Fi dropped 11 s later)
            status = ask(seq, s_key, body_n, anim, ed, &unsent, &got, &bytes);
            if (!live_busy() && !talk_busy()) esp_wifi_set_ps(WIFI_PS_MIN_MODEM);   // (a call or ask keeps its own)
            atomic_store(&s_now, 0);
            o = draw_outcome(status, unsent, got, attempt, s_chunk);
            if (o == DRAW_OK && !ed) month_spend(MO_DRAW);   // its picture came (a change: paid)
            if (ed) {   // the picture itself couldn't be changed: from its words instead, once, unless it may be paid for already
                if (!s_tail && (status == 200 || (status == 0 && !unsent))) paid(anim);
                if (o == DRAW_RETRY && !cancelled(seq)) { vTaskDelay(pdMS_TO_TICKS(1500)); continue; }
                if (o != DRAW_OK && !cancelled(seq) && draw_edit_from_words(status, unsent, o == DRAW_REFUSED, o == DRAW_NOKEY)) {
                    use_log("drawing %u: its picture couldn't be changed (%d%s), drawn from its words", (unsigned)seq, status, s_why);
                    ed = NULL;
                    fell = true;
                    portENTER_CRITICAL(&s_mux);
                    if ((d = find(seq))) d->fell = true;
                    portEXIT_CRITICAL(&s_mux);
                    goto words;
                }
                break;
            }
            // cut off on the way in (Wi-Fi dropped): no picture came, so one more ask (a new drawing, paid as one) once
            // Wi-Fi has been back 3 s; never after a refusal, an error code, or a picture that landed
            if (!fell && draw_cut_retry(o == DRAW_FAIL, status, got, s_why, attempt) && !cancelled(seq)) {   // (a change: one that may be paid, never two)
                int up = 0;
                for (int w = 0; w < 300 && up < 30 && !cancelled(seq); w++) {   // 30 s at most
                    up = sync_connected() ? up + 1 : 0;
                    vTaskDelay(pdMS_TO_TICKS(100));
                }
                use_log("drawing %u: cut off on the way in, %s", (unsigned)seq, up >= 30 ? "asked once more" : "Wi-Fi not back: given up");
                if (up >= 30) continue;
                break;
            }
            if (o != DRAW_RETRY || cancelled(seq)) break;
            ESP_LOGW(TAG, "drawing %u: %s, once more", (unsigned)seq, status ? "OpenAI had a problem" : "it couldn't reach OpenAI");
            vTaskDelay(pdMS_TO_TICKS(1500));
        }
    memset(s_key, 0, sizeof(s_key));
    memset(s_body, 0, sizeof(s_body));
    if (o == DRAW_NOKEY && status == 401) live_kit_nudge();   // a new key on the Mac: fetched once it answers
    if (cancelled(seq)) {                // a newer ask took its place: no card, no picture
        unsigned c = seq;
        atomic_compare_exchange_strong(&s_cancel, &c, 0);
        replaced(seq);
        return;
    }
    int wait_ms = (int)(now_ms() - t0);
    s_frames = 0;
    if (o == DRAW_OK && anim && !anim_frames(seq, said)) { o = DRAW_FAIL; s_why = ", its GIF didn't convert"; }
    if (o == DRAW_OK && from)   // (tools/harness/gallery_talk.py: another kind than was asked for is a problem)
        use_log("drawing kind: %s change of a %s one, asked for %s, came %s", test ? "a practice" : "a", was_moving ? "moving" : "still",
                asked_moving ? "moving" : "still", s_frames > 1 ? "moving" : "still");
    use_log("drawing%s \"%s\": %s, %d in %d ms, %d %s, %u KB%s", s_nokeep ? " (practice)" : ed ? (anim ? " (changed, animated)" : " (changed)") : anim ? " (animated)" : "", said, o == DRAW_OK ? "drawn" : o == DRAW_REFUSED ? "refused" : "failed",
            status, wait_ms, tries, tries == 1 ? "try" : "tries", (unsigned)(o == DRAW_OK ? bytes / 1024 : 0), o == DRAW_OK ? "" : s_why);
    if (o != DRAW_OK) {
        event(seq, o == DRAW_REFUSED ? DE_REFUSED : DE_FAIL, o);   // its own bubble says why, in place (draw_fail_text)
        if (from) gallery_talk_count(GT_FAILED);
        live_draw_landed(said, false, false);   // (after its one retry: failed for good) the voice never guesses either way
        return;
    }
    uint32_t gid = 0;
    portENTER_CRITICAL(&s_mux);
    if ((d = find(seq))) gid = d->gid;
    portEXIT_CRITICAL(&s_mux);
    if (talk && gid && gallery_call_drawing() == talk) gallery_call_becomes(gid);   // "this" from here on: the next change and the next email are about it
    if (from) gallery_talk_count(fell ? GT_WORDS : GT_LANDED);
    if (fell) nav_chat_note(DRAW_FROM_WORDS_NOTE, false);
    if (s_first_r == -2) { reveal_now(seq); shown(seq, s_first_r); }   // (an animated one: shown already, at its frame 0)
    s_first_r = -2;
    int est = 0, took = 0, bar = 0;
    portENTER_CRITICAL(&s_mux);
    if ((d = find(seq))) { est = est_of(test, from != 0, asked_moving); took = (int)(s_first_at - d->t0); bar = d->bar.at; }
    portEXIT_CRITICAL(&s_mux);
    // (tools/harness/gallery_talk.py: the estimate against what it took; drawn from its words: neither a change nor a new one)
    if (est) use_log("drawing estimate: %s %s, said %d.%d s, took %d.%d s, %d KB in; its bar at %d of 1000%s", from ? "changed" : "new", asked_moving ? "moving" : "still",
                     est / 1000, est / 100 % 10, took / 1000, took / 100 % 10, s_first_kb, bar, test ? " (practice, not counted)" : fell ? " (from its words, not counted)" : "");
    if (est && !test && !fell && !s_nokeep) times_keep(draw_time_kind(from != 0, asked_moving), took, s_first_kb);
}
// The bubble's picture from the one just decoded for full screen, scaled once, before that slides in: it's there as full
// screen slides away (30 Dec). Only with AHEAD_FLOOR
// left after it, and a moving one's second frame buffer: else its small picture shows (always made here, 11 KB), and the
// whole one comes from the SD card after
#define AHEAD_FLOOR (200 * 1024)
static void bubble_ahead(const char *id, const uint16_t *px, int side, bool anim)
{
    nav_chat_drawing_small(id, px, side);
    if (nav_chat_camera_has_px(id)) return;
    int r = nav_chat_bubble_r();
    size_t need = media_pic_bytes(MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, r, MEDIA_BUBBLE_TAIL), room = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (room < need + AHEAD_FLOOR) return;
    if (anim && !camplay_fits(room - need, heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), CAM_ALERT_PX, 1)) return;
    media_pic_t m;
    if (!media_pic_alloc(&m, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, r, MEDIA_BUBBLE_TAIL)) return;   // (nothing let go for it)
    media_pic_make(&m, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, r, MEDIA_BUBBLE_TAIL, 24, px, side);   // (its shape: made again as it's bound)
    card_pic_set(&m);
}
static void bind_ahead(uint32_t seq)   // the draw task, full screen up: that picture to its card (draw_tick)
{
    portENTER_CRITICAL(&s_mux);
    bool made = media_pic_ok(&s_card_pic);   // (full_show began with none: it's this one's)
    portEXIT_CRITICAL(&s_mux);
    if (made) atomic_store(&s_bind, seq);
}
static void shown(uint32_t seq, int r)   // full screen was asked for: what its bubble does now (r: full_show's answer)
{
    if (r > 0) { atomic_store(&s_full, seq); bind_ahead(seq); return; }
    if (r == 0) atomic_store(&s_nofull, seq);   // (its reveal: once the call or ask is over)
    show_card_picture(seq);   // the bubble first after all
}

// Full screen through the camera player, its own buffer: 1 up, 0 no room, -1 nothing to show. Room first: what can be
// rebuilt goes (cam_alert_make_room: the pal's frames, the Alerts face's pictures, the cards' pixels, as the player does
// once it lands; then the Alerts picture and words made ahead), then 464 px, else 352 px (a tap's ladder too), trying
// for up to FULL_WAIT_MS while the pal's frames let go
#define FULL_WAIT_MS 1000
static uint16_t *full_px_now(int *side)   // at once, nothing let go: NULL when there isn't room as things are
{
    size_t free_now, largest;
    bigbuf_room_pic(&free_now, &largest);   // a big block let go (the face's, the Alerts picture's) is taken as it is
    int s = camplay_fits(free_now, largest, CAM_ALERT_PX, 1) ? CAM_ALERT_PX : CAM_STILL_PX;
    uint16_t *px = bigbuf_get_pic((size_t)s * s * 2 + 16, false);
    if (px) *side = s;
    return px;
}
static uint16_t *full_px(int *side)
{
    for (int waited = 0;; waited += 50) {
        size_t free_now, largest;
        bigbuf_room_pic(&free_now, &largest);
        int s = camplay_fits(free_now, largest, CAM_ALERT_PX, 1) ? CAM_ALERT_PX : CAM_STILL_PX;   // as a camera still's
        uint16_t *px = bigbuf_get_pic((size_t)s * s * 2 + 16, false);
        if (px) { *side = s; return px; }
        if (waited >= FULL_WAIT_MS) return NULL;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
static int full_show(uint32_t seq, bool reveal)
{
    char subject[DRAW_SUBJECT_MAX + 1] = "", id[16];
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d) memcpy(subject, d->subject, sizeof(subject));
    portEXIT_CRITICAL(&s_mux);
    id_of(seq, id, sizeof(id));
    // The bubble keeps its picture when there's room as it is (22 Dec: a tap on a picture turned its bubble black for some seconds:
    // its 217 KB was let go first,
    // every time, and made again from the SD card after). Only when there isn't: the other drawings' pictures, then its own.
    card_pic_set(NULL);   // (one decoded but not yet on its card)
    int side = 0;
    uint16_t *px = full_px_now(&side);
    if (!px || side != CAM_ALERT_PX) {
        if (px) { bigbuf_put(px); px = NULL; }   // (for the bigger one, if letting the others go makes room)
        nav_chat_drawing_drop_others(id);
        px = full_px_now(&side);
    }
    if (!px) {
        nav_chat_drawing_drop_all();   // one decoded drawing at a time (21 Dec: no room to open after a call)
        use_log("drawing %u: its bubble's picture let go for full screen (no room otherwise)", (unsigned)seq);
    }
    cam_alert_make_room(true);
    if (!px) px = full_px(&side);
    if (!px) {
        cam_alert_make_room(false);
        unsigned blk = (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024);
        if (reveal) use_log("drawing %u: later (no room for 352 px: PSRAM largest %u KB)", (unsigned)seq, blk);
        else use_log("drawing: no room to open it (PSRAM largest %u KB)", blk);
        return 0;
    }
    int jn = 0;
    uint8_t *jpg = jpeg_get(seq, &jn);   // read for the moment, after the picture's buffer (the bigger one) is taken
    if (!jpg) { bigbuf_put(px); cam_alert_make_room(false); use_log("drawing: nothing to open (no JPEG on the SD card)"); return -1; }
    // the peak: the full-screen picture and its JPEG both held
    unsigned peak_free = (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
    unsigned peak_blk = (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024);
    bool ok = camplay_decode_scaled(jpg, jn, px, side);
    jpeg_drop(jpg);   // decoded: the JPEG goes at once
    if (!ok) { bigbuf_put(px); cam_alert_make_room(false); use_log("drawing: its JPEG didn't decode"); return -1; }
    portENTER_CRITICAL(&s_mux);
    drawing_t *da = find(seq);
    bool anim = da && da->anim;
    uint32_t gid = anim ? da->gid : 0;
    portEXIT_CRITICAL(&s_mux);
    bubble_ahead(id, px, side, anim);
    atomic_store(&s_up_seq, seq);
    char clip[12];
    clip_of(gid, clip, sizeof(clip));
    cam_alert_set_anim(id, gid ? clip : NULL);   // an animated one loops over its still
    if (reveal) {   // stays up till a tap or a swipe (22 Dec), in a call too
        atomic_store(&s_revealed, seq);
        cam_alert_reveal(id, subject, px, side);
        use_log("drawing %u: revealed%s, %d px (PSRAM at its peak: free %u KB, largest %u KB)", (unsigned)seq,
                live_busy() ? " in the call" : "", side, peak_free, peak_blk);
    } else cam_alert_picture(id, subject, px, side);   // the player's now
    return 1;
}
static void open_one(uint32_t seq)   // a tap, or a reveal put off (no room in a call, or a player was up)
{
    bool reveal = atomic_exchange(&s_reveal, 0) == seq;   // (taken either way)
    int r = full_show(seq, reveal);
    if (r > 0) bind_ahead(seq);   // (its bubble's had gone)
    if (r == 0 && reveal) {   // still no room: once the call or ask is over
        char id[16];
        id_of(seq, id, sizeof(id));
        nav_chat_drawing_reveal_later(id);
    }
}

static void open_gid(uint32_t gid)   // the drawing they talk about, tapped in Messages: from the Gallery's own file
{
    char p[64], id[16], clip[12], name[DRAW_SUBJECT_MAX + 1] = "";
    bool anim = false;
    int side = 0;
    FILE *f = gallery_name(gid, name, sizeof(name), &anim) && gallery_file(gid, false, p, sizeof(p)) ? fopen(p, "rb") : NULL;
    long len = f && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (len <= 4 || len > DRAW_RAM_MAX || fseek(f, 0, SEEK_SET) != 0) { if (f) fclose(f); use_log("drawing: nothing to open (not on the SD card)"); return; }
    uint16_t *px = full_px_now(&side);
    if (!px) nav_chat_drawing_drop_all();
    cam_alert_make_room(true);
    if (!px) px = full_px(&side);
    uint8_t *jpg = px ? heap_caps_malloc(len, MALLOC_CAP_SPIRAM) : NULL;
    bool ok = jpg && fread(jpg, 1, len, f) == (size_t)len && camplay_decode_scaled(jpg, (int)len, px, side);
    fclose(f);
    heap_caps_free(jpg);
    if (!ok) { if (px) bigbuf_put(px); cam_alert_make_room(false); use_log("drawing: %s", px ? "its JPEG didn't open" : "no room to open it"); return; }
    snprintf(id, sizeof(id), "mine%u", (unsigned)gid);
    clip_of(gid, clip, sizeof(clip));
    cam_alert_set_anim(id, anim ? clip : NULL);
    cam_alert_picture(id, name, px, side);
}
void draw_open_gallery(uint32_t gid) { atomic_store(&s_job_gid, gid); }
bool draw_load_mine(uint32_t gid)
{
    if (atomic_load(&s_task_on) || draw_busy()) return false;   // (one being made takes the task for its whole wait)
    atomic_store(&s_job_mine, gid);
    return true;
}

static void while_it_comes(void)   // the draw task, between two pieces of a drawing that's already shown
{
    uint32_t seq;
    if ((seq = atomic_exchange(&s_job_open, 0))) open_one(seq);
    else if ((seq = atomic_exchange(&s_job_show, 0))) show_card_picture(seq);
}

static void draw_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t seq;
        atomic_store(&s_drawing, true);   // before the job is taken: draw_busy never blinks off between them
        if ((seq = atomic_exchange(&s_job_draw, 0))) {
            call_mem_draw(true);
            draw_one(seq);
            call_mem_draw(false);
            atomic_store(&s_drawing, false);
            tail_read();
            continue;
        }
        atomic_store(&s_drawing, false);
        if ((seq = atomic_exchange(&s_job_open, 0))) open_one(seq);
        else if ((seq = atomic_exchange(&s_job_show, 0))) show_card_picture(seq);
        else if ((seq = atomic_exchange(&s_job_gid, 0))) open_gid(seq);
        else if ((seq = atomic_exchange(&s_job_mine, 0))) gallery_talk_mine_load(seq);
        else if (atomic_exchange(&s_job_kept, false)) kept_make();
        else break;
    }
    atomic_store(&s_task_on, false);   // a job posted meanwhile: draw_tick starts the task again
    vTaskDeleteWithCaps(NULL);
}

// ---- any task
static bool start(const char *subject, bool animated, bool test);
static bool begin(const char *s, bool anim, bool test, const char *added, bool again, uint32_t from, const char *change);
static bool start_as(const char *subject, bool animated, bool test, const char *added);
// what the voice is told about its last draw call (draw_reply_text), and the one drawing waiting its turn (s_mux)
static EXT_RAM_BSS_ATTR char s_reply[360];
static EXT_RAM_BSS_ATTR struct { bool on; bool anim; char subject[DRAW_SUBJECT_MAX + 1]; char added[48]; char change[DRAW_CHANGE_MAX + 1]; } s_q;
const char *draw_reply(void) { return s_reply; }
bool draw_start(const char *subject) { return start(subject, false, false); }
bool draw_start_anim(const char *subject, bool animated) { return start(subject, animated, false); }
bool draw_test_gif(const char *subject) { return start(subject, true, true); }
static bool start(const char *subject, bool animated, bool test) { return start_as(subject, animated, test, NULL); }
static bool start_as(const char *subject, bool animated, bool test, const char *added_in)
{
    char s[DRAW_SUBJECT_MAX + 1];
    if (!draw_subject_clean(s, sizeof(s), subject)) { draw_reply_text(s_reply, sizeof(s_reply), DR_NOT, ""); return false; }
    // a second ask while one draws: the same picture is left alone, a change to it is drawn again
    // merged ("Adding ..."), a different picture waits its turn (one at most). In doubt, the one drawing is kept
    char added[48] = "";
    if (added_in) snprintf(added, sizeof(added), "%s", added_in);
    uint32_t cur = !test && !added_in && draw_busy() ? s_seq : 0;
    draw_kind_t kind = DK_NEW;
    if (cur) {
        char cs[DRAW_SUBJECT_MAX + 1] = "";
        portENTER_CRITICAL(&s_mux);
        drawing_t *c = find(cur);
        if (c) memcpy(cs, c->subject, sizeof(cs));
        portEXIT_CRITICAL(&s_mux);
        kind = cs[0] ? draw_kind(cs, s, added, sizeof(added)) : DK_NEW;
        bool can = cur == atomic_load(&s_now) || cur == atomic_load(&s_job_draw);   // still being asked: it can start over
        use_log("drawing %u: asked again while it draws: %s%s", (unsigned)cur, kind == DK_SAME ? "the same, left alone" :
                kind == DK_CHANGE ? (can ? "a change, drawn again" : "a change, after it lands") : "a different one, waits its turn", "");
        if (kind == DK_SAME) { draw_reply_text(s_reply, sizeof(s_reply), DR_SAME, s); return true; }
        if (kind == DK_NEW || !can) {
            char qs[DRAW_SUBJECT_MAX + 1] = "", qa[48] = "";
            portENTER_CRITICAL(&s_mux);
            if (s_q.on) memcpy(qs, s_q.subject, sizeof(qs));
            portEXIT_CRITICAL(&s_mux);
            // a change to the one waiting takes its place (29 Dec: the third change in a row was turned away)
            bool newer = qs[0] && draw_kind(qs, s, qa, sizeof(qa)) != DK_NEW;
            portENTER_CRITICAL(&s_mux);
            bool full = s_q.on && !newer;
            if (!full) {
                s_q.on = true;
                s_q.change[0] = 0;
                s_q.anim = animated || draw_anim_intent(s);
                memcpy(s_q.subject, s, sizeof(s));
                snprintf(s_q.added, sizeof(s_q.added), "%s", kind == DK_CHANGE ? added : "");
            }
            portEXIT_CRITICAL(&s_mux);
            draw_reply_text(s_reply, sizeof(s_reply), full ? DR_FULL : DR_QUEUED, s);
            return !full;
        }
    }
    return begin(s, animated || draw_anim_intent(s), test, added, cur != 0, 0, "");
}
// The drawing begins, in place of one waiting or being asked. from, change: made from that Gallery drawing
static bool begin(const char *s, bool anim, bool test, const char *added, bool again, uint32_t from, const char *change)
{
    uint32_t waiting = atomic_exchange(&s_job_draw, 0), asking = atomic_load(&s_now);
    if (!waiting && !asking && draw_busy()) { draw_reply_text(s_reply, sizeof(s_reply), DR_NOT, s); return false; }   // landing
    if (waiting) replaced(waiting);      // not begun: simply dropped
    if (asking) {                        // being drawn: its connection is shut, its task drops it (draw_one)
        atomic_store(&s_cancel, asking);
        int fd = -1;
        portENTER_CRITICAL(&s_mux);
        if (s_sock >= 0) { fd = s_sock; s_sock_held = true; }
        portEXIT_CRITICAL(&s_mux);
        if (fd >= 0) {
            shutdown(fd, SHUT_RDWR);     // the waiting read returns at once
            portENTER_CRITICAL(&s_mux);
            s_sock_held = false;
            portEXIT_CRITICAL(&s_mux);
        }
    }
    uint32_t seq = 0;
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = &s_d[0];
    for (int i = 1; i < DRAWS; i++) if (s_d[i].seq < d->seq) d = &s_d[i];   // a free one, else the oldest
    seq = ++s_seq;
    *d = (drawing_t){ .seq = seq, .st = DC_NONE, .anim = anim, .test = test, .t0 = now_ms(), .from = from,
                       .talk = test ? 0 : gallery_call_drawing() };
    strlcpy(d->subject, s, sizeof(d->subject));
    strlcpy(d->change, change, sizeof(d->change));
    if (from) draw_ring_line(d->line, sizeof(d->line), "Your change:", change);
    else if (added[0]) draw_ring_line(d->line, sizeof(d->line), "Adding", added);
    else draw_ring_line(d->line, sizeof(d->line), "Drawing", s);
    portEXIT_CRITICAL(&s_mux);
    event(seq, DE_START, DRAW_OK);
    draw_reply_text(s_reply, sizeof(s_reply), from ? DR_EDIT : added[0] && again ? DR_CHANGED : DR_STARTED, s);
    char said[DRAW_LOG_CHARS * 4 + 4];
    draw_log_subject(said, sizeof(said), s);
    ESP_LOGI(TAG, "drawing %u: \"%s\"", (unsigned)seq, said);
    return true;
}

// A change in a talk that began over a drawing. One still being made takes the new one too (both, from the same picture);
// one just landing is changed next. Asked twice in the same words: left alone
typedef struct { char c[DRAW_CHANGE_MAX + 1], all[DRAW_CHANGE_MAX + 1], before[DRAW_CHANGE_MAX + 1], name[DRAW_SUBJECT_MAX + 1], s[DRAW_SUBJECT_MAX + 1]; } change_t;
static bool start_change(change_t *b, const char *subject, bool animated, const char *change);
bool draw_start_change(const char *subject, bool animated, const char *change)
{
    change_t *b = heap_caps_calloc(1, sizeof(*b), MALLOC_CAP_SPIRAM);   // 1.1 KB: the main task asks too, 1,032 bytes were left of its stack (29 Dec)
    if (!b) { draw_reply_text(s_reply, sizeof(s_reply), DR_FULL, ""); return false; }
    bool ok = start_change(b, subject, animated, change);
    heap_caps_free(b);
    return ok;
}
static bool start_change(change_t *b, const char *subject, bool animated, const char *change)
{
    char *c = b->c, *all = b->all, *name = b->name, *s = b->s, *before = b->before;
    const size_t csz = sizeof(b->c), nsz = sizeof(b->name);
    draw_change_join(c, csz, "", change);
    uint32_t from = gallery_call_drawing(), cur = draw_busy() ? s_seq : 0;
    bool moving = false;
    if (!c[0] || !from) return start(subject, animated, false);
    drawing_t *d;
    uint32_t cfrom = 0;
    portENTER_CRITICAL(&s_mux);
    if (cur && (d = find(cur))) { cfrom = d->from; moving = d->anim; memcpy(before, d->change, csz); }
    portEXIT_CRITICAL(&s_mux);
    bool can = cur && (cur == atomic_load(&s_now) || cur == atomic_load(&s_job_draw));   // still being asked: it can start over
    if (can && !cfrom) return start(subject, animated, false);   // a new drawing on its way: the change is to that one
    if (can && !strcasecmp(before, c)) { draw_reply_text(s_reply, sizeof(s_reply), DR_SAME, ""); return true; }
    gallery_talk_count(GT_CHANGE);
    if (cur && !can) {
        portENTER_CRITICAL(&s_mux);
        bool other = s_q.on && !s_q.change[0], again = s_q.on && !strcasecmp(s_q.change, c);
        memcpy(before, s_q.on ? s_q.change : "", s_q.on ? csz : 1);
        portEXIT_CRITICAL(&s_mux);
        if (again) { gallery_talk_count(GT_AGAIN); draw_reply_text(s_reply, sizeof(s_reply), DR_SAME, ""); return true; }
        if (other) { gallery_talk_count(GT_FAILED); draw_reply_text(s_reply, sizeof(s_reply), DR_FULL, ""); return false; }
        draw_change_join(all, csz, before, c);
        if (before[0]) gallery_talk_count(GT_JOINED);
        portENTER_CRITICAL(&s_mux);
        s_q.on = true;
        s_q.anim = animated;
        s_q.subject[0] = s_q.added[0] = 0;
        memcpy(s_q.change, all, csz);
        portEXIT_CRITICAL(&s_mux);
        draw_reply_text(s_reply, sizeof(s_reply), DR_EDIT_NEXT, "");
        return true;
    }
    strlcpy(all, c, csz);
    if (cur) { from = cfrom; draw_change_join(all, csz, before, c); gallery_talk_count(GT_JOINED); }
    bool was = false;
    if (!gallery_name(from, name, nsz, &was)) name[0] = 0;
    if (!cur) moving = was;
    draw_change_name(s, nsz, name[0] ? name : subject, all);
    bool to = draw_change_moves(moving, c);
    use_log("drawing: a change to drawing %u (%s)%s, %sto be %s", (unsigned)from, was ? "moving" : "still", cur ? ", with the one being made" : "",
            animated ? "the voice said animated, " : "", to ? "moving" : "still");
    return begin(s, to, false, "", cur != 0, from, all);
}
bool draw_test_change(void)
{
    uint32_t from = gallery_call_drawing();
    char name[DRAW_SUBJECT_MAX + 1] = "Practice";
    bool was = false;
    if (!from || draw_busy() || !gallery_name(from, name, sizeof(name), &was)) return false;
    gallery_talk_count(GT_CHANGE);
    return begin(name, was, true, "", false, from, "practice");
}

// The practice's own drawings, still and moving, from the drawing test's sample (test_gif), made once a practice as an
// answer's are; and Messages' real drawings put aside meanwhile, so its own never take their places (s_d). off: back
bool draw_practice(bool on)
{
    static drawing_t *keep;
    static uint32_t seq0;
    if (!on) {
        uint32_t now = 0;
        if (!keep) return false;
        portENTER_CRITICAL(&s_mux);
        for (int i = 0; i < DRAWS; i++) if (s_d[i].seq >= s_prac_lo && atomic_load(&s_drawing)) now = s_d[i].seq > now ? s_d[i].seq : now;
        memcpy(s_d, keep, sizeof(s_d));
        if (atomic_load(&s_pending) >= s_prac_lo) atomic_store(&s_pending, 0);
        s_prac_hi = s_seq;
        s_seq = seq0 + (s_seq - seq0 + DRAW_KEEP - 1) / DRAW_KEEP * DRAW_KEEP;   // the next one's file is the one that was next
        portEXIT_CRITICAL(&s_mux);
        if (now) atomic_store(&s_cancel, now);   // one still being made: dropped when it's done
        heap_caps_free(keep);
        keep = NULL;
        for (int w = 0; w < 60000 && atomic_load(&s_drawing); w += 100) vTaskDelay(pdMS_TO_TICKS(100));
        for (int i = 0; i < DRAWS; i++) { char p[64]; snprintf(p, sizeof(p), PRACDIR "/practice%d.jpg", i); unlink(p); }
        return true;
    }
    if (keep || draw_busy() || !storage_ready() || !(keep = heap_caps_malloc(sizeof(s_d), MALLOC_CAP_SPIRAM))) return false;
    char still[64], other[64], dir[64], gif[80];
    snprintf(still, sizeof(still), PRACDIR "/%08u.jpg", (unsigned)GALLERY_SAMPLE_STILL);
    snprintf(other, sizeof(other), PRACDIR "/%08u.jpg", (unsigned)GALLERY_SAMPLE_MOVING);
    snprintf(dir, sizeof(dir), PRACDIR "/a%08u", (unsigned)GALLERY_SAMPLE_MOVING);
    snprintf(gif, sizeof(gif), "%s/" DRAW_ANIM_GIF, dir);
    mkdir(PRACDIR, 0775);
    draw_anim_t a;
    call_mem_draw(true);
    bool ok = test_gif() && draw_anim_convert(ANIM_GIF, dir, other, &a, NULL, NULL) && rename(ANIM_GIF, gif) == 0 && file_copy(other, still);
    call_mem_draw(false);
    unlink(ANIM_GIF);
    if (!ok) { heap_caps_free(keep); keep = NULL; return false; }
    portENTER_CRITICAL(&s_mux);
    memcpy(keep, s_d, sizeof(s_d));
    memset(s_d, 0, sizeof(s_d));
    seq0 = s_seq;
    s_prac_lo = s_seq + 1;
    s_prac_hi = UINT32_MAX;
    portEXIT_CRITICAL(&s_mux);
    return true;
}

bool draw_saving(void) { return atomic_load(&s_drawing) && atomic_load(&s_bringing); }
bool draw_busy(void)
{
    return atomic_load(&s_drawing) || atomic_load(&s_job_draw) != 0 || atomic_load(&s_pending) != 0;
}

void draw_card_tap(const char *id)   // nav.c, LVGL: a picture opens, a failure draws again
{
    uint32_t seq = seq_of(id);
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    bool again = d && d->st == DC_FAILED;
    uint32_t gid = d && !again ? d->gid : 0;
    portEXIT_CRITICAL(&s_mux);
    if (!d || (again && draw_busy())) return;   // one drawing at a time: a failed one waits for the one being drawn
    portENTER_CRITICAL(&s_mux);
    bool show = s_nr.seq == seq && s_nr.gave_up;   // "Tap to show the drawing": its picture tried again, not opened
    if (show) s_nr.next = 0;
    portEXIT_CRITICAL(&s_mux);
    if (show) { atomic_store(&s_job_show, seq); return; }
    if (gid) { gallery_seen(gid, true); gallery_seen(gid, false); }   // opened from Messages: "send this" means it
    event(seq, DE_TAP, DRAW_OK);
}

void draw_card_reveal(const char *id)   // nav.c, LVGL: the same open job as a tap, once, closing by itself
{
    uint32_t seq = seq_of(id);
    if (!seq) return;
    unsigned e = seq;
    if (!draw_reveal_take(atomic_load(&s_revealed), seq)) return;   // revealed already: once, ever
    if (atomic_compare_exchange_strong(&s_nofull, &e, 0)) { nav_chat_drawing_reveal_later(id); return; }   // no room just now
    atomic_store(&s_reveal, seq);
    atomic_store(&s_job_open, seq);
}

// ---- the main loop
static void when_now(char *out, size_t n)
{
    time_t t = time(NULL);
    struct tm lt;
    localtime_r(&t, &lt);
    if (t < 1700000000) { out[0] = 0; return; }   // no clock yet
    int h = lt.tm_hour % 12;
    snprintf(out, n, "%d:%02d %s", h ? h : 12, lt.tm_min, lt.tm_hour < 12 ? "AM" : "PM");
}

static bool card_ready(uint32_t seq)   // full screen, its picture decoded and waiting, or it gave up for want of room
{
    if (atomic_load(&s_bind) == seq || atomic_load(&s_full) == seq) return true;
    portENTER_CRITICAL(&s_mux);
    bool gave = s_nr.seq == seq && s_nr.gave_up;
    portEXIT_CRITICAL(&s_mux);
    return gave;
}

static void order_log(void)   // "drawing bubbles: 1 2 3, 0 lost" (tools/harness/gallery_talk.py)
{
    char o[100];
    nav_chat_drawing_order(o, sizeof(o));
    use_log("drawing bubbles: %s", o);
}
// One line a drawing, the first time it's in the chat (never on a later decode: 22 Dec, "-1 ms" lines on each
// scroll-back): how long after it was drawn, and whether the chat went to it. The pill goes off
static void landed(uint32_t seq, const char *how)
{
    unsigned e = seq;
    portENTER_CRITICAL(&s_mux);
    int ms = (int)(now_ms() - s_pending_ms);
    portEXIT_CRITICAL(&s_mux);
    if (!atomic_compare_exchange_strong(&s_pending, &e, 0)) return;
    use_log("drawing %u: in the chat %d ms after it was drawn%s, %s", (unsigned)seq, ms, how, nav_chat_scroll_why());
    char subj[DRAW_SUBJECT_MAX + 1] = "";
    bool fell = false;
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d) { memcpy(subj, d->subject, sizeof(subj)); fell = d->fell; }
    portEXIT_CRITICAL(&s_mux);
    live_draw_landed(subj, true, fell);   // the voice says it's done if asked, not "didn't finish"
    order_log();
}
// Full screen went: how long its bubble had no picture at all ("drawing 2: full view closed, bubble bare 0 ms, small").
// gallery_talk.py: over 300 ms is a problem
#define BARE_MAX_MS 10000
static void closed_look(void)
{
    static bool up;
    static int64_t at;
    uint32_t seq = atomic_load(&s_up_seq);
    if (cam_alert_showing()) { up = seq != 0; at = 0; return; }
    if (!up || !seq) return;
    if (!at) at = now_ms();
    char id[16];
    id_of(seq, id, sizeof(id));
    int s = nav_chat_drawing_shows(id), ms = (int)(now_ms() - at);
    if (s == 0 && ms < BARE_MAX_MS) return;
    up = false;
    unsigned e = seq;
    atomic_compare_exchange_strong(&s_up_seq, &e, 0);
    if (s >= 0) use_log("drawing %u: full view closed, bubble bare %d ms, %s", (unsigned)seq, ms, s == 2 ? "whole" : s ? "small" : "black");
}
static int wait_bar(drawing_t *d)   // s_mux: how far it is now
{
    long need = atomic_load(&s_dl_seq) == d->seq ? atomic_load(&s_dl_need) : 0;
    return draw_bar(&d->bar, (int)(now_ms() - d->t0), est_of(d->test, d->from != 0, d->anim), atomic_load(&s_dl_rx), need);
}
void draw_tick(void)
{
    bool busy = draw_busy();   // a picture on its way: the pill, through talking, a call ending, any screen (the only
                               // progress signal: the glow went, 22 Dec)
    ui_status_drawing(busy);
    if (!busy) {   // the one waiting its turn, once the last has landed (or failed)
        static EXT_RAM_BSS_ATTR char qs[DRAW_SUBJECT_MAX + 1], qa[48], qc[DRAW_CHANGE_MAX + 1];   // (the main task's alone, and its stack is small)
        qc[0] = 0;
        bool qanim = false, go = false;
        portENTER_CRITICAL(&s_mux);
        if (s_q.on) { go = true; qanim = s_q.anim; memcpy(qs, s_q.subject, sizeof(qs)); memcpy(qa, s_q.added, sizeof(qa)); memcpy(qc, s_q.change, sizeof(qc)); s_q.on = false; s_q.change[0] = 0; }
        portEXIT_CRITICAL(&s_mux);
        if (go && qc[0]) { gallery_talk_count(GT_AGAIN); draw_start_change(qs, qanim, qc); }   // (counted once, as it was asked)
        else if (go) start_as(qs, qanim, false, qa[0] ? qa : NULL);
    }
    // the waiting bubbles: a replaced one's taken out; the one drawing is told how far it is about once a second (its
    // tiles, bar and pencil move by themselves in between, draw_wait.c)
    static int64_t ring_at;
    bool ring_due = now_ms() - ring_at >= 1000;
    if (ring_due) ring_at = now_ms();
    static EXT_RAM_BSS_ATTR drawing_t d;
    for (int i = 0; i < DRAWS; i++) {
        portENTER_CRITICAL(&s_mux);
        if (ring_due && s_d[i].seq && s_d[i].st == DC_LOADING) wait_bar(&s_d[i]);
        d = s_d[i];
        if (d.seq && d.drop) s_d[i] = (drawing_t){ 0 };
        portEXIT_CRITICAL(&s_mux);
        if (!d.seq || !d.card) continue;
        char id[16];
        id_of(d.seq, id, sizeof(id));
        if (d.drop) nav_chat_drawing_forget(id);
        else if (ring_due && d.st == DC_LOADING)
            nav_chat_drawing_wait(id, d.bar.at, d.line);
    }
    for (int i = 0; i < DRAWS; i++) {   // the cards: made when Messages takes them, then each change of state
        portENTER_CRITICAL(&s_mux);
        d = s_d[i];
        portEXIT_CRITICAL(&s_mux);
        if (!d.seq || !d.dirty) continue;
        char id[16], when[16];
        id_of(d.seq, id, sizeof(id));
        if (!d.card) {   // made once its picture is whole (or it failed, or there's still no room after 20 s), so it lands
                         // at the bottom as the newest (22 Dec); till then the pill says it's coming
            if (d.st == DC_NONE || d.drop) continue;   // the waiting bubble from the start, at the bottom
            if (d.st == DC_PICTURE && !card_ready(d.seq)) continue;
            when_now(when, sizeof(when));
            if (!nav_chat_drawing(id, d.subject, when)) continue;   // a turn on screen: next time round
            if (d.st == DC_LOADING) nav_chat_drawing_wait(id, 0, d.line);   // its line at once, not at the next tick
            if (d.anim && d.gid) nav_chat_drawing_anim(id);   // (frames made before its picture event: final by now)
        }
        else if (d.st == DC_PICTURE && atomic_load(&s_pending) == d.seq && !card_ready(d.seq)) continue;   // its tiles till its picture's there, never black
        nav_chat_drawing_state(id, d.st, d.st == DC_FAILED || d.st == DC_REFUSED ? draw_fail_text(d.why) : NULL);
        // its play mark as it turns into a picture
        if (d.st == DC_PICTURE && d.anim && d.gid) nav_chat_drawing_anim(id);
        portENTER_CRITICAL(&s_mux);
        if (s_d[i].seq == d.seq) {
            s_d[i].card = true;
            if (s_d[i].st == d.st) s_d[i].dirty = false;
        }
        portEXIT_CRITICAL(&s_mux);
    }
    // Full screen is up: its card under it, dark at its size, its picture after. Looked at every tick, not only on a
    // state change
    uint32_t fu = atomic_load(&s_full);
    if (fu) {
        portENTER_CRITICAL(&s_mux);
        drawing_t *fd = find(fu);
        bool fin = fd && fd->card && fd->st == DC_PICTURE && !fd->dirty;
        portEXIT_CRITICAL(&s_mux);
        unsigned fe = fu;
        if (fin && atomic_compare_exchange_strong(&s_full, &fe, 0)) {
            char fid[16];
            id_of(fu, fid, sizeof(fid));
            nav_chat_drawing_placeholder(fid);
            landed(fu, " (full screen first)");
        }
    }
    uint32_t b = atomic_load(&s_bind);
    if (b) {   // only once its card exists (made above, this tick or before; a gone drawing's picture is given back)
        portENTER_CRITICAL(&s_mux);
        drawing_t *dd = find(b);
        bool in = dd && dd->card && !dd->dirty;   // (told it's a picture first)
        portEXIT_CRITICAL(&s_mux);
        b = in || !dd ? atomic_exchange(&s_bind, 0) : 0;
    }
    if (b) {
        char id[16];
        id_of(b, id, sizeof(id));
        media_pic_t m = card_pic_take();
        bool had = media_pic_ok(&m);
        bool took = had && nav_chat_drawing_bind(id, &m);   // the bubble lands, the newest, and the chat goes to it (camcard_take)
        media_pic_free(&m);   // its card is gone: given back (empty if bound)
        if (took) landed(b, "");   // (only the first time: the pill's work is done)
        unsigned e = b;
        if (had) atomic_compare_exchange_strong(&s_pending, &e, 0);
        else atomic_store(&s_job_show, b);   // (its picture went meanwhile, to a full-screen open: decoded again)
    }
    // never pending for good: its drawing gone, or PENDING_MAX_MS whatever happened, it lands as "Tap to show"
    uint32_t pend = atomic_load(&s_pending);
    if (pend) {
        portENTER_CRITICAL(&s_mux);
        bool gone = !find(pend);
        if (!gone && now_ms() - s_pending_ms > PENDING_MAX_MS && !(s_nr.seq == pend && s_nr.gave_up))
            s_nr = (typeof(s_nr)){ .seq = pend, .since = now_ms(), .wait = NOROOM_MAX_MS, .gave_up = true, .logged = true, .next = INT64_MAX };
        portEXIT_CRITICAL(&s_mux);
        if (gone) { unsigned e = pend; atomic_compare_exchange_strong(&s_pending, &e, 0); }
    }
    // no room: a call ending or Messages opening is a try now (memory comes back then); the calm tries in between;
    // after 20 s its card lands with "Tap to show the drawing" and the pill goes
    static bool was_call, was_open;
    bool call = live_busy(), open = nav_chat_open();
    if (was_call && !call && s_seq) order_log();   // a call over: what it left
    portENTER_CRITICAL(&s_mux);
    if (s_nr.seq && ((was_call && !call) || (!was_open && open))) s_nr.next = 0;
    uint32_t nr = s_nr.seq, tell = 0;
    bool due = nr && now_ms() >= s_nr.next;
    if (nr && s_nr.gave_up && !s_nr.told) {
        drawing_t *dd = find(nr);
        if (dd && dd->card && !dd->dirty) { tell = nr; s_nr.told = true; }   // (its card is made above, hidden)
    }
    portEXIT_CRITICAL(&s_mux);
    was_call = call;
    was_open = open;
    if (tell) {
        char id[16];
        id_of(tell, id, sizeof(id));
        nav_chat_drawing_noroom(id);
        unsigned e = tell;
        atomic_compare_exchange_strong(&s_pending, &e, 0);
        use_log("drawing %u: still no room after %d s: \"Tap to show the drawing\"", (unsigned)tell, NOROOM_GIVEUP_MS / 1000);
    }
    if (due && !atomic_load(&s_task_on) && !atomic_load(&s_job_show)) atomic_store(&s_job_show, nr);   // its next calm try
    static int64_t looked;
    static bool was_full;   // full screen went: its bubble's looked at now, not in up to LOOK_MS
    if (cam_alert_showing()) was_full = true;
    else if (was_full) { was_full = false; looked = 0; }
    // (nor while a player is on its way: a drawing's full screen comes first, its bubble after)
    if (!atomic_load(&s_task_on) && !cam_alert_showing() && !cam_alert_waiting() && now_ms() - looked >= LOOK_MS) {   // pixels off the glass go,
        looked = now_ms();                                                                       // those back on come again
        char want[16];
        if (nav_chat_drawing_look(want, sizeof(want))) {
            uint32_t w = seq_of(want);
            if (w != nr) atomic_store(&s_job_show, w);   // (no room for that one: only its calm tries, above)
        }
    }
    closed_look();
    gallery_talk_look();   // your own drawings' bubbles
    static int64_t kept_at = 30000;   // half a minute after a restart, then once a minute while one is left
    if (atomic_load(&s_kept_any) && now_ms() >= kept_at && !live_busy() && !draw_busy() && !atomic_load(&s_task_on) && storage_ready()) {
        kept_at = now_ms() + 60000;
        atomic_store(&s_job_kept, true);
    }
    bool jobs = atomic_load(&s_job_kept) || atomic_load(&s_job_draw) || atomic_load(&s_job_open) || atomic_load(&s_job_show) || atomic_load(&s_job_gid) || atomic_load(&s_job_mine);
    if (jobs && !atomic_load(&s_task_on)) {
        atomic_store(&s_task_on, true);
        if (xTaskCreatePinnedToCoreWithCaps(draw_task, "draw", DRAW_STACK, NULL, DRAW_TASK_PRIO, NULL, DRAW_TASK_CORE, MALLOC_CAP_SPIRAM) != pdPASS) {
            atomic_store(&s_task_on, false);   // tried again next time round
            static int64_t said;
            if (now_ms() - said > 10000) { said = now_ms(); use_log("drawing: no task (PSRAM largest %u KB)", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024)); }
        }
    }
}
#endif
