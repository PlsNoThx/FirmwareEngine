#include "knob_fonts.h"

LV_FONT_DECLARE(knob_latin_14)
LV_FONT_DECLARE(knob_latin_16)
LV_FONT_DECLARE(knob_latin_20)
LV_FONT_DECLARE(knob_latin_28)
LV_FONT_DECLARE(knob_latin_40)

lv_font_t knob_font_14, knob_font_16, knob_font_20, knob_font_28, knob_font_40;

/* A copy of the built-in font (same metrics, so layouts don't move) that looks
 * in the extra letters when it has no glyph of its own. */
#define KNOB_FONT(n) do { knob_font_##n = lv_font_montserrat_##n; knob_font_##n.fallback = &knob_latin_##n; } while (0)

void knob_fonts_init(void)
{
    KNOB_FONT(14);
    KNOB_FONT(16);
    KNOB_FONT(20);
    KNOB_FONT(28);
    KNOB_FONT(40);
}
