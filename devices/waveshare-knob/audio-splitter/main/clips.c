#include "clips.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#include "voice.h"

#define RATE 44100
#define SEC(s) ((uint32_t)((s) * RATE))

// Phase is a full circle in 32 bits, so pos * step wraps without error.
static uint32_t step_for(float hz) { return (uint32_t)(hz * (4294967296.0f / RATE)); }

static float wave(uint32_t phase) { // sine
    static float table[257];
    if (table[64] == 0) for (int i = 0; i <= 256; i++) table[i] = sinf((float)i * (6.2831853f / 256));
    uint32_t i = phase >> 24;
    return table[i] + (table[i + 1] - table[i]) * (float)(phase & 0xffffff) * (1.0f / 16777216);
}

// 1 at the start of a note, 0 at its end, with a 5 ms attack so it doesn't click.
static float envelope(uint32_t t, uint32_t len) {
    if (t >= len) return 0;
    float left = 1 - (float)t / (float)len;
    float attack = t < SEC(0.005) ? (float)t / SEC(0.005) : 1;
    return left * left * attack;
}

// --- "Left", "Right", "Both speakers", each from where it says, twice -----------
static float ulaw(uint8_t u) {
    u = (uint8_t)~u;
    int v = (((u & 15) << 3) + 132) << ((u >> 4) & 7);
    return (float)(u & 0x80 ? 132 - v : v - 132) * (1.0f / 32768);
}

static float word(const uint8_t *w, uint32_t len, uint32_t t) { // 11025 Hz -> 44.1 kHz
    uint32_t i = t / 4;
    if (i + 1 >= len) return 0;
    float a = ulaw(w[i]), b = ulaw(w[i + 1]);
    return a + (b - a) * (float)(t % 4) * 0.25f;
}

#define SIDES_ROUND SEC(4.2)
static void sides(uint32_t pos, float *l, float *r) {
    uint32_t t = pos % SIDES_ROUND;
    *l = *r = 0;
    if (t < SEC(1.2)) *l = word(voice_left, sizeof voice_left, t);
    else if (t < SEC(2.4)) *r = word(voice_right, sizeof voice_right, t - SEC(1.2));
    else *l = *r = word(voice_both, sizeof voice_both, t - SEC(2.4));
    *l *= 0.7f;
    *r *= 0.7f;
}

// --- two clicks a second: one click if the speakers are in step, two if not -----
static void clicks(uint32_t pos, float *l, float *r) {
    uint32_t beat = pos / SEC(0.5), t = pos % SEC(0.5);
    float hz = beat % 4 ? 1500 : 2200;
    float e = t < SEC(0.025) ? 1 - (float)t / SEC(0.025) : 0;
    *l = *r = 0.6f * e * e * wave(t * step_for(hz));
}

// --- 40 Hz to 16 kHz, same time for each octave --------------------------------
#define SWEEP_LEN SEC(12)
static void sweep(uint32_t pos, float *l, float *r) {
    static uint32_t phase, step;
    if (pos % 64 == 0) step = step_for(40 * powf(400, (float)pos / SWEEP_LEN));
    if (pos == 0) phase = 0;
    phase += step;
    float fade = 1;
    if (pos < SEC(0.1)) fade = (float)pos / SEC(0.1);
    if (pos > SWEEP_LEN - SEC(0.1)) fade = (float)(SWEEP_LEN - pos) / SEC(0.1);
    *l = *r = 0.25f * fade * wave(phase);
}

// --- a short tune: bass in the middle, melody wandering from side to side ------
#define EIGHTH SEC(0.25)
#define TUNE_STEPS 48
static float note_hz(int midi) { return 440 * powf(2, (float)(midi - 69) / 12); }

static void tune(uint32_t pos, float *l, float *r) {
    static const uint8_t chord[6][4] = {{60, 64, 67, 71}, {57, 60, 64, 67}, {53, 57, 60, 64},
                                        {55, 59, 62, 65}, {57, 60, 64, 72}, {60, 64, 67, 72}};
    static const uint8_t order[8] = {0, 1, 2, 3, 2, 1, 2, 3};
    static int cached = -1;
    static uint32_t step[3], bass; // this note and the two still ringing
    int n = (int)(pos / EIGHTH);
    if (n != cached) {
        cached = n;
        for (int k = 0; k < 3; k++) {
            int m = n - k;
            step[k] = m < 0 || m >= TUNE_STEPS ? 0 : step_for(note_hz(chord[m / 8][order[m % 8]] + 12));
        }
        bass = n >= TUNE_STEPS ? 0 : step_for(note_hz(chord[n / 8][0] - 24));
    }
    uint32_t t = pos % EIGHTH;
    *l = *r = 0;
    for (int k = 0; k < 3; k++) {
        uint32_t age = t + (uint32_t)k * EIGHTH, ph = age * step[k];
        float v = envelope(age, 3 * EIGHTH) * (wave(ph) + 0.3f * wave(2 * ph) + 0.1f * wave(3 * ph));
        float pan = 0.5f + 0.4f * wave((uint32_t)(n - k) * (1u << 28)); // once around in 16 notes
        *l += 0.28f * v * (1 - pan);
        *r += 0.28f * v * pan;
    }
    uint32_t bt = pos % (4 * EIGHTH);
    float b = 0.22f * envelope(bt, 4 * EIGHTH) * (wave(bt * bass) + 0.4f * wave(2 * bt * bass));
    *l += b;
    *r += b;
}

uint32_t clip_length(int clip) {
    switch (clip) {
    case CLIP_SIDES: return 2 * SIDES_ROUND;
    case CLIP_CLICKS: return SEC(10);
    case CLIP_SWEEP: return SWEEP_LEN;
    case CLIP_TUNE: return (TUNE_STEPS + 2) * EIGHTH;
    default: return 0;
    }
}

void clip_render(int clip, uint32_t pos, int16_t *lr, int frames) {
    static void (*const make[CLIP_COUNT])(uint32_t, float *, float *) = {NULL, sides, clicks, sweep, tune};
    uint32_t len = clip_length(clip);
    for (int i = 0; i < frames; i++, pos++) {
        float l = 0, r = 0;
        if (pos < len) make[clip](pos, &l, &r);
        lr[2 * i] = (int16_t)(l * 32767);
        lr[2 * i + 1] = (int16_t)(r * 32767);
    }
}
