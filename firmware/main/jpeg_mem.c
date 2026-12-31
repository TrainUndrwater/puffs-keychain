// The JPEG library's own memory (esp_new_jpeg, linked with --wrap in CMakeLists.txt). It asks for its tables "internal
// first" (~9 KB a decoder plus its Huffman tables), and the decoder is kept a minute after its last picture
// (camplay.c), so they sat in internal RAM through a drawing and the camera player (22 Dec 11:21 AM: 6 KB left).
// Now they go internal only while IRAM_JPEG_FLOOR stays free after them, PSRAM otherwise: as fast as before when there
// is room, and never the allocation that takes internal RAM to the bottom. What it holds internally shows in the
// tripwire's line (iram_trip.c).
#include <stdatomic.h>
#include <stddef.h>
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "iram_logic.h"
#include "jpeg_mem.h"
#include "live.h"
#include "calm_call_logic.h"   // a call live: PSRAM only (28 Dec)

#define CAPS_IN (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define CAPS_PS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static atomic_int s_in_bytes;   // what the library holds in internal RAM now

void *__real_jpeg_calloc(size_t n, size_t size);
void *__real_jpeg_calloc_align(size_t size, int aligned);
void __real_jpeg_free(void *p);
void __real_jpeg_free_align(void *p);

static void *counted(void *p)
{
    if (p && esp_ptr_internal(p)) atomic_fetch_add(&s_in_bytes, (int)heap_caps_get_allocated_size(p));
    return p;
}

static void uncount(void *p)
{
    if (p && esp_ptr_internal(p)) atomic_fetch_sub(&s_in_bytes, (int)heap_caps_get_allocated_size(p));
}

static bool inside(size_t n)
{
    if (!calm_iram_take_ok(calm_call_live(live_mem_state()))) return false;   // a call live: the tables in PSRAM (28 Dec, 11 KB left)
    return iram_room(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                     n, IRAM_JPEG_FLOOR);
}

void *__wrap_jpeg_calloc_inner(size_t size)
{
    void *p = inside(size) ? heap_caps_calloc(1, size, CAPS_IN) : NULL;
    if (!p) p = heap_caps_calloc(1, size, CAPS_PS);
    if (!p) p = heap_caps_calloc(1, size, CAPS_IN);   // no PSRAM left: internal after all, as the library would
    return counted(p);
}

void *__wrap_jpeg_calloc_align_inner(size_t size, int aligned)
{
    void *p = inside(size + aligned) ? heap_caps_aligned_calloc(aligned, 1, size, CAPS_IN) : NULL;
    if (!p) p = heap_caps_aligned_calloc(aligned, 1, size, CAPS_PS);
    if (!p) p = heap_caps_aligned_calloc(aligned, 1, size, CAPS_IN);
    return counted(p);
}

// PSRAM first already; only counted, in case they fall back to internal
void *__wrap_jpeg_calloc(size_t n, size_t size) { return counted(__real_jpeg_calloc(n, size)); }
void *__wrap_jpeg_calloc_align(size_t size, int aligned) { return counted(__real_jpeg_calloc_align(size, aligned)); }
void __wrap_jpeg_free(void *p) { uncount(p); __real_jpeg_free(p); }
void __wrap_jpeg_free_align(void *p) { uncount(p); __real_jpeg_free_align(p); }

unsigned jpeg_mem_internal(void)
{
    int n = atomic_load(&s_in_bytes);
    return n > 0 ? (unsigned)n : 0;
}
