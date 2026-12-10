/*
 * knob_ui.h - the Knob OS look, shared by every app that doesn't bring its own
 * theme. Minimal: black ground, thin ticks round the edge, white for what
 * matters, grey for everything else, words only when needed, no accent colours.
 */
#pragma once
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- tokens ---- */
#define KNOB_UI_BG          0x000000   /* ground */
#define KNOB_UI_FG          0xFFFFFF   /* the one thing that matters on screen */
#define KNOB_UI_DIM         0x8A8A8A   /* secondary text, hints */
#define KNOB_UI_FAINT       0x4A4A4A   /* unlit ticks, unselected things */
#define KNOB_UI_TICK        0x9A9A9A   /* major ticks, outlines */

#define KNOB_UI_FONT_BIG    (&lv_font_montserrat_40)   /* one big readout per screen at most */
#define KNOB_UI_FONT        (&lv_font_montserrat_20)   /* main text */
#define KNOB_UI_FONT_SMALL  (&lv_font_montserrat_14)   /* hints, titles, status */

#define KNOB_UI_DIAL_SIZE   350        /* tick ring diameter */
#define KNOB_UI_TICK_MINOR  6          /* px long */
#define KNOB_UI_TICK_MAJOR  14
#define KNOB_UI_TICK_WIDTH  2

/* RGB as an lv_color_t */
static inline lv_color_t knob_ui_color(uint32_t rgb) { return lv_color_hex(rgb); }

/* ---- building blocks ---- */

/* Tick dial round the edge (lv_scale, ROUND_INNER).
 * angle_range: 360 for a full ring, e.g. 270 for a gauge open at the bottom.
 * ticks: number of tick marks; a major (longer) tick every major_every.
 * With 360 the first tick is at the top; otherwise the gap is centred at the bottom. */
lv_obj_t *knob_ui_dial(lv_obj_t *parent, uint32_t angle_range, uint32_t ticks, uint32_t major_every);

/* Light ticks from..to (in the dial's range, 0..ticks-1) in white; the rest stay faint.
 * from > to clears. */
void knob_ui_dial_light(lv_obj_t *dial, int32_t from, int32_t to);

/* Small white dot at the top edge, the dial's marker. */
lv_obj_t *knob_ui_marker(lv_obj_t *parent);

/* A small grey title near the top edge. accent_rgb is ignored (kept for older callers). */
lv_obj_t *knob_ui_title(lv_obj_t *root, const char *text, uint32_t accent_rgb);

/* A white label in the main font; big = KNOB_UI_FONT_BIG. Centred, offset by y. */
lv_obj_t *knob_ui_text(lv_obj_t *parent, const char *text, bool big, int32_t y);

/* A grey hint line in the small font. Centred, offset by y. */
lv_obj_t *knob_ui_hint(lv_obj_t *parent, const char *text, int32_t y);

/* Row of n small rings (progress, pages); knob_ui_dots_set fills the first `filled`. */
lv_obj_t *knob_ui_dots(lv_obj_t *parent, int n, int32_t y);
void knob_ui_dots_set(lv_obj_t *dots, int filled);

/* Vertical menu for the knob: the selected line is white and larger, the
 * neighbours grey. options are '\n' separated (as lv_roller). Turn with
 * knob_ui_menu_step(); read with lv_roller_get_selected(). */
lv_obj_t *knob_ui_menu(lv_obj_t *parent, const char *options, int visible_rows);
void knob_ui_menu_step(lv_obj_t *menu, int delta);

/* A centred "not built yet" placeholder: icon, name, one line of text. */
void knob_ui_placeholder(lv_obj_t *root, const void *icon, const char *name,
                         const char *message, uint32_t accent_rgb);

#ifdef __cplusplus
}
#endif
