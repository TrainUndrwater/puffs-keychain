// "Draw a ___" (21 Dec: a drawing in the style of the video card, full screen on a tap,
// with the simple loading icon). Puffs asks OpenAI's image API itself with the kept key (live_kit.h).
// The parts that need no hardware, compiled and tested on the Mac (tests/host/test_drawing.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- the request (checked against OpenAI's API reference, 21 Dec 2026: POST /v1/images/generations; GPT image
// models always answer with base64 in data[0].b64_json; output_compression 0-100 for jpeg/webp only)
#define DRAW_URL         "https://api.openai.com/v1/images/generations"
#define DRAW_MODEL       "gpt-image-2.6-flare"   // the reference's pick "for quick iterations" (gpt-image-1 is no longer listed)
#define DRAW_SIZE        "1024x1024"
#define DRAW_QUALITY     "low"
#define DRAW_COMPRESSION 40                      // a smaller JPEG (owner: small files; 21 Dec); 80 made 186 KB (22 Dec); lower is smaller (OpenAI: 100 is the default, 50 compresses by half); owner: small files
#define DRAW_PREFIX      "Simple, bright children's-book illustration, one clear subject: "
#define DRAW_SUBJECT_MAX 320                     // (29 Dec: 160 cut the newest change off a picture changed a few times) bytes of the subject sent (cut on a whole UTF-8 character)
#define DRAW_LOG_CHARS   40                      // never more of the subject than this in a log line
#define DRAW_BODY_MAX    1024
#define DRAW_OUT_BUF     4096                    // the decoded JPEG goes to the SD card this much at a time
#define DRAW_RAM_MAX     (512 * 1024)            // no SD card: the most held in PSRAM while it comes; also the most read back
                                                 // (22 Dec: PSRAM fell to 95 KB in a call with a drawing; no 192 KB kept now)
#define DRAW_READ_MS     150000                  // OpenAI takes a while on a picture
// (the card's picture: decoded straight into the media bubble, MEDIA_BUBBLE_W x MEDIA_BUBBLE_H, camplay_decode_crop)
                                                 // (22 Dec: PSRAM fell to 95 KB in a call with a drawing)
#define DRAW_KEEP        16                      // JPEGs kept on the SD card (more than Messages' 8 cards)

// ---- in a call the voice comes first (22 Dec: the sound stuttered while a drawing came in, at -80 dBm).
// The draw task sits below every sound task (capture 10, livertc 7, livemic/livespk 6) and on core 1, away from Wi-Fi
// and LVGL on core 0; during a call its answer is read in small pieces with a pause after each, so TCP slows OpenAI
// down instead of the picture's burst crowding the call's packets. Out of a call it reads at full speed
#define DRAW_TASK_PRIO   2
#define DRAW_TASK_CORE   1
#define DRAW_CALL_CHUNK  1024                    // bytes per read in a call (about 40 KB/s with the gap)
#define DRAW_CALL_GAP_MS 25
int draw_read_chunk(bool in_call, int full);     // how much to read now
int draw_read_gap_ms(bool in_call);              // the pause after it

// The JSON body: the prefix + the subject (escaped, cut to DRAW_SUBJECT_MAX). Its length, or -1 (no subject, no room)
int draw_body(char *out, size_t n, const char *subject);
// ---- an animated drawing, 23 Dec): the same
// model asked for a looping GIF, the body tried by hand on 23 Dec (build/gif-test: 9 frames, 200 ms each,
// 464x464, 704 KB, about 12 s). The draw task turns its frames into JPEGs for the camera player (gif_logic.h)
#define DRAW_ANIM_SIZE     "464x464"
#define DRAW_ANIM_FRAMES   9
#define DRAW_ANIM_FRAME_MS 200
#define DRAW_ANIM_TAIL     "The camera and background stay completely still. It starts and ends in the same pose, so the motion loops smoothly."
#define DRAW_ANIM_BODY_MAX 1152
int draw_body_anim(char *out, size_t n, const char *subject);
// Words asking for it to move: animate(d), animation, GIF, dancing, waving, spinning... (the subject or the ask)
bool draw_anim_intent(const char *words);
// ---- a change to a drawing already made, in a talk that began over one (29 Dec): the picture itself goes along, so the character stays. OpenAI's reference, 29 Dec 2026: POST /v1/images/edits as
// JSON, "images": [{"image_url": a base64 data URL}]; output_format gif takes frame_count and frame_duration_ms; no
// output_compression with it. The body is head + the picture's base64 + tail: the picture is read off the SD card a piece
// at a time, never whole. Same size, quality and settings as a new drawing. A moving one: its first frame goes
#define DRAW_EDIT_URL      "https://api.openai.com/v1/images/edits"
#define DRAW_CHANGE_MAX    160                   // bytes of the change itself (several asked while one is made join up)
#define DRAW_EDIT_BODY_MAX 1536
#define DRAW_EDIT_RAW      1536                  // the picture's bytes a piece (a multiple of 3: 2048 of base64)
#define DRAW_EDIT_GAP_MS   25                    // the pause after a piece in a call (about 60 KB/s: the call first)
int draw_edit_head(char *out, size_t n, const char *name, const char *change, bool anim);   // its length, or -1
int draw_edit_tail(char *out, size_t n, bool anim);
size_t draw_b64_len(size_t bytes);
size_t draw_b64(char *out, const uint8_t *in, size_t n);   // whole threes but for the last piece; no 0 at the end
// The changed drawing's own description: the old one and the change, the oldest words cut when it's too long
void draw_change_name(char *out, size_t n, const char *name, const char *change);
// A change asked before the last one was made: both, in the order asked. The oldest words go when it's too long
void draw_change_join(char *out, size_t n, const char *first, const char *then);
// Does the changed one move? As the picture did, unless they asked for the other kind
bool draw_change_moves(bool was_moving, const char *change);
// After an edit that brought nothing: drawn from its words instead? Never after a refusal, a missing key, or a request
// that may have been paid for (sent whole and then no answer, or a 200 cut off)
bool draw_edit_from_words(int status, bool unsent, bool refused, bool nokey);
// What a call is told as it begins over a drawing (no quotes or backslashes from the name)
void draw_about_text(char *out, size_t n, const char *name, bool anim);
#define DRAW_FROM_WORDS_NOTE "This is a new drawing, so it may look different."
// "usage" at the answer's end, past megabytes nobody needs (an edit's encrypted_edit_state): found as the stream goes by
#define DRAW_USAGE_MOST  (8 * 1024 * 1024)       // never read further than this for it, nor longer
#define DRAW_USAGE_MS    90000
typedef struct {
    char w[24];            // the latest quoted key, or number
    int n;
    bool in_str, esc, in_usage, out_part, done;
    char key[24];
    long text_in, image_in, in_all, out;         // tokens; -1: not seen
} draw_usage_t;
void draw_usage_init(draw_usage_t *u);
void draw_usage_feed(draw_usage_t *u, const char *in, size_t n);   // done once it has what the price needs

// The subject for a log line: at most DRAW_LOG_CHARS characters, "..." if cut, control characters as spaces
void draw_log_subject(char *out, size_t n, const char *subject);
// The subject as kept and shown: spaces trimmed, control characters gone, cut to DRAW_SUBJECT_MAX. false: nothing left
bool draw_subject_clean(char *out, size_t n, const char *subject);

// ---- the answer: data[0].b64_json found in the stream and base64-decoded as it comes, through a small out buffer
// handed to sink (a file on the SD card) each time it fills: the JPEG is never held whole. sink false: it couldn't write
typedef bool (*draw_sink_fn)(void *ctx, const uint8_t *p, size_t n);
typedef struct {
    uint8_t *out;
    size_t cap, k, n;       // the out buffer, what waits in it, the JPEG's bytes so far
    draw_sink_fn sink;
    void *ctx;
    uint8_t head[4], tail[2];   // its first four and last two bytes (a JPEG: FF D8 ... FF D9)
    int st, km;             // where it is (seek the key, its colon, its quote, the data, done), the key matched so far
    uint32_t acc;
    int bits;
    bool esc, bad, wfail;   // a backslash before; not base64 or not written; the sink failed
    bool gif;               // set after init: a GIF was asked for (GIF8 ... 3B), not a JPEG
} draw_scan_t;
void draw_scan_init(draw_scan_t *s, uint8_t *out, size_t cap, draw_sink_fn sink, void *ctx);
void draw_scan_feed(draw_scan_t *s, const char *in, size_t n);
// the picture's closing quote has gone by: the rest of the answer can be left unread
bool draw_scan_complete(const draw_scan_t *s);
bool draw_scan_done(draw_scan_t *s);   // the rest written; the whole string came, and it is a JPEG (FF D8 ... FF D9)
// why it brought no picture, for the use log (cut: the stream ended in an error)
const char *draw_scan_why(const draw_scan_t *s, bool cut);
// what its first bytes say it is: "JPEG" (FF D8), "PNG" (89 50 4E 47), "none" or "other"
const char *draw_magic(const draw_scan_t *s);
// the answer's "output_format" value, found as the stream goes by in any pieces (22 Dec: a 78 KB drawing,
// then one past 192 KB a minute later; does OpenAI sometimes skip jpeg and the compression?). v: "" if not seen
typedef struct {
    int st, km, n;
    char v[8];
} draw_fmt_t;
void draw_fmt_feed(draw_fmt_t *f, const char *in, size_t n);

// ---- what an answer means. dropped: no reply headers, or the body was cut off. attempt: 0 the first try
typedef enum { DRAW_OK, DRAW_RETRY, DRAW_FAIL, DRAW_REFUSED, DRAW_NOKEY, DRAW_LIMIT } draw_outcome_t;   // LIMIT: the month's, nothing asked
// 5xx or a drop: once more, never twice. 4xx never again: 400 with a safety/moderation code is a refusal, 401 the key
draw_outcome_t draw_outcome(int status, bool unsent, bool got_picture, int attempt, const char *err_body);
const char *draw_fail_text(draw_outcome_t o);   // the card's words

// ---- the card in Messages
typedef enum { DC_NONE, DC_LOADING, DC_PICTURE, DC_FAILED, DC_REFUSED } dcard_t;
typedef enum { DE_START, DE_PICTURE, DE_FAIL, DE_REFUSED, DE_TAP } dcev_t;
typedef enum { DA_NONE, DA_DRAW, DA_OPEN } dact_t;
// The next state, and what to do. A tap: a picture opens full screen, a failure draws again, a refusal stays
dcard_t draw_card_next(dcard_t s, dcev_t e, dact_t *act);
// The big reveal (owner OK'd the media bubble 22 Dec): full screen by itself only as a drawing first turns from
// loading into a picture, and only once (revealed, the card's flag, is set by any picture: never on scroll-back)
bool draw_reveal_due(dcard_t was, dcard_t now, bool *revealed);
// One full-screen reveal per drawing, whatever asks: false if
// this drawing was revealed already (a tap still opens it: that path never asks)
bool draw_reveal_take(unsigned revealed, unsigned seq);

// ---- the bubbles' pictures kept for scrolling back (22 Dec).
// Every drawing's four parts
// (217 KB) used to go the moment its bubble left the glass, and come back from the SD card through a JPEG decode on the
// draw task (priority 2, below LVGL's second draw thread on core 1: seconds while you scroll); two drawings in view
// took each other's turn (one card's pixels at a time), round and round. Now the DRAW_PIC_KEEP most recently seen keep
// theirs while PSRAM's largest free block stays at DRAW_PIC_FLOOR or more; under it the least recently seen one off
// the glass goes, one a look (~3x a second), till it's back over. The ones on the glass always stay. Full screen and
// Messages hiding still let them all go (player mode, camcards_release): the cache is for scrolling in Messages.
#define DRAW_PIC_KEEP  3                         // bubbles' pictures kept, the ones in view included (3 x 217 KB at most)
#define DRAW_PIC_FLOOR (300 * 1024)              // PSRAM's largest free block kept at least this while any is kept
// Since 31 Dec (slow memory down to 75-176 KB free in talks about a drawing): one further out of view than a screen goes at
// once, and comes back before it's in view, from DRAW_PIC_NEAR on, if there's room (draw_pic_near). Between the two nothing
// happens, so a scroll back and forth doesn't take turns. The same for the pictures you sent (gallery_talk.c).
#define DRAW_PIC_FAR  466                        // px outside the list
#define DRAW_PIC_NEAR 233
typedef struct {
    bool px, seen;                               // holds its picture; on the glass now
    int64_t at;                                  // when it was last on the glass (the LRU's order; bigger is newer)
    bool far;                                    // more than DRAW_PIC_FAR out of view: it goes, room or not
} draw_pic_t;
// One of bytes (its largest part: part), off the glass but near it: wanted now? Never one that draw_pic_drop would take back
bool draw_pic_near(const draw_pic_t *c, int n, int keep, int off, size_t free_b, size_t largest, size_t bytes, size_t part);
// Which pictures go now: a bit per card (1 << i). keep: how many may hold one (the ones on the glass always do, even
// past keep); largest: PSRAM's largest free block now. Off the glass, the least recently seen go first: all past keep,
// and under the floor one more (the oldest left; again at the next look if still under)
unsigned draw_pic_drop(const draw_pic_t *c, int n, int keep, size_t largest, size_t floor_b);

// ---- the picture made smaller as the decoder hands over its rows (any size down to d x d, box filter), RGB565
typedef void (*draw_row_fn)(void *ctx, int y, const uint16_t *row);
typedef struct {
    int sw, sh, d, sy, stride;
    int y0, rows;           // only rows y0..y0+rows-1 of the d x d picture are written, from out's first row
    uint32_t *acc;          // d x 4: r, g, b, count
    uint16_t *out;
    draw_row_fn put;        // set: each kept row is made in out (one row, d px) and handed to put, its y from 0
    void *ctx;
} draw_shrink_t;
void draw_shrink_init(draw_shrink_t *s, int sw, int sh, int d, uint32_t *acc, uint16_t *out, int stride);
void draw_shrink_crop(draw_shrink_t *s, int rows);   // only the middle rows (the media bubble's centre crop)
// rows handed to put one at a time (out: one row's room, d px) instead of written into out (the media bubble's parts)
void draw_shrink_rows_to(draw_shrink_t *s, draw_row_fn put, void *ctx);
void draw_shrink_row(draw_shrink_t *s, const uint8_t *rgb888);   // the next source row, sw pixels
bool draw_shrink_done(const draw_shrink_t *s);

// ---- asking for a picture (22 Dec: asking for a picture of the weather gave the weather and the
// drawing). Your words ask for a drawing: draw, sketch, paint, illustrate, "picture of", "image of"... One list,
// DRAW_WORDS in draw_logic.c (the Mac's: DRAW_ASK in puffs_bridge.py). A draw ask is never a weather ask.
bool draw_intent(const char *words);

// ---- the draw(subject) function tool in a GPT call (live.c). OpenAI's Live delegation guide, 21 Dec 2026: function
// tools go in session.delegation.responses.tools; a call comes as {"type":"response.event","event":{"type":
// "response.output_item.done","item":{"type":"function_call","call_id","name","arguments"}}}; its result goes back as
// response.item.create with a function_call_output item, then response.create to carry on
#define DRAW_TOOL_JSON \
    "{\"type\":\"function\",\"name\":\"draw\",\"description\":\"Draw a picture on the keychain's round screen. Use it " \
    "whenever they ask you to draw, sketch, paint or picture something, the weather included: then draw only, " \
    "no weather. If they change a picture, still being drawn or already drawn, call it again each time with the whole new " \
    "description, every earlier change kept, the newest change first, under 300 characters. In a talk that began over a drawing, " \
    "put only what they want different in change: that drawing itself is then changed, still or moving as it was: a still one moves only if they plainly ask to animate it. It shows in Messages in about a minute. It can make a moving picture too, a looping animation like a " \
    "GIF: set animated true when they ask for it to move. A picture already drawn can't be made to move: offer to draw it " \
    "again, moving.\"," \
    "\"parameters\":{\"type\":\"object\",\"properties\":{\"subject\":{\"type\":\"string\",\"description\":\"what to draw, " \
    "in a few words, or the whole changed picture\"},\"animated\":{\"type\":\"boolean\",\"description\":\"true only when they ask " \
    "for it to move: animated, a GIF, dancing, waving. On a change, only when they ask to animate the picture itself\"},\"change\":{\"type\":\"string\",\"description\":\"only when this talk " \
    "began over a drawing and they ask to change it or the one it became: just the change, such as give the dragon a red hat. If they plainly ask to animate it, begin with: animate it. Else empty\"}},\"required\":[\"subject\",\"animated\",\"change\"],\"additionalProperties\":false},\"strict\":true}"
#define DRAW_TOOL_HINT \
    "When they ask you to draw, sketch, paint or show a picture of something, the weather too, call draw with the subject in a few words, then " \
    "say it's drawing and will show in Messages in a moment. Never describe the picture as if it were already there. draw can " \
    "make a moving picture (animated true): never say you can't make things move; a picture already drawn can't be made to move, so offer " \
    "to draw it again, moving."
bool draw_is_tool_call(const char *ev_type, const char *inner_type, const char *item_type, const char *name);
const char *draw_tool_reply(bool started);   // the function's result, for GPT to say
// The two events back, one JSON each (call_id: letters, digits, _ and -, 1 to 64). false: a call_id we won't echo
bool draw_tool_output(char *out, size_t n, const char *call_id, bool started);
#define DRAW_TOOL_CONTINUE "{\"type\":\"response.create\"}"

// A drawing cut off on the way in (Wi-Fi dropped): asked once more? Only a 200 that brought no picture and was cut
// off, on the first try
bool draw_cut_retry(bool failed, int status, bool got, const char *why, int attempt);
// The one line in Messages when a drawing doesn't arrive, in plain words
const char *draw_fail_line(bool refused, bool nokey, const char *why);

// ---- the waiting bubble
// How long they take, by kind (a new still, a new moving one, a changed still, a changed moving one), from the ask until
// the picture is on the screen, and how much of the answer had come by then: the last DRAW_TOOK_KEEP of each, on the SD
// card (draw.c). Never the practice's or the screen test's
#define DRAW_TOOK_KEEP 8
#define DRAW_KINDS     4
typedef struct {
    uint32_t magic;
    uint16_t n[DRAW_KINDS];                      // how many ever (the slot is n % DRAW_TOOK_KEEP)
    uint16_t ds[DRAW_KINDS][DRAW_TOOK_KEEP];     // tenths of a second
    uint16_t kb[DRAW_KINDS][DRAW_TOOK_KEEP];
    uint32_t sum;
} draw_times_t;
int draw_time_kind(bool change, bool moving);
void draw_times_add(draw_times_t *t, int kind, int ms, int kb);   // ready to write after it
bool draw_times_ok(const draw_times_t *t);       // as it was written; false: start again from {0}
int draw_times_est(const draw_times_t *t, int kind);              // the median, ms; with none 17, 60, 20 and 23 s (31 Dec)
// How much of an answer that says it's clen long (<= 0: it doesn't) comes before its picture shows. Its length alone isn't
// that: a still's goes on for megabytes after its picture, a moving one is shown at its first frame. So what the last
// ones needed (a still with none yet: DRAW_NEED_STILL), at most clen; 0: not known
#define DRAW_NEED_STILL (140 * 1024)
long draw_times_need(const draw_times_t *t, int kind, long clen);
// The bar and the tiles, per mille: the estimate's curve until the picture starts coming in, then the bytes that came of
// those it needs. Never backwards, whatever is asked again; never past DRAW_BAR_MOST: only the picture ends the wait
#define DRAW_BAR_MOST 970
typedef struct { int16_t at, dl0; } draw_bar_t;  // where it stands, and stood as the picture started coming in
int draw_bar(draw_bar_t *b, int elapsed_ms, int est_ms, long rx, long need);   // need 0: not coming in yet, or not known
// The estimate's curve: 900 at the estimate, slowing after it, never past 950
int draw_ring_permille(int elapsed_ms, int est_ms);
// The line under the ring: "Drawing <subject>" (or "Adding <change>"), the subject cut on a word to fit one line
#define DRAW_RING_LINE_MAX 144   // "Adding " + RING_SUBJECT_MAX (120) + "…", with room
void draw_ring_line(char *out, size_t n, const char *verb, const char *subject);
// The waiting line's lines: its text height over the line height, 1 to most
int draw_wait_lines(int text_h, int line_h, int most);
// In a call, as a drawing lands.
// A context note (session.thinking.append), no reply asked for: JSON for the call's data channel, false if it doesn't fit
bool draw_landed_note(char *out, size_t n, const char *subject, bool ok, bool from_words);   // ok false: it failed for good
// (no retry left). from_words: a change that was drawn anew: they're told it may look different

// ---- a second draw ask while one is drawing
// The voice is told to send the whole picture with the change (draw_reply_text),
// so: the same picture again = DK_SAME (left alone); the old picture's words kept and some added = DK_CHANGE (drawn
// again, merged, "Adding <added>"; one that waits its turn takes the change too, 29 Dec); anything else = DK_NEW (waits its turn, one at most). In doubt, the old one is kept
typedef enum { DK_SAME, DK_CHANGE, DK_NEW } draw_kind_t;
draw_kind_t draw_kind(const char *cur, const char *next, char *added, size_t n);
typedef enum { DR_STARTED, DR_CHANGED, DR_QUEUED, DR_SAME, DR_FULL, DR_NOT, DR_EDIT, DR_EDIT_NEXT } draw_reply_t;
// What the voice is told (no quotes or backslashes from the subject: it goes into JSON as it is)
void draw_reply_text(char *out, size_t n, draw_reply_t r, const char *subject);
bool draw_tool_output_text(char *out, size_t n, const char *call_id, const char *text);
