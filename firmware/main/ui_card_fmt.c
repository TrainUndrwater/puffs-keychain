// ui_card_fmt: the card's age text, apart from LVGL so the host tests can compile it.
#include <stdio.h>
#include <time.h>
#include <stddef.h>

static long day_number(int y, int m, int d)   // days since 1970-01-01, m 1..12 (civil calendar)
{
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

const char *ui_card_age(const struct tm *when, const struct tm *now, char *buf, size_t n)
{
    static const char *const WD[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *const MO[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    long days = day_number(now->tm_year + 1900, now->tm_mon + 1, now->tm_mday)
              - day_number(when->tm_year + 1900, when->tm_mon + 1, when->tm_mday);
    if (days <= 0) {   // today (or a clock a little ahead): the time
        int h = when->tm_hour % 12;
        snprintf(buf, n, "%d:%02d %s", h ? h : 12, when->tm_min, when->tm_hour < 12 ? "AM" : "PM");
    } else if (days == 1) {
        snprintf(buf, n, "Yesterday");
    } else if (days < 7) {
        long wd = (day_number(when->tm_year + 1900, when->tm_mon + 1, when->tm_mday) + 4) % 7;   // 1 Jan 1970 was a Thursday
        snprintf(buf, n, "%s", WD[wd < 0 ? wd + 7 : wd]);
    } else {
        snprintf(buf, n, "%s %d", MO[when->tm_mon % 12], when->tm_mday);
    }
    return buf;
}

// The perf log's frame-gap buckets (main.c): 0 up to 20 ms, 1 up to 33, 2 up to 50, 3 over
int perf_gap_bucket(int ms) { return ms <= 20 ? 0 : ms <= 33 ? 1 : ms <= 50 ? 2 : 3; }
