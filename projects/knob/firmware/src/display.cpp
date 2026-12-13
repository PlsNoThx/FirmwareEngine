#include "display.h"

#include <Adafruit_DRV2605.h>
#include <Arduino_GFX_Library.h>
#include <Wire.h>

#include "board.h"
#include "st77916_knob_init.h"

static Arduino_DataBus* bus = new Arduino_ESP32QSPI(board::LCD_CS, board::LCD_SCK, board::LCD_D0,
                                                     board::LCD_D1, board::LCD_D2, board::LCD_D3);
// ips=true: keeps the panel's INVON from the init table.
static Arduino_ST77916* gfx = new Arduino_ST77916(bus, board::LCD_RST, 0, true, board::LCD_W, board::LCD_H, 0, 0, 0,
                                                   0, knob_st77916_init_operations,
                                                   sizeof(knob_st77916_init_operations));
static Adafruit_DRV2605 haptic;
static bool hapticOk = false;

static lv_disp_draw_buf_t drawBuf;
static lv_disp_drv_t dispDrv;
static lv_indev_drv_t touchDrv;
static uint32_t lastInput = 0;
static uint8_t blLevel = 0;

static void setBacklight(uint8_t level) {
  if (level == blLevel) return;
  blLevel = level;
  analogWrite(board::LCD_BL, level);
}

static void flushCb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  gfx->draw16bitRGBBitmap(a->x1, a->y1, (uint16_t*)&px->full, a->x2 - a->x1 + 1, a->y2 - a->y1 + 1);
  lv_disp_flush_ready(drv);
}

static bool readTouch(uint16_t& x, uint16_t& y) {
  uint8_t d[7] = {0};
  Wire.beginTransmission(board::TOUCH_ADDR);
  Wire.write(0x00);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(board::TOUCH_ADDR, 7) != 7) return false;
  for (int i = 0; i < 7; i++) d[i] = Wire.read();
  if (!d[2]) return false;
  x = ((d[3] & 0x0F) << 8) | d[4];
  y = ((d[5] & 0x0F) << 8) | d[6];
  return true;
}

static void touchCb(lv_indev_drv_t*, lv_indev_data_t* data) {
  uint16_t x, y;
  if (readTouch(x, y)) {
    data->state = LV_INDEV_STATE_PR;
    data->point.x = x;
    data->point.y = y;
    displayWake();
  } else {
    data->state = LV_INDEV_STATE_REL;
  }
}

void displayWake() {
  lastInput = millis();
  setBacklight(255);
}

void displayHaptic(uint8_t effect) {
  if (!hapticOk) return;
  haptic.setWaveform(0, effect);
  haptic.setWaveform(1, 0);
  haptic.go();
}

void displayBegin() {
  pinMode(board::LCD_BL, OUTPUT);
  setBacklight(0);
  gfx->begin(40000000);
  gfx->fillScreen(0x0000);

  Wire.begin(board::I2C_SDA, board::I2C_SCL, 300000);
  Wire.beginTransmission(board::TOUCH_ADDR);  // touch: normal mode
  Wire.write(0x00);
  Wire.write(0x00);
  Wire.endTransmission();
  hapticOk = haptic.begin(&Wire);
  if (hapticOk) haptic.selectLibrary(1);

  lv_init();
  const size_t bufPx = board::LCD_W * 40;
  auto* b1 = (lv_color_t*)heap_caps_malloc(bufPx * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  auto* b2 = (lv_color_t*)heap_caps_malloc(bufPx * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  lv_disp_draw_buf_init(&drawBuf, b1, b2, bufPx);
  lv_disp_drv_init(&dispDrv);
  dispDrv.hor_res = board::LCD_W;
  dispDrv.ver_res = board::LCD_H;
  dispDrv.flush_cb = flushCb;
  dispDrv.draw_buf = &drawBuf;
  lv_disp_drv_register(&dispDrv);

  lv_indev_drv_init(&touchDrv);
  touchDrv.type = LV_INDEV_TYPE_POINTER;
  touchDrv.read_cb = touchCb;
  lv_indev_drv_register(&touchDrv);
  displayWake();
}

void displayLoop() {
  lv_timer_handler();
  // Battery saving: dim after 30 s, off after 2 min. Any input wakes it.
  const uint32_t idle = millis() - lastInput;
  if (idle > 120000) setBacklight(0);
  else if (idle > 30000) setBacklight(40);
}
