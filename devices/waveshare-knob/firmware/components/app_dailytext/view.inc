/* view.inc - what the Daily Text app draws (included by app_dailytext.c, and by
 * the PC screenshot harness). */
static void view_clear(void)
{
    lv_obj_clean(s_root);
    s_scroll = NULL;
    s_menu = NULL;
}

static void view_message(const char *main, const char *hint)
{
    view_clear();
    knob_ui_title(s_root, "DAILY TEXT", 0);
    lv_obj_t *t = knob_ui_text(s_root, main, false, -8);
    lv_obj_set_width(t, TEXT_W);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    knob_ui_hint(s_root, hint, 60);
}

static lv_obj_t *view_line(const char *text, const lv_font_t *font, uint32_t rgb, int width, int gap)
{
    lv_obj_t *l = lv_label_create(s_scroll);
    lv_obj_set_width(l, width);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, knob_ui_color(rgb), 0);
    lv_obj_set_style_margin_top(l, gap, 0);
    lv_label_set_text(l, text);
    return l;
}

#define INDENT  "      "
#define NUDGE_X 8

static void view_left(const char *text, const lv_font_t *font, uint32_t rgb, int gap)
{
    lv_obj_t *l = view_line(text, font, rgb, TEXT_W, gap);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_translate_x(l, NUDGE_X, 0);
}

/* Black fading out, so lines leave the round screen softly. */
static void view_fade(bool top)
{
    static lv_grad_dsc_t grad[2];
    lv_grad_dsc_t *g = &grad[top];
    g->dir = LV_GRAD_DIR_VER;
    g->stops_count = 2;
    for (int i = 0; i < 2; i++) {
        g->stops[i].color = lv_color_black();
        g->stops[i].opa = (i == 0) == top ? LV_OPA_COVER : LV_OPA_TRANSP;
        g->stops[i].frac = i ? 255 : 0;
    }
    lv_obj_t *f = lv_obj_create(s_root);
    lv_obj_remove_style_all(f);
    lv_obj_remove_flag(f, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(f, 360, 52);
    lv_obj_set_pos(f, 0, top ? 0 : 308);
    lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad(f, g, 0);
}

static void view_day(const dt_day_t *d, int year, int month, int day, const char *note)
{
    static const char *const MON[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    static const char *const WDAY[7] = { "Sunday", "Monday", "Tuesday", "Wednesday",
                                         "Thursday", "Friday", "Saturday" };
    view_clear();

    struct tm tm = { .tm_year = year - 1900, .tm_mon = month - 1, .tm_mday = day, .tm_hour = 12 };
    mktime(&tm);
    char date[32];
    snprintf(date, sizeof date, "%s, %s %d", WDAY[tm.tm_wday], MON[month - 1], day);

    /* One column that the knob scrolls; padded so the first and last lines
     * can sit where the round screen is wide. */
    s_scroll = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_scroll);
    lv_obj_set_size(s_scroll, 360, 360);
    lv_obj_remove_flag(s_scroll, LV_OBJ_FLAG_CLICKABLE);   /* fingers swipe days, the knob scrolls */
    lv_obj_set_scrollbar_mode(s_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(s_scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_scroll, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_scroll, 52, 0);
    lv_obj_set_style_pad_bottom(s_scroll, 140, 0);

    view_line(date, KNOB_UI_FONT_SMALL, KNOB_UI_DIM, 200, 0);
    if (note[0]) view_line(note, KNOB_UI_FONT_SMALL, KNOB_UI_DIM, 240, 4);
    view_line(d->quote, KNOB_UI_FONT, KNOB_UI_FG, TEXT_W, 18);
    view_line(d->ref, KNOB_UI_FONT_SMALL, KNOB_UI_DIM, TEXT_W, 12);
    /* The comment reads as a left-aligned block, each paragraph indented. */
    static char body[DT_BODY_MAX + 128];
    size_t n = 0;
    bool start = true;
    for (const char *p = d->body; *p && n + 8 < sizeof body; p++) {
        if (start && *p != '\n') {
            memcpy(body + n, INDENT, sizeof INDENT - 1);
            n += sizeof INDENT - 1;
        }
        start = *p == '\n';
        body[n++] = *p;
    }
    body[n] = 0;
    view_left(body, &knob_font_16, 0xC8C8C8, 26);
    if (d->cite[0]) view_left(d->cite, &knob_font_16, 0xC8C8C8, 10);
    if (d->source[0]) view_left(d->source, KNOB_UI_FONT_SMALL, KNOB_UI_DIM, 10);
    view_fade(true);
    view_fade(false);
}

static void view_zones(const char *options, int selected)
{
    view_clear();
    knob_ui_title(s_root, "TIME ZONE", 0);
    s_menu = knob_ui_menu(s_root, options, 5);
    lv_roller_set_selected(s_menu, selected, LV_ANIM_OFF);
    knob_ui_hint(s_root, "tap to save", 138);
}
