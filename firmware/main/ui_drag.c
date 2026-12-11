#include "ui_drag.h"
#include "lvgl.h"

void ui_drag_begin(ui_drag_t *g, int32_t pos)
{
    gp_track_reset(&g->tr);
    g->p0 = pos;
    g->d = 0;
    gp_track(&g->tr, lv_tick_get(), pos);
}

int32_t ui_drag_move(ui_drag_t *g, int32_t pos)
{
    gp_track(&g->tr, lv_tick_get(), pos);
    g->d = pos - g->p0;
    return g->d;
}

float ui_drag_rest(const ui_drag_t *g) { return gp_project((float)g->d, gp_velocity(&g->tr)); }

int ui_drag_release(ui_drag_t *g, int32_t pos, int32_t page, int32_t min_px)
{
    ui_drag_move(g, pos);
    if (g->d < min_px && g->d > -min_px) return 0;
    float rest = ui_drag_rest(g);
    return rest > page / 2 ? 1 : rest < -page / 2 ? -1 : 0;
}
