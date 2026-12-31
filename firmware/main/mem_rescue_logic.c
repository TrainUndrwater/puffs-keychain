#include "mem_rescue_logic.h"

bool mem_retake_due(mem_retake_t *s, int64_t now_ms, bool held, bool blocked, size_t largest)
{
    if (held || blocked || largest < (size_t)MEM_RESCUE_RETAKE_KB * 1024) { s->calm_since = -1; return false; }
    if (s->calm_since < 0 || s->calm_since == 0) s->calm_since = now_ms > 0 ? now_ms : 1;
    return now_ms - s->calm_since >= MEM_RESCUE_HOLD_MS;
}
int mem_fail_kind(bool dma, bool spiram, bool internal)
{
    return dma ? MEM_FAIL_DMA : spiram ? MEM_FAIL_PSRAM : internal ? MEM_FAIL_INTERNAL : MEM_FAIL_ANY;
}
const char *mem_fail_name(int kind)
{
    static const char *const N[MEM_FAIL_KINDS] = { "internal", "psram", "dma", "any" };
    return kind >= 0 && kind < MEM_FAIL_KINDS ? N[kind] : "?";
}
bool mem_fail_hopeless(int kind, size_t size, size_t internal_all) { return kind == MEM_FAIL_INTERNAL && size > internal_all; }
