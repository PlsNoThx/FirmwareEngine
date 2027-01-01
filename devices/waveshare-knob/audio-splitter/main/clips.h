// Test sounds, made on the chip (44.1 kHz stereo). Plain C: test/test_clips.c
// runs it on a computer.
#pragma once
#include <stdint.h>

// Numbers used by the "clip <n>" command; Knob OS lists them in this order.
enum { CLIP_NONE, CLIP_SIDES, CLIP_CLICKS, CLIP_SWEEP, CLIP_TUNE, CLIP_COUNT };

uint32_t clip_length(int clip); // in frames (one sample per side)
// Renders frames from pos on. Call in order: some clips carry state, which
// pos 0 resets.
void clip_render(int clip, uint32_t pos, int16_t *lr, int frames);
