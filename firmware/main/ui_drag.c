#include "ui_drag.h"
#include "lvgl.h"
#include "drag_logic.h"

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

float ui_drag_velocity(const ui_drag_t *g) { return gp_velocity(&g->tr); }
float ui_drag_rest(const ui_drag_t *g) { return gp_project((float)g->d, gp_velocity(&g->tr)); }
float ui_drag_project(float pos, float v_px_ms) { return gp_project(pos, v_px_ms); }
bool ui_drag_past_half(float pos, float v_px_ms, float d) { return gp_project(pos, v_px_ms) > d / 2; }
bool ui_drag_settle_open(float start, float pos, float v_px_ms, float d) { return drag_settle_open(start, pos, v_px_ms, d); }

int ui_drag_release(ui_drag_t *g, int32_t pos, int32_t page, int32_t min_px)
{
    ui_drag_move(g, pos);
    if (g->d < min_px && g->d > -min_px) return 0;
    float rest = ui_drag_rest(g);
    return rest > page / 2 ? 1 : rest < -page / 2 ? -1 : 0;
}

int ui_drag_edge(int32_t start_y, int32_t screen_h, int32_t edge_px)
{
    if (start_y < edge_px) return -1;
    if (start_y >= screen_h - edge_px) return 1;
    return 0;
}
