#include "mem_note.h"
#include <stddef.h>
#include "esp_heap_caps.h"
#include "use_log.h"

// the pool's own (bigbuf.c) when the build has it; without the pool nothing is held
__attribute__((weak)) size_t bigbuf_pooled(void) { return 0; }

void mem_note(const char *where)
{
    size_t pooled = bigbuf_pooled();
    use_log("mem %s: internal free %u low %u largest %u KB; PSRAM free %u largest %u KB, pooled %u KB", where ? where : "?",
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(pooled / 1024));
}
