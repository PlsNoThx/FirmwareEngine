/*
 * board.c - Waveshare ESP32-S3-Knob-Touch-LCD-1.8 hardware: display, touch,
 * encoder, backlight, haptics, battery. Pins come from Waveshare's demo code.
 */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/pulse_cnt.h"
#include "driver/spi_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_st77916.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "nvs.h"

#include "knob_app.h"
#include "knob_internal.h"
#include "lcd_init_cmds.h"

static const char *TAG = "knob_board";

/* ---- pins ---- */
#define LCD_HOST        SPI2_HOST
#define PIN_LCD_CS      14
#define PIN_LCD_PCLK    13
#define PIN_LCD_D0      15
#define PIN_LCD_D1      16
#define PIN_LCD_D2      17
#define PIN_LCD_D3      18
#define PIN_LCD_RST     21
#define PIN_LCD_BL      47
#define PIN_I2C_SDA     11
#define PIN_I2C_SCL     12
#define TOUCH_ADDR      0x15
#define DRV2605_ADDR    0x5A
#define PIN_ENC_A       8
#define PIN_ENC_B       7
#define LCD_RES         360
#define LVGL_BUF_LINES  40

static i2c_master_bus_handle_t s_i2c;
static i2c_master_dev_handle_t s_touch;
static i2c_master_dev_handle_t s_haptic;
static pcnt_unit_handle_t s_pcnt;
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_adc_cali;
static uint8_t s_brightness = 80;
static bool s_backlight_dimmed;

/* ------------------------------------------------------------------ */
/* I2C                                                                 */
/* ------------------------------------------------------------------ */
static void i2c_init(void)
{
    i2c_master_bus_config_t bus = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = PIN_I2C_SCL,
        .sda_io_num = PIN_I2C_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus, &s_i2c));
    i2c_device_config_t dev = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .scl_speed_hz = 300000,
    };
    dev.device_address = TOUCH_ADDR;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(s_i2c, &dev, &s_touch));
    dev.device_address = DRV2605_ADDR;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(s_i2c, &dev, &s_haptic));
    /* The touch chip naps between touches and NACKs; that is normal, not an error. */
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
}

static esp_err_t reg_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(dev, buf, 2, 50);
}

static esp_err_t reg_read(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *out, size_t len)
{
    return i2c_master_transmit_receive(dev, &reg, 1, out, len, 50);
}

/* ------------------------------------------------------------------ */
/* Backlight                                                            */
/* ------------------------------------------------------------------ */
static void backlight_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = LEDC_TIMER_3,
        .freq_hz = 50 * 1000,
        .clk_cfg = LEDC_USE_RC_FAST_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&t));
    ledc_channel_config_t c = {
        .gpio_num = PIN_LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_1,
        .timer_sel = LEDC_TIMER_3,
        .duty = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&c));

    nvs_handle_t h;
    if (nvs_open("knob", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "bright", &s_brightness);
        nvs_close(h);
    }
    if (s_brightness < 5) s_brightness = 5;
}

void knob_board_backlight_raw(uint8_t percent)
{
    if (percent > 100) percent = 100;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, (uint32_t)percent * 255 / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}

void knob_board_backlight_dim(bool dim, uint8_t dim_percent)
{
    s_backlight_dimmed = dim;
    knob_board_backlight_raw(dim ? dim_percent : s_brightness);
}

void knob_display_set_brightness(uint8_t percent)
{
    if (percent < 5) percent = 5;
    if (percent > 100) percent = 100;
    s_brightness = percent;
    if (!s_backlight_dimmed) knob_board_backlight_raw(percent);
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "bright", percent);
        nvs_commit(h);
        nvs_close(h);
    }
}

uint8_t knob_display_get_brightness(void) { return s_brightness; }

/* ------------------------------------------------------------------ */
/* Display (ST77916 over QSPI) + LVGL                                   */
/* ------------------------------------------------------------------ */
/* The panel wants areas that start on even and end on odd coordinates. */
static void rounder_cb(lv_event_t *e)
{
    lv_area_t *a = lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

static lv_display_t *display_init(void)
{
    const spi_bus_config_t bus = ST77916_PANEL_BUS_QSPI_CONFIG(
        PIN_LCD_PCLK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3,
        LCD_RES * LVGL_BUF_LINES * sizeof(uint16_t));
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io = NULL;
    const esp_lcd_panel_io_spi_config_t io_cfg = ST77916_PANEL_IO_QSPI_CONFIG(PIN_LCD_CS, NULL, NULL);
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io));

    st77916_vendor_config_t vendor = {
        .init_cmds = knob_lcd_init_cmds,
        .init_cmds_size = sizeof(knob_lcd_init_cmds) / sizeof(knob_lcd_init_cmds[0]),
        .flags = {.use_qspi_interface = 1},
    };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor,
    };
    esp_lcd_panel_handle_t panel = NULL;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st77916(io, &panel_cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    esp_lcd_panel_disp_on_off(panel, true);

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_stack = 8192;      /* apps build their UI on this stack */
    port_cfg.task_affinity = 1;      /* keep Wi-Fi/BT on core 0 */
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = LCD_RES * LVGL_BUF_LINES,
        .double_buffer = true,
        .hres = LCD_RES,
        .vres = LCD_RES,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = true,
            .swap_bytes = true,
        },
    };
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    lv_display_add_event_cb(disp, rounder_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    return disp;
}

/* ------------------------------------------------------------------ */
/* Touch (CST816) -> LVGL pointer + knob gestures                       */
/* ------------------------------------------------------------------ */
#define LONG_PRESS_MS   700
#define TAP_SLOP_PX     18
#define SWIPE_MIN_PX    60
#define SWIPE_MAX_MS    700

static struct {
    bool down;
    bool long_fired;
    bool dragging;
    int16_t x0, y0, x, y;
    int64_t t0_ms;
} s_tp;

static bool touch_read_raw(int16_t *x, int16_t *y)
{
    uint8_t d[7] = {0};
    if (reg_read(s_touch, 0x00, d, sizeof d) != ESP_OK) return false;
    if (d[2] == 0) return false;
    int16_t tx = ((d[3] & 0x0F) << 8) | d[4];
    int16_t ty = ((d[5] & 0x0F) << 8) | d[6];
    if (tx >= LCD_RES) tx = LCD_RES - 1;
    if (ty >= LCD_RES) ty = LCD_RES - 1;
    *x = tx;
    *y = ty;
    return true;
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    int16_t x, y;
    int64_t now = esp_timer_get_time() / 1000;
    if (touch_read_raw(&x, &y)) {
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
        if (!s_tp.down) {
            s_tp.down = true;
            s_tp.long_fired = false;
            s_tp.dragging = false;
            s_tp.x0 = x;
            s_tp.y0 = y;
            s_tp.t0_ms = now;
        }
        int mdx = x - s_tp.x, mdy = y - s_tp.y;   /* since last read */
        s_tp.x = x;
        s_tp.y = y;
        int dx = x - s_tp.x0, dy = y - s_tp.y0;
        if (!s_tp.long_fired && knob_launcher_wants_drag()) {
            if (!s_tp.dragging && dx * dx + dy * dy > TAP_SLOP_PX * TAP_SLOP_PX) {
                s_tp.dragging = true;
                knob_input_t in = {.kind = KNOB_IN_DRAG, .phase = KNOB_DRAG_START,
                                   .x = x, .y = y, .dx = dx, .dy = dy};
                knob_input_push(&in);
            } else if (s_tp.dragging && (mdx || mdy)) {
                knob_input_t in = {.kind = KNOB_IN_DRAG, .phase = KNOB_DRAG_MOVE,
                                   .x = x, .y = y, .dx = mdx, .dy = mdy};
                knob_input_push(&in);
            }
        }
        if (!s_tp.long_fired && !s_tp.dragging && now - s_tp.t0_ms >= LONG_PRESS_MS &&
            dx * dx + dy * dy <= TAP_SLOP_PX * TAP_SLOP_PX) {
            s_tp.long_fired = true;
            knob_input_t in = {.kind = KNOB_IN_LONG_PRESS, .x = s_tp.x0, .y = s_tp.y0};
            knob_input_push(&in);
        }
        return;
    }

    data->point.x = s_tp.x;
    data->point.y = s_tp.y;
    data->state = LV_INDEV_STATE_RELEASED;
    if (!s_tp.down) return;
    s_tp.down = false;
    if (s_tp.dragging) {
        s_tp.dragging = false;
        knob_input_t in = {.kind = KNOB_IN_DRAG, .phase = KNOB_DRAG_END, .x = s_tp.x, .y = s_tp.y};
        knob_input_push(&in);
        return;
    }
    if (s_tp.long_fired) return;

    int dx = s_tp.x - s_tp.x0, dy = s_tp.y - s_tp.y0;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    knob_input_t in = {.x = s_tp.x0, .y = s_tp.y0};
    if (adx * adx + ady * ady <= TAP_SLOP_PX * TAP_SLOP_PX) {
        in.kind = KNOB_IN_TAP;
    } else if ((adx >= SWIPE_MIN_PX || ady >= SWIPE_MIN_PX) && now - s_tp.t0_ms <= SWIPE_MAX_MS) {
        if (adx > ady) in.kind = dx > 0 ? KNOB_IN_SWIPE_RIGHT : KNOB_IN_SWIPE_LEFT;
        else           in.kind = dy > 0 ? KNOB_IN_SWIPE_DOWN : KNOB_IN_SWIPE_UP;
    } else {
        return;   /* a drag; LVGL handled it as a scroll */
    }
    knob_input_push(&in);
}

static void touch_init(lv_display_t *disp)
{
    gpio_config_t rst = {.pin_bit_mask = 1ULL << 10, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&rst);
    gpio_set_level(10, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(10, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
    reg_write(s_touch, 0x00, 0x00);   /* normal mode, as Waveshare's demo does */

    lvgl_port_lock(0);
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(indev, disp);
    lv_indev_set_read_cb(indev, touch_read_cb);
    lvgl_port_unlock();
}

/* ------------------------------------------------------------------ */
/* Encoder (quadrature via PCNT)                                        */
/* ------------------------------------------------------------------ */
#define PCNT_LIMIT 1000
static int s_enc_consumed;

static void encoder_init(void)
{
    pcnt_unit_config_t ucfg = {
        .high_limit = PCNT_LIMIT,
        .low_limit = -PCNT_LIMIT,
        .flags.accum_count = 1,
    };
    ESP_ERROR_CHECK(pcnt_new_unit(&ucfg, &s_pcnt));
    pcnt_glitch_filter_config_t f = {.max_glitch_ns = 1000};
    ESP_ERROR_CHECK(pcnt_unit_set_glitch_filter(s_pcnt, &f));

    pcnt_channel_handle_t ca, cb;
    pcnt_chan_config_t a = {.edge_gpio_num = PIN_ENC_A, .level_gpio_num = PIN_ENC_B};
    pcnt_chan_config_t b = {.edge_gpio_num = PIN_ENC_B, .level_gpio_num = PIN_ENC_A};
    ESP_ERROR_CHECK(pcnt_new_channel(s_pcnt, &a, &ca));
    ESP_ERROR_CHECK(pcnt_new_channel(s_pcnt, &b, &cb));
    pcnt_channel_set_edge_action(ca, PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE);
    pcnt_channel_set_level_action(ca, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    pcnt_channel_set_edge_action(cb, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE);
    pcnt_channel_set_level_action(cb, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    gpio_pullup_en(PIN_ENC_A);
    gpio_pullup_en(PIN_ENC_B);

    /* accum_count needs watch points at the limits to carry overflows */
    pcnt_unit_add_watch_point(s_pcnt, PCNT_LIMIT);
    pcnt_unit_add_watch_point(s_pcnt, -PCNT_LIMIT);
    ESP_ERROR_CHECK(pcnt_unit_enable(s_pcnt));
    ESP_ERROR_CHECK(pcnt_unit_clear_count(s_pcnt));
    ESP_ERROR_CHECK(pcnt_unit_start(s_pcnt));
}

int knob_board_encoder_take_detents(void)
{
    int count = 0;
    if (pcnt_unit_get_count(s_pcnt, &count) != ESP_OK) return 0;
    const int per = CONFIG_KNOB_ENCODER_COUNTS_PER_DETENT;
    int pending = count - s_enc_consumed;
    int detents = pending / per;     /* truncates toward zero: partial turns wait */
    s_enc_consumed += detents * per;
#if CONFIG_KNOB_ENCODER_REVERSE
    detents = -detents;
#endif
    return detents;
}

/* ------------------------------------------------------------------ */
/* Haptics (DRV2605, ERM, internal trigger)                             */
/* ------------------------------------------------------------------ */
static bool s_haptic_ok;

static void haptic_init(void)
{
    uint8_t status = 0;
    if (reg_read(s_haptic, 0x00, &status, 1) != ESP_OK) {
        ESP_LOGW(TAG, "DRV2605 not found; haptics off");
        return;
    }
    reg_write(s_haptic, 0x01, 0x00);   /* MODE: out of standby, internal trigger */
    reg_write(s_haptic, 0x02, 0x00);   /* no real-time playback */
    reg_write(s_haptic, 0x03, 5);      /* effect library 5, as Waveshare's demo */
    uint8_t fb = 0;
    reg_read(s_haptic, 0x1A, &fb, 1);
    reg_write(s_haptic, 0x1A, fb & 0x7F);          /* ERM */
    uint8_t c3 = 0;
    reg_read(s_haptic, 0x1D, &c3, 1);
    reg_write(s_haptic, 0x1D, c3 | 0x20);          /* ERM open loop */
    s_haptic_ok = true;
}

void knob_haptic_effect(uint8_t effect)
{
    if (!s_haptic_ok || !knob_haptics_enabled()) return;
    reg_write(s_haptic, 0x04, effect);  /* waveform slot 0 */
    reg_write(s_haptic, 0x05, 0);       /* end of sequence */
    reg_write(s_haptic, 0x0C, 1);       /* GO */
}

void knob_haptic_click(void) { knob_haptic_effect(CONFIG_KNOB_HAPTIC_CLICK_EFFECT); }
void knob_haptic_buzz(void)  { knob_haptic_effect(47); }   /* "buzz 1, 100%" */

/* ------------------------------------------------------------------ */
/* Battery (GPIO1 = ADC1 ch0, x2 divider)                               */
/* ------------------------------------------------------------------ */
static void battery_init(void)
{
    adc_oneshot_unit_init_cfg_t u = {.unit_id = ADC_UNIT_1};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&u, &s_adc));
    adc_oneshot_chan_cfg_t c = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, ADC_CHANNEL_0, &c));
    adc_cali_curve_fitting_config_t cc = {
        .unit_id = ADC_UNIT_1, .chan = ADC_CHANNEL_0,
        .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12,
    };
    if (adc_cali_create_scheme_curve_fitting(&cc, &s_adc_cali) != ESP_OK) s_adc_cali = NULL;
}

float knob_battery_volts(void)
{
    int sum_mv = 0, n = 0;
    for (int i = 0; i < 8; i++) {
        int raw, mv;
        if (adc_oneshot_read(s_adc, ADC_CHANNEL_0, &raw) != ESP_OK) continue;
        if (s_adc_cali && adc_cali_raw_to_voltage(s_adc_cali, raw, &mv) == ESP_OK) sum_mv += mv;
        else sum_mv += raw * 3300 / 4095;
        n++;
    }
    if (!n) return 0;
    return 2.0f * sum_mv / n / 1000.0f;
}

int knob_battery_percent(void)
{
    /* Rough LiPo resting curve; under load or charging it reads off a bit. */
    static const float v[] = {3.30f, 3.60f, 3.70f, 3.75f, 3.80f, 3.85f, 3.95f, 4.05f, 4.15f};
    static const int   p[] = {0,     10,    25,    40,    50,    60,    75,    90,    100};
    float volts = knob_battery_volts();
    if (volts < 2.5f) return -1;     /* no battery / not wired */
    if (volts <= v[0]) return 0;
    for (int i = 1; i < (int)(sizeof v / sizeof v[0]); i++) {
        if (volts <= v[i]) return p[i - 1] + (int)((volts - v[i - 1]) / (v[i] - v[i - 1]) * (p[i] - p[i - 1]));
    }
    return 100;
}

/* ------------------------------------------------------------------ */
bool knob_lvgl_lock(uint32_t timeout_ms) { return lvgl_port_lock(timeout_ms); }
void knob_lvgl_unlock(void) { lvgl_port_unlock(); }

void knob_board_init(void)
{
    backlight_init();
    i2c_init();
    lv_display_t *disp = display_init();
    touch_init(disp);
    encoder_init();
    haptic_init();
    battery_init();
    ESP_LOGI(TAG, "board up");
}
