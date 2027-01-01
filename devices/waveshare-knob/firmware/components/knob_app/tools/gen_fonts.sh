#!/bin/sh
# Regenerates fonts/knob_latin_*.c: the letters and punctuation that LVGL's
# built-in Montserrat leaves out. Montserrat-Medium.ttf is in LVGL under
# scripts/built_in_font/ (SIL Open Font License).
#   sh tools/gen_fonts.sh path/to/Montserrat-Medium.ttf
# Keep the ranges in step with ancs_plain_text() and the audio chip's set_name().
set -e
ttf=$(realpath "$1")
cd "$(dirname "$0")/../fonts"
for size in 14 16 20 28 40; do
    npx --yes lv_font_conv@1.5.3 --bpp 4 --size $size --no-compress --lv-include lvgl.h \
        --font "$ttf" -r 0xA0-0xAC,0xAE-0x17F,0x218-0x21B,0x1E9E,0x2013-0x2014,0x2018-0x201E,0x2022,0x2026,0x2032-0x2033,0x20AC,0x2122 \
        --format lvgl -o knob_latin_$size.c
done
