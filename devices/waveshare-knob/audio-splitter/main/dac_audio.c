// Wired output on the knob: the PCM5100A DAC over I2S, feeding the 3.5 mm jack.
// Replaces the upstream file, which used the ESP32's built-in DACs.
//
// Pins (Waveshare schematic): BCK 25, DIN 26, WS 27, XSMT (unmute) 32. The DAC
// sits behind a switch that the ESP32-S3 controls: its GPIO0 must be low for
// this chip to be heard (Knob OS does that).
#include "dac_audio.h"

#include <stdio.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PIN_BCK GPIO_NUM_25
#define PIN_DOUT GPIO_NUM_26
#define PIN_WS GPIO_NUM_27
#define PIN_XSMT GPIO_NUM_32

// ~464 ms at 44.1 kHz: room for the wired delay (max 400 ms) plus a margin.
#define RING_FRAMES_WANTED 20480u
#define HEAP_RESERVE_BYTES 56000u // left for BTstack: ~10 KB per phone/speaker link + margin
#define CHUNK 240u                // frames per DMA buffer (~5.4 ms)
#define DMA_DESC 6u

static uint32_t *ring; // (uint16 right << 16) | uint16 left
static uint32_t ring_frames;
static volatile uint32_t ring_head; // written by the BTstack task
static volatile uint32_t ring_tail; // written by the output task
static uint32_t write_pos, read_pos;

static i2s_chan_handle_t tx;
static int16_t out_buf[CHUNK * 2];
static uint32_t input_rate;
static volatile int32_t rate_trim_q16; // speed trim, parts per 65536
static uint32_t phase_q16;
static int32_t prev_l, prev_r, cur_l, cur_r;
static volatile unsigned gain_percent = 90;
static volatile uint32_t underruns, measured_rate;
static volatile unsigned cpu_pct;
static bool started; // don't count underruns before the first frame arrives

uint32_t dac_audio_queued_frames(void) { return ring_head - ring_tail; }

bool dac_audio_push(int16_t left, int16_t right) {
    uint32_t head = ring_head;
    if (!ring || head - ring_tail >= ring_frames) return false;
    ring[write_pos] = ((uint32_t)(uint16_t)right << 16) | (uint16_t)left;
    if (++write_pos == ring_frames) write_pos = 0;
    ring_head = head + 1;
    return true;
}

// Linear-interpolation resampler: consumes 1 +/- trim input frames per output frame.
static void fill(void) {
    uint32_t step = (uint32_t)(65536 + rate_trim_q16);
    int32_t gain = (int32_t)gain_percent;
    uint32_t tail = ring_tail;
    const uint32_t head = ring_head;
    for (uint32_t i = 0; i < CHUNK; i++) {
        phase_q16 += step;
        while (phase_q16 >= 65536) {
            phase_q16 -= 65536;
            prev_l = cur_l;
            prev_r = cur_r;
            if (head != tail) {
                uint32_t f = ring[read_pos];
                if (++read_pos == ring_frames) read_pos = 0;
                cur_l = (int16_t)(f & 0xffff);
                cur_r = (int16_t)(f >> 16);
                tail++;
                started = true;
            } else {
                cur_l = cur_r = 0;
                if (started) underruns++;
            }
        }
        int32_t frac = (int32_t)(phase_q16 >> 1); // 15 bits
        int32_t l = prev_l + (((cur_l - prev_l) * frac) >> 15);
        int32_t r = prev_r + (((cur_r - prev_r) * frac) >> 15);
        out_buf[2 * i] = (int16_t)(l * gain / 100);
        out_buf[2 * i + 1] = (int16_t)(r * gain / 100);
    }
    ring_tail = tail;
}

static void out_task(void *arg) {
    (void)arg;
    uint64_t t_start = esp_timer_get_time(), busy = 0, frames = 0;
    for (;;) {
        uint64_t t0 = esp_timer_get_time();
        fill();
        busy += esp_timer_get_time() - t0;
        size_t written;
        // Blocks until a DMA buffer is free: this paces the task.
        i2s_channel_write(tx, out_buf, sizeof out_buf, &written, portMAX_DELAY);
        frames += CHUNK;
        uint64_t dt = esp_timer_get_time() - t_start;
        if (dt >= 5000000) {
            measured_rate = (uint32_t)(frames * 1000000ull / dt);
            cpu_pct = (unsigned)(busy * 100 / dt);
            t_start += dt;
            busy = frames = 0;
        }
    }
}

void dac_audio_init(uint32_t input_rate_hz, unsigned gain_pct) {
    input_rate = input_rate_hz;
    dac_audio_set_gain(gain_pct);

    // Stay muted until the clocks are running.
    gpio_config_t io = {.pin_bit_mask = 1ull << PIN_XSMT, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&io);
    gpio_set_level(PIN_XSMT, 0);

    // Size the ring from what's left, so BTstack keeps enough heap for its links.
    size_t total = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    size_t reserve = HEAP_RESERVE_BYTES + DMA_DESC * sizeof out_buf;
    size_t budget = total > reserve ? total - reserve : 0;
    if (budget > largest) budget = largest;
    ring_frames = (uint32_t)(budget / sizeof(uint32_t));
    if (ring_frames > RING_FRAMES_WANTED) ring_frames = RING_FRAMES_WANTED;
    ring_frames &= ~1023u;
    if (ring_frames >= 4096)
        ring = heap_caps_malloc(ring_frames * sizeof(uint32_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!ring) { printf("DAC: no memory for the audio ring\n"); return; }

    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.dma_desc_num = DMA_DESC;
    chan.dma_frame_num = CHUNK;
    chan.auto_clear = true;
    ESP_ERROR_CHECK(i2s_new_channel(&chan, &tx, NULL));
    i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(input_rate_hz),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = PIN_BCK, .ws = PIN_WS,
                     .dout = PIN_DOUT, .din = I2S_GPIO_UNUSED},
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx, &cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(tx));
    gpio_set_level(PIN_XSMT, 1);
    printf("DAC: PCM5100A at %lu Hz, ring %lu frames\n", (unsigned long)input_rate_hz,
           (unsigned long)ring_frames);
    // Core 1 is ours: BTstack and the Bluetooth controller run on core 0.
    xTaskCreatePinnedToCore(out_task, "dac", 4096, NULL, configMAX_PRIORITIES - 3, NULL, 1);
}

// Audio held in the DMA buffers after it leaves the ring.
uint32_t dac_audio_dma_frames(void) { return DMA_DESC * CHUNK + CHUNK / 2; }

void dac_audio_set_rate_trim_ppm(int32_t ppm) {
    rate_trim_q16 = (int32_t)(((int64_t)ppm * 65536) / 1000000);
}

uint32_t dac_audio_underruns(void) { return underruns; }
uint32_t dac_audio_pushed_total(void) { return ring_head; }
uint32_t dac_audio_played_total(void) { return ring_tail; }
uint32_t dac_audio_measured_rate(void) { return measured_rate; }
unsigned dac_audio_cpu_percent(void) { return cpu_pct; }
void dac_audio_set_gain(unsigned pct) { gain_percent = pct > 100 ? 100 : pct; }
unsigned dac_audio_get_gain(void) { return gain_percent; }
