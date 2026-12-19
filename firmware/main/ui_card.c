#include "ui_card.h"

LV_FONT_DECLARE(inter_semibold_24);
LV_FONT_DECLARE(inter_regular_23);
LV_FONT_DECLARE(inter_regular_21);

// children, in order: [0] lead slot, [1] text column; the column holds top, main, sub
enum { K_LEAD, K_COL };
enum { T_TOP, T_MAIN, T_SUB };

static lv_obj_t *plain(lv_obj_t *par)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    return o;
}
static lv_obj_t *line(lv_obj_t *par, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(f));
    lv_label_set_text(l, "");
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    return l;
}

lv_obj_t *ui_card_create(lv_obj_t *parent, int w)
{
    lv_obj_t *c = plain(parent);
    lv_obj_set_size(c, w, UI_CARD_H);
    lv_obj_set_style_radius(c, UI_CARD_RADIUS, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(UI_CARD_FILL), 0);
    lv_obj_set_style_bg_opa(c, UI_CARD_OPA, 0);
    lv_obj_set_style_margin_bottom(c, UI_CARD_GAP, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *lead = plain(c);   // K_LEAD
    lv_obj_set_size(lead, UI_CARD_LEAD, UI_CARD_H);
    lv_obj_set_pos(lead, 0, 0);
    lv_obj_t *col = plain(c);    // K_COL
    lv_obj_set_size(col, w - UI_CARD_LEAD - UI_CARD_PAD, UI_CARD_H);
    lv_obj_set_pos(col, UI_CARD_LEAD, 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_t *top = plain(col);  // T_TOP: the left and right grey words
    lv_obj_set_size(top, LV_PCT(100), lv_font_get_line_height(&inter_regular_21));
    lv_obj_add_flag(top, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *l = lv_label_create(top);
        lv_obj_set_style_text_font(l, &inter_regular_21, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(UI_CARD_SUB_COL), 0);
        lv_label_set_text(l, "");
        lv_obj_align(l, i ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, 0, 0);
    }
    lv_obj_t *m = line(col, &inter_semibold_24, UI_CARD_MAIN_COL);   // T_MAIN (24: owner, 13 Dec, 26 read large)
    lv_obj_set_style_margin_bottom(m, UI_CARD_MAIN_GAP, 0);   // a little air before the sub line
    line(col, &inter_regular_23, UI_CARD_SUB_COL);     // T_SUB
    return c;
}

lv_obj_t *ui_card_lead(lv_obj_t *card) { return lv_obj_get_child(card, K_LEAD); }
static lv_obj_t *part(lv_obj_t *card, int k) { return lv_obj_get_child(lv_obj_get_child(card, K_COL), k); }
static void set_line(lv_obj_t *l, const char *text)
{
    lv_label_set_text(l, text ? text : "");
    if (text && *text) lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
}

// The top line's left words get what's left of the row after the right words and a 12 px gap,
// never under 40 px (then they end in dots). Plain arithmetic: test_camera_alert runs it on the host.
int ui_card_top_left_w(int row_w, int left_x, int right_w, bool has_right)
{
    int lw = row_w - left_x - right_w - (has_right ? UI_CARD_TOP_GAP : 0);
    return lw > 40 ? lw : 40;
}
void ui_card_set_top(lv_obj_t *card, const char *left, const char *right)
{
    lv_obj_t *top = part(card, T_TOP);
    lv_obj_t *l = lv_obj_get_child(top, 0), *r = lv_obj_get_child(top, 1);
    lv_label_set_text(l, left ? left : "");
    lv_label_set_text(r, right ? right : "");
    // the left words end in dots before the right ones, never under them (owner's photo, 18 Dec
    // 9:37 PM: "2. Front Yard Camera" ran into "6:03 PM" on the Cameras app's Today page)
    // laid-out pixels, not the style width (that can be LV_PCT or content); the right words in their
    // own font and spacing; the left starts after a top icon when there is one
    lv_obj_update_layout(card);
    lv_point_t rs = { 0, 0 };
    if (right && *right)
        lv_text_get_size(&rs, right, lv_obj_get_style_text_font(r, 0), lv_obj_get_style_text_letter_space(r, 0), 0,
                         LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int lw = ui_card_top_left_w(lv_obj_get_content_width(top), lv_obj_get_x(l), rs.x, right && *right);
    lv_obj_set_width(l, lw);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    if ((left && *left) || (right && *right)) lv_obj_remove_flag(top, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(top, LV_OBJ_FLAG_HIDDEN);
}
void ui_card_set_main(lv_obj_t *card, const char *text) { set_line(part(card, T_MAIN), text); }
void ui_card_set_sub(lv_obj_t *card, const char *text) { set_line(part(card, T_SUB), text); }

void ui_card_set_trail(lv_obj_t *card, int px)
{
    if (px < 0) px = 0;
    lv_obj_t *col = lv_obj_get_child(card, K_COL);
    int lead = lv_obj_get_style_width(lv_obj_get_child(card, K_LEAD), 0);
    int w = lv_obj_get_style_width(card, 0) - lead - UI_CARD_PAD - px;
    lv_obj_set_width(col, w > 0 ? w : 0);
}
void ui_card_set_lead(lv_obj_t *card, int px)
{
    lv_obj_t *lead = lv_obj_get_child(card, K_LEAD), *col = lv_obj_get_child(card, K_COL);
    int cw = lv_obj_get_style_width(card, 0);
    int trail = cw - lv_obj_get_style_width(lead, 0) - UI_CARD_PAD - lv_obj_get_style_width(col, 0);
    if (trail < 0) trail = 0;
    lv_obj_set_width(lead, px);
    lv_obj_set_x(col, px);
    int w = cw - px - UI_CARD_PAD - trail;
    lv_obj_set_width(col, w > 0 ? w : 0);
}
lv_obj_t *ui_card_main_label(lv_obj_t *card) { return part(card, T_MAIN); }
lv_obj_t *ui_card_sub_label(lv_obj_t *card) { return part(card, T_SUB); }
void ui_card_set_height(lv_obj_t *card, int h)
{
    lv_obj_set_height(card, h);
    lv_obj_set_height(lv_obj_get_child(card, K_LEAD), h);
    lv_obj_set_height(lv_obj_get_child(card, K_COL), h);
}

// An icon at the start of the top line (Alerts, 13 Dec: icon, source, age): a w px box,
// vertically centred on the line; the source words move right to clear it.
lv_obj_t *ui_card_top_icon(lv_obj_t *card, int w)
{
    lv_obj_t *top = part(card, T_TOP);
    lv_obj_t *ic = plain(top);
    lv_obj_set_size(ic, w, w);
    lv_obj_add_flag(ic, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(lv_obj_get_child(top, 0), LV_ALIGN_LEFT_MID, w + UI_CARD_ICON_GAP, 0);
    return ic;
}
