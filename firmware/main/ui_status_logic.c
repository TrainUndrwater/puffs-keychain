#include "ui_status_logic.h"
#include <stdio.h>
#include <string.h>

ui_status_batt_t ui_status_batt(int pct, bool charging)
{
    ui_status_batt_t b = { 0, false, charging, pct >= 0 };
    if (pct < 0) return b;
    if (pct > 100) pct = 100;
    b.fill5 = (pct + 2) / 5 * 5;
    b.low = pct <= UI_STATUS_LOW_PCT && !charging;
    return b;
}
bool ui_status_batt_same(ui_status_batt_t a, ui_status_batt_t b)
{
    return a.fill5 == b.fill5 && a.low == b.low && a.charging == b.charging && a.known == b.known;
}
int ui_status_fill_px(ui_status_batt_t b, int inner_w)
{
    if (!b.known) return 0;
    int w = b.fill5 * inner_w / 100;
    return w < 2 && b.fill5 > 0 ? 2 : w;   // a sliver stays visible
}

int ui_status_max_w(int d, int y)
{
    int r = d / 2, up = r - y, half = 0;
    while ((half + 1) * (half + 1) + up * up <= r * r) half++;
    return 2 * half;
}
static int width(const ui_status_fit_t *f, ui_status_parts_t p, int text)
{
    int w = 2 * f->pad - f->gap;
#define ADD(x) (w += f->gap + (x))
    if (p.head) ADD(p.head);
    if (text) ADD(text);
    if (f->dots) w += 4 + UI_STATUS_DOTS_W;
    if (f->div >= 0) ADD(1 + 2 * f->div);
    if (f->bell) ADD(UI_STATUS_BELL_W);
    if (p.batt) ADD(UI_STATUS_BATT_W);
    if (p.batt && p.bolt) w += 4 + p.bolt;
#undef ADD
    return w;
}
void ui_status_fit(const char *text, ui_status_parts_t p, int max, int (*text_w)(const char *), ui_status_fit_t *f)
{
    static const struct { signed char pad, gap, div; bool dots, bell; } STEP[] = {
        { 14, 8, 2, true, true }, { 12, 5, 1, true, true }, { 12, 5, -1, true, true }, { 12, 5, -1, false, true }, { 12, 5, -1, false, false } };
    const int cap = (int)sizeof(f->text) - 4;   // ("..." and its end)
    for (int i = 0; i < 5; i++) {
        *f = (ui_status_fit_t){ .pad = STEP[i].pad, .gap = STEP[i].gap, .div = *text ? STEP[i].div : -1, .dots = p.dots && STEP[i].dots, .bell = p.bell && STEP[i].bell };
        for (const char *t = text;; ) {
            int k = (int)strcspn(t, "\n");
            int m = k < cap ? k : cap;
            while (m < k && m > 0 && ((unsigned char)t[m] & 0xC0) == 0x80) m--;   // letters whole
            snprintf(f->text, sizeof(f->text), "%.*s", m, t);
            f->w = width(f, p, *f->text ? text_w(f->text) : 0);
            if (f->w <= max && k <= cap) return;
            if (!t[k]) break;
            t += k + 1;
        }
    }
    int k = (int)strlen(f->text);               // a name of any length: whole words, else whole letters, and "..."
    bool words = strchr(f->text, ' ') != NULL;
    while (k > 0) {
        do k--; while (k > 0 && ((unsigned char)f->text[k] & 0xC0) == 0x80);
        if (words && f->text[k] != ' ' && k > 0) continue;
        if (words && k == 0) {                  // its first word alone is too long
            words = false;
            k = (int)strcspn(f->text, " ");
            continue;
        }
        char cut[sizeof(f->text)];
        while (k > 0 && f->text[k - 1] == ' ') k--;
        snprintf(cut, sizeof(cut), "%.*s\xE2\x80\xA6", k, f->text);
        f->w = width(f, p, text_w(cut));
        if (f->w <= max) { memcpy(f->text, cut, sizeof(cut)); return; }
    }
    f->text[0] = 0;
    f->w = width(f, p, 0);
}

ui_bar_t ui_status_home_bar(bool updating, bool drawing, bool music, bool low)
{
    return updating ? UI_BAR_UPDATING : drawing ? UI_BAR_DRAWING : music ? UI_BAR_MUSIC : low ? UI_BAR_LOW : UI_BAR_NOTHING;
}
