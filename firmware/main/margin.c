#include "margin.h"

int margin_src(int addr, int gap)
{
    if (addr < 0 || addr >= MARGIN_ADDRS) return -1;
    if (addr < gap) return 0;
    if (addr >= gap + MARGIN_H) return MARGIN_H - 1;
    return -1;
}

void margin_row(uint16_t *dst, const uint16_t *lvgl_row, int n)
{
    for (int i = 0; i < n; i++) dst[i] = (uint16_t)((lvgl_row[i] >> 8) | (lvgl_row[i] << 8));
}

int margin_probe_slot(int y)
{
    if (y >= 0 && y < 8) return y / 2;
    if (y >= 474 && y < 480) return 4 + (y - 474) / 2;
    return -1;
}
