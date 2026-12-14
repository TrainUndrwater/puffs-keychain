// Moving a sheet, page or card by its translate style, without a layout pass over every
// screen (perf/30fps, 13 Dec). LVGL treats a translate change as a layout change: it marks
// the object, its parent and the screen dirty, and the next frame walks all ~1,200 objects
// (hidden panels too) to find them: about 4.5 ms for every moved frame, and all the walk
// does for a translate is move that one object (lv_obj_refr_pos). The linker wraps the two
// setters (main/CMakeLists.txt); here LVGL's setter runs as always, then, when nothing else
// was waiting for a layout pass, the object is moved at once with LVGL's own lv_obj_refr_pos
// and the three dirty marks are taken back. Anything not plainly that case is left to the
// normal pass:
//   - something was already dirty (the pass is needed anyway),
//   - the object is placed by its parent's flex/grid (the parent's layout moves it),
//   - the parent sizes itself to its content (a moved child could resize it),
//   - the object is a widget (image, label, ...) whose own handler may react to the change;
//     only plain containers, which is what the sheets, pages, strips and cards are.
#include "lvgl.h"
#include "src/core/lv_obj_private.h"

void __real_lv_obj_set_style_translate_x(lv_obj_t *obj, int32_t value, lv_style_selector_t selector);
void __real_lv_obj_set_style_translate_y(lv_obj_t *obj, int32_t value, lv_style_selector_t selector);

static uint32_t s_fast, s_slow;

static void translate(lv_obj_t *obj, int32_t value, lv_style_selector_t selector, bool is_x)
{
    lv_obj_t *parent = obj ? lv_obj_get_parent(obj) : NULL;
    lv_obj_t *scr = obj ? lv_obj_get_screen(obj) : NULL;
    bool fast = parent && scr && selector == 0 && lv_obj_get_class(obj) == &lv_obj_class &&
                !scr->scr_layout_inv && !obj->layout_inv && !parent->layout_inv &&
                !obj->readjust_scroll_after_layout && !parent->readjust_scroll_after_layout &&
                !lv_obj_is_layout_positioned(obj) &&
                lv_obj_get_style_width(parent, LV_PART_MAIN) != LV_SIZE_CONTENT &&
                lv_obj_get_style_height(parent, LV_PART_MAIN) != LV_SIZE_CONTENT;
    if (is_x) __real_lv_obj_set_style_translate_x(obj, value, selector);
    else __real_lv_obj_set_style_translate_y(obj, value, selector);
    if (!fast) { s_slow++; return; }
    // only this setter's own marks may be taken back: an event handler it ran may have asked
    // for more (a scroll to readjust, another object dirtied: then the pass must run)
    if (obj->readjust_scroll_after_layout || parent->readjust_scroll_after_layout) { s_slow++; return; }
    lv_obj_refr_pos(obj);   // what the layout pass would do for it
    obj->layout_inv = 0;
    parent->layout_inv = 0;
    scr->scr_layout_inv = 0;
    s_fast++;
}

void __wrap_lv_obj_set_style_translate_x(lv_obj_t *obj, int32_t value, lv_style_selector_t selector) { translate(obj, value, selector, true); }
void __wrap_lv_obj_set_style_translate_y(lv_obj_t *obj, int32_t value, lv_style_selector_t selector) { translate(obj, value, selector, false); }

void translate_fast_stats(uint32_t *fast, uint32_t *slow) { *fast = s_fast; *slow = s_slow; }
