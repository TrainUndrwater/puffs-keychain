// A drawing, start to card to full screen: see draw.h. The rules are in draw_logic.c (tested on the Mac).
//
// Memory (21 Dec: RAM is the crash source; PSRAM's largest block was 288 KB after a call): nothing is kept. The JPEG
// goes from OpenAI's stream to its file on the SD card DRAW_OUT_BUF bytes at a time, and is read back into a buffer its
// own size (60-90 KB) only to decode it, freed at once (22 Dec: PSRAM fell to 95 KB in a call with a drawing; the
// kept 192 KB buffer is gone). With no SD card it is held in PSRAM, its own size, until the next drawing. The card's
// picture is decoded straight into its media bubble's four parts (379 x 274 with its tail, 217 KB, the largest 78 KB:
// cam_alert_logic.h media_pic_t), taken only once the drawing exists and freed when its card drops it (the three most
// recently seen keep theirs while Messages is out and PSRAM has room: nav.c, draw_logic.h draw_pic_drop). Its card goes
// into the chat only once that picture is whole (owner, 22 Dec 10:26 AM: "don't even show the draw message until the
// image has returned"): till then the status pill's "Drawing" says it's coming; then it's the newest row, at the end. No room: once in the log, then again calmly (1, 2, 4,
// 8 s, and at once when a call ends or Messages opens), the pill still on; after 20 s the card lands as "Tap to show
// the drawing" (22 Dec 10:22 AM: 45 tries in 22 s, the card loading for good). The full-screen picture is the camera
// player's own buffer (taken as a camera still's is, freed by the player when it closes). The task's stack
// is in PSRAM; nothing here is in internal RAM but a few words. The key is never logged; the subject at most 40 chars.
#include "bigbuf.h"
#include "draw.h"
#include "gallery.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    bool drop;                           // replaced by a newer ask after its waiting bubble was made: draw_tick takes it out
    int64_t t0;                          // asked at (the ring's estimate counts from here)
    char line[DRAW_RING_LINE_MAX];       // under the ring: "Drawing <subject>" or "Adding <change>"
} drawing_t;
// the last drawings' times, stills and animated ones apart, for the ring's estimate (draw_est_ms); reset at a restart
static int s_took[2][DRAW_TOOK_KEEP], s_took_n[2];
static EXT_RAM_BSS_ATTR drawing_t s_d[DRAWS];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_seq;
static atomic_uint s_job_draw, s_job_open, s_job_show, s_bind;   // a drawing's seq, 0: none
static atomic_uint s_reveal;             // the open job is that drawing's big reveal (nav_chat_drawing_state)
static atomic_bool s_task_on, s_drawing;
// One drawing at a time, the newest wins (owner, 22 Dec 12:24 PM: "make it hazier, like a Glimmer Glass filter" while it
// drew): a new ask replaces the one being drawn. Its connection is shut from the asking task (s_sock, s_mux; s_sock_held
// while that shutdown runs, so the socket is never closed and reused under it) and it leaves no card
static atomic_uint s_now;                // the drawing being asked of OpenAI, 0: none
static atomic_uint s_cancel;             // the one being replaced
static int s_sock = -1;                  // s_mux: its connection's socket while it is open
static bool s_sock_held;

// no SD card: the last drawing's JPEG, its own size, freed when the next one comes (the draw task's only)
static uint8_t *s_ram;
static size_t s_ram_n;
static uint32_t s_ram_seq;
// the card's picture is taken when shown and given back when its card drops it, as a camera still's (21 Dec
// 7:41 PM: a second kept 242 KB was too much with memory the crash cause)
static media_pic_t s_card_pic;          // decoded, waiting for its card (bound or freed by draw_tick; s_mux): its four
                                        // parts' RGB565 filled, the corners' alpha nav's to make
static atomic_uint s_pending;           // drawn, its picture not yet in the chat (or "Tap to show"): the pill stays on
static int64_t s_pending_ms;            // since when (s_mux): after PENDING_MAX_MS it lands as "Tap to show" whatever
#define PENDING_MAX_MS 30000            // happened (the pill never sticks: 22 Dec 10:22 AM, "this thinking icon is stuck")
// Full screen first (owner via the coordinator, 22 Dec 11:5x: no blank bubble before the reveal): a new picture is
// decoded straight to full screen; its card goes into the chat under it as a dark placeholder (s_full) and takes its
// picture once full screen closes. No room for full screen even then (s_nofull): the bubble first, the reveal later
static atomic_uint s_full, s_nofull;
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
static EXT_RAM_BSS_ATTR char s_chunk[CHUNK + 1], s_body[DRAW_ANIM_BODY_MAX], s_key[KIT_KEY_MAX + 1];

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
        if (n == DC_LOADING && e == DE_TAP) d->t0 = now_ms();   // tried again: its ring starts over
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
static void path_of(uint32_t seq, char *p, size_t n) { snprintf(p, n, DRAWDIR "/%u.jpg", (unsigned)(seq % DRAW_KEEP)); }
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
static void jpeg_drop(uint8_t *b) { if (b != s_ram) heap_caps_free(b); }

// ---- asking OpenAI: one try. Its status (0: no reply headers); unsent: the request never went out whole (no
// connection, or the write failed), so nothing can have been made or paid for. A picture is on the SD card (or in
// s_ram with no card) when got; bytes: its size
static const char *s_why = "";   // ask(): why an answer brought no picture
static int ask(uint32_t seq, const char *key, int body_n, bool anim, bool *unsent, bool *got, int *bytes)
{
    *unsent = true;
    *got = false;
    *bytes = 0;
    s_why = "";
    s_chunk[0] = 0;
    esp_http_client_handle_t c = live_openai_post(DRAW_URL, key, DRAW_READ_MS);
    if (!c) return 0;
    int status = 0, sent = 0, k = 0;
    if (esp_http_client_open(c, body_n) == ESP_OK) {
        sock_set(esp_http_client_get_socket(c));
        if (cancelled(seq)) sock_set(-1);   // replaced while it connected: nothing is sent
        else while (sent < body_n && (k = esp_http_client_write(c, s_body + sent, body_n - sent)) > 0) sent += k;
        *unsent = sent < body_n;
        if (sent == body_n && esp_http_client_fetch_headers(c) >= 0) status = esp_http_client_get_status_code(c);
    }
    if (status == 200) {
        long long clen = esp_http_client_get_content_length(c);   // (-1: chunked)
        draw_fmt_t fmt = { 0 };   // the picture, base64 in the JSON, decoded to its file as it comes (never whole in RAM)
        char p[64], tmp[72];
        sink_t sk = { 0 };
        if (anim) strlcpy(p, ANIM_GIF, sizeof(p));   // (its frames made from it after: draw_one)
        else path_of(seq, p, sizeof(p));
        snprintf(tmp, sizeof(tmp), "%s.part", p);
        if (storage_ready()) {
            mkdir(STORAGE_ROOT "/puffs", 0775);
            mkdir(DRAWDIR, 0775);
            sk.f = fopen(tmp, "wb");
        }
        uint8_t *out = heap_caps_malloc(DRAW_OUT_BUF, MALLOC_CAP_SPIRAM);
        bool have_out = out != NULL;
        draw_scan_t sc = { 0 };
        long long rx = 0, left = -1;   // bytes read; left unread at the picture's end
        if (have_out) {
            draw_scan_init(&sc, out, DRAW_OUT_BUF, sink_write, &sk);
            sc.gif = anim;
            // stop at the picture's end: the answer goes on for megabytes after it (22 Dec 8:20 AM: Content-Length
            // 1.9 MB for a 98 KB JPEG, 3.0 MB for 166 KB; about 100 KB/s here, so most of each drawing's wait)
            bool call = live_busy();
            while (!cancelled(seq) && (k = esp_http_client_read(c, s_chunk, draw_read_chunk(call, CHUNK))) > 0 && !sc.bad) {
                if (call && (call = live_busy())) vTaskDelay(pdMS_TO_TICKS(draw_read_gap_ms(true)));   // paced: the call first
                draw_scan_feed(&sc, s_chunk, k);
                draw_fmt_feed(&fmt, s_chunk, k);
                rx += k;
                if (draw_scan_complete(&sc)) { left = clen > 0 ? clen - rx : -1; break; }
            }
            *got = draw_scan_done(&sc);
            heap_caps_free(out);
        }
        if (sk.f && fclose(sk.f) != 0 && *got) { *got = false; sk.why = ", couldn't write it to the SD card"; }
        if (*got && sk.f) {   // over the old one of that number (FAT won't rename onto a file)
            unlink(p);
            if (rename(tmp, p) != 0) { *got = false; sk.why = ", couldn't write it to the SD card"; }
        }
        if (sk.f && !*got) unlink(tmp);
        if (*got && sk.f && !anim) {   // kept in the Gallery too, its thumbnail made once (owner, 22 Dec 5:40 PM)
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
        if (*got && !sk.f) {   // no SD card: held, its own size, till the next drawing
            s_ram = heap_caps_realloc(sk.ram, sc.n, MALLOC_CAP_SPIRAM);
            if (!s_ram) s_ram = sk.ram;
            s_ram_n = sc.n;
            s_ram_seq = seq;
        } else heap_caps_free(sk.ram);
        if (*got) *bytes = (int)sc.n;
        // why a 200 brought no picture, in the use log (22 Dec 6:49 AM: two "failed, 200 ... 0 KB" with no reason)
        s_why = *got ? "" : !have_out ? ", no room for its out buffer" : sk.why ? sk.why : draw_scan_why(&sc, k < 0);
        if (!*got) ESP_LOGW(TAG, "the answer brought no picture%s (%u bytes in)", s_why, (unsigned)sc.n);
        // what came, per drawing (22 Dec 7:50 AM drawn at 78 KB, 7:51 one past 192 KB): does OpenAI skip jpeg sometimes?
        use_log("drawing answer: %lld KB long, read %lld KB (%lld left), %u B decoded, %02X%02X%02X%02X %s, format %s",
                clen / 1024, rx / 1024, left / 1024, (unsigned)sc.n, sc.head[0], sc.head[1], sc.head[2], sc.head[3], draw_magic(&sc), fmt.v[0] ? fmt.v : "not seen");
    } else if (status > 0) {   // an error's JSON (its code says whether it was refused); never logged whole
        int n = 0;
        while (n < CHUNK && (k = esp_http_client_read(c, s_chunk + n, CHUNK - n)) > 0) n += k;
        s_chunk[n] = 0;
    }
    sock_set(-1);
    esp_http_client_cleanup(c);
    return status;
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
static void show_card_picture(uint32_t seq)   // its JPEG (the SD card, read for the moment) into the card's picture
{
    int r = nav_chat_bubble_r();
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
// once they're all there (cam_alert_anim_late). -2: not shown this way
static int s_first_r = -2;
static void reveal_now(uint32_t seq)
{
    portENTER_CRITICAL(&s_mux);
    s_pending_ms = now_ms();
    portEXIT_CRITICAL(&s_mux);
    atomic_store(&s_pending, seq);     // the pill stays on till its picture is in the chat
    event(seq, DE_PICTURE, DRAW_OK);   // its JPEG is on the SD card already (ask, or frame 0)
    s_first_r = full_show(seq, true);  // full screen first; its card goes in under it (draw_tick)
}
static void anim_first(void *arg) { reveal_now((uint32_t)(uintptr_t)arg); }
static bool anim_frames(uint32_t seq, const char *said)
{
    char still[64], name[DRAW_SUBJECT_MAX + 1] = "";
    path_of(seq, still, sizeof(still));
    draw_anim_t a;
    s_first_r = -2;
    bool ok = draw_anim_convert(ANIM_GIF, ANIM_DIR, still, &a, anim_first, (void *)(uintptr_t)seq);
    if (ok) rename(ANIM_GIF, ANIM_DIR "/" DRAW_ANIM_GIF);   // kept with its frames, never made again: an email carries it (25 Dec)
    unlink(ANIM_GIF);   // (still here only when it wasn't moved)
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d) memcpy(name, d->subject, sizeof(name));
    portEXIT_CRITICAL(&s_mux);
    uint32_t gid = 0;
    char dir[64] = "";
    if (ok) {
        if (name[0] >= 'a' && name[0] <= 'z') name[0] -= 32;
        gid = gallery_add(still, name);
        if (gid) {
            snprintf(dir, sizeof(dir), STORAGE_ROOT "/puffs/gallery/a%08u", (unsigned)gid);
            draw_anim_remove(dir);   // (a stale one by that number)
            if (rename(ANIM_DIR, dir) != 0) { gid = 0; dir[0] = 0; }
            else gallery_mark_anim(gid);
        }
        if (!gid) draw_anim_remove(ANIM_DIR);   // no Gallery: the still alone
    }
    portENTER_CRITICAL(&s_mux);
    if ((d = find(seq))) { d->gid = gid; d->anim = gid != 0; }
    portEXIT_CRITICAL(&s_mux);
    if (gid && s_first_r > 0) {   // shown as its still at frame 0: the player showing it starts its frames now
        char id[16], clip[12];
        id_of(seq, id, sizeof(id));
        clip_of(gid, clip, sizeof(clip));
        cam_alert_anim_late(id, clip);
    }
    // the first real one's numbers (the coordinator's ask): the wait is in the drawing line after this
    use_log("drawing \"%s\": %d of its frames made in %d ms (frame 0 shown at %d ms), %dx%d, %d ms a frame%s%s (PSRAM low %u KB)%s", said, a.frames, a.ms,
            a.first_ms, a.w, a.h, a.gap_ms, *a.why ? ", stopped: " : "", a.why, a.psram_low_kb, ok && !gid ? "; not in the Gallery, so a still" : "");
    use_log("drawing frames: card read %d ms, JPEG encode %d ms, card write %d ms, yields %d ms, GIF decode and the rest %d ms",
            a.read_ms, a.enc_ms, a.write_ms, a.yield_ms, a.ms - a.read_ms - a.enc_ms - a.write_ms - a.yield_ms);
    return ok;
}

static void draw_one(uint32_t seq)
{
    char subject[DRAW_SUBJECT_MAX + 1] = "", said[DRAW_LOG_CHARS * 4 + 4];
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d) memcpy(subject, d->subject, sizeof(subject));
    bool anim = d && d->anim && storage_ready();   // (frames need the SD card: with none, a still)
    bool test = d && d->test;
    portEXIT_CRITICAL(&s_mux);
    if (!*subject) return;
    draw_log_subject(said, sizeof(said), subject);
    int64_t t0 = now_ms();
    int body_n = anim ? draw_body_anim(s_body, sizeof(s_body), subject) : draw_body(s_body, sizeof(s_body), subject);
    draw_outcome_t o = DRAW_FAIL;
    int status = 0, tries = 0, bytes = 0;
    if (test) { o = anim && test_gif() ? DRAW_OK : DRAW_FAIL; status = o == DRAW_OK ? 200 : 0; tries = 1; }
    else if (body_n < 0) o = DRAW_FAIL;
    else if (!live_kit_key(s_key, sizeof(s_key))) o = DRAW_NOKEY;   // the Mac hasn't handed over its key yet
    else if (!sync_connected()) o = DRAW_FAIL;
    else
        for (int attempt = 0; attempt < 2 && !cancelled(seq); attempt++) {
            bool unsent, got;
            tries++;
            atomic_store(&s_now, seq);
            esp_wifi_set_ps(WIFI_PS_NONE);   // full speed while ~1 MB comes in, as an update (a call ending mid-download put
                                             // power save back on; Wi-Fi dropped 11 s later)
            status = ask(seq, s_key, body_n, anim, &unsent, &got, &bytes);
            if (!live_busy() && !talk_busy()) esp_wifi_set_ps(WIFI_PS_MIN_MODEM);   // (a call or ask keeps its own)
            atomic_store(&s_now, 0);
            o = draw_outcome(status, unsent, got, attempt, s_chunk);
            // cut off on the way in (Wi-Fi dropped): no picture came, so one more ask (a new drawing, paid as one) once
            // Wi-Fi has been back 3 s; never after a refusal, an error code, or a picture that landed
            if (draw_cut_retry(o == DRAW_FAIL, status, got, s_why, attempt) && !cancelled(seq)) {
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
        unsigned e = seq;
        atomic_compare_exchange_strong(&s_cancel, &e, 0);
        replaced(seq);
        return;
    }
    int wait_ms = (int)(now_ms() - t0);
    if (o == DRAW_OK && anim && !anim_frames(seq, said)) { o = DRAW_FAIL; s_why = ", its GIF didn't convert"; }
    use_log("drawing%s \"%s\": %s, %d in %d ms, %d %s, %u KB%s", anim ? " (animated)" : "", said, o == DRAW_OK ? "drawn" : o == DRAW_REFUSED ? "refused" : "failed",
            status, wait_ms, tries, tries == 1 ? "try" : "tries", (unsigned)(o == DRAW_OK ? bytes / 1024 : 0), o == DRAW_OK ? "" : s_why);
    if (o != DRAW_OK) {
        event(seq, o == DRAW_REFUSED ? DE_REFUSED : DE_FAIL, o);   // its own bubble says why, in place (draw_fail_text)
        live_draw_landed(said, false);   // (after its one retry: failed for good) the voice never guesses either way
        return;
    }
    portENTER_CRITICAL(&s_mux);
    s_took[anim][s_took_n[anim]++ % DRAW_TOOK_KEEP] = wait_ms;   // the ring's next estimate
    portEXIT_CRITICAL(&s_mux);
    int r;
    if (anim && s_first_r != -2) r = s_first_r;   // shown already, at its frame 0
    else { reveal_now(seq); r = s_first_r; }
    s_first_r = -2;
    if (r > 0) { atomic_store(&s_full, seq); return; }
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
        if (!waited) watch_warm_free_keep();   // the Alerts picture's block: this picture takes it as it is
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
    // The bubble keeps its picture when there's room as it is (owner, 22 Dec 9:27 PM: "tapping an image removes the
    // image and shows a black message bubble ... after a few seconds the image appears": its 217 KB was let go first,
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
        nav_chat_drawing_drop_all();   // one decoded drawing at a time (21 Dec 8:16 PM: no room to open after a call)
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
    uint32_t gid = da && da->anim ? da->gid : 0;
    portEXIT_CRITICAL(&s_mux);
    char clip[12];
    clip_of(gid, clip, sizeof(clip));
    cam_alert_set_anim(id, gid ? clip : NULL);   // an animated one loops over its still
    if (reveal) {   // stays up till a tap or a swipe (owner, 22 Dec 11:26 AM), in a call too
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
    if (full_show(seq, reveal) == 0 && reveal) {   // still no room: once the call or ask is over
        char id[16];
        id_of(seq, id, sizeof(id));
        nav_chat_drawing_reveal_later(id);
    }
}

static void draw_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t seq;
        atomic_store(&s_drawing, true);   // before the job is taken: draw_busy never blinks off between them
        if ((seq = atomic_exchange(&s_job_draw, 0))) {
            draw_one(seq);
            atomic_store(&s_drawing, false);
            continue;
        }
        atomic_store(&s_drawing, false);
        if ((seq = atomic_exchange(&s_job_open, 0))) open_one(seq);
        else if ((seq = atomic_exchange(&s_job_show, 0))) show_card_picture(seq);
        else break;
    }
    atomic_store(&s_task_on, false);   // a job posted meanwhile: draw_tick starts the task again
    vTaskDeleteWithCaps(NULL);
}

// ---- any task
static bool start(const char *subject, bool animated, bool test);
static bool start_as(const char *subject, bool animated, bool test, const char *added);
// what the voice is told about its last draw call (draw_reply_text), and the one drawing waiting its turn (s_mux)
static EXT_RAM_BSS_ATTR char s_reply[360];
static EXT_RAM_BSS_ATTR struct { bool on; bool anim; char subject[DRAW_SUBJECT_MAX + 1]; char added[48]; } s_q;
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
            portENTER_CRITICAL(&s_mux);
            bool full = s_q.on;
            if (!full) {
                s_q.on = true;
                s_q.anim = animated || draw_anim_intent(s);
                memcpy(s_q.subject, s, sizeof(s));
                snprintf(s_q.added, sizeof(s_q.added), "%s", kind == DK_CHANGE ? added : "");
            }
            portEXIT_CRITICAL(&s_mux);
            draw_reply_text(s_reply, sizeof(s_reply), full ? DR_FULL : DR_QUEUED, s);
            return !full;
        }
    }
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
    *d = (drawing_t){ .seq = seq, .st = DC_NONE, .anim = animated || draw_anim_intent(s), .test = test, .t0 = now_ms() };
    memcpy(d->subject, s, sizeof(s));
    if (added[0]) draw_ring_line(d->line, sizeof(d->line), "Adding", added);
    else draw_ring_line(d->line, sizeof(d->line), "Drawing", s);
    portEXIT_CRITICAL(&s_mux);
    event(seq, DE_START, DRAW_OK);
    draw_reply_text(s_reply, sizeof(s_reply), added[0] && cur ? DR_CHANGED : DR_STARTED, s);
    char said[DRAW_LOG_CHARS * 4 + 4];
    draw_log_subject(said, sizeof(said), s);
    ESP_LOGI(TAG, "drawing %u: \"%s\"", (unsigned)seq, said);
    return true;
}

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

// One line a drawing, the first time it's in the chat (never on a later decode: 22 Dec 11:47, "-1 ms" lines on each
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
    portENTER_CRITICAL(&s_mux);
    drawing_t *d = find(seq);
    if (d) memcpy(subj, d->subject, sizeof(subj));
    portEXIT_CRITICAL(&s_mux);
    live_draw_landed(subj, true);   // the voice says it's done if asked, not "didn't finish"
}
void draw_tick(void)
{
    bool busy = draw_busy();   // a picture on its way: the pill, through talking, a call ending, any screen (the only
                               // progress signal: the glow went, owner 22 Dec 11:23 AM)
    ui_status_drawing(busy);
    if (!busy) {   // the one waiting its turn, once the last has landed (or failed)
        char qs[DRAW_SUBJECT_MAX + 1], qa[48];
        bool qanim = false, go = false;
        portENTER_CRITICAL(&s_mux);
        if (s_q.on) { go = true; qanim = s_q.anim; memcpy(qs, s_q.subject, sizeof(qs)); memcpy(qa, s_q.added, sizeof(qa)); s_q.on = false; }
        portEXIT_CRITICAL(&s_mux);
        if (go) start_as(qs, qanim, false, qa[0] ? qa : NULL);
    }
    // the waiting bubbles: a replaced one's taken out; the one drawing has its ring moved on about once a second (nav
    // only redraws it with Messages on the glass)
    static int64_t ring_at;
    bool ring_due = now_ms() - ring_at >= 1000;
    if (ring_due) ring_at = now_ms();
    for (int i = 0; i < DRAWS; i++) {
        portENTER_CRITICAL(&s_mux);
        drawing_t d = s_d[i];
        int took[DRAW_TOOK_KEEP];
        memcpy(took, s_took[d.anim], sizeof(took));
        int tn = s_took_n[d.anim] < DRAW_TOOK_KEEP ? s_took_n[d.anim] : DRAW_TOOK_KEEP;
        if (d.seq && d.drop) s_d[i] = (drawing_t){ 0 };
        portEXIT_CRITICAL(&s_mux);
        if (!d.seq || !d.card) continue;
        char id[16];
        id_of(d.seq, id, sizeof(id));
        if (d.drop) nav_chat_drawing_forget(id);
        else if (ring_due && d.st == DC_LOADING)
            nav_chat_drawing_ring(id, draw_ring_permille((int)(now_ms() - d.t0), draw_est_ms(took, tn, d.anim)), d.line);
    }
    for (int i = 0; i < DRAWS; i++) {   // the cards: made when Messages takes them, then each change of state
        portENTER_CRITICAL(&s_mux);
        drawing_t d = s_d[i];
        portEXIT_CRITICAL(&s_mux);
        if (!d.seq || !d.dirty) continue;
        char id[16], when[16];
        id_of(d.seq, id, sizeof(id));
        if (!d.card) {   // made once its picture is whole (or it failed, or there's still no room after 20 s), so it lands
                         // at the bottom as the newest (22 Dec 10:26 AM); till then the pill says it's coming
            if (d.st == DC_NONE || d.drop) continue;   // the waiting bubble from the start, at the bottom
            if (d.st == DC_PICTURE && !card_ready(d.seq)) continue;
            when_now(when, sizeof(when));
            if (!nav_chat_drawing(id, d.subject, when)) continue;   // a turn on screen: next time round
            if (d.st == DC_LOADING) nav_chat_drawing_ring(id, 0, d.line);   // its line at once, not at the next ring tick
            if (d.anim && d.gid) nav_chat_drawing_anim(id);   // (frames made before its picture event: final by now)
        }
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
        bool in = dd && dd->card;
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
    portENTER_CRITICAL(&s_mux);
    if (s_nr.seq && ((was_call && !call) || (!was_open && open))) s_nr.next = 0;
    uint32_t nr = s_nr.seq, tell = 0;
    bool due = nr && now_ms() >= s_nr.next;
    if (nr && s_nr.gave_up && !s_nr.told) {
        drawing_t *dd = find(nr);
        if (dd && dd->card) { tell = nr; s_nr.told = true; }   // (its card is made above, hidden)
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
    // (nor while a player is on its way: a drawing's full screen comes first, its bubble after)
    if (!atomic_load(&s_task_on) && !cam_alert_showing() && !cam_alert_waiting() && now_ms() - looked >= LOOK_MS) {   // pixels off the glass go,
        looked = now_ms();                                                                       // those back on come again
        char want[16];
        if (nav_chat_drawing_look(want, sizeof(want))) {
            uint32_t w = seq_of(want);
            if (w != nr) atomic_store(&s_job_show, w);   // (no room for that one: only its calm tries, above)
        }
    }
    bool jobs = atomic_load(&s_job_draw) || atomic_load(&s_job_open) || atomic_load(&s_job_show);
    if (jobs && !atomic_load(&s_task_on)) {
        atomic_store(&s_task_on, true);
        if (xTaskCreatePinnedToCoreWithCaps(draw_task, "draw", 8192, NULL, DRAW_TASK_PRIO, NULL, DRAW_TASK_CORE, MALLOC_CAP_SPIRAM) != pdPASS) {
            atomic_store(&s_task_on, false);   // tried again next time round
            static int64_t said;
            if (now_ms() - said > 10000) { said = now_ms(); use_log("drawing: no task (PSRAM largest %u KB)", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024)); }
        }
    }
}
#endif
