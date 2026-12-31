// See push_motion.h
#include "push_motion.h"
#define STEP_MS 4
int pm_rests(float shift_px) { return shift_px < PM_STILL_PX ? 1 : shift_px >= PM_DRAG_PX ? -1 : 0; }
int pm_pressed(int signal, int near, int firm)
{
    if (firm <= PM_LIGHT) firm = PM_FIRM;
    const int a = signal <= PM_LIGHT ? 0 : signal >= firm ? 1000 : (signal - PM_LIGHT) * 1000 / (firm - PM_LIGHT);
    const int b = near <= PM_NEAR_FROM ? 0 : near >= 1000 ? 1000 : (near - PM_NEAR_FROM) * 1000 / (1000 - PM_NEAR_FROM), most = a > b ? a : b;
    return signal > 0 || b ? PM_REST + (1000 - PM_REST) * most / 1000 : 0;
}
float pm_size(float e, float most) { return 1 - (1 - most) * e; }
float pm_step(pm_t *m, int pressed, int dt_ms, int rests)
{
    if (rests < 0) m->off = true;
    else if (rests > 0) m->off = false;    // (neither: as it was)
    if (m->off || pressed <= 0) m->to = 0;
    else if (!m->to || pressed >= 1000 || pressed - m->to > PM_JITTER || m->to - pressed > PM_JITTER) m->to = pressed;
    const bool in = m->to > 0;
    const float to = m->to / 1000.0f, w = 6.2831853f / (in ? PM_IN_S : PM_BACK_S), d = in ? PM_IN_D : PM_BACK_D;
    if (!in && m->e <= 0) { m->e = m->v = 0; return 0; }
    for (; dt_ms > 0; dt_ms -= STEP_MS) {
        const float s = (dt_ms < STEP_MS ? dt_ms : STEP_MS) / 1000.0f;
        m->v += (w * w * (to - m->e) - 2 * d * w * m->v) * s;
        m->e += m->v * s;
        if (m->e > 1) { m->e = 1; m->v = 0; }
        if (m->e <= 0) { m->e = m->v = 0; if (!in) return 0; }
    }
    return m->e;
}
