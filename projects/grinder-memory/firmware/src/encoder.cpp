#include "encoder.h"
#include <Wire.h>
#include "config.h"

namespace {
constexpr uint8_t AS5600_ADDR = 0x36;
constexpr uint8_t REG_STATUS = 0x0B;
constexpr uint8_t REG_RAW_ANGLE = 0x0C;

uint16_t lastRaw = 0;
int64_t totalCounts = 0;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

bool readReg16(uint8_t reg, uint16_t &out) {
  Wire.beginTransmission(AS5600_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(AS5600_ADDR, (uint8_t)2) != 2) return false;
  out = ((uint16_t)Wire.read() << 8) | Wire.read();
  return true;
}

bool readRaw(uint16_t &out) {
  uint16_t v;
  if (!readReg16(REG_RAW_ANGLE, v)) return false;
  v &= 0x0FFF;
  out = ENCODER_INVERT ? (4096 - v) & 0x0FFF : v;
  return true;
}
}  // namespace

namespace encoder {

bool begin() {
  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  return readRaw(lastRaw);
}

bool update() {
  uint16_t r;
  if (!readRaw(r)) return false;
  int32_t d = (int32_t)r - (int32_t)lastRaw;
  if (d > 2048) d -= 4096;
  if (d < -2048) d += 4096;
  portENTER_CRITICAL(&mux);
  totalCounts += d;
  portEXIT_CRITICAL(&mux);
  lastRaw = r;
  return true;
}

uint16_t raw() { return lastRaw; }

int64_t total() {
  portENTER_CRITICAL(&mux);
  int64_t t = totalCounts;
  portEXIT_CRITICAL(&mux);
  return t;
}

void setTotal(int64_t t) {
  portENTER_CRITICAL(&mux);
  totalCounts = t;
  portEXIT_CRITICAL(&mux);
}

bool magnetOk() {
  Wire.beginTransmission(AS5600_ADDR);
  Wire.write(REG_STATUS);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(AS5600_ADDR, (uint8_t)1) != 1) return false;
  uint8_t s = Wire.read();
  return (s & 0x20) && !(s & 0x18);  // MD set, not too weak (ML) or too strong (MH)
}

}  // namespace encoder
