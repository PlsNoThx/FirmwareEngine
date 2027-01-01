// Wired output (3.5 mm jack) through the knob's PCM5100A DAC, see dac_audio.c.
// The BTstack task pushes 16-bit stereo frames into a single-producer /
// single-consumer ring. Audio waiting in the ring (plus the DMA buffers) is the
// delay that lines the wired output up with the Bluetooth speakers.
#pragma once

#include <stdbool.h>
#include <stdint.h>

void dac_audio_init(uint32_t input_rate_hz, unsigned gain_pct);
uint32_t dac_audio_queued_frames(void);
bool dac_audio_push(int16_t left, int16_t right);
uint32_t dac_audio_dma_frames(void);
// Play slightly faster (+) or slower (-) to follow the sender's clock.
void dac_audio_set_rate_trim_ppm(int32_t ppm);
uint32_t dac_audio_underruns(void);
uint32_t dac_audio_pushed_total(void); // frames ever queued
uint32_t dac_audio_played_total(void); // frames ever played
uint32_t dac_audio_measured_rate(void); // 0 = not measured yet
unsigned dac_audio_cpu_percent(void);
void dac_audio_set_gain(unsigned gain_pct); // 0..100
unsigned dac_audio_get_gain(void);
