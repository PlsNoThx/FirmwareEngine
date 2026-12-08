/* knob_ui.h - small helpers so apps look alike on the round screen. */
#pragma once
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* RGB accent as an lv_color_t */
static inline lv_color_t knob_ui_color(uint32_t rgb) { return lv_color_hex(rgb); }

/* A title near the top edge of the circle. Returns the label. */
lv_obj_t *knob_ui_title(lv_obj_t *root, const char *text, uint32_t accent_rgb);

/* A centred "not built yet" placeholder: big icon, name, one line of text. */
void knob_ui_placeholder(lv_obj_t *root, const void *icon, const char *name,
                         const char *message, uint32_t accent_rgb);

#ifdef __cplusplus
}
#endif
