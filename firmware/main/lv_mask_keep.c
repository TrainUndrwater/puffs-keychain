// lv_mask_keep.c: LVGL's rounded-corner circle cache is never wiped behind a draw's back.
//
// A face picked in Faces (44f209e) reset Puffs: task swdraw, lv_draw_mask_radius -> get_next_line,
// a read at 0x1c. A circle cache entry in use had been zeroed (its opa_start_on_y NULL, y 14). In LVGL 9.4 the
// only code that zeroes entries is lv_draw_sw_mask_cleanup(), which lv_refr.c calls at the end of every display
// refresh without the cache's mutex and without looking at used_cnt: a rounded fill still being drawn by the draw
// thread for any layer the refresh didn't wait for loses its circle mid-draw. Taking entries and giving them back
// is guarded by the mutex and used_cnt already, and an entry is rebuilt (its old buffer freed) only when it is
// unused and needed for another radius, so the wipe is only a memory trim: at most 16 entries of radius * 6 + 6
// bytes (about 22 KB, PSRAM). Skipped here, so an entry in use can't be pulled away, whichever draw races the
// refresh's end. (Puffs never deletes its display, the one other place the cache would matter.)
void __wrap_lv_draw_sw_mask_cleanup(void) {}
