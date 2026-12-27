#include "freeze_snap.h"
#include <stdio.h>
#include <string.h>

const char *const FREEZE_SNAP_NAMES[FREEZE_SNAP_TASKS] = { "lvgl", "swdraw", "main", "gallery", "sprites", "camplay", "watch", "cameras" };

int freeze_snap_line(char *out, size_t n, const char *name, char state, const uint32_t *pcs, int npcs)
{
    if (!out || !n) return 0;
    int k = snprintf(out, n, "freeze: %s %c", name && *name ? name : "?", state ? state : '?');
    for (int i = 0; i < npcs && pcs && pcs[i] && k > 0 && (size_t)k < n; i++)
        k += snprintf(out + k, n - (size_t)k, i ? " < 0x%08lx" : " 0x%08lx", (unsigned long)pcs[i]);
    return k < 0 ? 0 : (size_t)k >= n ? (int)n - 1 : k;
}
