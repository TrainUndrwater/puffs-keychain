#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
// The rest screen (29 Dec): after a minute idle only home's own clock stays, dim, where it always is;
// on battery the panel then goes off, day and night. On the charger the time stays. (Before: the Z's, then a green dot.)
// The panel while only the time shows: levels of its own, not a share of the slider, by day (sunrise to sunset) and by night. These
// are where they start; rest_level.h changes and keeps them. The panel gets 38 and 12 of 255 (31 Dec: 20 by day was too dark)
#define REST_DAY_PCT 15
#define REST_NIGHT_PCT 5
#define REST_PCT_MIN 3
#define REST_PCT_MAX 40
#define REST_GLIDE_MS 300       // from one to the other while the time shows
#define REST_CLOCK_SEC 600      // on battery: the time, then off
#define REST_CLOCK_NIGHT_SEC 180   // ...10:30 PM to 7 AM
#define WAKE_RAMP_MS 200        // from the time to the slider's level, the face coming in with it

// the time has had its turn: the panel goes off. No clock to show: at once
static inline bool rest_off_due(bool on_battery, bool clock, bool night, int64_t shown_ms)
{
    return !clock || (on_battery && shown_ms >= (int64_t)(night ? REST_CLOCK_NIGHT_SEC : REST_CLOCK_SEC) * 1000);
}
// off, and on the charger with a clock: the time comes back
static inline bool rest_time_back(bool power_known, bool on_battery, bool clock) { return power_known && !on_battery && clock; }

// Awake for one of our own remote commands and not touched since (30 Dec): on battery it goes straight to off, soon. Times in ms
// since boot, 0: never. woke: when the screen last came on
#define REST_OURS_SEC 15
static inline bool rest_ours(bool on_battery, int64_t woke, int64_t owner, int64_t remote)
{
    return on_battery && remote && remote >= woke - 2000 && owner < woke && owner < remote;
}

static inline bool rest_pct_ok(int pct) { return pct >= REST_PCT_MIN && pct <= REST_PCT_MAX; }
// "day 15", "night 5", nothing before or after
static inline bool rest_cmd_read(const char *s, bool *day, int *pct)
{
    const bool d = !strncmp(s, "day ", 4);
    if (!d && strncmp(s, "night ", 6)) return false;
    s += d ? 4 : 6;
    int v = 0, n = 0;
    for (; n < 2 && *s >= '0' && *s <= '9'; n++) v = v * 10 + *s++ - '0';
    if (!n || *s || !rest_pct_ok(v)) return false;
    *day = d;
    *pct = v;
    return true;
}

static inline int rest_ramp_pct(int from, int to, int64_t ms)
{
    if (ms <= 0) return from;
    if (ms >= WAKE_RAMP_MS) return to;
    return from + (int)((to - from) * ms / WAKE_RAMP_MS);
}
// Burn-in: where the clock sits after n minutes at rest, up to 3 px off its place (0: exactly there)
static inline void rest_shift(int n, int *dx, int *dy)
{
    static const int8_t D[9][2] = { { 0, 0 }, { 2, -1 }, { 3, 1 }, { 1, 3 }, { -1, 2 }, { -3, 1 }, { -2, -1 }, { -1, -3 }, { 1, -2 } };
    n = n < 0 ? 0 : n % 9;
    *dx = D[n][0];
    *dy = D[n][1];
}
// Is the sun up there at t (UTC seconds)? Its height worked out from the time and the place, nothing asked for: right to about a
// minute, and no time zone or summer time in it. Up: its upper edge over the horizon, as sunrise tables say it (-0.833 degrees)
static inline bool rest_sun_up(double lat, double lon, int64_t t)
{
    const double R = 0.017453292519943295, d = (double)t / 86400 - 10957.5;            // days since noon, 1 Jan 2000
    const double g = (357.529 + 0.98560028 * d) * R, q = 280.459 + 0.98564736 * d;
    const double l = (q + 1.915 * sin(g) + 0.020 * sin(2 * g)) * R, e = (23.439 - 0.00000036 * d) * R;
    const double ra = atan2(cos(e) * sin(l), cos(l)), dec = asin(sin(e) * sin(l));
    const double h = (280.46062 + 360.98564737 * d + lon) * R - ra;
    return sin(lat * R) * sin(dec) + cos(lat * R) * cos(dec) * cos(h) > -0.014538;
}
// now: 0 or a clock not set yet: night. placed: home's place is known (not yet: night too)
static inline bool rest_by_day(bool placed, double lat, double lon, int64_t now)
{
    return placed && now > 1700000000 && rest_sun_up(lat, lon, now);
}
// The sun's next rise and set as seen from t's own day: the edges within 12 h of the noon nearest to it. False: none (far north)
static inline bool rest_sun_times(double lat, double lon, int64_t t, int64_t *up, int64_t *down)
{
    const int64_t shift = (int64_t)(lon * 240), noon = (t + shift) / 86400 * 86400 + 43200 - shift;   // the sun's own noon, about
    *up = *down = 0;
    for (int half = 0; half < 2; half++) {
        int64_t in = noon, out = noon + (half ? 43200 : -43200);
        if (!rest_sun_up(lat, lon, in) || rest_sun_up(lat, lon, out)) return false;
        while (in - out > 20 || out - in > 20) { const int64_t m = (in + out) / 2; if (rest_sun_up(lat, lon, m)) in = m; else out = m; }
        *(half ? down : up) = in;
    }
    return true;
}
