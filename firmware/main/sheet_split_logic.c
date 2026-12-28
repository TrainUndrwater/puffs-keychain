#include "sheet_split_logic.h"

float sheet_split(int frames, int64_t t0_us, int64_t f1_us, int64_t end_us, int *first_ms)
{
    *first_ms = f1_us > t0_us ? (int)((f1_us - t0_us) / 1000) : 0;
    if (frames < 2 || !f1_us || end_us <= f1_us) return 0;
    return (frames - 1) * 1000000.0f / (float)(end_us - f1_us);
}
