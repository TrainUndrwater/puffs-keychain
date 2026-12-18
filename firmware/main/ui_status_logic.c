#include "ui_status_logic.h"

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
