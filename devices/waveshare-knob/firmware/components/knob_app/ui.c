/* ui.c - the shared minimal look (knob_ui.h). */
#include "knob_ui.h"

lv_obj_t *knob_ui_dial(lv_obj_t *parent, uint32_t angle_range, uint32_t ticks, uint32_t major_every)
{
    lv_obj_t *s = lv_scale_create(parent);
    lv_obj_set_size(s, KNOB_UI_DIAL_SIZE, KNOB_UI_DIAL_SIZE);
    lv_obj_center(s);
    lv_scale_set_mode(s, LV_SCALE_MODE_ROUND_INNER);
    /* A full ring needs one extra tick that lands on the first. */
    bool full = angle_range >= 360;
    lv_scale_set_range(s, 0, full ? ticks : ticks - 1);
    lv_scale_set_total_tick_count(s, full ? ticks + 1 : ticks);
    lv_scale_set_major_tick_every(s, major_every ? major_every : ticks + 1);
    lv_scale_set_angle_range(s, angle_range);
    lv_scale_set_rotation(s, full ? 270 : 90 + (360 - angle_range) / 2);
    lv_scale_set_label_show(s, false);
    lv_obj_set_style_length(s, KNOB_UI_TICK_MINOR, LV_PART_ITEMS);
    lv_obj_set_style_length(s, KNOB_UI_TICK_MAJOR, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(s, KNOB_UI_TICK_WIDTH, LV_PART_ITEMS);
    lv_obj_set_style_line_width(s, KNOB_UI_TICK_WIDTH, LV_PART_INDICATOR);
    lv_obj_set_style_line_color(s, lv_color_hex(KNOB_UI_FAINT), LV_PART_ITEMS);
    lv_obj_set_style_line_color(s, lv_color_hex(KNOB_UI_TICK), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s, 0, LV_PART_MAIN);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
    return s;
}

void knob_ui_dial_light(lv_obj_t *dial, int32_t from, int32_t to)
{
    static lv_style_t lit, no_arc;
    static bool inited;
    if (!inited) {
        lv_style_init(&lit);
        lv_style_set_line_color(&lit, lv_color_hex(KNOB_UI_FG));
        lv_style_init(&no_arc);             /* a section otherwise draws its own arc line */
        lv_style_set_arc_width(&no_arc, 0);
        lv_style_set_arc_opa(&no_arc, LV_OPA_TRANSP);
        inited = true;
    }
    /* One section per dial, kept in user data. */
    lv_scale_section_t *sec = lv_obj_get_user_data(dial);
    if (!sec) {
        sec = lv_scale_add_section(dial);
        lv_scale_section_set_style(sec, LV_PART_ITEMS, &lit);
        lv_scale_section_set_style(sec, LV_PART_INDICATOR, &lit);
        lv_scale_section_set_style(sec, LV_PART_MAIN, &no_arc);
        lv_obj_set_user_data(dial, sec);
    }
    if (from > to) {
        from = -2;
        to = -1;
    }
    lv_scale_section_set_range(sec, from, to);
    lv_obj_invalidate(dial);
}

lv_obj_t *knob_ui_marker(lv_obj_t *parent)
{
    lv_obj_t *m = lv_obj_create(parent);
    lv_obj_remove_style_all(m);
    lv_obj_set_size(m, 6, 6);
    lv_obj_set_style_radius(m, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(m, lv_color_hex(KNOB_UI_FG), 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
    lv_obj_align(m, LV_ALIGN_TOP_MID, 0, 26);
    return m;
}

lv_obj_t *knob_ui_title(lv_obj_t *root, const char *text, uint32_t accent_rgb)
{
    (void)accent_rgb;
    lv_obj_t *l = lv_label_create(root);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, KNOB_UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(KNOB_UI_DIM), 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 40);
    return l;
}

lv_obj_t *knob_ui_text(lv_obj_t *parent, const char *text, bool big, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, big ? KNOB_UI_FONT_BIG : KNOB_UI_FONT, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(KNOB_UI_FG), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

lv_obj_t *knob_ui_hint(lv_obj_t *parent, const char *text, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_width(l, 240);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(l, KNOB_UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(KNOB_UI_DIM), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

lv_obj_t *knob_ui_dots(lv_obj_t *parent, int n, int32_t y)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, y);
    for (int i = 0; i < n; i++) {
        lv_obj_t *d = lv_obj_create(row);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 8, 8);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(d, 1, 0);
        lv_obj_set_style_border_color(d, lv_color_hex(KNOB_UI_TICK), 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(KNOB_UI_FG), 0);
    }
    return row;
}

void knob_ui_dots_set(lv_obj_t *dots, int filled)
{
    uint32_t n = lv_obj_get_child_count(dots);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_set_style_bg_opa(lv_obj_get_child(dots, i), (int)i < filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

lv_obj_t *knob_ui_menu(lv_obj_t *parent, const char *options, int visible_rows)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, options, LV_ROLLER_MODE_NORMAL);
    lv_obj_set_width(r, 290);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_text_font(r, KNOB_UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(r, lv_color_hex(KNOB_UI_FAINT), 0);
    lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(r, 22, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_PART_SELECTED);
    lv_obj_set_style_text_font(r, KNOB_UI_FONT, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, lv_color_hex(KNOB_UI_FG), LV_PART_SELECTED);
    lv_obj_set_style_anim_duration(r, 150, 0);
    lv_roller_set_visible_row_count(r, visible_rows);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);   /* taps come through input() */
    lv_obj_center(r);
    return r;
}

void knob_ui_menu_step(lv_obj_t *menu, int delta)
{
    int n = (int)lv_roller_get_option_count(menu);
    int sel = (int)lv_roller_get_selected(menu) + delta;
    if (sel < 0) sel = 0;
    if (sel >= n) sel = n - 1;
    lv_roller_set_selected(menu, sel, LV_ANIM_ON);
}

void knob_ui_placeholder(lv_obj_t *root, const void *icon, const char *name,
                         const char *message, uint32_t accent_rgb)
{
    (void)accent_rgb;
    lv_obj_t *dial = knob_ui_dial(root, 360, 40, 5);
    (void)dial;

    lv_obj_t *img = lv_image_create(root);
    lv_image_set_src(img, icon);
    lv_obj_set_style_text_font(img, KNOB_UI_FONT, 0);
    lv_obj_set_style_text_color(img, lv_color_hex(KNOB_UI_DIM), 0);
    lv_obj_align(img, LV_ALIGN_CENTER, 0, -44);

    knob_ui_text(root, name, false, -8);
    knob_ui_hint(root, message, 34);
}
