#include "cam_alert_logic.h"
#include <ctype.h>
#include <string.h>

bool cam_alert_may_show(bool awake, bool home, bool busy, bool music, bool panel)
{
    return awake && home && !busy && !music && !panel;
}

bool cam_alert_id_ok(const char *id)
{
    size_t len = id ? strlen(id) : 0;
    if (len == 0 || len > 20) return false;
    for (size_t i = 0; i < len; i++)
        if (!isalnum((unsigned char)id[i])) return false;
    return true;
}

bool cam_alert_parse(const char *what, char *id, size_t n)
{
    if (!what || !id || n < 2 || strncmp(what, "camera ", 7)) return false;
    const char *s = what + 7;
    if (!cam_alert_id_ok(s) || strlen(s) >= n) return false;
    memcpy(id, s, strlen(s) + 1);
    return true;
}

bool cam_quiet_hours(bool clock_set, int hour, int min)
{
    if (!clock_set) return true;   // unknown time: the safe side
    int m = hour * 60 + min;
    return m >= CAM_QUIET_FROM || m < CAM_QUIET_TO;
}

cam_wifi_t cam_rest_wifi(bool on_battery, int stage, bool quiet, bool wifi_off_rest)
{
    if (!on_battery || stage == CAM_STAGE_AWAKE) return CAM_WIFI_ON;
    if (quiet) return CAM_WIFI_NIGHT;
    if (stage == CAM_STAGE_ZZZ && !wifi_off_rest) return CAM_WIFI_ON;
    return CAM_WIFI_CHECK;
}

int cam_alert_ring_deg(int64_t shown_ms, int total_ms)
{
    if (total_ms <= 0 || shown_ms >= total_ms) return 0;
    if (shown_ms <= 0) return 360;
    return (int)((int64_t)360 * (total_ms - shown_ms) / total_ms);
}

cam_pending_t cam_alert_pending(bool awake, bool on_battery, bool wake_asked, int64_t age_ms)
{
    if (awake) return CAM_TRY;
    if (!wake_asked) return CAM_WAKE;   // on battery too (owner, 18 Dec 8:47 AM)
    if (age_ms <= CAM_ALERT_WAIT_MS) return CAM_WAIT;
    // asked to wake and it didn't: the card only (on battery: still shows if you wake it soon)
    return on_battery && age_ms <= CAM_ALERT_LATE_MS ? CAM_WAIT : CAM_DROP;
}

bool camplay_idle_release_due(bool clip_on, long long idle_ms)
{
    return !clip_on && idle_ms >= CAMPLAY_IDLE_MS;
}

const char *camcard_ready_word(float shown, bool hidden)
{
    if (hidden || shown <= 0.0f) return "ready before Messages showed";
    if (shown < 1.0f) return "Messages sliding in (the card may have been dark)";
    return "Messages already open (the card was dark till now)";
}

void cam_still_into(uint16_t *out, const uint16_t *px)
{
    const int S = CAM_STILL_PX, D = CAM_ALERT_PX;
    for (int y = 0; y < D; y++) {
        int fy = y * (S - 1) * 256 / (D - 1), y0 = fy >> 8, wy = fy & 255, y1 = y0 + 1 < S ? y0 + 1 : y0;
        const uint16_t *r0 = px + y0 * S, *r1 = px + y1 * S;
        uint16_t *o = out + y * D;
        for (int x = 0; x < D; x++) {
            int fx = x * (S - 1) * 256 / (D - 1), x0 = fx >> 8, wx = fx & 255, x1 = x0 + 1 < S ? x0 + 1 : x0;
            uint32_t a = r0[x0], b = r0[x1], c = r1[x0], d = r1[x1];
            int w00 = (256 - wx) * (256 - wy), w01 = wx * (256 - wy), w10 = (256 - wx) * wy, w11 = wx * wy;
            uint32_t R = ((a >> 11) * w00 + (b >> 11) * w01 + (c >> 11) * w10 + (d >> 11) * w11) >> 16;
            uint32_t G = (((a >> 5) & 63) * w00 + ((b >> 5) & 63) * w01 + ((c >> 5) & 63) * w10 + ((d >> 5) & 63) * w11) >> 16;
            uint32_t B = ((a & 31) * w00 + (b & 31) * w01 + (c & 31) * w10 + (d & 31) * w11) >> 16;
            o[x] = (uint16_t)(R << 11 | G << 5 | B);
        }
    }
}

int cam_fold_at(float v, int cx, int cy, int *x, int *y)
{
    v = v < 0 ? 0 : v > 1 ? 1 : v;
    int side = (int)(CAM_ALERT_PX + (CAM_STILL_PX - CAM_ALERT_PX) * v + 0.5f) & ~1;
    *x = (int)(233 + (cx - 233) * v + 0.5f) - side / 2;
    *y = (int)(233 + (cy - 233) * v + 0.5f) - side / 2;
    return side;
}

// One screen row of the move, pixels x0..x1 into d: Messages' picture (sheet: its row, from screen x 0; NULL: black)
// with the video over it (the still at side x side from vx, vy). Written once each, into LVGL's own draw buffer.
void cam_fold_row(uint16_t *d, int x0, int x1, int y, const uint16_t *sheet, const uint16_t *still, int vx, int vy, int side)
{
    int a = x1 + 1, b = x1 + 1;   // the video's pixels in this row: a..b-1
    if (still && y >= vy && y < vy + side) {
        a = vx < x0 ? x0 : vx > x1 + 1 ? x1 + 1 : vx;
        b = vx + side < a ? a : vx + side > x1 + 1 ? x1 + 1 : vx + side;
    }
    if (sheet) {
        memcpy(d, sheet + x0, (size_t)(a - x0) * 2);
        memcpy(d + (b - x0), sheet + b, (size_t)(x1 + 1 - b) * 2);
    } else {
        memset(d, 0, (size_t)(a - x0) * 2);
        memset(d + (b - x0), 0, (size_t)(x1 + 1 - b) * 2);
    }
    if (b <= a) return;
    const uint16_t *s = still + (size_t)((y - vy) * CAM_STILL_PX / side) * CAM_STILL_PX;
    uint32_t step = ((uint32_t)CAM_STILL_PX << 16) / side, fx = step * (uint32_t)(a - vx);
    for (uint16_t *p = d + (a - x0), *end = d + (b - x0); p < end; fx += step) *p++ = s[fx >> 16];
}

void cam_fold_px(uint16_t *out, const uint16_t *still, int side)
{
    uint32_t step = ((uint32_t)CAM_STILL_PX << 16) / side;
    int was = -1;
    for (int y = 0; y < side; y++) {
        uint16_t *d = out + (size_t)y * CAM_ALERT_PX;
        int sy = y * CAM_STILL_PX / side;
        if (sy == was) { memcpy(d, d - CAM_ALERT_PX, side * 2); continue; }   // the same line again
        was = sy;
        const uint16_t *s = still + (size_t)sy * CAM_STILL_PX;
        uint32_t fx = 0;
        for (int x = 0; x < side; x++, fx += step) d[x] = s[fx >> 16];
    }
}
