/*
 * knob_fonts.h - LVGL's Montserrat plus the accented letters and punctuation it
 * lacks (ñ, é, ü, ß, ’ …). Use these, not lv_font_montserrat_*, for any text.
 */
#pragma once
#include "lvgl.h"

extern lv_font_t knob_font_14, knob_font_16, knob_font_20, knob_font_28, knob_font_40;

/* Call once after lv_init() and before any label is drawn. */
void knob_fonts_init(void);
