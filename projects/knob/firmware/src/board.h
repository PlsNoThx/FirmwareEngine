#pragma once
// Waveshare ESP32-S3-Knob-Touch-LCD-1.8, ESP32-S3 side. Pins from Waveshare's demos.
namespace board {
constexpr int LCD_CS = 14, LCD_SCK = 13, LCD_D0 = 15, LCD_D1 = 16, LCD_D2 = 17, LCD_D3 = 18;
constexpr int LCD_RST = 21, LCD_BL = 47;
constexpr int LCD_W = 360, LCD_H = 360;
constexpr int I2C_SDA = 11, I2C_SCL = 12;   // CST816 touch (0x15) + DRV2605 haptics (0x5A)
constexpr int TOUCH_ADDR = 0x15;
constexpr int ENC_A = 8, ENC_B = 7;         // A pulses low = clockwise, B = counter-clockwise
}  // namespace board
