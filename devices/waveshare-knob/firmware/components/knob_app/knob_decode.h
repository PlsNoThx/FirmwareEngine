/*
 * knob_decode.h - this knob is NOT a quadrature encoder. Each click pulses one
 * line low and back: A (GPIO 8) for clockwise, B (GPIO 7) for counter-clockwise.
 * Sample both every few ms; a click counts when its line goes high again after
 * being low for at least two samples. No hardware dependencies (tested on a PC).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define KNOB_DECODE_MIN_LOW 2

typedef struct {
    uint8_t low_a, low_b;   /* samples in a row each line has been low */
} knob_decode_t;

static inline bool knob_decode_line(bool high, uint8_t *low)
{
    if (!high) {
        if (*low < 255) (*low)++;
        return false;
    }
    bool click = *low >= KNOB_DECODE_MIN_LOW;
    *low = 0;
    return click;
}

/* Raw pin levels in; +1 (clockwise), -1 or 0 out. */
static inline int knob_decode_sample(knob_decode_t *d, bool a_high, bool b_high)
{
    int step = 0;
    if (knob_decode_line(a_high, &d->low_a)) step++;
    if (knob_decode_line(b_high, &d->low_b)) step--;
    return step;
}
